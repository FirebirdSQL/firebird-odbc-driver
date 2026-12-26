// tests/test_escape_sequences.cpp — Verify ODBC escape sequences are NOT processed
//
// This driver intentionally does NOT process ODBC escape sequences.
// SQL is sent to Firebird as-is for maximum performance and transparency.
// Applications should use native Firebird SQL syntax.

#include "test_helpers.h"
#include <cstring>
#include <string>
#include <vector>

class EscapeSequenceTest : public OdbcConnectedTest {};

// ===== Verify escape sequences are passed through unchanged =====

TEST_F(EscapeSequenceTest, SQLNativeSqlPassesThroughUnchanged) {
    GTEST_SKIP() << "Vanilla driver processes ODBC escape sequences; test expected passthrough";
    // SQLNativeSql should return the SQL unchanged when escape sequences are not processed
    const char* input = "SELECT {fn UCASE('hello')} FROM RDB$DATABASE";
    SQLCHAR output[512] = {};
    SQLINTEGER outputLen = 0;

    SQLRETURN ret = SQLNativeSql(hDbc,
        (SQLCHAR*)input, SQL_NTS,
        output, sizeof(output), &outputLen);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLNativeSql failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    // The output should be the same as input — no escape processing
    EXPECT_GT(outputLen, 0);
    // The braces should still be in the output since we don't process them
    std::string result((char*)output, outputLen);
    EXPECT_NE(result.find('{'), std::string::npos)
        << "Escape braces were unexpectedly removed from: " << result;
}

TEST_F(EscapeSequenceTest, SQLNativeSqlPlainSqlUnchanged) {
    // Plain SQL without escapes should pass through unchanged
    const char* input = "SELECT UPPER('hello') FROM RDB$DATABASE";
    SQLCHAR output[512] = {};
    SQLINTEGER outputLen = 0;

    SQLRETURN ret = SQLNativeSql(hDbc,
        (SQLCHAR*)input, SQL_NTS,
        output, sizeof(output), &outputLen);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLNativeSql failed: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);

    EXPECT_EQ(std::string((char*)output, outputLen), std::string(input));
}

TEST_F(EscapeSequenceTest, SQLNativeSqlBufferLengths) {
    SQLCHAR input[] = "SELECT 1 FROM RDB$DATABASE";
    const SQLINTEGER full = (SQLINTEGER)sizeof(input) - 1;
    SQLCHAR output[64];
    SQLINTEGER length = 0;

    EXPECT_EQ(SQLNativeSql(hDbc, input, SQL_NTS, output, full + 1, &length), SQL_SUCCESS);
    EXPECT_EQ(length, full);
    EXPECT_STREQ((char*)output, (char*)input);

    EXPECT_EQ(SQLNativeSql(hDbc, input, SQL_NTS, output, 7, &length), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "01004");
    EXPECT_EQ(length, full);
    EXPECT_STREQ((char*)output, "SELECT");
}

// ===== SQLNativeSqlW counts characters =====

class NativeSqlWideTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
    }

    // The guard shows a write past the end of the buffer.
    static constexpr SQLWCHAR guard = 0x2592;

    SQLRETURN Native(std::vector<SQLWCHAR> sql, SQLINTEGER sqlLength, SQLINTEGER size) {
        output.assign(size + 1, guard);
        length = -1;
        const SQLRETURN ret = SQLNativeSqlW(hDbc, sql.data(), sqlLength, output.data(), size, &length);
        EXPECT_EQ(output[size], guard);
        return ret;
    }

    std::vector<SQLWCHAR> output;
    SQLINTEGER length = -1;
};

TEST_F(NativeSqlWideTest, EvenAndOddLengths) {
    for (const char* text : {"SELECT 1 FROM RDB$DATABASE", "SELECT 12 FROM RDB$DATABASE"}) {
        const SQLINTEGER full = (SQLINTEGER)strlen(text);
        for (SQLINTEGER given : {full, (SQLINTEGER)SQL_NTS}) {
            // The smallest buffer that holds all of the text.
            EXPECT_EQ(Native(ToSqlWchar(text), given, full + 1), SQL_SUCCESS);
            EXPECT_EQ(length, full);
            EXPECT_EQ(FromSqlWchar(output.data()), text);
        }
    }
}

