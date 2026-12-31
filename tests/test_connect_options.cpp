// tests/test_connect_options.cpp — Connection option tests (Phase 6, ported from psqlodbc connect-test)
//
// Tests SQLConnect, SQLDriverConnect, attribute persistence, and transaction behavior.

#include "test_helpers.h"
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <thread>
#include <chrono>

// ===== Raw connection tests (not using the fixture) =====

class ConnectOptionsTest : public ::testing::Test {
protected:
    SQLHENV hEnv = SQL_NULL_HENV;
    SQLHDBC hDbc = SQL_NULL_HDBC;
    SQLHSTMT hStmt = SQL_NULL_HSTMT;

    void SetUp() override {
        if (GetConnectionString().empty()) {
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        }
    }

    void TearDown() override {
        if (hStmt != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        }
        if (hDbc != SQL_NULL_HDBC) {
            SQLDisconnect(hDbc);
            SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
        }
        if (hEnv != SQL_NULL_HENV) {
            SQLFreeHandle(SQL_HANDLE_ENV, hEnv);
        }
    }

    void AllocEnvAndDbc() {
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv);
        ASSERT_TRUE(SQL_SUCCEEDED(ret));
        ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret));
        ret = SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc);
        ASSERT_TRUE(SQL_SUCCEEDED(ret));
    }

    void Connect() {
        std::string connStr = GetConnectionString();
        SQLCHAR outStr[1024];
        SQLSMALLINT outLen;
        SQLRETURN ret = SQLDriverConnect(hDbc, NULL,
            (SQLCHAR*)connStr.c_str(), SQL_NTS,
            outStr, sizeof(outStr), &outLen,
            SQL_DRIVER_NOPROMPT);
        ASSERT_TRUE(SQL_SUCCEEDED(ret))
            << "Connect failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    }
};

// Test basic SQLDriverConnect
TEST_F(ConnectOptionsTest, BasicDriverConnect) {
    AllocEnvAndDbc();
    Connect();
    // If we got here, connection succeeded
}

// Builds with DEBUG write what the driver does to the standard output, and once wrote every
// connection string to a file that all users can read. The CI runs a Debug build for this.
TEST_F(ConnectOptionsTest, PasswordIsNotLogged) {
    const std::string secret = "S3cretOfTheLog";
#ifdef _WIN32
    const char* logFile = "c:\\odbcjdbc.log";
#else
    const char* logFile = "/tmp/odbcjdbc.log";
#endif
    const auto wide = [](const std::string& text) { return ToSqlWchar(text.c_str()); };
    std::string connStr = GetConnectionString();
    const size_t at = connStr.find("PWD=");
    ASSERT_NE(at, std::string::npos);
    connStr.replace(at, connStr.find(';', at) - at, "PWD=" + secret);

    // Whether the server accepts the password makes no difference here
    testing::internal::CaptureStdout();
    AllocEnvAndDbc();
    SQLDriverConnect(hDbc, NULL, (SQLCHAR*)connStr.c_str(), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    SQLDisconnect(hDbc);
    SQLDriverConnectW(hDbc, NULL, wide(connStr).data(), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    SQLDisconnect(hDbc);
    const std::string output = testing::internal::GetCapturedStdout();

    std::ifstream file(logFile, std::ios::binary);
    const std::string log((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_EQ(output.find(secret), std::string::npos) << "the password is in the standard output";
    EXPECT_EQ(log.find(secret), std::string::npos) << "the password is in " << logFile;
}

// An attribute that nobody defines is refused, and changes nothing else
TEST_F(ConnectOptionsTest, UnknownAttributeIsRefused) {
    AllocEnvAndDbc();
    Connect();

    // The second one belongs to SQL Server: SQL_COPT_SS_PRESERVE_CURSORS
    for (SQLINTEGER attribute : {99999, 1204, 180, 5000}) {
        EXPECT_EQ(SQLSetConnectAttr(hDbc, attribute, (SQLPOINTER)1, 0), SQL_ERROR) << attribute;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "HY092") << attribute;

        SQLINTEGER value = 0;
        EXPECT_EQ(SQLGetConnectAttr(hDbc, attribute, &value, sizeof(value), nullptr), SQL_ERROR) << attribute;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "HY092") << attribute;
    }

    SQLUINTEGER autocommit = 0;
    ASSERT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &autocommit, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(autocommit, (SQLUINTEGER)SQL_AUTOCOMMIT_ON);
}

// .NET sets this attribute of SQL Server for IsolationLevel.Snapshot, whatever the driver is
TEST_F(ConnectOptionsTest, SnapshotOfDotNet) {
    const SQLINTEGER SS_TXN_ISOLATION = 1227;
    const SQLPOINTER SS_SNAPSHOT = (SQLPOINTER)0x20;
    AllocEnvAndDbc();
    Connect();
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);

    // 1 is a snapshot, 2 to 4 are read committed
    auto isSnapshot = [&]() {
        SQLINTEGER mode = -1;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT MON$ISOLATION_MODE FROM MON$TRANSACTIONS "
            "WHERE MON$TRANSACTION_ID = CURRENT_TRANSACTION", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &mode, 0, NULL), SQL_SUCCESS);
        SQLFreeStmt(hStmt, SQL_CLOSE);
        EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK), SQL_SUCCESS);
        return mode == 1;
    };
    EXPECT_FALSE(isSnapshot());
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SS_TXN_ISOLATION, SS_SNAPSHOT, 0), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_TRUE(isSnapshot());
    SQLUINTEGER level = 0;
    ASSERT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_TXN_ISOLATION, &level, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(level, (SQLUINTEGER)SQL_TXN_REPEATABLE_READ);

    for (intptr_t other : {0, 1, 2, 0x40}) {
        EXPECT_EQ(SQLSetConnectAttr(hDbc, SS_TXN_ISOLATION, (SQLPOINTER)other, 0), SQL_ERROR) << other;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "HY024") << other;
    }
    EXPECT_TRUE(isSnapshot());
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_TXN_ISOLATION, (SQLPOINTER)SQL_TXN_READ_COMMITTED, 0), SQL_SUCCESS);
    EXPECT_FALSE(isSnapshot());
}

