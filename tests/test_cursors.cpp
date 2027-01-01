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

TEST_F(SetPosTest, RefreshNeedsAScrollableCursor) {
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

// The rows of a block can be read in any order, though the cursor is forward-only
TEST_F(SetPositionTest, ForwardOnlyCursorKeepsTheRowset) {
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
    for (int first : {1, 4, 7}) {
        SCOPED_TRACE(first);
        ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_SUCCESS);
        EXPECT_EQ(ids[0], first);
        const int rows = first == 7 ? 1 : 3;
        ExpectRow(first + rows - 1);    // without SQLSetPos it is the last one, as before
        for (int row : {1, 3, 2, 2, 1})
            if (row <= rows) {
                ASSERT_EQ(Position(row), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                ExpectRow(first + row - 1);
            }
        ExpectRefused(rows + 1, "HY107");
        ExpectRefused(0, "HY109");
    }
    EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_NO_DATA);
    EXPECT_EQ(Position(1), SQL_ERROR);
}

// The rows are not kept if every column is bound. That must never give the wrong row
TEST_F(SetPositionTest, ForwardOnlyCursorWithEveryColumnBound) {
    ASSERT_NO_FATAL_FAILURE(Open(false, 3));
    char texts[3][20] = {};
    ASSERT_EQ(SQLBindCol(hStmt, 2, SQL_C_CHAR, texts, sizeof(texts[0]), NULL), SQL_SUCCESS);
    for (int first : {1, 4}) {
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        for (int row : {1, 2, 3}) {
            ASSERT_EQ(Position(row), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(ids[row - 1], first + row - 1);
            EXPECT_EQ(std::string(texts[row - 1]), "val" + std::to_string(first + row - 1));
            if (row == 3) {
                ExpectRow(first + 2);
                continue;
            }
            char text[20] = {};
            EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, text, sizeof(text), NULL), SQL_ERROR);
            EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY109");
            EXPECT_STREQ(text, "");
        }
    }
}

// The server can only change the row that it has sent last. After SQLSetPos to another one,
// UPDATE ... WHERE CURRENT OF would have changed the wrong row
TEST_F(SetPositionTest, PositionedUpdateNeedsTheLastRow) {
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    ReallocStmt();
    ASSERT_EQ(SQLSetCursorName(hStmt, (SQLCHAR*)"POS_CUR", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)2, 0), SQL_SUCCESS);
    ExecDirect("SELECT ID, VAL FROM ODBC_TEST_SETPOS FOR UPDATE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLHSTMT update = AllocExtraStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(update, (SQLCHAR*)"UPDATE ODBC_TEST_SETPOS SET VAL = 'new' WHERE Current  OF pos_cur", SQL_NTS)))
        << GetOdbcError(SQL_HANDLE_STMT, update);
    ASSERT_EQ(Position(1), SQL_SUCCESS);
    EXPECT_EQ(SQLExecute(update), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, update), "HY109");
    SQLHSTMT other = AllocExtraStmt();  // statements without it work
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(other, (SQLCHAR*)"UPDATE ODBC_TEST_SETPOS SET VAL = 'three' WHERE ID = 3", SQL_NTS)));
    SQLFreeHandle(SQL_HANDLE_STMT, other);

    ASSERT_EQ(Position(2), SQL_SUCCESS);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLExecute(update))) << GetOdbcError(SQL_HANDLE_STMT, update);
    SQLFreeHandle(SQL_HANDLE_STMT, update);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    Commit();
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0), SQL_SUCCESS);
    EXPECT_EQ(ValForId(1), "val1");
    EXPECT_EQ(ValForId(2), "new");
    EXPECT_EQ(ValForId(3), "three");
}

// Right after a fetch the current row of a block is the first one, but the server has
// sent the whole block: without SQLSetPos the last row would be changed
TEST_F(SetPositionTest, PositionedUpdateOfABlockWithoutSetPos) {
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    ReallocStmt();
    ASSERT_EQ(SQLSetCursorName(hStmt, (SQLCHAR*)"POS_CUR", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)2, 0), SQL_SUCCESS);
    ExecDirect("SELECT ID, VAL FROM ODBC_TEST_SETPOS FOR UPDATE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLHSTMT update = AllocExtraStmt();
    EXPECT_EQ(SQLExecDirect(update, (SQLCHAR*)"UPDATE ODBC_TEST_SETPOS SET VAL = 'new' WHERE CURRENT OF POS_CUR", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, update), "HY109");
    SQLFreeHandle(SQL_HANDLE_STMT, update);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    Commit();
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0), SQL_SUCCESS);
    EXPECT_EQ(ValForId(2), "val2");
}