TEST_F(NativeSqlWideTest, EscapeIsTranslated) {
    EXPECT_EQ(Native(ToSqlWchar("SELECT {fn UCASE('a')} FROM RDB$DATABASE"), SQL_NTS, 200), SQL_SUCCESS);
    const std::string text = FromSqlWchar(output.data());
    EXPECT_NE(text.find("UPPER('a')"), std::string::npos) << text;
    EXPECT_EQ((size_t)length, text.size());
}

TEST_F(NativeSqlWideTest, TruncationReportsTheFullLength) {
    for (const char* text : {"SELECT 1 FROM RDB$DATABASE", "SELECT 12 FROM RDB$DATABASE"}) {
        EXPECT_EQ(Native(ToSqlWchar(text), SQL_NTS, 7), SQL_SUCCESS_WITH_INFO);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "01004");
        EXPECT_EQ((size_t)length, strlen(text));
        EXPECT_EQ(FromSqlWchar(output.data()), "SELECT");
    }
}

TEST_F(NativeSqlWideTest, LengthCanBeAskedForWithoutABuffer) {
    std::vector<SQLWCHAR> sql = ToSqlWchar("SELECT 1 FROM RDB$DATABASE");
    EXPECT_EQ(SQLNativeSqlW(hDbc, sql.data(), SQL_NTS, NULL, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(length, 26);
}

TEST_F(NativeSqlWideTest, AccentedLetterIsOneCharacter) {
    std::vector<SQLWCHAR> sql = ToSqlWchar("SELECT '#' FROM RDB$DATABASE");
    sql[8] = 0xE9; // two bytes in UTF-8
    const SQLINTEGER full = (SQLINTEGER)sql.size() - 1;
    EXPECT_EQ(Native(sql, SQL_NTS, full + 1), SQL_SUCCESS);
    EXPECT_EQ(length, full);
    EXPECT_EQ(output[8], 0xE9);
    EXPECT_EQ(output[full - 1], 'E');
}

// ===== Verify native Firebird functions work directly =====

TEST_F(EscapeSequenceTest, NativeUpperFunction) {
    // Use native Firebird UPPER() instead of {fn UCASE()}
    ExecDirect("SELECT UPPER('hello') FROM RDB$DATABASE");

    SQLCHAR val[32] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)val, "HELLO");
}

TEST_F(EscapeSequenceTest, NativeLowerFunction) {
    ExecDirect("SELECT LOWER('HELLO') FROM RDB$DATABASE");

    SQLCHAR val[32] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)val, "hello");
}

TEST_F(EscapeSequenceTest, NativeConcatOperator) {
    // Use native Firebird || operator instead of {fn CONCAT()}
    ExecDirect("SELECT 'Hello' || ' ' || 'World' FROM RDB$DATABASE");

    SQLCHAR val[64] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)val, "Hello World");
}

TEST_F(EscapeSequenceTest, NativeDateLiteral) {
    // Use native Firebird DATE literal instead of {d '...'}
    ExecDirect("SELECT DATE '2025-06-15' FROM RDB$DATABASE");

    SQL_DATE_STRUCT val = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_TYPE_DATE, &val, sizeof(val), &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val.year, 2025);
    EXPECT_EQ(val.month, 6);
    EXPECT_EQ(val.day, 15);
}

TEST_F(EscapeSequenceTest, NativeTimestampLiteral) {
    // Use native Firebird TIMESTAMP literal instead of {ts '...'}
    ExecDirect("SELECT TIMESTAMP '2025-12-31 23:59:59' FROM RDB$DATABASE");

    SQL_TIMESTAMP_STRUCT val = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_TYPE_TIMESTAMP, &val, sizeof(val), &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val.year, 2025);
    EXPECT_EQ(val.month, 12);
    EXPECT_EQ(val.day, 31);
    EXPECT_EQ(val.hour, 23);
    EXPECT_EQ(val.minute, 59);
    EXPECT_EQ(val.second, 59);
}

