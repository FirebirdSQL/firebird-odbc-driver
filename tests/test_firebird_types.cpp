// tests/test_firebird_types.cpp — the driver's own C types (ODBC 3.8, #378)

#include "test_helpers.h"
#include "../FirebirdOdbc.h"

#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#ifndef SQL_OV_ODBC3_80
#define SQL_OV_ODBC3_80 380UL
#endif

namespace {

const char* const exactTypes = "SetCompatBind={int128 to varchar;decfloat to varchar;time zone to varchar};";

SQL_FB_INT128_STRUCT Int128(SQLBIGINT high, SQLUBIGINT low, SQLSMALLINT scale = 0) {
    SQL_FB_INT128_STRUCT value = {};
    value.high = high;
    value.low = low;
    value.scale = scale;
    return value;
}

SQL_FB_DECFLOAT_STRUCT Decfloat(SQLUBIGINT high, SQLUBIGINT low, SQLINTEGER exponent, SQLSMALLINT sign = 0,
                                SQLSMALLINT kind = SQL_FB_DECFLOAT_FINITE) {
    SQL_FB_DECFLOAT_STRUCT value = {};
    value.high = high;
    value.low = low;
    value.exponent = exponent;
    value.sign = sign;
    value.kind = kind;
    return value;
}

SQL_FB_TIME_TZ_STRUCT Time(int hour, int minute, int second, SQLUINTEGER fraction, const char* zone) {
    SQL_FB_TIME_TZ_STRUCT value = {};
    value.hour = (SQLUSMALLINT)hour;
    value.minute = (SQLUSMALLINT)minute;
    value.second = (SQLUSMALLINT)second;
    value.fraction = fraction;
    memcpy(value.timezone, zone, strlen(zone));
    return value;
}

SQL_FB_TIMESTAMP_TZ_STRUCT Timestamp(int year, int month, int day, int hour, int minute, int second,
                                     SQLUINTEGER fraction, const char* zone) {
    SQL_FB_TIMESTAMP_TZ_STRUCT value = {};
    value.year = (SQLSMALLINT)year;
    value.month = (SQLUSMALLINT)month;
    value.day = (SQLUSMALLINT)day;
    value.hour = (SQLUSMALLINT)hour;
    value.minute = (SQLUSMALLINT)minute;
    value.second = (SQLUSMALLINT)second;
    value.fraction = fraction;
    memcpy(value.timezone, zone, strlen(zone));
    return value;
}

std::string Show(const SQL_FB_INT128_STRUCT& v) {
    return std::to_string(v.high) + ":" + std::to_string(v.low) + " scale " + std::to_string(v.scale);
}
std::string Show(const SQL_FB_DECFLOAT_STRUCT& v) {
    return std::to_string(v.sign) + " " + std::to_string(v.high) + ":" + std::to_string(v.low) + " E" +
           std::to_string(v.exponent) + " kind " + std::to_string(v.kind);
}
std::string Show(const SQL_FB_TIME_TZ_STRUCT& v) {
    return std::to_string(v.hour) + ":" + std::to_string(v.minute) + ":" + std::to_string(v.second) + "." +
           std::to_string(v.fraction) + " " + (const char*)v.timezone;
}
std::string Show(const SQL_FB_TIMESTAMP_TZ_STRUCT& v) {
    return std::to_string(v.year) + "-" + std::to_string(v.month) + "-" + std::to_string(v.day) + " " +
           std::to_string(v.hour) + ":" + std::to_string(v.minute) + ":" + std::to_string(v.second) + "." +
           std::to_string(v.fraction) + " " + (const char*)v.timezone;
}

SQLSMALLINT TypeOf(const SQL_FB_INT128_STRUCT&) { return SQL_C_FB_INT128; }
SQLSMALLINT TypeOf(const SQL_FB_DECFLOAT_STRUCT&) { return SQL_C_FB_DECFLOAT; }
SQLSMALLINT TypeOf(const SQL_FB_TIME_TZ_STRUCT&) { return SQL_C_FB_TIME_TZ; }
SQLSMALLINT TypeOf(const SQL_FB_TIMESTAMP_TZ_STRUCT&) { return SQL_C_FB_TIMESTAMP_TZ; }

const SQLUBIGINT allBits = ~(SQLUBIGINT)0;
const SQLBIGINT mostNegative = (SQLBIGINT)((SQLUBIGINT)1 << 63);

}  // namespace

