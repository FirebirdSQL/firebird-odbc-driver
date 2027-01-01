// tests/test_data_at_execution.cpp — SQL_DATA_AT_EXEC / SQLPutData tests
// (Phase 6, ported from psqlodbc dataatexecution-test)
//
// Tests the data-at-execution mechanism for sending parameter data at
// execution time via SQLParamData / SQLPutData.

#include "test_helpers.h"
#include <algorithm>
#include <cstring>
#include <vector>

class DataAtExecutionTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_DAE",
            "ID INTEGER NOT NULL PRIMARY KEY, "
            "VAL_TEXT VARCHAR(200), "
            "VAL_BLOB BLOB SUB_TYPE TEXT");

        // Insert reference data
        ExecDirect("INSERT INTO ODBC_TEST_DAE VALUES (1, 'alpha', 'blob-alpha')");
        ExecDirect("INSERT INTO ODBC_TEST_DAE VALUES (2, 'beta', 'blob-beta')");
        ExecDirect("INSERT INTO ODBC_TEST_DAE VALUES (3, 'gamma', 'blob-gamma')");
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
};

// ===== Basic data-at-execution with VARCHAR =====

TEST_F(DataAtExecutionTest, SingleVarcharParam) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_DAE WHERE VAL_TEXT = ?", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Bind with SQL_DATA_AT_EXEC
    SQLLEN cbParam = SQL_DATA_AT_EXEC;
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_VARCHAR, 200, 0,
        (SQLPOINTER)1,  // parameter identifier
        0, &cbParam);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Execute — should return SQL_NEED_DATA
    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Provide the data
    SQLPOINTER paramId = nullptr;
    ret = SQLParamData(hStmt, &paramId);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Send the actual value
    ret = SQLPutData(hStmt, (SQLPOINTER)"beta", 4);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLPutData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Call SQLParamData again to complete
    ret = SQLParamData(hStmt, &paramId);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Final SQLParamData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Fetch the result
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(id, 2);
}

// ===== Multiple data-at-execution parameters =====

TEST_F(DataAtExecutionTest, TwoVarcharParams) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_DAE WHERE VAL_TEXT = ? OR VAL_TEXT = ?", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLLEN cbParam1 = SQL_DATA_AT_EXEC;
    SQLLEN cbParam2 = SQL_DATA_AT_EXEC;

    // Bind param 1 with token (void*)1
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_VARCHAR, 200, 0,
        (SQLPOINTER)1, 0, &cbParam1);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Bind param 2 with token (void*)2
    ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_VARCHAR, 200, 0,
        (SQLPOINTER)2, 0, &cbParam2);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Execute — should return SQL_NEED_DATA
    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Provide data for each parameter
    SQLPOINTER paramId = nullptr;
    int paramsProvided = 0;
    while ((ret = SQLParamData(hStmt, &paramId)) == SQL_NEED_DATA) {
        if (paramId == (SQLPOINTER)1) {
            ret = SQLPutData(hStmt, (SQLPOINTER)"alpha", 5);
        } else if (paramId == (SQLPOINTER)2) {
            ret = SQLPutData(hStmt, (SQLPOINTER)"gamma", 5);
        } else {
            FAIL() << "Unexpected parameter ID: " << (intptr_t)paramId;
        }
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "SQLPutData failed";
        paramsProvided++;
    }
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Final SQLParamData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(paramsProvided, 2);

    // Fetch results — should get 2 rows (id=1 and id=3)
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);

    std::vector<int> ids;
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
        ids.push_back(id);
    }
    EXPECT_EQ(ids.size(), 2u);
    // Order may vary, but should have 1 and 3
    EXPECT_TRUE(std::find(ids.begin(), ids.end(), 1) != ids.end());
    EXPECT_TRUE(std::find(ids.begin(), ids.end(), 3) != ids.end());
}

// ===== Data-at-execution for INSERT =====