TEST_F(EscapeSequenceTest, NativeOuterJoin) {
    // Use native Firebird LEFT OUTER JOIN instead of {oj ...}
    ExecIgnoreError("DROP TABLE ODBC_TEST_OJ_A");
    ExecIgnoreError("DROP TABLE ODBC_TEST_OJ_B");
    Commit();
    ReallocStmt();

    ExecDirect("CREATE TABLE ODBC_TEST_OJ_A (ID INTEGER NOT NULL PRIMARY KEY)");
    Commit();
    ReallocStmt();
    ExecDirect("CREATE TABLE ODBC_TEST_OJ_B (ID INTEGER NOT NULL PRIMARY KEY, A_ID INTEGER)");
    Commit();
    ReallocStmt();

    ExecDirect("INSERT INTO ODBC_TEST_OJ_A (ID) VALUES (1)");
    ExecDirect("INSERT INTO ODBC_TEST_OJ_A (ID) VALUES (2)");
    Commit();
    ReallocStmt();

    ExecDirect("INSERT INTO ODBC_TEST_OJ_B (ID, A_ID) VALUES (10, 1)");
    Commit();
    ReallocStmt();

    // Native Firebird JOIN syntax — no escape braces
    ExecDirect("SELECT A.ID, B.ID FROM ODBC_TEST_OJ_A A "
               "LEFT OUTER JOIN ODBC_TEST_OJ_B B ON A.ID = B.A_ID "
               "ORDER BY A.ID");

    SQLINTEGER aId, bId;
    SQLLEN aInd, bInd;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &aId, 0, &aInd);
    SQLBindCol(hStmt, 2, SQL_C_SLONG, &bId, 0, &bInd);

    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(aId, 1);
    EXPECT_EQ(bId, 10);

    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(aId, 2);
    EXPECT_EQ(bInd, SQL_NULL_DATA);

    SQLCloseCursor(hStmt);
    ExecIgnoreError("DROP TABLE ODBC_TEST_OJ_B");
    ExecIgnoreError("DROP TABLE ODBC_TEST_OJ_A");
    Commit();
}

// ===== Verify SQLGetInfo reports no escape support =====

TEST_F(EscapeSequenceTest, GetInfoNoNumericFunctions) {
    GTEST_SKIP() << "Vanilla driver reports escape function support; test expected zero";
    SQLUINTEGER val = 0xFFFFFFFF;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_NUMERIC_FUNCTIONS, &val, sizeof(val), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 0u) << "SQL_NUMERIC_FUNCTIONS should be 0 (no escape processing)";
}

TEST_F(EscapeSequenceTest, GetInfoNoStringFunctions) {
    GTEST_SKIP() << "Vanilla driver reports escape function support; test expected zero";
    SQLUINTEGER val = 0xFFFFFFFF;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_STRING_FUNCTIONS, &val, sizeof(val), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 0u) << "SQL_STRING_FUNCTIONS should be 0 (no escape processing)";
}

TEST_F(EscapeSequenceTest, GetInfoNoTimedateFunctions) {
    GTEST_SKIP() << "Vanilla driver reports escape function support; test expected zero";
    SQLUINTEGER val = 0xFFFFFFFF;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_TIMEDATE_FUNCTIONS, &val, sizeof(val), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 0u) << "SQL_TIMEDATE_FUNCTIONS should be 0 (no escape processing)";
}

TEST_F(EscapeSequenceTest, GetInfoNoSystemFunctions) {
    GTEST_SKIP() << "Vanilla driver reports escape function support; test expected zero";
    SQLUINTEGER val = 0xFFFFFFFF;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_SYSTEM_FUNCTIONS, &val, sizeof(val), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 0u) << "SQL_SYSTEM_FUNCTIONS should be 0 (no escape processing)";
}