// What the package "odbc" of Node.js does with fetchSize: the numbers are bound, the blobs
// come from SQLGetData. Every row had the blob of the last one, and later an error.
TEST_F(SetPositionTest, BlobsOfAForwardOnlyBlock) {
    struct Query { const char* sql; std::vector<std::string> expected; } queries[] = {
        {"SELECT ID, CASE WHEN ID <> 4 THEN CAST('blob' || ID AS BLOB SUB_TYPE TEXT) END, 'x' || ID FROM ODBC_TEST_SETPOS ORDER BY ID",
            {"blob1", "blob2", "blob3", "", "blob5", "blob6", "blob7"}},
        // This blob ends with the transaction, which autocommit ends with the cursor
        {"SELECT 1, LIST(ID, ''), 'x1' FROM ODBC_TEST_SETPOS", {"1234567"}}};
    for (int size : {2, 3, 10})
        for (const Query& query : queries)
            for (bool byRow : {false, true}) {
                SCOPED_TRACE(std::to_string(size) + (byRow ? " by row: " : ": ") + query.sql);
                if (size == 2 && !byRow && &query == queries)
                    ASSERT_NO_FATAL_FAILURE(Open(false, 1));    // fills the table
                ReallocStmt();
                struct { SQLINTEGER id; SQLLEN length; } rows[10] = {};
                if (byRow)
                    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_BIND_TYPE, (SQLPOINTER)sizeof(rows[0]), 0), SQL_SUCCESS);
                ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)(intptr_t)size, 0), SQL_SUCCESS);
                SQLULEN fetched = 0;
                ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0), SQL_SUCCESS);
                ExecDirect(query.sql);
                SQLINTEGER numbers[10] = {};
                ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, byRow ? &rows[0].id : numbers, 0, byRow ? &rows[0].length : NULL), SQL_SUCCESS);
                std::vector<std::string> seen;
                SQLRETURN rc;
                while (SQL_SUCCEEDED(rc = SQLFetch(hStmt)))
                    for (SQLULEN row = 1; row <= fetched; ++row) {
                        ASSERT_EQ(Position((int)row), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                        std::string blob;
                        char part[4];
                        SQLLEN length = 0;
                        while (SQL_SUCCEEDED(rc = SQLGetData(hStmt, 2, SQL_C_CHAR, part, sizeof(part), &length)) && length != SQL_NULL_DATA)
                            blob += part;
                        ASSERT_NE(rc, SQL_ERROR) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                        seen.push_back(blob);
                        char text[8] = {};
                        ASSERT_EQ(SQLGetData(hStmt, 3, SQL_C_CHAR, text, sizeof(text), NULL), SQL_SUCCESS);
                        EXPECT_EQ(std::string(text), "x" + std::to_string(byRow ? rows[row - 1].id : numbers[row - 1]));
                    }
                EXPECT_EQ(rc, SQL_NO_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(seen, query.expected);
            }
}

// SQL_ATTR_MAX_ROWS can end the result inside of a block
TEST_F(SetPositionTest, ForwardOnlyBlockWithMaxRows) {
    ASSERT_NO_FATAL_FAILURE(Open(false, 3));
    SQLFreeStmt(hStmt, SQL_CLOSE);
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_MAX_ROWS, (SQLPOINTER)5, 0), SQL_SUCCESS);
    ExecDirect("SELECT ID, VAL FROM ODBC_TEST_SETPOS ORDER BY ID");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    ASSERT_EQ(Position(1), SQL_SUCCESS);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    ExpectRefused(3, "HY107");
    ASSERT_EQ(Position(1), SQL_SUCCESS);
    ExpectRow(4);
    ASSERT_EQ(Position(2), SQL_SUCCESS);
    ExpectRow(5);
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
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

// ===== SQL_REFRESH writes rows of the rowset to the bound columns again =====

