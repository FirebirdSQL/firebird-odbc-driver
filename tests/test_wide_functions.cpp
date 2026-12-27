// tests/test_wide_functions.cpp - each ...W function that the other tests do not call,
// with names outside ASCII where the connection's character set has them

#include "test_helpers.h"
#include <algorithm>

namespace {

typedef std::vector<SQLWCHAR> Wide;    // terminated

Wide W(const std::string& ascii) { return ToSqlWchar(ascii.c_str()); }

Wide Join(std::initializer_list<Wide> parts) {
    Wide all;
    for (const Wide& part : parts) all.insert(all.end(), part.begin(), part.end() - 1);
    all.push_back(0);
    return all;
}

SQLSMALLINT Len(const Wide& text) { return (SQLSMALLINT)(text.size() - 1); }

Wide Terminated(const SQLWCHAR* text) { return Wide(text, text + SqlWcharLen(text) + 1); }

const SQLWCHAR FILL = 0xA5A5;

}  // namespace

class WideFunctionsTest : public OdbcConnectedTest {
protected:
    // An E with an accent exists in every character set of the test configurations,
    // but without a character set the driver cannot know its code
    Wide special = {0xc9, 0};
    Wide table, child, column, procedure;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!hStmt) return;
        std::string conn = GetConnectionString();
        for (char& c : conn) c = (char)toupper((unsigned char)c);
        const size_t at = conn.find("CHARSET=");
        if (at == std::string::npos || conn.compare(at + 8, 4, "NONE") == 0) special = W("E");
        table = Join({W("WIDE_"), special, W("_TABLE")});
        child = Join({W("WIDE_"), special, W("_CHILD")});
        column = Join({W("COL_"), special});
        procedure = Join({W("WIDE_"), special, W("_PROC")});
        Drop();
        Exec({W("CREATE TABLE \""), table, W("\" (\""), column, W("\" INTEGER NOT NULL PRIMARY KEY, TXT VARCHAR(10))")});
        Exec({W("CREATE TABLE \""), child, W("\" (ID INTEGER, REF INTEGER REFERENCES \""), table, W("\" (\""), column, W("\"))")});
        Exec({W("CREATE PROCEDURE \""), procedure, W("\" (\""), column, W("\" INTEGER) RETURNS (R INTEGER) AS BEGIN R = 1; SUSPEND; END")});
    }
    void TearDown() override {
        if (hStmt && !table.empty()) {
            ReallocStmt();
            Drop();
        }
        OdbcConnectedTest::TearDown();
    }
    SQLRETURN Try(std::initializer_list<Wide> parts) {
        Wide sql = Join(parts);
        SQLHSTMT stmt = AllocExtraStmt();
        const SQLRETURN ret = SQLExecDirectW(stmt, sql.data(), SQL_NTS);
        if (!SQL_SUCCEEDED(ret)) error = GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return ret;
    }
    void Exec(std::initializer_list<Wide> parts) { ASSERT_TRUE(SQL_SUCCEEDED(Try(parts))) << error; }
    void Drop() {
        Try({W("DROP PROCEDURE \""), procedure, W("\"")});
        Try({W("DROP TABLE \""), child, W("\"")});
        Try({W("DROP TABLE \""), table, W("\"")});
    }
    // The text of a column in every row of the result
    std::vector<Wide> Column(SQLUSMALLINT number) {
        std::vector<Wide> values;
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) {
            SQLWCHAR text[300] = {};
            SQLLEN ind = 0;
            EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, number, SQL_C_WCHAR, text, sizeof(text), &ind))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            values.push_back(ind == SQL_NULL_DATA ? W("") : Terminated(text));
        }
        SQLCloseCursor(hStmt);
        return values;
    }
    void ExpectOnly(SQLRETURN ret, SQLUSMALLINT number, const Wide& expected, size_t atLeast = 1) {
        ASSERT_EQ(ret, SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        const std::vector<Wide> values = Column(number);
        EXPECT_GE(values.size(), atLeast);
        for (const Wide& value : values) EXPECT_EQ(value, expected) << FromSqlWchar(value.data());
    }
    // A name with a length and more text after it
    Wide More(const Wide& name) { return Join({name, W("_AND_MORE")}); }

    std::string error;
};

// ===== Catalog functions: the name alone, and with a length =====

