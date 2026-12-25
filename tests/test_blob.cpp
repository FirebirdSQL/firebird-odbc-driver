// tests/test_blob.cpp — BLOB read/write tests (Phase 3.9)

#include "test_helpers.h"

class BlobTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_BLOB",
            "ID INTEGER NOT NULL PRIMARY KEY, "
            "TEXT_BLOB BLOB SUB_TYPE TEXT, "
            "BIN_BLOB BLOB SUB_TYPE BINARY"
        );
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
};

TEST_F(BlobTest, SmallTextBlob) {
    ExecDirect("INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (1, 'Hello BLOB World')");
    Commit();
    ReallocStmt();

    ExecDirect("SELECT TEXT_BLOB FROM ODBC_TEST_BLOB WHERE ID = 1");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR val[256] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)val, "Hello BLOB World");
}

TEST_F(BlobTest, LargeTextBlob) {
    // Create a large string (64KB)
    const int SIZE = 64 * 1024;
    std::string largeStr;
    largeStr.reserve(SIZE);
    for (int i = 0; i < SIZE; i++) {
        largeStr += ('A' + (i % 26));
    }

    // Insert using parameter binding
    ReallocStmt();
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (2, ?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLLEN strInd = (SQLLEN)largeStr.size();
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR,
                           largeStr.size(), 0, (SQLPOINTER)largeStr.c_str(), 0, &strInd);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    ret = SQLExecute(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Large BLOB insert failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();
    ReallocStmt();

    // Read back via GetData in chunks
    ExecDirect("SELECT TEXT_BLOB FROM ODBC_TEST_BLOB WHERE ID = 2");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    std::string result;
    SQLCHAR buffer[4096];
    SQLLEN ind = 0;

    while (true) {
        ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buffer, sizeof(buffer), &ind);
        if (ret == SQL_NO_DATA)
            break;
        ASSERT_TRUE(ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO)
            << "GetData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        if (ind == SQL_NULL_DATA)
            break;

        SQLLEN bytesToAppend;
        if (ret == SQL_SUCCESS_WITH_INFO) {
            // Buffer was filled completely (minus null terminator)
            bytesToAppend = sizeof(buffer) - 1;
        } else {
            bytesToAppend = ind;
        }
        result.append((char*)buffer, bytesToAppend);

        if (ret == SQL_SUCCESS)
            break;
    }

    EXPECT_EQ(result.size(), largeStr.size());
    EXPECT_EQ(result, largeStr);
}

TEST_F(BlobTest, NullBlob) {
    ExecDirect("INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (3, NULL)");
    Commit();
    ReallocStmt();

    ExecDirect("SELECT TEXT_BLOB FROM ODBC_TEST_BLOB WHERE ID = 3");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQLCHAR val[32] = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

// A number, date or time bound to a text BLOB is stored as text, like in a VARCHAR.
class ValueToTextBlobTest : public BlobTest {
protected:
    template <typename T>
    std::string Store(SQLSMALLINT cType, SQLSMALLINT sqlType, T value, SQLSMALLINT digits = 0,
                      SQLLEN ind = 0) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_BLOB");
        ReallocStmt();
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, cType, sqlType, 30, digits, &value, 0, &ind);
        SQLRETURN rc = SQLExecDirect(hStmt,
            (SQLCHAR*)"INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (1, ?)", SQL_NTS);
        if (rc == SQL_NEED_DATA) {
            SQLPOINTER token = nullptr;
            rc = SQLParamData(hStmt, &token);
            EXPECT_EQ(rc, SQL_NEED_DATA);
            EXPECT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value, 0))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            rc = SQLParamData(hStmt, &token);
        }
        if (!SQL_SUCCEEDED(rc)) return GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ReallocStmt();
        ExecDirect("SELECT CAST(TEXT_BLOB AS VARCHAR(400)) FROM ODBC_TEST_BLOB");
        if (!SQL_SUCCEEDED(SQLFetch(hStmt))) return "(no row)";
        char text[401] = {};
        SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
        return ind == SQL_NULL_DATA ? "null" : text;
    }
};

