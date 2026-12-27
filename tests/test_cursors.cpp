// tests/test_cursors.cpp — Scrollable cursor and cursor behavior tests
// (Phase 6, ported from psqlodbc cursors-test)
//
// Tests cursor commit/rollback behavior with large result sets,
// SQL_CURSOR_COMMIT_BEHAVIOR / SQL_CURSOR_ROLLBACK_BEHAVIOR,
// and cursor preservation semantics.

#include "test_helpers.h"
#include <cstring>
#include <string>

class CursorsTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_CURSORS",
            "ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(50)");

        // Insert rows
        for (int i = 1; i <= 100; i++) {
            ReallocStmt();
            char sql[128];
            snprintf(sql, sizeof(sql),
                "INSERT INTO ODBC_TEST_CURSORS (ID, VAL) VALUES (%d, 'foo%d')", i, i);
            ExecDirect(sql);
        }
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        // Restore autocommit
        if (hDbc != SQL_NULL_HDBC) {
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
        }
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;

    // Helper: fetch result set, returning total rows fetched.
    // Optionally commit or rollback after 10 rows.
    // Returns total rows fetched (before and after the transaction action).
    struct FetchResult {
        int rowsFetched;
        bool errorAfterAction;
    };

    FetchResult fetchLargeResult(int actionAfter10) {
        FetchResult result = {0, false};

        SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
            (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
        if (!SQL_SUCCEEDED(ret)) return result;

        ret = SQLExecDirect(hStmt,
            (SQLCHAR*)"SELECT ID, VAL FROM ODBC_TEST_CURSORS ORDER BY ID",
            SQL_NTS);
        if (!SQL_SUCCEEDED(ret)) return result;

        SQLCHAR buf[64];
        SQLLEN ind;
        int i = 0;

        // Fetch first 10 rows
        for (; i < 10; i++) {
            ret = SQLFetch(hStmt);
            if (!SQL_SUCCEEDED(ret)) break;
            SQLGetData(hStmt, 2, SQL_C_CHAR, buf, sizeof(buf), &ind);
        }
        // i == 10 after the loop

        // Perform action
        if (actionAfter10 == 1) {
            // Commit
            ret = SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
        } else if (actionAfter10 == 2) {
            // Rollback
            ret = SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        }

        // Try to fetch the rest
        for (;; i++) {
            ret = SQLFetch(hStmt);
            if (ret == SQL_NO_DATA) break;
            if (!SQL_SUCCEEDED(ret)) {
                result.errorAfterAction = true;
                break;
            }
            SQLGetData(hStmt, 2, SQL_C_CHAR, buf, sizeof(buf), &ind);
        }

        result.rowsFetched = i;
        SQLFreeStmt(hStmt, SQL_CLOSE);
        return result;
    }
};

// --- Query SQL_CURSOR_COMMIT_BEHAVIOR / SQL_CURSOR_ROLLBACK_BEHAVIOR ---

TEST_F(CursorsTest, QueryCursorCommitBehavior) {
    SQLUSMALLINT info = 0;
    SQLRETURN rc = SQLGetInfo(hDbc, SQL_CURSOR_COMMIT_BEHAVIOR,
        &info, sizeof(info), NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(rc))
        << "SQLGetInfo(SQL_CURSOR_COMMIT_BEHAVIOR) failed";
    // Value must be one of SQL_CB_DELETE, SQL_CB_CLOSE, SQL_CB_PRESERVE
    EXPECT_TRUE(info == SQL_CB_DELETE || info == SQL_CB_CLOSE || info == SQL_CB_PRESERVE)
        << "Unexpected commit behavior: " << info;
}

TEST_F(CursorsTest, QueryCursorRollbackBehavior) {
    SQLUSMALLINT info = 0;
    SQLRETURN rc = SQLGetInfo(hDbc, SQL_CURSOR_ROLLBACK_BEHAVIOR,
        &info, sizeof(info), NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(rc))
        << "SQLGetInfo(SQL_CURSOR_ROLLBACK_BEHAVIOR) failed";
    EXPECT_TRUE(info == SQL_CB_DELETE || info == SQL_CB_CLOSE || info == SQL_CB_PRESERVE)
        << "Unexpected rollback behavior: " << info;
}

// --- Fetch without interruption ---

TEST_F(CursorsTest, FetchAllWithoutInterruption) {
    auto result = fetchLargeResult(0);  // no commit/rollback
    EXPECT_EQ(result.rowsFetched, 100);
    EXPECT_FALSE(result.errorAfterAction);
}