class RefreshTest : public SetPositionTest, public ::testing::WithParamInterface<bool> {
protected:
    struct Row { SQLINTEGER id; SQLLEN idLength; char text[12]; SQLLEN textLength; } rows[3];
    SQLINTEGER columnIds[3];
    SQLLEN idLengths[3], textLengths[3];
    char texts[3][12];
    SQLUSMALLINT status[3];

    // Bound row by row, or column by column
    void OpenAndFetch(int from) {
        ASSERT_NO_FATAL_FAILURE(Open(true, 3));
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_STATUS_PTR, status, 0), SQL_SUCCESS);
        if (GetParam()) {
            ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_BIND_TYPE, (SQLPOINTER)sizeof(Row), 0), SQL_SUCCESS);
            ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, &rows[0].id, 0, &rows[0].idLength), SQL_SUCCESS);
            ASSERT_EQ(SQLBindCol(hStmt, 2, SQL_C_CHAR, rows[0].text, sizeof(rows[0].text), &rows[0].textLength), SQL_SUCCESS);
        } else {
            ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, columnIds, 0, idLengths), SQL_SUCCESS);
            ASSERT_EQ(SQLBindCol(hStmt, 2, SQL_C_CHAR, texts, sizeof(texts[0]), textLengths), SQL_SUCCESS);
        }
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, from))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    void Clear() {
        memset(rows, 0, sizeof(rows));
        memset(columnIds, 0, sizeof(columnIds));
        memset(idLengths, 0, sizeof(idLengths));
        memset(textLengths, 0, sizeof(textLengths));
        memset(texts, 0, sizeof(texts));
    }
    // id 0: the row was not written
    void ExpectBuffers(int first, int second, int third) {
        const int expected[] = {first, second, third};
        for (int i = 0; i < 3; ++i) {
            SCOPED_TRACE(i);
            const std::string text = expected[i] ? "val" + std::to_string(expected[i]) : "";
            EXPECT_EQ(GetParam() ? rows[i].id : columnIds[i], expected[i]);
            EXPECT_EQ(GetParam() ? rows[i].idLength : idLengths[i], expected[i] ? 4 : 0);
            EXPECT_EQ(std::string(GetParam() ? rows[i].text : texts[i]), text);
            EXPECT_EQ(GetParam() ? rows[i].textLength : textLengths[i], (SQLLEN)text.size());
        }
    }
    SQLRETURN Refresh(int row) {
        return SQLSetPos(hStmt, (SQLUSMALLINT)row, SQL_REFRESH, SQL_LOCK_NO_CHANGE);
    }
};

TEST_P(RefreshTest, WritesOneRowOrAll) {
    ASSERT_NO_FATAL_FAILURE(OpenAndFetch(3));
    ExpectBuffers(3, 4, 5);
    for (int i = 0; i < 2; ++i) {
        Clear();
        ASSERT_EQ(Refresh(2), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ExpectBuffers(0, 4, 0);
        ExpectRow(4);   // the cursor is on this row now
        Clear();
        ASSERT_EQ(Refresh(0), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ExpectBuffers(3, 4, 5);
        ExpectRow(4);   // and stays there
    }
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_SUCCESS);
    ExpectBuffers(6, 7, 5);
}

TEST_P(RefreshTest, SkipsIgnoredRowsOnlyForAll) {
    ASSERT_NO_FATAL_FAILURE(OpenAndFetch(1));
    SQLUSMALLINT operations[] = {SQL_ROW_PROCEED, SQL_ROW_IGNORE, SQL_ROW_PROCEED};
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_OPERATION_PTR, operations, 0), SQL_SUCCESS);
    Clear();
    ASSERT_EQ(Refresh(0), SQL_SUCCESS);
    ExpectBuffers(1, 0, 3);
    ASSERT_EQ(Refresh(2), SQL_SUCCESS);
    ExpectBuffers(1, 2, 3);
}

// The last rowset can be shorter, and an offset moves all buffers
TEST_P(RefreshTest, ShortRowsetAndOffset) {
    ASSERT_NO_FATAL_FAILURE(OpenAndFetch(7));
    Clear();
    ASSERT_EQ(Refresh(0), SQL_SUCCESS);
    ExpectBuffers(7, 0, 0);
    EXPECT_EQ(Refresh(2), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY107");

    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0), SQL_SUCCESS);
    if (GetParam()) {
        SQLLEN offset = sizeof(Row);
        ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_BIND_OFFSET_PTR, &offset, 0), SQL_SUCCESS);
        Clear();
        EXPECT_EQ(Refresh(2), SQL_SUCCESS);
        ExpectBuffers(0, 0, 2);
        SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_BIND_OFFSET_PTR, nullptr, 0);
    }
}

