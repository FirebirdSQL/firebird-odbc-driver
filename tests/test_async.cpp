// tests/test_async.cpp — statements that execute asynchronously, with polling (#380)

#include "test_helpers.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

class AsyncTest : public OdbcConnectedTest {
public:
    static constexpr const char* ENDLESS =
        "EXECUTE BLOCK AS DECLARE I BIGINT = 0; BEGIN WHILE (1 = 1) DO I = I + 1; END";

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (hStmt) SetAsync(hStmt, true);
    }

    void TearDown() override {
        // A failed test must not leave a statement without end
        if (HasFailure() && hStmt) {
            SQLCancel(hStmt);
            Exec(hStmt, "SELECT 1 FROM RDB$DATABASE");
        }
        OdbcConnectedTest::TearDown();
    }

    static void SetAsync(SQLHSTMT stmt, bool on) {
        ASSERT_EQ(SQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE,
                                 (SQLPOINTER)(SQLULEN)(on ? SQL_ASYNC_ENABLE_ON : SQL_ASYNC_ENABLE_OFF), 0), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, stmt);
    }

    // Calls the function until it is done
    template <typename F>
    static SQLRETURN Wait(F function, int* polls = nullptr) {
        const auto end = Clock::now() + std::chrono::seconds(60);
        SQLRETURN ret;
        int count = 0;
        while ((ret = function()) == SQL_STILL_EXECUTING && Clock::now() < end) ++count;
        if (polls) *polls = count;
        return ret;
    }
    static SQLRETURN Exec(SQLHSTMT stmt, const std::string& sql, int* polls = nullptr) {
        return Wait([&] { return SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS); }, polls);
    }
    static std::string WorkFor(int ms) {
        return "EXECUTE BLOCK AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
               "WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < " + std::to_string(ms) + ") DO BEGIN END END";
    }
    // A query whose first fetch takes 300 ms, whatever the speed of the computer
    static std::string SlowRows(const std::string& end) {
        return "EXECUTE BLOCK RETURNS (N INTEGER) AS DECLARE T TIMESTAMP = 'NOW'; BEGIN N = 1; "
               "WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < 300) DO BEGIN END " + end + " END";
    }
    static std::string Error(SQLHSTMT stmt) { return GetOdbcError(SQL_HANDLE_STMT, stmt); }
    static std::string State(SQLHSTMT stmt) { return GetSqlState(SQL_HANDLE_STMT, stmt); }

    // All rows as text
    static std::string ReadAll(SQLHSTMT stmt, const std::string& sql) {
        std::string result;
        if (!SQL_SUCCEEDED(Exec(stmt, sql))) return "error: " + Error(stmt);
        SQLSMALLINT columns = 0;
        SQLNumResultCols(stmt, &columns);
        SQLRETURN ret;
        while (SQL_SUCCEEDED(ret = Wait([&] { return SQLFetch(stmt); }))) {
            for (SQLUSMALLINT c = 1; c <= columns; ++c) {
                char part[200];
                SQLLEN length = 0;
                SQLRETURN got;
                while (SQL_SUCCEEDED(got = Wait([&] { return SQLGetData(stmt, c, SQL_C_CHAR, part, sizeof(part), &length); }))) {
                    result += length == SQL_NULL_DATA ? "<null>" : part;
                    if (got == SQL_SUCCESS) break;
                }
                result += got == SQL_ERROR ? "error: " + Error(stmt) : "|";
            }
            result += "\n";
        }
        if (ret != SQL_NO_DATA) result += "error: " + Error(stmt);
        SQLFreeStmt(stmt, SQL_CLOSE);
        return result;
    }

    // Starts work without end. The statement is busy after this.
    void StartEndless() {
        ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)ENDLESS, SQL_NTS), SQL_STILL_EXECUTING) << Error(hStmt);
        WaitUntilItRuns();
    }
    // The thread of the statement may still have to begin, and another statement could overtake it
    static void WaitUntilItRuns() { std::this_thread::sleep_for(std::chrono::milliseconds(200)); }
    void StopEndless() {
        ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
        ASSERT_EQ(Exec(hStmt, ENDLESS), SQL_ERROR);
        EXPECT_EQ(State(hStmt), "HY008") << Error(hStmt);
    }

    // The driver's handle, for calls that a driver manager would refuse itself
    SQLHSTMT DriverStatement() {
        SQLHSTMT stmt = hStmt;
        return SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &stmt, sizeof(stmt), nullptr)) ? stmt : SQL_NULL_HSTMT;
    }
    SQLHDBC DriverConnection() {
        SQLHDBC dbc = SQL_NULL_HDBC;
        return SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HDBC, &dbc, sizeof(dbc), nullptr)) ? dbc : SQL_NULL_HDBC;
    }
};

