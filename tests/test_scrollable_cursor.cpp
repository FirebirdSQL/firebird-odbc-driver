// test_scrollable_cursor.cpp — Tests for scrollable cursor support (Task 4.7)
#include "test_helpers.h"

// ============================================================================
// ScrollableCursorTest: Validate static scrollable cursor operations
// ============================================================================
class ScrollableCursorTest : public OdbcConnectedTest {
protected:
    static constexpr int NUM_ROWS = 10;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (hDbc == SQL_NULL_HDBC) return;

        // Create and populate test table
        ExecIgnoreError("DROP TABLE SCROLL_TEST");
        Commit();
        ReallocStmt();
        ExecDirect("CREATE TABLE SCROLL_TEST (ID INTEGER NOT NULL PRIMARY KEY, NAME VARCHAR(30))");
        Commit();
        ReallocStmt();

        for (int i = 1; i <= NUM_ROWS; ++i) {
            char sql[256];
            snprintf(sql, sizeof(sql),
                "INSERT INTO SCROLL_TEST (ID, NAME) VALUES (%d, 'Row_%02d')", i, i);
            ExecDirect(sql);
            ReallocStmt();
        }
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        if (hDbc != SQL_NULL_HDBC) {
            ExecIgnoreError("DROP TABLE SCROLL_TEST");
            SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
        }
        OdbcConnectedTest::TearDown();
    }

    void OpenScrollableCursor(const char* sql) {
        // Set cursor type to STATIC (scrollable)
        SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE,
                                        (SQLPOINTER)(intptr_t)SQL_CURSOR_STATIC, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_SCROLLABLE,
                              (SQLPOINTER)(intptr_t)SQL_SCROLLABLE, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret));

        ret = SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    int FetchID() {
        SQLINTEGER id = 0;
        SQLLEN ind = 0;
        SQLGetData(hStmt, 1, SQL_C_SLONG, &id, sizeof(id), &ind);
        return id;
    }
};

TEST_F(ScrollableCursorTest, FetchFirstAndLast) {
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch first
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FetchID(), 1);

    // Fetch last
    ret = SQLFetchScroll(hStmt, SQL_FETCH_LAST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FetchID(), NUM_ROWS);
}

TEST_F(ScrollableCursorTest, FetchPrior) {
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch last
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_LAST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), NUM_ROWS);

    // Fetch prior
    ret = SQLFetchScroll(hStmt, SQL_FETCH_PRIOR, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), NUM_ROWS - 1);
}

TEST_F(ScrollableCursorTest, FetchAbsolute) {
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch absolute row 5
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 5);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(FetchID(), 5);

    // Fetch absolute last row (negative)
    ret = SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, -1);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), NUM_ROWS);
}

TEST_F(ScrollableCursorTest, FetchRelative) {
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Move to row 3
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 3);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), 3);

    // Relative +2 = row 5
    ret = SQLFetchScroll(hStmt, SQL_FETCH_RELATIVE, 2);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), 5);

    // Relative -3 = row 2
    ret = SQLFetchScroll(hStmt, SQL_FETCH_RELATIVE, -3);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), 2);
}

TEST_F(ScrollableCursorTest, FetchNextInScrollable) {
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch next should work in scrollable cursor
    for (int i = 1; i <= NUM_ROWS; ++i) {
        SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Row " << i << ": " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(FetchID(), i);
    }

    // After last row, should get SQL_NO_DATA
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0);
    EXPECT_EQ(ret, SQL_NO_DATA);
}

TEST_F(ScrollableCursorTest, ForwardOnlyRejectsPrior) {
    GTEST_SKIP() << "Requires Phase 4: forward-only cursor SQLSTATE HY106 enforcement";
    // With forward-only cursor, SQL_FETCH_PRIOR should fail with HY106
    SQLRETURN ret = SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE,
                                    (SQLPOINTER)(intptr_t)SQL_CURSOR_FORWARD_ONLY, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    ret = SQLExecDirect(hStmt, (SQLCHAR*)"SELECT ID FROM SCROLL_TEST ORDER BY ID", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // First fetch should work
    ret = SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // PRIOR should fail
    ret = SQLFetchScroll(hStmt, SQL_FETCH_PRIOR, 0);
    EXPECT_EQ(ret, SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY106");
}

TEST_F(ScrollableCursorTest, FetchBeyondEndReturnsNoData) {
    GTEST_SKIP() << "Requires Phase 4: scrollable cursor edge case handling";
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch absolute beyond end
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, NUM_ROWS + 10);
    EXPECT_EQ(ret, SQL_NO_DATA);
}

TEST_F(ScrollableCursorTest, FetchBeforeStartReturnsNoData) {
    GTEST_SKIP() << "Requires Phase 4: scrollable cursor edge case handling";
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Fetch absolute 0 (before first)
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 0);
    EXPECT_EQ(ret, SQL_NO_DATA);
}

