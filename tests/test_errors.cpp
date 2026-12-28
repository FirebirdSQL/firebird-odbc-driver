// tests/test_errors.cpp — Error handling tests (Phase 6, ported from psqlodbc errors-test)
//
// Tests error recovery, parse-time errors, errors with bound parameters,
// and that the connection remains usable after errors.

#include "test_helpers.h"

class ErrorsTest : public OdbcConnectedTest {};

TEST_F(ErrorsTest, PreservesLiteralPercentInServerDiagnostic) {
    SQLCHAR sql[] = "SELECT * FROM \"MISSING%%TABLE\"";
    ASSERT_EQ(SQLExecDirect(hStmt, sql, SQL_NTS), SQL_ERROR);
    const auto diagnostic = GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_NE(diagnostic.find("MISSING%%TABLE"), std::string::npos) << diagnostic;
}

// ===== Parse-time errors =====

TEST_F(ErrorsTest, SimpleParseError) {
    // A query referencing a non-existent column should fail with an error
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT doesnotexist FROM RDB$DATABASE", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    // Should have a proper SQLSTATE
    std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
    EXPECT_FALSE(sqlState.empty()) << "Expected an error SQLSTATE";
    // Firebird returns 42S22 (column not found) or 42000 (syntax error)
    EXPECT_TRUE(sqlState == "42S22" || sqlState == "42000" || sqlState == "HY000")
        << "Unexpected SQLSTATE: " << sqlState;
}

TEST_F(ErrorsTest, RecoverAfterParseError) {
    // Execute a bad query
    SQLExecDirect(hStmt, (SQLCHAR*)"SELECT doesnotexist FROM RDB$DATABASE", SQL_NTS);
    SQLFreeStmt(hStmt, SQL_CLOSE);

    // The statement handle should still be usable after the error
    ReallocStmt();
    ExecDirect("SELECT 1 FROM RDB$DATABASE");

    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 1);
}

// ===== Parse error with bound parameters =====

TEST_F(ErrorsTest, ParseErrorWithBoundParam) {
    // Bind a parameter first
    char param1[20] = "foo";
    SQLLEN cbParam1 = SQL_NTS;
    SQLRETURN ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_CHAR, 20, 0, param1, 0, &cbParam1);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    // Execute a query referencing a non-existent column with the bound param
    ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT doesnotexist FROM RDB$DATABASE WHERE 1 = ?", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    // Should have a diagnostic record
    std::string error = GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_NE(error, "(no error info)") << "Expected an error message";
}

TEST_F(ErrorsTest, RecoverAfterParamError) {
    // Bind + fail
    char param1[20] = "foo";
    SQLLEN cbParam1 = SQL_NTS;
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
        SQL_C_CHAR, SQL_CHAR, 20, 0, param1, 0, &cbParam1);
    SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT doesnotexist FROM RDB$DATABASE WHERE 1 = ?", SQL_NTS);
    SQLFreeStmt(hStmt, SQL_CLOSE);

    // Should still work after error recovery
    ReallocStmt();
    ExecDirect("SELECT 42 FROM RDB$DATABASE");

    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 42);
}

// ===== Syntax error with SQLPrepare/SQLExecute =====

TEST_F(ErrorsTest, PrepareErrorWithBoundParam) {
    // SQLPrepare with a bad query
    SQLRETURN ret = SQLPrepare(hStmt,
        (SQLCHAR*)"SELECT doesnotexist FROM RDB$DATABASE WHERE 1 = ?", SQL_NTS);

    // Firebird may accept the prepare and fail at execute time
    if (SQL_SUCCEEDED(ret)) {
        // Bind param
        char param1[20] = "foo";
        SQLLEN cbParam1 = SQL_NTS;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT,
            SQL_C_CHAR, SQL_CHAR, 20, 0, param1, 0, &cbParam1);

        // Execute should fail
        ret = SQLExecute(hStmt);
        EXPECT_FALSE(SQL_SUCCEEDED(ret));
    }
    // Either way, the error should produce a diagnostic
    std::string error = GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_NE(error, "(no error info)");
}

// ===== Table not found =====

