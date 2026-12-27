// tests/test_async_connection.cpp — connections that work asynchronously, with polling (#380)
//
// unixODBC can't do this, so most tests call the driver directly.

#include "test_helpers.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifndef SQL_OV_ODBC3_80
#define SQL_OV_ODBC3_80 380UL
#endif
#ifndef SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE
#define SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE 117
#endif
#ifndef SQL_ASYNC_DBC_ENABLE_ON
#define SQL_ASYNC_DBC_ENABLE_ON 1UL
#define SQL_ASYNC_DBC_ENABLE_OFF 0UL
#endif
#ifndef SQL_ASYNC_DBC_FUNCTIONS
#define SQL_ASYNC_DBC_FUNCTIONS 10023
#endif
#ifndef SQL_ATTR_ASYNC_DBC_EVENT
#define SQL_ATTR_ASYNC_DBC_EVENT 119
#endif

using Clock = std::chrono::steady_clock;

// The functions of the driver itself
struct Driver {
#define DRIVER_FUNCTION(name) decltype(&::name) name = nullptr
    DRIVER_FUNCTION(SQLAllocHandle);
    DRIVER_FUNCTION(SQLFreeHandle);
    DRIVER_FUNCTION(SQLSetEnvAttr);
    DRIVER_FUNCTION(SQLSetConnectAttr);
    DRIVER_FUNCTION(SQLGetConnectAttr);
    DRIVER_FUNCTION(SQLGetInfo);
    DRIVER_FUNCTION(SQLConnect);
    DRIVER_FUNCTION(SQLDriverConnect);
    DRIVER_FUNCTION(SQLDriverConnectW);
    DRIVER_FUNCTION(SQLBrowseConnect);
    DRIVER_FUNCTION(SQLDisconnect);
    DRIVER_FUNCTION(SQLEndTran);
    DRIVER_FUNCTION(SQLExecDirect);
    DRIVER_FUNCTION(SQLFetch);
    DRIVER_FUNCTION(SQLGetData);
    DRIVER_FUNCTION(SQLFreeStmt);
    DRIVER_FUNCTION(SQLGetDiagRec);
#undef DRIVER_FUNCTION
    SQLRETURN(SQL_API* SQLCancelHandle)(SQLSMALLINT, SQLHANDLE) = nullptr;

    bool Load(void* driverHandle) {
        bool all = true;
        auto load = [&](auto& function, const char* name) {
            function = DriverFunction<std::remove_reference_t<decltype(function)>>(driverHandle, name);
            all = all && function;
        };
#define LOAD(name) load(name, #name)
        LOAD(SQLAllocHandle); LOAD(SQLFreeHandle); LOAD(SQLSetEnvAttr); LOAD(SQLSetConnectAttr);
        LOAD(SQLGetConnectAttr); LOAD(SQLGetInfo); LOAD(SQLConnect); LOAD(SQLDriverConnect); LOAD(SQLDriverConnectW);
        LOAD(SQLBrowseConnect); LOAD(SQLDisconnect); LOAD(SQLEndTran); LOAD(SQLExecDirect); LOAD(SQLFetch);
        LOAD(SQLGetData); LOAD(SQLFreeStmt); LOAD(SQLGetDiagRec); LOAD(SQLCancelHandle);
#undef LOAD
        return all;
    }
};

class AsyncConnectionTest : public OdbcConnectedTest {     // hDbc is a normal connection of the driver manager
public:
    static constexpr int SLOW = 300;    // ms
    Driver driver;
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;
    std::vector<std::string> triggers;

