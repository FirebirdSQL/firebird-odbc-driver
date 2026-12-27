// tests/test_cancel_timeout.cpp - SQLCancel and SQL_ATTR_QUERY_TIMEOUT
//
// Both interrupt the server through the connection, so the tests check above
// all what is interrupted and what is not: a fetch as well as an execution,
// the statement that was meant and no other, and nothing after the call ended.

#include "test_helpers.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#ifndef _WIN32
#include <dlfcn.h>
#endif

using Clock = std::chrono::steady_clock;

class CancelTimeoutTest : public OdbcConnectedTest {
protected:
    // Work without end, all of it done by the execution ...
    static constexpr const char* ENDLESS_BLOCK =
        "EXECUTE BLOCK AS DECLARE I BIGINT = 0; BEGIN WHILE (1 = 1) DO I = I + 1; END";
    // ... and by the first fetch
    static constexpr const char* ENDLESS_SELECT =
        "SELECT COUNT(*) FROM RDB$FIELDS A CROSS JOIN RDB$FIELDS B CROSS JOIN RDB$FIELDS C "
        "CROSS JOIN RDB$FIELDS D CROSS JOIN RDB$FIELDS E";

    std::vector<std::thread> threads;
    std::atomic<bool> returned{false};  // the threads must stop calling SQLCancel
    SQLHSTMT other = SQL_NULL_HSTMT;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (hDbc) SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &other);
    }
    void TearDown() override {
        JoinAll();
        if (other) SQLFreeHandle(SQL_HANDLE_STMT, other);
        OdbcConnectedTest::TearDown();
    }

    static double Since(Clock::time_point start) {
        return std::chrono::duration<double>(Clock::now() - start).count();
    }
    static SQLRETURN Exec(SQLHSTMT stmt, const char* sql) {
        return SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS);
    }
    static void SetTimeout(SQLHSTMT stmt, SQLULEN seconds) {
        ASSERT_EQ(SQLSetStmtAttr(stmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)seconds, 0), SQL_SUCCESS);
    }
    void SetConnectionTimeout(SQLULEN seconds) {
        ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, (SQLPOINTER)seconds, SQL_IS_UINTEGER), SQL_SUCCESS);
        SQLUINTEGER value = 999;
        ASSERT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, &value, 0, nullptr), SQL_SUCCESS);
        ASSERT_EQ(value, seconds);
    }
    static SQLULEN GetTimeout(SQLHSTMT stmt) {
        SQLULEN seconds = 999;
        EXPECT_EQ(SQLGetStmtAttr(stmt, SQL_ATTR_QUERY_TIMEOUT, &seconds, 0, nullptr), SQL_SUCCESS);
        return seconds;
    }
    // Calls SQLCancel later, and again for as long as the statement has not
    // returned: the first call can come before the statement has started
    void CancelLater(SQLHSTMT stmt, int ms) {
        returned = false;
        threads.emplace_back([this, stmt, ms] {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            for (int i = 0; i < 100 && !returned; ++i) {
                SQLCancel(stmt);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
    }
    void JoinAll() {
        returned = true;
        for (auto& t : threads) t.join();
        threads.clear();
    }
    // Work that ends by itself after some time, however slow the machine is
    static std::string WorkFor(int ms) {
        return "EXECUTE BLOCK AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
               "WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < " + std::to_string(ms) + ") DO BEGIN END END";
    }

    typedef SQLRETURN (SQL_API *CancelFunction)(SQLHSTMT);

    // The driver's own SQLCancel, and in stmt the driver's own handle
    CancelFunction DriverCancel(SQLHSTMT& stmt) {
        return (CancelFunction)DriverFunction(stmt, "SQLCancel");
    }

    void* DriverFunction(SQLHSTMT& stmt, const char* name) {
        if (!SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &stmt, sizeof(stmt), nullptr)) || !stmt)
            return nullptr;
        // The handle is an object of the driver with virtual functions, so its
        // first pointer leads into the driver's library
        void* inDriver = *(void**)stmt;
#ifdef _WIN32
        HMODULE library = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCSTR)inDriver, &library))
            return nullptr;
        return (void*)GetProcAddress(library, name);
#else
        Dl_info info;
        if (!dladdr(inDriver, &info)) return nullptr;
        void* library = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        return library ? dlsym(library, name) : nullptr;