TEST_F(ErrorsTest, TableNotFound) {
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT * FROM NONEXISTENT_TABLE_XYZ_12345", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
    // Firebird should return 42S02 (table not found) or 42000
    EXPECT_TRUE(sqlState == "42S02" || sqlState == "42000" || sqlState == "HY000")
        << "Unexpected SQLSTATE for table not found: " << sqlState;
}

// ===== Constraint violation =====

TEST_F(ErrorsTest, UniqueConstraintViolation) {
    TempTable table(this, "ODBC_TEST_ERR_UNIQ",
        "ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(50)");

    ExecDirect("INSERT INTO ODBC_TEST_ERR_UNIQ VALUES (1, 'first')");
    Commit();
    ReallocStmt();

    // Try to insert a duplicate primary key
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_ERR_UNIQ VALUES (1, 'duplicate')", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(sqlState, "23000")
        << "Expected 23000 for unique constraint violation, got: " << sqlState;
}

// ===== Multiple errors in sequence =====

TEST_F(ErrorsTest, MultipleSequentialErrors) {
    // First error
    SQLExecDirect(hStmt, (SQLCHAR*)"SELECT bad1 FROM RDB$DATABASE", SQL_NTS);
    std::string err1 = GetSqlState(SQL_HANDLE_STMT, hStmt);
    EXPECT_FALSE(err1.empty());

    SQLFreeStmt(hStmt, SQL_CLOSE);
    ReallocStmt();

    // Second error (different)
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO nonexistent_table VALUES (1)", SQL_NTS);
    std::string err2 = GetSqlState(SQL_HANDLE_STMT, hStmt);
    EXPECT_FALSE(err2.empty());

    SQLFreeStmt(hStmt, SQL_CLOSE);
    ReallocStmt();

    // Should still work after multiple errors
    ExecDirect("SELECT 99 FROM RDB$DATABASE");
    SQLINTEGER val = 0;
    SQLLEN ind = 0;
    SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
    SQLRETURN ret = SQLFetch(hStmt);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(val, 99);
}

// ===== Error message content =====

TEST_F(ErrorsTest, ErrorMessageContainsMeaningfulText) {
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT * FROM THIS_TABLE_DOES_NOT_EXIST_ABC", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    std::string error = GetOdbcError(SQL_HANDLE_STMT, hStmt);
    // The error message should reference the table name
    EXPECT_NE(error.find("THIS_TABLE_DOES_NOT_EXIST_ABC"), std::string::npos)
        << "Error message should mention the missing table: " << error;
}

// ===== Not null constraint =====

TEST_F(ErrorsTest, NotNullConstraintViolation) {
    TempTable table(this, "ODBC_TEST_ERR_NOTNULL",
        "ID INTEGER NOT NULL, VAL VARCHAR(50)");

    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_ERR_NOTNULL (VAL) VALUES ('test')", SQL_NTS);
    EXPECT_FALSE(SQL_SUCCEEDED(ret));

    std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
    // Firebird returns 23000 for NOT NULL violations
    EXPECT_TRUE(sqlState == "23000" || sqlState == "42000" || sqlState == "HY000")
        << "Unexpected SQLSTATE: " << sqlState;
}

// ===== Division by zero =====

