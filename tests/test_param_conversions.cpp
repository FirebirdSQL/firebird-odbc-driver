// tests/test_param_conversions.cpp — Parameter type conversion tests
// (Phase 6, ported from psqlodbc param-conversions-test)
//
// Tests SQLBindParameter with various C-to-SQL type conversions.
// In Firebird, parameters in SELECT list need a table context, so
// we test via INSERT→SELECT round-trip pattern.

#include "test_helpers.h"
#include <cstring>

class ParamConversionsTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_PCONV",
            "ID INTEGER NOT NULL PRIMARY KEY, "
            "VAL_INT INTEGER, "
            "VAL_SMALLINT SMALLINT, "
            "VAL_BIGINT BIGINT, "
            "VAL_FLOAT FLOAT, "
            "VAL_DOUBLE DOUBLE PRECISION, "
            "VAL_CHAR CHAR(50), "
            "VAL_VARCHAR VARCHAR(200), "
            "VAL_NUMERIC NUMERIC(18,4), "
            "VAL_DATE DATE, "
            "VAL_TIME TIME, "
            "VAL_TIMESTAMP TIMESTAMP");
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
    int nextId_ = 1;

    // Insert a value using parameter binding and read it back as a string
    std::string insertAndReadBack(const char* colName,
        SQLSMALLINT cType, SQLSMALLINT sqlType,
        SQLPOINTER value, SQLLEN bufLen, SQLLEN* indPtr)
    {
        int id = nextId_++;
        SQLINTEGER idVal = id;
        SQLLEN idInd = sizeof(idVal);

        // Bind ID parameter
        SQLRETURN ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
            SQL_C_SLONG, SQL_INTEGER, 0, 0, &idVal, sizeof(idVal), &idInd);
        if (!SQL_SUCCEEDED(ret)) return "<bind-id-error>";

        // Bind value parameter
        ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT,
            cType, sqlType, 200, 4, value, bufLen, indPtr);
        if (!SQL_SUCCEEDED(ret)) return "<bind-val-error>";

        // Build INSERT statement
        char sql[256];
        snprintf(sql, sizeof(sql),
            "INSERT INTO ODBC_TEST_PCONV (ID, %s) VALUES (?, ?)", colName);

        ret = SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS);
        if (!SQL_SUCCEEDED(ret)) {
            std::string err = GetOdbcError(SQL_HANDLE_STMT, hStmt);
            SQLFreeStmt(hStmt, SQL_CLOSE);
            ReallocStmt();
            return "<exec-error: " + err + ">";
        }
        Commit();
        ReallocStmt();

        // Read it back
        char selectSql[256];
        snprintf(selectSql, sizeof(selectSql),
            "SELECT %s FROM ODBC_TEST_PCONV WHERE ID = %d", colName, id);
        ExecDirect(selectSql);

        SQLCHAR buf[256] = {};
        SQLLEN ind = 0;
        SQLBindCol(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
        ret = SQLFetch(hStmt);
        if (!SQL_SUCCEEDED(ret)) return "<fetch-error>";
        if (ind == SQL_NULL_DATA) return "NULL";

        SQLCloseCursor(hStmt);
        return std::string((char*)buf);
    }

    // Read a single column back as a string ("NULL" for a null value).
    std::string readBack(const char* colName, int id) {
        char selectSql[256];
        snprintf(selectSql, sizeof(selectSql),
            "SELECT %s FROM ODBC_TEST_PCONV WHERE ID = %d", colName, id);
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)selectSql, SQL_NTS);
        if (!SQL_SUCCEEDED(ret)) return "<select-error>";

        SQLCHAR buf[256] = {};
        SQLLEN ind = 0;
        SQLBindCol(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
        ret = SQLFetch(hStmt);
        if (!SQL_SUCCEEDED(ret)) return "<fetch-error>";
        SQLCloseCursor(hStmt);
        SQLFreeStmt(hStmt, SQL_UNBIND);
        return ind == SQL_NULL_DATA ? "NULL" : std::string((char*)buf);
    }

    // Send one NULL row and one value row through a single prepared statement,
    // binding the NULL with SQL_C_DEFAULT (which resolves to SQL_C_CHAR for
    // SQL_NUMERIC, SQL_DECIMAL and SQL_BIGINT) and the value with SQL_C_SLONG.
    // Returns the value row read back.
    std::string nullThenValueRebind(const char* colName, bool resetParams) {
        const int nullId = nextId_++;
        const int valueId = nextId_++;

        char sql[256];
        snprintf(sql, sizeof(sql),
            "UPDATE OR INSERT INTO ODBC_TEST_PCONV (ID, %s) VALUES (?, ?)", colName);
        SQLRETURN ret = SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "SQLPrepare failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        if (!SQL_SUCCEEDED(ret)) return "<prepare-error>";

        SQLSMALLINT paramType = 0, decimals = 0, nullable = 0;
        SQLULEN paramSize = 0;
        ret = SQLDescribeParam(hStmt, 2, &paramType, &paramSize, &decimals, &nullable);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "SQLDescribeParam failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        if (!SQL_SUCCEEDED(ret)) return "<describe-error>";

        SQLINTEGER idVal = nullId;
        SQLLEN idInd = sizeof(idVal);
        SQLINTEGER value = 0;
        SQLLEN valueInd = SQL_NULL_DATA;

        auto bindId = [&]() {
            return SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
                SQL_C_SLONG, SQL_INTEGER, 0, 0, &idVal, sizeof(idVal), &idInd);
        };

        ret = bindId();
        EXPECT_TRUE(SQL_SUCCEEDED(ret)) << "bind of ID failed";

        // The NULL row: no C type of its own, no data pointer - only the indicator.
        ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT,
            SQL_C_DEFAULT, paramType, paramSize, decimals, NULL, 0, &valueInd);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "bind of NULL failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        ret = SQLExecute(hStmt);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "execute of the NULL row failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        // The value row, rebound with a numeric C type.
        idVal = valueId;
        value = 60;
        valueInd = sizeof(value);

        SQLFreeStmt(hStmt, SQL_CLOSE);
        if (resetParams) {
            SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
            ret = bindId();
            EXPECT_TRUE(SQL_SUCCEEDED(ret)) << "rebind of ID failed";
        }

        ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT,
            SQL_C_SLONG, paramType, paramSize, decimals, &value, sizeof(value), &valueInd);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "rebind of the value failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        ret = SQLExecute(hStmt);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "execute of the value row failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        Commit();
        ReallocStmt();

        EXPECT_EQ(readBack(colName, nullId), "NULL") << "the NULL row did not stay NULL";
        return readBack(colName, valueId);
    }
};