// --- Fetch with commit mid-stream ---

TEST_F(CursorsTest, FetchWithCommitMidStream) {
    auto result = fetchLargeResult(1);  // commit after 10 rows

    // Depending on SQL_CURSOR_COMMIT_BEHAVIOR, the cursor may close or preserve.
    // Either outcome is valid — but it should not crash.
    if (result.errorAfterAction) {
        // SQL_CB_CLOSE or SQL_CB_DELETE behavior
        EXPECT_EQ(result.rowsFetched, 10)
            << "After commit, expected cursor to be closed at row 10";
    } else {
        // SQL_CB_PRESERVE behavior — all rows should be fetchable
        EXPECT_EQ(result.rowsFetched, 100);
    }
}

// --- Fetch with rollback mid-stream ---

TEST_F(CursorsTest, FetchWithRollbackMidStream) {
    auto result = fetchLargeResult(2);  // rollback after 10 rows

    // Same logic as commit — behavior depends on SQL_CURSOR_ROLLBACK_BEHAVIOR
    if (result.errorAfterAction) {
        EXPECT_EQ(result.rowsFetched, 10);
    } else {
        EXPECT_EQ(result.rowsFetched, 100);
    }
}

// --- Multiple cursors on same connection ---

TEST_F(CursorsTest, MultipleCursorsOnSameConnection) {
    SQLHSTMT hStmt2 = AllocExtraStmt();

    SQLRETURN rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_CURSORS WHERE ID <= 5 ORDER BY ID",
        SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt2,
        (SQLCHAR*)"SELECT VAL FROM ODBC_TEST_CURSORS WHERE ID > 95 ORDER BY ID",
        SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    // Fetch from first
    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    EXPECT_EQ(id, 1);

    // Fetch from second
    SQLCHAR val[64] = {};
    rc = SQLFetch(hStmt2);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLGetData(hStmt2, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    EXPECT_STREQ((char*)val, "foo96");

    // Interleave more
    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    EXPECT_EQ(id, 2);

    SQLFreeStmt(hStmt2, SQL_CLOSE);
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt2);
}

// --- Close cursor explicitly, then re-execute ---