// ===== What the driver says =====

TEST_F(AsyncTest, ModeIsStatement) {
    SQLUINTEGER mode = 99;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_ASYNC_MODE, &mode, sizeof(mode), nullptr)));
    EXPECT_EQ(mode, (SQLUINTEGER)SQL_AM_STATEMENT);
}

TEST_F(AsyncTest, StatementsTakeTheAttributeOfTheConnection) {
    auto isOn = [](SQLHSTMT stmt) {
        SQLULEN value = 99;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE, &value, 0, nullptr)));
        return value;
    };
    EXPECT_EQ(isOn(hStmt), (SQLULEN)SQL_ASYNC_ENABLE_ON);
    SetAsync(hStmt, false);
    EXPECT_EQ(isOn(hStmt), (SQLULEN)SQL_ASYNC_ENABLE_OFF);

    SQLHDBC dbc = DriverConnection();
    const auto set = DriverFunction<decltype(&SQLSetConnectAttr)>(dbc, "SQLSetConnectAttr");
    ASSERT_NE(set, nullptr);
    ASSERT_EQ(set(dbc, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)SQL_ASYNC_ENABLE_ON, SQL_IS_UINTEGER), SQL_SUCCESS);
    SQLHSTMT stmt = AllocExtraStmt();
    EXPECT_EQ(isOn(stmt), (SQLULEN)SQL_ASYNC_ENABLE_ON) << "a new statement";
    EXPECT_EQ(isOn(hStmt), (SQLULEN)SQL_ASYNC_ENABLE_ON) << "a statement that was there";
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    EXPECT_EQ(set(dbc, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)7, SQL_IS_UINTEGER), SQL_ERROR);
}

// ===== Executing =====

TEST_F(AsyncTest, SlowStatementReturnsAtOnce) {
    const std::string sql = WorkFor(1000);
    const auto start = Clock::now();
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS), SQL_STILL_EXECUTING);
    EXPECT_LT(Clock::now() - start, std::chrono::milliseconds(700));

    int polls = 0;
    EXPECT_EQ(Exec(hStmt, sql, &polls), SQL_SUCCESS) << Error(hStmt);
    EXPECT_GT(polls, 0);
    EXPECT_GE(Clock::now() - start, std::chrono::milliseconds(900));
}

TEST_F(AsyncTest, SlowPreparedExecuteAndFetch) {
    const std::string sql = SlowRows("N = 0; SUSPEND;");
    ASSERT_EQ(Wait([&] { return SQLPrepare(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS); }), SQL_SUCCESS) << Error(hStmt);
    ASSERT_EQ(Wait([&] { return SQLExecute(hStmt); }), SQL_SUCCESS) << Error(hStmt);
    int polls = 0;
    ASSERT_EQ(Wait([&] { return SQLFetch(hStmt); }, &polls), SQL_SUCCESS) << Error(hStmt);
#ifdef _WIN32  // unixODBC can't finish an asynchronous fetch, so the driver does it at once
    EXPECT_GT(polls, 0) << "the fetch does the work";
#endif
    SQLINTEGER count = -1;
    ASSERT_EQ(Wait([&] { return SQLGetData(hStmt, 1, SQL_C_SLONG, &count, 0, nullptr); }), SQL_SUCCESS);
    EXPECT_EQ(count, 0);
}

