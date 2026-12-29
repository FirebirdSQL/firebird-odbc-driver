// tests/test_numeric_data_loss.cpp — values that were changed or cut without saying so
#include "test_helpers.h"
#include <cstring>
#include <string>
#include <vector>

class NumericTextTest : public OdbcConnectedTest {
protected:
    // Fetches column 1 as SQL_C_WCHAR into a buffer of `units` code units
    // followed by canaries, and checks that nothing past the buffer changed.
    SQLRETURN GetWide(const char* sql, size_t units, std::string& text, SQLLEN& length) {
        const SQLWCHAR canary = 0x7A7A;
        std::vector<SQLWCHAR> buffer(units + 128, canary);
        SQLFreeStmt(hStmt, SQL_CLOSE);
        ExecDirect(sql);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_WCHAR, buffer.data(),
                                   (SQLLEN)(units * sizeof(SQLWCHAR)), &length);
        for (size_t i = units; i < buffer.size(); ++i)
            EXPECT_EQ(buffer[i], canary) << sql << ": wrote past the buffer at unit " << i;
        buffer[units] = 0;
        text = SQL_SUCCEEDED(ret) ? FromSqlWchar(buffer.data()) : std::string();
        return ret;
    }

    void ExpectWide(const char* sql, const char* expected) {
        std::string text;
        SQLLEN length = -1;
        const size_t count = strlen(expected);
        EXPECT_EQ(GetWide(sql, count + 1, text, length), SQL_SUCCESS) << sql;
        EXPECT_EQ(text, expected) << sql;
        EXPECT_EQ(length, (SQLLEN)(count * sizeof(SQLWCHAR))) << sql;
    }
};

// ===== floating point to text =====

TEST_F(NumericTextTest, DoubleToWideTextReportsTruncation) {
    const char* sql = "SELECT CAST(1234.5 AS DOUBLE PRECISION) FROM RDB$DATABASE";
    ExpectWide(sql, "1234.5");

    std::string text;
    SQLLEN length = -1;
    EXPECT_EQ(GetWide(sql, 6, text, length), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004");
    EXPECT_EQ(text, "1234.");
    EXPECT_EQ(length, (SQLLEN)(6 * sizeof(SQLWCHAR)));

    EXPECT_EQ(GetWide(sql, 3, text, length), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22003");
}

TEST_F(NumericTextTest, FloatToNarrowTextReportsTruncation) {
    ExecDirect("SELECT CAST(1234.5 AS FLOAT) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLCHAR text[6] = {};
    SQLLEN length = -1;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &length), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004");
    EXPECT_STREQ((char*)text, "1234.");
    EXPECT_EQ(length, 6);
}

// ===== text to number =====

TEST_F(NumericTextTest, InvalidTextIsNotConvertedToNumber) {
    // Blank text is zero, as in the driver of 3.x: see NumberFromTextTest
    const char* invalid[] = { "12abc", "abc", "1.2.3", "1-2", "1,5", "--1", "1e", "." };
    for (const char* value : invalid) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        std::string sql = std::string("SELECT CAST('") + value + "' AS VARCHAR(10)) FROM RDB$DATABASE";
        ExecDirect(sql.c_str());
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLINTEGER number = 77;
        SQLLEN length = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &number, 0, &length), SQL_ERROR) << "'" << value << "'";
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22018") << "'" << value << "'";
        EXPECT_EQ(number, 77) << "'" << value << "'";
    }
}

