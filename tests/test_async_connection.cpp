// tests/test_async_connection.cpp — connections that work asynchronously, and notifications (#380)
//
// unixODBC can't do this, so most tests call the driver directly.

#include "test_helpers.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32) && __has_include(<sqlspi.h>)
#include <sqlspi.h>
#endif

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

#ifdef SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK
static_assert(SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK == 120 && SQL_ATTR_ASYNC_DBC_NOTIFICATION_CONTEXT == 121, "");
static_assert(SQL_ATTR_ASYNC_STMT_NOTIFICATION_CALLBACK == 30 && SQL_ATTR_ASYNC_STMT_NOTIFICATION_CONTEXT == 31, "");
#endif
#ifndef SQL_ASYNC_NOTIFICATION
#define SQL_ASYNC_NOTIFICATION 10025
#endif

using Clock = std::chrono::steady_clock;

// The functions of the driver itself
struct Driver {
#define DRIVER_FUNCTION(name) decltype(&::name) name = nullptr
    DRIVER_FUNCTION(SQLAllocHandle);
    DRIVER_FUNCTION(SQLFreeHandle);
    DRIVER_FUNCTION(SQLSetEnvAttr);
    DRIVER_FUNCTION(SQLSetConnectAttr);
    DRIVER_FUNCTION(SQLSetStmtAttr);
    DRIVER_FUNCTION(SQLPrepare);
    DRIVER_FUNCTION(SQLExecute);
    DRIVER_FUNCTION(SQLTables);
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
        LOAD(SQLGetData); LOAD(SQLFreeStmt); LOAD(SQLSetStmtAttr); LOAD(SQLPrepare); LOAD(SQLExecute); LOAD(SQLTables); LOAD(SQLGetDiagRec); LOAD(SQLCancelHandle);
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
            ExecIgnoreError("DROP TABLE ASYNC_GATE");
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

// ===== Notifications =====

// What the driver manager does: it calls the function again only after a notification
struct Notified {
    std::atomic<int> calls{0};
    std::atomic<int> notLast{0};
    std::thread::id thread;
    int stillExecuting = 0;

    static SQLRETURN SQL_API Callback(SQLPOINTER context, int last) {
        Notified* self = (Notified*)context;
        self->thread = std::this_thread::get_id();
        if (!last) ++self->notLast;
        ++self->calls;
        return SQL_SUCCESS;
    }

    // whileRunning is called after SQL_STILL_EXECUTING
    template <typename F, typename G>
    SQLRETURN Run(F function, G whileRunning) {
        const int before = calls;
        SQLRETURN ret = function();
        if (ret != SQL_STILL_EXECUTING) {
            EXPECT_EQ(calls, before) << "a notification that nobody waits for";
            return ret;
        }
        ++stillExecuting;
        whileRunning();
        const auto end = Clock::now() + std::chrono::seconds(60);
        while (calls == before && Clock::now() < end) std::this_thread::sleep_for(std::chrono::microseconds(100));
        EXPECT_EQ(calls, before + 1);
        ret = function();
        EXPECT_NE(ret, SQL_STILL_EXECUTING) << "it must be done after the notification";
        return ret;
    }
    template <typename F>
    SQLRETURN Run(F function) { return Run(function, [] {}); }
};

class NotificationTest : public AsyncConnectionTest {
public:
    Notified notified;      // outlives the statement

    // While the gate is closed, a call that passes it can't finish. So it is certain, and no
    // matter of time, that the driver returns SQL_STILL_EXECUTING. The gate is a row that hDbc
    // has changed. It opens by itself after 30 seconds, for a driver that waits.
    std::thread gate;
    std::mutex gateMutex;
    std::condition_variable gateSignal;
    bool gateOpen = false;
    const std::string PASS_GATE = "UPDATE ASYNC_GATE SET N = N + 1; ";

