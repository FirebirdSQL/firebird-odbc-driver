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

// ===== Attributes that choose the kind of cursor =====

// The driver itself is asked, because unixODBC checks this before
class CursorStateTest : public OdbcConnectedTest {
protected:
    typedef SQLRETURN (SQL_API *SetStmtAttr)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    typedef SQLRETURN (SQL_API *GetDiagRec)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLCHAR*, SQLINTEGER*, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    SetStmtAttr setStmtAttr = nullptr;
    GetDiagRec getDiagRec = nullptr;

    // The SQLSTATE of setting the attribute to the value it has, or empty
    std::string Change(SQLINTEGER attribute, SQLULEN value) {
        SQLHSTMT driver = hStmt;
        if (!SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &driver, sizeof(driver), nullptr)))
            return "no handle";
        if (!setStmtAttr) {
            setStmtAttr = DriverFunction<SetStmtAttr>(driver, "SQLSetStmtAttr");
            getDiagRec = DriverFunction<GetDiagRec>(driver, "SQLGetDiagRec");
            if (!setStmtAttr || !getDiagRec) return "no function";
        }
        if (setStmtAttr(driver, attribute, (SQLPOINTER)value, 0) == SQL_SUCCESS) return "";
        SQLCHAR state[6] = {}, text[200];
        SQLINTEGER native;
        SQLSMALLINT length;
        getDiagRec(SQL_HANDLE_STMT, driver, 1, state, &native, text, sizeof(text), &length);
        return (const char*)state;
    }

    void ExpectAll(const std::string& state) {
        const struct { SQLINTEGER attribute; SQLULEN value; } attributes[] = {
            {SQL_ATTR_CONCURRENCY, SQL_CONCUR_READ_ONLY}, {SQL_ATTR_CURSOR_TYPE, SQL_CURSOR_FORWARD_ONLY},
            {SQL_ATTR_USE_BOOKMARKS, SQL_UB_OFF}, {SQL_ATTR_CURSOR_SCROLLABLE, SQL_NONSCROLLABLE},
            {SQL_ATTR_CURSOR_SENSITIVITY, SQL_UNSPECIFIED}};
        for (const auto& a : attributes)
            EXPECT_EQ(Change(a.attribute, a.value), state) << "attribute " << a.attribute;
        // The driver doesn't have this one, which matters only if it could be set now
        EXPECT_EQ(Change(SQL_ATTR_SIMULATE_CURSOR, SQL_SC_UNIQUE), state.empty() ? "HYC00" : state);
        // Others can always be set
        EXPECT_EQ(Change(SQL_ATTR_ROW_ARRAY_SIZE, 1), "");
        EXPECT_EQ(Change(SQL_ATTR_MAX_ROWS, 0), "");
    }

    void Close() { ASSERT_EQ(SQLCloseCursor(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt); }
};

TEST_F(CursorStateTest, ExecutedDirectly) {
    ExpectAll("");
    ExecDirect("SELECT RDB$RELATION_ID FROM RDB$DATABASE");
    ExpectAll("24000");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    ExpectAll("24000");
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
    ExpectAll("24000");
    Close();
    ExpectAll("");
}

TEST_F(CursorStateTest, Prepared) {
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"SELECT RDB$RELATION_ID FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS);
    ExpectAll("HY011");
    ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS);
    ExpectAll("24000");
    Close();
    ExpectAll("HY011");

    // The refused changes have changed nothing
    ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS);
    EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    Close();

    // A statement that is executed directly takes the place of the prepared one
    ExecDirect("SELECT RDB$RELATION_ID FROM RDB$DATABASE");
    Close();
    ExpectAll("");
}

TEST_F(CursorStateTest, FailedPrepare) {
    // A statement that can't be prepared, and the one before it is gone
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS);
    SQLRETURN ret = SQLPrepare(hStmt, (SQLCHAR*)"SELECT NOTHING FROM NOWHERE", SQL_NTS);
    if (ret == SQL_SUCCESS) ret = SQLExecute(hStmt);
    ASSERT_EQ(ret, SQL_ERROR);
    ExpectAll("");
}

TEST_F(CursorStateTest, CatalogFunction) {
    ASSERT_EQ(SQLTables(hStmt, NULL, 0, NULL, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, NULL, 0), SQL_SUCCESS);
    ExpectAll("24000");
    Close();
    ExpectAll("");
}

// Preparing again for the return value isn't done by the program
TEST_F(CursorStateTest, CallWithReturnValue) {
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_STATE");
    Commit();
    ReallocStmt();
    ExecDirect("CREATE PROCEDURE ODBC_TEST_STATE RETURNS (N INTEGER) AS BEGIN N = 5; SUSPEND; END");
    Commit();
    ReallocStmt();
    SQLINTEGER value = 0;
    SQLLEN ind = 0;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_OUTPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &value, 0, &ind), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"{? = call ODBC_TEST_STATE}", SQL_NTS)))
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(value, 5);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    ExpectAll("");
    ReallocStmt();
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_STATE");
    Commit();
}