class FirebirdTypesTest : public OdbcConnectedTest {
public:
    void SetUp() override {
        if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        Connect(exactTypes);
    }

    void Connect(const char* options) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3_80, 0)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc)));
        std::string text = GetConnectionString();
        if (text.back() != ';') text += ';';
        text += options;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, NULL, (SQLCHAR*)text.c_str(), SQL_NTS, NULL, 0, NULL,
                                                   SQL_DRIVER_NOPROMPT)))
            << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt)));
    }

    void Execute(const std::string& sql) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
            << sql << "\n" << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    std::string State() { return GetSqlState(SQL_HANDLE_STMT, hStmt); }

    // Reads one value with SQLGetData and compares it
    template <typename T>
    void ExpectValue(const std::string& expression, const T& expected) {
        SCOPED_TRACE(expression);
        ASSERT_NO_FATAL_FAILURE(Execute("SELECT " + expression + " FROM RDB$DATABASE"));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        T value;
        memset(&value, 0x55, sizeof(value));
        SQLLEN length = 0;
        ASSERT_EQ(SQLGetData(hStmt, 1, TypeOf(expected), &value, sizeof(value), &length), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(length, (SQLLEN)sizeof(T));
        EXPECT_EQ(Show(value), Show(expected));
    }

    // Reads a value that must be refused
    void ExpectRefused(const std::string& expression, SQLSMALLINT type, const char* state) {
        SCOPED_TRACE(expression);
        ASSERT_NO_FATAL_FAILURE(Execute("SELECT " + expression + " FROM RDB$DATABASE"));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        char value[200];
        memset(value, 0x55, sizeof(value));
        EXPECT_EQ(SQLGetData(hStmt, 1, type, value, sizeof(value), NULL), SQL_ERROR);
        EXPECT_EQ(State(), state) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(value[0], 0x55) << "a refused value must not be written";
    }

    // Sends a value and returns the text the server makes of it
    template <typename T>
    std::string Send(const std::string& type, T value, SQLRETURN* result = nullptr) {
        SQLFreeStmt(hStmt, SQL_CLOSE);
        SQLLEN length = sizeof(value);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, TypeOf(value), SQL_VARCHAR, 60, 0,
                                                   &value, sizeof(value), &length)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        const std::string sql = "SELECT CAST(CAST(? AS " + type + ") AS VARCHAR(100)) FROM RDB$DATABASE";
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        // Firebird 6 converts the value, and so refuses it, only when the row is read
        if (SQL_SUCCEEDED(ret)) ret = SQLFetch(hStmt);
        if (result) *result = ret;
        std::string text;
        if (!SQL_SUCCEEDED(ret)) {
            if (!result) ADD_FAILURE() << sql << "\n" << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            text = State();
        } else {
            char buffer[101] = {};
            EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_CHAR, buffer, sizeof(buffer), NULL)));
            text = buffer;
        }
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        return text;
    }

    template <typename T>
    std::string SendRefused(const std::string& type, T value) {
        SQLRETURN result = SQL_SUCCESS;
        const std::string state = Send(type, value, &result);
        EXPECT_EQ(result, SQL_ERROR) << state;
        return state;
    }
};

#define NEEDS_FIREBIRD_4() \
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "These types need Firebird 4"

// ===== Reading text, with every version =====

TEST_F(FirebirdTypesTest, ReadsTextColumns) {
    ExpectValue("CAST('12345678901234567890.12' AS VARCHAR(40))", Int128(66, 17082781258626382356ULL, 2));
    ExpectValue("CAST('-1.50' AS CHAR(20))", Decfloat(0, 150, -2, 1));
    ExpectValue("CAST('10:11:12.5 +02:00' AS VARCHAR(40))", Time(10, 11, 12, 500000000, "+02:00"));
    ExpectValue("CAST('2024-10-27 02:30:00.1234 Europe/Berlin' AS VARCHAR(60))",
                Timestamp(2024, 10, 27, 2, 30, 0, 123400000, "Europe/Berlin"));
}

