// Reading array columns: large, empty, BIGINT and quoted elements.
#include "test_helpers.h"
#include <cstring>
#include <sstream>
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

    std::string insertError;

    SQLRETURN InsertDecimal(const char* column, const char* value) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        SQLLEN indicator = SQL_NTS;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 100, 0,
                         (SQLPOINTER)value, 0, &indicator);
        const std::string sql = std::string("INSERT INTO ODBC_TEST_ARR (") + column + ") VALUES (?)";
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        insertError = SQL_SUCCEEDED(ret) ? "" : GetOdbcError(SQL_HANDLE_STMT, hStmt);
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        return ret;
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

TEST_F(ArrayReadingTest, ClosingBraceIsNotPartOfTheLastElement) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A VARCHAR(10)[3])");
    const char* cases[][2] = {
        {"{a,b}", "{'a','b',''}"},
        {"{'a' }", "{'a','',''}"},
        {" { 'a' , 'b' } ", "{'a','b',''}"},
        {"{'a}','b}'}", "{'a}','b}',''}"},
        {"{}", "{'','',''}"},
        {"{'','',''}", "{'','',''}"},
        {"{'''','a'''}", "{'''','a''',''}"},
        {"{'a','b", "{'a','b',''}"},
        {"a,b", "{'a','b',''}"},
    };
    for (const auto& c : cases) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
        ASSERT_TRUE(SQL_SUCCEEDED(InsertText(c[0]))) << c[0];
        EXPECT_EQ(FirstColumn("SELECT A FROM ODBC_TEST_ARR"), c[1]) << c[0];
    }
}

// The text ends at its length, not at a NUL, and it is the application's.
TEST_F(ArrayReadingTest, TextWithALengthIsNeitherOverrunNorChanged) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A INTEGER[3])");
    char text[] = "{1,2,3}99999";
    const std::string before = text;
    SQLLEN length = 4;            // {1,2
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 100, 0,
                     text, sizeof(text), &length);
    SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_ARR VALUES (?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
    EXPECT_EQ(before, text);
    EXPECT_EQ(FirstColumn("SELECT A FROM ODBC_TEST_ARR"), "{1,2,0}");
}

// 300000 elements of 32000 bytes do not fit in 32 bits.  The table can still be used;
// only the array itself is refused.
TEST_F(ArrayReadingTest, ArrayTooLargeForMemoryIsRefused) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (A CHAR(8000)[30000,10], I INTEGER)");
    ExecDirect("INSERT INTO ODBC_TEST_ARR (I) VALUES (1)");
    ASSERT_TRUE(SQL_SUCCEEDED(Run("SELECT A, I FROM ODBC_TEST_ARR")))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 0;
    EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_SLONG, &number, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(number, 1);
    SQLFreeStmt(hStmt, SQL_CLOSE);

    SQLLEN indicator = SQL_NTS;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 100, 0,
                     (SQLPOINTER)"{'a','b'}", 0, &indicator);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_ARR (A) VALUES (?)", SQL_NTS), SQL_ERROR);
    EXPECT_NE(GetOdbcError(SQL_HANDLE_STMT, hStmt).find("too large"), std::string::npos)
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
}

TEST_F(ArrayReadingTest, DecimalElementsKeepTheirScale) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (S NUMERIC(4,2)[6], L DECIMAL(9,2)[6], Q NUMERIC(18,4)[6])");
    const char* cases[][2] = {
        {"{1.25,2,-0.01,.5}", "1.25 2.00 -0.01 0.50"},
        {"{'1.25','-3.1'}", "1.25 -3.10"},
        {"{1.2e1, +7. ,125E-2,0e999}", "12.00 7.00 1.25 0.00"},
        {"{0.000,-0,00012.30}", "0.00 0.00 12.30"},
    };
    for (const char* column : {"S", "L", "Q"}) {
        for (const auto& c : cases) {
            ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
            ASSERT_TRUE(SQL_SUCCEEDED(InsertDecimal(column, c[0]))) << column << c[0];
            std::string expected = "{";
            int count = 0;
            std::istringstream words(c[1]);
            for (std::string word; words >> word; ++count)
                expected += (count ? "," : "") + word + (column[0] == 'Q' ? "00" : "");
            for (; count < 6; ++count)
                expected += column[0] == 'Q' ? ",0.0000" : ",0.00";
            const std::string select = std::string("SELECT ") + column + " FROM ODBC_TEST_ARR";
            EXPECT_EQ(FirstColumn(select.c_str()), expected + "}") << column << c[0];
        }
    }

    // The server has the same value, and what was read can be written.
    ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertDecimal("L", "{1.25,-2}")));
    EXPECT_EQ(FirstColumn("SELECT CAST(L[1] + L[2] AS DOUBLE PRECISION) FROM ODBC_TEST_ARR").substr(0, 5), "-0.75");
    const std::string text = FirstColumn("SELECT L FROM ODBC_TEST_ARR");
    ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
    ASSERT_TRUE(SQL_SUCCEEDED(InsertDecimal("L", text.c_str())));
    EXPECT_EQ(FirstColumn("SELECT L FROM ODBC_TEST_ARR"), text);
}

