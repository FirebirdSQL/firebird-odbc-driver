// tests/test_savepoint.cpp — Statement-level savepoint isolation tests (M-1, Task 2.3)

#include "test_helpers.h"

class SavepointTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;

        // Disable auto-commit for savepoint testing
        SQLRETURN ret = SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT,
                                          (SQLPOINTER)SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
        ASSERT_TRUE(SQL_SUCCEEDED(ret));

        table_ = std::make_unique<TempTable>(this, "ODBC_TEST_SVP",
            "ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(30)");
    }

    void TearDown() override {
        table_.reset();
        OdbcConnectedTest::TearDown();
    }

    std::unique_ptr<TempTable> table_;
};

TEST_F(SavepointTest, RollbackToPreservesEarlierWork) {
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (1, 'before')");
    ReallocStmt();
    ExecDirect("SAVEPOINT ODBC_SP");
    ReallocStmt();
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (2, 'after')");
    ReallocStmt();
    ExecDirect("ROLLBACK TO SAVEPOINT ODBC_SP");
    ReallocStmt();
    ExecDirect("SELECT ID FROM ODBC_TEST_SVP");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER id = 0;
    SQLLEN length = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &id, sizeof(id), &length), SQL_SUCCESS);
    EXPECT_EQ(id, 1);
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
}

TEST_F(SavepointTest, RollbackWorkDiscardsAllChanges) {
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (1, 'before')");
    ReallocStmt();
    ExecDirect("ROLLBACK WORK");
    ReallocStmt();
    ExecDirect("SELECT ID FROM ODBC_TEST_SVP");
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
}

// Anything that is not a savepoint rollback must stay with the driver: if the
// engine ended the transaction, the connection would keep a stale handle.
TEST_F(SavepointTest, TransactionRollbackVariantsDiscardAllChanges) {
    for (const char* sql : {"ROLLBACK", "rollback work;", "ROLLBACK -- done",
                            "ROLLBACK WORK /* TO SAVEPOINT X */", "ROLLBACK RETAIN"}) {
        SCOPED_TRACE(sql);
        ReallocStmt();
        ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (1, 'before')");
        ReallocStmt();
        ExecDirect(sql);
        ReallocStmt();
        ExecDirect("SELECT ID FROM ODBC_TEST_SVP");
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
        ReallocStmt();
        Commit();
    }
}

TEST_F(SavepointTest, RollbackToSpellingsPreserveEarlierWork) {
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (1, 'before')");
    ReallocStmt();
    ExecDirect("SAVEPOINT ODBC_SP");
    for (const char* sql : {"ROLLBACK WORK TO SAVEPOINT ODBC_SP", "rollback\n\tto odbc_sp",
                            "ROLLBACK /* undo */ TO ODBC_SP", "ROLLBACK -- undo\nTO ODBC_SP",
                            "ROLLBACK WORK/**/TO/**/ODBC_SP", "ROLLBACK TO\"ODBC_SP\""}) {
        SCOPED_TRACE(sql);
        ReallocStmt();
        ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (2, 'after')");
        ReallocStmt();
        ExecDirect(sql);
        ReallocStmt();
        ExecDirect("SELECT ID FROM ODBC_TEST_SVP");
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLINTEGER id = 0;
        SQLLEN length = 0;
        ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &id, sizeof(id), &length), SQL_SUCCESS);
        EXPECT_EQ(id, 1);
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
    }
}