TEST_F(FirebirdTypesTest, RefusesTextThatIsNoValue) {
    for (const char* text : {"", "abc", "1.2.3", "1E", "--1", "12 34"}) {
        const std::string value = "CAST('" + std::string(text) + "' AS VARCHAR(60))";
        ExpectRefused(value, SQL_C_FB_INT128, "22018");
        ExpectRefused(value, SQL_C_FB_DECFLOAT, "22018");
    }
    for (const char* text : {"", "10:11:12", "10:11:12 ", "1:2:3 UTC", "2024-01-02 10:11:12"}) {
        const std::string value = "CAST('" + std::string(text) + "' AS VARCHAR(60))";
        ExpectRefused(value, SQL_C_FB_TIME_TZ, "22007");
        ExpectRefused(value, SQL_C_FB_TIMESTAMP_TZ, "22007");
    }
    // The name of the zone has to fit
    ExpectRefused("CAST('10:11:12 " + std::string(64, 'x') + "' AS VARCHAR(100))", SQL_C_FB_TIME_TZ, "22007");
    // More than 128 bits, and one more than the largest INT128
    ExpectRefused("CAST('999999999999999999999999999999999999999999' AS VARCHAR(60))", SQL_C_FB_INT128, "22003");
    ExpectRefused("CAST('170141183460469231731687303715884105728' AS VARCHAR(60))", SQL_C_FB_INT128, "22003");
}

TEST_F(FirebirdTypesTest, OtherColumnsAreRefused) {
    ExpectRefused("CAST(1.5 AS DOUBLE PRECISION)", SQL_C_FB_DECFLOAT, "07006");
    ExpectRefused("CAST('2024-01-02 10:11:12' AS TIMESTAMP)", SQL_C_FB_TIMESTAMP_TZ, "07006");
    ExpectRefused("CAST('text' AS BLOB SUB_TYPE TEXT)", SQL_C_FB_INT128, "07006");
}

TEST_F(FirebirdTypesTest, UnknownDriverTypesAreRefused) {
    char value[200] = {};
    for (int type : {0x4000, 0x4005, 0x7FFF}) {
        EXPECT_EQ(SQLBindCol(hStmt, 1, (SQLSMALLINT)type, value, sizeof(value), NULL), SQL_ERROR) << type;
        EXPECT_EQ(State(), "HY003") << type;
        EXPECT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, (SQLSMALLINT)type, SQL_VARCHAR, 60, 0, value,
                                   sizeof(value), NULL), SQL_ERROR) << type;
        ASSERT_NO_FATAL_FAILURE(Execute("SELECT 1 FROM RDB$DATABASE"));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
        EXPECT_EQ(SQLGetData(hStmt, 1, (SQLSMALLINT)type, value, sizeof(value), NULL), SQL_ERROR) << type;
    }
}

// ===== The types of Firebird 4 =====

TEST_F(FirebirdTypesTest, ReadsInt128) {
    NEEDS_FIREBIRD_4();
    ExpectValue("CAST(0 AS INT128)", Int128(0, 0));
    ExpectValue("CAST(-1 AS INT128)", Int128(-1, allBits));
    ExpectValue("CAST(18446744073709551616 AS INT128)", Int128(1, 0));
    ExpectValue("CAST(170141183460469231731687303715884105727 AS INT128)", Int128(~mostNegative, allBits));
    ExpectValue("CAST('-170141183460469231731687303715884105728' AS INT128)", Int128(mostNegative, 0));
    ExpectValue("CAST(1.23 AS NUMERIC(38, 2))", Int128(0, 123, 2));
    ExpectValue("CAST(-0.0001 AS NUMERIC(38, 4))", Int128(-1, allBits, 4));
}