TEST_F(ArrayReadingTest, DecimalElementsAreRoundedLikeTheServer) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (L NUMERIC(9,2)[6], N NUMERIC(9,2))");
    for (const char* number : {"1.254", "1.255", "-1.255", "0.005", "0.0049", "-0.005", "9.995", "0.5e-2"}) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
        ASSERT_TRUE(SQL_SUCCEEDED(InsertDecimal("L", ("{" + std::string(number) + "}").c_str()))) << number;
        ExecDirect(("UPDATE ODBC_TEST_ARR SET N = CAST('" + std::string(number) + "' AS NUMERIC(9,2))").c_str());
        // Firebird 6 snapshots describe L[1] itself without its scale.
        EXPECT_EQ(FirstColumn("SELECT CAST(L[1] AS NUMERIC(9,2)) FROM ODBC_TEST_ARR"),
                  FirstColumn("SELECT N FROM ODBC_TEST_ARR")) << number;
    }
}

TEST_F(ArrayReadingTest, DecimalElementsAtTheLimits) {
    ExecDirect("CREATE TABLE ODBC_TEST_ARR (S NUMERIC(4,4)[2], L NUMERIC(9,2)[2], Q NUMERIC(18,2)[2])");
    const char* good[][2] = {
        {"S", "{-3.2768,3.2767}"},
        {"L", "{-21474836.48,21474836.47}"},
        {"Q", "{-92233720368547758.08,92233720368547758.07}"},
    };
    for (const auto& c : good) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
        ASSERT_TRUE(SQL_SUCCEEDED(InsertDecimal(c[0], c[1]))) << c[1];
        const std::string select = std::string("SELECT ") + c[0] + " FROM ODBC_TEST_ARR";
        EXPECT_EQ(FirstColumn(select.c_str()), c[1]);

        // The catalog names the type with its scale.
        SQLFreeStmt(hStmt, SQL_CLOSE);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLColumns(hStmt, nullptr, 0, nullptr, 0,
            (SQLCHAR*)"ODBC_TEST_ARR", SQL_NTS, (SQLCHAR*)c[0], SQL_NTS)));
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        char typeName[64] = "";
        SQLGetData(hStmt, 6, SQL_C_CHAR, typeName, sizeof(typeName), nullptr);
        EXPECT_NE(std::string(typeName).find(c[0][0] == 'S' ? ",4)[1:2]" : ",2)[1:2]"), std::string::npos) << typeName;

        // The described size is enough for the text.
        ASSERT_TRUE(SQL_SUCCEEDED(Run(select.c_str())));
        SQLCHAR name[32];
        SQLSMALLINT nameLength, type, digits, nullable;
        SQLULEN size = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDescribeCol(hStmt, 1, name, sizeof(name), &nameLength, &type, &size, &digits, &nullable)));
        EXPECT_GE(size, strlen(c[1])) << c[1];
    }
    const char* bad[][2] = {
        {"S", "{3.2768}"}, {"S", "{-3.27685}"}, {"L", "{21474836.475}"}, {"L", "{1e30}"},
        {"L", "{1e99999999999}"}, {"Q", "{92233720368547758.08}"}, {"Q", "{-92233720368547758.09}"},
    };
    for (const auto& c : bad) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_ARR");
        EXPECT_EQ(InsertDecimal(c[0], c[1]), SQL_ERROR) << c[1];
        EXPECT_NE(insertError.find("out of range"), std::string::npos) << c[1] << insertError;
    }
}