    void CreateGate() {
        ExecIgnoreError("DROP TABLE ASYNC_GATE");
        ReallocStmt();
        ExecDirect("CREATE TABLE ASYNC_GATE (N INTEGER)");
        ReallocStmt();
        ExecDirect("INSERT INTO ASYNC_GATE VALUES (0)");
        ReallocStmt();
    }
    void CloseGate() {
        ASSERT_FALSE(gate.joinable());
        ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
        ReallocStmt();
        ExecDirect("UPDATE ASYNC_GATE SET N = N + 1");
        ReallocStmt();
        gateOpen = false;
        gate = std::thread([this] {
            std::unique_lock<std::mutex> lock(gateMutex);
            EXPECT_TRUE(gateSignal.wait_for(lock, std::chrono::seconds(30), [this] { return gateOpen; }))
                << "the driver waited instead of returning SQL_STILL_EXECUTING";
            EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        });
    }
    void OpenGate() {
        if (!gate.joinable()) return;
        {
            std::lock_guard<std::mutex> lock(gateMutex);
            gateOpen = true;
        }
        gateSignal.notify_one();
        gate.join();
        EXPECT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0), SQL_SUCCESS);
    }
    void GateTrigger(const std::string& event) {
        const std::string name = "ASYNC_G" + std::to_string(triggers.size());
        ReallocStmt();
        ExecDirect(("CREATE TRIGGER " + name + " ON " + event + " AS BEGIN " + PASS_GATE + "END").c_str());
        ReallocStmt();
        triggers.push_back(name);
    }
    // Runs a call that has to pass the gate
    template <typename F>
    SQLRETURN RunGated(Notified& target, F function) {
        CloseGate();
        const SQLRETURN ret = target.Run(function, [this] { OpenGate(); });
        OpenGate();
        return ret;
    }

    void SetUp() override {
        AsyncConnectionTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        ASSERT_EQ(driver.SQLSetConnectAttr(dbc, 120, (SQLPOINTER)&Notified::Callback, SQL_IS_POINTER), SQL_SUCCESS) << Error(dbc);
        ASSERT_EQ(driver.SQLSetConnectAttr(dbc, 121, &notified, SQL_IS_POINTER), SQL_SUCCESS) << Error(dbc);
    }
    void TearDown() override {
        OpenGate();
        if (dbc) driver.SQLSetConnectAttr(dbc, 120, NULL, SQL_IS_POINTER);
        AsyncConnectionTest::TearDown();
    }

    SQLRETURN ConnectNotified() { return notified.Run([&] { return StartConnect(dbc); }); }

    SQLHSTMT NewStatement(Notified& target) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        EXPECT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS) << Error(dbc);
        EXPECT_EQ(driver.SQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)SQL_ASYNC_ENABLE_ON, 0), SQL_SUCCESS);
        EXPECT_EQ(driver.SQLSetStmtAttr(stmt, 30, (SQLPOINTER)&Notified::Callback, SQL_IS_POINTER), SQL_SUCCESS);
        EXPECT_EQ(driver.SQLSetStmtAttr(stmt, 31, &target, SQL_IS_POINTER), SQL_SUCCESS);
        return stmt;
    }
};

TEST_F(NotificationTest, Reported) {
    SQLUINTEGER value = 99;
    ASSERT_EQ(driver.SQLGetInfo(dbc, SQL_ASYNC_NOTIFICATION, &value, sizeof(value), nullptr), SQL_SUCCESS) << Error(dbc);
    EXPECT_EQ(value, 1u);
}

#ifndef _WIN32
TEST_F(NotificationTest, RefusedWithUnixOdbc) {
    SetTestVariable(false);
    SQLHDBC other = NewConnection(false);
    EXPECT_EQ(driver.SQLSetConnectAttr(other, 120, (SQLPOINTER)&Notified::Callback, SQL_IS_POINTER), SQL_ERROR);
    SQLUINTEGER value = 99;
    EXPECT_EQ(driver.SQLGetInfo(other, SQL_ASYNC_NOTIFICATION, &value, sizeof(value), nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, 0u);
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, other), SQL_SUCCESS);
    EXPECT_EQ(SQLSetStmtAttr(hStmt, 30, (SQLPOINTER)&Notified::Callback, SQL_IS_POINTER), SQL_SUCCESS) << "this connection is older";
    ReallocStmt();
}
#endif