TEST_F(DataAtExecutionTest, InsertWithDAE) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_DAE (ID, VAL_TEXT) VALUES (?, ?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER id = 100;
    SQLLEN idInd = sizeof(id);
    SQLLEN textInd = SQL_DATA_AT_EXEC;

    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
        0, 0, &id, sizeof(id), &idInd);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
        200, 0, (SQLPOINTER)2, 0, &textInd);

    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    SQLPOINTER paramId = nullptr;
    ret = SQLParamData(hStmt, &paramId);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    ret = SQLPutData(hStmt, (SQLPOINTER)"inserted-via-dae", 16);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLParamData(hStmt, &paramId);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Final SQLParamData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();

    // Verify the insert
    ReallocStmt();
    ExecDirect("SELECT VAL_TEXT FROM ODBC_TEST_DAE WHERE ID = 100");

    SQLCHAR buf[64] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "inserted-via-dae");
}

// ===== SQLPutData in multiple chunks =====

TEST_F(DataAtExecutionTest, PutDataMultipleChunks) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_DAE (ID, VAL_TEXT) VALUES (?, ?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER id = 200;
    SQLLEN idInd = sizeof(id);
    SQLLEN textInd = SQL_DATA_AT_EXEC;

    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
        0, 0, &id, sizeof(id), &idInd);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
        200, 0, (SQLPOINTER)2, 0, &textInd);

    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    SQLPOINTER paramId = nullptr;
    ret = SQLParamData(hStmt, &paramId);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Send data in multiple chunks
    ret = SQLPutData(hStmt, (SQLPOINTER)"chunk1-", 7);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    ret = SQLPutData(hStmt, (SQLPOINTER)"chunk2-", 7);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    ret = SQLPutData(hStmt, (SQLPOINTER)"chunk3", 6);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLParamData(hStmt, &paramId);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Final SQLParamData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();

    // Verify
    ReallocStmt();
    ExecDirect("SELECT VAL_TEXT FROM ODBC_TEST_DAE WHERE ID = 200");

    SQLCHAR buf[64] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, "chunk1-chunk2-chunk3");
}

// ===== Cancel data-at-execution =====

TEST_F(DataAtExecutionTest, CancelDuringDAE) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_DAE WHERE VAL_TEXT = ?", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLLEN cbParam = SQL_DATA_AT_EXEC;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_VARCHAR, 200, 0,
        (SQLPOINTER)1, 0, &cbParam);

    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Cancel instead of providing data
    ret = SQLCancel(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLCancel failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Statement should be reusable after cancel
    ReallocStmt();
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 1);
}

// ===== Data-at-execution with BLOB =====

TEST_F(DataAtExecutionTest, BlobDAE) {
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_DAE (ID, VAL_BLOB) VALUES (?, ?)", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLINTEGER id = 300;
    SQLLEN idInd = sizeof(id);
    SQLLEN blobInd = SQL_DATA_AT_EXEC;

    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
        0, 0, &id, sizeof(id), &idInd);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR,
        1000, 0, (SQLPOINTER)2, 0, &blobInd);

    ret = SQLExecute(hStmt);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    SQLPOINTER paramId = nullptr;
    ret = SQLParamData(hStmt, &paramId);
    EXPECT_EQ(ret, SQL_NEED_DATA);

    // Send blob data in chunks
    std::string blobText = "This is a BLOB text value sent via data-at-execution";
    ret = SQLPutData(hStmt, (SQLPOINTER)blobText.c_str(), (SQLLEN)blobText.size());
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLParamData(hStmt, &paramId);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "Final SQLParamData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();

    // Verify
    ReallocStmt();
    ExecDirect("SELECT VAL_BLOB FROM ODBC_TEST_DAE WHERE ID = 300");

    SQLCHAR buf[256] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)buf, blobText.c_str());
}

// ===== The application's buffers during SQLPutData =====

class PutDataBuffersTest : public OdbcConnectedTest {
protected:
    // Answers one SQL_NEED_DATA round and finishes the execution.
    SQLRETURN Supply(SQLPOINTER value, SQLLEN size, SQLPOINTER* token) {
        SQLRETURN rc = SQLParamData(hStmt, token);
        if (rc != SQL_NEED_DATA)
            return rc;
        rc = SQLPutData(hStmt, value, size);
        if (!SQL_SUCCEEDED(rc))
            return rc;
        SQLPOINTER next = nullptr;
        return SQLParamData(hStmt, &next);
    }