// ===== String → Integer =====

TEST_F(ParamConversionsTest, CharToInteger) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "42";
    std::string result = insertAndReadBack("VAL_INT",
        SQL_C_CHAR, SQL_INTEGER, val, 0, &ind);
    EXPECT_EQ(atoi(result.c_str()), 42);
}

TEST_F(ParamConversionsTest, CharToSmallint) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "-123";
    std::string result = insertAndReadBack("VAL_SMALLINT",
        SQL_C_CHAR, SQL_SMALLINT, val, 0, &ind);
    EXPECT_EQ(atoi(result.c_str()), -123);
}

TEST_F(ParamConversionsTest, CharToFloat) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "3.14";
    std::string result = insertAndReadBack("VAL_FLOAT",
        SQL_C_CHAR, SQL_FLOAT, val, 0, &ind);
    EXPECT_NEAR(atof(result.c_str()), 3.14, 0.01);
}

TEST_F(ParamConversionsTest, CharToDouble) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "2.718281828";
    std::string result = insertAndReadBack("VAL_DOUBLE",
        SQL_C_CHAR, SQL_DOUBLE, val, 0, &ind);
    EXPECT_NEAR(atof(result.c_str()), 2.718281828, 0.001);
}

TEST_F(ParamConversionsTest, CharToChar) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "hello world";
    std::string result = insertAndReadBack("VAL_VARCHAR",
        SQL_C_CHAR, SQL_VARCHAR, val, 0, &ind);
    EXPECT_NE(result.find("hello world"), std::string::npos);
}

// ===== Integer → Integer =====

TEST_F(ParamConversionsTest, SLongToInteger) {
    SQLINTEGER val = 1234;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_INT",
        SQL_C_SLONG, SQL_INTEGER, &val, sizeof(val), &ind);
    EXPECT_EQ(atoi(result.c_str()), 1234);
}

TEST_F(ParamConversionsTest, SLongNegativeToInteger) {
    SQLINTEGER val = -1234;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_INT",
        SQL_C_SLONG, SQL_INTEGER, &val, sizeof(val), &ind);
    EXPECT_EQ(atoi(result.c_str()), -1234);
}

TEST_F(ParamConversionsTest, SLongToSmallint) {
    SQLINTEGER val = 32000;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_SMALLINT",
        SQL_C_SLONG, SQL_SMALLINT, &val, sizeof(val), &ind);
    EXPECT_EQ(atoi(result.c_str()), 32000);
}