TEST_F(SavepointTest, RepeatedSavepointRollbackAndCommit) {
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (10, 'before')");
    for (int i = 0; i < 2; ++i) {
        ReallocStmt();
        ExecDirect("SAVEPOINT ODBC_SP");
        ReallocStmt();
        ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (20, 'after')");
        ReallocStmt();
        ExecDirect("ROLLBACK TO ODBC_SP");
        SQLLEN rows = -2;
        ASSERT_EQ(SQLRowCount(hStmt, &rows), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_GE(rows, -1);
        SQLCHAR state[6] = {}, message[256] = {};
        EXPECT_EQ(SQLGetDiagRec(SQL_HANDLE_STMT, hStmt, 1, state, nullptr, message,
                                sizeof(message), nullptr), SQL_NO_DATA);
    }
    ReallocStmt();
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (30, 'continued')");
    Commit();
    ReallocStmt();
    ExecDirect("INSERT INTO ODBC_TEST_SVP VALUES (40, 'discard')");
    Rollback();
    ReallocStmt();
    ExecDirect("SELECT ID FROM ODBC_TEST_SVP ORDER BY ID");
    for (int expected : {10, 30}) {
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLINTEGER id = 0;
        SQLLEN length = 0;
        ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &id, sizeof(id), &length), SQL_SUCCESS);
        EXPECT_EQ(id, expected);
    }
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
}

TEST_F(SavepointTest, FailedStatementDoesNotCorruptTransaction) {
    GTEST_SKIP() << "Requires Phase 4 (M-1 Task 2.3): savepoint isolation (not yet merged)";
    // Insert a valid row
    ExecDirect("INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (1, 'Good row')");

    // Attempt an insert that violates primary key — this should fail
    ReallocStmt();
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (1, 'Duplicate')", SQL_NTS);
    EXPECT_EQ(ret, SQL_ERROR) << "Expected PK violation to fail";

    // The key test: the first INSERT should still be intact
    // Without savepoints, Firebird could mark the transaction as doomed
    ReallocStmt();
    ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT VAL FROM ODBC_TEST_SVP WHERE ID = 1", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SELECT after failed INSERT should succeed (savepoint isolation): "
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLCHAR val[31] = {};
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_CHAR, val, sizeof(val), &ind);
    ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_STREQ((char*)val, "Good row");

    // Commit should also succeed
    Commit();
}

TEST_F(SavepointTest, MultipleFailuresDoNotCorruptTransaction) {
    GTEST_SKIP() << "Requires Phase 4 (M-1 Task 2.3): savepoint isolation (not yet merged)";
    ExecDirect("INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (10, 'First')");

    // Multiple failing statements
    for (int i = 0; i < 5; i++) {
        ReallocStmt();
        SQLRETURN ret = SQLExecDirect(hStmt,
            (SQLCHAR*)"INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (10, 'Dup')", SQL_NTS);
        EXPECT_EQ(ret, SQL_ERROR);
    }

    // Add another valid row
    ReallocStmt();
    ExecDirect("INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (11, 'Second')");

    // Both rows should be visible
    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_SVP WHERE ID IN (10, 11)");

    SQLINTEGER count = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &count, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    EXPECT_EQ(count, 2);

    Commit();
}

TEST_F(SavepointTest, RollbackAfterPartialSuccess) {
    GTEST_SKIP() << "Requires Phase 4 (M-1 Task 2.3): savepoint isolation (not yet merged)";
    // Insert then rollback — the insert should be gone
    ExecDirect("INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (20, 'To be rolled back')");
    Rollback();

    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_SVP WHERE ID = 20");

    SQLINTEGER count = -1;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &count, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    EXPECT_EQ(count, 0);
}

TEST_F(SavepointTest, SuccessfulStatementNotAffectedBySavepointOverhead) {
    GTEST_SKIP() << "Requires Phase 4 (M-1 Task 2.3): savepoint isolation (not yet merged)";
    // Simple check that the savepoint mechanism doesn't break normal DML
    for (int i = 100; i < 110; i++) {
        ReallocStmt();
        char sql[128];
        snprintf(sql, sizeof(sql),
            "INSERT INTO ODBC_TEST_SVP (ID, VAL) VALUES (%d, 'Row %d')", i, i);
        ExecDirect(sql);
    }
    Commit();

    ReallocStmt();
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_SVP WHERE ID >= 100 AND ID < 110");

    SQLINTEGER count = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &count, 0, &ind);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    EXPECT_EQ(count, 10);
}
