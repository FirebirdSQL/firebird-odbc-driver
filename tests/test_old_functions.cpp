// tests/test_old_functions.cpp - functions of ODBC 1 and 2, and others that a driver manager
// translates or answers itself. The tests call them in the driver, without the driver manager,
// as a program linked with the driver does.

#include "test_helpers.h"
#include <algorithm>
#include <fstream>
#include <memory>
#ifdef _WIN32
#include <odbcinst.h>
#define PROCESS_ID GetCurrentProcessId()
#else
#include <unistd.h>
#define PROCESS_ID getpid()
#endif

#define FROM_DRIVER(name) decltype(&::name) name = NULL

class OldFunctionsTest : public OdbcConnectedTest {
protected:
    // These hide the functions of the driver manager
    FROM_DRIVER(SQLAllocEnv);
    FROM_DRIVER(SQLAllocConnect);
    FROM_DRIVER(SQLAllocStmt);
    FROM_DRIVER(SQLFreeEnv);
    FROM_DRIVER(SQLFreeConnect);
    FROM_DRIVER(SQLFreeStmt);
    FROM_DRIVER(SQLDriverConnect);
    FROM_DRIVER(SQLConnectW);
    FROM_DRIVER(SQLDisconnect);
    FROM_DRIVER(SQLPrepare);
    FROM_DRIVER(SQLExecute);
    FROM_DRIVER(SQLExecDirect);
    FROM_DRIVER(SQLFetch);
    FROM_DRIVER(SQLGetData);
    FROM_DRIVER(SQLBindParam);
    FROM_DRIVER(SQLColAttributes);
    FROM_DRIVER(SQLError);
    FROM_DRIVER(SQLTransact);
    FROM_DRIVER(SQLGetConnectOption);
    FROM_DRIVER(SQLSetConnectOption);
    FROM_DRIVER(SQLGetStmtOption);
    FROM_DRIVER(SQLSetStmtOption);
    FROM_DRIVER(SQLSetScrollOptions);
    FROM_DRIVER(SQLDataSources);
    FROM_DRIVER(SQLDataSourcesW);
    FROM_DRIVER(SQLDrivers);
    FROM_DRIVER(SQLDriversW);
    // Not all header files declare this one
    SQLRETURN (SQL_API* SQLSetParam)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLULEN, SQLSMALLINT, SQLPOINTER, SQLLEN*) = NULL;

    // Handles of the driver itself
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC, dbc2 = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!hStmt) return;
        void* driver = NULL;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HDBC, &driver, sizeof(driver), NULL)));
        ASSERT_NE(driver, nullptr);
