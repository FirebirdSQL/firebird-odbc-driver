// tests/test_reconnect.cpp - a connection handle that is used again after SQLDisconnect
//
// The driver manager of Windows uses the driver's connection object again then. unixODBC
// and iODBC make a new one, so elsewhere these tests call the driver itself.

#include "test_helpers.h"
#include <cctype>
#include <cstring>
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace {

struct Driver {
#ifdef _WIN32
#define DRIVER_FUNCTION(name) decltype(&::name) name = &::name;
#else
#define DRIVER_FUNCTION(name) decltype(&::name) name = nullptr;
#endif
#define DRIVER_FUNCTIONS \
    DRIVER_FUNCTION(SQLAllocHandle) DRIVER_FUNCTION(SQLFreeHandle) DRIVER_FUNCTION(SQLSetEnvAttr) \
    DRIVER_FUNCTION(SQLSetConnectAttr) DRIVER_FUNCTION(SQLGetConnectAttr) DRIVER_FUNCTION(SQLDriverConnect) \
    DRIVER_FUNCTION(SQLConnect) DRIVER_FUNCTION(SQLBrowseConnect) DRIVER_FUNCTION(SQLDisconnect) DRIVER_FUNCTION(SQLEndTran) \
    DRIVER_FUNCTION(SQLExecDirect) DRIVER_FUNCTION(SQLFetch) DRIVER_FUNCTION(SQLGetData) DRIVER_FUNCTION(SQLGetDiagRec)
    DRIVER_FUNCTIONS
#undef DRIVER_FUNCTION

    // stmt is a handle of the driver manager
    bool Load(SQLHDBC hDbc, SQLHSTMT stmt) {
#ifndef _WIN32
        // The driver's handle is an object with virtual functions, so its first pointer
        // leads into the driver's library
        if (!SQL_SUCCEEDED(::SQLGetInfo(hDbc, SQL_DRIVER_HSTMT, &stmt, sizeof(stmt), nullptr)) || !stmt) return false;
        Dl_info info;
        if (!dladdr(*(void**)stmt, &info)) return false;
        void* library = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        if (!library) return false;
#define DRIVER_FUNCTION(name) if (!(name = (decltype(name))dlsym(library, #name))) return false;
        DRIVER_FUNCTIONS
#undef DRIVER_FUNCTION
#endif
        return true;
    }
};

}  // namespace

class ReconnectTest : public OdbcConnectedTest {
protected:
    Driver driver;
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;
    std::string base = GetConnectionString() + ";";

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (IsSkipped()) return;
        ASSERT_TRUE(driver.Load(hDbc, hStmt));
        // Only one connection at a time, so that this also works with an embedded server
        ReallocStmt();
        ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env), SQL_SUCCESS);
        ASSERT_EQ(driver.SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0), SQL_SUCCESS);
        NewHandle();
    }

    void TearDown() override {
        if (dbc) {
            Disconnect();
            driver.SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        }
        if (env) driver.SQLFreeHandle(SQL_HANDLE_ENV, env);
        OdbcConnectedTest::TearDown();
    }

    void NewHandle() {
        if (dbc) {
            Disconnect();
            driver.SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        }
        dbc = SQL_NULL_HDBC;
        ASSERT_EQ(driver.SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc), SQL_SUCCESS);
    }

    std::string Error(SQLSMALLINT type, SQLHANDLE handle) {
        SQLCHAR state[6] = "", text[500] = "";
        SQLINTEGER native = 0;
        SQLSMALLINT length = 0;
        driver.SQLGetDiagRec(type, handle, 1, state, &native, text, sizeof(text), &length);
        return std::string((char*)state) + " " + (char*)text;
    }

    bool Connect(const std::string& settings) {
        return SQL_SUCCEEDED(driver.SQLDriverConnect(dbc, nullptr, (SQLCHAR*)settings.c_str(), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT));
    }

    void Disconnect() {
        driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_ROLLBACK);
        driver.SQLDisconnect(dbc);
    }

    // The first value of the result, or the SQLSTATE
    std::string Run(const std::string& sql, bool result = true) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        if (driver.SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt) != SQL_SUCCESS) return "no statement";
        char text[300] = "";
        SQLLEN ind = 0;
        SQLRETURN rc = driver.SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        if (result && SQL_SUCCEEDED(rc)) rc = driver.SQLFetch(stmt);
        if (result && SQL_SUCCEEDED(rc)) rc = driver.SQLGetData(stmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
        const std::string value = SQL_SUCCEEDED(rc) ? text : Error(SQL_HANDLE_STMT, stmt).substr(0, 5);
        driver.SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return value;
    }

    // What the settings change
    std::string State() {
        return Run("SELECT CURRENT_USER || ' role ' || CURRENT_ROLE || ' charset ' || A.MON$CHARACTER_SET_ID || ' readonly ' || T.MON$READ_ONLY || "
                   "' timeout ' || T.MON$LOCK_TIMEOUT FROM MON$ATTACHMENTS A, MON$TRANSACTIONS T "
                   "WHERE A.MON$ATTACHMENT_ID = CURRENT_CONNECTION AND T.MON$TRANSACTION_ID = CURRENT_TRANSACTION") +
               " quotes " + Run("SELECT \"A\" FROM (SELECT 'column' AS A FROM RDB$DATABASE)");
    }

    // The settings of the test's connection string without that one
    static std::string Without(std::string settings, const std::string& name) {
        for (size_t start = 0; start < settings.size();) {
            size_t end = settings.find(';', start);
            end = end == std::string::npos ? settings.size() : end + 1;
            std::string key = settings.substr(start, settings.find('=', start) - start);
            for (char& c : key) c = (char)toupper((unsigned char)c);
            if (key == name) settings.erase(start, end - start); else start = end;
        }
        return settings;
    }
};

