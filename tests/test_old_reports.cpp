// tests/test_old_reports.cpp - what old bug reports describe

#include "test_helpers.h"

class OldReportsTest : public OdbcConnectedTest {
protected:
    int QueryInt(const char* sql) {
        SQLHSTMT stmt = AllocExtraStmt();
        SQLINTEGER value = -1;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        if (SQL_SUCCEEDED(SQLFetch(stmt))) SQLGetData(stmt, 1, SQL_C_SLONG, &value, 0, NULL);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return value;
    }
};

// #175: SQLParamOptions with a prepared INSERT stored only the first row, above all in an
// empty table, and did not set the number of processed rows
TEST_F(OldReportsTest, ParamOptionsStoresEveryRow) {
    const int ROWS = 10;
    for (bool bindFirst : {false, true})
        for (bool autoCommit : {true, false}) {
            SCOPED_TRACE(std::string(bindFirst ? "bound first" : "prepared first") + (autoCommit ? ", autocommit" : ""));
            TempTable table(this, "ODBC_TEST_OLD", "ID INTEGER, TXT VARCHAR(20)");
            ReallocStmt();
            ASSERT_TRUE(SQL_SUCCEEDED(SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)(SQLULEN)autoCommit, 0)));
            SQLINTEGER ids[ROWS];
            SQLCHAR texts[ROWS][21];
            SQLLEN lengths[ROWS];
            SQLULEN processed = 99;
            auto prepare = [&](const char* sql) { ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt); };
            auto bind = [&] {
                ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, texts, sizeof(texts[0]), lengths), SQL_SUCCESS);
                ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, NULL), SQL_SUCCESS);
                ASSERT_TRUE(SQL_SUCCEEDED(SQLParamOptions(hStmt, ROWS, &processed))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            };
            const char* insert = "INSERT INTO ODBC_TEST_OLD (TXT, ID) VALUES (?, ?)";
            if (bindFirst) { bind(); prepare(insert); } else { prepare(insert); bind(); }
            for (int batch = 0; batch < 3; ++batch) {
                for (int i = 0; i < ROWS; ++i) {
                    ids[i] = batch * ROWS + i;
                    lengths[i] = sprintf((char*)texts[i], "row %d", (int)ids[i]);
                }
                processed = 99;
                ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(processed, (SQLULEN)ROWS);
                EXPECT_EQ(QueryInt("SELECT COUNT(*) FROM ODBC_TEST_OLD WHERE TXT = 'row ' || ID"), (batch + 1) * ROWS);
                EXPECT_EQ(QueryInt("SELECT COUNT(DISTINCT ID) FROM ODBC_TEST_OLD"), (batch + 1) * ROWS);
            }
            // "running an update again often only updates that existing row"
            prepare("UPDATE ODBC_TEST_OLD SET TXT = ? WHERE ID = ?");
            for (int i = 0; i < ROWS; ++i) lengths[i] = sprintf((char*)texts[i], "changed");
            processed = 99;
            ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(processed, (SQLULEN)ROWS);
            EXPECT_EQ(QueryInt("SELECT COUNT(*) FROM ODBC_TEST_OLD WHERE TXT = 'changed'"), ROWS);
            Commit();
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
            ReallocStmt();
        }
}