TEST_F(WideFunctionsTest, Tables) {
    Wide type = W("TABLE"), more = More(table);
    ExpectOnly(SQLTablesW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, type.data(), SQL_NTS), 3, table);
    ExpectOnly(SQLTablesW(hStmt, NULL, 0, NULL, 0, more.data(), Len(table), type.data(), Len(type)), 3, table);
}

TEST_F(WideFunctionsTest, Columns) {
    Wide more = More(column);
    ExpectOnly(SQLColumnsW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, column.data(), SQL_NTS), 4, column);
    ExpectOnly(SQLColumnsW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, more.data(), Len(column)), 4, column);
}

TEST_F(WideFunctionsTest, PrimaryKeys) {
    Wide more = More(table);
    ExpectOnly(SQLPrimaryKeysW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS), 4, column);
    ExpectOnly(SQLPrimaryKeysW(hStmt, NULL, 0, NULL, 0, more.data(), Len(table)), 4, column);
}

TEST_F(WideFunctionsTest, ForeignKeys) {
    Wide more = More(child);
    ExpectOnly(SQLForeignKeysW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, NULL, 0, NULL, 0, NULL, 0), 7, child);
    ExpectOnly(SQLForeignKeysW(hStmt, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, more.data(), Len(child)), 3, table);
}

TEST_F(WideFunctionsTest, SpecialColumns) {
    Wide more = More(table);
    ExpectOnly(SQLSpecialColumnsW(hStmt, SQL_BEST_ROWID, NULL, 0, NULL, 0, table.data(), SQL_NTS, SQL_SCOPE_SESSION, SQL_NULLABLE), 2, column);
    ExpectOnly(SQLSpecialColumnsW(hStmt, SQL_BEST_ROWID, NULL, 0, NULL, 0, more.data(), Len(table), SQL_SCOPE_SESSION, SQL_NULLABLE), 2, column);
}

TEST_F(WideFunctionsTest, Statistics) {
    Wide more = More(table);
    ExpectOnly(SQLStatisticsW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, SQL_INDEX_ALL, SQL_QUICK), 3, table);
    ExpectOnly(SQLStatisticsW(hStmt, NULL, 0, NULL, 0, more.data(), Len(table), SQL_INDEX_UNIQUE, SQL_QUICK), 3, table);
}

TEST_F(WideFunctionsTest, Privileges) {
    Wide more = More(table);
    ExpectOnly(SQLTablePrivilegesW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS), 3, table, 4);
    ExpectOnly(SQLTablePrivilegesW(hStmt, NULL, 0, NULL, 0, more.data(), Len(table)), 3, table, 4);
    Exec({W("GRANT UPDATE (\""), column, W("\") ON \""), table, W("\" TO PUBLIC")});
    ExpectOnly(SQLColumnPrivilegesW(hStmt, NULL, 0, NULL, 0, table.data(), SQL_NTS, column.data(), SQL_NTS), 4, column);
    ExpectOnly(SQLColumnPrivilegesW(hStmt, NULL, 0, NULL, 0, more.data(), Len(table), column.data(), Len(column)), 4, column);
}

TEST_F(WideFunctionsTest, Procedures) {
    Wide more = More(procedure);
    ExpectOnly(SQLProceduresW(hStmt, NULL, 0, NULL, 0, procedure.data(), SQL_NTS), 3, procedure);
    ExpectOnly(SQLProceduresW(hStmt, NULL, 0, NULL, 0, more.data(), Len(procedure)), 3, procedure);
    ExpectOnly(SQLProcedureColumnsW(hStmt, NULL, 0, NULL, 0, procedure.data(), SQL_NTS, column.data(), SQL_NTS), 4, column);
    ExpectOnly(SQLProcedureColumnsW(hStmt, NULL, 0, NULL, 0, more.data(), Len(procedure), column.data(), Len(column)), 4, column);
}

TEST_F(WideFunctionsTest, TypeInfo) {
    ExpectOnly(SQLGetTypeInfoW(hStmt, SQL_INTEGER), 1, W("INTEGER"));
}

// ===== Columns and descriptors =====