#define LOAD(name) ASSERT_NE(name = DriverFunction<decltype(name)>(driver, #name), nullptr)
        LOAD(SQLAllocEnv); LOAD(SQLAllocConnect); LOAD(SQLAllocStmt);
        LOAD(SQLFreeEnv); LOAD(SQLFreeConnect); LOAD(SQLFreeStmt);
        LOAD(SQLDriverConnect); LOAD(SQLConnectW); LOAD(SQLDisconnect);
        LOAD(SQLPrepare); LOAD(SQLExecute); LOAD(SQLExecDirect); LOAD(SQLFetch); LOAD(SQLGetData);
        LOAD(SQLBindParam); LOAD(SQLSetParam); LOAD(SQLColAttributes); LOAD(SQLError); LOAD(SQLTransact);
        LOAD(SQLGetConnectOption); LOAD(SQLSetConnectOption); LOAD(SQLGetStmtOption); LOAD(SQLSetStmtOption);
        LOAD(SQLSetScrollOptions);
        LOAD(SQLDataSources); LOAD(SQLDataSourcesW); LOAD(SQLDrivers); LOAD(SQLDriversW);
        ASSERT_EQ(SQLAllocEnv(&env), SQL_SUCCESS);
        ASSERT_NE(env, nullptr);
        Connect(dbc);
        ASSERT_EQ(SQLAllocStmt(dbc, &stmt), SQL_SUCCESS);
    }
    void TearDown() override {
        CloseAll();
        OdbcConnectedTest::TearDown();
    }
    void CloseAll() {
        if (stmt) SQLFreeStmt(stmt, SQL_DROP);
        for (SQLHDBC connection : {dbc, dbc2})
            if (connection) {
                if (SQLDisconnect(connection) == SQL_ERROR) {
                    SQLTransact(SQL_NULL_HENV, connection, SQL_ROLLBACK);
                    SQLDisconnect(connection);
                }
                SQLFreeConnect(connection);
            }
        if (env) SQLFreeEnv(env);
        stmt = dbc = dbc2 = env = NULL;
    }
    void Connect(SQLHDBC& connection) {
        ASSERT_EQ(SQLAllocConnect(env, &connection), SQL_SUCCESS);
        std::string conn = GetConnectionString();
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(connection, NULL, (SQLCHAR*)conn.data(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT)))
            << Error(connection, NULL);
    }
    // Closes the connections before a TempTable declared earlier drops the table
    struct CloseAtEnd {
        OldFunctionsTest* test;
        ~CloseAtEnd() { test->CloseAll(); }
    };
    // The next error, through SQLError
    std::string Error(SQLHDBC connection, SQLHSTMT statement, SQLHENV environment = NULL) {
        SQLCHAR state[6] = {}, text[1000] = {};
        SQLINTEGER native = 0;
        SQLSMALLINT length = 0;
        if (!SQL_SUCCEEDED(SQLError(environment, connection, statement, state, &native, text, sizeof(text), &length))) return "";
        return std::string((char*)state) + " " + (char*)text;
    }
    int QueryInt(const std::string& sql) {
        SQLHSTMT query = AllocExtraStmt();
        SQLINTEGER value = -1;
        EXPECT_TRUE(SQL_SUCCEEDED(::SQLExecDirect(query, (SQLCHAR*)sql.c_str(), SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, query);
        if (SQL_SUCCEEDED(::SQLFetch(query))) ::SQLGetData(query, 1, SQL_C_SLONG, &value, 0, NULL);
        SQLFreeHandle(SQL_HANDLE_STMT, query);
        return value;
    }
    // The value of a key in the connection string
    static std::string FromConnectionString(std::string key) {
        const std::string conn = GetConnectionString();
        std::string upper = ";" + conn;
        for (char& c : upper) c = (char)toupper((unsigned char)c);
        const size_t at = upper.find(";" + key + "=");
        if (at == std::string::npos) return "";
        const size_t from = at + key.size() + 1;
        std::string value = conn.substr(from, conn.find(';', from) - from);
        if (value.size() > 1 && value[0] == '{') value = value.substr(1, value.size() - 2);
        return value;
    }
};

// ===== SQLAllocEnv, SQLError =====

TEST_F(OldFunctionsTest, AllocEnv) {
    SQLHENV other = NULL;
    ASSERT_EQ(SQLAllocEnv(&other), SQL_SUCCESS);
    ASSERT_NE(other, nullptr);
    EXPECT_NE(other, env);
    EXPECT_EQ(SQLFreeEnv(other), SQL_SUCCESS);
    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT 42 FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS) << Error(NULL, stmt);
    ASSERT_EQ(SQLFetch(stmt), SQL_SUCCESS);
    SQLINTEGER value = 0;
    EXPECT_EQ(SQLGetData(stmt, 1, SQL_C_SLONG, &value, 0, NULL), SQL_SUCCESS);
    EXPECT_EQ(value, 42);
}

// SQLError removes the error that it returns, and takes the one of the most specific handle
TEST_F(OldFunctionsTest, ErrorOfEachHandle) {
    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT * FROM ODBC_TEST_NOT_THERE", SQL_NTS), SQL_ERROR);
    ASSERT_EQ(SQLSetConnectOption(dbc, 31999, 0), SQL_ERROR);
    ASSERT_EQ(SQLTransact(env, NULL, 77), SQL_ERROR);

    SQLCHAR state[6] = {}, text[1000] = {};
    SQLINTEGER native = 0;
    SQLSMALLINT length = 0;
    ASSERT_EQ(SQLError(env, dbc, stmt, state, &native, text, sizeof(text), &length), SQL_SUCCESS);
    EXPECT_NE(strstr((char*)text, "ODBC_TEST_NOT_THERE"), nullptr) << text;
    EXPECT_EQ(native, -204);
    EXPECT_EQ((size_t)length, strlen((char*)text));

    native = 1;
    ASSERT_EQ(SQLError(env, dbc, stmt, state, &native, text, sizeof(text), &length), SQL_NO_DATA);
    EXPECT_STREQ((char*)state, "00000");
    EXPECT_STREQ((char*)text, "");
    EXPECT_EQ(length, 0);

    EXPECT_NE(Error(dbc, NULL, env), "");
    EXPECT_EQ(Error(dbc, NULL, env), "");
    EXPECT_NE(Error(NULL, NULL, env), "");
    EXPECT_EQ(Error(NULL, NULL, env), "");
}

