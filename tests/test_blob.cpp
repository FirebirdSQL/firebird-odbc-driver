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
    SKIP_ON_FIREBIRD6();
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
    SKIP_ON_FIREBIRD6();
    SQL_DATE_STRUCT date = {2024, 3, 9};
    SQL_TIME_STRUCT time = {13, 5, 7};
    EXPECT_EQ(Store(SQL_C_TYPE_DATE, SQL_TYPE_DATE, date), "2024-03-09");
    EXPECT_EQ(Store(SQL_C_TYPE_TIME, SQL_TYPE_TIME, time).substr(0, 8), "13:05:07");
}

TEST_F(ValueToTextBlobTest, DataAtExecution) {
    SKIP_ON_FIREBIRD6();
    EXPECT_EQ(Store(SQL_C_SLONG, SQL_INTEGER, (SQLINTEGER)77, 0, SQL_DATA_AT_EXEC), "77");
}

// The same parameter takes text, a number and text again.
TEST_F(ValueToTextBlobTest, Rebind) {
    SKIP_ON_FIREBIRD6();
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