#endif
    }

    // Between two calls SQLCancel can also move the driver manager to a state in
    // which it refuses the next fetch itself
    static bool IsCancelled(const std::string& state) {
        return state == "HY008" || state == "HY010" || state == "24000";
    }
    int QueryInt(SQLHSTMT stmt, const char* sql) {
        SQLINTEGER value = -1;
        SQLLEN ind = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(Exec(stmt, sql))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLFetch(stmt))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLGetData(stmt, 1, SQL_C_SLONG, &value, 0, &ind);
        SQLFreeStmt(stmt, SQL_CLOSE);
        return value;
    }
};

// ===== The attribute =====

TEST_F(CancelTimeoutTest, AttributeRoundTrip) {
    EXPECT_EQ(GetTimeout(hStmt), 0u);
    for (SQLULEN seconds : {(SQLULEN)5, (SQLULEN)3600, (SQLULEN)0}) {
        SetTimeout(hStmt, seconds);
        EXPECT_EQ(GetTimeout(hStmt), seconds);
    }
    EXPECT_EQ(GetTimeout(other), 0u) << "the attribute belongs to one statement";
}

TEST_F(CancelTimeoutTest, HugeTimeoutIsReducedAndWorks) {
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)~(SQLULEN)0, 0), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01S02");
    EXPECT_GT(GetTimeout(hStmt), 1000000u);
    EXPECT_EQ(QueryInt(hStmt, "SELECT 7 FROM RDB$DATABASE"), 7);
}

// ===== The timeout =====

TEST_F(CancelTimeoutTest, TimeoutStopsAnExecution) {
    SetTimeout(hStmt, 1);
    auto start = Clock::now();
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    double seconds = Since(start);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_GE(seconds, 0.95);
    EXPECT_LT(seconds, 8);
}

TEST_F(CancelTimeoutTest, TimeoutStopsAFetch) {
    SetTimeout(hStmt, 1);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, ENDLESS_SELECT))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    auto start = Clock::now();
    ASSERT_EQ(SQLFetch(hStmt), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_LT(Since(start), 8);
}

TEST_F(CancelTimeoutTest, TimeoutStopsFetchScrollAndExtendedFetch) {
    SQLINTEGER value = 0;
    SQLLEN ind = 0;
    SQLULEN rows = 0;
    SQLUSMALLINT status = 0;
    for (bool extended : {false, true}) {
        SCOPED_TRACE(extended ? "SQLExtendedFetch" : "SQLFetchScroll");
        ReallocStmt();
        SetTimeout(hStmt, 1);
        ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, ENDLESS_SELECT)));
        SQLBindCol(hStmt, 1, SQL_C_SLONG, &value, 0, &ind);
        ASSERT_EQ(extended ? SQLExtendedFetch(hStmt, SQL_FETCH_NEXT, 0, &rows, &status)
                           : SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_ERROR);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00");
    }
}

// A static cursor reads all rows while it is executed
TEST_F(CancelTimeoutTest, TimeoutStopsAStaticCursor) {
    SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)SQL_CURSOR_STATIC, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, (SQLPOINTER)SQL_SCROLLABLE, 0);
    SetTimeout(hStmt, 1);
    ASSERT_EQ(Exec(hStmt, ENDLESS_SELECT), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00");
}

TEST_F(CancelTimeoutTest, TimeoutStopsAPreparedStatementWithParameters) {
    SetTimeout(hStmt, 1);
    SQLINTEGER start = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)
        "EXECUTE BLOCK (S INTEGER = ?) AS DECLARE I BIGINT = 0; BEGIN WHILE (S = 0) DO I = I + 1; END", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &start, 0, nullptr);
    // The same prepared statement: too long, fine, too long
    for (int s : {0, 1, 0}) {
        start = s;
        SQLRETURN rc = SQLExecute(hStmt);
        if (s) {
            EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        } else {
            ASSERT_EQ(rc, SQL_ERROR);
            EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00");
        }
    }
}

TEST_F(CancelTimeoutTest, StatementAndConnectionWorkAfterATimeout) {
    SetTimeout(hStmt, 1);
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    SetTimeout(hStmt, 30);      // on a busy machine a short query can take over a second
    for (int i = 0; i < 20; ++i) {
        EXPECT_EQ(QueryInt(hStmt, "SELECT 1 FROM RDB$DATABASE"), 1);
        EXPECT_EQ(QueryInt(other, "SELECT 2 FROM RDB$DATABASE"), 2);
    }
}

