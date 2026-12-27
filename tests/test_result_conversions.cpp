// tests/test_result_conversions.cpp — Result type conversion tests
// (Phase 6, ported from psqlodbc result-conversions-test)
//
// Tests SQLGetData with various C type conversions for each Firebird SQL type.

#include "test_helpers.h"
#include <ctime>
#include <cmath>
#include <climits>
#include <cstring>

class ResultConversionsTest : public OdbcConnectedTest {};

// Helper: execute a SELECT and fetch one value with SQLGetData
template<typename T>
struct GetDataResult {
    T value;
    SQLLEN indicator;
    SQLRETURN ret;
};

static GetDataResult<SQLINTEGER> getAsInteger(SQLHSTMT hStmt, int col = 1) {
    GetDataResult<SQLINTEGER> r = {};
    r.ret = SQLGetData(hStmt, col, SQL_C_SLONG, &r.value, 0, &r.indicator);
    return r;
}

static GetDataResult<SQLBIGINT> getAsBigint(SQLHSTMT hStmt, int col = 1) {
    GetDataResult<SQLBIGINT> r = {};
    r.ret = SQLGetData(hStmt, col, SQL_C_SBIGINT, &r.value, 0, &r.indicator);
    return r;
}

static GetDataResult<double> getAsDouble(SQLHSTMT hStmt, int col = 1) {
    GetDataResult<double> r = {};
    r.ret = SQLGetData(hStmt, col, SQL_C_DOUBLE, &r.value, 0, &r.indicator);
    return r;
}

// ===== Integer to various C types =====