TEST_F(CursorsTest, CloseAndReExecute) {
    SQLRETURN rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_CURSORS ORDER BY ID", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    EXPECT_EQ(id, 1);

    // Close
    rc = SQLCloseCursor(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    // Re-execute different query
    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_CURSORS ORDER BY ID DESC", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    EXPECT_EQ(id, 100);
}

// --- Fetch past end returns SQL_NO_DATA ---

TEST_F(CursorsTest, FetchPastEndReturnsNoData) {
    SQLRETURN rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    EXPECT_EQ(rc, SQL_NO_DATA);

    // Fetch again after SQL_NO_DATA should still be SQL_NO_DATA
    rc = SQLFetch(hStmt);
    EXPECT_EQ(rc, SQL_NO_DATA);
}

// --- SQLSetPos: unsupported operations must fail instead of silently succeeding ---

class SetPosTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_SETPOS",
            "ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(50)");

        for (int i = 1; i <= 3; i++) {
            ReallocStmt();
            char sql[160];
            snprintf(sql, sizeof(sql),
                "INSERT INTO ODBC_TEST_SETPOS (ID, VAL) VALUES (%d, 'val%d')", i, i);
            ExecDirect(sql);
        }
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        if (hDbc != SQL_NULL_HDBC) {
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
        }
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    void OpenCursor() {
        SQLRETURN rc = SQLExecDirect(hStmt,
            (SQLCHAR*)"SELECT ID, VAL FROM ODBC_TEST_SETPOS ORDER BY ID", SQL_NTS);
        ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        rc = SQLFetch(hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    int RowCount() {
        SQLHSTMT stmt = AllocExtraStmt();
        SQLRETURN rc = SQLExecDirect(stmt,
            (SQLCHAR*)"SELECT COUNT(*) FROM ODBC_TEST_SETPOS", SQL_NTS);
        EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLINTEGER count = -1;
        SQLLEN ind = 0;
        if (SQL_SUCCEEDED(rc)) {
            rc = SQLFetch(stmt);
            EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            if (SQL_SUCCEEDED(rc)) {
                SQLGetData(stmt, 1, SQL_C_SLONG, &count, sizeof(count), &ind);
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return (int)count;
    }

    std::string ValForId(int id) {
        SQLHSTMT stmt = AllocExtraStmt();
        char sql[160];
        snprintf(sql, sizeof(sql),
            "SELECT VAL FROM ODBC_TEST_SETPOS WHERE ID = %d", id);
        SQLRETURN rc = SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS);
        EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        char buf[64] = {};
        SQLLEN ind = 0;
        if (SQL_SUCCEEDED(rc)) {
            rc = SQLFetch(stmt);
            EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            if (SQL_SUCCEEDED(rc)) {
                SQLGetData(stmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return std::string(buf);
    }

    std::unique_ptr<TempTable> table_;
};

TEST_F(SetPosTest, UpdateReturnsNotImplementedAndLeavesTableUnchanged) {
    OpenCursor();

    SQLRETURN rc = SQLSetPos(hStmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
    EXPECT_EQ(RowCount(), 3);
    EXPECT_EQ(ValForId(1), "val1");
}

TEST_F(SetPosTest, DeleteReturnsNotImplementedAndLeavesTableUnchanged) {
    OpenCursor();

    SQLRETURN rc = SQLSetPos(hStmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
    EXPECT_EQ(RowCount(), 3);
    EXPECT_EQ(ValForId(1), "val1");
}

TEST_F(SetPosTest, RefreshReturnsNotImplemented) {
    OpenCursor();

    SQLRETURN rc = SQLSetPos(hStmt, 1, SQL_REFRESH, SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
    EXPECT_EQ(RowCount(), 3);
    EXPECT_EQ(ValForId(1), "val1");
}

TEST_F(SetPosTest, AddReturnsNotImplemented) {
    OpenCursor();

    SQLRETURN rc = SQLSetPos(hStmt, 1, SQL_ADD, SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
    EXPECT_EQ(RowCount(), 3);
}

TEST_F(SetPosTest, InvalidOperationReturnsInvalidAttribute) {
    OpenCursor();

    SQLRETURN rc = SQLSetPos(hStmt, 1, static_cast<SQLUSMALLINT>(99), SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY092");
}

// ===== SQL_POSITION moves inside the current rowset =====

class SetPositionTest : public SetPosTest {
protected:
    SQLINTEGER ids[3] = {};

    // Seven rows; the cursor is static, or forward-only
    void Open(bool scrollable, int rowsetSize) {
        for (int i = 4; i <= 7; ++i)
            ExecDirect(("INSERT INTO ODBC_TEST_SETPOS (ID, VAL) VALUES (" + std::to_string(i) + ", 'val" + std::to_string(i) + "')").c_str());
        Commit();
        ReallocStmt();
        SQLSetStmtAttr(hStmt, SQL_ATTR_USE_BOOKMARKS, (SQLPOINTER)SQL_UB_VARIABLE, 0);
        if (scrollable)
            ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)SQL_CURSOR_STATIC, 0), SQL_SUCCESS);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)(intptr_t)rowsetSize, 0), SQL_SUCCESS);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
            (SQLCHAR*)"SELECT ID, VAL FROM ODBC_TEST_SETPOS ORDER BY ID", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, ids, 0, NULL), SQL_SUCCESS);
    }
    SQLRETURN Position(int row) {
        return SQLSetPos(hStmt, (SQLUSMALLINT)row, SQL_POSITION, SQL_LOCK_NO_CHANGE);
    }
    // The value, the bookmark and the row number must all belong to this row
    void ExpectRow(int id) {
        char text[20] = {};
        SQLLEN length = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 2, SQL_C_CHAR, text, sizeof(text), &length))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(std::string(text), "val" + std::to_string(id));
        SQLINTEGER bookmark = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 0, SQL_C_VARBOOKMARK, &bookmark, sizeof(bookmark), &length))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(bookmark, id);
        SQLULEN number = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_ROW_NUMBER, &number, 0, NULL)));
        EXPECT_EQ(number, (SQLULEN)id);
    }
    void ExpectRefused(int row, const char* state) {
        EXPECT_EQ(Position(row), SQL_ERROR) << row;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), state) << row;
    }
};

TEST_F(SetPositionTest, CountsFromTheCurrentRowset) {
    ASSERT_NO_FATAL_FAILURE(Open(true, 3));
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 3), SQL_SUCCESS);   // 3 4 5
    ExpectRow(3);   // a fetch puts the cursor on the first row
    for (int row : {3, 1, 2, 2}) {
        ASSERT_EQ(Position(row), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ExpectRow(2 + row);
    }
    EXPECT_EQ(ids[0], 3);   // the bound buffers stay as they are
    EXPECT_EQ(ids[2], 5);
}