TEST_F(ErrorsTest, DivisionByZero) {
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT 1/0 FROM RDB$DATABASE", SQL_NTS);

    if (SQL_SUCCEEDED(ret)) {
        // Some drivers return the error on fetch
        SQLINTEGER val = 0;
        SQLLEN ind = 0;
        SQLBindCol(hStmt, 1, SQL_C_SLONG, &val, 0, &ind);
        ret = SQLFetch(hStmt);
    }

    // Either execute or fetch should have failed
    if (!SQL_SUCCEEDED(ret)) {
        std::string sqlState = GetSqlState(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(sqlState, "22012");
    }
}

// ===== OC-2: SQL_DIAG_ROW_COUNT tests =====

class DiagRowCountTest : public OdbcConnectedTest {};

TEST_F(DiagRowCountTest, RowCountAfterInsert) {
    TempTable table(this, "ODBC_TEST_DIAGRC",
        "ID INTEGER NOT NULL PRIMARY KEY, NAME VARCHAR(50)");
    ReallocStmt();

    // Insert a row
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (1, 'Alice')", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "INSERT failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Check SQL_DIAG_ROW_COUNT via SQLGetDiagField
    SQLLEN rowCount = -1;
    ret = SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0,
        SQL_DIAG_ROW_COUNT, &rowCount, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "SQLGetDiagField(SQL_DIAG_ROW_COUNT) failed";
    EXPECT_EQ(rowCount, 1) << "Expected 1 row affected by INSERT";
}

TEST_F(DiagRowCountTest, RowCountAfterUpdate) {
    TempTable table(this, "ODBC_TEST_DIAGRC",
        "ID INTEGER NOT NULL PRIMARY KEY, NAME VARCHAR(50)");
    ReallocStmt();

    // Insert two rows
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (1, 'Alice')", SQL_NTS);
    ReallocStmt();
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (2, 'Bob')", SQL_NTS);
    ReallocStmt();
    Commit();

    // Update both rows
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"UPDATE ODBC_TEST_DIAGRC SET NAME = 'Updated'", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "UPDATE failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLLEN rowCount = -1;
    ret = SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0,
        SQL_DIAG_ROW_COUNT, &rowCount, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(rowCount, 2) << "Expected 2 rows affected by UPDATE";
}

TEST_F(DiagRowCountTest, RowCountAfterDelete) {
    TempTable table(this, "ODBC_TEST_DIAGRC",
        "ID INTEGER NOT NULL PRIMARY KEY");
    ReallocStmt();

    // Insert 3 rows
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (1)", SQL_NTS);
    ReallocStmt();
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (2)", SQL_NTS);
    ReallocStmt();
    SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (3)", SQL_NTS);
    ReallocStmt();
    Commit();

    // Delete all
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"DELETE FROM ODBC_TEST_DIAGRC", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret))
        << "DELETE failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    SQLLEN rowCount = -1;
    ret = SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0,
        SQL_DIAG_ROW_COUNT, &rowCount, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    EXPECT_EQ(rowCount, 3) << "Expected 3 rows affected by DELETE";
}

TEST_F(DiagRowCountTest, RowCountAfterSelectIsMinusOne) {
    // SELECT should set SQL_DIAG_ROW_COUNT to -1 (spec says undefined for SELECTs,
    // but -1 is the conventional value used by drivers to indicate "not applicable")
    SQLRETURN ret = SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));

    SQLLEN rowCount = 0;
    ret = SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0,
        SQL_DIAG_ROW_COUNT, &rowCount, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    // For SELECTs, row count is driver-defined; we set it to -1
    EXPECT_EQ(rowCount, -1) << "Expected -1 for SELECT statement";
}

// SQL_DIAG_ROW_COUNT of the last execution, and what SQLRowCount says
class DiagRowCountCallsTest : public OdbcConnectedTest {
protected:
    static constexpr SQLLEN UNSET = (SQLLEN)0x7777777777777777ULL;

    SQLLEN Diag(SQLSMALLINT field = SQL_DIAG_ROW_COUNT) {
        SQLLEN value = UNSET;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0, field, &value, 0, NULL)));
        return value;
    }
    SQLLEN RowCount() {
        SQLLEN value = UNSET;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLRowCount(hStmt, &value))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        return value;
    }
    SQLRETURN Exec(const char* sql) {
        ReallocStmt();
        return SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS);
    }
};

TEST_F(DiagRowCountCallsTest, NoRowsAndFailure) {
    TempTable table(this, "ODBC_TEST_DIAGRC", "ID INTEGER NOT NULL PRIMARY KEY");
    ASSERT_TRUE(SQL_SUCCEEDED(Exec("INSERT INTO ODBC_TEST_DIAGRC VALUES (1)")));
    EXPECT_EQ(Diag(), 1);
    // The same statement again, without a new handle: the count must not stay
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (1)", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(Diag(), 0);
    EXPECT_EQ(Exec("DELETE FROM ODBC_TEST_DIAGRC WHERE ID = 99"), SQL_NO_DATA);
    EXPECT_EQ(Diag(), 0);
}

TEST_F(DiagRowCountCallsTest, ParameterArray) {
    TempTable table(this, "ODBC_TEST_DIAGRC", "ID INTEGER NOT NULL PRIMARY KEY");
    ReallocStmt();
    SQLINTEGER ids[4] = {1, 2, 3, 2};
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)3, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Diag(), 3);
    EXPECT_EQ(RowCount(), 3);
}