TEST_F(ValueToTextBlobTest, Numbers) {
    EXPECT_EQ(Store(SQL_C_SLONG, SQL_INTEGER, (SQLINTEGER)-12345), "-12345");
    EXPECT_EQ(Store(SQL_C_SSHORT, SQL_SMALLINT, (SQLSMALLINT)-7), "-7");
    EXPECT_EQ(Store(SQL_C_STINYINT, SQL_TINYINT, (SQLSCHAR)-5), "-5");
    EXPECT_EQ(Store(SQL_C_UTINYINT, SQL_TINYINT, (SQLCHAR)200), "200");
    EXPECT_EQ(Store(SQL_C_ULONG, SQL_BIGINT, (SQLUINTEGER)4000000000u), "4000000000");
    EXPECT_EQ(Store(SQL_C_SBIGINT, SQL_BIGINT, (SQLBIGINT)1234567890123LL), "1234567890123");
    EXPECT_EQ(Store(SQL_C_DOUBLE, SQL_DOUBLE, 2.5), "2.5");
    EXPECT_EQ(Store(SQL_C_SLONG, SQL_INTEGER, (SQLINTEGER)0, 0, SQL_NULL_DATA), "null");
}

TEST_F(ValueToTextBlobTest, DateAndTime) {
    SQL_DATE_STRUCT date = {2024, 3, 9};
    SQL_TIME_STRUCT time = {13, 5, 7};
    EXPECT_EQ(Store(SQL_C_TYPE_DATE, SQL_TYPE_DATE, date), "2024-03-09");
    EXPECT_EQ(Store(SQL_C_TYPE_TIME, SQL_TYPE_TIME, time).substr(0, 8), "13:05:07");
}

TEST_F(ValueToTextBlobTest, DataAtExecution) {
    EXPECT_EQ(Store(SQL_C_SLONG, SQL_INTEGER, (SQLINTEGER)77, 0, SQL_DATA_AT_EXEC), "77");
}

// The same parameter takes text, a number and text again.
TEST_F(ValueToTextBlobTest, Rebind) {
    ReallocStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (?, ?)", SQL_NTS)));
    SQLINTEGER id = 1, number = 42;
    char text[] = "text";
    SQLLEN ind = SQL_NTS, zero = 0;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
    for (id = 1; id <= 3; ++id) {
        if (id == 2)
            SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &number, 0, &zero);
        else
            SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 100, 0, text, sizeof(text), &ind);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << id << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    ExecDirect("SELECT CAST(LIST(CAST(TEXT_BLOB AS VARCHAR(20)), ';') AS VARCHAR(100)) "
               "FROM (SELECT TEXT_BLOB FROM ODBC_TEST_BLOB ORDER BY ID)");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    char all[101] = {};
    SQLGetData(hStmt, 1, SQL_C_CHAR, all, sizeof(all), NULL);
    EXPECT_STREQ(all, "text;42;text");
}

// ===== Empty values (#386) =====

class EmptyBlobTest : public BlobTest {
protected:
    // Runs INSERT with one parameter and returns what the column has then
    std::string Store(const char* column, SQLSMALLINT cType, SQLSMALLINT sqlType, SQLPOINTER value,
                      SQLLEN ind, SQLULEN size = 100) {
        ExecIgnoreError("DELETE FROM ODBC_TEST_BLOB");
        ReallocStmt();
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, cType, sqlType, size, 0, value, 0, &ind);
        const std::string sql = std::string("INSERT INTO ODBC_TEST_BLOB (ID, ") + column + ") VALUES (1, ?)";
        SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        if (rc == SQL_NEED_DATA) {
            SQLPOINTER token = nullptr;
            SQLParamData(hStmt, &token);
            SQLPutData(hStmt, value, 0);
            rc = SQLParamData(hStmt, &token);
        }
        if (!SQL_SUCCEEDED(rc)) return GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ReallocStmt();
        return Read(column, 1);
    }

    std::string Read(const std::string& column, int id) {
        const std::string sql = "SELECT CASE WHEN " + column + " IS NULL THEN 'null' ELSE "
            "CAST(OCTET_LENGTH(" + column + ") AS VARCHAR(10)) END FROM ODBC_TEST_BLOB WHERE ID = " +
            std::to_string(id);
        ExecDirect(sql.c_str());
        if (!SQL_SUCCEEDED(SQLFetch(hStmt))) return "(no row)";
        char text[20] = {};
        SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), NULL);
        SQLFreeStmt(hStmt, SQL_CLOSE);
        return text;
    }

    SQLWCHAR empty_[4] = {}; // empty as text, as wide text and as binary
};