// Programs set these for every driver, and must still work
TEST_F(ConnectOptionsTest, UnusedOdbcAttributesAreAccepted) {
    AllocEnvAndDbc();
    Connect();

    for (SQLINTEGER attribute : {SQL_ATTR_CONNECTION_TIMEOUT, SQL_ATTR_QUIET_MODE, SQL_ATTR_METADATA_ID})
        EXPECT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(hDbc, attribute, (SQLPOINTER)0, 0)))
            << attribute << ": " << GetOdbcError(SQL_HANDLE_DBC, hDbc);
}

// The driver manager keeps it until the connection exists. The connection must work.
TEST_F(ConnectOptionsTest, UnknownAttributeBeforeConnecting) {
    AllocEnvAndDbc();
    SQLSetConnectAttr(hDbc, 99999, (SQLPOINTER)1, 0);
    Connect();

    SQLHSTMT hStmt = SQL_NULL_HSTMT;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS)));
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
}

// Test that autocommit attribute persists across SQLDriverConnect
// (ported from psqlodbc test_setting_attribute_before_connect)
TEST_F(ConnectOptionsTest, AutocommitPersistsAcrossConnect) {
    AllocEnvAndDbc();

    // Disable autocommit BEFORE connecting
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLSetConnectAttr(AUTOCOMMIT_OFF) failed before connect";

    Connect();

    // Verify autocommit is still off after connect
    SQLULEN value = 0;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLGetConnectAttr failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(value, (SQLULEN)SQL_AUTOCOMMIT_OFF)
        << "Autocommit should still be OFF after connect";
}

// Test that transactions work correctly with autocommit off
TEST_F(ConnectOptionsTest, RollbackUndoesInsert) {
    AllocEnvAndDbc();

    // Set autocommit OFF before connecting
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    Connect();

    // Create temp table
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Drop if exists
    SQLExecDirect(hStmt, (SQLCHAR*)"DROP TABLE ODBC_TEST_ROLLBACK", SQL_NTS);
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"CREATE TABLE ODBC_TEST_ROLLBACK (ID INTEGER, VAL VARCHAR(50))", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "CREATE TABLE failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);

    // Insert a row
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_ROLLBACK VALUES (10000, 'should not be here')", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Rollback
    ret = SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Rollback failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    // Verify row is NOT there
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT COUNT(*) FROM ODBC_TEST_ROLLBACK WHERE ID = 10000", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER count = -1;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &count, 0, &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(count, 0) << "Row should not exist after rollback";

    // Cleanup
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    SQLExecDirect(hStmt, (SQLCHAR*)"DROP TABLE ODBC_TEST_ROLLBACK", SQL_NTS);
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
}

// Test that autocommit ON commits every statement automatically
TEST_F(ConnectOptionsTest, AutocommitOnCommitsEveryStatement) {
    AllocEnvAndDbc();
    Connect(); // Default: autocommit ON

    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Drop if exists
    SQLExecDirect(hStmt, (SQLCHAR*)"DROP TABLE ODBC_TEST_AUTOCOMMIT", SQL_NTS);

    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"CREATE TABLE ODBC_TEST_AUTOCOMMIT (ID INTEGER)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_AUTOCOMMIT VALUES (42)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Don't call SQLEndTran — autocommit should have committed already

    // Verify by reading back
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT ID FROM ODBC_TEST_AUTOCOMMIT", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 42);

    // Cleanup
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
    SQLExecDirect(hStmt, (SQLCHAR*)"DROP TABLE ODBC_TEST_AUTOCOMMIT", SQL_NTS);
}

// Test toggling autocommit on and off
TEST_F(ConnectOptionsTest, ToggleAutocommit) {
    AllocEnvAndDbc();
    Connect();

    SQLULEN value = 0;
    SQLRETURN ret;

    // Default should be ON
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(value, (SQLULEN)SQL_AUTOCOMMIT_ON);

    // Turn OFF
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(value, (SQLULEN)SQL_AUTOCOMMIT_OFF);

    // Turn back ON
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(value, (SQLULEN)SQL_AUTOCOMMIT_ON);
}

// Test SQL_ATTR_ACCESS_MODE attribute
TEST_F(ConnectOptionsTest, AccessModeAttribute) {
    AllocEnvAndDbc();
    Connect();

    SQLULEN mode = 0;
    SQLRETURN ret = SQLGetConnectAttr(hDbc, SQL_ATTR_ACCESS_MODE, &mode, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    // Default should be read-write
    EXPECT_EQ(mode, (SQLULEN)SQL_MODE_READ_WRITE);
}

// ===== OC-3: SQL_ATTR_CONNECTION_TIMEOUT =====

class ConnectionTimeoutTest : public ::testing::Test {
protected:
    SQLHENV hEnv = SQL_NULL_HENV;
    SQLHDBC hDbc = SQL_NULL_HDBC;

    void SetUp() override {
        if (GetConnectionString().empty())
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
    }

    void TearDown() override {
        if (hDbc != SQL_NULL_HDBC) {
            SQLDisconnect(hDbc);
            SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
        }
        if (hEnv != SQL_NULL_HENV)
            SQLFreeHandle(SQL_HANDLE_ENV, hEnv);
    }

    void AllocHandles() {
        SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv);
        SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
        SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc);
    }

    void Connect() {
        std::string connStr = GetConnectionString();
        SQLCHAR outStr[1024];
        SQLSMALLINT outLen;
        SQLRETURN ret = SQLDriverConnect(hDbc, NULL,
            (SQLCHAR*)connStr.c_str(), SQL_NTS,
            outStr, sizeof(outStr), &outLen,
            SQL_DRIVER_NOPROMPT);
        ASSERT_TRUE(SQL_SUCCEEDED(ret))
            << "Connect failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    }
};

TEST_F(ConnectionTimeoutTest, SetAndGetConnectionTimeout) {
    AllocHandles();

    // Set connection timeout before connecting
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT,
        (SQLPOINTER)30, SQL_IS_UINTEGER);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLSetConnectAttr(SQL_ATTR_CONNECTION_TIMEOUT) failed: "
        << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    Connect();

    // Read it back
    SQLULEN timeout = 0;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, &timeout, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLGetConnectAttr(SQL_ATTR_CONNECTION_TIMEOUT) failed: "
        << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(timeout, 30u);
}