TEST_F(AsyncTest, ResultsAreTheSame) {
    const std::string queries[] = {
        "SELECT RDB$FIELD_NAME, RDB$FIELD_LENGTH, RDB$DESCRIPTION, RDB$SYSTEM_FLAG FROM RDB$FIELDS ORDER BY 1",
        "SELECT RDB$RELATION_NAME, RDB$VIEW_SOURCE FROM RDB$RELATIONS ORDER BY 1",
        "SELECT CURRENT_DATE, 1.25, CAST(NULL AS INTEGER) FROM RDB$DATABASE WHERE 1 = 0",
    };
    SQLHSTMT synchronous = AllocExtraStmt();
    for (const std::string& sql : queries) {
        const std::string expected = ReadAll(synchronous, sql);
        EXPECT_EQ(expected.find("error"), std::string::npos) << expected.substr(0, 500);
        EXPECT_EQ(ReadAll(hStmt, sql), expected);
    }
    SQLFreeHandle(SQL_HANDLE_STMT, synchronous);
}

TEST_F(AsyncTest, ErrorsArrive) {
    EXPECT_EQ(Exec(hStmt, "SELECT NOTHING FROM NOWHERE"), SQL_ERROR);
    EXPECT_EQ(State(hStmt), "42S02") << Error(hStmt);
    EXPECT_EQ(Exec(hStmt, "SELECT 1/0 FROM RDB$DATABASE"), SQL_SUCCESS);
    EXPECT_EQ(Wait([&] { return SQLFetch(hStmt); }), SQL_ERROR);
    EXPECT_NE(State(hStmt), "HY010") << Error(hStmt);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    EXPECT_EQ(ReadAll(hStmt, "SELECT 7 FROM RDB$DATABASE"), "7|\n");
}

// The statement stays usable when a slow fetch finds nothing or fails
TEST_F(AsyncTest, SlowFetchWithoutRows) {
    const std::string slow = SlowRows("");
    const std::string failing = SlowRows("N = 1 / (N - N); SUSPEND;");
    for (bool fails : {false, true}) {
        SCOPED_TRACE(fails);
        ASSERT_EQ(Exec(hStmt, fails ? failing : slow), SQL_SUCCESS) << Error(hStmt);
        ASSERT_EQ(Wait([&] { return SQLFetch(hStmt); }), fails ? SQL_ERROR : SQL_NO_DATA) << Error(hStmt);
        ASSERT_EQ(SQLFreeStmt(hStmt, SQL_CLOSE), SQL_SUCCESS) << Error(hStmt);
        EXPECT_EQ(ReadAll(hStmt, "SELECT 5 FROM RDB$DATABASE"), "5|\n");
    }
    ASSERT_EQ(Exec(hStmt, slow), SQL_SUCCESS);
    EXPECT_EQ(Wait([&] { return SQLMoreResults(hStmt); }), SQL_NO_DATA) << Error(hStmt);
}

TEST_F(AsyncTest, StatementsCanBeAllocated) {
    const std::string sql = WorkFor(300);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS), SQL_STILL_EXECUTING);
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    EXPECT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(Exec(hStmt, sql), SQL_SUCCESS) << Error(hStmt);
    EXPECT_EQ(ReadAll(stmt, "SELECT 5 FROM RDB$DATABASE"), "5|\n");
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
}

