// tests/test_default_charset.cpp - the character set of a connection without CHARSET

#include "test_helpers.h"
#include <algorithm>
#include <cctype>

class DefaultCharsetTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!IsSkipped()) Reconnect("");
    }

    // charset is what to add to the connection string without CHARSET
    void Reconnect(const std::string& charset) {
        if (hStmt) SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        hStmt = SQL_NULL_HSTMT;
        SQLDisconnect(hDbc);
        std::string connection = GetConnectionString(), upper = connection;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return (char)toupper(c); });
        const size_t start = upper.find("CHARSET=");
        if (start != std::string::npos) {
            const size_t end = connection.find(';', start);
            connection.erase(start, end == std::string::npos ? std::string::npos : end - start + 1);
        }
        connection += ";" + charset;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, nullptr, (SQLCHAR*)connection.c_str(), SQL_NTS, nullptr, 0, nullptr,
                                                   SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    }

    std::string Query(const std::string& sql) {
        ReallocStmt();
        ExecDirect(sql.c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        char text[200] = "";
        SQLLEN ind = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind)));
        return text;
    }

    std::string ConnectionCharset() {
        return Query("SELECT TRIM(C.RDB$CHARACTER_SET_NAME) FROM MON$ATTACHMENTS A JOIN RDB$CHARACTER_SETS C "
                     "ON C.RDB$CHARACTER_SET_ID = A.MON$CHARACTER_SET_ID WHERE A.MON$ATTACHMENT_ID = CURRENT_CONNECTION");
    }
};

TEST_F(DefaultCharsetTest, IsUtf8) { EXPECT_EQ(ConnectionCharset(), "UTF8"); }

TEST_F(DefaultCharsetTest, EmptyMeansDefault) {
    Reconnect("CHARSET=;");
    EXPECT_EQ(ConnectionCharset(), "UTF8");
}

TEST_F(DefaultCharsetTest, OthersCanBeChosen) {
    for (const char* charset : {"NONE", "WIN1252", "ISO8859_1", "UTF8"}) {
        Reconnect(std::string("CHARSET=") + charset + ";");
        EXPECT_EQ(ConnectionCharset(), charset);
    }
}

TEST_F(DefaultCharsetTest, TextIsConverted) {
    TempTable table(this, "ODBC_TEST_CHARSET", "W VARCHAR(10) CHARACTER SET WIN1252, U VARCHAR(10) CHARACTER SET UTF8, N VARCHAR(10) CHARACTER SET NONE");
    ReallocStmt();
    char text[] = "\xC3\xA9\xE2\x82\xAC";       // e with acute accent, euro sign
    SQLLEN ind = SQL_NTS;
    for (SQLUSMALLINT i = 1; i <= 3; ++i)
        ASSERT_EQ(SQLBindParameter(hStmt, i, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, text, 0, &ind), SQL_SUCCESS);
    ExecDirect("INSERT INTO ODBC_TEST_CHARSET VALUES (?, ?, ?)");
    Commit();
    for (const char* column : {"W", "U", "N"}) EXPECT_EQ(Query(std::string("SELECT ") + column + " FROM ODBC_TEST_CHARSET"), text) << column;
    EXPECT_EQ(Query("SELECT OCTET_LENGTH(W) || ' ' || OCTET_LENGTH(U) || ' ' || OCTET_LENGTH(N) FROM ODBC_TEST_CHARSET"), "2 5 5");

    // With NONE, the text comes as it is stored
    Reconnect("CHARSET=NONE;");
    EXPECT_EQ(Query("SELECT W FROM ODBC_TEST_CHARSET"), "\xE9\x80");
    EXPECT_EQ(Query("SELECT U FROM ODBC_TEST_CHARSET"), text);
    ReallocStmt();
}