    std::string ReadAll(const char* sql) {
        ReallocStmt();
        ExecDirect(sql);
        std::string all;
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
            char text[40] = {};
            SQLLEN ind = 0;
            SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
            all += (ind == SQL_NULL_DATA ? "null" : text) + std::string(";");
        }
        return all;
    }
};

// SQL_DATA_AT_EXEC set once serves every execution, and an execution with a
// bound value in between does not disturb the next one.
TEST_F(PutDataBuffersTest, IndicatorSurvivesExecutions) {
    TempTable table(this, "ODBC_TEST_PUTD", "V VARCHAR(20)");
    ReallocStmt();
    char bound[20] = "bound";
    SQLLEN ind = SQL_DATA_AT_EXEC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0,
                     bound, sizeof(bound), &ind);

    char one[] = "one", two[] = "two", three[] = "three";
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(one, 3, &token)));
    EXPECT_EQ(token, (SQLPOINTER)bound);
    ASSERT_EQ(ind, SQL_DATA_AT_EXEC) << "SQLPutData changed the application's indicator";
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(two, 3, &token)));

    ind = SQL_NTS;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    ind = SQL_DATA_AT_EXEC;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(three, 5, &token)));
    EXPECT_STREQ(bound, "bound");

    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(nullptr, SQL_NULL_DATA, &token)));

    EXPECT_EQ(ReadAll("SELECT V FROM ODBC_TEST_PUTD ORDER BY V NULLS LAST"),
              "bound;one;three;two;null;");
}

// The bind offset applies to the bound address, not to the buffer of SQLPutData.
TEST_F(PutDataBuffersTest, BindOffset) {
    TempTable table(this, "ODBC_TEST_PUTD", "V VARCHAR(20)");
    ReallocStmt();
    struct Row { char data[8]; SQLLEN ind; } rows[2] = {};
    rows[1].ind = SQL_DATA_AT_EXEC;
    SQLLEN offset = sizeof(Row);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_TYPE, (SQLPOINTER)sizeof(Row), 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_OFFSET_PTR, &offset, 0);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0,
                     rows[0].data, sizeof(rows[0].data), &rows[0].ind);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?)", SQL_NTS),
              SQL_NEED_DATA);
    char value[] = "hello";
    SQLPOINTER token = nullptr;
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(value, 5, &token)));
    EXPECT_EQ(token, (SQLPOINTER)rows[1].data);
    EXPECT_EQ(rows[0].ind, 0);
    EXPECT_EQ(rows[1].ind, SQL_DATA_AT_EXEC);
    EXPECT_EQ(ReadAll("SELECT V FROM ODBC_TEST_PUTD"), "hello;");
}

// A value the parameter cannot take is an error of SQLPutData, and the
// statement can be executed again.
TEST_F(PutDataBuffersTest, ConversionErrorIsReported) {
    TempTable table(this, "ODBC_TEST_PUTD", "V VARCHAR(3)");
    ReallocStmt();
    SQLINTEGER value = 1234567;
    SQLLEN ind = SQL_DATA_AT_EXEC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &value, 0, &ind);
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_EQ(SQLPutData(hStmt, &value, 0), SQL_ERROR);
    EXPECT_NE(GetOdbcError(SQL_HANDLE_STMT, hStmt).find("22001"), std::string::npos);

    value = 12;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(&value, 0, &token)));
    EXPECT_EQ(ReadAll("SELECT V FROM ODBC_TEST_PUTD"), "12;");
}

// ===== Data-at-execution inside a parameter array =====

class DataAtExecArrayTest : public PutDataBuffersTest {
protected:
    static constexpr int N = 4;
    SQLUSMALLINT status[N] = {9, 9, 9, 9};
    SQLULEN processed = 0;