// The limit is for one call. The time an application takes between two calls
// does not count, and a finished call leaves nothing behind that fires later.
TEST_F(CancelTimeoutTest, PausesBetweenCallsDoNotCount) {
    SetTimeout(hStmt, 3);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, "SELECT FIRST 4 RDB$FIELD_NAME FROM RDB$FIELDS")));
    int rows = 0;
    while (SQLFetch(hStmt) == SQL_SUCCESS) {
        ++rows;
        if (rows == 2) std::this_thread::sleep_for(std::chrono::milliseconds(3300));
    }
    EXPECT_EQ(rows, 4) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

// The limit has passed while nothing ran. A call of a statement without a limit
// that runs then must not be stopped.
TEST_F(CancelTimeoutTest, ExpiredLimitDoesNotStopAnotherStatement) {
    SetTimeout(hStmt, 3);
    EXPECT_EQ(QueryInt(hStmt, "SELECT 1 FROM RDB$DATABASE"), 1);
    auto start = Clock::now();
    while (Since(start) < 3.5)
        ASSERT_TRUE(SQL_SUCCEEDED(Exec(other,
            "EXECUTE BLOCK AS DECLARE I INTEGER = 0; BEGIN WHILE (I < 200000) DO I = I + 1; END")))
            << GetOdbcError(SQL_HANDLE_STMT, other);
}

TEST_F(CancelTimeoutTest, ChangedLimitIsUsed) {
    SetTimeout(hStmt, 60);
    EXPECT_EQ(QueryInt(hStmt, "SELECT 1 FROM RDB$DATABASE"), 1);
    SetTimeout(hStmt, 1);       // sooner than the thread would have looked
    auto start = Clock::now();
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00");
    EXPECT_LT(Since(start), 10);
    SetTimeout(hStmt, 0);       // no limit any more
    EXPECT_TRUE(SQL_SUCCEEDED(Exec(hStmt,
        WorkFor(1500).c_str())))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

// ===== SQL_ATTR_CONNECTION_TIMEOUT, a limit for all statements of the connection =====

TEST_F(CancelTimeoutTest, ConnectionTimeoutStopsEveryStatement) {
    SetConnectionTimeout(1);
    for (SQLHSTMT stmt : {hStmt, other}) {
        auto start = Clock::now();
        ASSERT_EQ(Exec(stmt, ENDLESS_BLOCK), SQL_ERROR);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "HYT01") << GetOdbcError(SQL_HANDLE_STMT, stmt);
        EXPECT_GE(Since(start), 0.95);
        EXPECT_LT(Since(start), 8);
        EXPECT_EQ(QueryInt(stmt, "SELECT 1 FROM RDB$DATABASE"), 1);
    }
    SetConnectionTimeout(0);
    EXPECT_TRUE(SQL_SUCCEEDED(Exec(hStmt, WorkFor(1500).c_str()))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

TEST_F(CancelTimeoutTest, TheShorterLimitCounts) {
    SetConnectionTimeout(60);
    SetTimeout(hStmt, 1);
    auto start = Clock::now();
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_LT(Since(start), 8);

    SetConnectionTimeout(1);
    SetTimeout(hStmt, 60);
    start = Clock::now();
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT01") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_LT(Since(start), 8);
    EXPECT_EQ(GetTimeout(hStmt), 60u) << "the limit of the statement stays as it was set";
}

TEST_F(CancelTimeoutTest, CancelBeforeTheConnectionTimeoutIsNotATimeout) {
    SetConnectionTimeout(60);
    CancelLater(hStmt, 300);
    ASSERT_EQ(Exec(hStmt, ENDLESS_BLOCK), SQL_ERROR);
    JoinAll();
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

TEST_F(CancelTimeoutTest, HugeConnectionTimeoutIsReducedAndWorks) {
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, (SQLPOINTER)~(SQLULEN)0, SQL_IS_UINTEGER),
              SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "01S02");
    EXPECT_EQ(QueryInt(hStmt, "SELECT 7 FROM RDB$DATABASE"), 7);
}

TEST_F(CancelTimeoutTest, CatalogFunctionsWorkWithALimit) {
    SetTimeout(hStmt, 30);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLTables(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, nullptr, 0)))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
}

// ===== SQLCancel =====