TEST_F(FirebirdTypesTest, ReadsDecfloat) {
    NEEDS_FIREBIRD_4();
    ExpectValue("CAST('1.50' AS DECFLOAT(16))", Decfloat(0, 150, -2));
    ExpectValue("CAST('-1.5E-20' AS DECFLOAT(34))", Decfloat(0, 15, -21, 1));
    ExpectValue("CAST('9.999999999999999999999999999999999E+6144' AS DECFLOAT(34))",
                Decfloat(542101086242752ULL, 4003012203950112767ULL, 6111));
    ExpectValue("CAST('1E-6176' AS DECFLOAT(34))", Decfloat(0, 1, -6176));
    ExpectValue("CAST('-Infinity' AS DECFLOAT(34))", Decfloat(0, 0, 0, 1, SQL_FB_DECFLOAT_INFINITY));
    ExpectValue("CAST('NaN' AS DECFLOAT(16))", Decfloat(0, 0, 0, 0, SQL_FB_DECFLOAT_NAN));
}

TEST_F(FirebirdTypesTest, ReadsTimeZones) {
    NEEDS_FIREBIRD_4();
    ExpectValue("TIME '10:11:12.3456 +02:00'", Time(10, 11, 12, 345600000, "+02:00"));
    ExpectValue("TIMESTAMP '2024-07-01 23:59:59.9999 Europe/Berlin'",
                Timestamp(2024, 7, 1, 23, 59, 59, 999900000, "Europe/Berlin"));
    ExpectValue("TIMESTAMP '0001-01-01 12:00:00 -14:00'", Timestamp(1, 1, 1, 12, 0, 0, 0, "-14:00"));
    ExpectValue("TIMESTAMP '2024-01-02 03:04:05 America/Argentina/ComodRivadavia'",
                Timestamp(2024, 1, 2, 3, 4, 5, 0, "America/Argentina/ComodRivadavia"));
}

TEST_F(FirebirdTypesTest, SendsInt128) {
    NEEDS_FIREBIRD_4();
    EXPECT_EQ(Send("INT128", Int128(0, 0)), "0");
    EXPECT_EQ(Send("INT128", Int128(-1, allBits)), "-1");
    EXPECT_EQ(Send("INT128", Int128(~mostNegative, allBits)), "170141183460469231731687303715884105727");
    EXPECT_EQ(Send("INT128", Int128(mostNegative, 0)), "-170141183460469231731687303715884105728");
    EXPECT_EQ(Send("NUMERIC(38, 4)", Int128(0, 5, 3)), "0.0050");
    EXPECT_EQ(Send("NUMERIC(38, 4)", Int128(-1, allBits - 122, 2)), "-1.2300");
    EXPECT_EQ(Send("BIGINT", Int128(0, 42)), "42");
    EXPECT_EQ(SendRefused("INT128", Int128(0, 1, -1)), "22003");
    EXPECT_EQ(SendRefused("INT128", Int128(0, 1, 39)), "22003");
}

TEST_F(FirebirdTypesTest, SendsDecfloat) {
    NEEDS_FIREBIRD_4();
    EXPECT_EQ(Send("DECFLOAT(34)", Decfloat(0, 150, -2)), "1.50");
    EXPECT_EQ(Send("DECFLOAT(34)", Decfloat(542101086242752ULL, 4003012203950112767ULL, 6111, 1)),
              "-9.999999999999999999999999999999999E+6144");
    EXPECT_EQ(Send("DECFLOAT(34)", Decfloat(0, 1, -6176)), "1E-6176");
    EXPECT_EQ(Send("DECFLOAT(16)", Decfloat(0, 0, 0, 1, SQL_FB_DECFLOAT_INFINITY)), "-Infinity");
    EXPECT_EQ(Send("DECFLOAT(16)", Decfloat(0, 0, 0, 0, SQL_FB_DECFLOAT_NAN)), "NaN");
    // 10^34 has one digit too many
    EXPECT_EQ(SendRefused("DECFLOAT(34)", Decfloat(542101086242752ULL, 4003012203950112768ULL, 0)), "22003");
    EXPECT_EQ(SendRefused("DECFLOAT(34)", Decfloat(0, 1, 6145)), "22003");
    EXPECT_EQ(SendRefused("DECFLOAT(34)", Decfloat(0, 1, 0, 2)), "22003");
    EXPECT_EQ(SendRefused("DECFLOAT(34)", Decfloat(0, 1, 0, 0, 4)), "22003");
}