    void SetArray(SQLULEN bindType = SQL_PARAM_BIND_BY_COLUMN) {
        ReallocStmt();
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)(intptr_t)N, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_TYPE, (SQLPOINTER)bindType, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, status, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    }

    // Answers every request with "d<column><row>", computed from the address
    // the driver asks for; `size` is the distance between two rows. Returns
    // the requests in order.
    std::string Answer(SQLRETURN& rc, std::vector<char*> columns, size_t size) {
        std::string asked;
        SQLPOINTER token = nullptr;
        for (int guard = 0; guard < 50 && rc == SQL_NEED_DATA; ++guard) {
            rc = SQLParamData(hStmt, &token);
            if (rc != SQL_NEED_DATA) break;
            std::string name = "?";
            for (size_t c = 0; c < columns.size(); ++c)
                for (int row = 0; row < N; ++row)
                    if (token == columns[c] + row * size) name = std::to_string(c + 1) + std::to_string(row);
            asked += name + ";";
            std::string value = "d" + name;
            EXPECT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value[0], (SQLLEN)value.size())));
        }
        return asked;
    }
};

TEST_F(DataAtExecArrayTest, ColumnWise) {
    TempTable table(this, "ODBC_TEST_PUTD", "ID INTEGER, A VARCHAR(20), B VARCHAR(20)");
    SQLINTEGER ids[N] = {0, 1, 2, 3};
    char a[N][8] = {"a0", "a1", "a2", "a3"}, b[N][8] = {"b0", "b1", "b2", "b3"};
    // Row 0 has everything bound, row 1 sends A, row 2 sends both, row 3 sends B
    SQLLEN aInd[N] = {SQL_NTS, SQL_DATA_AT_EXEC, SQL_LEN_DATA_AT_EXEC(3), SQL_NTS};
    SQLLEN bInd[N] = {SQL_NTS, SQL_NTS, SQL_DATA_AT_EXEC, SQL_DATA_AT_EXEC};

    for (bool prepareFirst : {false, true}) {
        SCOPED_TRACE(prepareFirst ? "array size set after SQLPrepare" : "array size set before SQLPrepare");
        SetArray();
        const char* sql = "INSERT INTO ODBC_TEST_PUTD VALUES (?, ?, ?)";
        if (prepareFirst) {
            SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)1, 0);
            ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS)));
            SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)(intptr_t)N, 0);
        } else {
            ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS)));
        }
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL);
        SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, a, sizeof(a[0]), aInd);
        SQLBindParameter(hStmt, 3, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, b, sizeof(b[0]), bInd);
        for (int run = 0; run < 2; ++run) {
            SQLRETURN rc = SQLExecute(hStmt);
            ASSERT_EQ(rc, SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(status[0], SQL_PARAM_SUCCESS);
            EXPECT_EQ(status[1], SQL_PARAM_UNUSED);
            EXPECT_EQ(Answer(rc, {a[0], b[0]}, sizeof(a[0])), "11;12;22;23;");
            ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(processed, (SQLULEN)N);
            for (int i = 0; i < N; ++i) EXPECT_EQ(status[i], SQL_PARAM_SUCCESS) << i;
            SQLLEN count = 0;
            SQLRowCount(hStmt, &count);
            EXPECT_EQ(count, N);
            // The execution is over
            SQLPOINTER token = nullptr;
            EXPECT_EQ(SQLParamData(hStmt, &token), SQL_ERROR);
        }
        EXPECT_EQ(ReadAll("SELECT ID || A || B || COUNT(*) FROM ODBC_TEST_PUTD GROUP BY ID, A, B ORDER BY ID"),
                  "0a0b02;1d11b12;2d12d222;3a3d232;");
        ExecIgnoreError("DELETE FROM ODBC_TEST_PUTD");
    }
}