TEST_F(ConnectionTimeoutTest, LoginTimeoutGetterWorks) {
    AllocHandles();

    // Set login timeout
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_LOGIN_TIMEOUT,
        (SQLPOINTER)15, SQL_IS_UINTEGER);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLSetConnectAttr(SQL_ATTR_LOGIN_TIMEOUT) failed";

    // Read it back — this previously fell through to HYC00 error
    SQLULEN timeout = 0;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_LOGIN_TIMEOUT, &timeout, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLGetConnectAttr(SQL_ATTR_LOGIN_TIMEOUT) failed: "
        << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(timeout, 15u);
}

TEST_F(ConnectionTimeoutTest, ConnectionTimeoutDefaultIsZero) {
    AllocHandles();
    Connect();

    SQLULEN timeout = 999;
    SQLRETURN ret = SQLGetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, &timeout, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 0u) << "Default connection timeout should be 0 (no timeout)";
}

// ===== OC-4: SQL_ATTR_ASYNC_ENABLE =====

class AsyncEnableTest : public OdbcConnectedTest {};

TEST_F(AsyncEnableTest, ConnectionLevelAcceptsAsyncOff) {
    // Setting SQL_ASYNC_ENABLE_OFF should succeed (it's the default)
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_ASYNC_ENABLE,
        (SQLPOINTER)SQL_ASYNC_ENABLE_OFF, SQL_IS_UINTEGER);
    EXPECT_TRUE(SQL_SUCCEEDED(ret));
}

TEST_F(AsyncEnableTest, ConnectionLevelGetReturnsOff) {
    SQLULEN value = 999;
    SQLRETURN ret = SQLGetConnectAttr(hDbc, SQL_ATTR_ASYNC_ENABLE, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(value, (SQLULEN)SQL_ASYNC_ENABLE_OFF);
}

TEST_F(AsyncEnableTest, StatementLevelGetReturnsOff) {
    SQLULEN value = 999;
    SQLRETURN ret = SQLGetStmtAttr(hStmt, SQL_ATTR_ASYNC_ENABLE, &value, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(value, (SQLULEN)SQL_ASYNC_ENABLE_OFF);
}

// ===== SQL_ATTR_QUERY_TIMEOUT and SQLCancel tests =====

class QueryTimeoutTest : public OdbcConnectedTest {};

// Default query timeout should be 0
TEST_F(QueryTimeoutTest, DefaultTimeoutIsZero) {
    SQLULEN timeout = 999;
    SQLRETURN ret = SQLGetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 0u) << "Default query timeout should be 0";
}

// Setting and getting timeout
TEST_F(QueryTimeoutTest, SetAndGetTimeout) {
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)5, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Failed to set query timeout: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLULEN timeout = 0;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 5u) << "Query timeout should be 5 after setting";
}

// Setting timeout back to 0 disables it
TEST_F(QueryTimeoutTest, SetTimeoutToZero) {
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)10, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)0, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLULEN timeout = 999;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 0u) << "Query timeout should be 0 after reset";
}

// SQLCancel succeeds even when nothing is executing
TEST_F(QueryTimeoutTest, CancelWhenIdleSucceeds) {
    SQLRETURN ret = SQLCancel(hStmt);
    EXPECT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLCancel on idle statement should succeed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

// SQLCancel from another thread interrupts a long-running query
TEST_F(QueryTimeoutTest, CancelFromAnotherThread) {
    // Use a cartesian product query that takes a long time
    const char* longQuery =
        "SELECT COUNT(*) FROM rdb$fields A "
        "CROSS JOIN rdb$fields B "
        "CROSS JOIN rdb$fields C";

    SQLHSTMT cancelStmt = hStmt;

    // Start a thread that will cancel after a short delay
    std::thread cancelThread([cancelStmt]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        SQLCancel(cancelStmt);
    });

    SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)longQuery, SQL_NTS);

    cancelThread.join();

    // The query may have completed before cancel fired, or may have been cancelled.
    if (ret == SQL_ERROR) {
        std::string state = GetSqlState(SQL_HANDLE_STMT, hStmt);
        EXPECT_TRUE(state == "HY008" || state == "HY000" || state == "HYT00")
            << "Expected cancel-related SQLSTATE, got " << state;
    }
    // If SQL_SUCCESS, the query completed before cancel — that's OK too
}

// Timer-based timeout automatically cancels a long-running query
TEST_F(QueryTimeoutTest, TimerFiresOnLongQuery) {
    // Set a very short timeout (1 second)
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)1, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Execute a heavy cartesian product that should take more than 1 second
    const char* longQuery =
        "SELECT COUNT(*) FROM rdb$fields A "
        "CROSS JOIN rdb$fields B "
        "CROSS JOIN rdb$fields C "
        "CROSS JOIN rdb$fields D";

    auto start = std::chrono::steady_clock::now();
    ret = SQLExecDirect(hStmt, (SQLCHAR*)longQuery, SQL_NTS);
    auto elapsed = std::chrono::steady_clock::now() - start;

    if (ret == SQL_ERROR) {
        std::string state = GetSqlState(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(state, "HYT00")
            << "Timer-triggered cancel should produce HYT00, got " << state;

        auto secs = std::chrono::duration_cast<std::chrono::seconds>(elapsed).count();
        EXPECT_LE(secs, 5) << "Should cancel within a few seconds of timeout";
    }
    // If SQL_SUCCESS, query was too fast for the timer — acceptable
}

// Timeout of 0 means no timeout — query should complete normally
TEST_F(QueryTimeoutTest, ZeroTimeoutDoesNotCancel) {
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)0, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Simple query with timeout=0 should succeed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    EXPECT_EQ(val, 1);
}

// ===== SQL_ATTR_RESET_CONNECTION tests =====

class ConnectionResetTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
#ifdef _WIN32
        GTEST_SKIP() << "The driver manager of Windows doesn't let programs set SQL_ATTR_RESET_CONNECTION. "
                        "See WindowsPoolTest.";
#endif
        OdbcConnectedTest::SetUp();
    }
};

// After reset, autocommit should be ON
TEST_F(ConnectionResetTest, ResetRestoresAutocommit) {
    // Turn off autocommit
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                                      (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Reset connection
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Check autocommit is back ON
    SQLUINTEGER ac = SQL_AUTOCOMMIT_OFF;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &ac, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ac, (SQLUINTEGER)SQL_AUTOCOMMIT_ON)
        << "Autocommit should be ON after reset";
}