// The program can release or change its text after the first call
TEST_F(AsyncTest, TextIsCopied) {
    // Another statement keeps the connection busy, so this one has to wait before it reads the text
    SQLHSTMT other = AllocExtraStmt();
    SetAsync(other, true);
    const std::string slow = WorkFor(1000);
    ASSERT_EQ(SQLExecDirect(other, (SQLCHAR*)slow.c_str(), SQL_NTS), SQL_STILL_EXECUTING);
    WaitUntilItRuns();

    std::string sql = "SELECT 'first' FROM RDB$DATABASE";
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)&sql[0], (SQLINTEGER)sql.size()), SQL_STILL_EXECUTING);
    std::fill(sql.begin(), sql.end(), '?');
    ASSERT_EQ(Exec(hStmt, sql), SQL_SUCCESS) << Error(hStmt);
    ASSERT_EQ(Wait([&] { return SQLFetch(hStmt); }), SQL_SUCCESS);
    char text[20] = "";
    ASSERT_EQ(Wait([&] { return SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), nullptr); }), SQL_SUCCESS);
    EXPECT_STREQ(text, "first");

    EXPECT_EQ(Exec(other, slow), SQL_SUCCESS) << Error(other);
    SQLFreeHandle(SQL_HANDLE_STMT, other);
}

TEST_F(AsyncTest, WideTextAndCatalogs) {
    std::vector<SQLWCHAR> sql;
    for (const char* c = "SELECT COUNT(*) FROM RDB$DATABASE"; *c; ++c) sql.push_back((SQLWCHAR)*c);
    ASSERT_EQ(Wait([&] { return SQLExecDirectW(hStmt, sql.data(), (SQLINTEGER)sql.size()); }), SQL_SUCCESS) << Error(hStmt);
    SQLFreeStmt(hStmt, SQL_CLOSE);

    char table[] = "RDB$DATABASE";
    ASSERT_EQ(Wait([&] { return SQLColumns(hStmt, NULL, 0, NULL, 0, (SQLCHAR*)table, SQL_NTS, NULL, 0); }), SQL_SUCCESS)
        << Error(hStmt);
    int rows = 0;
    while (Wait([&] { return SQLFetch(hStmt); }) == SQL_SUCCESS) ++rows;
    EXPECT_GT(rows, 2);
}

TEST_F(AsyncTest, ParameterArraysAndDataAtExecution) {
    SetAsync(hStmt, false);
    TempTable table(this, "ODBC_ASYNC", "ID INTEGER, T BLOB SUB_TYPE TEXT");
    SetAsync(hStmt, true);

    const SQLULEN rows = 500;
    std::vector<SQLINTEGER> ids(rows);
    for (SQLULEN n = 0; n < rows; ++n) ids[n] = (SQLINTEGER)n;
    SQLULEN processed = 0;
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)rows, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids.data(), 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(Exec(hStmt, "INSERT INTO ODBC_ASYNC (ID) VALUES (?)"), SQL_SUCCESS) << Error(hStmt);
    EXPECT_EQ(processed, rows);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)1, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, nullptr, 0);

    int token = 0;
    SQLLEN length = SQL_DATA_AT_EXEC;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 0, 0, &token, 0, &length), SQL_SUCCESS);
    ASSERT_EQ(Exec(hStmt, "UPDATE ODBC_ASYNC SET T = ? WHERE ID = 3"), SQL_NEED_DATA) << Error(hStmt);
    SQLPOINTER which = nullptr;
    ASSERT_EQ(Wait([&] { return SQLParamData(hStmt, &which); }), SQL_NEED_DATA) << Error(hStmt);
    EXPECT_EQ(which, &token);
    for (int n = 0; n < 3; ++n)
        ASSERT_EQ(Wait([&] { return SQLPutData(hStmt, (SQLPOINTER)"part ", 5); }), SQL_SUCCESS) << Error(hStmt);
    ASSERT_EQ(Wait([&] { return SQLParamData(hStmt, &which); }), SQL_SUCCESS) << Error(hStmt);
    SQLFreeStmt(hStmt, SQL_RESET_PARAMS);

    EXPECT_EQ(ReadAll(hStmt, "SELECT COUNT(*), SUM(ID), MAX(CAST(T AS VARCHAR(50))) FROM ODBC_ASYNC"), "500|124750|part part part |\n");
    SetAsync(hStmt, false);
}