TEST_F(NumericTextTest, ValidTextStillConverts) {
    ExecDirect("SELECT CAST('  -42 ' AS VARCHAR(12)), CAST('1e3' AS VARCHAR(12)),"
               " CAST('+12.50' AS CHAR(8)), CAST('9223372036854775807' AS VARCHAR(20))"
               " FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 0;
    double real = 0;
    SQLBIGINT big = 0;
    SQLLEN length = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &number, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(number, -42);
    ASSERT_EQ(SQLGetData(hStmt, 2, SQL_C_SLONG, &number, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(number, 1000);
    ASSERT_EQ(SQLGetData(hStmt, 3, SQL_C_DOUBLE, &real, 0, &length), SQL_SUCCESS);
    EXPECT_DOUBLE_EQ(real, 12.5);
    ASSERT_EQ(SQLGetData(hStmt, 4, SQL_C_SBIGINT, &big, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(big, 9223372036854775807LL);
}

TEST_F(NumericTextTest, OutOfRangeTextIsRejected) {
    ExecDirect("SELECT CAST('99999999999' AS VARCHAR(20)) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 77;
    SQLLEN length = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &number, 0, &length), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22003");
    EXPECT_EQ(number, 77);
}

TEST_F(NumericTextTest, TextToNumberRangeDependsOnTargetType) {
    ExecDirect("SELECT CAST('40000' AS VARCHAR(30)), CAST('-1' AS VARCHAR(30)),"
               " CAST('18446744073709551616' AS VARCHAR(30)),"
               " CAST('18446744073709551615' AS VARCHAR(30)) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLSMALLINT narrow = 77;
    SQLUSMALLINT positive = 0;
    SQLUINTEGER none = 77;
    SQLUBIGINT big = 77;
    SQLLEN length = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SSHORT, &narrow, 0, &length), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22003");
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_USHORT, &positive, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(positive, 40000);
    EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_ULONG, &none, 0, &length), SQL_ERROR);
    EXPECT_EQ(SQLGetData(hStmt, 3, SQL_C_UBIGINT, &big, 0, &length), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22003");
    EXPECT_EQ(SQLGetData(hStmt, 4, SQL_C_UBIGINT, &big, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(big, 18446744073709551615ULL);
}

TEST_F(NumericTextTest, SupplementaryCharacterInCharColumn) {
    // U+1F600 as UTF-8 octets, returned as a UTF-16 surrogate pair.
    if (ConnectionValue("CHARSET") != "UTF8")
        GTEST_SKIP() << "the character set of the connection has no such character";
    ExecDirect("SELECT CAST(_UTF8 X'F09F9880' AS CHAR(1) CHARACTER SET UTF8) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLWCHAR text[8] = {};
    SQLLEN length = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, text, sizeof(text), &length), SQL_SUCCESS);
    EXPECT_EQ(length, (SQLLEN)(2 * sizeof(SQLWCHAR)));
    EXPECT_EQ(text[0], (SQLWCHAR)0xD83D);
    EXPECT_EQ(text[1], (SQLWCHAR)0xDE00);
    EXPECT_EQ(text[2], 0);
}

TEST_F(NumericTextTest, InvalidTextParameterIsRejected) {
    SQLCHAR text[] = "12abc";
    SQLLEN ind = SQL_NTS;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 0, 0,
                               text, 0, &ind), SQL_SUCCESS);
    SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", SQL_NTS);
    // The text reaches the server, which rejects it with its own SQLSTATE.
    EXPECT_EQ(ret, SQL_ERROR);
}

TEST_F(NumericTextTest, TextParameterHonoursExplicitLength) {
    SQLCHAR text[] = "123456";
    SQLLEN ind = 3;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_INTEGER, 0, 0,
                               text, sizeof(text), &ind), SQL_SUCCESS);
    ExecDirect("SELECT CAST(? AS INTEGER) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &number, 0, &ind), SQL_SUCCESS);
    EXPECT_EQ(number, 123);
}

TEST_F(NumericTextTest, WideTextParameterConvertsToNumber) {
    auto text = ToSqlWchar("12345");
    SQLLEN ind = SQL_NTS;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_INTEGER, 0, 0,
                               text.data(), 0, &ind), SQL_SUCCESS);
    ExecDirect("SELECT CAST(? AS INTEGER) FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &number, 0, &ind), SQL_SUCCESS);
    EXPECT_EQ(number, 12345);
}

TEST_F(NumericTextTest, FreeingAnAssignedDescriptorRevertsToImplicit) {
    SQLHDESC implicit = SQL_NULL_HDESC, current = SQL_NULL_HDESC, ard = SQL_NULL_HDESC;
    ASSERT_EQ(SQLGetStmtAttr(hStmt, SQL_ATTR_APP_ROW_DESC, &implicit, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DESC, hDbc, &ard), SQL_SUCCESS);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_APP_ROW_DESC, ard, 0), SQL_SUCCESS);
    SQLINTEGER bound = 77;
    ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, &bound, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(SQLFreeHandle(SQL_HANDLE_DESC, ard), SQL_SUCCESS);
    ASSERT_EQ(SQLGetStmtAttr(hStmt, SQL_ATTR_APP_ROW_DESC, &current, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(current, implicit);
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_EQ(bound, 77);
}

TEST_F(NumericTextTest, ShortBufferForDateText) {
    const struct { const char* sql; const char* text; } cases[] = {
        { "SELECT CAST('2026-12-24' AS DATE) FROM RDB$DATABASE", "2026-12-24" },
        { "SELECT CAST('10:20:30' AS TIME) FROM RDB$DATABASE", "10:20:30" },
        { "SELECT CAST('2026-12-24 10:20:30' AS TIMESTAMP) FROM RDB$DATABASE", "2026-12-24 10:20:30" },
    };
    for (const auto& item : cases) {
        const std::string expected = item.text;
        ExecDirect(item.sql);
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);

        // No room for the terminator
        char buffer[64];
        memset(buffer, '#', sizeof(buffer));
        SQLLEN length = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, buffer, (SQLLEN)expected.size(), &length), SQL_SUCCESS_WITH_INFO)
            << item.sql;
        EXPECT_NE(GetOdbcError(SQL_HANDLE_STMT, hStmt).find("01004"), std::string::npos) << item.sql;
        EXPECT_EQ(std::string(buffer, strnlen(buffer, sizeof(buffer))), expected.substr(0, expected.size() - 1));
        EXPECT_EQ(length, (SQLLEN)expected.size());
        ReallocStmt();

        ExecDirect(item.sql);
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, buffer, (SQLLEN)expected.size() + 1, &length), SQL_SUCCESS);
        EXPECT_STREQ(buffer, item.text);
        ReallocStmt();
    }
}