// After reset, transaction isolation should be the default
TEST_F(ConnectionResetTest, ResetRestoresTransactionIsolation) {
    SQLUINTEGER initial = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetConnectAttr(hDbc, SQL_ATTR_TXN_ISOLATION, &initial, 0, nullptr)));
    ASSERT_NE(initial, (SQLUINTEGER)SQL_TXN_SERIALIZABLE);

    // Set transaction isolation
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_TXN_ISOLATION,
                                      (SQLPOINTER)SQL_TXN_SERIALIZABLE, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Reset
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Check isolation is back to default
    SQLUINTEGER iso = SQL_TXN_SERIALIZABLE;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_TXN_ISOLATION, &iso, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(iso, initial)
        << "Transaction isolation should be the default after reset";
}

// Uncommitted data should be rolled back on reset
TEST_F(ConnectionResetTest, ResetRollsBackPendingTransaction) {
    // Turn off autocommit so we can control transactions
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                                      (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Create a temp table and insert a row WITHOUT committing
    ExecIgnoreError("DROP TABLE T11_RESET_TEST");
    // We need to commit the DROP
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
    ReallocStmt();

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"CREATE TABLE T11_RESET_TEST (ID INTEGER)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "CREATE TABLE failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
    ReallocStmt();

    // Insert without commit
    ret = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO T11_RESET_TEST VALUES (42)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "INSERT failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Close the cursor if any
    SQLFreeStmt(hStmt, SQL_CLOSE);

    // Reset connection — should rollback the uncommitted INSERT
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Reset failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    // Now check: the INSERT should have been rolled back
    ReallocStmt();
    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT COUNT(*) FROM T11_RESET_TEST", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SELECT failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER count = -1;
    SQLLEN ind = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &count, 0, &ind);
    EXPECT_EQ(count, 0) << "Uncommitted INSERT should have been rolled back by reset";

    // Cleanup
    SQLFreeStmt(hStmt, SQL_CLOSE);
    ExecIgnoreError("DROP TABLE T11_RESET_TEST");
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
}

TEST_F(ConnectionResetTest, ResetEndsTheConnectionTimeout) {
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, (SQLPOINTER)30, SQL_IS_UINTEGER), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION, (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0)));
    SQLUINTEGER timeout = 999;
    ASSERT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_CONNECTION_TIMEOUT, &timeout, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(timeout, 0u);
}

// Connection should be reusable after reset
TEST_F(ConnectionResetTest, ConnectionReusableAfterReset) {
    // Reset
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                                      (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Execute a simple query to verify the connection still works
    ReallocStmt();
    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Query after reset failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    EXPECT_EQ(val, 1);
}

// Open cursor should be closed after reset
TEST_F(ConnectionResetTest, ResetClosesOpenCursors) {
    // Open a cursor
    SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Don't fetch — leave cursor open

    // Reset connection
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // The statement should be reusable for a new query
    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 2 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Query after cursor-closing reset failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    EXPECT_EQ(val, 2);
}

// Reset should restore query timeout on child statements to 0
TEST_F(ConnectionResetTest, ResetResetsQueryTimeout) {
    // Set a non-default timeout
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, (SQLPOINTER)30, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Verify it was set
    SQLULEN timeout = 0;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 30u);

    // Reset connection
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Query timeout should be back to 0
    timeout = 999;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_QUERY_TIMEOUT, &timeout, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(timeout, 0u)
        << "Query timeout should be 0 after connection reset";
}

// What one user of a pooled connection leaves behind must not reach the next one
class PooledConnectionTest : public ConnectionResetTest {
protected:
    void SetUp() override {
        ConnectionResetTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        ExecIgnoreError("DROP TABLE POOLED_CONNECTION");
        ReallocStmt();
        ASSERT_TRUE(Exec(hStmt, "CREATE TABLE POOLED_CONNECTION (ID INTEGER)"));
        ASSERT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (1)"));
        ReallocStmt();
    }

    void TearDown() override {
        if (hDbc != SQL_NULL_HDBC && hStmt != SQL_NULL_HSTMT) {
            SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
            ReallocStmt();
            ExecIgnoreError("DROP TABLE POOLED_CONNECTION");
        }
        OdbcConnectedTest::TearDown();
    }

    static bool Exec(SQLHSTMT stmt, const char* sql) {
        return SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS));
    }

    SQLRETURN Reset() {
        return SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION, (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
    }

    void ManualCommit() {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                                                    (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0)));
    }

    // Sum of the table, as another connection sees it
    int CommittedSum() {
        SQLHDBC dbc = SQL_NULL_HDBC;
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLINTEGER sum = -1;
        SQLLEN ind = 0;
        SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc);
        if (SQL_SUCCEEDED(SQLDriverConnect(dbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                                           NULL, 0, NULL, SQL_DRIVER_NOPROMPT))) {
            SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
            if (Exec(stmt, "SELECT SUM(ID) FROM POOLED_CONNECTION") && SQL_SUCCEEDED(SQLFetch(stmt)))
                SQLGetData(stmt, 1, SQL_C_SLONG, &sum, 0, &ind);
            SQLFreeHandle(SQL_HANDLE_STMT, stmt);
            SQLDisconnect(dbc);
        }
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        return sum;
    }
};

TEST_F(PooledConnectionTest, ChangesWithOpenCursorsAreRolledBack) {
    ManualCommit();
    ASSERT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)"));
    ReallocStmt();
    ASSERT_TRUE(Exec(hStmt, "SELECT ID FROM POOLED_CONNECTION"));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQLHSTMT second = SQL_NULL_HSTMT;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &second)));
    ASSERT_TRUE(Exec(second, "SELECT ID FROM POOLED_CONNECTION"));

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_FALSE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    EXPECT_FALSE(SQL_SUCCEEDED(SQLFetch(second)));
    EXPECT_EQ(CommittedSum(), 1);

    // Both statements and autocommit work. The driver manager has to know too that the cursors are closed.
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SQLFreeStmt(second, SQL_CLOSE);
    EXPECT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (100)")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_TRUE(Exec(second, "INSERT INTO POOLED_CONNECTION VALUES (1000)")) << GetOdbcError(SQL_HANDLE_STMT, second);
    EXPECT_EQ(CommittedSum(), 1101);
    SQLFreeHandle(SQL_HANDLE_STMT, second);
}