TEST_F(FirebirdTypesTest, SendsTimeZones) {
    NEEDS_FIREBIRD_4();
    EXPECT_EQ(Send("TIME WITH TIME ZONE", Time(10, 11, 12, 345600000, "+02:00")), "10:11:12.3456 +02:00");
    EXPECT_EQ(Send("TIMESTAMP WITH TIME ZONE", Timestamp(2024, 7, 1, 23, 59, 59, 999900000, "Europe/Berlin")),
              "2024-07-01 23:59:59.9999 Europe/Berlin");
    EXPECT_EQ(Send("TIMESTAMP WITH TIME ZONE", Timestamp(1, 1, 1, 12, 0, 0, 0, "UTC")), "0001-01-01 12:00:00.0000 UTC");

    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", Time(24, 0, 0, 0, "UTC")), "22007");
    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", Time(1, 0, 0, 0, "")), "22007");
    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", Time(1, 0, 0, 0, "UTC; x")), "22007");
    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", Time(1, 0, 0, 1, "UTC")), "22008");
    EXPECT_EQ(SendRefused("TIMESTAMP WITH TIME ZONE", Timestamp(2024, 13, 1, 0, 0, 0, 0, "UTC")), "22007");
    // The driver doesn't know that this day doesn't exist, the server refuses it
    SendRefused("TIMESTAMP WITH TIME ZONE", Timestamp(2024, 2, 30, 0, 0, 0, 0, "UTC"));

    auto unterminated = Time(1, 0, 0, 0, "");
    memset(unterminated.timezone, 'x', sizeof(unterminated.timezone));
    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", unterminated), "22007");
}

// Arrays of parameters into a table, and several rows at once back out of it
TEST_F(FirebirdTypesTest, ArraysKeepEveryValue) {
    NEEDS_FIREBIRD_4();
    TempTable table(this, "ODBC_FB_TYPES", "ID INTEGER, A NUMERIC(38, 5), B DECFLOAT(34), C TIMESTAMP WITH TIME ZONE");

    const SQLULEN rows = 5;
    SQLINTEGER id[rows];
    SQL_FB_INT128_STRUCT a[rows], readA[rows];
    SQL_FB_DECFLOAT_STRUCT b[rows], readB[rows];
    SQL_FB_TIMESTAMP_TZ_STRUCT c[rows], readC[rows];
    SQLLEN lengths[rows], readLengths[rows];
    const char* zones[] = {"Europe/Berlin", "UTC", "-03:30", "Asia/Tokyo", "Pacific/Auckland"};
    for (int n = 0; n < (int)rows; ++n) {
        id[n] = n;
        a[n] = Int128(n * 1000, 12345678901234567890ULL + n, 5);
        b[n] = Decfloat(n * 1000, 1234567890123456789ULL + n, n * 100 - 200, n % 2);
        c[n] = Timestamp(2000 + n, n + 1, n + 10, n, n, n, n * 100000, zones[n]);
        lengths[n] = n == 2 ? SQL_NULL_DATA : 0;
    }

    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)rows, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, id, 0, NULL)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_FB_INT128, SQL_VARCHAR, 60, 0, a, 0, lengths)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 3, SQL_PARAM_INPUT, SQL_C_FB_DECFLOAT, SQL_VARCHAR, 60, 0, b, 0, NULL)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 4, SQL_PARAM_INPUT, SQL_C_FB_TIMESTAMP_TZ, SQL_VARCHAR, 60, 0, c, 0, NULL)));
    ASSERT_NO_FATAL_FAILURE(Execute("INSERT INTO ODBC_FB_TYPES VALUES (?, ?, ?, ?)"));
    SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)1, 0)));

    SQLULEN fetched = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)rows, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindCol(hStmt, 1, SQL_C_FB_INT128, readA, 0, readLengths)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindCol(hStmt, 2, SQL_C_FB_DECFLOAT, readB, 0, NULL)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindCol(hStmt, 3, SQL_C_FB_TIMESTAMP_TZ, readC, 0, NULL)));
    ASSERT_NO_FATAL_FAILURE(Execute("SELECT A, B, C FROM ODBC_FB_TYPES ORDER BY ID"));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(fetched, rows);
    for (int n = 0; n < (int)rows; ++n) {
        EXPECT_EQ(readLengths[n], n == 2 ? SQL_NULL_DATA : (SQLLEN)sizeof(readA[n])) << n;
        if (n != 2) {
            EXPECT_EQ(Show(readA[n]), Show(a[n])) << n;
        }
        EXPECT_EQ(Show(readB[n]), Show(b[n])) << n;
        EXPECT_EQ(Show(readC[n]), Show(c[n])) << n;
    }
}

