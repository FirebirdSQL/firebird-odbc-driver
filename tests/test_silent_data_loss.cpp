// tests/test_silent_data_loss.cpp - conversions that returned SQL_SUCCESS with a
// wrong value: numbers read from text columns, and binary parameters for them

#include "test_helpers.h"
#include <cstring>

static const char* const CHARSETS[] = {"NONE", "UTF8", "OCTETS", "WIN1252"};

class NumberFromTextTest : public OdbcConnectedTest {
protected:
    template <typename T>
    T Read(const char* sql, SQLSMALLINT cType, SQLUSMALLINT column = 1) {
        ReallocStmt();
        ExecDirect(sql);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        T value{};
        SQLLEN ind = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, column, cType, &value, sizeof(value), &ind)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(ind, (SQLLEN)sizeof(value));
        return value;
    }
};

// Every second digit was left out of a UTF8 column
TEST_F(NumberFromTextTest, EveryTypeAndCharacterSet) {
    for (const char* charset : CHARSETS) {
        for (const char* type : {"VARCHAR", "CHAR"}) {
            SCOPED_TRACE(std::string(type) + " " + charset);
            auto sql = [&](const char* value) {
                return "SELECT CAST('" + std::string(value) + "' AS " + type + "(20) CHARACTER SET " + charset + ") FROM RDB$DATABASE";
            };
            EXPECT_EQ(Read<SQLINTEGER>(sql("1234567").c_str(), SQL_C_SLONG), 1234567);
            EXPECT_EQ(Read<SQLINTEGER>(sql("-42").c_str(), SQL_C_SLONG), -42);
            EXPECT_EQ(Read<SQLINTEGER>(sql("7").c_str(), SQL_C_SLONG), 7);
            EXPECT_EQ(Read<SQLSMALLINT>(sql("-12345").c_str(), SQL_C_SSHORT), -12345);
            EXPECT_EQ(Read<signed char>(sql("123").c_str(), SQL_C_STINYINT), 123);
            EXPECT_EQ(Read<SQLBIGINT>(sql("1234567890123456789").c_str(), SQL_C_SBIGINT), 1234567890123456789LL);
            EXPECT_DOUBLE_EQ(Read<SQLDOUBLE>(sql("-1234.5678").c_str(), SQL_C_DOUBLE), -1234.5678);
            EXPECT_FLOAT_EQ(Read<SQLREAL>(sql("12.25").c_str(), SQL_C_FLOAT), 12.25f);
        }
    }
}

// Types the driver receives as text
TEST_F(NumberFromTextTest, Int128AndSums) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "INT128 needs Firebird 4";
    EXPECT_EQ(Read<SQLINTEGER>("SELECT CAST(1234567 AS INT128) FROM RDB$DATABASE", SQL_C_SLONG), 1234567);
    EXPECT_EQ(Read<SQLBIGINT>("SELECT SUM(CAST(42 AS BIGINT)) FROM RDB$DATABASE", SQL_C_SBIGINT), 42);
    EXPECT_DOUBLE_EQ(Read<SQLDOUBLE>("SELECT CAST(-1234.56 AS NUMERIC(38,2)) FROM RDB$DATABASE", SQL_C_DOUBLE), -1234.56);
}

// A shorter value after a longer one must not get digits of the longer one
TEST_F(NumberFromTextTest, ShorterValueAfterALongerOne) {
    for (const char* charset : CHARSETS) {
        for (const char* type : {"VARCHAR", "CHAR"}) {
            SCOPED_TRACE(std::string(type) + " " + charset);
            TempTable table(this, "ODBC_TEST_NUMTEXT",
                            (std::string("ID INTEGER, T ") + type + "(9) CHARACTER SET " + charset).c_str());
            const char* texts[] = {"123456789", "42", "987654321", "5", "", "77777"};
            const SQLINTEGER numbers[] = {123456789, 42, 987654321, 5, 0, 77777};
            for (int i = 0; i < 6; ++i)
                ExecDirect(("INSERT INTO ODBC_TEST_NUMTEXT VALUES (" + std::to_string(i) + ", '" + texts[i] + "')").c_str());
            ReallocStmt();
            SQLINTEGER value = -1;
            SQLLEN ind = 0;
            SQLBindCol(hStmt, 1, SQL_C_SLONG, &value, 0, &ind);
            ExecDirect("SELECT T FROM ODBC_TEST_NUMTEXT ORDER BY ID");
            for (SQLINTEGER expected : numbers) {
                value = -1;
                ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
                EXPECT_EQ(value, expected);
            }
            ReallocStmt();
        }
    }
}

// A value that fills its column must not continue in the next column
TEST_F(NumberFromTextTest, FullColumnsSideBySide) {
    for (const char* charset : CHARSETS) {
        for (const char* type : {"VARCHAR", "CHAR"}) {
            SCOPED_TRACE(std::string(type) + " " + charset);
            std::string cast = std::string(type) + "(3) CHARACTER SET " + charset + ")";
            std::string sql = "SELECT CAST('123' AS " + cast + ", CAST('456' AS " + cast + ", CAST('789' AS " + cast + " FROM RDB$DATABASE";
            EXPECT_EQ(Read<SQLINTEGER>(sql.c_str(), SQL_C_SLONG, 1), 123);
            EXPECT_EQ(Read<SQLINTEGER>(sql.c_str(), SQL_C_SLONG, 2), 456);
            EXPECT_EQ(Read<SQLBIGINT>(sql.c_str(), SQL_C_SBIGINT, 3), 789);
        }
    }
}

// ===== SQL_C_BINARY parameters =====