TEST_F(PooledConnectionTest, LocalTransactionIsRolledBack) {
    ManualCommit();
    ASSERT_TRUE(Exec(hStmt, "SET TRANSACTION LOCAL WAIT ISOLATION LEVEL READ COMMITTED RECORD_VERSION"))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(CommittedSum(), 1);
    EXPECT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (100)")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(CommittedSum(), 101);
}

TEST_F(PooledConnectionTest, SetTransactionIsForgotten) {
    ASSERT_TRUE(Exec(hStmt, "SET TRANSACTION READ ONLY")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ReallocStmt();
    ASSERT_FALSE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)"));

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    ReallocStmt();
    EXPECT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (100)")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(CommittedSum(), 101);
}

TEST_F(PooledConnectionTest, PreparedStatementStillWorks) {
    ManualCommit();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO POOLED_CONNECTION VALUES (?)", SQL_NTS)));
    SQLINTEGER value = 10;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0,
                                               &value, 0, NULL)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt)));

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    value = 100;
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(CommittedSum(), 101);
}

TEST_F(PooledConnectionTest, OptionsOfTheConnectionStringStay) {
    SQLDisconnect(hDbc);        // frees the statement too
    hStmt = SQL_NULL_HSTMT;
    const std::string connection = GetConnectionString() + ";READONLY=Y";
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, NULL, (SQLCHAR*)connection.c_str(), SQL_NTS,
                                               NULL, 0, NULL, SQL_DRIVER_NOPROMPT)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt)));
    ASSERT_FALSE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)"));
    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_FALSE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)"));

    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    hStmt = SQL_NULL_HSTMT;
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
    SQLDisconnect(hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                                               NULL, 0, NULL, SQL_DRIVER_NOPROMPT)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt)));
}

// What SQL statements change in the session on the server. Firebird 3 can't reset this.
class PooledSessionTest : public PooledConnectionTest {
protected:
    void SetUp() override {
        PooledConnectionTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        if (GetServerMajorVersion(hDbc) < 4) {
            EXPECT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
            GTEST_SKIP() << "ALTER SESSION RESET needs Firebird 4";
        }
    }

    std::string Value(const char* sql) {
        SQLCHAR text[128] = {};
        SQLLEN ind = 0;
        ReallocStmt();
        if (!Exec(hStmt, sql) || !SQL_SUCCEEDED(SQLFetch(hStmt)) ||
            !SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind)))
            return "error: " + GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ReallocStmt();
        return ind == SQL_NULL_DATA ? "null" : (char*)text;
    }
};

TEST_F(PooledSessionTest, ContextVariablesAreForgotten) {
    const char* get = "SELECT RDB$GET_CONTEXT('USER_SESSION', 'TENANT') FROM RDB$DATABASE";
    ASSERT_EQ(Value("SELECT RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'first') FROM RDB$DATABASE"), "0");
    ASSERT_EQ(Value(get), "first");

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(Value(get), "null");
}

TEST_F(PooledSessionTest, TemporaryRowsAreDeleted) {
    ExecIgnoreError("DROP TABLE POOLED_TEMPORARY");
    ReallocStmt();
    ASSERT_TRUE(Exec(hStmt, "CREATE GLOBAL TEMPORARY TABLE POOLED_TEMPORARY (ID INTEGER) ON COMMIT PRESERVE ROWS"));
    ReallocStmt();
    ASSERT_TRUE(Exec(hStmt, "INSERT INTO POOLED_TEMPORARY VALUES (1)"));
    ASSERT_EQ(Value("SELECT COUNT(*) FROM POOLED_TEMPORARY"), "1");

    EXPECT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(Value("SELECT COUNT(*) FROM POOLED_TEMPORARY"), "0");
    ExecIgnoreError("DROP TABLE POOLED_TEMPORARY");
}

TEST_F(PooledSessionTest, RoleIsTheOneOfTheConnection) {
    ExecIgnoreError("DROP ROLE POOLED_ROLE");
    ReallocStmt();
    ASSERT_TRUE(Exec(hStmt, "CREATE ROLE POOLED_ROLE"));
    const std::string grant = "GRANT POOLED_ROLE TO USER \"" + Value("SELECT TRIM(CURRENT_USER) FROM RDB$DATABASE") + "\"";
    ASSERT_TRUE(Exec(hStmt, grant.c_str())) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ReallocStmt();
    const std::string before = Value("SELECT CURRENT_ROLE FROM RDB$DATABASE");
    ASSERT_TRUE(Exec(hStmt, "SET ROLE POOLED_ROLE")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(Value("SELECT TRIM(CURRENT_ROLE) FROM RDB$DATABASE"), "POOLED_ROLE");

    EXPECT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(Value("SELECT CURRENT_ROLE FROM RDB$DATABASE"), before);
    ExecIgnoreError("DROP ROLE POOLED_ROLE");
}

TEST_F(PooledSessionTest, SettingsOfTheSessionAreDefaults) {
    const char* zone = "SELECT RDB$GET_CONTEXT('SYSTEM', 'SESSION_TIMEZONE') FROM RDB$DATABASE";
    const std::string before = Value(zone);
    ASSERT_TRUE(Exec(hStmt, "SET TIME ZONE '-07:00'")) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(Value(zone), "-07:00");

    ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(Value(zone), before);
}

// Changes of the session together with everything that the driver has open
TEST_F(PooledSessionTest, OpenTransactionsAndCursorsDoNotPreventIt) {
    ManualCommit();
    ASSERT_EQ(Value("SELECT RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'first') FROM RDB$DATABASE"), "0");
    ASSERT_TRUE(Exec(hStmt, "INSERT INTO POOLED_CONNECTION VALUES (10)"));
    SQLHSTMT cursor = SQL_NULL_HSTMT, local = SQL_NULL_HSTMT, prepared = SQL_NULL_HSTMT;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &cursor)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &local)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &prepared)));
    ASSERT_TRUE(Exec(cursor, "SELECT ID FROM POOLED_CONNECTION"));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(cursor)));
    ASSERT_TRUE(Exec(local, "SET TRANSACTION LOCAL WAIT ISOLATION LEVEL READ COMMITTED RECORD_VERSION"));
    ASSERT_TRUE(Exec(local, "INSERT INTO POOLED_CONNECTION VALUES (20)")) << GetOdbcError(SQL_HANDLE_STMT, local);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(prepared, (SQLCHAR*)"INSERT INTO POOLED_CONNECTION VALUES (100)", SQL_NTS)));

    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(SQL_SUCCEEDED(Reset())) << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    EXPECT_EQ(CommittedSum(), 1);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecute(prepared))) << GetOdbcError(SQL_HANDLE_STMT, prepared);
    EXPECT_EQ(CommittedSum(), 101);
    SQLFreeHandle(SQL_HANDLE_STMT, cursor);
    SQLFreeHandle(SQL_HANDLE_STMT, local);
    SQLFreeHandle(SQL_HANDLE_STMT, prepared);
    EXPECT_EQ(Value("SELECT RDB$GET_CONTEXT('USER_SESSION', 'TENANT') FROM RDB$DATABASE"), "null");
}