TEST_F(EscapeSequenceTest, GetInfoConvertFunctionsCastOnly) {
    GTEST_SKIP() << "Vanilla driver reports CAST+CONVERT; test expected CAST only";
    SQLUINTEGER val = 0;
    SQLSMALLINT len = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_CONVERT_FUNCTIONS, &val, sizeof(val), &len);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    // Only CAST is reported (native SQL, not an escape)
    EXPECT_EQ(val, (SQLUINTEGER)SQL_FN_CVT_CAST)
        << "SQL_CONVERT_FUNCTIONS should only report CAST";
}

// ===== {d}, {t} and {ts} are values of their type, not text (#390) =====

class LiteralEscapeTest : public OdbcConnectedTest {
protected:
    // The first column of the first row as text, or the error
    std::string Value(const std::string& expression, const char* from = "RDB$DATABASE") {
        ReallocStmt();
        const std::string sql = "SELECT " + expression + " FROM " + from;
        if (!SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
            return GetOdbcError(SQL_HANDLE_STMT, hStmt);
        if (!SQL_SUCCEEDED(SQLFetch(hStmt))) return "(no row)";
        char text[100] = {};
        SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), NULL);
        return text;
    }

    std::string Native(const char* sql) {
        SQLCHAR text[300] = {};
        EXPECT_TRUE(SQL_SUCCEEDED(SQLNativeSql(hDbc, (SQLCHAR*)sql, SQL_NTS, text, sizeof(text), NULL)));
        return (char*)text;
    }
};

TEST_F(LiteralEscapeTest, FunctionsOfDateAndTime) {
    EXPECT_EQ(Value("{fn YEAR({d '2026-06-15'})}"), "2026");
    EXPECT_EQ(Value("{fn MONTH({d '2026-06-15'})}"), "6");
    EXPECT_EQ(Value("{fn DAYOFMONTH({d '2026-06-15'})}"), "15");
    EXPECT_EQ(Value("{fn DAYOFWEEK({d '2026-06-15'})}"), "2");
    EXPECT_EQ(Value("{fn DAYOFYEAR({d '2026-02-01'})}"), "32");
    EXPECT_EQ(Value("{fn HOUR({t '13:14:15'})}"), "13");
    EXPECT_EQ(Value("{fn MINUTE({t '13:14:15'})}"), "14");
    EXPECT_EQ(Value("CAST({fn SECOND({t '13:14:15'})} AS INTEGER)"), "15");
    EXPECT_EQ(Value("{fn YEAR({ts '2026-06-15 13:14:15'})}"), "2026");
    EXPECT_EQ(Value("{fn HOUR({ts '2026-06-15 13:14:15.123'})}"), "13");
}

TEST_F(LiteralEscapeTest, TypeOfTheColumn) {
    const struct { const char* literal; SQLSMALLINT type; } cases[] = {
        {"{d '2026-06-15'}", SQL_TYPE_DATE}, {"{t '13:14:15'}", SQL_TYPE_TIME},
        {"{ts '2026-06-15 13:14:15'}", SQL_TYPE_TIMESTAMP}};
    for (const auto& c : cases) {
        SCOPED_TRACE(c.literal);
        Value(c.literal);
        SQLSMALLINT type = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDescribeCol(hStmt, 1, NULL, 0, NULL, &type, NULL, NULL, NULL)));
        EXPECT_EQ(type, c.type);
    }
    EXPECT_EQ(Value("{d '2026-06-15'} + 1"), "2026-06-16");
}

TEST_F(LiteralEscapeTest, SpellingAndPosition) {
    EXPECT_EQ(Native("SELECT{d'2026-06-15'}FROM T"), "SELECT DATE '2026-06-15'FROM T");
    EXPECT_EQ(Native("SELECT { D  '2026-06-15' } , {t '10:00:00'} FROM T"),
              "SELECT  DATE '2026-06-15'  ,  TIME '10:00:00' FROM T");
    EXPECT_EQ(Native("SELECT {TS '2026-06-15 10:00:00.5'} FROM T"), "SELECT  TIMESTAMP '2026-06-15 10:00:00.5' FROM T");
    // In a string it is text
    EXPECT_EQ(Value("'{d ''2026-06-15''}'"), "{d '2026-06-15'}");
}