// A setting that is not given has its default, whatever the last connection had
TEST_F(ReconnectTest, SettingsOfTheLastConnectionAreGone) {
    ASSERT_TRUE(Connect(base)) << Error(SQL_HANDLE_DBC, dbc);
    Run("CREATE ROLE ODBC_TEST_ROLE", false);      // may exist
    const std::string user = Run("SELECT CURRENT_USER FROM RDB$DATABASE");
    Run("GRANT ODBC_TEST_ROLE TO \"" + user + "\"", false);
    driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT);
    const std::string plain = Without(base, "CHARSET");
    NewHandle();
    ASSERT_TRUE(Connect(plain)) << Error(SQL_HANDLE_DBC, dbc);
    const std::string expected = State();
    for (const char* setting : {"CHARSET=WIN1251", "ROLE=ODBC_TEST_ROLE", "READONLY=Y", "NOWAIT=Y", "LOCKTIMEOUT=7", "DIALECT=1"}) {
        SCOPED_TRACE(setting);
        NewHandle();
        ASSERT_TRUE(Connect(plain + setting + ";")) << Error(SQL_HANDLE_DBC, dbc);
        EXPECT_NE(State(), expected) << "the setting has no effect";
        Disconnect();
        ASSERT_TRUE(Connect(plain)) << Error(SQL_HANDLE_DBC, dbc);
        EXPECT_EQ(State(), expected);
    }
    Run("DROP ROLE ODBC_TEST_ROLE", false);
    driver.SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT);
}

TEST_F(ReconnectTest, UserAndPasswordAreGone) {
    std::string without = Without(Without(Without(Without(base, "UID"), "PWD"), "USER"), "PASSWORD");
    const bool connects = Connect(without);
    const std::string expected = connects ? Run("SELECT CURRENT_USER FROM RDB$DATABASE") : "";
    NewHandle();
    ASSERT_TRUE(Connect(base)) << Error(SQL_HANDLE_DBC, dbc);
    Disconnect();
    ASSERT_EQ(Connect(without), connects);
    if (connects) EXPECT_EQ(Run("SELECT CURRENT_USER FROM RDB$DATABASE"), expected);
}