// A column that is bound after the fetch gets its value, and truncation is reported
TEST_P(RefreshTest, FillsColumnsBoundLater) {
    ASSERT_NO_FATAL_FAILURE(OpenAndFetch(1));
    char piece[3][3] = {};
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_BIND_TYPE, (SQLPOINTER)(GetParam() ? sizeof(piece[0]) : 0), 0), SQL_SUCCESS);
    ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, nullptr, 0, nullptr), SQL_SUCCESS);
    ASSERT_EQ(SQLBindCol(hStmt, 2, SQL_C_CHAR, piece, sizeof(piece[0]), nullptr), SQL_SUCCESS);
    EXPECT_EQ(Refresh(3), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004");
    EXPECT_STREQ(piece[2], "va");
    EXPECT_STREQ(piece[0], "");
}

TEST_P(RefreshTest, RefusesWhatItCannotDo) {
    ASSERT_NO_FATAL_FAILURE(OpenAndFetch(1));
    EXPECT_EQ(SQLSetPos(hStmt, 1, SQL_REFRESH, SQL_LOCK_EXCLUSIVE), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
    EXPECT_EQ(Refresh(4), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY107");
    ExpectRow(1);
}

INSTANTIATE_TEST_SUITE_P(RowWise, RefreshTest, ::testing::Bool());

// ===== The driver uses static cursors instead of the types it doesn't have, and says so =====

TEST_F(SetPosTest, OtherCursorTypesBecomeStatic) {
    for (SQLULEN type : {SQL_CURSOR_KEYSET_DRIVEN, SQL_CURSOR_DYNAMIC}) {
        SCOPED_TRACE(type);
        ReallocStmt();
        EXPECT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)type, 0), SQL_SUCCESS_WITH_INFO);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01S02");
        SQLULEN used = 0;
        ASSERT_EQ(SQLGetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, &used, 0, nullptr), SQL_SUCCESS);
        EXPECT_EQ(used, (SQLULEN)SQL_CURSOR_STATIC);
        ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT ID FROM ODBC_TEST_SETPOS ORDER BY ID", SQL_NTS), SQL_SUCCESS);
        EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_LAST, 0), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    EXPECT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)SQL_CURSOR_STATIC, 0), SQL_SUCCESS);
}

TEST_F(SetPosTest, ReportsWhatCursorsCanDo) {
    const struct { SQLUSMALLINT type; SQLUINTEGER has, hasNot; } infos[] = {
        {SQL_FORWARD_ONLY_CURSOR_ATTRIBUTES1, SQL_CA1_NEXT, SQL_CA1_ABSOLUTE | SQL_CA1_RELATIVE | SQL_CA1_BOOKMARK | SQL_CA1_POS_REFRESH},
        {SQL_STATIC_CURSOR_ATTRIBUTES1, SQL_CA1_NEXT | SQL_CA1_ABSOLUTE | SQL_CA1_RELATIVE | SQL_CA1_POS_POSITION | SQL_CA1_POS_REFRESH, SQL_CA1_POS_UPDATE | SQL_CA1_POS_DELETE},
        {SQL_KEYSET_CURSOR_ATTRIBUTES1, 0, 0xFFFFFFFF}, {SQL_KEYSET_CURSOR_ATTRIBUTES2, 0, 0xFFFFFFFF},
        {SQL_DYNAMIC_CURSOR_ATTRIBUTES1, 0, 0xFFFFFFFF}, {SQL_DYNAMIC_CURSOR_ATTRIBUTES2, 0, 0xFFFFFFFF}};
    for (const auto& info : infos) {
        SQLUINTEGER value = 0;
        ASSERT_EQ(SQLGetInfo(hDbc, info.type, &value, sizeof(value), nullptr), SQL_SUCCESS);
        EXPECT_EQ(value & info.has, info.has) << info.type;
        EXPECT_EQ(value & info.hasNot, 0u) << info.type;
    }
}
