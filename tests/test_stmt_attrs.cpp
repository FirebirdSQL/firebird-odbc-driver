// tests/test_stmt_attrs.cpp — Statement attribute round trips
//
// Every statement attribute the driver accepts in SQLSetStmtAttr must come
// back unchanged from SQLGetStmtAttr. The pointer attributes live in the
// descriptor headers and are only dereferenced by a later fetch or execute,
// so any address will do here; nothing is fetched or executed.

#include "test_helpers.h"

class StmtAttrTest : public OdbcConnectedTest {
protected:
    // Sets `attr` to a pointer, reads it back, then sets it to NULL and
    // reads that back as well.
    void ExpectPointerRoundTrip(SQLINTEGER attr, const char* name) {
        SQLULEN sink[4] = {};
        SQLPOINTER in = sink;

        SQLRETURN ret = SQLSetStmtAttr(hStmt, attr, in, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << name << ": set failed: "
                                        << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        SQLPOINTER out = nullptr;
        ret = SQLGetStmtAttr(hStmt, attr, &out, 0, nullptr);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << name << ": get failed: "
                                        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(out, in) << name;

        ret = SQLSetStmtAttr(hStmt, attr, nullptr, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << name << ": set NULL failed: "
                                        << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        out = in;
        ret = SQLGetStmtAttr(hStmt, attr, &out, 0, nullptr);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << name << ": get after NULL failed: "
                                        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(out, nullptr) << name;
    }
};

TEST_F(StmtAttrTest, RowsFetchedPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_ROWS_FETCHED_PTR, "SQL_ATTR_ROWS_FETCHED_PTR");
}

TEST_F(StmtAttrTest, RowBindOffsetPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_ROW_BIND_OFFSET_PTR, "SQL_ATTR_ROW_BIND_OFFSET_PTR");
}

TEST_F(StmtAttrTest, RowOperationPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_ROW_OPERATION_PTR, "SQL_ATTR_ROW_OPERATION_PTR");
}

TEST_F(StmtAttrTest, ParamsProcessedPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_PARAMS_PROCESSED_PTR, "SQL_ATTR_PARAMS_PROCESSED_PTR");
}

TEST_F(StmtAttrTest, ParamBindOffsetPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_PARAM_BIND_OFFSET_PTR, "SQL_ATTR_PARAM_BIND_OFFSET_PTR");
}

TEST_F(StmtAttrTest, ParamOperationPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_PARAM_OPERATION_PTR, "SQL_ATTR_PARAM_OPERATION_PTR");
}

TEST_F(StmtAttrTest, ParamStatusPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_PARAM_STATUS_PTR, "SQL_ATTR_PARAM_STATUS_PTR");
}

// Control: the one pointer attribute that could already be read back.
TEST_F(StmtAttrTest, RowStatusPtr) {
    ExpectPointerRoundTrip(SQL_ATTR_ROW_STATUS_PTR, "SQL_ATTR_ROW_STATUS_PTR");
}

TEST_F(StmtAttrTest, CursorScrollable) {
    SQLULEN value = 999;
    SQLRETURN ret = SQLGetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, &value, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(value, (SQLULEN)SQL_NONSCROLLABLE) << "default";

    ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, (SQLPOINTER)SQL_SCROLLABLE, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    value = 999;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, &value, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(value, (SQLULEN)SQL_SCROLLABLE);

    // Asking for a scrollable cursor moves the cursor type off forward-only.
    value = 999;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, &value, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_NE(value, (SQLULEN)SQL_CURSOR_FORWARD_ONLY);

    ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, (SQLPOINTER)SQL_NONSCROLLABLE, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    value = 999;
    ret = SQLGetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE, &value, 0, nullptr);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(value, (SQLULEN)SQL_NONSCROLLABLE);
}

// ===== SQL_ATTR_PARAMS_PROCESSED_PTR / SQL_ATTR_PARAM_STATUS_PTR with one set =====

class SingleParamSetTest : public OdbcConnectedTest {
protected:
    static constexpr SQLUSMALLINT UNTOUCHED = 99;
    SQLULEN processed = UNTOUCHED;
    SQLUSMALLINT status = UNTOUCHED;
    SQLINTEGER value = 1;
    SQLLEN ind = 0;

    void Bind() {
        ReallocStmt();
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, &status, 0)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG,
                                                   SQL_INTEGER, 0, 0, &value, 0, &ind)));
    }

    void Expect(SQLULEN expectedProcessed, SQLUSMALLINT expectedStatus, const char* step) {
        EXPECT_EQ(processed, expectedProcessed) << step;
        EXPECT_EQ(status, expectedStatus) << step;
        processed = status = UNTOUCHED;
    }
};

TEST_F(SingleParamSetTest, Insert) {
    SKIP_ON_FIREBIRD6();
    TempTable table(this, "ODBC_TEST_ONESET", "V INTEGER NOT NULL");
    Bind();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_ONESET VALUES (?)", SQL_NTS)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Expect(1, SQL_PARAM_SUCCESS, "SQLExecute");

    ind = SQL_NULL_DATA;
    ASSERT_EQ(SQLExecute(hStmt), SQL_ERROR);
    Expect(1, SQL_PARAM_ERROR, "server error");

    ind = SQL_DATA_AT_EXEC;
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    Expect(0, SQL_PARAM_UNUSED, "waiting for data");
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &value, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Expect(1, SQL_PARAM_SUCCESS, "SQLParamData");
}

TEST_F(SingleParamSetTest, SelectAndNoRowsAffected) {
    SKIP_ON_FIREBIRD6();
    TempTable table(this, "ODBC_TEST_ONESET", "V INTEGER NOT NULL");
    Bind();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT V FROM ODBC_TEST_ONESET WHERE V = ?", SQL_NTS)));
    Expect(1, SQL_PARAM_SUCCESS, "SELECT");
    SQLFreeStmt(hStmt, SQL_CLOSE);

    EXPECT_EQ(SQLExecDirect(hStmt,
        (SQLCHAR*)"DELETE FROM ODBC_TEST_ONESET WHERE V = ?", SQL_NTS), SQL_NO_DATA);
    Expect(1, SQL_PARAM_SUCCESS, "DELETE without rows");
}

// A query takes only the first set of an array, and says so.
TEST_F(SingleParamSetTest, SelectWithAnArray) {
    SKIP_ON_FIREBIRD6();
    TempTable table(this, "ODBC_TEST_ONESET", "V INTEGER NOT NULL");
    ReallocStmt();
    SQLINTEGER values[3] = {1, 2, 3};
    SQLUSMALLINT statuses[3] = {UNTOUCHED, UNTOUCHED, UNTOUCHED};
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, statuses, 0);
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, values, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT V FROM ODBC_TEST_ONESET WHERE V = ?", SQL_NTS)));
    EXPECT_EQ(processed, 1u);
    EXPECT_EQ(statuses[0], SQL_PARAM_SUCCESS);
    EXPECT_EQ(statuses[1], SQL_PARAM_UNUSED);
    EXPECT_EQ(statuses[2], SQL_PARAM_UNUSED);
}