// The sets that ran before the driver asked for data count, too
TEST_F(DiagRowCountCallsTest, ParameterArrayWithDataAtExecution) {
    TempTable table(this, "ODBC_TEST_DIAGRC", "A VARCHAR(20)");
    ReallocStmt();
    char a[4][8] = {"a0", "a1", "a2", "a3"};
    SQLLEN ind[4] = {SQL_NTS, SQL_NTS, SQL_DATA_AT_EXEC, SQL_NTS};
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)4, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_DIAGRC VALUES (?)", SQL_NTS)));
    SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, a, sizeof(a[0]), ind);
    ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, (SQLPOINTER)"sent", 4)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Diag(), 4);
    EXPECT_EQ(RowCount(), 4);
}

// The count of a procedure with output values is not known: -1, not -1 per set
TEST_F(DiagRowCountCallsTest, Procedures) {
    TempTable table(this, "ODBC_TEST_DIAGRC", "ID INTEGER");
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_DIAGRC_P");
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_DIAGRC_Q");
    Commit();
    ExecDirect("CREATE PROCEDURE ODBC_TEST_DIAGRC_P (I INTEGER) AS BEGIN INSERT INTO ODBC_TEST_DIAGRC VALUES (:I); END");
    ExecDirect("CREATE PROCEDURE ODBC_TEST_DIAGRC_Q (I INTEGER) RETURNS (O INTEGER) AS BEGIN O = I; END");
    Commit();

    for (const char* sql : {"EXECUTE PROCEDURE ODBC_TEST_DIAGRC_P(?)", "EXECUTE PROCEDURE ODBC_TEST_DIAGRC_Q(?)"}) {
        for (SQLULEN size : {(SQLULEN)1, (SQLULEN)3}) {
            SCOPED_TRACE(std::string(sql) + " with sets: " + std::to_string(size));
            SQLINTEGER ids[3] = {1, 2, 3};
            ReallocStmt();
            SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)size, 0);
            ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS)));
            SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL);
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            SQLLEN diag = Diag();
            EXPECT_EQ(diag, RowCount());
            if (strstr(sql, "_Q")) {
                EXPECT_EQ(diag, -1);
            }
        }
    }
    ReallocStmt();
    Commit();
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_DIAGRC_P");
    ExecIgnoreError("DROP PROCEDURE ODBC_TEST_DIAGRC_Q");
    Commit();
}

TEST_F(DiagRowCountCallsTest, BulkInsert) {
    TempTable table(this, "ODBC_TEST_DIAGRC", "ID INTEGER NOT NULL PRIMARY KEY");
    ReallocStmt();
    SQLINTEGER ids[3] = {1, 2, 3};
    SQLLEN ind[3] = {0, 0, 0};
    SQLSetStmtAttr(hStmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER)3, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT ID FROM ODBC_TEST_DIAGRC", SQL_NTS)));
    SQLBindCol(hStmt, 1, SQL_C_SLONG, ids, 0, ind);
    ASSERT_EQ(SQLFetchScroll(hStmt, SQL_FETCH_NEXT, 0), SQL_NO_DATA);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBulkOperations(hStmt, SQL_ADD))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(Diag(), 3);

    // The third row is there already: all are taken back
    ids[0] = 4; ids[1] = 5; ids[2] = 1;
    EXPECT_EQ(SQLBulkOperations(hStmt, SQL_ADD), SQL_ERROR);
    EXPECT_EQ(Diag(), 0);
}

// SQL_DIAG_CURSOR_ROW_COUNT is an SQLLEN field as well
TEST_F(DiagRowCountCallsTest, CursorRowCountFillsTheWholeField) {
    ReallocStmt();
    SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)SQL_CURSOR_STATIC, 0);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt,
        (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE UNION ALL SELECT 2 FROM RDB$DATABASE", SQL_NTS)));
    EXPECT_EQ(Diag(SQL_DIAG_CURSOR_ROW_COUNT), 2);
}

// ===== OC-5: returnStringInfo truncation reports full length =====

