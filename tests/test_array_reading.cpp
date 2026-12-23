// Reading array columns: large, empty, BIGINT and quoted elements.
#include "test_helpers.h"
#include <string>

class ArrayReadingTest : public OdbcConnectedTest {
protected:
    void TearDown() override {
        if (hStmt != SQL_NULL_HSTMT) {
            SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
            SQLFreeStmt(hStmt, SQL_CLOSE);
            SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
            // A fresh statement releases the metadata the last query holds.
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
            ExecIgnoreError("DROP TABLE ODBC_TEST_ARR");
        }
        OdbcConnectedTest::TearDown();
    }

    SQLRETURN Run(const char* sql) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS);
        return ret;
    }

    std::string FirstColumn(const char* sql) {
        EXPECT_TRUE(SQL_SUCCEEDED(Run(sql))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        static char text[500000];     // UTF8 array elements take 4 bytes per character
        SQLLEN length = 0;
        text[0] = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &length), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, hStmt) << " length " << length;
        SQLFreeStmt(hStmt, SQL_CLOSE);
        return text;
    }

    SQLRETURN InsertText(const char* value) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        SQLLEN indicator = SQL_NTS;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 100, 0,
                         (SQLPOINTER)value, 0, &indicator);
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_ARR VALUES (?)", SQL_NTS);
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        return ret;
    }
};

TEST_F(ArrayReadingTest, LargeArrayIsReadWhole) {
    // The Firebird 6 snapshot rejects reading this slice with
    // "null or invalid array length 0"; Firebird 5 reads it.
    if (GetServerMajorVersion(hDbc) >= 6)
        GTEST_SKIP() << "Firebird 6 snapshot rejects a slice of this size";
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A CHAR(1000)[100])");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertText("{'a','b'}"))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    const std::string text = FirstColumn("SELECT A FROM ODBC_TEST_ARR");
    EXPECT_GT(text.size(), 100000u);
    EXPECT_EQ(text.substr(0, 4), "{'a ");
}

TEST_F(ArrayReadingTest, EmptyFirstElementAndBigintElements) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A VARCHAR(10)[2])");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertText("{'','b'}"))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FirstColumn("SELECT A FROM ODBC_TEST_ARR"), "{'','b'}");
    ExecDirect("DROP TABLE ODBC_TEST_ARR");
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A BIGINT[2])");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertText("{5000000000,-5000000000}"))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FirstColumn("SELECT A FROM ODBC_TEST_ARR"), "{5000000000,-5000000000}");
}

TEST_F(ArrayReadingTest, ApostrophesInArrayElementsRoundTrip) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A VARCHAR(10)[2])");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertText("{'O''Brien','b'}"))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FirstColumn("SELECT A[1] FROM ODBC_TEST_ARR"), "O'Brien");
    EXPECT_EQ(FirstColumn("SELECT A FROM ODBC_TEST_ARR"), "{'O''Brien','b'}");
}