// The type of a descriptor record can also be set directly
TEST_F(FirebirdTypesTest, DescriptorTakesTheTypes) {
    SQLHDESC descriptor = SQL_NULL_HDESC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_APP_ROW_DESC, &descriptor, SQL_IS_POINTER, NULL)));

    SQL_FB_DECFLOAT_STRUCT value = {};
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetDescField(descriptor, 1, SQL_DESC_CONCISE_TYPE, (SQLPOINTER)SQL_C_FB_DECFLOAT, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetDescField(descriptor, 1, SQL_DESC_DATA_PTR, &value, 0)));
    SQLSMALLINT type = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetDescField(descriptor, 1, SQL_DESC_CONCISE_TYPE, &type, 0, NULL)));
    EXPECT_EQ(type, SQL_C_FB_DECFLOAT);

    ASSERT_NO_FATAL_FAILURE(Execute("SELECT CAST('1.50' AS VARCHAR(20)) FROM RDB$DATABASE"));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Show(value), Show(Decfloat(0, 150, -2)));
}

TEST_F(FirebirdTypesTest, SentWithPutData) {
    NEEDS_FIREBIRD_4();
    auto value = Decfloat(0, 150, -2, 1);
    SQLLEN length = SQL_DATA_AT_EXEC;
    int token = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_FB_DECFLOAT, SQL_VARCHAR, 60, 0, &token, 0, &length)));
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CAST(? AS DECFLOAT(34)) FROM RDB$DATABASE", SQL_NTS), SQL_NEED_DATA);
    SQLPOINTER which = NULL;
    ASSERT_EQ(SQLParamData(hStmt, &which), SQL_NEED_DATA);
    EXPECT_EQ(which, &token);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value, sizeof(value)))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &which))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQL_FB_DECFLOAT_STRUCT read = {};
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_FB_DECFLOAT, &read, sizeof(read), NULL)));
    EXPECT_EQ(Show(read), Show(value));
}

// With the default rules the server rounds DECFLOAT and drops the time zone, so these
// types are refused. INT128 comes as text and is exact.
TEST_F(FirebirdTypesTest, DefaultRulesNeverLoseDataSilently) {
    NEEDS_FIREBIRD_4();
    TearDown();
    ASSERT_NO_FATAL_FAILURE(Connect(""));

    ExpectValue("CAST(1.23 AS NUMERIC(38, 2))", Int128(0, 123, 2));
    EXPECT_EQ(Send("NUMERIC(38, 2)", Int128(0, 123, 2)), "1.23");
    ExpectRefused("CAST('1.5' AS DECFLOAT(34))", SQL_C_FB_DECFLOAT, "07006");
    ExpectRefused("TIMESTAMP '2024-01-02 03:04:05 UTC'", SQL_C_FB_TIMESTAMP_TZ, "07006");
    EXPECT_EQ(SendRefused("DECFLOAT(34)", Decfloat(0, 15, -1)), "07006");
    EXPECT_EQ(SendRefused("TIME WITH TIME ZONE", Time(1, 2, 3, 0, "UTC")), "07006");
    EXPECT_EQ(SendRefused("TIMESTAMP WITH TIME ZONE", Timestamp(2024, 1, 2, 3, 4, 5, 0, "UTC")), "07006");
}

// ===== SQLGetTypeInfo lists the types of Firebird 4 for programs of ODBC 3.8 =====

class FirebirdTypeListTest : public FirebirdTypesTest {
public:
    void SetUp() override {
        if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
    }