class TruncationIndicatorTest : public OdbcConnectedTest {};

TEST_F(TruncationIndicatorTest, GetConnectAttrTruncationReportsFullLength) {
    // SQL_ATTR_CURRENT_CATALOG returns the database path, which is typically long
    // First, get the full length
    SQLINTEGER fullLen = 0;
    char fullBuf[1024] = {};
    SQLRETURN ret = SQLGetConnectAttr(hDbc, SQL_ATTR_CURRENT_CATALOG,
        fullBuf, sizeof(fullBuf), &fullLen);

    if (!SQL_SUCCEEDED(ret)) {
        GTEST_SKIP() << "SQL_ATTR_CURRENT_CATALOG not available";
    }

    // Skip if the catalog name is too short to trigger truncation
    if (fullLen <= 5) {
        GTEST_SKIP() << "Catalog name too short for truncation test (len=" << fullLen << ")";
    }

    // Now try with a small buffer that will trigger truncation
    char smallBuf[6] = {};  // Very small buffer
    SQLINTEGER reportedLen = 0;
    ret = SQLGetConnectAttr(hDbc, SQL_ATTR_CURRENT_CATALOG,
        smallBuf, sizeof(smallBuf), &reportedLen);

    // Should return SQL_SUCCESS_WITH_INFO (truncation)
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO)
        << "Expected SQL_SUCCESS_WITH_INFO for truncated result";

#ifdef _WIN32
    // The driver manager calls SQLGetConnectAttrW, and returns its length in bytes
    if (reportedLen == fullLen * (SQLINTEGER)sizeof(SQLWCHAR))
        reportedLen = fullLen;
#endif

    // The reported length should be the FULL string length, not the truncated length
    EXPECT_EQ(reportedLen, fullLen)
        << "Truncated call should report full length (" << fullLen
        << "), not truncated length";
}

TEST_F(TruncationIndicatorTest, GetInfoStringTruncationReportsFullLength) {
#ifdef _WIN32
    GTEST_SKIP() << "The driver manager of Windows calls SQLGetInfoW, and returns its length in bytes";
#endif
    // Use SQL_DBMS_NAME which is always available
    char fullBuf[256] = {};
    SQLSMALLINT fullLen = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_DBMS_NAME,
        fullBuf, sizeof(fullBuf), &fullLen);
    ASSERT_TRUE(SQL_SUCCEEDED(ret));
    ASSERT_GT(fullLen, 0) << "DBMS name should have nonzero length";

    // Now try with a buffer too small (2 bytes: 1 char + null terminator)
    char smallBuf[2] = {};
    SQLSMALLINT reportedLen = 0;
    ret = SQLGetInfo(hDbc, SQL_DBMS_NAME,
        smallBuf, sizeof(smallBuf), &reportedLen);

    // Should return SQL_SUCCESS_WITH_INFO
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);

    // The reported length should be the FULL string length
    EXPECT_EQ(reportedLen, fullLen)
        << "Truncated SQLGetInfo should report full length (" << fullLen
        << "), not truncated length (" << reportedLen << ")";
}

TEST_F(TruncationIndicatorTest, GetInfoZeroBufferReportsFullLength) {
    // Call with NULL buffer and 0 length — should report length without copying
    SQLSMALLINT fullLen = 0;
    SQLRETURN ret = SQLGetInfo(hDbc, SQL_DBMS_NAME,
        NULL, 0, &fullLen);

    // Should return SQL_SUCCESS_WITH_INFO (data available but not copied)
    EXPECT_TRUE(ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO);
    EXPECT_GT(fullLen, 0) << "Should report the full string length even with NULL buffer";
}

// ===== Findings of odbc-crusher (#391) =====

class ConformanceTest : public OdbcConnectedTest {
protected:
    std::string StateOf(const char* sql) {
        ReallocStmt();
        EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS), SQL_ERROR) << sql;
        return GetSqlState(SQL_HANDLE_STMT, hStmt);
    }

    // Code and name of the executed statement
    std::string DynamicFunction() {
        SQLINTEGER code = -99;
        SQLCHAR name[40] = "?";
        SQLSMALLINT length = -1;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0, SQL_DIAG_DYNAMIC_FUNCTION_CODE, &code, 0, NULL)));
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0, SQL_DIAG_DYNAMIC_FUNCTION, name, sizeof(name), &length)));
        EXPECT_EQ(length, (SQLSMALLINT)strlen((char*)name));
        return std::to_string(code) + " " + (char*)name;
    }

    std::string Executed(const char* sql) {
        ReallocStmt();
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS)))
            << sql << ": " << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        return DynamicFunction();
    }
};