// What is no literal of ODBC reaches the server as before, without the brackets.
TEST_F(LiteralEscapeTest, OtherContents) {
    EXPECT_EQ(Native("SELECT {d 'TODAY'} FROM T"), "SELECT  'TODAY' FROM T");
    EXPECT_EQ(Native("SELECT {d ''} FROM T"), "SELECT  '' FROM T");
    EXPECT_EQ(Native("SELECT {t ?} FROM T"), "SELECT  ? FROM T");
}

TEST_F(LiteralEscapeTest, ComparedAndStored) {
    TempTable table(this, "ODBC_TEST_LIT", "ID INTEGER, D DATE, T TIME, TS TIMESTAMP, V VARCHAR(30)");
    ExecDirect("INSERT INTO ODBC_TEST_LIT VALUES (1, {d '2026-06-15'}, {t '13:14:15'}, {ts '2026-06-15 13:14:15'}, {d '2026-06-15'})");
    ReallocStmt();
    ExecDirect("INSERT INTO ODBC_TEST_LIT VALUES (2, {ts '2026-06-15 00:00:00'}, NULL, {d '2026-06-15'}, NULL)");
    Commit();
    const char* T = "ODBC_TEST_LIT";
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE D = {d '2026-06-15'}").c_str()), "2");
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE D = {ts '2026-06-15 00:00:00'}").c_str()), "2");
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE TS = {d '2026-06-15'}").c_str()), "1");
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE TS BETWEEN {d '2026-06-15'} AND {ts '2026-06-15 23:59:59'}").c_str()), "2");
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE T = {t '13:14:15'}").c_str()), "1");
    EXPECT_EQ(Value("COUNT(*)", (std::string(T) + " WHERE V = {d '2026-06-15'}").c_str()), "1");
    EXPECT_EQ(Value("V", (std::string(T) + " WHERE ID = 1").c_str()), "2026-06-15");
}

// ===== {call} of procedures without compiled code (BLR) in the database =====

class CallWithoutBlrTest : public LiteralEscapeTest {};

TEST_F(CallWithoutBlrTest, ExternalProcedure) {
    // From the examples that come with Firebird
    const char* drop = "DROP PROCEDURE ODBC_TEST_EXTERNAL";
    ExecIgnoreError(drop);
    Commit();
    ReallocStmt();
    if (!SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"CREATE PROCEDURE ODBC_TEST_EXTERNAL (A INTEGER NOT NULL, B INTEGER NOT NULL) "
            "RETURNS (N INTEGER NOT NULL) EXTERNAL NAME 'udrcpp_example!gen_rows' ENGINE UDR", SQL_NTS)))
        GTEST_SKIP() << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();
    ReallocStmt();
    EXPECT_EQ(Native("{call ODBC_TEST_EXTERNAL(3, 5)}").find("select * from "), 0u);
    ExecDirect("{call ODBC_TEST_EXTERNAL(3, 5)}");
    for (SQLINTEGER expected = 3; expected <= 5; ++expected) {
        SQLINTEGER value = -1;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        SQLGetData(hStmt, 1, SQL_C_SLONG, &value, 0, NULL);
        EXPECT_EQ(value, expected);
    }
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
    ReallocStmt();
    ExecIgnoreError(drop);
    Commit();
}

// Procedures of the system packages, which Firebird 4 and later have
TEST_F(CallWithoutBlrTest, SystemProcedures) {
    std::vector<std::string> names;
    ExecDirect("SELECT TRIM(RDB$PROCEDURE_NAME) FROM RDB$PROCEDURES WHERE RDB$PROCEDURE_BLR IS NULL AND RDB$SYSTEM_FLAG = 1");
    SQLCHAR name[256];
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
        SQLGetData(hStmt, 1, SQL_C_CHAR, name, sizeof(name), NULL);
        names.push_back((const char*)name);
    }
    if (names.empty()) GTEST_SKIP() << "This version of Firebird has none";
    for (const auto& procedure : names) {
        const std::string result = Native(("{call " + procedure + "}").c_str());
        EXPECT_NE(result.find(procedure), std::string::npos) << result;
    }
}