TEST_F(EmptyBlobTest, EmptyIsNotNull) {
    const struct { const char* name; SQLSMALLINT cType, sqlType; } types[] = {
        {"char", SQL_C_CHAR, SQL_LONGVARCHAR},       {"char as varchar", SQL_C_CHAR, SQL_VARCHAR},
        {"wide", SQL_C_WCHAR, SQL_WLONGVARCHAR},     {"wide as varchar", SQL_C_WCHAR, SQL_WVARCHAR},
        {"binary", SQL_C_BINARY, SQL_LONGVARBINARY}, {"binary as varbinary", SQL_C_BINARY, SQL_VARBINARY},
    };
    for (const auto& type : types)
        for (const char* column : {"TEXT_BLOB", "BIN_BLOB"}) {
            SCOPED_TRACE(std::string(type.name) + " to " + column);
            EXPECT_EQ(Store(column, type.cType, type.sqlType, empty_, 0), "0");
            EXPECT_EQ(Store(column, type.cType, type.sqlType, empty_, SQL_DATA_AT_EXEC), "0");
            EXPECT_EQ(Store(column, type.cType, type.sqlType, empty_, SQL_NULL_DATA), "null");
            if (type.cType != SQL_C_BINARY) {
                EXPECT_EQ(Store(column, type.cType, type.sqlType, empty_, SQL_NTS), "0");
            }
        }
}

// The same statement stores a value, an empty value, NULL and a value again.
TEST_F(EmptyBlobTest, ReusedStatement) {
    for (const SQLSMALLINT cType : {SQL_C_CHAR, SQL_C_BINARY}) {
        SCOPED_TRACE(cType);
        ExecIgnoreError("DELETE FROM ODBC_TEST_BLOB");
        ReallocStmt();
        SQLINTEGER id = 0;
        char value[] = "abcd";
        SQLLEN ind = 0;
        const char* column = cType == SQL_C_CHAR ? "TEXT_BLOB" : "BIN_BLOB";
        const std::string sql = std::string("INSERT INTO ODBC_TEST_BLOB (ID, ") + column + ") VALUES (?, ?)";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS)));
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
        SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, cType,
                         cType == SQL_C_CHAR ? SQL_LONGVARCHAR : SQL_LONGVARBINARY, 100, 0, value, 0, &ind);
        const SQLLEN lengths[] = {4, 0, SQL_NULL_DATA, 0, 2};
        for (const SQLLEN length : lengths) {
            ++id;
            ind = length;
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        }
        ReallocStmt();
        EXPECT_EQ(Read(column, 1), "4");
        EXPECT_EQ(Read(column, 2), "0");
        EXPECT_EQ(Read(column, 3), "null");
        EXPECT_EQ(Read(column, 4), "0");
        EXPECT_EQ(Read(column, 5), "2");
    }
}

// An array of parameters, which is executed set by set because of the BLOB.
TEST_F(EmptyBlobTest, ParameterArray) {
    SQLINTEGER ids[3] = {1, 2, 3};
    char values[3][5] = {"abcd", "", ""};
    SQLLEN inds[3] = {4, 0, SQL_NULL_DATA};
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 100, 0, values, 5, inds);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_BLOB (ID, TEXT_BLOB) VALUES (?, ?)", SQL_NTS)))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ReallocStmt();
    EXPECT_EQ(Read("TEXT_BLOB", 1), "4");
    EXPECT_EQ(Read("TEXT_BLOB", 2), "0");
    EXPECT_EQ(Read("TEXT_BLOB", 3), "null");
}

// An empty text is no value for an array column, which stays NULL.
TEST_F(EmptyBlobTest, ArrayColumnStaysNull) {
    TempTable table(this, "ODBC_TEST_EARR", "ID INTEGER, A INTEGER[1:2]");
    for (const SQLSMALLINT cType : {SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY}) {
        SCOPED_TRACE(cType);
        ReallocStmt();
        SQLLEN ind = 0;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, cType, SQL_LONGVARCHAR, 100, 0, empty_, 0, &ind);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
            (SQLCHAR*)"INSERT INTO ODBC_TEST_EARR VALUES (1, ?)", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_EARR WHERE A IS NULL");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQLINTEGER count = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &count, 0, NULL);
    EXPECT_EQ(count, 3);
}