TEST_F(ConformanceTest, StateOfSyntaxErrors) {
    EXPECT_EQ(StateOf("SELEC 1 FROM RDB$DATABASE"), "42000");
    EXPECT_EQ(StateOf("SELECT FROM WHERE"), "42000");
    EXPECT_EQ(StateOf("SELECT 1 FROM RDB$DATABASE WHERE"), "42000");
    EXPECT_EQ(StateOf("SELECT NO_SUCH_COLUMN FROM RDB$DATABASE"), "42S22");
    EXPECT_EQ(StateOf("UPDATE RDB$DATABASE SET NO_SUCH_COLUMN = 1"), "42S22");
    EXPECT_EQ(StateOf("SELECT 1 FROM NO_SUCH_TABLE"), "42S02");
}

// The server knows the SQLSTATE of its errors
TEST_F(ConformanceTest, StateOfServerErrors) {
    for (const char* sql : {"DROP VIEW ODBC_STATE_V", "DROP TABLE ODBC_STATE_C", "DROP TABLE ODBC_STATE", "DROP EXCEPTION ODBC_STATE_E"}) ExecIgnoreError(sql);
    for (const char* sql : {"CREATE TABLE ODBC_STATE (ID INTEGER NOT NULL PRIMARY KEY, S VARCHAR(3), K INTEGER CHECK (K > 0))",
                            "CREATE TABLE ODBC_STATE_C (ID INTEGER REFERENCES ODBC_STATE (ID))",
                            "CREATE VIEW ODBC_STATE_V AS SELECT 1 X FROM RDB$DATABASE", "CREATE INDEX ODBC_STATE_I ON ODBC_STATE (K)",
                            "INSERT INTO ODBC_STATE VALUES (1, 'a', 1)", "CREATE EXCEPTION ODBC_STATE_E 'Mine'"}) {
        ReallocStmt();
        ExecDirect(sql);
    }
    const struct { const char *state, *sql; } errors[] = {
        // Data
        {"22012", "SELECT 1 / 0 FROM RDB$DATABASE"},
        {"22018", "SELECT CAST('2020-13-45' AS DATE) FROM RDB$DATABASE"},
        {"22018", "SELECT CAST('abc' AS INTEGER) FROM RDB$DATABASE"},
        {"22003", "SELECT CAST(99999999999 AS INTEGER) FROM RDB$DATABASE"},
        {"22008", "SELECT DATEADD(10000 YEAR TO CURRENT_DATE) FROM RDB$DATABASE"},
        {"22001", "INSERT INTO ODBC_STATE (ID, S) VALUES (2, 'abcdef')"},
        {"22011", "SELECT SUBSTRING('abc' FROM 1 FOR -1) FROM RDB$DATABASE"},
        {"22025", "SELECT 1 FROM RDB$DATABASE WHERE 'a' LIKE 'a!' ESCAPE '!'"},
        {"21000", "SELECT (SELECT RDB$RELATION_ID FROM RDB$RELATIONS) FROM RDB$DATABASE"},
        {"21S01", "INSERT INTO ODBC_STATE (ID, S) VALUES (1)"},
        // Constraints
        {"23000", "INSERT INTO ODBC_STATE (ID) VALUES (1)"},
        {"23000", "INSERT INTO ODBC_STATE_C VALUES (77)"},
        {"23000", "INSERT INTO ODBC_STATE (ID, K) VALUES (3, -1)"},
        {"23000", "INSERT INTO ODBC_STATE (ID) VALUES (NULL)"},
        // Tables, columns and indexes
        {"42S01", "CREATE TABLE ODBC_STATE (ID INTEGER)"},
        {"42S01", "CREATE VIEW ODBC_STATE_V AS SELECT 1 X FROM RDB$DATABASE"},
        {"42S02", "INSERT INTO NO_SUCH_TABLE VALUES (1)"},
        {"42S02", "DROP TABLE NO_SUCH_TABLE"},
        {"42S11", "CREATE INDEX ODBC_STATE_I ON ODBC_STATE (K)"},
        {"42S12", "DROP INDEX NO_SUCH_INDEX"},
        {"42S21", "ALTER TABLE ODBC_STATE ADD S INTEGER"},
        {"42S22", "ALTER TABLE ODBC_STATE DROP NO_SUCH_COLUMN"},
        // Others that are wrong in a statement. The second and third were "table not found"
        {"42000", "SELECT NO_SUCH_FUNCTION(1) FROM RDB$DATABASE"},
        {"42000", "EXECUTE PROCEDURE NO_SUCH_PROCEDURE"},
        {"42000", "SELECT ID FROM ODBC_STATE, ODBC_STATE_C"},
        {"42000", "SELECT S, COUNT(*) FROM ODBC_STATE"},
        // An exception of the program
        {"HY000", "EXECUTE BLOCK AS BEGIN EXCEPTION ODBC_STATE_E; END"},
    };
    for (const auto& error : errors) {
        ReallocStmt();
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)error.sql, SQL_NTS);
        SQLSMALLINT columns = 0;
        if (SQL_SUCCEEDED(ret)) SQLNumResultCols(hStmt, &columns);
        while (columns && SQL_SUCCEEDED(ret)) ret = SQLFetch(hStmt);    // some errors come with the row
        EXPECT_EQ(ret, SQL_ERROR) << error.sql;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), error.state) << error.sql << "\n" << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    ReallocStmt();
    for (const char* sql : {"DROP VIEW ODBC_STATE_V", "DROP TABLE ODBC_STATE_C", "DROP TABLE ODBC_STATE", "DROP EXCEPTION ODBC_STATE_E"}) ExecIgnoreError(sql);
}