    void SetUp() override {
        SetTestVariable(true);
        OdbcConnectedTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        SQLHDBC handle = SQL_NULL_HDBC;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HDBC, &handle, sizeof(handle), nullptr)));
        ASSERT_TRUE(driver.Load(handle));
        ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env), SQL_SUCCESS);
        ASSERT_EQ(driver.SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3_80, 0), SQL_SUCCESS);
        dbc = NewConnection();
    }

    void TearDown() override {
        if (dbc) {
            Poll([&] { return driver.SQLDisconnect(dbc); });
            EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, dbc), SQL_SUCCESS);
        }
        if (env) driver.SQLFreeHandle(SQL_HANDLE_ENV, env);
        if (hDbc) {
            for (const std::string& name : triggers) ExecIgnoreError(("DROP TRIGGER " + name).c_str());
            ExecIgnoreError("DROP TABLE ASYNC_CONNECTION");
        }
        OdbcConnectedTest::TearDown();
        SetTestVariable(false);
    }

    static void SetTestVariable(bool on) {
#ifndef _WIN32
        on ? setenv("FIREBIRD_ODBC_ASYNC_TEST", "1", 1) : unsetenv("FIREBIRD_ODBC_ASYNC_TEST");
#endif
    }

    SQLHDBC NewConnection(bool async = true) {
        SQLHDBC handle = SQL_NULL_HDBC;
        EXPECT_EQ(driver.SQLAllocHandle(SQL_HANDLE_DBC, env, &handle), SQL_SUCCESS);
        if (async) EXPECT_EQ(SetAsync(handle, SQL_ASYNC_DBC_ENABLE_ON), SQL_SUCCESS) << Error(handle);
        return handle;
    }
    SQLRETURN SetAsync(SQLHDBC handle, SQLULEN value) {
        return driver.SQLSetConnectAttr(handle, SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE, (SQLPOINTER)value, 0);
    }

    // SQLSTATE and message
    std::string Error(SQLHANDLE handle, SQLSMALLINT type = SQL_HANDLE_DBC) {
        SQLCHAR state[6] = {}, text[512] = {};
        SQLSMALLINT length = 0;
        if (!SQL_SUCCEEDED(driver.SQLGetDiagRec(type, handle, 1, state, nullptr, text, sizeof(text), &length))) return "";
        return std::string((char*)state) + " " + (char*)text;
    }
    std::string State(SQLHANDLE handle, SQLSMALLINT type = SQL_HANDLE_DBC) { return Error(handle, type).substr(0, 5); }

    template <typename F>
    static SQLRETURN Poll(F function, int* polls = nullptr) {
        const auto end = Clock::now() + std::chrono::seconds(60);
        SQLRETURN ret;
        int count = 0;
        while ((ret = function()) == SQL_STILL_EXECUTING && Clock::now() < end) ++count;
        if (polls) *polls = count;
        return ret;
    }
    SQLRETURN StartConnect(SQLHDBC handle, const std::string& text = GetConnectionString()) {
        return driver.SQLDriverConnect(handle, NULL, (SQLCHAR*)text.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    }
    SQLRETURN Connect(SQLHDBC handle, const std::string& text = GetConnectionString()) {
        return Poll([&] { return StartConnect(handle, text); });
    }
    SQLRETURN End(SQLHDBC handle, SQLSMALLINT how) {
        return Poll([&] { return driver.SQLEndTran(SQL_HANDLE_DBC, handle, how); });
    }
    SQLRETURN ManualCommit(SQLHDBC handle) {
        return driver.SQLSetConnectAttr(handle, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    }

    // Executes with the driver and returns the first value, "" without one, or the error
    std::string Run(SQLHDBC handle, const char* sql) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        if (driver.SQLAllocHandle(SQL_HANDLE_STMT, handle, &stmt) != SQL_SUCCESS) return Error(handle);
        std::string value;
        if (!SQL_SUCCEEDED(driver.SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS)))
            value = Error(stmt, SQL_HANDLE_STMT);
        else if (!strncmp(sql, "SELECT", 6) && SQL_SUCCEEDED(driver.SQLFetch(stmt))) {
            char text[100] = {};
            driver.SQLGetData(stmt, 1, SQL_C_CHAR, text, sizeof(text), nullptr);
            value = text;
        }
        EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
        return value;
    }

    // Makes connecting, disconnecting or a commit take SLOW ms
    void SlowTrigger(const std::string& event) {
        const std::string name = "ASYNC_" + std::string(1, event[0]) + std::to_string(triggers.size());
        ReallocStmt();
        ExecDirect(("CREATE TRIGGER " + name + " ON " + event +
                    " AS DECLARE T TIMESTAMP = 'NOW'; BEGIN WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < " +
                    std::to_string(SLOW) + ") DO BEGIN END END").c_str());
        ReallocStmt();
        triggers.push_back(name);
    }
    void CreateTable() {
        ExecIgnoreError("DROP TABLE ASYNC_CONNECTION");
        ReallocStmt();
        ExecDirect("CREATE TABLE ASYNC_CONNECTION (N INTEGER)");
        ReallocStmt();
    }
    std::string Rows() { return Run(dbc, "SELECT COUNT(*) FROM ASYNC_CONNECTION"); }
};