TEST_F(OldFunctionsTest, ErrorIsCut) {
    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT * FROM ODBC_TEST_NOT_THERE", SQL_NTS), SQL_ERROR);
    SQLCHAR text[20];
    memset(text, 'x', sizeof(text));
    SQLSMALLINT length = 0;
    EXPECT_EQ(SQLError(env, dbc, stmt, NULL, NULL, text, 11, &length), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(strlen((char*)text), 10u);
    EXPECT_EQ(text[11], 'x');
    EXPECT_GT(length, 10);
}

// It wrote to null pointers when there was no error
TEST_F(OldFunctionsTest, ErrorWithoutBuffers) {
    EXPECT_EQ(SQLError(env, dbc, stmt, NULL, NULL, NULL, 0, NULL), SQL_NO_DATA);
    SQLCHAR text[2] = {'x', 'x'};
    EXPECT_EQ(SQLError(env, dbc, stmt, NULL, NULL, text, 0, NULL), SQL_NO_DATA);
    EXPECT_EQ(text[0], 'x') << "the buffer has no room";
    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT * FROM ODBC_TEST_NOT_THERE", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(SQLError(env, dbc, stmt, NULL, NULL, NULL, 0, NULL), SQL_SUCCESS_WITH_INFO);
}

// ===== SQLTransact =====

TEST_F(OldFunctionsTest, TransactEndsOneConnectionOrAll) {
    TempTable table(this, "ODBC_TEST_TRANSACT", "ID INTEGER");
    CloseAtEnd closeAtEnd{this};
    Connect(dbc2);
    if (HasFatalFailure()) return;
    for (SQLHDBC connection : {dbc, dbc2})
        ASSERT_EQ(SQLSetConnectOption(connection, SQL_AUTOCOMMIT, SQL_AUTOCOMMIT_OFF), SQL_SUCCESS) << Error(connection, NULL);
    // 1 through the first connection and 2 through the second one
    const auto insert = [&] {
        int id = 1;
        for (SQLHDBC connection : {dbc, dbc2}) {
            SQLHSTMT statement = NULL;
            ASSERT_EQ(SQLAllocStmt(connection, &statement), SQL_SUCCESS);
            std::string sql = "INSERT INTO ODBC_TEST_TRANSACT VALUES (" + std::to_string(id++) + ")";
            ASSERT_EQ(SQLExecDirect(statement, (SQLCHAR*)sql.data(), SQL_NTS), SQL_SUCCESS) << Error(NULL, statement);
            SQLFreeStmt(statement, SQL_DROP);
        }
    };
    const auto stored = [&] {
        Commit();
        return QueryInt("SELECT COALESCE(SUM(ID), 0) FROM ODBC_TEST_TRANSACT");
    };

    insert();
    EXPECT_EQ(stored(), 0);
    // With both handles it is only the connection
    ASSERT_EQ(SQLTransact(env, dbc, SQL_ROLLBACK), SQL_SUCCESS);
    ASSERT_EQ(SQLTransact(env, dbc2, SQL_COMMIT), SQL_SUCCESS);
    EXPECT_EQ(stored(), 2) << "the rollback of one connection must not reach the other";

    insert();
    ASSERT_EQ(SQLTransact(env, dbc, SQL_COMMIT), SQL_SUCCESS);
    EXPECT_EQ(stored(), 3) << "nor may the commit";
    ASSERT_EQ(SQLTransact(NULL, dbc2, SQL_ROLLBACK), SQL_SUCCESS);
    EXPECT_EQ(stored(), 3);

    insert();
    ASSERT_EQ(SQLTransact(env, NULL, SQL_COMMIT), SQL_SUCCESS);
    EXPECT_EQ(stored(), 6) << "without a connection it is every one of the environment";
    insert();
    ASSERT_EQ(SQLTransact(env, NULL, SQL_ROLLBACK), SQL_SUCCESS);
    EXPECT_EQ(stored(), 6);

    EXPECT_EQ(SQLTransact(NULL, NULL, SQL_COMMIT), SQL_INVALID_HANDLE);
}

// ===== Options =====

TEST_F(OldFunctionsTest, ConnectOptions) {
    SQLUINTEGER value = 99;
    ASSERT_EQ(SQLGetConnectOption(dbc, SQL_AUTOCOMMIT, &value), SQL_SUCCESS);
    EXPECT_EQ(value, (SQLUINTEGER)SQL_AUTOCOMMIT_ON);
    for (SQLUINTEGER wanted : {SQL_AUTOCOMMIT_OFF, SQL_AUTOCOMMIT_ON}) {
        ASSERT_EQ(SQLSetConnectOption(dbc, SQL_AUTOCOMMIT, wanted), SQL_SUCCESS);
        ASSERT_EQ(SQLGetConnectOption(dbc, SQL_AUTOCOMMIT, &value), SQL_SUCCESS);
        EXPECT_EQ(value, wanted);
    }
    for (SQLUINTEGER wanted : {SQL_TXN_SERIALIZABLE, SQL_TXN_READ_COMMITTED}) {
        ASSERT_EQ(SQLSetConnectOption(dbc, SQL_TXN_ISOLATION, wanted), SQL_SUCCESS) << Error(dbc, NULL);
        ASSERT_EQ(SQLGetConnectOption(dbc, SQL_TXN_ISOLATION, &value), SQL_SUCCESS);
        EXPECT_EQ(value, wanted);
    }
    // The only option that is text; the function has no length for it
    SQLCHAR database[SQL_MAX_OPTION_STRING_LENGTH + 1] = {};
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetConnectOption(dbc, SQL_CURRENT_QUALIFIER, database))) << Error(dbc, NULL);
    EXPECT_STRNE((char*)database, "");

    EXPECT_EQ(SQLGetConnectOption(dbc, 31999, &value), SQL_ERROR);
    EXPECT_NE(Error(dbc, NULL), "");
}