// Firebird gives it 28000, which in ODBC is a wrong name or password
TEST_F(ConformanceTest, StateWithoutPrivilege) {
    TempTable table(this, "ODBC_TEST_PRIVILEGE", "ID INTEGER");
    ReallocStmt();
    if (IsOverNetwork(hDbc)) GTEST_SKIP() << "needs a user without rights, which the embedded engine accepts";
    const std::string connection = GetConnectionString() + ";UID=ODBC_NOBODY;";
    SQLHDBC other = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &other), SQL_SUCCESS);
    if (SQL_SUCCEEDED(SQLDriverConnect(other, NULL, (SQLCHAR*)connection.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT))) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, other, &stmt);
        EXPECT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT ID FROM ODBC_TEST_PRIVILEGE", SQL_NTS), SQL_ERROR);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "42000") << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        SQLDisconnect(other);
    } else ADD_FAILURE() << GetOdbcError(SQL_HANDLE_DBC, other);
    SQLFreeHandle(SQL_HANDLE_DBC, other);
}

// Programs and pools throw a connection with 08S01 away
TEST_F(ConformanceTest, StateOfAKilledConnection) {
    SQLHDBC other = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &other), SQL_SUCCESS);
    const std::string connection = GetConnectionString();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(other, NULL, (SQLCHAR*)connection.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT)))
        << GetOdbcError(SQL_HANDLE_DBC, other);
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, other, &stmt), SQL_SUCCESS);
    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT CURRENT_CONNECTION FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLFetch(stmt), SQL_SUCCESS);
    char id[20] = "";
    ASSERT_EQ(SQLGetData(stmt, 1, SQL_C_CHAR, id, sizeof(id), NULL), SQL_SUCCESS);
    SQLFreeStmt(stmt, SQL_CLOSE);

    ExecDirect((std::string("DELETE FROM MON$ATTACHMENTS WHERE MON$ATTACHMENT_ID = ") + id).c_str());
    Commit();
    EXPECT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "08S01") << GetOdbcError(SQL_HANDLE_STMT, stmt);
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    SQLDisconnect(other);
    SQLFreeHandle(SQL_HANDLE_DBC, other);
}