// The worst of them: the next database was dropped as well
TEST_F(ReconnectTest, DropDatabaseIsOnlyForOneConnection) {
    std::string database;
    for (const char* name : {"DATABASE=", "DBNAME="}) {
        const std::string rest = Without(base, std::string(name, strlen(name) - 1));
        if (rest.size() == base.size()) continue;
        size_t start = 0;
        while (base.compare(start, 1, rest, start, 1) == 0) ++start;
        const size_t value = base.find('=', start) + 1;
        database = base.substr(value, base.find(';', value) - value);
    }
    ASSERT_NE(database, "");
    const std::string settings = Without(Without(base, "DATABASE"), "DBNAME");
    const std::string first = database + ".reconnect1", second = database + ".reconnect2";
    for (const std::string& name : {first, second}) {
        NewHandle();
        if (!Connect(settings + "CREATE_DB=" + name + ";")) GTEST_SKIP() << "Can't create a database: " << Error(SQL_HANDLE_DBC, dbc);
    }
    NewHandle();
    ASSERT_TRUE(Connect(settings + "DROP_DB=" + first + ";")) << Error(SQL_HANDLE_DBC, dbc);
    EXPECT_NE(Run("SELECT 1 FROM RDB$DATABASE"), "1");      // there is no database, but this must not crash
    Disconnect();
    EXPECT_FALSE(Connect(settings + "DATABASE=" + first + ";"));
    EXPECT_TRUE(Connect(settings + "DATABASE=" + second + ";")) << Error(SQL_HANDLE_DBC, dbc);
    EXPECT_EQ(Run("SELECT 1 FROM RDB$DATABASE"), "1");
    NewHandle();
    EXPECT_TRUE(Connect(settings + "DATABASE=" + second + ";")) << "It was dropped: " << Error(SQL_HANDLE_DBC, dbc);
    NewHandle();
    Connect(settings + "DROP_DB=" + second + ";");
}

// CREATE_DB made the next connection create a database that does not exist
TEST_F(ReconnectTest, CreateDatabaseIsOnlyForOneConnection) {
    const std::string settings = Without(Without(base, "DATABASE"), "DBNAME");
    ASSERT_TRUE(Connect(base)) << Error(SQL_HANDLE_DBC, dbc);
    const std::string database = Run("SELECT MON$DATABASE_NAME FROM MON$DATABASE") + ".reconnect3";
    NewHandle();
    if (!Connect(settings + "CREATE_DB=" + database + ";")) GTEST_SKIP() << "Can't create a database: " << Error(SQL_HANDLE_DBC, dbc);
    Disconnect();
    EXPECT_FALSE(Connect(settings + "DATABASE=" + database + "x;"));
    if (::testing::Test::HasFailure()) {
        NewHandle();
        Connect(settings + "DROP_DB=" + database + "x;");
    }
    NewHandle();
    EXPECT_TRUE(Connect(settings + "DROP_DB=" + database + ";")) << Error(SQL_HANDLE_DBC, dbc);
}

// The path and the other values were written into the text of CREATE DATABASE as they were
TEST_F(ReconnectTest, NewDatabaseWithAnApostropheInItsPath) {
    const std::string settings = Without(Without(Without(base, "DATABASE"), "DBNAME"), "CHARSET");
    ASSERT_TRUE(Connect(base)) << Error(SQL_HANDLE_DBC, dbc);
    const std::string path = Run("SELECT MON$DATABASE_NAME FROM MON$DATABASE") + ".reconnect";
    NewHandle();
    if (!Connect(settings + "CREATE_DB=" + path + "4;")) GTEST_SKIP() << "Can't create a database: " << Error(SQL_HANDLE_DBC, dbc);
    NewHandle();
    EXPECT_TRUE(Connect(settings + "DROP_DB=" + path + "4;")) << Error(SQL_HANDLE_DBC, dbc);

    const std::string database = path + "'5";
    NewHandle();
    EXPECT_FALSE(Connect(settings + "PageSize=16384 x;CREATE_DB=" + database + ";"));
    NewHandle();
    ASSERT_TRUE(Connect(settings + "CHARSET=UTF8;PageSize=16384;CREATE_DB=" + database + ";")) << Error(SQL_HANDLE_DBC, dbc);
    EXPECT_EQ(Run("SELECT MON$PAGE_SIZE FROM MON$DATABASE"), "16384");
    EXPECT_EQ(Run("SELECT TRIM(RDB$CHARACTER_SET_NAME) FROM RDB$DATABASE"), "UTF8");
    NewHandle();
    EXPECT_TRUE(Connect(settings + "DROP_DB=" + database + ";")) << Error(SQL_HANDLE_DBC, dbc);

    // The embedded engine does not check the password; a server refuses it
    const std::string anonymous = Without(Without(settings, "PWD"), "PASSWORD") + "PWD={it's wrong};";
    NewHandle();
    if (Connect(anonymous + "CREATE_DB=" + database + ";")) {
        NewHandle();
        EXPECT_TRUE(Connect(settings + "DROP_DB=" + database + ";")) << Error(SQL_HANDLE_DBC, dbc);
    } else {
        EXPECT_NE(Error(SQL_HANDLE_DBC, dbc).find("28000"), std::string::npos) << Error(SQL_HANDLE_DBC, dbc);
    }
}