TEST_F(NotificationTest, Connection) {
    ASSERT_NO_FATAL_FAILURE(CreateGate());
    for (const char* event : {"CONNECT", "DISCONNECT", "TRANSACTION COMMIT"}) ASSERT_NO_FATAL_FAILURE(GateTrigger(event));
    ASSERT_TRUE(SQL_SUCCEEDED(RunGated(notified, [&] { return StartConnect(dbc); }))) << Error(dbc);
    EXPECT_EQ(notified.stillExecuting, 1);
    EXPECT_NE(notified.thread, std::this_thread::get_id());
    ASSERT_EQ(ManualCommit(dbc), SQL_SUCCESS);
    EXPECT_EQ(Run(dbc, "SELECT 1 FROM RDB$DATABASE"), "1");
    EXPECT_EQ(RunGated(notified, [&] { return driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT); }), SQL_SUCCESS) << Error(dbc);
    EXPECT_EQ(RunGated(notified, [&] { return driver.SQLDisconnect(dbc); }), SQL_SUCCESS) << Error(dbc);
    EXPECT_EQ(notified.stillExecuting, 3);
    EXPECT_EQ(notified.calls, 3);
    EXPECT_EQ(notified.notLast, 0);
}

TEST_F(NotificationTest, StatementFunctions) {
    ASSERT_NO_FATAL_FAILURE(CreateGate());
    ASSERT_TRUE(SQL_SUCCEEDED(ConnectNotified())) << Error(dbc);
    Notified target;
    SQLHSTMT stmt = NewStatement(target);
    auto error = [&] { return Error(stmt, SQL_HANDLE_STMT); };

    std::string sql = "EXECUTE BLOCK AS BEGIN " + PASS_GATE + "END";
    EXPECT_EQ(RunGated(target, [&] { return driver.SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS); }), SQL_SUCCESS) << error();
    EXPECT_EQ(target.stillExecuting, 1);

    // The row has to pass the gate, in SQLExecute or in SQLFetch
    sql = "EXECUTE BLOCK RETURNS (R INTEGER) AS BEGIN " + PASS_GATE + "R = 5; SUSPEND; END";
    ASSERT_EQ(target.Run([&] { return driver.SQLPrepare(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS); }), SQL_SUCCESS) << error();
    const int before = target.stillExecuting;
    CloseGate();
    ASSERT_EQ(target.Run([&] { return driver.SQLExecute(stmt); }, [this] { OpenGate(); }), SQL_SUCCESS) << error();
    ASSERT_EQ(target.Run([&] { return driver.SQLFetch(stmt); }, [this] { OpenGate(); }), SQL_SUCCESS) << error();
    EXPECT_GT(target.stillExecuting, before);
    OpenGate();
    SQLINTEGER value = 0;
    ASSERT_EQ(target.Run([&] { return driver.SQLGetData(stmt, 1, SQL_C_SLONG, &value, 0, nullptr); }), SQL_SUCCESS) << error();
    EXPECT_EQ(value, 5);
    EXPECT_EQ(target.Run([&] { return driver.SQLFetch(stmt); }), SQL_NO_DATA) << error();
    EXPECT_EQ(driver.SQLFreeStmt(stmt, SQL_CLOSE), SQL_SUCCESS);

    // Errors and catalogs
    EXPECT_EQ(target.Run([&] { return driver.SQLExecDirect(stmt, (SQLCHAR*)"NONSENSE", SQL_NTS); }), SQL_ERROR);
    EXPECT_EQ(State(stmt, SQL_HANDLE_STMT), "42000");
    EXPECT_EQ(target.Run([&] { return driver.SQLTables(stmt, NULL, 0, NULL, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, NULL, 0); }),
              SQL_SUCCESS) << error();
    EXPECT_EQ(target.Run([&] { return driver.SQLFetch(stmt); }), SQL_SUCCESS) << error();
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    EXPECT_EQ(target.calls, target.stillExecuting);
}