class BinaryParameterTest : public OdbcConnectedTest {
protected:
    const unsigned char bytes[8] = {1, 0, 2, 'a', 0xFF, 0, 3, 4};

    std::string Stored() {
        ReallocStmt();
        ExecDirect("SELECT OCTET_LENGTH(T) || ':' || HEX_ENCODE(CAST(T AS VARCHAR(300) CHARACTER SET OCTETS)) FROM ODBC_TEST_BINPAR ORDER BY ID");
        std::string all;
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
            char text[700] = {};
            SQLLEN ind = 0;
            SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
            all += (ind == SQL_NULL_DATA ? "null" : std::string(text)) + ";";
        }
        ReallocStmt();
        return all;
    }

    void Insert(SQLINTEGER id, SQLSMALLINT sqlType, const void* data, SQLLEN length) {
        ReallocStmt();
        SQLLEN ind = length;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, nullptr);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY, sqlType, 8, 0,
                                                   (SQLPOINTER)data, 8, &ind)));
        ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BINPAR VALUES (?, ?)", SQL_NTS), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!::testing::Test::IsSkipped() && GetServerMajorVersion(hDbc) < 4)
            GTEST_SKIP() << "HEX_ENCODE needs Firebird 4";
    }
};

// Was stored as an empty value
TEST_F(BinaryParameterTest, VarcharOctets) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T VARCHAR(300) CHARACTER SET OCTETS");
    Insert(1, SQL_VARBINARY, bytes, 8);
    Insert(2, SQL_BINARY, bytes, 1);
    Insert(3, SQL_LONGVARBINARY, bytes, 5);
    Insert(4, SQL_VARBINARY, bytes, 0);
    Insert(5, SQL_VARBINARY, bytes, SQL_NULL_DATA);
    EXPECT_EQ(Stored(), "8:01000261FF000304;1:01;5:01000261FF;0:;null;");
}

TEST_F(BinaryParameterTest, CharOctets) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T CHAR(8) CHARACTER SET OCTETS");
    Insert(1, SQL_BINARY, bytes, 8);
    Insert(2, SQL_BINARY, bytes, 3);
    Insert(3, SQL_BINARY, bytes, SQL_NULL_DATA);
    EXPECT_EQ(Stored(), "8:01000261FF000304;8:0100020000000000;null;");
}

TEST_F(BinaryParameterTest, TextColumns) {
    for (const char* column : {"VARCHAR(8) CHARACTER SET NONE", "VARCHAR(8) CHARACTER SET UTF8", "VARCHAR(8) CHARACTER SET WIN1252"}) {
        SCOPED_TRACE(column);
        TempTable table(this, "ODBC_TEST_BINPAR", (std::string("ID INTEGER, T ") + column).c_str());
        Insert(1, SQL_VARBINARY, "plain", 5);
        Insert(2, SQL_VARBINARY, "12345678", 8);
        EXPECT_EQ(Stored(), "5:706C61696E;8:3132333435363738;");
    }
}

TEST_F(BinaryParameterTest, Blob) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T BLOB SUB_TYPE BINARY");
    Insert(1, SQL_LONGVARBINARY, bytes, 8);
    EXPECT_EQ(Stored(), "8:01000261FF000304;");
}

// Too long: refused, not cut
TEST_F(BinaryParameterTest, TooLong) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T VARCHAR(4) CHARACTER SET OCTETS");
    SQLLEN ind = 8;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 8, 0, (SQLPOINTER)bytes, 8, &ind);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BINPAR VALUES (1, ?)", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22001") << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Stored(), "");
}

TEST_F(BinaryParameterTest, InAWhereClause) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T VARCHAR(16) CHARACTER SET OCTETS");
    Insert(1, SQL_VARBINARY, bytes, 8);
    Insert(2, SQL_VARBINARY, bytes, 7);
    ReallocStmt();
    SQLLEN ind = 7;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 16, 0, (SQLPOINTER)bytes, 8, &ind);
    ExecDirect("SELECT ID FROM ODBC_TEST_BINPAR WHERE T = ?");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER id = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, nullptr);
    EXPECT_EQ(id, 2);
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
}

// The same statement with values of changing lengths, and as an array
TEST_F(BinaryParameterTest, PreparedAndArray) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T VARCHAR(8) CHARACTER SET OCTETS");
    SQLINTEGER ids[4] = {1, 2, 3, 4};
    unsigned char data[4][8];
    for (auto& d : data) memcpy(d, bytes, 8);
    SQLLEN ind[4] = {2, 8, SQL_NULL_DATA, 1};
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BINPAR VALUES (?, ?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, nullptr);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 8, 0, data, 8, ind);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ids[0] = 9;
    ind[0] = 3;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Stored(), "2:0100;3:010002;");

    ReallocStmt();
    ExecDirect("DELETE FROM ODBC_TEST_BINPAR");
    ReallocStmt();
    ids[0] = 1;
    ind[0] = 2;
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)4, 0);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, nullptr);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 8, 0, data, 8, ind);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BINPAR VALUES (?, ?)", SQL_NTS)))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Stored(), "2:0100;8:01000261FF000304;null;1:01;");
}

TEST_F(BinaryParameterTest, DataAtExecution) {
    TempTable table(this, "ODBC_TEST_BINPAR", "ID INTEGER, T VARCHAR(8) CHARACTER SET OCTETS");
    SQLLEN ind = SQL_DATA_AT_EXEC;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 8, 0, (SQLPOINTER)1, 0, &ind);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BINPAR VALUES (1, ?)", SQL_NTS), SQL_NEED_DATA);
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, (SQLPOINTER)bytes, 5))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, (SQLPOINTER)(bytes + 5), 3))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Stored(), "8:01000261FF000304;");
}
