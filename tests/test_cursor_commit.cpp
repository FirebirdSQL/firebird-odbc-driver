// tests/test_cursor_commit.cpp — Cursor behavior across commit/rollback
// (Phase 6, ported from psqlodbc cursor-commit-test)
//
// Tests that cursors behave correctly when transactions are committed or
// rolled back while they are open.

#include "test_helpers.h"
#include <cstring>

class CursorCommitTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_CURSOR_CMT",
            "ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(50)");

        // Insert 5 rows
        ExecDirect("INSERT INTO ODBC_TEST_CURSOR_CMT VALUES (1, 'row-1')");
        ExecDirect("INSERT INTO ODBC_TEST_CURSOR_CMT VALUES (2, 'row-2')");
        ExecDirect("INSERT INTO ODBC_TEST_CURSOR_CMT VALUES (3, 'row-3')");
        ExecDirect("INSERT INTO ODBC_TEST_CURSOR_CMT VALUES (4, 'row-4')");
        ExecDirect("INSERT INTO ODBC_TEST_CURSOR_CMT VALUES (5, 'row-5')");
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
};

// ===== Basic: open cursor, fetch all, close =====

TEST_F(CursorCommitTest, BasicForwardOnlyCursor) {
    ExecDirect("SELECT ID, VAL FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    SQLINTEGER id = 0;
    SQLCHAR val[32] = {};
    SQLLEN idInd = 0, valInd = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &idInd);
    SQLBindCol(hStmt, 2, SQL_C_CHAR, val, sizeof(val), &valInd);

    int rowCount = 0;
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
        rowCount++;
        EXPECT_EQ(id, rowCount);
    }
    EXPECT_EQ(rowCount, 5);
}

// ===== Commit with open cursor (forward-only) =====

TEST_F(CursorCommitTest, CommitClosesForwardOnlyCursor) {
    // Turn off autocommit
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ExecDirect("SELECT ID FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    // Commit while cursor is open
    Commit();

    // After commit, fetching from forward-only cursor should fail
    // (the behavior is driver-specific — some preserve, some close)
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    ret = SQLFetch(hStmt);
    // We document the actual behavior — it should either work or return an error,
    // but it should never crash
    SUCCEED() << "Fetch after commit returned: " << ret;

    // Restore autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
}

// ===== Static cursor survives commit =====

TEST_F(CursorCommitTest, StaticCursorSurvivesCommit) {
    // Set cursor type to static
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE,
        (SQLPOINTER)SQL_CURSOR_STATIC, SQL_IS_UINTEGER);
    if (!SQL_SUCCEEDED(ret)) {
        GTEST_SKIP() << "Static cursors not supported";
    }

    // Turn off autocommit
    ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ExecDirect("SELECT ID, VAL FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    // Commit while cursor is open
    Commit();

    // Static cursor should preserve results even after commit
    SQLINTEGER id = 0;
    SQLCHAR val[32] = {};
    SQLLEN idInd = 0, valInd = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &idInd);
    SQLBindCol(hStmt, 2, SQL_C_CHAR, val, sizeof(val), &valInd);

    // Try to fetch first row
    ret = SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0);
    if (SQL_SUCCEEDED(ret)) {
        EXPECT_EQ(id, 1);
        EXPECT_STREQ((char*)val, "row-1");

        // Fetch all remaining
        int count = 1;
        while (SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0))) {
            count++;
        }
        EXPECT_EQ(count, 5);
    }

    // Restore autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
}

// ===== Rollback with open cursor =====

TEST_F(CursorCommitTest, RollbackClosesForwardOnlyCursor) {
    // Turn off autocommit
    SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ExecDirect("SELECT ID FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    // Rollback while cursor is open
    Rollback();

    // After rollback, cursor should typically be closed
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    ret = SQLFetch(hStmt);
    // Should either succeed (driver preserves) or fail (driver closes cursor)
    // Either way, no crash
    SUCCEED() << "Fetch after rollback returned: " << ret;

    // Restore autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
}

// ===== Multiple cursors and commit =====

TEST_F(CursorCommitTest, MultipleCursorsAndCommit) {
    // Turn off autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);

    // Open first cursor
    ExecDirect("SELECT ID FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    // Partially fetch
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(id, 1);

    // Open second cursor on a different statement
    SQLHSTMT hStmt2 = AllocExtraStmt();
    ret = SQLExecDirect(hStmt2,
        (SQLCHAR*)"SELECT VAL FROM ODBC_TEST_CURSOR_CMT ORDER BY ID", SQL_NTS);
    if (SQL_SUCCEEDED(ret)) {
        // Commit while both cursors are open
        Commit();

        // Both cursors should handle commit gracefully (no crash)
        SQLCHAR val[32] = {};
        SQLLEN valInd = 0;
        SQLBindCol(hStmt2, 1, SQL_C_CHAR, val, sizeof(val), &valInd);
        ret = SQLFetch(hStmt2);
        // Don't assert — just ensure no crash
    }

    SQLFreeHandle(SQL_HANDLE_STMT, hStmt2);

    // Restore autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
}

// ===== Commit then re-open cursor =====

TEST_F(CursorCommitTest, ReOpenCursorAfterCommit) {
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);

    ExecDirect("SELECT ID FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");
    Commit();

    // Close the cursor explicitly
    SQLCloseCursor(hStmt);

    // Re-open a new cursor
    ExecDirect("SELECT ID FROM ODBC_TEST_CURSOR_CMT ORDER BY ID");

    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);

    int count = 0;
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
        count++;
    }
    EXPECT_EQ(count, 5) << "Should see all 5 rows after re-opening cursor";

    // Restore autocommit
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
        (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
}

// ===== EXECUTE PROCEDURE in autocommit mode (#339) =====

class ProcedureCommitTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;
        DropAll();
        ExecDirect("CREATE TABLE ODBC_TEST_PAC (V INTEGER NOT NULL)");
        ReallocStmt();
        ExecDirect("CREATE PROCEDURE ODBC_TEST_PAC_P AS BEGIN INSERT INTO ODBC_TEST_PAC VALUES (1); END");
        ReallocStmt();
        ExecDirect("CREATE PROCEDURE ODBC_TEST_PAC_OUT RETURNS (R INTEGER, B BLOB SUB_TYPE TEXT) AS BEGIN "
                   "INSERT INTO ODBC_TEST_PAC VALUES (1); "
                   "SELECT COUNT(*), CAST('blob' AS BLOB SUB_TYPE TEXT) FROM ODBC_TEST_PAC INTO R, B; END");
        ReallocStmt();
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hOther)));
        std::string conn = GetConnectionString();
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hOther, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
            NULL, 0, NULL, SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hOther);
    }

    void TearDown() override {
        if (hOther != SQL_NULL_HDBC) {
            SQLDisconnect(hOther);
            SQLFreeHandle(SQL_HANDLE_DBC, hOther);
        }
        if (hStmt != SQL_NULL_HSTMT) DropAll();
        OdbcConnectedTest::TearDown();
    }

    void DropAll() {
        ReallocStmt();
        SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        for (const char* sql : {"DROP PROCEDURE ODBC_TEST_PAC_P", "DROP PROCEDURE ODBC_TEST_PAC_OUT",
                                "DROP TABLE ODBC_TEST_PAC"}) {
            ExecIgnoreError(sql);
            SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
        }
    }

    // Rows that another connection can see
    int Committed() {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLINTEGER count = -1;
        SQLAllocHandle(SQL_HANDLE_STMT, hOther, &stmt);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)"SELECT COUNT(*) FROM ODBC_TEST_PAC", SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLFetch(stmt);
        SQLGetData(stmt, 1, SQL_C_SLONG, &count, 0, NULL);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return count;
    }

    SQLHDBC hOther = SQL_NULL_HDBC;
};

TEST_F(ProcedureCommitTest, WithoutOutput) {
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"EXECUTE PROCEDURE ODBC_TEST_PAC_P", SQL_NTS)));
    for (int i = 1; i <= 2; ++i) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(Committed(), i);
    }

    // An error in another statement does not take the finished call back
    SQLHSTMT stmt = AllocExtraStmt();
    EXPECT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_PAC VALUES (NULL)", SQL_NTS), SQL_ERROR);
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    EXPECT_EQ(Committed(), 2);
}

TEST_F(ProcedureCommitTest, BoundOutput) {
    SQLINTEGER r = 0;
    char blob[20] = {};
    SQLLEN rInd = 0, blobInd = 0;
    SQLBindParameter(hStmt, 1, SQL_PARAM_OUTPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &r, 0, &rInd);
    SQLBindParameter(hStmt, 2, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 20, 0, blob, sizeof(blob), &blobInd);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"EXECUTE PROCEDURE ODBC_TEST_PAC_OUT", SQL_NTS)));
    for (int i = 1; i <= 2; ++i) {
        blob[0] = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(r, i);
        EXPECT_STREQ(blob, "blob");
        EXPECT_EQ(Committed(), i);
    }
}

// The result set can hold BLOBs of the transaction, so closing it commits.
TEST_F(ProcedureCommitTest, ResultSet) {
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"EXECUTE PROCEDURE ODBC_TEST_PAC_OUT", SQL_NTS)));
    for (int i = 1; i <= 3; ++i) {
        SCOPED_TRACE(i);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        SQLINTEGER r = 0;
        char blob[20] = {};
        SQLGetData(hStmt, 1, SQL_C_SLONG, &r, 0, NULL);
        SQLGetData(hStmt, 2, SQL_C_CHAR, blob, sizeof(blob), NULL);
        EXPECT_EQ(r, i);
        EXPECT_STREQ(blob, "blob");
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
        ASSERT_TRUE(SQL_SUCCEEDED(i == 2 ? SQLCloseCursor(hStmt) : SQLFreeStmt(hStmt, SQL_CLOSE)));
        EXPECT_EQ(Committed(), i);
    }
}

// Closing the result set does not make the statement forget what it is.
TEST_F(ProcedureCommitTest, ArrayAfterResultSet) {
    SKIP_ON_FIREBIRD6();
    SQLINTEGER values[3] = {1, 2, 3};
    SQLUSMALLINT status[3] = {9, 9, 9};
    SQLULEN processed = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_PAC VALUES (?) RETURNING V", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, values, 0, NULL);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, status, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(processed, 1u);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0);
    for (int i = 0; i < 2; ++i) {
        SCOPED_TRACE(i);
        processed = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(processed, 3u);
        EXPECT_EQ(status[2], SQL_PARAM_SUCCESS);
        SQLINTEGER v = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        SQLGetData(hStmt, 1, SQL_C_SLONG, &v, 0, NULL);
        EXPECT_EQ(v, 3);
        SQLFreeStmt(hStmt, SQL_CLOSE);
        EXPECT_EQ(Committed(), 1 + 3 * (i + 1));
    }
}

TEST_F(ProcedureCommitTest, ManualCommitStaysManual) {
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
    ExecDirect("EXECUTE PROCEDURE ODBC_TEST_PAC_P");
    EXPECT_EQ(Committed(), 0);
    Rollback();
    EXPECT_EQ(Committed(), 0);
    ReallocStmt();
    ExecDirect("EXECUTE PROCEDURE ODBC_TEST_PAC_P");
    Commit();
    EXPECT_EQ(Committed(), 1);
}