TEST_F(NotificationTest, CancelNotifiesToo) {
    ASSERT_TRUE(SQL_SUCCEEDED(ConnectNotified())) << Error(dbc);
    Notified target;
    SQLHSTMT stmt = NewStatement(target);
    const char* endless = "EXECUTE BLOCK AS DECLARE I BIGINT = 0; BEGIN WHILE (1 = 1) DO I = I + 1; END";
    std::promise<void> running;
    std::thread canceller([&] {
        EXPECT_EQ(running.get_future().wait_for(std::chrono::seconds(30)), std::future_status::ready)
            << "the driver waited instead of returning SQL_STILL_EXECUTING";
        std::this_thread::sleep_for(std::chrono::milliseconds(200));    // until the server executes it
        driver.SQLCancelHandle(SQL_HANDLE_STMT, stmt);
    });
    EXPECT_EQ(target.Run([&] { return driver.SQLExecDirect(stmt, (SQLCHAR*)endless, SQL_NTS); }, [&] { running.set_value(); }), SQL_ERROR);
    canceller.join();
    EXPECT_EQ(State(stmt, SQL_HANDLE_STMT), "HY008");
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    EXPECT_EQ(target.calls, 1);
}

TEST_F(NotificationTest, WithoutACallbackNobodyIsNotified) {
    ASSERT_NO_FATAL_FAILURE(CreateGate());
    ASSERT_TRUE(SQL_SUCCEEDED(ConnectNotified())) << Error(dbc);
    Notified target;
    SQLHSTMT stmt = NewStatement(target);
    ASSERT_EQ(driver.SQLSetStmtAttr(stmt, 30, NULL, SQL_IS_POINTER), SQL_SUCCESS);
    const std::string sql = "EXECUTE BLOCK AS BEGIN " + PASS_GATE + "END";
    int polls = 0;
    CloseGate();
    EXPECT_EQ(Poll([&] {
        const SQLRETURN ret = driver.SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        if (ret == SQL_STILL_EXECUTING) OpenGate();
        return ret;
    }, &polls), SQL_SUCCESS) << Error(stmt, SQL_HANDLE_STMT);
    OpenGate();
    EXPECT_GT(polls, 0);
    EXPECT_EQ(target.calls, 0);
    EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
}