// SQLConnect took the database and everything else from the last connection
TEST_F(ReconnectTest, UnknownDataSourceDoesNotConnect) {
    ASSERT_TRUE(Connect(base)) << Error(SQL_HANDLE_DBC, dbc);
    Disconnect();
    EXPECT_EQ(driver.SQLConnect(dbc, (SQLCHAR*)"ODBC_TEST_NO_SUCH_DSN", SQL_NTS, (SQLCHAR*)"SYSDBA", SQL_NTS, (SQLCHAR*)"masterkey", SQL_NTS), SQL_ERROR);
    EXPECT_FALSE(Connect("Driver={x};"));
}

// These belong to the handle, not to the connection
TEST_F(ReconnectTest, AttributesStay) {
    ASSERT_EQ(driver.SQLSetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    ASSERT_EQ(driver.SQLSetConnectAttr(dbc, SQL_ATTR_TXN_ISOLATION, (SQLPOINTER)SQL_TXN_SERIALIZABLE, 0), SQL_SUCCESS);
    ASSERT_EQ(driver.SQLSetConnectAttr(dbc, SQL_ATTR_LOGIN_TIMEOUT, (SQLPOINTER)20, 0), SQL_SUCCESS);
    for (int i = 0; i < 3; ++i) {
        SCOPED_TRACE(i);
        ASSERT_TRUE(Connect(base + (i == 1 ? "TIMEOUT=30;" : ""))) << Error(SQL_HANDLE_DBC, dbc);
        SQLUINTEGER value = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(driver.SQLGetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, &value, 0, nullptr)));
        EXPECT_EQ(value, SQL_AUTOCOMMIT_OFF);
        EXPECT_TRUE(SQL_SUCCEEDED(driver.SQLGetConnectAttr(dbc, SQL_ATTR_TXN_ISOLATION, &value, 0, nullptr)));
        EXPECT_EQ(value, (SQLUINTEGER)SQL_TXN_SERIALIZABLE);
        Disconnect();
    }
}

#ifndef _WIN32      // the driver manager of Windows refuses an unknown data source itself
TEST_F(ReconnectTest, BrowseConnectStartsAgain) {
    ASSERT_TRUE(Connect(base + "ROLE=OLDROLE;")) << Error(SQL_HANDLE_DBC, dbc);
    for (int i = 0; i < 2; ++i) {
        SCOPED_TRACE(i);
        Disconnect();
        SQLCHAR text[500] = "";
        SQLSMALLINT length = 0;
        ASSERT_EQ(driver.SQLBrowseConnect(dbc, (SQLCHAR*)"DSN=ODBC_TEST_NO_SUCH_DSN", SQL_NTS, text, sizeof(text), &length), SQL_NEED_DATA);
        EXPECT_STREQ((char*)text, "*ROLE=?*CHARSET=?;UID=?;PWD=?");
        // An answer keeps what was given before
        ASSERT_EQ(driver.SQLBrowseConnect(dbc, (SQLCHAR*)"UID=A;PWD=B", SQL_NTS, text, sizeof(text), &length), SQL_NEED_DATA);
        EXPECT_STREQ((char*)text, "DBNAME=?");
        EXPECT_EQ(driver.SQLBrowseConnect(dbc, (SQLCHAR*)"DBNAME=/no/such/database", SQL_NTS, text, sizeof(text), &length), SQL_ERROR);
        EXPECT_NE(std::string((char*)text).find("DSN=ODBC_TEST_NO_SUCH_DSN"), std::string::npos) << text;
        EXPECT_NE(std::string((char*)text).find("UID=A;PWD=B"), std::string::npos) << text;
    }
}
#endif