TEST_F(ConformanceTest, CloseCursorNeedsACursor) {
    EXPECT_EQ(SQLCloseCursor(hStmt), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "24000");
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    EXPECT_EQ(SQLCloseCursor(hStmt), SQL_SUCCESS);
    EXPECT_EQ(SQLCloseCursor(hStmt), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "24000");
    EXPECT_EQ(SQLFreeStmt(hStmt, SQL_CLOSE), SQL_SUCCESS);

    // Also after the last row, and for the result of a catalog function
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    while (SQL_SUCCEEDED(SQLFetch(hStmt))) {}
    EXPECT_EQ(SQLCloseCursor(hStmt), SQL_SUCCESS);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetTypeInfo(hStmt, SQL_ALL_TYPES)));
    EXPECT_EQ(SQLCloseCursor(hStmt), SQL_SUCCESS);
}

TEST_F(ConformanceTest, DynamicFunctionOfTheStatement) {
    for (const char* sql : {"DROP VIEW ODBC_TEST_DF_V", "DROP PROCEDURE ODBC_TEST_DF_P", "DROP TABLE ODBC_TEST_DF"}) {
        ExecIgnoreError(sql);
        ReallocStmt();
    }
    EXPECT_EQ(Executed("CREATE TABLE ODBC_TEST_DF (V INTEGER)"), "77 CREATE TABLE");
    EXPECT_EQ(Executed("CREATE INDEX ODBC_TEST_DF_I ON ODBC_TEST_DF (V)"), "-1 CREATE INDEX");
    EXPECT_EQ(Executed("CREATE VIEW ODBC_TEST_DF_V AS SELECT V FROM ODBC_TEST_DF"), "84 CREATE VIEW");
    EXPECT_EQ(Executed("CREATE PROCEDURE ODBC_TEST_DF_P RETURNS (R INTEGER) AS BEGIN R = 1; END"), "0 ");
    Commit();
    EXPECT_EQ(Executed("INSERT INTO ODBC_TEST_DF VALUES (1)"), "50 INSERT");
    EXPECT_EQ(Executed("INSERT INTO ODBC_TEST_DF VALUES (2) RETURNING V"), "50 INSERT");
    EXPECT_EQ(Executed("/* a */ -- b\n update ODBC_TEST_DF SET V = 3"), "82 UPDATE WHERE");
    EXPECT_EQ(Executed("DELETE FROM ODBC_TEST_DF"), "19 DELETE WHERE");
    EXPECT_EQ(Executed("SELECT V FROM ODBC_TEST_DF"), "85 SELECT CURSOR");
    EXPECT_EQ(Executed("WITH A AS (SELECT V FROM ODBC_TEST_DF) SELECT * FROM A"), "85 SELECT CURSOR");
    EXPECT_EQ(Executed("EXECUTE PROCEDURE ODBC_TEST_DF_P"), "7 CALL");
    EXPECT_EQ(Executed("{call ODBC_TEST_DF_P}"), "7 CALL");
    ReallocStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"SELECT V FROM ODBC_TEST_DF", SQL_NTS)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt)));
    EXPECT_EQ(DynamicFunction(), "85 SELECT CURSOR");
    ReallocStmt();
    Commit();
    EXPECT_EQ(Executed("ALTER TABLE ODBC_TEST_DF ADD W INTEGER"), "4 ALTER TABLE");
    EXPECT_EQ(Executed("DROP VIEW ODBC_TEST_DF_V"), "36 DROP VIEW");
    EXPECT_EQ(Executed("DROP PROCEDURE ODBC_TEST_DF_P"), "0 ");
    EXPECT_EQ(Executed("DROP TABLE ODBC_TEST_DF"), "32 DROP TABLE");
}

TEST_F(ConformanceTest, DynamicFunctionInAShortBuffer) {
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
    SQLCHAR name[7] = {};
    SQLSMALLINT length = 0;
    EXPECT_EQ(SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0, SQL_DIAG_DYNAMIC_FUNCTION, name, sizeof(name), &length),
              SQL_SUCCESS_WITH_INFO);
    EXPECT_STREQ((char*)name, "SELECT");
#ifdef _WIN32
    EXPECT_EQ(length, 26);  // the driver manager calls SQLGetDiagFieldW, and returns its length in bytes
#else
    EXPECT_EQ(length, 13);
#endif
}