// ===== What the driver says =====

TEST_F(AsyncConnectionTest, Attribute) {
    SQLHDBC other = NewConnection(false);
    SQLUINTEGER value = 99;
    ASSERT_EQ(driver.SQLGetConnectAttr(other, SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE, &value, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, SQL_ASYNC_DBC_ENABLE_OFF);
    EXPECT_EQ(SetAsync(other, 7), SQL_ERROR);
    EXPECT_EQ(State(other), "HY024");
    ASSERT_EQ(SetAsync(other, SQL_ASYNC_DBC_ENABLE_ON), SQL_SUCCESS);
    ASSERT_EQ(driver.SQLGetConnectAttr(other, SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE, &value, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, SQL_ASYNC_DBC_ENABLE_ON);
    EXPECT_EQ(driver.SQLSetConnectAttr(other, SQL_ATTR_ASYNC_DBC_EVENT, &value, 0), SQL_ERROR);
    ASSERT_EQ(driver.SQLGetInfo(other, SQL_ASYNC_DBC_FUNCTIONS, &value, sizeof(value), nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, 1u) << "before connecting";
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, other), SQL_SUCCESS);

    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    ASSERT_EQ(driver.SQLGetInfo(dbc, SQL_ASYNC_DBC_FUNCTIONS, &value, sizeof(value), nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, 1u);
}

#ifndef _WIN32
// unixODBC would unload the driver when SQLDriverConnect returns SQL_STILL_EXECUTING
TEST_F(AsyncConnectionTest, RefusedWithUnixOdbc) {
    SetTestVariable(false);
    SQLHDBC other = NewConnection(false);
    EXPECT_EQ(SetAsync(other, SQL_ASYNC_DBC_ENABLE_OFF), SQL_SUCCESS);
    EXPECT_EQ(SetAsync(other, SQL_ASYNC_DBC_ENABLE_ON), SQL_ERROR);
    EXPECT_EQ(State(other), "HY114");
    ASSERT_TRUE(SQL_SUCCEEDED(StartConnect(other))) << Error(other);
    SQLUINTEGER value = 99;
    EXPECT_EQ(driver.SQLGetInfo(other, SQL_ASYNC_DBC_FUNCTIONS, &value, sizeof(value), nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, 0u);
    EXPECT_EQ(driver.SQLDisconnect(other), SQL_SUCCESS);
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, other), SQL_SUCCESS);
}
#endif

// ===== Connecting =====

TEST_F(AsyncConnectionTest, SlowConnect) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    std::string in = GetConnectionString();
    char out[1024] = {};
    SQLSMALLINT length = 0;
    const auto start = Clock::now();
    ASSERT_EQ(driver.SQLDriverConnect(dbc, NULL, (SQLCHAR*)in.c_str(), SQL_NTS, (SQLCHAR*)out, sizeof(out), &length,
                                      SQL_DRIVER_NOPROMPT), SQL_STILL_EXECUTING) << Error(dbc);
    EXPECT_LT(Clock::now() - start, std::chrono::milliseconds(SLOW));
    std::fill(in.begin(), in.end(), '#');       // the driver must have its own copy

    // Everything else is refused, and doesn't disturb the call
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    EXPECT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_ERROR);
    EXPECT_EQ(State(dbc), "HY010");
    EXPECT_EQ(driver.SQLDisconnect(dbc), SQL_ERROR);
    EXPECT_EQ(State(dbc), "HY010");
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, dbc), SQL_ERROR);
    EXPECT_EQ(driver.SQLConnect(dbc, (SQLCHAR*)"x", 1, NULL, 0, NULL, 0), SQL_ERROR) << "another function";
    EXPECT_EQ(SetAsync(dbc, SQL_ASYNC_DBC_ENABLE_OFF), SQL_ERROR);

    ASSERT_TRUE(SQL_SUCCEEDED(Poll([&] {
        return driver.SQLDriverConnect(dbc, NULL, (SQLCHAR*)in.c_str(), SQL_NTS, (SQLCHAR*)out, sizeof(out), &length,
                                       SQL_DRIVER_NOPROMPT); }))) << Error(dbc);
    EXPECT_GE(Clock::now() - start, std::chrono::milliseconds(SLOW - 50));
    EXPECT_NE(std::string(out).find("Dbname="), std::string::npos) << out;
    EXPECT_EQ((size_t)length, strlen(out));
    EXPECT_EQ(Run(dbc, "SELECT 7 FROM RDB$DATABASE"), "7");
}