// One thread uses two connections at the same time
TEST_F(AsyncTest, TwoConnectionsWorkInParallel) {
    SQLHDBC dbc = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(dbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS, NULL, 0, NULL,
                                               SQL_DRIVER_NOPROMPT)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt)));
    SetAsync(stmt, true);

    // Each notes when it began and ended
    const std::string sql =
        "EXECUTE BLOCK AS DECLARE B TIMESTAMP; DECLARE E TIMESTAMP; DECLARE N INTEGER; BEGIN B = CAST('NOW' AS TIMESTAMP); E = B; "
        "WHILE (DATEDIFF(MILLISECOND FROM B TO E) < 1000) DO E = CAST('NOW' AS TIMESTAMP); "
        "N = RDB$SET_CONTEXT('USER_SESSION', 'B', DATEDIFF(MILLISECOND FROM TIMESTAMP '2020-01-01 00:00:00' TO B)); "
        "N = RDB$SET_CONTEXT('USER_SESSION', 'E', DATEDIFF(MILLISECOND FROM TIMESTAMP '2020-01-01 00:00:00' TO E)); END";
    SQLHSTMT both[2] = {hStmt, stmt};
    SQLRETURN results[2] = {SQL_STILL_EXECUTING, SQL_STILL_EXECUTING};
    const auto end = Clock::now() + std::chrono::seconds(60);
    while ((results[0] == SQL_STILL_EXECUTING || results[1] == SQL_STILL_EXECUTING) && Clock::now() < end)
        for (int n = 0; n < 2; ++n)
            if (results[n] == SQL_STILL_EXECUTING) results[n] = SQLExecDirect(both[n], (SQLCHAR*)sql.c_str(), SQL_NTS);
    EXPECT_EQ(results[0], SQL_SUCCESS) << Error(hStmt);
    EXPECT_EQ(results[1], SQL_SUCCESS) << Error(stmt);
    auto time = [](SQLHSTMT each, const std::string& name) {
        const std::string text = ReadAll(each, "SELECT RDB$GET_CONTEXT('USER_SESSION', '" + name + "') FROM RDB$DATABASE");
        return std::strtoll(text.c_str(), nullptr, 10);
    };
    EXPECT_LT(time(stmt, "B"), time(hStmt, "E")) << "the second began after the first had ended";
    EXPECT_GT(time(stmt, "B"), 0);

    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    SQLDisconnect(dbc);
    SQLFreeHandle(SQL_HANDLE_DBC, dbc);
}

// ===== While a call is executing =====

TEST_F(AsyncTest, CancelStopsIt) {
    ASSERT_NO_FATAL_FAILURE(StartEndless());
    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(ReadAll(hStmt, "SELECT 1 FROM RDB$DATABASE"), "1|\n") << "the statement can be used again";
}

TEST_F(AsyncTest, TimeLimitStopsIt) {
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)1, 0), SQL_SUCCESS);
    EXPECT_EQ(Exec(hStmt, ENDLESS), SQL_ERROR);
    EXPECT_EQ(State(hStmt), "HYT00") << Error(hStmt);
}

