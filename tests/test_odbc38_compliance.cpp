// test_odbc38_compliance.cpp
// Tests for ODBC 3.8 compliance features:
// - SQL_OV_ODBC3_80 env attr support
// - SQL_DRIVER_ODBC_VER = "03.80"
// - SQL_ATTR_RESET_CONNECTION
// - Optional features of ODBC 3.8 that the driver does not have
// - Disconnecting a lost connection
// - SQL_ASYNC_DBC_FUNCTIONS info type

#include <chrono>
#include <string>
#include <thread>
#include "test_helpers.h"

// ============================================================
// Tests that don't require a database connection
// ============================================================

class Odbc38EnvTest : public ::testing::Test {
public:
    SQLHENV hEnv = SQL_NULL_HENV;

    void SetUp() override {
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate ENV handle";
    }

    void TearDown() override {
        if (hEnv != SQL_NULL_HENV) {
            SQLFreeHandle(SQL_HANDLE_ENV, hEnv);
        }
    }
};

// Test: SQL_OV_ODBC3_80 is accepted as a valid ODBC version
TEST_F(Odbc38EnvTest, AcceptsOdbcVersion380) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)SQL_OV_ODBC3_80, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQL_OV_ODBC3_80 should be accepted: " << GetOdbcError(SQL_HANDLE_ENV, hEnv);
}

// Test: After setting SQL_OV_ODBC3_80, retrieving it returns 380
TEST_F(Odbc38EnvTest, GetOdbcVersion380) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)SQL_OV_ODBC3_80, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER version = 0;
    ret = SQLGetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, &version, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(version, (SQLINTEGER)SQL_OV_ODBC3_80);
}

// Test: SQL_OV_ODBC2 is still accepted
TEST_F(Odbc38EnvTest, AcceptsOdbcVersion2) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)SQL_OV_ODBC2, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
}

// Test: SQL_OV_ODBC3 is still accepted
TEST_F(Odbc38EnvTest, AcceptsOdbcVersion3) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)SQL_OV_ODBC3, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
}

// Test: Invalid ODBC version is rejected
TEST_F(Odbc38EnvTest, RejectsInvalidOdbcVersion) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)(intptr_t)999, 0);
    EXPECT_EQ(ret, SQL_ERROR);
}

// Test: Can allocate connection handle after setting SQL_OV_ODBC3_80
TEST_F(Odbc38EnvTest, AllocConnectionAfter380) {
    SQLRETURN ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION,
                                  (SQLPOINTER)SQL_OV_ODBC3_80, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLHDBC hDbc = SQL_NULL_HDBC;
    ret = SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Should allocate DBC after SQL_OV_ODBC3_80";
    SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
}

// ============================================================
// Tests that require a database connection
// ============================================================

class Odbc38ConnectedTest : public OdbcConnectedTest {};

// Test: SQL_DRIVER_ODBC_VER returns "03.80"
TEST_F(Odbc38ConnectedTest, DriverOdbcVerIs380) {
    REQUIRE_FIREBIRD_CONNECTION();

    SQLCHAR version[32] = {};
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_DRIVER_ODBC_VER, version, sizeof(version), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_STREQ((char*)version, "03.80") << "Driver should report ODBC 3.80 compliance";
}

// Programs of ODBC 3.8 look at this bit before they use streamed output parameters
TEST_F(Odbc38ConnectedTest, ReportsStreamedOutputParameters) {
    REQUIRE_FIREBIRD_CONNECTION();

    SQLUINTEGER extensions = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_GETDATA_EXTENSIONS, &extensions, sizeof(extensions), nullptr)))
        << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(extensions, (SQLUINTEGER)(SQL_GD_ANY_COLUMN | SQL_GD_ANY_ORDER | SQL_GD_BLOCK | SQL_GD_BOUND
                                        | 0x10 /* SQL_GD_OUTPUT_PARAMS */));
}