TEST_F(AsyncConnectionTest, WideConnect) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    const std::string text = GetConnectionString();
    std::vector<SQLWCHAR> in(text.begin(), text.end());
    in.push_back(0);
    SQLWCHAR out[1024] = {};
    SQLSMALLINT length = 0;
    auto connect = [&] {
        return driver.SQLDriverConnectW(dbc, NULL, in.data(), SQL_NTS, out, 1024, &length, SQL_DRIVER_NOPROMPT);
    };
    ASSERT_EQ(connect(), SQL_STILL_EXECUTING) << Error(dbc);
    std::fill(in.begin(), in.end(), (SQLWCHAR)'#');
    ASSERT_TRUE(SQL_SUCCEEDED(Poll(connect))) << Error(dbc);
    std::string narrow;
    for (int i = 0; i < length; ++i) narrow += (char)out[i];
    EXPECT_NE(narrow.find("Dbname="), std::string::npos) << narrow;
}

TEST_F(AsyncConnectionTest, ErrorsArrive) {
    EXPECT_EQ(Connect(dbc, GetConnectionString() + ";DBNAME=/no/such/folder/x.fdb;DATABASE=/no/such/folder/x.fdb"), SQL_ERROR);
    EXPECT_NE(Error(dbc), "");
    EXPECT_EQ(Poll([&] { return driver.SQLConnect(dbc, (SQLCHAR*)"NoSuchSource_42", SQL_NTS, NULL, 0, NULL, 0); }), SQL_ERROR);
    EXPECT_NE(Error(dbc), "");
    EXPECT_EQ(Poll([&] { return driver.SQLDisconnect(dbc); }), SQL_ERROR);
    EXPECT_EQ(State(dbc), "08003");
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
}

TEST_F(AsyncConnectionTest, BrowseConnect) {
    char out[1024];
    SQLSMALLINT length = 0;
    // The first level says what is missing
    EXPECT_EQ(Poll([&] {
        return driver.SQLBrowseConnect(dbc, (SQLCHAR*)"DSN=NoSuchSource_42", SQL_NTS, (SQLCHAR*)out, sizeof(out), &length);
    }), SQL_NEED_DATA) << Error(dbc);
    EXPECT_NE(std::string(out).find("UID="), std::string::npos) << out;
}

TEST_F(AsyncConnectionTest, CancelledConnect) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    ASSERT_EQ(StartConnect(dbc), SQL_STILL_EXECUTING) << Error(dbc);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_EQ(driver.SQLCancelHandle(SQL_HANDLE_DBC, dbc), SQL_SUCCESS);
    EXPECT_EQ(Connect(dbc), SQL_ERROR);
    EXPECT_EQ(State(dbc), "HY008") << Error(dbc);
    EXPECT_NE(Run(dbc, "SELECT 1 FROM RDB$DATABASE"), "1") << "it is not connected";
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    EXPECT_EQ(Run(dbc, "SELECT 1 FROM RDB$DATABASE"), "1");
}

// ===== Transactions and disconnecting =====