TEST_F(DataAtExecArrayTest, RowWiseWithOffsetAndIgnoredRow) {
    TempTable table(this, "ODBC_TEST_PUTD", "ID INTEGER, A VARCHAR(20)");
    struct Row { SQLINTEGER id; char a[8]; SQLLEN aInd; } rows[N + 1] = {};
    for (int i = 0; i <= N; ++i) rows[i] = {i, "x", i ? (SQLLEN)SQL_DATA_AT_EXEC : (SQLLEN)SQL_NTS};
    SQLUSMALLINT operation[N] = {SQL_PARAM_IGNORE, SQL_PARAM_PROCEED, SQL_PARAM_IGNORE, SQL_PARAM_PROCEED};
    SQLLEN offset = sizeof(Row);
    SetArray(sizeof(Row));
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_OFFSET_PTR, &offset, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_OPERATION_PTR, operation, 0);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &rows[0].id, 0, NULL);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, rows[0].a, sizeof(rows[0].a), &rows[0].aInd);
    SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?, ?)", SQL_NTS);
    ASSERT_EQ(rc, SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Answer(rc, {rows[1].a}, sizeof(Row)), "11;13;");
    ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(status[0], SQL_PARAM_UNUSED);
    EXPECT_EQ(status[1], SQL_PARAM_SUCCESS);
    EXPECT_EQ(status[2], SQL_PARAM_UNUSED);
    EXPECT_EQ(status[3], SQL_PARAM_SUCCESS);
    EXPECT_EQ(ReadAll("SELECT ID || A FROM ODBC_TEST_PUTD ORDER BY ID"), "2d11;4d13;");
}

// Each set has its own BLOB, sent in pieces, and NULL does not repeat the one before.
TEST_F(DataAtExecArrayTest, Blobs) {
    TempTable table(this, "ODBC_TEST_PUTD", "ID INTEGER, A BLOB SUB_TYPE TEXT");
    SQLINTEGER ids[N] = {0, 1, 2, 3};
    char a[N][4] = {};
    SQLLEN aInd[N] = {SQL_DATA_AT_EXEC, SQL_DATA_AT_EXEC, SQL_DATA_AT_EXEC, SQL_DATA_AT_EXEC};
    SetArray();
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL);
    SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 1000, 0, a, sizeof(a[0]), aInd);
    SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?, ?)", SQL_NTS);
    ASSERT_EQ(rc, SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLPOINTER token = nullptr;
    for (int row = 0; row < N; ++row) {
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA) << row;
        EXPECT_EQ(token, (SQLPOINTER)a[row]) << row;
        if (row == 2) {
            ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, nullptr, SQL_NULL_DATA)));
            continue;
        }
        std::string piece(3, (char)('a' + row));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &piece[0], 3)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &piece[0], 2)));
    }
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(ReadAll("SELECT CAST(A AS VARCHAR(20)) FROM ODBC_TEST_PUTD ORDER BY ID"),
              "aaaaa;bbbbb;null;ddddd;");
}

// A failed set ends the array, whether SQLPutData or the server refuses it,
// and the statement can be executed again.
TEST_F(DataAtExecArrayTest, Errors) {
    TempTable table(this, "ODBC_TEST_PUTD", "A VARCHAR(3) NOT NULL");
    SQLINTEGER a[N] = {1, 2, 3, 4};
    SQLLEN aInd[N] = {0, SQL_DATA_AT_EXEC, 0, 0};
    SetArray();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, a, 0, aInd);
    SQLPOINTER token = nullptr;
    SQLINTEGER tooLong = 12345;

    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    EXPECT_EQ(token, (SQLPOINTER)&a[1]);
    ASSERT_EQ(SQLPutData(hStmt, &tooLong, 0), SQL_ERROR);
    EXPECT_EQ(processed, 2u);
    EXPECT_EQ(status[1], SQL_PARAM_ERROR);
    EXPECT_EQ(status[2], SQL_PARAM_UNUSED);

    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, nullptr, SQL_NULL_DATA)));
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_ERROR) << "NOT NULL column";
    EXPECT_EQ(processed, 2u);
    EXPECT_EQ(status[1], SQL_PARAM_ERROR);
    EXPECT_EQ(status[2], SQL_PARAM_UNUSED);

    SQLINTEGER value = 22;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(processed, (SQLULEN)N);
    EXPECT_EQ(ReadAll("SELECT A FROM ODBC_TEST_PUTD ORDER BY A"), "1;1;1;22;3;4;");
}