TEST_F(OldFunctionsTest, StatementOptions) {
    const struct { SQLUSMALLINT option; SQLULEN before, after; } options[] = {
        {SQL_MAX_ROWS, 0, 3},
        {SQL_MAX_LENGTH, 0, 100},
        {SQL_ROWSET_SIZE, 1, 7},
        {SQL_CURSOR_TYPE, SQL_CURSOR_FORWARD_ONLY, SQL_CURSOR_STATIC},
        {SQL_NOSCAN, SQL_NOSCAN_OFF, SQL_NOSCAN_ON},
    };
    for (const auto& o : options) {
        SCOPED_TRACE(o.option);
        SQLULEN value = 999;
        ASSERT_EQ(SQLGetStmtOption(stmt, o.option, &value), SQL_SUCCESS) << Error(NULL, stmt);
        EXPECT_EQ(value, o.before);
        ASSERT_EQ(SQLSetStmtOption(stmt, o.option, o.after), SQL_SUCCESS) << Error(NULL, stmt);
        ASSERT_EQ(SQLGetStmtOption(stmt, o.option, &value), SQL_SUCCESS);
        EXPECT_EQ(value, o.after);
    }
    SQLULEN value = 0;
    EXPECT_EQ(SQLGetStmtOption(stmt, 31999, &value), SQL_ERROR);

    ASSERT_EQ(SQLExecDirect(stmt, (SQLCHAR*)"SELECT RDB$FIELD_NAME FROM RDB$FIELDS", SQL_NTS), SQL_SUCCESS) << Error(NULL, stmt);
    int rows = 0;
    while (SQL_SUCCEEDED(SQLFetch(stmt))) ++rows;
    EXPECT_EQ(rows, 3) << "SQL_MAX_ROWS, and SQL_ROWSET_SIZE isn't for SQLFetch";
}