TEST_F(AsyncConnectionTest, SlowCommitAndRollback) {
    ASSERT_NO_FATAL_FAILURE(CreateTable());
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    ASSERT_EQ(ManualCommit(dbc), SQL_SUCCESS);
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
    auto insert = [&] { return driver.SQLExecDirect(stmt, (SQLCHAR*)"INSERT INTO ASYNC_CONNECTION VALUES (1)", SQL_NTS); };
    ASSERT_EQ(insert(), SQL_SUCCESS) << Error(stmt, SQL_HANDLE_STMT);
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("TRANSACTION COMMIT"));
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("TRANSACTION ROLLBACK"));

    // Triggers of the database are known only to connections that come after them
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    ASSERT_EQ(End(dbc, SQL_COMMIT), SQL_SUCCESS) << Error(dbc);
    ASSERT_EQ(Poll([&] { return driver.SQLDisconnect(dbc); }), SQL_SUCCESS) << Error(dbc);
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
    ASSERT_EQ(insert(), SQL_SUCCESS) << Error(stmt, SQL_HANDLE_STMT);

    ASSERT_EQ(driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT), SQL_STILL_EXECUTING) << Error(dbc);
    EXPECT_EQ(insert(), SQL_ERROR) << "a statement must not get into the commit";
    EXPECT_EQ(State(stmt, SQL_HANDLE_STMT), "HY010");
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_ERROR);
    ASSERT_EQ(driver.SQLCancelHandle(SQL_HANDLE_DBC, dbc), SQL_SUCCESS);
    const SQLRETURN committed = End(dbc, SQL_COMMIT);
    if (committed == SQL_ERROR) {       // the cancel came before the thread had begun
        EXPECT_EQ(State(dbc), "HY008");
        ASSERT_EQ(End(dbc, SQL_COMMIT), SQL_SUCCESS) << Error(dbc);
    }

    ASSERT_EQ(insert(), SQL_SUCCESS) << Error(stmt, SQL_HANDLE_STMT);
    ASSERT_EQ(driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_ROLLBACK), SQL_STILL_EXECUTING) << Error(dbc);
    ASSERT_EQ(End(dbc, SQL_ROLLBACK), SQL_SUCCESS) << Error(dbc);
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    EXPECT_EQ(Rows(), "2");
    ASSERT_EQ(End(dbc, SQL_ROLLBACK), SQL_SUCCESS) << Error(dbc);
}

TEST_F(AsyncConnectionTest, SlowDisconnect) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("DISCONNECT"));
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    SQLHSTMT stmt = SQL_NULL_HSTMT;     // disconnecting frees it
    ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
    ASSERT_EQ(driver.SQLDisconnect(dbc), SQL_STILL_EXECUTING) << Error(dbc);
    EXPECT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_ERROR);
    ASSERT_EQ(Poll([&] { return driver.SQLDisconnect(dbc); }), SQL_SUCCESS) << Error(dbc);
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    EXPECT_EQ(Run(dbc, "SELECT 1 FROM RDB$DATABASE"), "1");
}

TEST_F(AsyncConnectionTest, OpenTransactionKeepsTheConnection) {
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    ASSERT_EQ(ManualCommit(dbc), SQL_SUCCESS);
    EXPECT_EQ(Run(dbc, "SELECT 1 FROM RDB$DATABASE"), "1");
    EXPECT_EQ(Poll([&] { return driver.SQLDisconnect(dbc); }), SQL_ERROR);
    EXPECT_EQ(State(dbc), "25000");
    EXPECT_EQ(End(dbc, SQL_ROLLBACK), SQL_SUCCESS);
}

TEST_F(AsyncConnectionTest, EnvironmentCannotEndTransactions) {
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    EXPECT_EQ(driver.SQLEndTran(SQL_HANDLE_ENV, env, SQL_COMMIT), SQL_ERROR);
    EXPECT_EQ(State(env, SQL_HANDLE_ENV), "HY115");
    ASSERT_EQ(SetAsync(dbc, SQL_ASYNC_DBC_ENABLE_OFF), SQL_SUCCESS);
    EXPECT_EQ(driver.SQLEndTran(SQL_HANDLE_ENV, env, SQL_COMMIT), SQL_SUCCESS) << Error(env, SQL_HANDLE_ENV);
}