// The second statement waits for the first. It must not begin after it was cancelled.
TEST_F(AsyncTest, CancelledBeforeItBegins) {
    TempTable table(this, "ODBC_ASYNC_WAIT", "ID INTEGER");
    SetAsync(hStmt, true);
    SQLHSTMT other = AllocExtraStmt();
    SetAsync(other, true);
    const std::string insert = "INSERT INTO ODBC_ASYNC_WAIT VALUES (1)";

    ASSERT_NO_FATAL_FAILURE(StartEndless());
    ASSERT_EQ(SQLExecDirect(other, (SQLCHAR*)insert.c_str(), SQL_NTS), SQL_STILL_EXECUTING);
    ASSERT_EQ(SQLCancel(other), SQL_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(Exec(other, insert), SQL_ERROR);
    EXPECT_EQ(State(other), "HY008") << Error(other);
    EXPECT_EQ(ReadAll(other, "SELECT COUNT(*) FROM ODBC_ASYNC_WAIT"), "0|\n");

    SQLFreeHandle(SQL_HANDLE_STMT, other);
    SetAsync(hStmt, false);
}

// ... and must not show the status of the execution before
TEST_F(AsyncTest, CancelledBatchHasNoStatus) {
    SetAsync(hStmt, false);
    TempTable table(this, "ODBC_ASYNC_BATCH", "ID INTEGER");
    SQLHSTMT other = AllocExtraStmt();
    SetAsync(other, true);
    SQLINTEGER ids[3] = {1, 2, 3};
    SQLUSMALLINT status[3] = {};
    SQLULEN processed = 0;
    SQLSetStmtAttr(other, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0);
    SQLSetStmtAttr(other, SQL_ATTR_PARAM_STATUS_PTR, status, 0);
    SQLSetStmtAttr(other, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    ASSERT_EQ(SQLBindParameter(other, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(Wait([&] { return SQLPrepare(other, (SQLCHAR*)"INSERT INTO ODBC_ASYNC_BATCH VALUES (?)", SQL_NTS); }), SQL_SUCCESS);
    ASSERT_EQ(Wait([&] { return SQLExecute(other); }), SQL_SUCCESS) << Error(other);
    EXPECT_EQ(processed, 3u);
    EXPECT_EQ(status[2], SQL_PARAM_SUCCESS);

    SetAsync(hStmt, true);
    ASSERT_NO_FATAL_FAILURE(StartEndless());
    ASSERT_EQ(SQLExecute(other), SQL_STILL_EXECUTING);
    ASSERT_EQ(SQLCancel(other), SQL_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(Wait([&] { return SQLExecute(other); }), SQL_ERROR);
    EXPECT_EQ(State(other), "HY008") << Error(other);
    EXPECT_EQ(processed, 0u);
    for (SQLUSMALLINT each : status) EXPECT_EQ(each, SQL_PARAM_UNUSED);
    SQLFreeHandle(SQL_HANDLE_STMT, other);
    SetAsync(hStmt, false);
}

TEST_F(AsyncTest, OtherFunctionsAreRefused) {
    ASSERT_NO_FATAL_FAILURE(StartEndless());
    SQLINTEGER value = 0;
    EXPECT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, &value, 0, NULL), SQL_ERROR);
    EXPECT_EQ(State(hStmt), "HY010");
    EXPECT_EQ(SQLFetch(hStmt), SQL_ERROR);
    EXPECT_EQ(SQLFreeStmt(hStmt, SQL_CLOSE), SQL_ERROR);
    EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT), SQL_ERROR);
    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
}

// The same without a driver manager, which refuses most of these calls itself
TEST_F(AsyncTest, DriverRefusesOtherFunctions) {
    SQLHSTMT stmt = DriverStatement();
    SQLHDBC dbc = DriverConnection();
    ASSERT_NE(stmt, nullptr);
    ASSERT_NE(dbc, nullptr);
#define DRIVER(name) const auto drv##name = DriverFunction<decltype(&name)>(dbc, #name); ASSERT_NE(drv##name, nullptr)
    DRIVER(SQLBindCol); DRIVER(SQLFetch); DRIVER(SQLNumResultCols); DRIVER(SQLFreeStmt); DRIVER(SQLFreeHandle);
    DRIVER(SQLGetDiagRec); DRIVER(SQLEndTran); DRIVER(SQLDisconnect); DRIVER(SQLGetInfo); DRIVER(SQLSetStmtAttr);
#undef DRIVER
    auto state = [&](SQLSMALLINT type, SQLHANDLE handle) {
        SQLCHAR text[6] = "", message[200] = "";
        SQLINTEGER native = 0;
        SQLSMALLINT length = 0;
        const SQLRETURN ret = drvSQLGetDiagRec(type, handle, 1, text, &native, message, sizeof(message), &length);
        return ret == SQL_NO_DATA ? std::string("none") : std::string((char*)text);
    };

    ASSERT_NO_FATAL_FAILURE(StartEndless());
    EXPECT_EQ(state(SQL_HANDLE_STMT, stmt), "none");
    SQLINTEGER value = 0;
    SQLSMALLINT columns = 0;
    const auto start = Clock::now();
    EXPECT_EQ(drvSQLBindCol(stmt, 1, SQL_C_SLONG, &value, 0, NULL), SQL_ERROR);
    EXPECT_EQ(state(SQL_HANDLE_STMT, stmt), "HY010");
    EXPECT_EQ(drvSQLFetch(stmt), SQL_ERROR);
    EXPECT_EQ(state(SQL_HANDLE_STMT, stmt), "HY010");
    EXPECT_EQ(drvSQLNumResultCols(stmt, &columns), SQL_ERROR);
    EXPECT_EQ(drvSQLFreeStmt(stmt, SQL_CLOSE), SQL_ERROR);
    EXPECT_EQ(drvSQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_ERROR);
    EXPECT_EQ(drvSQLSetStmtAttr(stmt, SQL_ATTR_ASYNC_ENABLE, (SQLPOINTER)SQL_ASYNC_ENABLE_OFF, 0), SQL_ERROR);
    EXPECT_EQ(state(SQL_HANDLE_DBC, dbc), "none");
    EXPECT_EQ(drvSQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT), SQL_ERROR);
    EXPECT_EQ(state(SQL_HANDLE_DBC, dbc), "HY010");
    EXPECT_EQ(drvSQLGetInfo(dbc, SQL_ASYNC_MODE, &value, sizeof(value), nullptr), SQL_ERROR);
    EXPECT_EQ(drvSQLDisconnect(dbc), SQL_ERROR);
    EXPECT_EQ(drvSQLFreeHandle(SQL_HANDLE_DBC, dbc), SQL_ERROR);
    EXPECT_LT(Clock::now() - start, std::chrono::seconds(5)) << "none of them may wait for the statement";

    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(ReadAll(hStmt, "SELECT 1 FROM RDB$DATABASE"), "1|\n");
}