TEST_F(OldFunctionsTest, ScrollOptions) {
    const SQLRETURN CHANGED = SQL_SUCCESS_WITH_INFO;    // a static cursor instead
    const struct { SQLLEN keyset; SQLUSMALLINT rowset; SQLRETURN ret; SQLULEN cursor, keysetSize; } cases[] = {
        {SQL_SCROLL_FORWARD_ONLY, 5, SQL_SUCCESS, SQL_CURSOR_FORWARD_ONLY, 0},
        {SQL_SCROLL_STATIC, 6, SQL_SUCCESS, SQL_CURSOR_STATIC, 0},
        {SQL_SCROLL_KEYSET_DRIVEN, 7, CHANGED, SQL_CURSOR_STATIC, 0},
        {SQL_SCROLL_DYNAMIC, 8, CHANGED, SQL_CURSOR_STATIC, 0},
        {20, 9, CHANGED, SQL_CURSOR_STATIC, 20},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.keyset);
        SQLHSTMT statement = NULL;
        ASSERT_EQ(SQLAllocStmt(dbc, &statement), SQL_SUCCESS);
        EXPECT_EQ(SQLSetScrollOptions(statement, SQL_CONCUR_READ_ONLY, c.keyset, c.rowset), c.ret);
        if (c.ret == CHANGED) EXPECT_EQ(Error(NULL, statement).substr(0, 5), "01S02");
        SQLULEN value = 999;
        EXPECT_EQ(SQLGetStmtOption(statement, SQL_CURSOR_TYPE, &value), SQL_SUCCESS);
        EXPECT_EQ(value, c.cursor);
        EXPECT_EQ(SQLGetStmtOption(statement, SQL_CONCURRENCY, &value), SQL_SUCCESS);
        EXPECT_EQ(value, (SQLULEN)SQL_CONCUR_READ_ONLY);
        EXPECT_EQ(SQLGetStmtOption(statement, SQL_ROWSET_SIZE, &value), SQL_SUCCESS);
        EXPECT_EQ(value, c.rowset);
        EXPECT_EQ(SQLGetStmtOption(statement, SQL_KEYSET_SIZE, &value), SQL_SUCCESS);
        EXPECT_EQ(value, c.keysetSize);
        SQLFreeStmt(statement, SQL_DROP);
    }
    EXPECT_EQ(SQLSetScrollOptions(stmt, SQL_CONCUR_READ_ONLY, 3, 5), SQL_ERROR) << "a keyset smaller than the rowset";
    EXPECT_EQ(SQLSetScrollOptions(stmt, 99, SQL_SCROLL_STATIC, 5), SQL_ERROR) << "no such concurrency";
}

// ===== Parameters =====