TEST_F(AsyncConnectionTest, OffWaits) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    ASSERT_EQ(SetAsync(dbc, SQL_ASYNC_DBC_ENABLE_OFF), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(StartConnect(dbc))) << Error(dbc);
    EXPECT_EQ(driver.SQLDisconnect(dbc), SQL_SUCCESS);
}

// ===== Several at once =====

TEST_F(AsyncConnectionTest, OneThreadManyConnections) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    std::vector<SQLHDBC> handles;
    for (int i = 0; i < 6; ++i) handles.push_back(NewConnection());
    for (SQLHDBC handle : handles) EXPECT_EQ(StartConnect(handle), SQL_STILL_EXECUTING) << Error(handle);
    for (SQLHDBC handle : handles) EXPECT_TRUE(SQL_SUCCEEDED(Connect(handle))) << Error(handle);
    for (SQLHDBC handle : handles) {
        EXPECT_EQ(Run(handle, "SELECT 1 FROM RDB$DATABASE"), "1");
        EXPECT_EQ(Poll([&] { return driver.SQLDisconnect(handle); }), SQL_SUCCESS) << Error(handle);
        EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, handle), SQL_SUCCESS);
    }
}

TEST_F(AsyncConnectionTest, CancelAtAnyMoment) {
    ASSERT_NO_FATAL_FAILURE(CreateTable());
    std::vector<std::thread> threads;
    for (int t = 0; t < 3; ++t)
        threads.emplace_back([&, t] {
            SQLHDBC handle = NewConnection();
            for (int n = 0; n < 12; ++n) {
                SQLRETURN ret = StartConnect(handle);
                if (ret == SQL_STILL_EXECUTING) {
                    std::this_thread::sleep_for(std::chrono::microseconds((n * 7 + t * 3) * 397 % 9000));
                    EXPECT_EQ(driver.SQLCancelHandle(SQL_HANDLE_DBC, handle), SQL_SUCCESS);
                    ret = Connect(handle);
                }
                if (ret == SQL_ERROR) {
                    EXPECT_EQ(State(handle), "HY008") << Error(handle);
                    ret = Connect(handle);
                }
                EXPECT_TRUE(SQL_SUCCEEDED(ret)) << Error(handle);
                EXPECT_EQ(ManualCommit(handle), SQL_SUCCESS);
                EXPECT_EQ(Run(handle, "INSERT INTO ASYNC_CONNECTION VALUES (1)"), "");
                EXPECT_EQ(End(handle, SQL_COMMIT), SQL_SUCCESS) << Error(handle);
                EXPECT_EQ(Poll([&] { return driver.SQLDisconnect(handle); }), SQL_SUCCESS) << Error(handle);
            }
            EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, handle), SQL_SUCCESS);
        });
    for (std::thread& thread : threads) thread.join();
    ASSERT_TRUE(SQL_SUCCEEDED(Connect(dbc))) << Error(dbc);
    EXPECT_EQ(Rows(), "36");
}

#ifdef _WIN32
// ===== With the driver manager of Windows =====

TEST_F(AsyncConnectionTest, WindowsDriverManager) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    SQLHENV environment = SQL_NULL_HENV;
    SQLHDBC connection = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &environment), SQL_SUCCESS);
    ASSERT_EQ(SQLSetEnvAttr(environment, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3_80, 0), SQL_SUCCESS);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, environment, &connection), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(connection, SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE,
                                                (SQLPOINTER)SQL_ASYNC_DBC_ENABLE_ON, SQL_IS_UINTEGER)))
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    int polls = 0;
    const std::string text = GetConnectionString();
    ASSERT_TRUE(SQL_SUCCEEDED(Poll([&] {
        return SQLDriverConnect(connection, NULL, (SQLCHAR*)text.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    }, &polls))) << GetOdbcError(SQL_HANDLE_DBC, connection);
    EXPECT_GT(polls, 0);
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, connection, &stmt), SQL_SUCCESS);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS)));
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    EXPECT_EQ(Poll([&] { return SQLEndTran(SQL_HANDLE_DBC, connection, SQL_COMMIT); }), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    EXPECT_EQ(Poll([&] { return SQLDisconnect(connection); }), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, connection);
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_SUCCESS);
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_SUCCESS);
}
#endif