// Each fetch counts from the start of the rowset, wherever the cursor is in it
TEST_F(SetPositionTest, DoesNotMoveTheRowset) {
    ASSERT_NO_FATAL_FAILURE(Open(true, 2));
    const struct { SQLSMALLINT orientation; SQLLEN offset; int first; } fetches[] = {
        {SQL_FETCH_ABSOLUTE, 2, 2}, {SQL_FETCH_NEXT, 0, 4}, {SQL_FETCH_RELATIVE, 0, 4},
        {SQL_FETCH_RELATIVE, 1, 5}, {SQL_FETCH_PRIOR, 0, 3}, {SQL_FETCH_NEXT, 0, 5}, {SQL_FETCH_LAST, 0, 6},
        {SQL_FETCH_PRIOR, 0, 4}};
    for (const auto& fetch : fetches) {
        SCOPED_TRACE(fetch.first);
        ASSERT_EQ(SQLFetchScroll(hStmt, fetch.orientation, fetch.offset), SQL_SUCCESS);
        EXPECT_EQ(ids[0], fetch.first);
        EXPECT_EQ(ids[1], fetch.first + 1);
        ASSERT_EQ(Position(1), SQL_SUCCESS);
        ASSERT_EQ(Position(2), SQL_SUCCESS);
        ExpectRow(fetch.first + 1);
    }
}

TEST_F(SetPositionTest, WorksAfterAFetchByBookmark) {
    ASSERT_NO_FATAL_FAILURE(Open(true, 3));
    SQLINTEGER bookmark = 4;
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_FETCH_BOOKMARK_PTR, &bookmark, 0), SQL_SUCCESS);
    for (int offset : {0, -2}) {
        ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_BOOKMARK, offset), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(ids[0], 4 + offset);
        ASSERT_EQ(Position(3), SQL_SUCCESS);
        ExpectRow(6 + offset);
    }
}

// SQLGetData returns a long value in parts; positioning begins it again
TEST_F(SetPositionTest, BeginsTheValueAgain) {
    ASSERT_NO_FATAL_FAILURE(Open(true, 2));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    char part[4] = {};
    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(Position(2), SQL_SUCCESS);
        EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, part, sizeof(part), NULL), SQL_SUCCESS_WITH_INFO);
        EXPECT_STREQ(part, "val");
    }
    EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, part, sizeof(part), NULL), SQL_SUCCESS);
    EXPECT_STREQ(part, "2");
}

TEST_F(SetPositionTest, RefusesRowsOutsideTheRowset) {
    ASSERT_NO_FATAL_FAILURE(Open(true, 3));
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0), SQL_SUCCESS);
    ExpectRefused(4, "HY107");
    ExpectRefused(0, "HY109");
    ExpectRow(1);   // nothing has moved
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 6), SQL_SUCCESS);   // 6 7
    ExpectRefused(3, "HY107");
    ASSERT_EQ(Position(2), SQL_SUCCESS);
    ExpectRow(7);
    EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_NO_DATA);
    EXPECT_EQ(Position(1), SQL_ERROR);
}

// A forward-only cursor keeps only the row that was fetched last
TEST_F(SetPositionTest, ForwardOnlyCursorStaysWhereItIs) {
    ASSERT_NO_FATAL_FAILURE(Open(false, 1));
    for (int id : {1, 2}) {
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        ASSERT_EQ(Position(1), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ExpectRow(id);
        ExpectRefused(2, "HY107");
    }
    ReallocStmt();
    ExecDirect("DELETE FROM ODBC_TEST_SETPOS WHERE ID > 3");
    Commit();
    ASSERT_NO_FATAL_FAILURE(Open(false, 3));
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_SUCCESS);
    ExpectRefused(1, "HY109");
    ASSERT_EQ(Position(3), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ExpectRow(3);
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_SUCCESS);
    EXPECT_EQ(ids[0], 4);
}

TEST_F(SetPosTest, PositionStillSucceeds) {
    SQLRETURN rc = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE,
        (SQLPOINTER)(intptr_t)SQL_CURSOR_STATIC, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    rc = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE,
        (SQLPOINTER)(intptr_t)SQL_SCROLLABLE, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)3, 0);
    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID, VAL FROM ODBC_TEST_SETPOS ORDER BY ID", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    rc = SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    rc = SQLSetPos(hStmt, 3, SQL_POSITION, SQL_LOCK_NO_CHANGE);
    EXPECT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLINTEGER id = 0;
    SQLLEN ind = 0;
    SQLGetData(hStmt, 1, SQL_C_SLONG, &id, 0, &ind);
    EXPECT_EQ(id, 3);
}