TEST_F(NumericTextTest, BlankTextIsStillZero) {
    ExecDirect("SELECT '   ' FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER value = -1;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &value, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(value, 0);
}

#include "test_helpers.h"
#include <string>

class NumericRangeTest : public OdbcConnectedTest {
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
            ExecIgnoreError("DROP TRIGGER NUMLOSS_TR");
            ExecIgnoreError("DROP EXCEPTION NUMLOSS_EX");
            ExecIgnoreError("DROP TABLE NUMLOSS_T");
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
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO NUMLOSS_T VALUES (?)", SQL_NTS);
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        return ret;
    }
};

// ===== numeric range =====

TEST_F(NumericRangeTest, NarrowingResultsReportOutOfRange) {
    ASSERT_TRUE(SQL_SUCCEEDED(Run(
        "SELECT CAST(5000000000 AS BIGINT), CAST(1e10 AS DOUBLE PRECISION), 100000,"
        " CAST(5000000000 AS NUMERIC(18,2)), -1, 40000, CAST(-32768 AS SMALLINT),"
        " CAST(-129 AS SMALLINT) FROM RDB$DATABASE")));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER number = 0;
    SQLSMALLINT shortValue = 0;
    SQLUINTEGER positive = 0;
    SQLUSMALLINT word = 0;
    SQLSCHAR tiny = 0;
    SQLLEN length = 0;
    auto expectOutOfRange = [&](SQLUSMALLINT column, SQLSMALLINT type, void* target) {
        EXPECT_EQ(SQLGetData(hStmt, column, type, target, 0, &length), SQL_ERROR) << column;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22003") << column;
    };
    expectOutOfRange(1, SQL_C_SLONG, &number);
    expectOutOfRange(2, SQL_C_SLONG, &number);
    expectOutOfRange(3, SQL_C_SSHORT, &shortValue);
    expectOutOfRange(4, SQL_C_SLONG, &number);
    expectOutOfRange(5, SQL_C_ULONG, &positive);
    EXPECT_EQ(SQLGetData(hStmt, 6, SQL_C_USHORT, &word, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(word, 40000);
    EXPECT_EQ(SQLGetData(hStmt, 7, SQL_C_SSHORT, &shortValue, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(shortValue, -32768);
    expectOutOfRange(8, SQL_C_STINYINT, &tiny);
}

TEST_F(NumericRangeTest, NarrowingParametersAreRejected) {
    ExecDirect("CREATE TABLE NUMLOSS_T (ID SMALLINT)");
    SQLINTEGER big = 100000;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &big, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(Run("INSERT INTO NUMLOSS_T VALUES (?)"), SQL_ERROR);
    SQLUSMALLINT unsignedValue = 40000;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_USHORT, SQL_SMALLINT, 0, 0, &unsignedValue, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(Run("INSERT INTO NUMLOSS_T VALUES (?)"), SQL_ERROR);
    big = -32768;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &big, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(Run("INSERT INTO NUMLOSS_T VALUES (?)"), SQL_SUCCESS);
    SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
    EXPECT_EQ(FirstColumn("SELECT COUNT(*) FROM NUMLOSS_T"), "1");
}

TEST_F(NumericRangeTest, TinyintParameterKeepsItsSign) {
    ExecDirect("CREATE TABLE NUMLOSS_T (V DOUBLE PRECISION)");
    SQLSCHAR negative = -1;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_STINYINT, SQL_DOUBLE, 0, 0, &negative, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(Run("INSERT INTO NUMLOSS_T VALUES (?)"), SQL_SUCCESS);
    SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
    EXPECT_EQ(FirstColumn("SELECT CAST(V AS INTEGER) FROM NUMLOSS_T"), "-1");
}

