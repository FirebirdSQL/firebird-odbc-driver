// tests/test_conn_settings.cpp — ConnSettings: SQL that is executed after connecting

#include "test_helpers.h"

#include <cstring>
#include <string>

class ConnSettingsTest : public OdbcConnectedTest {
protected:
    SQLHDBC other = SQL_NULL_HDBC;      // the connection with settings
    std::string outString;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) return;
        ExecIgnoreError("DROP TABLE CONN_SETTINGS");
        ExecDirect("CREATE TABLE CONN_SETTINGS (T VARCHAR(40))");
        ReallocStmt();
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &other)));
    }

    void TearDown() override {
        if (other != SQL_NULL_HDBC) {
            SQLDisconnect(other);
            SQLFreeHandle(SQL_HANDLE_DBC, other);
        }
        if (hDbc != SQL_NULL_HDBC) ExecIgnoreError("DROP TABLE CONN_SETTINGS");
        OdbcConnectedTest::TearDown();
    }

    bool ConnectTo(const std::string& text) {
        SQLCHAR out[2048] = {};
        SQLSMALLINT length = 0;
        const SQLRETURN ret = SQLDriverConnect(other, NULL, (SQLCHAR*)text.c_str(), SQL_NTS, out, sizeof(out), &length,
                                               SQL_DRIVER_NOPROMPT);
        outString = (char*)out;
        return SQL_SUCCEEDED(ret);
    }

    bool Connect(const std::string& settings) {
        return ConnectTo(GetConnectionString() + ";ConnSettings=" + settings);
    }

    std::string Error() { return GetOdbcError(SQL_HANDLE_DBC, other); }

    // All rows of the first column, each followed by |
    std::string Query(SQLHDBC dbc, const char* sql) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        std::string rows;
        if (!SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS)))
            rows = GetOdbcError(SQL_HANDLE_STMT, stmt);
        else
            while (SQL_SUCCEEDED(SQLFetch(stmt))) {
                SQLCHAR text[128] = {};
                SQLLEN length = 0;
                SQLGetData(stmt, 1, SQL_C_CHAR, text, sizeof(text), &length);
                rows += length == SQL_NULL_DATA ? "null" : (char*)text;
                rows += '|';
            }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return rows;
    }

    std::string Rows() { return Query(hDbc, "SELECT T FROM CONN_SETTINGS ORDER BY T"); }
};

const char* const tenant = "SELECT RDB$GET_CONTEXT('USER_SESSION', 'TENANT') FROM RDB$DATABASE";
const char* const setTenant =
    "{EXECUTE BLOCK AS DECLARE X INTEGER; BEGIN X = RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'seven'); END}";

TEST_F(ConnSettingsTest, OneStatementIsCommitted) {
    ASSERT_TRUE(Connect("INSERT INTO CONN_SETTINGS VALUES ('one')")) << Error();
    EXPECT_EQ(Rows(), "one|");      // seen by another connection
}

TEST_F(ConnSettingsTest, SeveralStatements) {
    ASSERT_TRUE(Connect("{ ;INSERT INTO CONN_SETTINGS VALUES ('a;1');; /* it's; */ INSERT INTO CONN_SETTINGS "
                        "VALUES ('b''2') -- not; this\n ; insert into \"CONN_SETTINGS\" values ('c--3') ; }"))
        << Error();
    EXPECT_EQ(Rows(), "a;1|b'2|c--3|");
}

TEST_F(ConnSettingsTest, LaterStatementsUseEarlierOnes) {
    ASSERT_TRUE(Connect("{RECREATE GLOBAL TEMPORARY TABLE CS_TEMP (X INTEGER) ON COMMIT PRESERVE ROWS;"
                        "INSERT INTO CS_TEMP VALUES (42)}"))
        << Error();
    EXPECT_EQ(Query(other, "SELECT X FROM CS_TEMP"), "42|");
    SQLDisconnect(other);
    ExecIgnoreError("DROP TABLE CS_TEMP");
}