// The other optional features of ODBC 3.8. unixODBC can't do asynchronous connections and notifications.
TEST_F(Odbc38ConnectedTest, OptionalFeaturesAreReported) {
    REQUIRE_FIREBIRD_CONNECTION();

#ifdef _WIN32
    const SQLUINTEGER asyncConnections = 1;
#else
    const SQLUINTEGER asyncConnections = 0;
#endif
    for (int type : {10023 /* SQL_ASYNC_DBC_FUNCTIONS */, 10024 /* SQL_DRIVER_AWARE_POOLING_SUPPORTED */,
                     10025 /* SQL_ASYNC_NOTIFICATION */}) {
        SQLUINTEGER value = 0xFFFF;
        SQLRETURN ret = SQLGetInfo(hDbc, (SQLUSMALLINT)type, &value, sizeof(value), nullptr);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "type " << type << ": " << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        EXPECT_EQ(value, type == 10024 ? 0u : asyncConnections) << "type " << type;
    }

    EXPECT_EQ(SQLSetConnectAttr(hDbc, 117 /* SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE */,
                                (SQLPOINTER)(intptr_t)1, SQL_IS_UINTEGER), asyncConnections ? SQL_SUCCESS : SQL_ERROR);
    if (asyncConnections)
        EXPECT_EQ(SQLSetConnectAttr(hDbc, 117, (SQLPOINTER)0, SQL_IS_UINTEGER), SQL_SUCCESS);
}

// The driver manager doesn't check the range 0x4000-0x7FFF for a driver of ODBC 3.8
TEST_F(Odbc38ConnectedTest, UnknownCTypesAreRefused) {
    REQUIRE_FIREBIRD_CONNECTION();

    for (int type : {0x4000, 0x4001, 0x7FFF}) {
        char buffer[64] = {};
        SQLLEN ind = 0;
        EXPECT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, (SQLSMALLINT)type, SQL_VARCHAR, 20, 0,
                                   buffer, sizeof(buffer), &ind), SQL_ERROR) << type;
        EXPECT_EQ(SQLBindCol(hStmt, 1, (SQLSMALLINT)type, buffer, sizeof(buffer), &ind), SQL_ERROR) << type;

        for (const char* column : {"1", "'text'", "CURRENT_TIMESTAMP", "1.5", "CAST('blob' AS BLOB)"}) {
            std::string sql = std::string("SELECT ") + column + " FROM RDB$DATABASE";
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
                << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
            EXPECT_EQ(SQLGetData(hStmt, 1, (SQLSMALLINT)type, buffer, sizeof(buffer), &ind), SQL_ERROR)
                << type << " " << column;
            SQLCloseCursor(hStmt);
        }
    }
}

// Test: SQL_ATTR_RESET_CONNECTION is accepted for connection pool reset
TEST_F(Odbc38ConnectedTest, ResetConnectionAccepted) {
#ifdef _WIN32
    GTEST_SKIP() << "The driver manager of Windows doesn't let programs set SQL_ATTR_RESET_CONNECTION";
#endif
    REQUIRE_FIREBIRD_CONNECTION();

    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                                      (SQLPOINTER)(intptr_t)SQL_RESET_CONNECTION_YES,
                                      SQL_IS_UINTEGER);
    EXPECT_TRUE(SQL_SUCCEEDED(ret))
        << "SQL_ATTR_RESET_CONNECTION should be accepted: "
        << GetOdbcError(SQL_HANDLE_DBC, hDbc);
}

// Test: After reset connection, autocommit is restored to ON
TEST_F(Odbc38ConnectedTest, ResetConnectionRestoresAutocommit) {
#ifdef _WIN32
    GTEST_SKIP() << "The driver manager of Windows doesn't let programs set SQL_ATTR_RESET_CONNECTION";
#endif
    REQUIRE_FIREBIRD_CONNECTION();

    // Turn off autocommit
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                                      (SQLPOINTER)(intptr_t)SQL_AUTOCOMMIT_OFF,
                                      SQL_IS_UINTEGER);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Reset connection
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_RESET_CONNECTION,
                            (SQLPOINTER)(intptr_t)SQL_RESET_CONNECTION_YES,
                            SQL_IS_UINTEGER);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Check autocommit is back to ON
    SQLUINTEGER autocommit = 0;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, &autocommit, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(autocommit, (SQLUINTEGER)SQL_AUTOCOMMIT_ON)
        << "Autocommit should be restored to ON after reset";
}

// Test: ODBC 3.8 ODBC_INTERFACE_CONFORMANCE reported correctly
TEST_F(Odbc38ConnectedTest, OdbcInterfaceConformance) {
    REQUIRE_FIREBIRD_CONNECTION();

    SQLUINTEGER conformance = 0;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_ODBC_INTERFACE_CONFORMANCE, &conformance, sizeof(conformance), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    // Should be at least Level 1
    EXPECT_GE(conformance, (SQLUINTEGER)SQL_OIC_LEVEL1);
}