// SQLEndTran for the environment would have to wait, too
TEST_F(AsyncTest, EnvironmentCannotEndTheTransaction) {
    ASSERT_NO_FATAL_FAILURE(StartEndless());
    EXPECT_EQ(SQLEndTran(SQL_HANDLE_ENV, hEnv, SQL_COMMIT), SQL_ERROR);
    ASSERT_NO_FATAL_FAILURE(StopEndless());
    EXPECT_EQ(SQLEndTran(SQL_HANDLE_ENV, hEnv, SQL_COMMIT), SQL_SUCCESS);
}

// Cancels at random moments, also when the call has just ended
TEST_F(AsyncTest, CancelAtAnyMoment) {
    int cancelled = 0;
    for (int n = 0; n < 150; ++n) {
        const std::string sql = WorkFor(n % 5);
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        if (ret == SQL_STILL_EXECUTING) {
            std::this_thread::sleep_for(std::chrono::microseconds(n * 37 % 4000));
            ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
            ret = Exec(hStmt, sql);
        }
        if (ret == SQL_ERROR) {
            ASSERT_EQ(State(hStmt), "HY008") << Error(hStmt);
            ++cancelled;
        } else {
            ASSERT_EQ(ret, SQL_SUCCESS) << Error(hStmt);
        }
        ASSERT_EQ(ReadAll(hStmt, "SELECT 1 FROM RDB$DATABASE"), "1|\n") << "after round " << n;
    }
    RecordProperty("cancelled", cancelled);
}