TEST_F(ConnSettingsTest, ExecuteBlockKeepsItsSemicolons) {
    ASSERT_TRUE(Connect(setTenant)) << Error();
    EXPECT_EQ(Query(other, tenant), "seven|");
    EXPECT_EQ(Query(hDbc, tenant), "null|");
}

TEST_F(ConnSettingsTest, SettingsOfFirebird4) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "Firebird 4+ has these statements";
    ASSERT_TRUE(Connect("{SET TIME ZONE 'America/Lima'; SET BIND OF DECFLOAT TO VARCHAR}")) << Error();
    EXPECT_EQ(Query(other, "SELECT RDB$GET_CONTEXT('SYSTEM', 'SESSION_TIMEZONE') FROM RDB$DATABASE"), "America/Lima|");
    EXPECT_EQ(Query(other, "SELECT CAST('1.234567890123456789012' AS DECFLOAT(34)) FROM RDB$DATABASE"),
              "1.234567890123456789012|");
}

TEST_F(ConnSettingsTest, EmptySettingsAreIgnored) {
    for (const char* settings : {"", "{}", "{ ; }"}) {
        EXPECT_TRUE(Connect(settings)) << settings << ": " << Error();
        SQLDisconnect(other);
    }
}

TEST_F(ConnSettingsTest, AnErrorRefusesTheConnection) {
    EXPECT_FALSE(Connect("THIS IS NOT VALID"));
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, other), "42000") << Error();
    EXPECT_NE(Error().find("ConnSettings"), std::string::npos) << Error();

    // Earlier statements stay
    EXPECT_FALSE(Connect("{INSERT INTO CONN_SETTINGS VALUES ('first'); INSERT INTO NO_SUCH_TABLE VALUES ('second')}"));
    EXPECT_EQ(Rows(), "first|");

    // What is not closed is reported too. The line number in this message of Firebird is not
    // initialised, which Valgrind would report wherever the text is used.
    const char* preload = getenv("LD_PRELOAD");
    if (!preload || !strstr(preload, "vgpreload"))
        EXPECT_FALSE(Connect("{INSERT INTO CONN_SETTINGS VALUES ('second'); INSERT INTO CONN_SETTINGS VALUES ('open}"));

    // The handle can be used again, and doesn't remember the settings
    ASSERT_TRUE(ConnectTo(GetConnectionString())) << Error();
    EXPECT_EQ(Query(other, "SELECT 1 FROM RDB$DATABASE"), "1|");
}

TEST_F(ConnSettingsTest, EndOfTransactionIsRefused) {
    for (const char* settings : {"COMMIT", "ROLLBACK", "SET TRANSACTION"}) {
        EXPECT_FALSE(Connect(settings)) << settings;
        EXPECT_NE(Error().find("ConnSettings"), std::string::npos) << Error();
        SQLDisconnect(other);
    }
    ASSERT_TRUE(ConnectTo(GetConnectionString())) << Error();
}

TEST_F(ConnSettingsTest, ConnectionStringOfTheDriverContainsThem) {
    ASSERT_TRUE(Connect(setTenant)) << Error();
    ASSERT_NE(outString.find("ConnSettings={EXECUTE BLOCK"), std::string::npos) << outString;
    SQLDisconnect(other);
    ASSERT_TRUE(ConnectTo(outString)) << Error();
    EXPECT_EQ(Query(other, tenant), "seven|");
}

TEST_F(ConnSettingsTest, ExecutedAgainAfterAReset) {
#ifdef _WIN32
    GTEST_SKIP() << "The driver manager of Windows doesn't let programs set SQL_ATTR_RESET_CONNECTION";
#endif
    ASSERT_TRUE(Connect(setTenant)) << Error();
    EXPECT_NE(Query(other, "SELECT RDB$SET_CONTEXT('USER_SESSION', 'TENANT', 'eight') FROM RDB$DATABASE"), "");
    ASSERT_EQ(Query(other, tenant), "eight|");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(other, SQL_ATTR_RESET_CONNECTION, (SQLPOINTER)SQL_RESET_CONNECTION_YES, 0)))
        << Error();
    EXPECT_EQ(Query(other, tenant), "seven|");
}