// Calls that take about as long as the driver waits before it returns SQL_STILL_EXECUTING
TEST_F(NotificationTest, NoneIsLostOrTooMany) {
    ASSERT_TRUE(SQL_SUCCEEDED(ConnectNotified())) << Error(dbc);
    std::vector<Notified> targets(3);
    std::vector<std::thread> threads;
    std::vector<SQLHDBC> handles;
    for (Notified& target : targets) {
        SQLHDBC handle = NewConnection();
        ASSERT_TRUE(SQL_SUCCEEDED(Connect(handle))) << Error(handle);
        handles.push_back(handle);
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_STMT, handle, &stmt), SQL_SUCCESS);
        ASSERT_EQ(driver.SQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)SQL_ASYNC_ENABLE_ON, 0), SQL_SUCCESS);
        ASSERT_EQ(driver.SQLSetStmtAttr(stmt, 30, (SQLPOINTER)&Notified::Callback, SQL_IS_POINTER), SQL_SUCCESS);
        ASSERT_EQ(driver.SQLSetStmtAttr(stmt, 31, &target, SQL_IS_POINTER), SQL_SUCCESS);
        threads.emplace_back([&target, stmt, this] {
            for (int n = 0; n < 150; ++n) {
                const std::string sql = "EXECUTE BLOCK AS DECLARE I INTEGER = 0; BEGIN WHILE (I < " +
                                        std::to_string(n * 97 % 9000) + ") DO I = I + 1; END";
                EXPECT_EQ(target.Run([&] { return driver.SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS); }), SQL_SUCCESS)
                    << Error(stmt, SQL_HANDLE_STMT);
            }
            EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (Notified& target : targets) EXPECT_EQ(target.calls, target.stillExecuting);
    for (SQLHDBC handle : handles) {
        EXPECT_EQ(Poll([&] { return driver.SQLDisconnect(handle); }), SQL_SUCCESS) << Error(handle);
        EXPECT_EQ(driver.SQLFreeHandle(SQL_HANDLE_DBC, handle), SQL_SUCCESS);
    }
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

// Events, which the driver manager sets when the driver notifies it
TEST_F(AsyncConnectionTest, WindowsEvents) {
    ASSERT_NO_FATAL_FAILURE(SlowTrigger("CONNECT"));
    HANDLE connected = CreateEventA(NULL, FALSE, FALSE, NULL), executed = CreateEventA(NULL, FALSE, FALSE, NULL);
    SQLHENV environment = SQL_NULL_HENV;
    SQLHDBC connection = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &environment), SQL_SUCCESS);
    ASSERT_EQ(SQLSetEnvAttr(environment, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3_80, 0), SQL_SUCCESS);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, environment, &connection), SQL_SUCCESS);
    auto complete = [](SQLSMALLINT type, SQLHANDLE handle, HANDLE event, SQLRETURN ret) {
        if (ret != SQL_STILL_EXECUTING) return ret;
        EXPECT_EQ(WaitForSingleObject(event, 60000), (DWORD)WAIT_OBJECT_0) << "no notification";
        RETCODE result = SQL_ERROR;
        EXPECT_EQ(SQLCompleteAsync(type, handle, &result), SQL_SUCCESS) << GetOdbcError(type, handle);
        return (SQLRETURN)result;
    };
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(connection, SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE,
                                                (SQLPOINTER)SQL_ASYNC_DBC_ENABLE_ON, SQL_IS_UINTEGER)))
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(connection, SQL_ATTR_ASYNC_DBC_EVENT, connected, SQL_IS_POINTER)))
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    const std::string text = GetConnectionString();
    SQLRETURN ret = SQLDriverConnect(connection, NULL, (SQLCHAR*)text.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(ret, SQL_STILL_EXECUTING) << GetOdbcError(SQL_HANDLE_DBC, connection);
    ASSERT_TRUE(SQL_SUCCEEDED(complete(SQL_HANDLE_DBC, connection, connected, ret))) << GetOdbcError(SQL_HANDLE_DBC, connection);

    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, connection, &stmt), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)SQL_ASYNC_ENABLE_ON, SQL_IS_UINTEGER)))
        << GetOdbcError(SQL_HANDLE_STMT, stmt);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_STMT_EVENT, executed, SQL_IS_POINTER)))
        << GetOdbcError(SQL_HANDLE_STMT, stmt);
    const std::string slow =
        "EXECUTE BLOCK RETURNS (N INTEGER) AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
        "WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < 200) DO BEGIN END N = 5; SUSPEND; END";
    ASSERT_TRUE(SQL_SUCCEEDED(complete(SQL_HANDLE_STMT, stmt, executed, SQLExecDirect(stmt, (SQLCHAR*)slow.c_str(), SQL_NTS))))
        << GetOdbcError(SQL_HANDLE_STMT, stmt);
    ASSERT_TRUE(SQL_SUCCEEDED(complete(SQL_HANDLE_STMT, stmt, executed, SQLFetch(stmt)))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
    SQLINTEGER value = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(complete(SQL_HANDLE_STMT, stmt, executed, SQLGetData(stmt, 1, SQL_C_SLONG, &value, 0, NULL))));
    EXPECT_EQ(value, 5);
    EXPECT_EQ(complete(SQL_HANDLE_STMT, stmt, executed, SQLFetch(stmt)), SQL_NO_DATA) << GetOdbcError(SQL_HANDLE_STMT, stmt);
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
    EXPECT_EQ(complete(SQL_HANDLE_DBC, connection, connected, SQLEndTran(SQL_HANDLE_DBC, connection, SQL_COMMIT)), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    EXPECT_EQ(complete(SQL_HANDLE_DBC, connection, connected, SQLDisconnect(connection)), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_DBC, connection);
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_DBC, connection), SQL_SUCCESS);
    EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_ENV, environment), SQL_SUCCESS);
    CloseHandle(connected);
    CloseHandle(executed);
}
#endif