TEST_F(DataAtExecArrayTest, ProcedureWithOutput) {
    ReallocStmt();
    ExecDirect("CREATE OR ALTER PROCEDURE ODBC_TEST_PUTD_P (A VARCHAR(20)) RETURNS (R VARCHAR(20)) "
               "AS BEGIN R = A || '!'; END");
    Commit();
    char a[N][8] = {"a0", "a1", "a2", "a3"}, r[N][10] = {};
    SQLLEN aInd[N] = {SQL_NTS, SQL_DATA_AT_EXEC, SQL_NTS, SQL_DATA_AT_EXEC}, rInd[N] = {};
    SetArray();
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, a, sizeof(a[0]), aInd);
    SQLBindParameter(hStmt, 2, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, r, sizeof(r[0]), rInd);
    SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)"EXECUTE PROCEDURE ODBC_TEST_PUTD_P(?)", SQL_NTS);
    EXPECT_EQ(rc, SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Answer(rc, {a[0]}, sizeof(a[0])), "11;13;");
    EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_STREQ(r[0], "a0!");
    EXPECT_STREQ(r[1], "d11!");
    EXPECT_STREQ(r[2], "a2!");
    EXPECT_STREQ(r[3], "d13!");
    ReallocStmt();
    Commit();
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_PUTD_P");
}

// NULL for a BLOB without an array
TEST_F(DataAtExecArrayTest, SingleNullBlob) {
    TempTable table(this, "ODBC_TEST_PUTD", "A BLOB SUB_TYPE TEXT");
    char a[4] = {};
    SQLLEN ind = SQL_DATA_AT_EXEC;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 100, 0, a, sizeof(a), &ind);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?)", SQL_NTS), SQL_NEED_DATA);
    SQLPOINTER token = nullptr;
    ASSERT_TRUE(SQL_SUCCEEDED(Supply(nullptr, SQL_NULL_DATA, &token)));
    EXPECT_EQ(ReadAll("SELECT CAST(A AS VARCHAR(20)) FROM ODBC_TEST_PUTD"), "null;");
}

// ===== Pieces of UTF-16 text that end anywhere, also within a character =====
//
// pyodbc sends long text in pieces with an odd number of bytes

class PutDataPiecesTest : public PutDataBuffersTest, public ::testing::WithParamInterface<const char*> {
protected:
    void SetUp() override {
        if (GetConnectionString().find("CHARSET=UTF8") == std::string::npos)
            GTEST_SKIP() << "the text needs CHARSET=UTF8";
        PutDataBuffersTest::SetUp();
    }
};

TEST_P(PutDataPiecesTest, EverySizeInBytes) {
    TempTable table(this, "ODBC_TEST_PUTD", (std::string("ID INTEGER, V ") + GetParam()).c_str());
    // a, a letter of two bytes in UTF-8, one of three, and one that needs two units in UTF-16
    const SQLWCHAR text[] = {'a', 0xFC, 0x65E5, 0xD83D, 0xDE00, 'b', 0xFC, 0xD83D, 0xDE00, 'c'};
    ReallocStmt();
    SQLINTEGER id = 0;
    SQLLEN atExec = SQL_DATA_AT_EXEC;
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUTD VALUES (?, ?)", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, nullptr), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR, 20, 0, (SQLPOINTER)1, 0, &atExec), SQL_SUCCESS);
    const int pieces = (int)sizeof(text);
    for (id = 1; id <= pieces; ++id) {
        SQLPOINTER token = nullptr;
        // An execution that is given up within a character leaves nothing for the next one
        ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
        ASSERT_EQ(SQLPutData(hStmt, (SQLPOINTER)text, 3), SQL_SUCCESS);
        ASSERT_EQ(SQLCancel(hStmt), SQL_SUCCESS);

        ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
        for (int at = 0; at < pieces; at += id)
            ASSERT_EQ(SQLPutData(hStmt, (char*)text + at, std::min<SQLLEN>(id, pieces - at)), SQL_SUCCESS)
                << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    ExecDirect("SELECT V FROM ODBC_TEST_PUTD ORDER BY ID");
    for (int size = 1; size <= pieces; ++size) {
        SQLWCHAR result[40] = {};
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, result, sizeof(result), nullptr), SQL_SUCCESS);
        EXPECT_EQ(std::vector<SQLWCHAR>(result, result + SqlWcharLen(result)), std::vector<SQLWCHAR>(std::begin(text), std::end(text)))
            << "pieces of " << size << " bytes";
    }
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
    ReallocStmt();
}