TEST_F(ScrollableCursorTest, RewindAfterEnd) {
    GTEST_SKIP() << "Requires Phase 4: scrollable cursor rewind support";
    OpenScrollableCursor("SELECT ID, NAME FROM SCROLL_TEST ORDER BY ID");

    // Scroll to end
    SQLRETURN ret = SQLFetchScroll(hStmt, SQL_FETCH_LAST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), NUM_ROWS);

    // Try to go past end
    ret = SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0);
    EXPECT_EQ(ret, SQL_NO_DATA);

    // Rewind to first
    ret = SQLFetchScroll(hStmt, SQL_FETCH_FIRST, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(FetchID(), 1);
}

// ===== SQL_ATTR_KEYSET_SIZE is its own attribute, not the rowset size (#307) =====
TEST_F(ScrollableCursorTest, KeysetSizeDoesNotChangeRowArraySize) {
    SQLULEN v = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, &v, 0, NULL)));
    EXPECT_EQ(v, 1u);

    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_KEYSET_SIZE, (SQLPOINTER)7, 0)));
    v = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, &v, 0, NULL)));
    EXPECT_EQ(v, 1u) << "SQL_ATTR_KEYSET_SIZE must not touch the rowset size";
    v = 0;
    SQLRETURN ret = SQLGetStmtAttr(hStmt, SQL_ATTR_KEYSET_SIZE, &v, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(v, 7u);

    // The ODBC 2 name of the rowset size still sets it, and leaves the keyset size alone
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ROWSET_SIZE, (SQLPOINTER)3, 0)));
    v = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, &v, 0, NULL)));
    EXPECT_EQ(v, 3u);
    v = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetStmtAttr(hStmt, SQL_ATTR_KEYSET_SIZE, &v, 0, NULL)));
    EXPECT_EQ(v, 7u);
}

// ===== SQL_ATTR_MAX_ROWS =====
class MaxRowsTest : public ScrollableCursorTest {
protected:
    static constexpr const char* QUERY = "SELECT ID FROM SCROLL_TEST ORDER BY ID";

    void SetMaxRows(SQLULEN rows) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtAttr(hStmt, SQL_ATTR_MAX_ROWS, (SQLPOINTER)rows, 0)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    int CountFetched() {
        int rows = 0;
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) ++rows;
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA) << "fetch after the end";
        return rows;
    }
};

TEST_F(MaxRowsTest, LimitsPlainFetch) {
    SetMaxRows(3);
    ExecDirect(QUERY);
    EXPECT_EQ(CountFetched(), 3);

    // It holds for the next execution, a larger limit changes nothing, 0 removes it
    SQLFreeStmt(hStmt, SQL_CLOSE);
    ExecDirect(QUERY);
    EXPECT_EQ(CountFetched(), 3);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SetMaxRows(NUM_ROWS + 5);
    ExecDirect(QUERY);
    EXPECT_EQ(CountFetched(), NUM_ROWS);
    SQLFreeStmt(hStmt, SQL_CLOSE);
    SetMaxRows(0);
    ExecDirect(QUERY);
    EXPECT_EQ(CountFetched(), NUM_ROWS);
}

// The limit counts the rows of the result set, not those of one rowset.
TEST_F(MaxRowsTest, LimitsRowsets) {
    for (bool scrollable : {false, true}) {
        SCOPED_TRACE(scrollable ? "static" : "forward-only");
        ReallocStmt();
        SQLINTEGER ids[4] = {};
        SQLUSMALLINT status[4] = {};
        SQLULEN fetched = 0;
        SetMaxRows(6);
        SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)4, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_STATUS_PTR, status, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0);
        SQLBindCol(hStmt, 1, SQL_C_SLONG, ids, 0, NULL);
        if (scrollable)
            OpenScrollableCursor(QUERY);
        else
            ExecDirect(QUERY);

        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0)));
        EXPECT_EQ(fetched, 4u);
        EXPECT_EQ(ids[3], 4);
        if (!scrollable)    // positioning inside the rowset does not count as fetching
            SQLSetPos(hStmt, 1, SQL_POSITION, SQL_LOCK_NO_CHANGE);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0)));
        EXPECT_EQ(fetched, 2u);
        EXPECT_EQ(ids[0], 5);
        EXPECT_EQ(ids[1], 6);
        EXPECT_EQ(status[1], SQL_ROW_SUCCESS);
        EXPECT_EQ(status[2], SQL_ROW_NOROW);
        EXPECT_EQ(status[3], SQL_ROW_NOROW);
        EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_NO_DATA);
        EXPECT_EQ(fetched, 0u);
    }
}

// A static cursor ends at the limit from either direction.
TEST_F(MaxRowsTest, LimitsStaticCursor) {
    SetMaxRows(4);
    OpenScrollableCursor(QUERY);
    SQLLEN count = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLRowCount(hStmt, &count)));
    EXPECT_EQ(count, 4);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_LAST, 0)));
    EXPECT_EQ(FetchID(), 4);
    EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_NO_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, -1)));
    EXPECT_EQ(FetchID(), 4);
    EXPECT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_ABSOLUTE, 5), SQL_NO_DATA);
}

// Catalog functions return a result set like any other.
TEST_F(MaxRowsTest, LimitsCatalogFunctions) {
    SetMaxRows(2);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetTypeInfo(hStmt, SQL_ALL_TYPES)));
    EXPECT_EQ(CountFetched(), 2);
}