TEST_F(OldFunctionsTest, BindParamAndSetParam) {
    TempTable table(this, "ODBC_TEST_SETPARAM", "ID INTEGER, TXT VARCHAR(20)");
    CloseAtEnd closeAtEnd{this};
    for (const bool old : {false, true}) {
        SCOPED_TRACE(old ? "SQLSetParam" : "SQLBindParam");
        const auto bind = old ? SQLSetParam : SQLBindParam;
        SQLINTEGER id = 0;
        SQLCHAR text[21] = {};
        SQLLEN idLength = 0, textLength = SQL_NTS;
        ASSERT_EQ(SQLPrepare(stmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_SETPARAM (ID, TXT) VALUES (?, ?)", SQL_NTS), SQL_SUCCESS) << Error(NULL, stmt);
        ASSERT_EQ(bind(stmt, 1, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, &idLength), SQL_SUCCESS) << Error(NULL, stmt);
        ASSERT_EQ(bind(stmt, 2, SQL_C_CHAR, SQL_VARCHAR, 20, 0, text, &textLength), SQL_SUCCESS) << Error(NULL, stmt);
        for (id = old ? 11 : 1; id % 10 < 4; ++id) {
            sprintf((char*)text, "text %d", (int)id);
            textLength = id % 10 == 1 ? SQL_NTS : id % 10 == 2 ? 4 : SQL_NULL_DATA;
            ASSERT_EQ(SQLExecute(stmt), SQL_SUCCESS) << Error(NULL, stmt);
        }
        const std::string from = "SELECT COUNT(*) FROM ODBC_TEST_SETPARAM WHERE ID = " + std::string(old ? "1" : "");
        EXPECT_EQ(QueryInt(from + "1 AND TXT = 'text ' || ID"), 1);
        EXPECT_EQ(QueryInt(from + "2 AND TXT = 'text'"), 1) << "a length";
        EXPECT_EQ(QueryInt(from + "3 AND TXT IS NULL"), 1);
        EXPECT_EQ(bind(stmt, 0, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, &idLength), SQL_ERROR) << "there is no parameter 0";
        SQLFreeStmt(stmt, SQL_CLOSE);
        SQLFreeStmt(stmt, SQL_RESET_PARAMS);
    }
}

// ===== SQLColAttributes =====

TEST_F(OldFunctionsTest, ColAttributes) {
    TempTable table(this, "ODBC_TEST_COLATTR", "ID INTEGER NOT NULL, PRICE NUMERIC(9,2)");
    CloseAtEnd closeAtEnd{this};
    ASSERT_EQ(SQLPrepare(stmt, (SQLCHAR*)"SELECT ID, PRICE AS COST FROM ODBC_TEST_COLATTR", SQL_NTS), SQL_SUCCESS) << Error(NULL, stmt);
    const struct { SQLUSMALLINT column, field; SQLLEN value; } numbers[] = {
        {1, SQL_COLUMN_COUNT, 2},
        {1, SQL_COLUMN_TYPE, SQL_INTEGER}, {2, SQL_COLUMN_TYPE, SQL_NUMERIC},
        {1, SQL_COLUMN_PRECISION, 10},     {2, SQL_COLUMN_PRECISION, 9},
        {1, SQL_COLUMN_SCALE, 0},          {2, SQL_COLUMN_SCALE, 2},
        {1, SQL_COLUMN_NULLABLE, SQL_NO_NULLS}, {2, SQL_COLUMN_NULLABLE, SQL_NULLABLE},
        {1, SQL_COLUMN_UNSIGNED, SQL_FALSE},
        {1, SQL_COLUMN_DISPLAY_SIZE, 11},
        {1, SQL_COLUMN_AUTO_INCREMENT, SQL_FALSE},
    };
    for (const auto& n : numbers) {
        SQLLEN value = -999;
        EXPECT_EQ(SQLColAttributes(stmt, n.column, n.field, NULL, 0, NULL, &value), SQL_SUCCESS) << Error(NULL, stmt);
        EXPECT_EQ(value, n.value) << "column " << n.column << ", field " << n.field;
    }
    SQLLEN length = 0;
    EXPECT_EQ(SQLColAttributes(stmt, 1, SQL_COLUMN_LENGTH, NULL, 0, NULL, &length), SQL_SUCCESS);
    EXPECT_GE(length, 4);
    const struct { SQLUSMALLINT column, field; const char* value; } texts[] = {
        {1, SQL_COLUMN_NAME, "ID"}, {2, SQL_COLUMN_NAME, "COST"}, {2, SQL_COLUMN_LABEL, "COST"},
        {1, SQL_COLUMN_TYPE_NAME, "INTEGER"}, {1, SQL_COLUMN_TABLE_NAME, "ODBC_TEST_COLATTR"},
    };
    for (const auto& t : texts) {
        SQLCHAR value[50] = {};
        SQLSMALLINT length = 0;
        EXPECT_EQ(SQLColAttributes(stmt, t.column, t.field, value, sizeof(value), &length, NULL), SQL_SUCCESS) << Error(NULL, stmt);
        EXPECT_STREQ((char*)value, t.value) << "column " << t.column << ", field " << t.field;
        EXPECT_EQ((size_t)length, strlen(t.value));
    }
    SQLLEN value = 0;
    EXPECT_EQ(SQLColAttributes(stmt, 3, SQL_COLUMN_TYPE, NULL, 0, NULL, &value), SQL_ERROR) << "there is no column 3";
}

// ===== A data source: SQLConnectW, SQLDataSources, SQLDrivers =====

// A data source with the settings of the connection string, but without user and password
class DataSource {
public:
    // Test processes that run at the same time share the registry of Windows, and
    // unixODBC remembers for some time what it has read
    static int number() { static int last = 0; return ++last; }
    const std::string name = "ODBC_TEST_" + std::to_string((long)PROCESS_ID) + "_" + std::to_string(number());
    bool created = true;

    explicit DataSource(const std::vector<std::pair<std::string, std::string>>& settings, const std::string& driver) {
#ifdef _WIN32
        // The program isn't linked with this library
        library = LoadLibraryA("odbccp32.dll");
        const auto writeSource = (decltype(&::SQLWriteDSNToIni))GetProcAddress(library, "SQLWriteDSNToIni");
        const auto write = (decltype(&::SQLWritePrivateProfileString))GetProcAddress(library, "SQLWritePrivateProfileString");
        created = writeSource && write && writeSource(name.c_str(), driver.c_str());
        for (const auto& s : settings)
            created = created && write(name.c_str(), s.first.c_str(), s.second.c_str(), "ODBC.INI");
#else
        const char* before = getenv("ODBCINI");
        hadFile = before != NULL;
        if (before) fileBefore = before;
        file = "odbc_test_source_" + name + ".ini";
        char folder[4096];
        if (getcwd(folder, sizeof(folder))) file = std::string(folder) + "/" + file;
        std::ofstream out(file);
        out << "[" << name << "]\nDriver=" << driver << "\n";
        for (const auto& s : settings) out << s.first << "=" << s.second << "\n";
        created = out.good();
        setenv("ODBCINI", file.c_str(), 1);
#endif
    }
    ~DataSource() {
#ifdef _WIN32
        const auto remove = (decltype(&::SQLRemoveDSNFromIni))GetProcAddress(library, "SQLRemoveDSNFromIni");
        if (remove) remove(name.c_str());
        FreeLibrary(library);
#else
        if (hadFile) setenv("ODBCINI", fileBefore.c_str(), 1); else unsetenv("ODBCINI");
        std::remove(file.c_str());
#endif
    }
private:
#ifdef _WIN32
    HMODULE library;
#else
    std::string file, fileBefore;
    bool hadFile;
#endif
};

class DataSourceTest : public OldFunctionsTest {
protected:
    std::unique_ptr<DataSource> source;

    void SetUp() override {
        if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        // First, because the driver reads ODBCINI when it creates an environment
        source.reset(new DataSource({{"Dbname", FromConnectionString("DATABASE")},
                                     {"CharacterSet", FromConnectionString("CHARSET")},
                                     {"Client", FromConnectionString("CLIENT")}},
                                    FromConnectionString("DRIVER")));
        ASSERT_TRUE(source->created);
        OldFunctionsTest::SetUp();
    }
    void TearDown() override {
        OldFunctionsTest::TearDown();
        source.reset();
    }
};

TEST_F(DataSourceTest, ConnectW) {
    const std::string user = FromConnectionString("UID"), password = FromConnectionString("PWD");
    if (user.empty() || password.empty()) GTEST_SKIP() << "the connection string has no user or password";
    typedef std::vector<SQLWCHAR> Wide;
    const auto len = [](const std::string& text) { return (SQLSMALLINT)text.size(); };
    ASSERT_EQ(SQLAllocConnect(env, &dbc2), SQL_SUCCESS);

    Wide name = ToSqlWchar("ODBC_TEST_NO_SOURCE"), uid = ToSqlWchar(user.c_str()), pwd = ToSqlWchar(password.c_str());
    EXPECT_EQ(SQLConnectW(dbc2, name.data(), SQL_NTS, uid.data(), SQL_NTS, pwd.data(), SQL_NTS), SQL_ERROR);
    EXPECT_NE(Error(dbc2, NULL), "");

    for (const bool lengths : {false, true}) {
        SCOPED_TRACE(lengths ? "lengths" : "terminated");
        // With a length, the text goes on after it
        const std::string more = lengths ? "more" : "";
        name = ToSqlWchar((source->name + more).c_str());
        uid = ToSqlWchar((user + more).c_str());
        pwd = ToSqlWchar((password + more).c_str());
        ASSERT_TRUE(SQL_SUCCEEDED(SQLConnectW(dbc2, name.data(), lengths ? len(source->name) : SQL_NTS, uid.data(), lengths ? len(user) : SQL_NTS,
                                              pwd.data(), lengths ? len(password) : SQL_NTS))) << Error(dbc2, NULL);
        SQLHSTMT statement = NULL;
        ASSERT_EQ(SQLAllocStmt(dbc2, &statement), SQL_SUCCESS);
        EXPECT_EQ(SQLExecDirect(statement, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS) << Error(NULL, statement);
        SQLFreeStmt(statement, SQL_DROP);
        EXPECT_EQ(SQLDisconnect(dbc2), SQL_SUCCESS);
    }
}

// The setting has the same name in a data source, and the connection string wins
TEST_F(DataSourceTest, ColumnCharset) {
#ifdef _WIN32
    if (GetACP() == 1251) GTEST_SKIP() << "the code page is that of the column";
    const bool always = false;
#else
    const bool always = true;
#endif
    source.reset();
    const std::string login = ";UID=" + FromConnectionString("UID") + ";PWD=" + FromConnectionString("PWD");
    const struct { const char* inSource; const char* inString; bool on; } cases[] = {
        {"", "", false}, {"N", "", false}, {"Y", "", true}, {"Y", ";COLUMNCHARSET=N", false}, {"N", ";COLUMNCHARSET=Y", true},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(std::string(c.inSource) + c.inString);
        source.reset(new DataSource({{"Dbname", FromConnectionString("DATABASE")}, {"CharacterSet", "NONE"},
                                     {"Client", FromConnectionString("CLIENT")}, {"ColumnCharset", c.inSource}}, FromConnectionString("DRIVER")));
        ASSERT_TRUE(source->created);
        // The driver reads ODBCINI when it creates an environment
        SQLHENV env2 = NULL;
        SQLHDBC connection = NULL;
        SQLHSTMT statement = NULL;
        ASSERT_EQ(SQLAllocEnv(&env2), SQL_SUCCESS);
        ASSERT_EQ(SQLAllocConnect(env2, &connection), SQL_SUCCESS);
        std::string text = "DSN=" + source->name + login + c.inString;
        const SQLRETURN connected = SQLDriverConnect(connection, NULL, (SQLCHAR*)&text[0], SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
        EXPECT_TRUE(SQL_SUCCEEDED(connected)) << Error(connection, NULL);
        if (SQL_SUCCEEDED(connected)) {
            EXPECT_EQ(SQLAllocStmt(connection, &statement), SQL_SUCCESS);
            EXPECT_EQ(SQLExecDirect(statement, (SQLCHAR*)"SELECT CAST(_WIN1251 x'C6' AS VARCHAR(5) CHARACTER SET WIN1251) FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS) << Error(NULL, statement);
            EXPECT_EQ(SQLFetch(statement), SQL_SUCCESS);
            SQLWCHAR value[11] = {};
            SQLLEN ind = 0;
            EXPECT_EQ(SQLGetData(statement, 1, SQL_C_WCHAR, value, sizeof(value), &ind), SQL_SUCCESS);
            if (c.on || always) EXPECT_EQ(value[0], 0x416); else EXPECT_NE(value[0], 0x416);
            SQLFreeStmt(statement, SQL_DROP);
            SQLDisconnect(connection);
        }
        SQLFreeConnect(connection);
        SQLFreeEnv(env2);
        source.reset();
    }
}

// The driver manager answers these two itself. The driver has them for programs that are
// linked with it, and lists something only on Windows. Everywhere the list must end.
TEST_F(DataSourceTest, DataSourcesAndDrivers) {
    typedef std::vector<std::string> List;
    const auto list = [&](auto function) {
        List names;
        SQLUSMALLINT direction = SQL_FETCH_FIRST;
        for (int i = 0; i < 1000; ++i, direction = SQL_FETCH_NEXT) {
            // A character of either function fits
            SQLWCHAR name[300] = {}, description[300] = {};
            SQLSMALLINT nameLength = 0, descriptionLength = 0;
            const SQLRETURN ret = function(direction, name, &nameLength, description, &descriptionLength);
            if (ret == SQL_NO_DATA) return names;
            EXPECT_EQ(ret, SQL_SUCCESS) << Error(NULL, NULL, env);
            if (!SQL_SUCCEEDED(ret)) return names;
            std::string text;
            for (int c = 0; c < nameLength; ++c) text += (char)(name[0] > 0xff ? ((char*)name)[c] : name[c]);
            EXPECT_FALSE(text.empty());
            EXPECT_GT(descriptionLength, 0);
            names.push_back(text);
        }
        ADD_FAILURE() << "the list doesn't end";
        return names;
    };
    const SQLSMALLINT SIZE = 300;
    const List sources = list([&](SQLUSMALLINT d, SQLWCHAR* n, SQLSMALLINT* nl, SQLWCHAR* t, SQLSMALLINT* tl) { return SQLDataSources(env, d, (SQLCHAR*)n, SIZE, nl, (SQLCHAR*)t, SIZE, tl); });
    const List sourcesW = list([&](SQLUSMALLINT d, SQLWCHAR* n, SQLSMALLINT* nl, SQLWCHAR* t, SQLSMALLINT* tl) { return SQLDataSourcesW(env, d, n, SIZE, nl, t, SIZE, tl); });
    const List drivers = list([&](SQLUSMALLINT d, SQLWCHAR* n, SQLSMALLINT* nl, SQLWCHAR* t, SQLSMALLINT* tl) { return SQLDrivers(env, d, (SQLCHAR*)n, SIZE, nl, (SQLCHAR*)t, SIZE, tl); });
    const List driversW = list([&](SQLUSMALLINT d, SQLWCHAR* n, SQLSMALLINT* nl, SQLWCHAR* t, SQLSMALLINT* tl) { return SQLDriversW(env, d, n, SIZE, nl, t, SIZE, tl); });
    EXPECT_EQ(driversW, drivers);
#ifdef _WIN32
    // Only this one: other test processes add and remove theirs meanwhile
    EXPECT_EQ(std::count(sources.begin(), sources.end(), source->name), 1);
    EXPECT_EQ(std::count(sourcesW.begin(), sourcesW.end(), source->name), 1);
    // The driver lists the drivers that are registered for the files *.fdb
    EXPECT_EQ(std::count(drivers.begin(), drivers.end(), FromConnectionString("DRIVER")), 1);
#else
    EXPECT_TRUE(sources.empty());
    EXPECT_TRUE(sourcesW.empty());
    EXPECT_TRUE(drivers.empty());
#endif
}