TEST_F(CancelTimeoutTest, CancelStopsAnExecution) {
    CancelLater(hStmt, 300);
    SQLRETURN rc = Exec(hStmt, ENDLESS_BLOCK);
    returned = true;
    ASSERT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    JoinAll();
    EXPECT_EQ(QueryInt(hStmt, "SELECT 3 FROM RDB$DATABASE"), 3);
}

TEST_F(CancelTimeoutTest, CancelStopsAFetch) {
    ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, ENDLESS_SELECT)));
    CancelLater(hStmt, 300);
    SQLRETURN rc = SQLFetch(hStmt);
    returned = true;
    ASSERT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    JoinAll();
    EXPECT_EQ(QueryInt(hStmt, "SELECT 3 FROM RDB$DATABASE"), 3);
}

// SQLCancel comes first although there is a limit: not a timeout
TEST_F(CancelTimeoutTest, CancelBeforeTheLimitIsNotATimeout) {
    SetTimeout(hStmt, 30);
    CancelLater(hStmt, 300);
    SQLRETURN rc = Exec(hStmt, ENDLESS_BLOCK);
    returned = true;
    ASSERT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008");
}

// Cancelling a statement that does nothing must not stop another one that
// works on the same connection
TEST_F(CancelTimeoutTest, CancelLeavesOtherStatementsAlone) {
    EXPECT_EQ(QueryInt(other, "SELECT 1 FROM RDB$DATABASE"), 1);
    int cancels = 0;
    threads.emplace_back([&] {
        while (!returned) {
            SQLCancel(other);
            ++cancels;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    SQLRETURN rc = Exec(hStmt,
        WorkFor(1000).c_str());
    returned = true;
    JoinAll();
    EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_GT(cancels, 1);
}

TEST_F(CancelTimeoutTest, CancelOnAnIdleStatementHasNoLaterEffect) {
    for (int i = 0; i < 20; ++i) {
        ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
        ASSERT_EQ(QueryInt(hStmt, "SELECT 5 FROM RDB$DATABASE"), 5);
        ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
        ASSERT_EQ(QueryInt(other, "SELECT 6 FROM RDB$DATABASE"), 6);
    }
}

// Between two fetches: the application asked to stop, so no more rows come
TEST_F(CancelTimeoutTest, CancelEndsAnOpenCursor) {
    ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, "SELECT FIRST 10 RDB$FIELD_NAME FROM RDB$FIELDS")));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
    ASSERT_EQ(SQLFetch(hStmt), SQL_ERROR);
    EXPECT_TRUE(IsCancelled(GetSqlState(SQL_HANDLE_STMT, hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    EXPECT_EQ(QueryInt(hStmt, "SELECT 4 FROM RDB$DATABASE"), 4);
}

TEST_F(CancelTimeoutTest, CancelledWorkIsUndoneInAutocommitMode) {
    TempTable table(this, "ODBC_TEST_CANCEL", "ID INTEGER");
    CancelLater(hStmt, 300);
    SQLRETURN rc = Exec(hStmt,
        "EXECUTE BLOCK AS BEGIN INSERT INTO ODBC_TEST_CANCEL VALUES (1); WHILE (1 = 1) DO BEGIN END END");
    returned = true;
    ASSERT_EQ(rc, SQL_ERROR);
    JoinAll();
    EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CANCEL"), 0);
}

TEST_F(CancelTimeoutTest, EarlierWorkOfTheTransactionIsKept) {
    TempTable table(this, "ODBC_TEST_CANCEL", "ID INTEGER");
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec(hStmt, "INSERT INTO ODBC_TEST_CANCEL VALUES (1)")));
    SetTimeout(hStmt, 1);
    ASSERT_EQ(Exec(hStmt,
        "EXECUTE BLOCK AS BEGIN INSERT INTO ODBC_TEST_CANCEL VALUES (2); WHILE (1 = 1) DO BEGIN END END"), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT)));
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
    EXPECT_EQ(QueryInt(other, "SELECT SUM(ID) FROM ODBC_TEST_CANCEL"), 1);
}

// After SQL_NEED_DATA nothing runs: SQLCancel gives up the execution
TEST_F(CancelTimeoutTest, CancelGivesUpDataAtExecution) {
    TempTable table(this, "ODBC_TEST_CANCEL", "ID INTEGER");
    ReallocStmt();
    SQLINTEGER id = 0;
    SQLLEN ind = SQL_DATA_AT_EXEC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_CANCEL VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, &ind);
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
    EXPECT_EQ(SQLParamData(hStmt, &token), SQL_ERROR);

    SQLINTEGER value = 42;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(QueryInt(other, "SELECT SUM(ID) FROM ODBC_TEST_CANCEL"), 42);
    EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CANCEL"), 1);
}