TEST_F(PooledConnectionTest, OtherValuesAreRefused) {
    ManualCommit();
    EXPECT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION, (SQLPOINTER)5, 0), SQL_ERROR);
    SQLUINTEGER autocommit = SQL_AUTOCOMMIT_ON;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &autocommit, 0, nullptr)));
    EXPECT_EQ(autocommit, (SQLUINTEGER)SQL_AUTOCOMMIT_OFF);
}

#ifdef _WIN32
// The same through the connection pool of Windows. The parameter is the ODBC version of the program.
class WindowsPoolTest : public ::testing::TestWithParam<int> {
protected:
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;

    void SetUp() override {
        if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetEnvAttr(SQL_NULL_HANDLE, SQL_ATTR_CONNECTION_POOLING,
                                                (SQLPOINTER)SQL_CP_ONE_PER_HENV, SQL_IS_UINTEGER)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)GetParam(), 0)));
    }

    void TearDown() override {
        if (dbc != SQL_NULL_HDBC) Disconnect();
        if (env != SQL_NULL_HENV) SQLFreeHandle(SQL_HANDLE_ENV, env);
        SQLSetEnvAttr(SQL_NULL_HANDLE, SQL_ATTR_CONNECTION_POOLING, (SQLPOINTER)SQL_CP_OFF, SQL_IS_UINTEGER);
    }

    void Connect() {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(dbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                                                   NULL, 0, NULL, SQL_DRIVER_NOPROMPT)))
            << GetOdbcError(SQL_HANDLE_DBC, dbc);
    }

    void Disconnect() {
        EXPECT_TRUE(SQL_SUCCEEDED(SQLDisconnect(dbc))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        dbc = SQL_NULL_HDBC;
    }

    // The first column of the first row, or an error
    std::string Run(const char* sql) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        std::string result;
        if (!SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS))) {
            result = "error: " + GetOdbcError(SQL_HANDLE_STMT, stmt);
        } else {
            SQLSMALLINT columns = 0;
            SQLNumResultCols(stmt, &columns);
            char text[64] = "";
            SQLLEN ind = 0;
            if (columns && SQL_SUCCEEDED(SQLFetch(stmt)))
                SQLGetData(stmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
            result = text;
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return result;
    }

    // The pool resets a connection without telling anybody about errors. This calls the driver
    // directly, like the pool does. Empty if the reset works and the connection is alive.
    std::string ResetWithoutThePool() {
        SQLHDBC driverDbc = SQL_NULL_HDBC;
        if (!SQL_SUCCEEDED(SQLGetInfo(dbc, SQL_DRIVER_HDBC, &driverDbc, sizeof(driverDbc), nullptr)))
            return "no handle of the driver: " + GetOdbcError(SQL_HANDLE_DBC, dbc);
        const HMODULE driver = GetModuleHandleA("FirebirdODBC.dll");
        if (!driver) return "FirebirdODBC.dll is not loaded";
        const auto setAttr = (decltype(&SQLSetConnectAttr))GetProcAddress(driver, "SQLSetConnectAttr");
        const auto getAttr = (decltype(&SQLGetConnectAttr))GetProcAddress(driver, "SQLGetConnectAttr");
        const auto getDiag = (decltype(&SQLGetDiagRec))GetProcAddress(driver, "SQLGetDiagRec");
        if (!setAttr || !getAttr || !getDiag) return "a function of the driver is missing";

        const SQLRETURN ret = setAttr(driverDbc, SQL_ATTR_RESET_CONNECTION, (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0);
        if (!SQL_SUCCEEDED(ret)) {
            SQLCHAR state[6] = "", text[SQL_MAX_MESSAGE_LENGTH] = "";
            SQLINTEGER native = 0;
            SQLSMALLINT length = 0;
            getDiag(SQL_HANDLE_DBC, driverDbc, 1, state, &native, text, sizeof(text), &length);
            return "the reset returned " + std::to_string(ret) + ": [" + (char*)state + "] "
                + std::to_string(native) + " " + (char*)text;
        }
        SQLUINTEGER dead = SQL_CD_FALSE;
        if (!SQL_SUCCEEDED(getAttr(driverDbc, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr)))
            return "SQL_ATTR_CONNECTION_DEAD failed after the reset";
        return dead == SQL_CD_FALSE ? "" : "the connection is dead after the reset";
    }
};

// If this fails, the pool closes the connection instead of keeping it
TEST_P(WindowsPoolTest, ResetOfTheDriverWorks) {
    ASSERT_NO_FATAL_FAILURE(Connect());
    const std::string id = Run("SELECT CURRENT_CONNECTION FROM RDB$DATABASE");
    for (int i = 0; i < 25; ++i) {
        ASSERT_EQ(Run("SET TRANSACTION READ ONLY"), "") << "Round " << i;
        ASSERT_EQ(Run("SELECT RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'first') FROM RDB$DATABASE"),
                  i && GetServerMajorVersion(dbc) < 4 ? "1" : "0") << "Round " << i;
        ASSERT_EQ(ResetWithoutThePool(), "") << "Round " << i;
        ASSERT_EQ(Run("SELECT CURRENT_CONNECTION FROM RDB$DATABASE"), id) << "Round " << i;
    }
}

// The pool sometimes opens a new connection although it has one that was reset without an error and is
// alive, in up to 3 % of the cases in CI. So these tests need a connection to be reused, but not always.
TEST_P(WindowsPoolTest, ConnectionIsReusedManyTimes) {
    const int rounds = 25;
    ASSERT_NO_FATAL_FAILURE(Connect());
    std::set<std::string> known = { Run("SELECT CURRENT_CONNECTION FROM RDB$DATABASE") };
    int reused = 0;
    for (int i = 0; i < rounds; ++i) {
        Disconnect();
        ASSERT_NO_FATAL_FAILURE(Connect());
        reused += !known.insert(Run("SELECT CURRENT_CONNECTION FROM RDB$DATABASE")).second;
    }
    EXPECT_GE(reused, rounds / 2) << "The reset without the pool: " << ResetWithoutThePool();
}

// Each round leaves something behind. The pool can hold more than one connection and hand them out in turn,
// so this looks for any connection of an earlier round, not only for the last one.
TEST_P(WindowsPoolTest, NothingIsLeftForTheNextUser) {
    ASSERT_NO_FATAL_FAILURE(Connect());
    Run("DROP TABLE WINDOWS_POOL");
    ASSERT_EQ(Run("CREATE TABLE WINDOWS_POOL (ID INTEGER)"), "");
    const bool sessionReset = GetServerMajorVersion(dbc) >= 4;

    std::set<std::string> known;
    int reused = 0;
    for (int round = 0; round < 25; ++round) {
        SCOPED_TRACE(round);
        if (round) ASSERT_NO_FATAL_FAILURE(Connect());
        if (!known.insert(Run("SELECT CURRENT_CONNECTION FROM RDB$DATABASE")).second) {
            ++reused;
            if (sessionReset)
                EXPECT_EQ(Run("SELECT RDB$GET_CONTEXT('USER_SESSION', 'TENANT') FROM RDB$DATABASE"), "");
            EXPECT_EQ(Run("INSERT INTO WINDOWS_POOL VALUES (2)"), "");
        }
        ASSERT_EQ(Run("SET TRANSACTION READ ONLY"), "");
        ASSERT_NE(Run("INSERT INTO WINDOWS_POOL VALUES (1)"), "");
        Run("SELECT RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'first') FROM RDB$DATABASE");
        Disconnect();
    }

    ASSERT_NO_FATAL_FAILURE(Connect());
    EXPECT_GE(reused, 1) << known.size() << " connections. The reset without the pool: " << ResetWithoutThePool();
    EXPECT_EQ(Run("SELECT COUNT(*) FROM WINDOWS_POOL WHERE ID = 2"), std::to_string(reused));
    EXPECT_EQ(Run("SELECT COUNT(*) FROM WINDOWS_POOL WHERE ID = 1"), "0");
    Run("DROP TABLE WINDOWS_POOL");
}

INSTANTIATE_TEST_SUITE_P(OdbcVersions, WindowsPoolTest, ::testing::Values((int)SQL_OV_ODBC3, 380));
#endif

// ===== Negative SQLDriverConnect tests =====
//
// When SQLDriverConnect fails the driver must populate a well-formed diagnostic
// record. A failed call that returns an empty SQLSTATE, a wild native code or
// a message whose strlen does not match the reported length leaves callers
// with no way to recover or branch on the error.

namespace {

// Replace the value of a single connection-string key (case-insensitive). If
// the key isn't present the original string is returned unchanged.
std::string ReplaceConnKey(const std::string &conn,
                           const std::string &key,
                           const std::string &newValue) {
    std::string out;
    size_t pos = 0;
    while (pos < conn.size()) {
        size_t end = conn.find(';', pos);
        if (end == std::string::npos) end = conn.size();
        std::string token = conn.substr(pos, end - pos);
        size_t eq = token.find('=');
        std::string tokKey = (eq != std::string::npos) ? token.substr(0, eq) : token;
        std::string tokKeyLower = tokKey;
        std::string keyLower = key;
        for (auto &c : tokKeyLower) c = (char)tolower((unsigned char)c);
        for (auto &c : keyLower)    c = (char)tolower((unsigned char)c);
        if (tokKeyLower == keyLower)
            out += tokKey + "=" + newValue;
        else
            out += token;
        if (end < conn.size()) out += ';';
        pos = end + 1;
    }
    return out;
}

} // namespace

// Failed login (wrong password) must produce a well-formed diagnostic record.
// Note: Firebird in embedded/local-trusted-auth mode (which CI uses) does not
// check the password, so this test skips itself when the connect unexpectedly
// succeeds.
TEST_F(ConnectOptionsTest, BadPasswordReturnsValidDiagRec) {
    AllocEnvAndDbc();

    std::string badConn = ReplaceConnKey(GetConnectionString(),
                                         "PWD", "invalid-password-xyz");

    SQLCHAR outStr[1024] = {};
    SQLSMALLINT outLen = 0;
    SQLRETURN rc = SQLDriverConnect(hDbc, NULL,
        (SQLCHAR*)badConn.c_str(), SQL_NTS,
        outStr, sizeof(outStr), &outLen,
        SQL_DRIVER_NOPROMPT);
    if (SQL_SUCCEEDED(rc)) {
        GTEST_SKIP() << "Connect succeeded despite invalid password; the "
                        "Firebird server is using embedded or trusted "
                        "authentication and won't exercise the failure path.";
    }

    SQLCHAR sqlState[6] = {};
    SQLINTEGER native = 0;
    SQLCHAR msg[1024] = {};
    SQLSMALLINT msgLen = 0;
    SQLRETURN drc = SQLGetDiagRec(SQL_HANDLE_DBC, hDbc, 1, sqlState, &native,
                                  msg, sizeof(msg), &msgLen);
    ASSERT_EQ(drc, SQL_SUCCESS)
        << "SQLGetDiagRec must return a record after SQLDriverConnect failure";

    EXPECT_EQ(strlen((char*)sqlState), 5u)
        << "SQLSTATE must be exactly 5 chars, got '"
        << (char*)sqlState << "' (len=" << strlen((char*)sqlState) << ")";

    EXPECT_EQ((size_t)msgLen, strlen((char*)msg))
        << "Reported message length (" << msgLen
        << ") must match strlen of returned message ("
        << strlen((char*)msg) << "); message='" << (char*)msg << "'";

    EXPECT_GT(strlen((char*)msg), 1u)
        << "Message must contain more than a single byte; got '"
        << (char*)msg << "'";
}

// Failed connect to a nonexistent database must also produce a well-formed
// diagnostic record.
TEST_F(ConnectOptionsTest, NonexistentDatabaseReturnsValidDiagRec) {
    AllocEnvAndDbc();

    // Build a connection string with the same Driver but pointing at a path
    // that cannot exist. Try both spellings: Database= and Dbname=.
    std::string bogus = "/nonexistent/path/no-such-database.fdb";
    std::string badConn = ReplaceConnKey(GetConnectionString(), "Database", bogus);
    badConn = ReplaceConnKey(badConn, "Dbname", bogus);

    SQLCHAR outStr[1024] = {};
    SQLSMALLINT outLen = 0;
    SQLRETURN rc = SQLDriverConnect(hDbc, NULL,
        (SQLCHAR*)badConn.c_str(), SQL_NTS,
        outStr, sizeof(outStr), &outLen,
        SQL_DRIVER_NOPROMPT);
    ASSERT_FALSE(SQL_SUCCEEDED(rc))
        << "Connect to nonexistent database was expected to fail";

    SQLCHAR sqlState[6] = {};
    SQLINTEGER native = 0;
    SQLCHAR msg[1024] = {};
    SQLSMALLINT msgLen = 0;
    SQLRETURN drc = SQLGetDiagRec(SQL_HANDLE_DBC, hDbc, 1, sqlState, &native,
                                  msg, sizeof(msg), &msgLen);
    ASSERT_EQ(drc, SQL_SUCCESS)
        << "SQLGetDiagRec must return a record after SQLDriverConnect failure";

    EXPECT_EQ(strlen((char*)sqlState), 5u)
        << "SQLSTATE must be exactly 5 chars, got '"
        << (char*)sqlState << "' (len=" << strlen((char*)sqlState) << ")";

    EXPECT_EQ((size_t)msgLen, strlen((char*)msg))
        << "Reported message length (" << msgLen
        << ") must match strlen of returned message ("
        << strlen((char*)msg) << "); message='" << (char*)msg << "'";

    EXPECT_GT(strlen((char*)msg), 1u)
        << "Message must contain more than a single byte; got '"
        << (char*)msg << "'";
}

// ===== Connection strings with long values =====

class LongConnectionStringTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hLong)));
    }

    void TearDown() override {
        if (hLong != SQL_NULL_HDBC) {
            SQLDisconnect(hLong);
            SQLFreeHandle(SQL_HANDLE_DBC, hLong);
        }
        OdbcConnectedTest::TearDown();
    }

    SQLHDBC hLong = SQL_NULL_HDBC;
};