    // "type size" of each type of Firebird 4, and "-" if it isn't listed
    std::string Listed(SQLSMALLINT which = SQL_ALL_TYPES) {
        const std::vector<std::string> names = {"INT128", "DECFLOAT", "TIME WITH TIME ZONE", "TIMESTAMP WITH TIME ZONE"};
        std::vector<std::string> found(names.size(), "-");
        SQLFreeStmt(hStmt, SQL_CLOSE);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetTypeInfo(hStmt, which))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
            char name[100] = {}, prefix[10] = {}, parameters[50] = {};
            SQLSMALLINT type = 0;
            SQLINTEGER size = 0;
            SQLLEN length = 0;
            SQLGetData(hStmt, 1, SQL_C_CHAR, name, sizeof(name), NULL);
            SQLGetData(hStmt, 2, SQL_C_SSHORT, &type, 0, NULL);
            SQLGetData(hStmt, 3, SQL_C_SLONG, &size, 0, NULL);
            SQLGetData(hStmt, 4, SQL_C_CHAR, prefix, sizeof(prefix), &length);
            SQLGetData(hStmt, 6, SQL_C_CHAR, parameters, sizeof(parameters), &length);
            for (size_t i = 0; i < names.size(); i++)
                if (names[i] == name) {
                    EXPECT_EQ(length, SQL_NULL_DATA) << name << " has the parameters " << parameters;
                    EXPECT_GT(size, 0) << name;
                    found[i] = std::to_string(type);
                }
        }
        return found[0] + " " + found[1] + " " + found[2] + " " + found[3];
    }

    // The types that SQLDescribeCol reports for values of these types
    std::string Described() {
        std::string types;
        Execute("SELECT CAST(1 AS INT128), CAST(1 AS DECFLOAT), CAST('10:00 UTC' AS TIME WITH TIME ZONE), "
                "CAST('2024-01-01 10:00 UTC' AS TIMESTAMP WITH TIME ZONE) FROM RDB$DATABASE");
        for (SQLUSMALLINT i = 1; i <= 4; i++) {
            SQLSMALLINT type = 0;
            SQLDescribeCol(hStmt, i, NULL, 0, NULL, &type, NULL, NULL, NULL);
            if (type == SQL_WVARCHAR) type = SQL_VARCHAR;   // depends on the character set
            types += (i > 1 ? " " : "") + std::to_string(type);
        }
        return types;
    }

    std::string FirstName(SQLSMALLINT type) {
        char name[100] = {};
        SQLFreeStmt(hStmt, SQL_CLOSE);
        SQLGetTypeInfo(hStmt, type);
        SQLFetch(hStmt);
        SQLGetData(hStmt, 1, SQL_C_CHAR, name, sizeof(name), NULL);
        return name;
    }
};

TEST_F(FirebirdTypeListTest, DefaultSettings) {
    ASSERT_NO_FATAL_FAILURE(Connect(""));
    if (GetServerMajorVersion(hDbc) < 4) {
        EXPECT_EQ(Listed(), "- - - -");
        return;
    }
    EXPECT_EQ(Listed(), "12 8 92 93");
    EXPECT_EQ(Listed(), Described());
    EXPECT_EQ(Listed(SQL_VARCHAR), "12 - - -");

    // A program that looks for a type for its data has to find the usual one first
    EXPECT_EQ(FirstName(SQL_VARCHAR), "VARCHAR");
    EXPECT_EQ(FirstName(SQL_DOUBLE), "DOUBLE PRECISION");
    EXPECT_EQ(FirstName(SQL_TYPE_TIME), "TIME");
    EXPECT_EQ(FirstName(SQL_TYPE_TIMESTAMP), "TIMESTAMP");
}

TEST_F(FirebirdTypeListTest, FollowsSetCompatBind) {
    ASSERT_NO_FATAL_FAILURE(Connect(exactTypes));
    NEEDS_FIREBIRD_4();
    EXPECT_EQ(Listed(), "12 12 12 12");
    EXPECT_EQ(Listed(), Described());
}

TEST_F(FirebirdTypeListTest, NotListedIfTheDriverCannotReadThem) {
    ASSERT_NO_FATAL_FAILURE(Connect("EnableCompatBind=N"));
    EXPECT_EQ(Listed(), "- - - -");
}

TEST_F(FirebirdTypeListTest, NotListedForOlderPrograms) {
    OdbcConnectedTest::SetUp();     // ODBC 3
    if (HasFatalFailure()) return;
    EXPECT_EQ(Listed(), "- - - -");
}