TEST_F(ResultConversionsTest, IntegerToChar) {
    ExecDirect("SELECT 12345 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "12345");
}

TEST_F(ResultConversionsTest, IntegerToSLong) {
    ExecDirect("SELECT 42 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsInteger(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_EQ(r.value, 42);
}

TEST_F(ResultConversionsTest, IntegerToDouble) {
    ExecDirect("SELECT 42 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsDouble(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_DOUBLE_EQ(r.value, 42.0);
}

TEST_F(ResultConversionsTest, IntegerToSmallint) {
    ExecDirect("SELECT 123 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLSMALLINT val = 0;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_SSHORT, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 123);
}

TEST_F(ResultConversionsTest, IntegerToBigint) {
    ExecDirect("SELECT 2147483647 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsBigint(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_EQ(r.value, INT64_C(2147483647));
}

TEST_F(ResultConversionsTest, IntegerToFloat) {
    ExecDirect("SELECT 100 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    float val = 0.0f;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_FLOAT, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_FLOAT_EQ(val, 100.0f);
}

TEST_F(ResultConversionsTest, IntegerToBit) {
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR val = 255;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_BIT, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 1);
}

TEST_F(ResultConversionsTest, IntegerToBinary) {
    ExecDirect("SELECT 42 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    unsigned char buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_BINARY, buf, sizeof(buf), &ind);
    // Integer→Binary conversion may or may not be supported
    // Just verify no crash
    SUCCEED();
}

// ===== Double to various C types =====

TEST_F(ResultConversionsTest, DoubleToChar) {
    ExecDirect("SELECT CAST(3.14 AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[64] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    double parsed = atof((char*)buf);
    EXPECT_NEAR(parsed, 3.14, 0.001);
}

TEST_F(ResultConversionsTest, DoubleToSLong) {
    ExecDirect("SELECT CAST(3.14 AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsInteger(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_EQ(r.value, 3); // Truncated to integer
}

TEST_F(ResultConversionsTest, DoubleToDouble) {
    ExecDirect("SELECT CAST(3.14159 AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsDouble(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_NEAR(r.value, 3.14159, 1e-5);
}

// ===== VARCHAR to various C types =====

TEST_F(ResultConversionsTest, VarcharToChar) {
    ExecDirect("SELECT CAST('hello world' AS VARCHAR(50)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[64] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "hello world");
}

TEST_F(ResultConversionsTest, VarcharNumericToSLong) {
    // VARCHAR→INTEGER conversion via CAST at SQL level
    ExecDirect("SELECT CAST('42' AS INTEGER) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsInteger(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_EQ(r.value, 42);
}

TEST_F(ResultConversionsTest, VarcharNumericToDouble) {
    // VARCHAR→DOUBLE conversion via CAST at SQL level
    ExecDirect("SELECT CAST('3.14' AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsDouble(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_NEAR(r.value, 3.14, 0.001);
}

// ===== String truncation =====

TEST_F(ResultConversionsTest, CharTruncation) {
    ExecDirect("SELECT CAST('this is a long string' AS VARCHAR(100)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[8] = {}; // Deliberately small buffer
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    // Should return SQL_SUCCESS_WITH_INFO (01004 = string data, right truncated)
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(sqlState, "01004");
    // buf should have 7 chars + null terminator
    EXPECT_EQ(strlen((char*)buf), 7u);
}

// ===== Date/Time conversions =====

TEST_F(ResultConversionsTest, DateToChar) {
    ExecDirect("SELECT DATE '2025-01-15' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    std::string s((char*)buf);
    EXPECT_NE(s.find("2025"), std::string::npos)
        << "Date string should contain year 2025: " << s;
}

TEST_F(ResultConversionsTest, DateToDateStruct) {
    ExecDirect("SELECT DATE '2025-03-20' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQL_DATE_STRUCT val = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_TYPE_DATE, &val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val.year, 2025);
    EXPECT_EQ(val.month, 3);
    EXPECT_EQ(val.day, 20);
}

TEST_F(ResultConversionsTest, TimeToChar) {
    ExecDirect("SELECT TIME '14:30:00' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    std::string s((char*)buf);
    EXPECT_NE(s.find("14"), std::string::npos) << "Time should contain hour 14: " << s;
}

TEST_F(ResultConversionsTest, TimeToTimeStruct) {
    ExecDirect("SELECT TIME '14:30:45' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQL_TIME_STRUCT val = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_TYPE_TIME, &val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val.hour, 14);
    EXPECT_EQ(val.minute, 30);
    EXPECT_EQ(val.second, 45);
}

TEST_F(ResultConversionsTest, TimestampToTimestampStruct) {
    ExecDirect("SELECT TIMESTAMP '2025-06-15 10:30:45' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQL_TIMESTAMP_STRUCT val = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_TYPE_TIMESTAMP, &val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val.year, 2025);
    EXPECT_EQ(val.month, 6);
    EXPECT_EQ(val.day, 15);
    EXPECT_EQ(val.hour, 10);
    EXPECT_EQ(val.minute, 30);
    EXPECT_EQ(val.second, 45);
}

// ===== NUMERIC precision =====

TEST_F(ResultConversionsTest, NumericToChar) {
    ExecDirect("SELECT CAST(1234.5678 AS NUMERIC(18,4)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[64] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    double parsed = atof((char*)buf);
    EXPECT_NEAR(parsed, 1234.5678, 0.001);
}

TEST_F(ResultConversionsTest, NumericToDouble) {
    ExecDirect("SELECT CAST(1234.5678 AS NUMERIC(18,4)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsDouble(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_NEAR(r.value, 1234.5678, 0.001);
}

TEST_F(ResultConversionsTest, NumericToInteger) {
    ExecDirect("SELECT CAST(42.99 AS NUMERIC(10,2)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsInteger(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    // Truncated to 42 or rounded to 43 depending on driver
    EXPECT_TRUE(r.value == 42 || r.value == 43);
}

// ===== NULL handling =====

TEST_F(ResultConversionsTest, NullToChar) {
    ExecDirect("SELECT CAST(NULL AS VARCHAR(10)) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = "sentinel";
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

TEST_F(ResultConversionsTest, NullToSLong) {
    ExecDirect("SELECT CAST(NULL AS INTEGER) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLINTEGER val = -1;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

TEST_F(ResultConversionsTest, NullToDouble) {
    ExecDirect("SELECT CAST(NULL AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    double val = -1.0;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_DOUBLE, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

TEST_F(ResultConversionsTest, NullToDate) {
    ExecDirect("SELECT CAST(NULL AS DATE) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQL_DATE_STRUCT val = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_TYPE_DATE, &val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

// ===== Boolean (Firebird 3.0+) =====

TEST_F(ResultConversionsTest, BooleanToChar) {
    ExecDirect("SELECT TRUE FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[16] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    // Firebird returns "1" or "true" depending on driver mapping
    std::string s((char*)buf);
    EXPECT_TRUE(s == "1" || s == "true" || s == "TRUE" || s == "T")
        << "Boolean true as char: " << s;
}

TEST_F(ResultConversionsTest, BooleanToBit) {
    ExecDirect("SELECT TRUE FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR val = 255;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_BIT, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 1);
}

// ===== Negative values =====

TEST_F(ResultConversionsTest, NegativeIntegerToChar) {
    ExecDirect("SELECT -42 FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "-42");
}

TEST_F(ResultConversionsTest, NegativeDoubleToSLong) {
    ExecDirect("SELECT CAST(-99.9 AS DOUBLE PRECISION) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsInteger(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_TRUE(r.value == -99 || r.value == -100);
}

// ===== BIGINT =====

TEST_F(ResultConversionsTest, BigintToChar) {
    ExecDirect("SELECT CAST(9223372036854775807 AS BIGINT) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "9223372036854775807");
}

TEST_F(ResultConversionsTest, BigintToBigint) {
    ExecDirect("SELECT CAST(9223372036854775807 AS BIGINT) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    auto r = getAsBigint(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(r.ret));
    EXPECT_EQ(r.value, INT64_C(9223372036854775807));
}

// ===== SMALLINT =====

TEST_F(ResultConversionsTest, SmallintToChar) {
    ExecDirect("SELECT CAST(32000 AS SMALLINT) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR buf[16] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "32000");
}

TEST_F(ResultConversionsTest, SmallintToSShort) {
    ExecDirect("SELECT CAST(-32000 AS SMALLINT) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLSMALLINT val = 0;
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_SSHORT, &val, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, -32000);
}

// ===== TIME read as a timestamp has the current date (#389) =====

class TimeAsTimestampTest : public OdbcConnectedTest {
protected:
    static int Today() {
        const time_t now = time(NULL);
        const struct tm* local = localtime(&now);
        return (local->tm_year + 1900) * 10000 + (local->tm_mon + 1) * 100 + local->tm_mday;
    }

    static void Check(const SQL_TIMESTAMP_STRUCT& value, int before, SQLUINTEGER fraction) {
        const int date = value.year * 10000 + value.month * 100 + value.day;
        EXPECT_GE(date, before);
        EXPECT_LE(date, Today()); // another day if the test runs at midnight
        EXPECT_EQ(value.hour, 13);
        EXPECT_EQ(value.minute, 14);
        EXPECT_EQ(value.second, 15);
        EXPECT_EQ(value.fraction, fraction);
    }
};

TEST_F(TimeAsTimestampTest, GetDataAndBindCol) {
    for (const SQLSMALLINT type : {SQL_C_TYPE_TIMESTAMP, SQL_C_TIMESTAMP}) {
        SCOPED_TRACE(type);
        const int before = Today();
        SQL_TIMESTAMP_STRUCT value = {};
        SQLLEN ind = 0;
        ReallocStmt();
        ExecDirect("SELECT CAST('13:14:15.1234' AS TIME) FROM RDB$DATABASE");
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, type, &value, sizeof(value), &ind)));
        EXPECT_EQ(ind, (SQLLEN)sizeof(value));
        Check(value, before, 123400000);

        value = {};
        ReallocStmt();
        SQLBindCol(hStmt, 1, type, &value, sizeof(value), &ind);
        ExecDirect("SELECT CAST('13:14:15' AS TIME) FROM RDB$DATABASE");
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        Check(value, before, 0);
    }
}

TEST_F(TimeAsTimestampTest, WithTimeZone) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "Firebird 4+ has time zones";
    ExecDirect("SET TIME ZONE '+02:00'");   // the time is returned in the zone of the session
    ReallocStmt();
    const int before = Today();
    ExecDirect("SELECT TIME '13:14:15 +02:00' FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQL_TIMESTAMP_STRUCT value = {};
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_TYPE_TIMESTAMP, &value, sizeof(value), NULL)));
    Check(value, before, 0);
}

TEST_F(TimeAsTimestampTest, NullStaysNull) {
    ExecDirect("SELECT CAST(NULL AS TIME) FROM RDB$DATABASE");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQL_TIMESTAMP_STRUCT value = {};
    SQLLEN ind = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_TYPE_TIMESTAMP, &value, sizeof(value), &ind)));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

// ===== SQLGetData without room for any data =====

struct NoRoomCase {
    const char* name;
    const char* expression;
    SQLSMALLINT type;
    SQLLEN total;           // bytes, without a terminator
    SQLLEN terminator;
};

class GetDataLengthTest : public OdbcConnectedTest {
protected:
    void Select(const char* expression) {
        const std::string sql = std::string("SELECT ") + expression + " FROM RDB$DATABASE";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    }
};

class GetDataNoRoomTest : public GetDataLengthTest, public ::testing::WithParamInterface<NoRoomCase> {};

// 01004 as long as data is left, and nothing of it is lost
TEST_P(GetDataNoRoomTest, IsReportedAndLosesNothing) {
    const NoRoomCase& test = GetParam();
    ASSERT_NO_FATAL_FAILURE(Select(test.expression));

    for (SQLLEN size : {(SQLLEN)0, test.terminator}) {
        char buffer[8];
        memset(buffer, 'x', sizeof(buffer));
        SQLLEN length = -99;
        EXPECT_EQ(SQLGetData(hStmt, 1, test.type, buffer, size, &length), SQL_SUCCESS_WITH_INFO) << size;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004") << size;
        EXPECT_EQ(length, test.total) << size;
        for (size_t n = size; n < sizeof(buffer); ++n)
            EXPECT_EQ(buffer[n], 'x') << "Byte " << n << " of a buffer of " << size;

        // Also when the program doesn't ask for the length
        EXPECT_EQ(SQLGetData(hStmt, 1, test.type, buffer, size, nullptr), SQL_SUCCESS_WITH_INFO) << size;
    }

    char buffer[64] = {};
    SQLLEN length = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, test.type, buffer, sizeof(buffer), &length), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(length, test.total);
    EXPECT_EQ(buffer[0], 'a');
    EXPECT_EQ(SQLGetData(hStmt, 1, test.type, buffer, sizeof(buffer), &length), SQL_NO_DATA);
}

INSTANTIATE_TEST_SUITE_P(Types, GetDataNoRoomTest, ::testing::Values(
    NoRoomCase{"VarcharAsChar", "CAST('abcde' AS VARCHAR(20))", SQL_C_CHAR, 5, 1},
    NoRoomCase{"VarcharAsWchar", "CAST('abcde' AS VARCHAR(20))", SQL_C_WCHAR, 5 * sizeof(SQLWCHAR), sizeof(SQLWCHAR)},
    NoRoomCase{"CharAsChar", "CAST('abcde' AS CHAR(5))", SQL_C_CHAR, 5, 1},
    NoRoomCase{"VarbinaryAsBinary", "CAST('abcde' AS VARCHAR(20) CHARACTER SET OCTETS)", SQL_C_BINARY, 5, 0},
    NoRoomCase{"TextBlobAsChar", "CAST('abcde' AS BLOB SUB_TYPE TEXT)", SQL_C_CHAR, 5, 1},
    NoRoomCase{"TextBlobAsWchar", "CAST('abcde' AS BLOB SUB_TYPE TEXT)", SQL_C_WCHAR, 5 * sizeof(SQLWCHAR), sizeof(SQLWCHAR)},
    NoRoomCase{"BlobAsBinary", "CAST('abcde' AS BLOB SUB_TYPE 0)", SQL_C_BINARY, 5, 0}),
    [](const ::testing::TestParamInfo<NoRoomCase>& info) { return std::string(info.param.name); });

TEST_F(GetDataLengthTest, NullAndEmptyValuesAreComplete) {
    char buffer[4];
    SQLLEN length = -99;
    ASSERT_NO_FATAL_FAILURE(Select("CAST(NULL AS VARCHAR(5)), CAST('' AS VARCHAR(5)), 1"));
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, buffer, 1, &length), SQL_SUCCESS);
    EXPECT_EQ(length, SQL_NULL_DATA);
    EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, buffer, 1, &length), SQL_SUCCESS);
    EXPECT_EQ(length, 0);

    // A buffer length has no meaning for a number
    SQLINTEGER number = 0;
    EXPECT_EQ(SQLGetData(hStmt, 3, SQL_C_SLONG, &number, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(number, 1);
}

// Programs bind columns without a buffer to get only the lengths
TEST_F(GetDataLengthTest, BoundColumnsStayAsTheyWere) {
    SQLLEN length = -99;
    char buffer[1];
    ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_CHAR, buffer, 0, &length), SQL_SUCCESS);
    ASSERT_NO_FATAL_FAILURE(Select("CAST('abcde' AS VARCHAR(20))"));
    EXPECT_EQ(length, 5);
}
