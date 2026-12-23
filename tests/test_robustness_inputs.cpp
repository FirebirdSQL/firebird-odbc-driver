// tests/test_robustness_inputs.cpp — Unusual values fetched through ODBC
//
// The ODBC functions convert rows themselves; the IscDbc counterparts are
// covered by test_iscdbc_unit.cpp.
//
// Covers long non-numeric VARCHAR values read as TIMESTAMP (must not crash)
// and space-padding of consecutive CHAR columns read as SQL_C_CHAR.

#include "test_helpers.h"
#include <string>

class RobustnessInputsTest : public OdbcConnectedTest {};

TEST_F(RobustnessInputsTest, LongNonNumericVarcharReadAsTimestampNoCrash) {
    TempTable table(this, "ODBC_TEST_LONG_VARCHAR",
        "ID INTEGER NOT NULL PRIMARY KEY, TXT VARCHAR(1000)");

    std::string longText(400, 'x');
    std::string insertSql = "INSERT INTO ODBC_TEST_LONG_VARCHAR VALUES (1, '" + longText + "')";
    ExecDirect(insertSql.c_str());
    Commit();
    ReallocStmt();

    ExecDirect("SELECT TXT FROM ODBC_TEST_LONG_VARCHAR WHERE ID = 1");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    SQL_TIMESTAMP_STRUCT ts = {};
    SQLLEN ind = 0;
    SQLRETURN ret = SQLGetData(hStmt, 1, SQL_C_TYPE_TIMESTAMP, &ts, sizeof(ts), &ind);
    // Conversion may succeed or fail, but must return without crashing.
    (void)ret;
    SUCCEED();
}

TEST_F(RobustnessInputsTest, ConsecutiveCharColumnsAreSpacePadded) {
    TempTable table(this, "ODBC_TEST_CHAR_PADDING",
        "C1 CHAR(5) NOT NULL, C2 CHAR(5) NOT NULL, C3 CHAR(5) NOT NULL");

    ExecDirect("INSERT INTO ODBC_TEST_CHAR_PADDING (C1, C2, C3) VALUES ('ab', 'cd', 'ef')");
    Commit();
    ReallocStmt();

    ExecDirect("SELECT C1, C2, C3 FROM ODBC_TEST_CHAR_PADDING");
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));

    const char* expected[] = {"ab   ", "cd   ", "ef   "};
    for (int col = 1; col <= 3; ++col) {
        SQLCHAR buf[16] = {};
        SQLLEN ind = 0;
        SQLRETURN ret = SQLGetData(hStmt, col, SQL_C_CHAR, buf, sizeof(buf), &ind);
        ASSERT_TRUE(SQL_SUCCEEDED(ret))
            << "GetData failed for column " << col << ": "
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_STREQ((char*)buf, expected[col - 1]);
    }
}