// ===== SQLCancelHandle =====

class CancelHandleTest : public CancelTimeoutTest {
protected:
    typedef SQLRETURN (SQL_API *CancelHandleFunction)(SQLSMALLINT, SQLHANDLE);
    CancelHandleFunction cancelHandle = nullptr;
    SQLHSTMT driverStmt = SQL_NULL_HSTMT;   // the driver's own handles
    SQLHDBC driverDbc = SQL_NULL_HDBC;

    void SetUp() override {
        CancelTimeoutTest::SetUp();
        if (::testing::Test::IsSkipped()) return;
        driverStmt = hStmt;
        cancelHandle = (CancelHandleFunction)DriverFunction(driverStmt, "SQLCancelHandle");
        ASSERT_NE(cancelHandle, nullptr) << "the driver has no SQLCancelHandle";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HDBC, &driverDbc, sizeof(driverDbc), nullptr)));
    }
    void CancelHandleLater(SQLSMALLINT type, SQLHANDLE handle) {
        returned = false;
        threads.emplace_back([this, type, handle] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            for (int i = 0; i < 100 && !returned; ++i) {
                EXPECT_EQ(cancelHandle(type, handle), SQL_SUCCESS);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
    }
};

TEST_F(CancelHandleTest, StatementStopsLikeWithSQLCancel) {
    CancelHandleLater(SQL_HANDLE_STMT, driverStmt);
    SQLRETURN rc = Exec(hStmt, ENDLESS_BLOCK);
    returned = true;
    ASSERT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    JoinAll();
    EXPECT_EQ(QueryInt(hStmt, "SELECT 3 FROM RDB$DATABASE"), 3);
}

// A program may cancel its connection at any time; the statements of it go on
TEST_F(CancelHandleTest, ConnectionStopsNoStatement) {
    CancelHandleLater(SQL_HANDLE_DBC, driverDbc);
    SQLRETURN rc = Exec(hStmt, WorkFor(900).c_str());
    returned = true;
    EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    JoinAll();
    EXPECT_EQ(QueryInt(hStmt, "SELECT 3 FROM RDB$DATABASE"), 3);
}

TEST_F(CancelHandleTest, GivesUpDataAtExecution) {
    SQLINTEGER id = 0;
    SQLLEN ind = SQL_DATA_AT_EXEC;
    SQLPOINTER token = nullptr;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, &ind);
    ASSERT_EQ(Exec(hStmt, "SELECT CAST(? AS INTEGER) FROM RDB$DATABASE"), SQL_NEED_DATA);
    ASSERT_EQ(cancelHandle(SQL_HANDLE_STMT, driverStmt), SQL_SUCCESS);
    EXPECT_EQ(SQLParamData(hStmt, &token), SQL_ERROR);
}

TEST_F(CancelHandleTest, OtherHandlesAreInvalid) {
    for (SQLSMALLINT type : {(SQLSMALLINT)SQL_HANDLE_ENV, (SQLSMALLINT)SQL_HANDLE_DESC, (SQLSMALLINT)99})
        EXPECT_EQ(cancelHandle(type, driverDbc), SQL_INVALID_HANDLE) << type;
}

// Programs and driver managers ask for it by number
TEST_F(CancelHandleTest, IsReportedAsSupported) {
    typedef SQLRETURN (SQL_API *GetFunctions)(SQLHDBC, SQLUSMALLINT, SQLUSMALLINT*);
    auto get = (GetFunctions)DriverFunction(driverStmt = hStmt, "SQLGetFunctions");
    ASSERT_NE(get, nullptr);
    SQLUSMALLINT all[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE] = {}, one = SQL_FALSE;
    ASSERT_EQ(get(driverDbc, SQL_API_ODBC3_ALL_FUNCTIONS, all), SQL_SUCCESS);
    EXPECT_TRUE(SQL_FUNC_EXISTS(all, 1550));
    EXPECT_FALSE(SQL_FUNC_EXISTS(all, 1551));   // SQLCompleteAsync
    ASSERT_EQ(get(driverDbc, 1550, &one), SQL_SUCCESS);
    EXPECT_EQ(one, SQL_TRUE);
}