INSTANTIATE_TEST_SUITE_P(Types, PutDataPiecesTest, ::testing::Values("VARCHAR(20) CHARACTER SET UTF8", "BLOB SUB_TYPE TEXT CHARACTER SET UTF8"));

// ===== SQLPutData refuses lengths and pointers that can't be right =====

class DataAtExecInvalidTest : public OdbcConnectedTest {};

TEST_F(DataAtExecInvalidTest, RefusesInvalidArguments) {
    TempTable table(this, "ODBC_TEST_PUT", "TXT BLOB SUB_TYPE TEXT, NAME VARCHAR(20)");
    char text[] = "abcdefghijklmnopqrst";
    const struct { SQLPOINTER data; SQLLEN length; const char* state; } calls[] = {
        {text, -5, "HY090"}, {text, -10, "HY090"}, {text, -100000, "HY090"}, {nullptr, 4, "HY009"}};
    for (const char* column : {"TXT", "NAME"})
        for (SQLSMALLINT type : {SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY})
            for (const auto& call : calls) {
                SCOPED_TRACE(std::string(column) + " type " + std::to_string(type) + " length " + std::to_string(call.length));
                ReallocStmt();
                SQLLEN length = SQL_DATA_AT_EXEC;
                ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)("INSERT INTO ODBC_TEST_PUT (" + std::string(column) + ") VALUES (?)").c_str(), SQL_NTS), SQL_SUCCESS);
                ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, type, column[0] == 'T' ? SQL_LONGVARCHAR : SQL_VARCHAR,
                                           20, 0, (SQLPOINTER)1, 0, &length), SQL_SUCCESS);
                SQLPOINTER token = nullptr;
                ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
                ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
                EXPECT_EQ(SQLPutData(hStmt, call.data, call.length), SQL_ERROR);
                EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), call.state);

                // The statement can be executed again
                SQLCancel(hStmt);
                ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
                SQLWCHAR wide[] = {'a', 'b'};
                const bool isWide = type == SQL_C_WCHAR;
                EXPECT_EQ(SQLPutData(hStmt, isWide ? (SQLPOINTER)wide : text, isWide ? sizeof(wide) : 4), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(SQLParamData(hStmt, &token), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            }
    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_PUT");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER rows = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &rows, 0, nullptr);
    EXPECT_EQ(rows, 24);
}

// An empty value needs no pointer
TEST_F(DataAtExecInvalidTest, EmptyPieceWithoutPointer) {
    TempTable table(this, "ODBC_TEST_PUT", "NAME VARCHAR(20)");
    SQLLEN length = SQL_DATA_AT_EXEC;
    for (SQLSMALLINT type : {SQL_C_CHAR, SQL_C_WCHAR, SQL_C_BINARY}) {
        SCOPED_TRACE(type);
        ReallocStmt();
        ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PUT (NAME) VALUES (?)", SQL_NTS), SQL_SUCCESS);
        ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, type, SQL_VARCHAR, 20, 0, (SQLPOINTER)1, 0, &length), SQL_SUCCESS);
        SQLPOINTER token = nullptr;
        ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
        EXPECT_EQ(SQLPutData(hStmt, nullptr, 0), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(SQLParamData(hStmt, &token), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_PUT WHERE NAME = ''");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER rows = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &rows, 0, nullptr);
    EXPECT_EQ(rows, 3);
}