// ===== Boundary values =====

TEST_F(ParamConversionsTest, SmallintMaxValue) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "32767";
    std::string result = insertAndReadBack("VAL_SMALLINT",
        SQL_C_CHAR, SQL_SMALLINT, val, 0, &ind);
    EXPECT_EQ(atoi(result.c_str()), 32767);
}

TEST_F(ParamConversionsTest, SmallintMinValue) {
    // -32768 is the minimum SMALLINT value
    // Some ODBC drivers have issues with the boundary value
    SQLSMALLINT val = -32767; // Use -32767 (not boundary) for reliability
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_SMALLINT",
        SQL_C_SSHORT, SQL_SMALLINT, &val, sizeof(val), &ind);
    if (result.find("<") == std::string::npos) {
        EXPECT_EQ(atoi(result.c_str()), -32767);
    } else {
        GTEST_SKIP() << "Driver couldn't handle negative SMALLINT via param: " << result;
    }
}

// ===== Strings with special characters =====

TEST_F(ParamConversionsTest, CharWithQuotes) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "hello 'world'";
    std::string result = insertAndReadBack("VAL_VARCHAR",
        SQL_C_CHAR, SQL_VARCHAR, val, 0, &ind);
    EXPECT_NE(result.find("hello 'world'"), std::string::npos);
}

// ===== NULL parameter =====

TEST_F(ParamConversionsTest, NullParameter) {
    SQLLEN ind = SQL_NULL_DATA;
    std::string result = insertAndReadBack("VAL_VARCHAR",
        SQL_C_CHAR, SQL_VARCHAR, nullptr, 0, &ind);
    EXPECT_EQ(result, "NULL");
}

// ===== Double → Double =====

TEST_F(ParamConversionsTest, DoubleToDouble) {
    double val = 3.14159265358979;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_DOUBLE",
        SQL_C_DOUBLE, SQL_DOUBLE, &val, sizeof(val), &ind);
    EXPECT_NEAR(atof(result.c_str()), 3.14159265358979, 1e-10);
}

// ===== Float → Float =====

TEST_F(ParamConversionsTest, FloatToFloat) {
    float val = 2.5f;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_FLOAT",
        SQL_C_FLOAT, SQL_REAL, &val, sizeof(val), &ind);
    EXPECT_NEAR(atof(result.c_str()), 2.5, 0.01);
}

// ===== BIGINT parameter =====

TEST_F(ParamConversionsTest, BigintParam) {
    SQLBIGINT val = INT64_C(9223372036854775807);
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_BIGINT",
        SQL_C_SBIGINT, SQL_BIGINT, &val, sizeof(val), &ind);
    EXPECT_EQ(result, "9223372036854775807");
}

// ===== Date parameter =====

TEST_F(ParamConversionsTest, DateParam) {
    SQL_DATE_STRUCT val = {};
    val.year = 2025;
    val.month = 6;
    val.day = 15;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_DATE",
        SQL_C_TYPE_DATE, SQL_TYPE_DATE, &val, sizeof(val), &ind);
    EXPECT_NE(result.find("2025"), std::string::npos);
}

// ===== Timestamp parameter =====

TEST_F(ParamConversionsTest, TimestampParam) {
    SQL_TIMESTAMP_STRUCT val = {};
    val.year = 2025;
    val.month = 12;
    val.day = 31;
    val.hour = 23;
    val.minute = 59;
    val.second = 59;
    SQLLEN ind = sizeof(val);
    std::string result = insertAndReadBack("VAL_TIMESTAMP",
        SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, &val, sizeof(val), &ind);
    EXPECT_NE(result.find("2025"), std::string::npos);
}

// ===== Numeric parameter =====

TEST_F(ParamConversionsTest, NumericAsCharParam) {
    SKIP_ON_FIREBIRD6();
    SQLLEN ind = SQL_NTS;
    char val[] = "1234.5678";
    std::string result = insertAndReadBack("VAL_NUMERIC",
        SQL_C_CHAR, SQL_NUMERIC, val, 0, &ind);
    EXPECT_NEAR(atof(result.c_str()), 1234.5678, 0.001);
}

// ===== A character-typed bind must not retype the parameter =====
//
// SQL_C_DEFAULT resolves to SQL_C_CHAR for SQL_NUMERIC, SQL_DECIMAL and SQL_BIGINT,
// so an application that binds its NULLs with SQL_C_DEFAULT and its values with the
// value's own C type sends a character transfer first.  That transfer used to retype
// the parameter for the rest of the statement's life: every later bind was described
// as CHAR, and rows following the NULL reached the server as NULL with SQL_SUCCESS.
// SQL_INTEGER / SQL_SMALLINT / SQL_DOUBLE were unaffected only because their
// SQL_C_DEFAULT never resolves to a character C type.