// SQLCancel at any moment of many short calls: each call succeeds or reports
// HY008, the timer thread is in use too, and the connection stays usable
TEST_F(CancelTimeoutTest, CancelAtAnyMoment) {
    // unixODBC's own SQLCancel clears the statement's messages without a lock, which
    // is not safe while another thread uses them. So call the driver's function.
    SQLHSTMT driverStmt = hStmt;
    CancelFunction driverCancel = DriverCancel(driverStmt);
    if (!driverCancel) GTEST_SKIP() << "the driver's SQLCancel cannot be reached";

    SetTimeout(hStmt, 30);
    threads.emplace_back([&] {
        for (int i = 0; !returned; ++i) {
            driverCancel(driverStmt);
            std::this_thread::sleep_for(std::chrono::microseconds(i * 37 % 1500));
        }
    });
    int cancelled = 0, fine = 0;
    auto start = Clock::now();
    while (Since(start) < 2) {
        SQLRETURN rc = Exec(hStmt, "SELECT RDB$FIELD_NAME FROM RDB$FIELDS");
        while (rc == SQL_SUCCESS) rc = SQLFetch(hStmt);
        if (rc == SQL_ERROR) {
            ASSERT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            ++cancelled;
        } else {
            ++fine;
        }
        SQLFreeStmt(hStmt, SQL_CLOSE);
    }
    JoinAll();
    EXPECT_GT(cancelled, 0);
    EXPECT_GT(cancelled + fine, 10);
    EXPECT_EQ(QueryInt(hStmt, "SELECT 8 FROM RDB$DATABASE"), 8);
    EXPECT_EQ(QueryInt(other, "SELECT 9 FROM RDB$DATABASE"), 9);
}

// The timer thread ends with its statement
TEST_F(CancelTimeoutTest, ManyStatementsWithALimit) {
    for (int i = 0; i < 50; ++i) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt)));
        SetTimeout(stmt, 20);
        ASSERT_EQ(QueryInt(stmt, "SELECT 1 FROM RDB$DATABASE"), 1);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFreeHandle(SQL_HANDLE_STMT, stmt)));
    }
}

// A parameter array can be sent to the server as one batch
class CancelBatchTest : public CancelTimeoutTest {
protected:
    enum { SETS = 5000 };
    std::vector<SQLINTEGER> ids;
    std::vector<SQLUSMALLINT> status;
    SQLULEN processed = 0;

    // From the 101st on, each set takes 20 ms
    void Prepare() {
        ReallocStmt();
        ExecDirect("CREATE TRIGGER ODBC_TEST_CBATCH_BI FOR ODBC_TEST_CBATCH BEFORE INSERT AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
                   "IF (NEW.ID >= 100) THEN WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < 20) DO BEGIN END END");
        Commit();
        ReallocStmt();
        for (int i = 0; i < SETS; ++i) ids.push_back(i);
        status.assign(SETS, 99);
        ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_CBATCH (ID) VALUES (?)", SQL_NTS), SQL_SUCCESS);
        ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids.data(), 0, nullptr), SQL_SUCCESS);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)(SQLULEN)SETS, 0), SQL_SUCCESS);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, status.data(), 0), SQL_SUCCESS);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0), SQL_SUCCESS);
    }

    // What the application is told about the sets must be what is in the table
    void CheckSets() {
        int done = 0;
        for (SQLUSMALLINT s : status) {
            EXPECT_NE(s, 99);
            done += s == SQL_PARAM_SUCCESS;
        }
        EXPECT_LT(done, (int)SETS);
        EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CBATCH"), done);
        SQLFreeStmt(other, SQL_CLOSE);

        // And the statement can be used again
        SetTimeout(hStmt, 0);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0), SQL_SUCCESS);
        for (int i = 0; i < 3; ++i) ids[i] = -i;
        ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CBATCH"), done + 3);
        SQLFreeStmt(other, SQL_CLOSE);
        ReallocStmt();
    }
};

TEST_F(CancelBatchTest, TimeoutStopsABatch) {
    TempTable table(this, "ODBC_TEST_CBATCH", "ID INTEGER");
    Prepare();
    SetTimeout(hStmt, 1);
    const auto start = Clock::now();
    ASSERT_EQ(SQLExecute(hStmt), SQL_ERROR);
    EXPECT_LT(Since(start), 30);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYT00") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    CheckSets();
}

