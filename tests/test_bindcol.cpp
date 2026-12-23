// tests/test_bindcol.cpp — Dynamic bind/unbind mid-fetch tests
// (Phase 6, ported from psqlodbc bindcol-test)
//
// Tests dynamic unbinding and rebinding of columns while fetching rows.
// Verifies that SQLBindCol(col, NULL) unbinds, SQLFreeStmt(SQL_UNBIND)
// unbinds all, and rebinding mid-fetch works correctly.

#include "test_helpers.h"
#include <cstring>

class BindColTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_BINDCOL",
            "ID INTEGER NOT NULL PRIMARY KEY, LABEL VARCHAR(30)");

        for (int i = 1; i <= 10; i++) {
            ReallocStmt();
            char sql[128];
            snprintf(sql, sizeof(sql),
                "INSERT INTO ODBC_TEST_BINDCOL (ID, LABEL) VALUES (%d, 'foo%d')",
                i, i);
            ExecDirect(sql);
        }
        Commit();
        ReallocStmt();
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
};

// --- Basic bind and fetch ---

TEST_F(BindColTest, BasicBindAndFetch) {
    SQLINTEGER id = 0;
    SQLLEN idInd = 0;
    SQLCHAR label[64] = {};
    SQLLEN labelInd = 0;

    SQLRETURN rc = SQLBindCol(hStmt, 1, SQL_C_LONG, &id, 0, &idInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    rc = SQLBindCol(hStmt, 2, SQL_C_CHAR, label, sizeof(label), &labelInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID, LABEL FROM ODBC_TEST_BINDCOL ORDER BY ID", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    int rowno = 0;
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
        rowno++;
        EXPECT_EQ(id, rowno);
        char expected[32];
        snprintf(expected, sizeof(expected), "foo%d", rowno);
        EXPECT_STREQ((char*)label, expected);
    }
    EXPECT_EQ(rowno, 10);
}

// --- Unbind column 2 mid-fetch, then rebind ---
// Mirrors the psqlodbc bindcol-test pattern:
//   rows 1-3: both columns bound
//   rows 4-5: column 2 unbound (NULL pointer)
//   rows 6-7: column 2 rebound
//   row 8: SQL_UNBIND all columns
//   rows 9-10: column 2 rebound

TEST_F(BindColTest, UnbindAndRebindMidFetch) {
    SQLINTEGER id = 0;
    SQLLEN idInd = 0;
    SQLCHAR label[64] = {};
    SQLLEN labelInd = 0;

    SQLRETURN rc = SQLBindCol(hStmt, 1, SQL_C_LONG, &id, 0, &idInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    rc = SQLBindCol(hStmt, 2, SQL_C_CHAR, label, sizeof(label), &labelInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID, LABEL FROM ODBC_TEST_BINDCOL ORDER BY ID", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    int rowno = 0;
    while (true) {
        rc = SQLFetch(hStmt);
        if (rc == SQL_NO_DATA) break;
        ASSERT_TRUE(SQL_SUCCEEDED(rc))
            << "Fetch failed at row " << (rowno + 1) << ": "
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        rowno++;

        if (rowno <= 3) {
            // Both bound — verify both
            EXPECT_EQ(id, rowno);
            char expected[32];
            snprintf(expected, sizeof(expected), "foo%d", rowno);
            EXPECT_STREQ((char*)label, expected) << "Row " << rowno;
        } else if (rowno == 4 || rowno == 5) {
            // Column 2 was unbound — id should still be correct,
            // but label should NOT have been updated
            EXPECT_EQ(id, rowno);
            // label still has the value from row 3 (not updated)
            EXPECT_STREQ((char*)label, "foo3");
        } else if (rowno == 6 || rowno == 7) {
            // Column 2 rebound — both should be correct
            EXPECT_EQ(id, rowno);
            char expected[32];
            snprintf(expected, sizeof(expected), "foo%d", rowno);
            EXPECT_STREQ((char*)label, expected);
        } else if (rowno == 8) {
            // All unbound — neither should be updated.
            // id still has value from row 7
            EXPECT_EQ(id, 7);
            EXPECT_STREQ((char*)label, "foo7");
        } else {
            // Column 2 rebound — label should be correct,
            // id still has value from row 7 (unbound)
            EXPECT_EQ(id, 7);  // still unbound
            char expected[32];
            snprintf(expected, sizeof(expected), "foo%d", rowno);
            EXPECT_STREQ((char*)label, expected);
        }

        // Unbind/rebind at the appropriate rows
        if (rowno == 3) {
            // Unbind column 2
            rc = SQLBindCol(hStmt, 2, SQL_C_CHAR, NULL, 0, NULL);
            ASSERT_TRUE(SQL_SUCCEEDED(rc)) << "Unbind col 2 failed";
        }
        if (rowno == 5) {
            // Rebind column 2
            rc = SQLBindCol(hStmt, 2, SQL_C_CHAR, label, sizeof(label), &labelInd);
            ASSERT_TRUE(SQL_SUCCEEDED(rc)) << "Rebind col 2 failed";
        }
        if (rowno == 7) {
            // Unbind all
            rc = SQLFreeStmt(hStmt, SQL_UNBIND);
            ASSERT_TRUE(SQL_SUCCEEDED(rc)) << "SQL_UNBIND failed";
        }
        if (rowno == 8) {
            // Rebind column 2 only (id stays unbound)
            rc = SQLBindCol(hStmt, 2, SQL_C_CHAR, label, sizeof(label), &labelInd);
            ASSERT_TRUE(SQL_SUCCEEDED(rc)) << "Rebind col 2 after UNBIND failed";
        }
    }
    EXPECT_EQ(rowno, 10);
}

// --- SQLFreeStmt(SQL_UNBIND) then SQLGetData still works ---

TEST_F(BindColTest, UnbindAllThenGetData) {
    SQLINTEGER id = 0;
    SQLLEN idInd = 0;
    SQLCHAR label[64] = {};
    SQLLEN labelInd = 0;

    SQLBindCol(hStmt, 1, SQL_C_LONG, &id, 0, &idInd);
    SQLBindCol(hStmt, 2, SQL_C_CHAR, label, sizeof(label), &labelInd);

    // Unbind all
    SQLRETURN rc = SQLFreeStmt(hStmt, SQL_UNBIND);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID, LABEL FROM ODBC_TEST_BINDCOL WHERE ID = 1", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    // id and label should not have been written to
    EXPECT_EQ(id, 0);
    EXPECT_STREQ((char*)label, "");

    // But SQLGetData should still work
    SQLINTEGER fetchedId = 0;
    SQLLEN fetchedInd = 0;
    rc = SQLGetData(hStmt, 1, SQL_C_SLONG, &fetchedId, 0, &fetchedInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    EXPECT_EQ(fetchedId, 1);

    SQLCHAR fetchedLabel[64] = {};
    rc = SQLGetData(hStmt, 2, SQL_C_CHAR, fetchedLabel, sizeof(fetchedLabel), &fetchedInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    EXPECT_STREQ((char*)fetchedLabel, "foo1");
}

// --- Bind before exec, then rebind to different type ---

TEST_F(BindColTest, RebindToDifferentType) {
    // Bind column 1 as integer
    SQLINTEGER id = 0;
    SQLLEN idInd = 0;
    SQLRETURN rc = SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &idInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_BINDCOL WHERE ID = 5", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    EXPECT_EQ(id, 5);

    // Close cursor, rebind same column as string
    SQLCloseCursor(hStmt);
    SQLCHAR strId[32] = {};
    SQLLEN strInd = 0;
    rc = SQLBindCol(hStmt, 1, SQL_C_CHAR, strId, sizeof(strId), &strInd);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID FROM ODBC_TEST_BINDCOL WHERE ID = 7", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    EXPECT_STREQ((char*)strId, "7");
}

// --- Bind extra column beyond result set width ---

TEST_F(BindColTest, BindBeyondResultSetWidth) {
    SQLINTEGER id = 0;
    SQLLEN idInd = 0;
    SQLCHAR extra[32] = "untouched";
    SQLLEN extraInd = 0;

    // Bind columns 1 and 3 (result set only has 2 columns)
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &idInd);
    SQLBindCol(hStmt, 3, SQL_C_CHAR, extra, sizeof(extra), &extraInd);

    SQLRETURN rc = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT ID, LABEL FROM ODBC_TEST_BINDCOL WHERE ID = 1", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));

    rc = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(rc));
    EXPECT_EQ(id, 1);
    // Extra column should not have been modified
    EXPECT_STREQ((char*)extra, "untouched");
}

#include "../IscDbc/ListParamTransaction.h"
#include <type_traits>

TEST(BindingListTest, SortedGrowthAndTransactionOwnership) {
    using namespace IscDbcLibrary;
    static_assert(!std::is_copy_constructible<ListParamTransaction>::value, "unique list");
    static_assert(!std::is_copy_assignable<ListParamTransaction>::value, "unique list");
    ListParamTransaction list(1);
    CNodeParamTransaction key;
    key.lengthNameTransaction = 1;
    for (char c = 'z'; c >= 'a'; --c) {
        key.nameTransaction[0] = c;
        key.setTpbBuffer(&c, 1);
        ASSERT_EQ(list.SearchAndInsert(&key), ~0);
        list[0] = key;
    }
    key.setTpbBuffer(nullptr, 0);
    ASSERT_EQ(list.GetCount(), 26);
    EXPECT_EQ(list.SearchAndInsert(&key), 0);
    int count = 0;
    for (auto* p = list.GetHeadPosition(); p; p = list.GetNext()) {
        ASSERT_EQ(p->tpbBuffer.size(), 1u);
        EXPECT_EQ(p->tpbBuffer[0], 'a' + count++);
    }
    EXPECT_EQ(count, 26);
    list.clear();
    list.clear();
    EXPECT_EQ(list.GetCount(), 0);
    EXPECT_EQ(list.GetHeadPosition(), nullptr);
    EXPECT_EQ(list.SearchAndInsert(&key), ~0);
}

TEST(BindingListTest, SparseAccessAndInvalidPositions) {
    using namespace IscDbcLibrary;
    ListParamTransaction rows(0);
    rows(50).lockTimeout = 10;
    rows(101).lockTimeout = 20;
    EXPECT_EQ(rows.GetCount(), 102);
    EXPECT_EQ(rows[49].lockTimeout, 0);
    EXPECT_EQ(rows[50].lockTimeout, 10);
    EXPECT_EQ(rows[101].lockTimeout, 20);
    EXPECT_THROW(rows(-1), std::out_of_range);
    EXPECT_THROW(rows(INT_MAX), std::out_of_range);
    EXPECT_THROW(rows[102], std::out_of_range);
    EXPECT_EQ(rows.GetHeadPosition(-1), nullptr);
    EXPECT_EQ(rows.GetCount(), 102);
    rows.removeAll();
    EXPECT_EQ(rows(0).lockTimeout, 0);
}

TEST_F(BindColTest, ReversedBindingsAcrossGrowthBoundaries) {
    std::string sql = "SELECT 1";
    for (int i = 2; i <= 105; ++i) sql += ", " + std::to_string(i);
    sql += " FROM RDB$DATABASE";
    ExecDirect(sql.c_str());
    SQLINTEGER values[105] = {};
    SQLLEN lengths[105] = {};
    for (int i = 104; i >= 0; --i)
        ASSERT_EQ(SQLBindCol(hStmt, i + 1, SQL_C_SLONG, &values[i], sizeof(values[i]), &lengths[i]), SQL_SUCCESS);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    for (int i = 0; i < 105; ++i) EXPECT_EQ(values[i], i + 1);
    ASSERT_EQ(SQLFreeStmt(hStmt, SQL_UNBIND), SQL_SUCCESS);
    ASSERT_EQ(SQLFreeStmt(hStmt, SQL_CLOSE), SQL_SUCCESS);
    ExecDirect(sql.c_str());
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER last = 0;
    SQLLEN len = 0;
    ASSERT_EQ(SQLGetData(hStmt, 105, SQL_C_SLONG, &last, sizeof(last), &len), SQL_SUCCESS);
    EXPECT_EQ(last, 105);
}

// Named transactions keep their own parameter buffers in the shared list, which
// starts with room for five entries. Declare enough of them to make it grow.
TEST_F(BindColTest, NamedTransactionsKeepTheirParameters) {
    ASSERT_EQ(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    TempTable table(this, "ODBC_TEST_NAMED_TX", "ID INTEGER");
    for (int i = 0; i < 12; ++i) {
        ReallocStmt();
        ExecDirect(("DECLARE TRANSACTION NAME ODBC_TX" + std::to_string(i) +
                    (i % 2 ? " READ ONLY" : " READ WRITE") + " WAIT SNAPSHOT").c_str());
    }
    for (int i = 0; i < 12; ++i) {
        SCOPED_TRACE(i);
        Rollback();
        ReallocStmt();
        ExecDirect(("SET TRANSACTION NAME ODBC_TX" + std::to_string(i)).c_str());
        ReallocStmt();
        SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_NAMED_TX VALUES (1)", SQL_NTS);
        EXPECT_EQ(SQL_SUCCEEDED(rc), i % 2 == 0) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    Rollback();
    ReallocStmt();
    ExecDirect("SET TRANSACTION READ WRITE WAIT SNAPSHOT");
}