// #119: names of types were longer than the size that the TYPE_NAME column reported
TEST_F(OldReportsTest, TypeInfoFitsItsColumns) {
    ASSERT_EQ(SQLGetTypeInfo(hStmt, SQL_ALL_TYPES), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    for (SQLUSMALLINT column : {1, 4, 5, 6, 13}) {
        SQLULEN size = 0;
        SQLSMALLINT type = 0;
        SQLLEN display = 0, octets = 0;
        ASSERT_EQ(SQLDescribeCol(hStmt, column, NULL, 0, NULL, &type, &size, NULL, NULL), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLColAttribute(hStmt, column, SQL_DESC_DISPLAY_SIZE, NULL, 0, NULL, &display), SQL_SUCCESS);
        ASSERT_EQ(SQLColAttribute(hStmt, column, SQL_DESC_OCTET_LENGTH, NULL, 0, NULL, &octets), SQL_SUCCESS);
        // As programs do it: a buffer of the reported size and a terminator
        std::vector<SQLCHAR> buffer((size_t)display + 1);
        int rows = 0;
        while (true) {
            const SQLRETURN fetched = SQLFetch(hStmt);
            if (fetched == SQL_NO_DATA) break;
            ASSERT_EQ(fetched, SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            SQLLEN length = 0;
            EXPECT_EQ(SQLGetData(hStmt, column, SQL_C_CHAR, buffer.data(), (SQLLEN)buffer.size(), &length), SQL_SUCCESS)
                << "column " << column << " " << buffer.data() << " needs " << length << " of " << display;
            EXPECT_LE(length, (SQLLEN)size) << "column " << column;
            EXPECT_LE(length, octets) << "column " << column;
            ++rows;
        }
        EXPECT_GT(rows, 10);
        SQLCloseCursor(hStmt);
        ASSERT_EQ(SQLGetTypeInfo(hStmt, SQL_ALL_TYPES), SQL_SUCCESS);
    }
}

// #269: BLOBs were empty in a query of Delphi's BDE that can be edited (RequestLive).
// Such a query asks for other cursors and locks than one that is only read.
TEST_F(OldReportsTest, BlobsWithEveryCursorAndLock) {
    TempTable table(this, "ODBC_TEST_OLD", "ID INTEGER NOT NULL PRIMARY KEY, TXT BLOB SUB_TYPE TEXT, BIN BLOB SUB_TYPE BINARY, NAME VARCHAR(10)");
    ReallocStmt();
    const std::string text(100000, 'x');
    SQLLEN length = (SQLLEN)text.size();
    for (int id = 1; id <= 3; ++id) {
        const std::string sql = "INSERT INTO ODBC_TEST_OLD VALUES (" + std::to_string(id) + ", ?, ?, 'n')";
        ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, text.size(), 0, (SQLPOINTER)text.data(), length, &length), SQL_SUCCESS);
        ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_LONGVARBINARY, text.size(), 0, (SQLPOINTER)text.data(), length, &length), SQL_SUCCESS);
        ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    int tested = 0;
    for (SQLULEN cursor : {SQL_CURSOR_FORWARD_ONLY, SQL_CURSOR_KEYSET_DRIVEN, SQL_CURSOR_DYNAMIC, SQL_CURSOR_STATIC})
        for (SQLULEN lock : {SQL_CONCUR_READ_ONLY, SQL_CONCUR_LOCK, SQL_CONCUR_ROWVER, SQL_CONCUR_VALUES})
            for (const char* sql : {"SELECT ID, TXT, BIN, NAME FROM ODBC_TEST_OLD", "SELECT ID, TXT, BIN, NAME FROM ODBC_TEST_OLD FOR UPDATE",
                                    "SELECT ID, TXT, BIN, NAME FROM ODBC_TEST_OLD WHERE ID = 2"})
                for (int how = 0; how < 3; ++how) {
                    SCOPED_TRACE("cursor " + std::to_string(cursor) + " lock " + std::to_string(lock) + " " + sql + " read " + std::to_string(how));
                    ReallocStmt();
                    // A driver can use another one, and says so
                    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtOption(hStmt, SQL_CURSOR_TYPE, cursor)));
                    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetStmtOption(hStmt, SQL_CONCURRENCY, lock)));
                    SQLINTEGER id = 0;
                    std::vector<SQLCHAR> bound(text.size() + 1);
                    SQLLEN idLength = 0, boundLength = 0;
                    ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_SLONG, &id, 0, &idLength), SQL_SUCCESS);
                    if (how == 2) ASSERT_EQ(SQLBindCol(hStmt, 2, SQL_C_CHAR, bound.data(), (SQLLEN)bound.size(), &boundLength), SQL_SUCCESS);
                    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                    int rows = 0;
                    SQLULEN fetched = 0;
                    SQLUSMALLINT status = 0;
                    while (SQL_SUCCEEDED(how == 1 ? SQLExtendedFetch(hStmt, SQL_FETCH_NEXT, 1, &fetched, &status) : SQLFetch(hStmt))) {
                        ++rows;
                        if (how == 2) {
                            EXPECT_EQ(boundLength, length);
                            EXPECT_EQ((char*)bound.data(), text);
                        }
                        for (SQLUSMALLINT column = how == 2 ? 3 : 2; column <= 3; ++column) {
                            const SQLSMALLINT type = column == 2 ? SQL_C_CHAR : SQL_C_BINARY;
                            // First only the length, then pieces
                            SQLCHAR piece[32768];
                            SQLLEN rest = -1;
                            EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, column, type, piece, 0, &rest))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                            EXPECT_EQ(rest, length);
                            std::string got;
                            SQLRETURN ret;
                            while (SQL_SUCCEEDED(ret = SQLGetData(hStmt, column, type, piece, sizeof(piece), &rest))) {
                                const SQLLEN room = (SQLLEN)sizeof(piece) - (type == SQL_C_CHAR);
                                got.append((char*)piece, (size_t)(rest > room ? room : rest));
                            }
                            EXPECT_EQ(ret, SQL_NO_DATA);
                            EXPECT_TRUE(got == text) << "column " << column << ": " << got.size() << " bytes";
                        }
                    }
                    EXPECT_EQ(rows, strstr(sql, "WHERE") ? 1 : 3) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                    ++tested;
                    if (HasFailure()) return;
                }
    EXPECT_EQ(tested, 4 * 4 * 3 * 3);
    ReallocStmt();
}