TEST_F(CancelBatchTest, CancelStopsABatch) {
    TempTable table(this, "ODBC_TEST_CBATCH", "ID INTEGER");
    Prepare();
    CancelLater(hStmt, 500);
    const auto start = Clock::now();
    const SQLRETURN ret = SQLExecute(hStmt);
    JoinAll();
    ASSERT_EQ(ret, SQL_ERROR);
    EXPECT_LT(Since(start), 30);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    CheckSets();
}

// The cancel can come at any time, also between two sets, when the server has nothing to stop
TEST_F(CancelBatchTest, NoCancelIsLost) {
    TempTable table(this, "ODBC_TEST_CBATCH", "ID INTEGER");
    ReallocStmt();
    // unixODBC's own SQLCancel is not safe while the statement is used by another thread
    SQLHSTMT driverStmt = hStmt;
    const CancelFunction cancel = DriverCancel(driverStmt);
    if (!cancel) GTEST_SKIP() << "the driver's SQLCancel cannot be reached";
    for (int i = 0; i < SETS; ++i) ids.push_back(i);
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_CBATCH (ID) VALUES (?)", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids.data(), 0, nullptr), SQL_SUCCESS);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)(SQLULEN)SETS, 0), SQL_SUCCESS);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, (status.assign(SETS, 99), status.data()), 0), SQL_SUCCESS);

    auto start = Clock::now();
    ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS);
    const double full = Since(start);
    int stored = SETS, lost = 0;
    const int rounds = 60;

    for (int i = 0; i < rounds; ++i) {
        const double wait = full * 0.6 * i / rounds;
        Clock::time_point cancelled;
        start = Clock::now();
        std::thread canceller([&] {
            while (Since(start) < wait) std::this_thread::yield();
            cancel(driverStmt);
            cancelled = Clock::now();
        });
        const SQLRETURN ret = SQLExecute(hStmt);
        const Clock::time_point end = Clock::now();
        canceller.join();
        if (ret == SQL_ERROR)
            ASSERT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        else if (std::chrono::duration<double>(end - cancelled).count() > full / 5)
            ++lost;     // otherwise it came too late
        for (SQLUSMALLINT s : status) stored += s == SQL_PARAM_SUCCESS;
    }
    // Without the check between the sets it was every third to fifth. Over a network the
    // whole batch is on its way at once, and a short one is often done before the cancel arrives.
    if (!IsOverNetwork(hDbc)) EXPECT_LE(lost, rounds / 12);
    EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CBATCH"), stored);
    SQLFreeStmt(other, SQL_CLOSE);
    ReallocStmt();
}

// With autocommit: a statement that is reported as cancelled must not be committed by the next one
TEST_F(CancelBatchTest, CancelledInsertIsNotStored) {
    TempTable table(this, "ODBC_TEST_CBATCH", "ID INTEGER");
    ReallocStmt();
    // unixODBC's own SQLCancel is not safe while the statement is used by another thread
    SQLHSTMT driverStmt = hStmt;
    const CancelFunction cancel = DriverCancel(driverStmt);
    if (!cancel) GTEST_SKIP() << "the driver's SQLCancel cannot be reached";
    // Every second insert takes some time, or on some machines no cancel arrives during one.
    // Over a network the driver sends none in the first 200 ms.
    const std::string duration = IsOverNetwork(hDbc) ? "400" : "20";
    ExecDirect(("CREATE TRIGGER ODBC_TEST_CBATCH_BI FOR ODBC_TEST_CBATCH BEFORE INSERT AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
               "IF (NEW.ID >= 100) THEN WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < " + duration + ") DO BEGIN END END").c_str());
    Commit();
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SQLINTEGER id = 1;
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_CBATCH (ID) VALUES (?)", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, nullptr), SQL_SUCCESS);
    std::atomic<bool> stop(false);
    std::thread canceller([&] {
        while (!stop) {
            cancel(driverStmt);
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
    });
    int stored = 0, cancelled = 0;
    const auto start = Clock::now();
    while (Since(start) < 2) {
        const SQLRETURN ret = SQLExecute(hStmt);
        ret == SQL_SUCCESS ? ++stored : ++cancelled;
        id = id == 1 ? 100 : 1;
    }
    stop = true;
    canceller.join();
    ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ++stored;
    EXPECT_GT(cancelled, 0);
    EXPECT_EQ(QueryInt(other, "SELECT COUNT(*) FROM ODBC_TEST_CBATCH"), stored);
    SQLFreeStmt(other, SQL_CLOSE);
    ReallocStmt();
}