TEST_F(LongConnectionStringTest, LongValueAndKeyword) {
    std::string conn = GetConnectionString();
    if (conn.back() != ';') conn += ';';
    conn += "DESCRIPTION=" + std::string(3000, 'd') + ";" + std::string(3000, 'k') + "=1;";
    SQLRETURN rc = SQLDriverConnect(hLong, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
        NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_DBC, hLong);
}

TEST_F(LongConnectionStringTest, LongDatabaseNameFails) {
    std::string conn = GetConnectionString() + ";DBNAME=/no/such/" + std::string(3000, 'x') + ";";
    SQLCHAR out[8192] = {};
    SQLSMALLINT outLen = 0;
    SQLRETURN rc = SQLDriverConnect(hLong, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
        out, sizeof(out), &outLen, SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_FALSE(GetSqlState(SQL_HANDLE_DBC, hLong).empty());
}

TEST_F(LongConnectionStringTest, LongClientLibraryNameFails) {
    std::string conn = GetConnectionString() + ";CLIENT=/no/such/" + std::string(3000, 'x') + ";";
    SQLRETURN rc = SQLDriverConnect(hLong, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
        NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_FALSE(GetSqlState(SQL_HANDLE_DBC, hLong).empty());
}

// "/./" in the path makes the returned string long and still opens the same database.
TEST_F(LongConnectionStringTest, LongReturnedString) {
    std::string conn = GetConnectionString();
    const size_t database = conn.find("Database=");
    const size_t slash = database == std::string::npos ? database
        : conn.rfind('/', conn.find(';', database));
    if (slash == std::string::npos || slash < database)
        GTEST_SKIP() << "Needs a database path with a slash";
    std::string dots;
    for (int i = 0; i < 700; ++i) dots += "/.";
    conn.insert(slash, dots);

    SQLCHAR out[8192] = {};
    SQLSMALLINT outLen = 0;
    SQLRETURN rc = SQLDriverConnect(hLong, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
        out, sizeof(out), &outLen, SQL_DRIVER_NOPROMPT);
    if (!SQL_SUCCEEDED(rc))
        GTEST_SKIP() << "The path is too long here: " << GetOdbcError(SQL_HANDLE_DBC, hLong);
    EXPECT_NE(std::string((char*)out).find(dots), std::string::npos);
    EXPECT_EQ(outLen, (SQLSMALLINT)strlen((char*)out));
}

// ===== The ODBC version of the program =====

class OdbcVersionTest : public ::testing::TestWithParam<int> {};

// Python and other programs show or refuse the warning of the driver manager
TEST_P(OdbcVersionTest, ConnectsWithoutAWarning) {
    if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env), SQL_SUCCESS);
    ASSERT_EQ(SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)GetParam(), 0), SQL_SUCCESS);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc), SQL_SUCCESS);
    EXPECT_EQ(SQLDriverConnect(dbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                               NULL, 0, NULL, SQL_DRIVER_NOPROMPT), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_DBC, dbc);
    SQLDisconnect(dbc);
    SQLFreeHandle(SQL_HANDLE_DBC, dbc);
    SQLFreeHandle(SQL_HANDLE_ENV, env);
}

INSTANTIATE_TEST_SUITE_P(Versions, OdbcVersionTest, ::testing::Values((int)SQL_OV_ODBC2, (int)SQL_OV_ODBC3, 380));