// The driver manager of ODBC 3.8 lets programs give up a connection that was lost in a transaction.
// SQLDisconnect must then release everything, the transaction is gone anyway.
class LostConnectionTest : public OdbcConnectedTest, public ::testing::WithParamInterface<bool> {
protected:
    void ReadConnectionId(SQLINTEGER& id) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CURRENT_CONNECTION FROM RDB$DATABASE", SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, nullptr)));
    }

    // Another connection ends this one
    void EndConnection(SQLINTEGER id) {
        {
            SQLHDBC other = SQL_NULL_HDBC;
            SQLHSTMT stmt = SQL_NULL_HSTMT;
            ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &other)));
            ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(other, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                                                       nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT)));
            ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, other, &stmt)));
            std::string sql = "DELETE FROM MON$ATTACHMENTS WHERE MON$ATTACHMENT_ID = " + std::to_string(id);
            EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
                << GetOdbcError(SQL_HANDLE_STMT, stmt);
            SQLFreeHandle(SQL_HANDLE_STMT, stmt);
            SQLDisconnect(other);
            SQLFreeHandle(SQL_HANDLE_DBC, other);
        }

        // The server ends the connection in the background
        SQLINTEGER dead = SQL_CD_FALSE;
        for (int i = 0; i < 100 && dead != SQL_CD_TRUE; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            SQLGetConnectAttr(hDbc, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr);
        }
        ASSERT_EQ(dead, SQL_CD_TRUE);
    }
};

TEST_P(LostConnectionTest, CanBeDisconnectedAndUsedAgain) {
    REQUIRE_FIREBIRD_CONNECTION();

    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0)));
    SQLINTEGER id = 0;
    ASSERT_NO_FATAL_FAILURE(ReadConnectionId(id));

    // With a transaction that is alive this is an error, and the connection stays
    EXPECT_EQ(SQLDisconnect(hDbc), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "25000");

    ASSERT_NO_FATAL_FAILURE(EndConnection(id));

    if (GetParam())
        EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT), SQL_ERROR);

    SQLRETURN ret = SQLDisconnect(hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    hStmt = SQL_NULL_HSTMT;     // Released by SQLDisconnect

    ret = SQLDriverConnect(hDbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                           nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt)));
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS)))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLCloseCursor(hStmt);
    SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
}

// No exception may leave the driver: a program in C can't catch it, and ends
TEST_P(LostConnectionTest, SendingABlobReportsTheError) {
    REQUIRE_FIREBIRD_CONNECTION();
    const bool wide = GetParam();
    SQLINTEGER id = 0;
    ASSERT_NO_FATAL_FAILURE(ReadConnectionId(id));
    SQLCloseCursor(hStmt);

    SQLLEN length = SQL_DATA_AT_EXEC;
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE WHERE RDB$DESCRIPTION = ?", SQL_NTS), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, wide ? SQL_C_WCHAR : SQL_C_CHAR, wide ? SQL_WLONGVARCHAR : SQL_LONGVARCHAR,
                               100000, 0, (SQLPOINTER)1, 0, &length), SQL_SUCCESS);
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    std::vector<char> text(60000, 'x');
    if (wide) {
        SQLWCHAR* units = (SQLWCHAR*)text.data();
        std::fill(units, units + text.size() / sizeof(SQLWCHAR), (SQLWCHAR)'x');
    }
    ASSERT_EQ(SQLPutData(hStmt, text.data(), (SQLLEN)text.size()), SQL_SUCCESS);

    ASSERT_NO_FATAL_FAILURE(EndConnection(id));

    // The error comes with a piece, or at the end
    SQLRETURN ret = SQL_SUCCESS;
    for (int i = 0; i < 5 && ret == SQL_SUCCESS; ++i)
        ret = SQLPutData(hStmt, text.data(), (SQLLEN)text.size());
    if (ret == SQL_SUCCESS)
        ret = SQLParamData(hStmt, &token);
    EXPECT_EQ(ret, SQL_ERROR);
    EXPECT_NE(GetOdbcError(SQL_HANDLE_STMT, hStmt), "");

    // Everything is released, which Valgrind checks, although the commit can't work any more
    ret = SQLDisconnect(hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    hStmt = SQL_NULL_HSTMT;     // Released by SQLDisconnect
    ret = SQLDriverConnect(hDbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS,
                           nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
}

INSTANTIATE_TEST_SUITE_P(CommitFirst, LostConnectionTest, ::testing::Bool());