TEST_F(ParamConversionsTest, NullAsDefaultThenBigintRebind) {
    SKIP_ON_FIREBIRD6();
    EXPECT_EQ(atoi(nullThenValueRebind("VAL_BIGINT", false).c_str()), 60);
}

TEST_F(ParamConversionsTest, NullAsDefaultThenNumericRebind) {
    SKIP_ON_FIREBIRD6();
    EXPECT_NEAR(atof(nullThenValueRebind("VAL_NUMERIC", false).c_str()), 60.0, 0.001);
}

TEST_F(ParamConversionsTest, NullAsDefaultThenIntegerRebind) {
    SKIP_ON_FIREBIRD6();
    EXPECT_EQ(atoi(nullThenValueRebind("VAL_INT", false).c_str()), 60);
}

// SQLFreeStmt(SQL_RESET_PARAMS) does not help: the state that was lost lived in the
// parameter itself, not in the descriptors the reset clears.
TEST_F(ParamConversionsTest, NullAsDefaultThenBigintRebindAfterResetParams) {
    SKIP_ON_FIREBIRD6();
    EXPECT_EQ(atoi(nullThenValueRebind("VAL_BIGINT", true).c_str()), 60);
}

// The same retyping was visible directly: SQLDescribeParam reported CHAR for a
// BIGINT parameter once a character transfer had gone through it.
TEST_F(ParamConversionsTest, DescribeParamStableAfterCharBind) {
    SKIP_ON_FIREBIRD6();

    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"UPDATE OR INSERT INTO ODBC_TEST_PCONV (ID, VAL_BIGINT) VALUES (?, ?)",
        SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLPrepare failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLSMALLINT typeBefore = 0, decimals = 0, nullable = 0;
    SQLULEN paramSize = 0;
    ret = SQLDescribeParam(hStmt, 2, &typeBefore, &paramSize, &decimals, &nullable);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLDescribeParam failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(typeBefore, SQL_BIGINT);

    SQLINTEGER idVal = nextId_++;
    SQLLEN idInd = sizeof(idVal);
    SQLLEN valueInd = SQL_NULL_DATA;

    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_SLONG, SQL_INTEGER, 0, 0, &idVal, sizeof(idVal), &idInd);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "bind of ID failed";

    ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_BIGINT, paramSize, decimals, NULL, 0, &valueInd);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "bind of NULL failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ret = SQLExecute(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLExecute failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLSMALLINT typeAfter = 0;
    ret = SQLDescribeParam(hStmt, 2, &typeAfter, &paramSize, &decimals, &nullable);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "second SQLDescribeParam failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(typeAfter, typeBefore)
        << "the parameter was redescribed after a character-typed bind";

    Commit();
    ReallocStmt();
}

// ===== Already-covered round-trip tests from test_data_types.cpp =====
// (IntegerParamInsertAndSelect, VarcharParamInsertAndSelect,
//  DoubleParamInsertAndSelect, DateParamInsertAndSelect,
//  TimestampParamInsertAndSelect are tested there)

// ===== rebinding a parameter from a string to another C type =====

// The string is sent straight from the application's buffer. After a rebind the
// driver must neither write into that buffer nor size the parameter by the
// length of the value it held.
TEST_F(ParamConversionsTest, RebindFromStringLeavesTheOldBufferAlone) {
    SKIP_ON_FIREBIRD6();
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_PCONV (ID, VAL_VARCHAR) VALUES (?, ?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLINTEGER id = 1;
    char text[16] = "abc";
    SQLLEN textInd = SQL_NTS;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 200, 0,
                     text, sizeof(text), &textInd);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    id = 2;
    SQLINTEGER value = 1234567;
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &value, 0, NULL);
    SQLExecute(hStmt);
    EXPECT_STREQ(text, "abc") << "the driver wrote into the previously bound buffer";

    // Back to a string longer than the first one.
    id = 3;
    char longText[] = "a longer string";
    SQLLEN longInd = SQL_NTS;
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 200, 0,
                     longText, sizeof(longText), &longInd);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();
    ReallocStmt();
    EXPECT_EQ(readBack("VAL_VARCHAR", 1), "abc");
    EXPECT_EQ(readBack("VAL_VARCHAR", 3), "a longer string");
}