TEST_F(WideFunctionsTest, ColumnsOfAResult) {
    Wide sql = Join({W("SELECT \""), column, W("\" FROM \""), table, W("\"")});
    ASSERT_EQ(SQLPrepareW(hStmt, sql.data(), SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLHDESC ird = SQL_NULL_HDESC;
    ASSERT_EQ(SQLGetStmtAttrW(hStmt, SQL_ATTR_IMP_ROW_DESC, &ird, 0, NULL), SQL_SUCCESS);

    const std::pair<SQLSMALLINT, Wide> names[] = {{SQL_DESC_BASE_COLUMN_NAME, column}, {SQL_DESC_BASE_TABLE_NAME, table},
        {SQL_DESC_TABLE_NAME, table}, {SQL_DESC_LABEL, column}, {SQL_DESC_NAME, column}, {SQL_DESC_TYPE_NAME, W("INTEGER")}};
    for (const auto& name : names) {
        const int bytes = Len(name.second) * (int)sizeof(SQLWCHAR);
        SQLWCHAR text[64] = {};
        SQLSMALLINT length = -1;
        EXPECT_EQ(SQLColAttributeW(hStmt, 1, name.first, text, sizeof(text), &length, NULL), SQL_SUCCESS) << name.first;
        EXPECT_EQ(Terminated(text), name.second) << name.first;
        EXPECT_EQ(length, bytes) << name.first;

        std::fill(std::begin(text), std::end(text), FILL);
        SQLINTEGER longLength = -1;
        EXPECT_EQ(SQLGetDescFieldW(ird, 1, name.first, text, sizeof(text), &longLength), SQL_SUCCESS) << name.first;
        EXPECT_EQ(Terminated(text), name.second) << name.first;
        EXPECT_EQ(longLength, bytes) << name.first;

        // Three characters fit
        std::fill(std::begin(text), std::end(text), FILL);
        EXPECT_EQ(SQLGetDescFieldW(ird, 1, name.first, text, 4 * sizeof(SQLWCHAR), &longLength), SQL_SUCCESS_WITH_INFO) << name.first;
        EXPECT_EQ(SqlWcharLen(text), 3u) << name.first;
        EXPECT_EQ(text[4], FILL) << name.first;
        EXPECT_EQ(longLength, bytes) << name.first;
    }
}

// The lengths of SQLGetDescRecW are numbers of characters
TEST_F(WideFunctionsTest, RecordOfADescriptor) {
    Wide sql = Join({W("SELECT \""), column, W("\" FROM \""), table, W("\"")});
    ASSERT_EQ(SQLPrepareW(hStmt, sql.data(), SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLHDESC ird = SQL_NULL_HDESC;
    ASSERT_EQ(SQLGetStmtAttrW(hStmt, SQL_ATTR_IMP_ROW_DESC, &ird, 0, NULL), SQL_SUCCESS);
    SQLWCHAR name[20];
    std::fill(std::begin(name), std::end(name), FILL);
    SQLSMALLINT length = 0, type = 0, subType = 0, precision = 0, scale = 0, nullable = 9;
    SQLLEN octets = 0;
    EXPECT_EQ(SQLGetDescRecW(ird, 1, name, (SQLSMALLINT)column.size(), &length, &type, &subType, &octets, &precision, &scale, &nullable), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_DESC, ird);
    EXPECT_EQ(Terminated(name), column);
    EXPECT_EQ(name[column.size()], FILL);
    EXPECT_EQ(length, Len(column));
    EXPECT_EQ(type, SQL_INTEGER);
    EXPECT_EQ(nullable, SQL_NO_NULLS);

    std::fill(std::begin(name), std::end(name), FILL);
    EXPECT_EQ(SQLGetDescRecW(ird, 1, name, 3, &length, &type, &subType, &octets, &precision, &scale, &nullable), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(Terminated(name), W("CO"));
    EXPECT_EQ(name[3], FILL);
    EXPECT_EQ(length, Len(column));
}

TEST_F(WideFunctionsTest, SetDescField) {
    SQLHDESC ipd = SQL_NULL_HDESC, ard = SQL_NULL_HDESC;
    ASSERT_EQ(SQLGetStmtAttrW(hStmt, SQL_ATTR_IMP_PARAM_DESC, &ipd, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(SQLGetStmtAttrW(hStmt, SQL_ATTR_APP_ROW_DESC, &ard, 0, NULL), SQL_SUCCESS);
    SQLINTEGER value = 1, param = 7;
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &param, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(SQLSetDescFieldW(ard, 1, SQL_DESC_CONCISE_TYPE, (SQLPOINTER)SQL_C_SLONG, 0), SQL_SUCCESS);
    ASSERT_EQ(SQLSetDescFieldW(ard, 1, SQL_DESC_DATA_PTR, &value, 0), SQL_SUCCESS);
    Wide more = More(column);
    EXPECT_EQ(SQLSetDescFieldW(ipd, 1, SQL_DESC_NAME, more.data(), Len(column) * (SQLINTEGER)sizeof(SQLWCHAR)), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DESC, ipd);
    ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_EQ(value, 7);
}

// ===== Diagnostics =====

TEST_F(WideFunctionsTest, DiagnosticFields) {
    Wide sql = Join({W("SELECT * FROM \"MISSING_"), special, W("\"")});
    ASSERT_EQ(SQLExecDirectW(hStmt, sql.data(), SQL_NTS), SQL_ERROR);
    // Driver managers answer from their own copy of the message
    SQLHSTMT stmt = hStmt;
    if (!SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &stmt, sizeof(stmt), NULL)) || !stmt)
        GTEST_SKIP() << "the driver's handle is not available";
    typedef SQLRETURN (SQL_API *GetField)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    const GetField getField = DriverFunction<GetField>(stmt, "SQLGetDiagFieldW");
    ASSERT_TRUE(getField != NULL);
    SQLWCHAR text[600] = {};
    SQLSMALLINT length = 0;
    ASSERT_EQ(getField(SQL_HANDLE_STMT, stmt, 1, SQL_DIAG_SQLSTATE, text, sizeof(text), &length), SQL_SUCCESS);
    EXPECT_EQ(Terminated(text), W("42S02"));
    EXPECT_EQ(length, 5 * (int)sizeof(SQLWCHAR));
    ASSERT_EQ(getField(SQL_HANDLE_STMT, stmt, 1, SQL_DIAG_MESSAGE_TEXT, text, sizeof(text), &length), SQL_SUCCESS);
    EXPECT_EQ(length, (int)(SqlWcharLen(text) * sizeof(SQLWCHAR)));
    const Wide message = Terminated(text), name = Join({W("MISSING_"), special});
    EXPECT_NE(std::search(message.begin(), message.end(), name.begin(), name.end() - 1), message.end()) << FromSqlWchar(text);
    SQLINTEGER native = 0, count = 0;
    EXPECT_EQ(getField(SQL_HANDLE_STMT, stmt, 1, SQL_DIAG_NATIVE, &native, 0, NULL), SQL_SUCCESS);
    EXPECT_NE(native, 0);
    EXPECT_EQ(getField(SQL_HANDLE_STMT, stmt, 0, SQL_DIAG_NUMBER, &count, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(count, 1);
}

// ===== Attributes and connecting =====

TEST_F(WideFunctionsTest, AttributesOfAConnection) {
    SQLCHAR narrow[600] = {};
    SQLWCHAR wide[600] = {};
    SQLINTEGER narrowLength = -1, wideLength = -1;
    ASSERT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_CURRENT_CATALOG, narrow, sizeof(narrow), &narrowLength), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(narrowLength, (SQLINTEGER)strlen((char*)narrow));
    EXPECT_GT(narrowLength, 0);
    ASSERT_EQ(SQLGetConnectAttrW(hDbc, SQL_ATTR_CURRENT_CATALOG, wide, sizeof(wide), &wideLength), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    EXPECT_EQ(FromSqlWchar(wide), (char*)narrow);
    EXPECT_EQ(wideLength, narrowLength * (int)sizeof(SQLWCHAR));

    // Cut: the length is that of the whole name
    SQLINTEGER cut = -1;
    EXPECT_EQ(SQLGetConnectAttr(hDbc, SQL_ATTR_CURRENT_CATALOG, narrow, 4, &cut), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(strlen((char*)narrow), 3u);
    EXPECT_TRUE(IsLengthOfCutText(cut, narrowLength)) << cut;
    EXPECT_EQ(SQLGetConnectAttrW(hDbc, SQL_ATTR_CURRENT_CATALOG, wide, 4 * sizeof(SQLWCHAR), &cut), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(SqlWcharLen(wide), 3u);
    EXPECT_EQ(cut, wideLength);

    EXPECT_EQ(SQLSetConnectAttrW(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    SQLUINTEGER mode = 9;
    EXPECT_EQ(SQLGetConnectAttrW(hDbc, SQL_ATTR_AUTOCOMMIT, &mode, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(mode, SQL_AUTOCOMMIT_OFF);
    EXPECT_EQ(SQLSetConnectOptionW(hDbc, SQL_AUTOCOMMIT, SQL_AUTOCOMMIT_ON), SQL_SUCCESS);
    EXPECT_EQ(SQLGetConnectOptionW(hDbc, SQL_AUTOCOMMIT, &mode), SQL_SUCCESS);
    EXPECT_EQ(mode, SQL_AUTOCOMMIT_ON);
}

TEST_F(WideFunctionsTest, AttributesOfAStatement) {
    EXPECT_EQ(SQLSetStmtAttrW(hStmt, SQL_ATTR_MAX_ROWS, (SQLPOINTER)5, 0), SQL_SUCCESS);
    SQLULEN rows = 0;
    EXPECT_EQ(SQLGetStmtAttrW(hStmt, SQL_ATTR_MAX_ROWS, &rows, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(rows, 5u);
}

TEST_F(WideFunctionsTest, NameOfACursorThatIsCut) {
    ASSERT_EQ(SQLSetCursorName(hStmt, (SQLCHAR*)"MY_CURSOR", SQL_NTS), SQL_SUCCESS);
    SQLCHAR narrow[20] = {};
    SQLWCHAR wide[20] = {};
    SQLSMALLINT length = 0;
    EXPECT_EQ(SQLGetCursorName(hStmt, narrow, 4, &length), SQL_SUCCESS_WITH_INFO);
    EXPECT_STREQ((char*)narrow, "MY_");
    EXPECT_EQ(length, 9);
    EXPECT_EQ(SQLGetCursorNameW(hStmt, wide, 4, &length), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(Terminated(wide), W("MY_"));
    EXPECT_EQ(length, 9);
}

TEST_F(WideFunctionsTest, BrowseConnect) {
    std::string conn = GetConnectionString(), driver, rest, database;
    for (size_t at = 0; at < conn.size();) {
        const size_t end = (std::min)(conn.find(';', at), conn.size());
        const std::string part = conn.substr(at, end - at), key = part.substr(0, part.find('='));
        if (key == "Driver" || key == "DRIVER") driver = part;
        else if (key == "Database" || key == "DATABASE" || key == "Dbname" || key == "DBNAME") database = part.substr(part.find('=') + 1);
        else if (key == "UID" || key == "PWD" || key == "CHARSET") rest += part + ";";
        at = end + 1;
    }
    if (driver.empty() || database.empty()) GTEST_SKIP() << "no driver or database in the connection string";
    // SQLBrowseConnect does not take a client library, so only the questions can be tested then
    const bool canConnect = conn.find("CLIENT=") == std::string::npos;
    SQLHDBC dbc = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc), SQL_SUCCESS);
    // The lengths are numbers of characters
    SQLWCHAR out[1024];
    std::fill(std::begin(out), std::end(out), FILL);
    SQLSMALLINT length = -1;
    Wide in = W(rest);
    in = Join({W(driver + ";"), in});
    SQLRETURN ret = SQLBrowseConnectW(dbc, in.data(), SQL_NTS, out, 1024, &length);
    for (int i = 0; ret == SQL_NEED_DATA && i < 3; ++i) {
        ASSERT_EQ((size_t)length, SqlWcharLen(out)) << FromSqlWchar(out);
        const bool wantsDatabase = FromSqlWchar(out).find("DBNAME") != std::string::npos;
        if (wantsDatabase && !canConnect) {
            SQLDisconnect(dbc);
            SQLFreeHandle(SQL_HANDLE_DBC, dbc);
            return;
        }
        in = W(wantsDatabase ? "DBNAME=" + database : rest);
        ret = SQLBrowseConnectW(dbc, in.data(), SQL_NTS, out, 1024, &length);
    }
    EXPECT_TRUE(SQL_SUCCEEDED(ret)) << ret << " " << GetOdbcError(SQL_HANDLE_DBC, dbc);
    if (SQL_SUCCEEDED(ret)) {
        EXPECT_EQ((size_t)length, SqlWcharLen(out));
        EXPECT_NE(FromSqlWchar(out).find(database), std::string::npos) << FromSqlWchar(out);
        SQLDisconnect(dbc);
    }
    SQLFreeHandle(SQL_HANDLE_DBC, dbc);
}

// ===== Buffers for text that are measured in bytes =====

// ODBC wants an even number of bytes. unixODBC passes odd ones on, the driver manager of
// Windows may refuse them itself, with the same error.
class OddLengthTest : public OdbcConnectedTest {
protected:
    SQLWCHAR text[64];

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        std::fill(std::begin(text), std::end(text), (SQLWCHAR)0x7e7e);
    }

    void ExpectRefused(SQLRETURN ret, SQLSMALLINT type, SQLHANDLE handle) {
        EXPECT_EQ(ret, SQL_ERROR);
        EXPECT_EQ(GetSqlState(type, handle), "HY090");
        EXPECT_EQ(text[0], 0x7e7e) << "written";
    }

    void ExpectWorks(SQLRETURN ret, SQLSMALLINT type, SQLHANDLE handle) {
        EXPECT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(type, handle);
        EXPECT_NE(text[0], 0x7e7e) << "not written";
        text[0] = 0x7e7e;
    }
};

TEST_F(OddLengthTest, GetInfo) {
    SQLSMALLINT length = 0;
    for (SQLSMALLINT size : {1, 3, 63, 127})
        ExpectRefused(SQLGetInfoW(hDbc, SQL_DBMS_NAME, text, size, &length), SQL_HANDLE_DBC, hDbc);
    ExpectWorks(SQLGetInfoW(hDbc, SQL_DBMS_NAME, text, 126, &length), SQL_HANDLE_DBC, hDbc);

    // The length doesn't matter for numbers
    SQLUSMALLINT number = 0;
    EXPECT_EQ(SQLGetInfoW(hDbc, SQL_MAX_COLUMN_NAME_LEN, &number, 1, nullptr), SQL_SUCCESS);
    EXPECT_GT(number, 0);
}

TEST_F(OddLengthTest, ColAttribute) {
    ExecDirect("SELECT RDB$RELATION_ID AS \"Column\" FROM RDB$DATABASE");
    SQLSMALLINT length = 0;
    for (SQLSMALLINT size : {1, 3, 127})
        ExpectRefused(SQLColAttributeW(hStmt, 1, SQL_DESC_NAME, text, size, &length, nullptr), SQL_HANDLE_STMT, hStmt);
    ExpectWorks(SQLColAttributeW(hStmt, 1, SQL_DESC_NAME, text, 126, &length, nullptr), SQL_HANDLE_STMT, hStmt);

    SQLLEN number = 0;
    EXPECT_EQ(SQLColAttributeW(hStmt, 1, SQL_DESC_TYPE, nullptr, 1, nullptr, &number), SQL_SUCCESS);
    EXPECT_NE(number, 0);
}

TEST_F(OddLengthTest, GetDescField) {
    ExecDirect("SELECT RDB$RELATION_ID AS \"Column\" FROM RDB$DATABASE");
    SQLHDESC ird = SQL_NULL_HDESC;
    ASSERT_EQ(SQLGetStmtAttr(hStmt, SQL_ATTR_IMP_ROW_DESC, &ird, 0, nullptr), SQL_SUCCESS);
    SQLINTEGER length = 0;
    for (SQLINTEGER size : {1, 3, 127})
        ExpectRefused(SQLGetDescFieldW(ird, 1, SQL_DESC_NAME, text, size, &length), SQL_HANDLE_DESC, ird);
    ExpectWorks(SQLGetDescFieldW(ird, 1, SQL_DESC_NAME, text, 126, &length), SQL_HANDLE_DESC, ird);
}

TEST_F(OddLengthTest, GetConnectAttr) {
    std::vector<SQLWCHAR> catalog(1000, 0);
    SQLINTEGER length = 0;
    EXPECT_EQ(SQLGetConnectAttrW(hDbc, SQL_ATTR_CURRENT_CATALOG, text, 127, &length), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, hDbc), "HY090");
    EXPECT_EQ(SQLGetConnectAttrW(hDbc, SQL_ATTR_CURRENT_CATALOG, catalog.data(), 2000, &length), SQL_SUCCESS);
    EXPECT_NE(catalog[0], 0);
}

// An error must not get lost because of the length. The driver itself is asked.
TEST_F(OddLengthTest, DiagnosticsAreStillRead) {
    SQLHSTMT driver = hStmt;
    ASSERT_EQ(SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &driver, sizeof(driver), nullptr), SQL_SUCCESS);
    auto execute = DriverFunction<SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER)>(driver, "SQLExecDirect");
    auto diagnose = DriverFunction<SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*)>(driver, "SQLGetDiagFieldW");
    ASSERT_TRUE(execute && diagnose);
    ASSERT_EQ(execute(driver, (SQLCHAR*)"SELECT NOTHING FROM NOWHERE", SQL_NTS), SQL_ERROR);
    SQLSMALLINT length = 0;
    EXPECT_TRUE(SQL_SUCCEEDED(diagnose(SQL_HANDLE_STMT, driver, 1, SQL_DIAG_MESSAGE_TEXT, text, 127, &length)));
    EXPECT_NE(text[0], 0x7e7e);
}
