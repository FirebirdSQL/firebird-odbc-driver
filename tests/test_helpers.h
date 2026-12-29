#pragma once

#include <gtest/gtest.h>
#include <cstdlib>
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include <string>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif
#include <sql.h>
#include <sqlext.h>

// Helper to get connection string from environment
inline std::string GetConnectionString() {
    const char* connStr = std::getenv("FIREBIRD_ODBC_CONNECTION");
    if (connStr == nullptr) {
        return "";
    }
    return std::string(connStr);
}

// Skip macro for tests that need a database connection
#define REQUIRE_FIREBIRD_CONNECTION()                                    \
    do {                                                                 \
        std::string connStr = GetConnectionString();                     \
        if (connStr.empty()) {                                           \
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";          \
        }                                                                \
    } while (0)

inline std::string ConnectionValue(const std::string& key) {
    auto upper = [](std::string s) {
        for (char& c : s)
            c = (char)toupper((unsigned char)c);
        return s;
    };
    const std::string all = ";" + GetConnectionString() + ";";
    const size_t at = upper(all).find(";" + key + "=");
    if (at == std::string::npos)
        return "";
    const size_t begin = at + key.size() + 2;
    return all.substr(begin, all.find(';', begin) - begin);
}

// Finds the driver DLL next to the test executable.
inline std::string FindDriverLibrary() {
    if (const char* dll = std::getenv("FIREBIRD_ODBC_TEST_DLL"))
        return dll;
#ifdef _WIN32
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    dir.erase(dir.find_last_of("\\/") + 1);
    std::string config = dir.substr(0, dir.size() - 1);
    config = config.substr(config.find_last_of("\\/") + 1);
    for (const std::string& candidate : {
             dir + "FirebirdODBC.dll",
             dir + "..\\FirebirdODBC.dll",
             dir + "..\\..\\" + config + "\\FirebirdODBC.dll" }) {
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;
    }
#else
    for (const char* candidate : {
             "./libOdbcFb.so", "../libOdbcFb.so", "../../libOdbcFb.so",
             "./OdbcFb.so", "../OdbcFb.so" }) {
        FILE* f = fopen(candidate, "r");
        if (f) { fclose(f); return candidate; }
    }
#endif
    return std::string();
}

// Get ODBC error message from a handle
inline std::string GetOdbcError(SQLSMALLINT handleType, SQLHANDLE handle) {
    SQLCHAR sqlState[6] = {};
    SQLCHAR message[SQL_MAX_MESSAGE_LENGTH] = {};
    SQLINTEGER nativeError = 0;
    SQLSMALLINT messageLength = 0;

    SQLRETURN ret = SQLGetDiagRec(handleType, handle, 1, sqlState, &nativeError,
                                  message, sizeof(message), &messageLength);
    if (SQL_SUCCEEDED(ret)) {
        return std::string("[") + (char*)sqlState + "] " + (char*)message;
    }
    return "(no error info)";
}

// Get SQLSTATE from a handle
inline std::string GetSqlState(SQLSMALLINT handleType, SQLHANDLE handle) {
    SQLCHAR sqlState[6] = {};
    SQLCHAR message[SQL_MAX_MESSAGE_LENGTH] = {};
    SQLINTEGER nativeError = 0;
    SQLSMALLINT messageLength = 0;

    SQLRETURN ret = SQLGetDiagRec(handleType, handle, 1, sqlState, &nativeError,
                                  message, sizeof(message), &messageLength);
    if (SQL_SUCCEEDED(ret)) {
        return std::string((char*)sqlState);
    }
    return "";
}

// Convert an ASCII C-string to a null-terminated SQLWCHAR vector. Cannot use
// L"..." literals — sizeof(wchar_t) != sizeof(SQLWCHAR) on Linux.
inline std::vector<SQLWCHAR> ToSqlWchar(const char* s) {
    std::vector<SQLWCHAR> out;
    while (*s) {
        out.push_back((SQLWCHAR)(unsigned char)*s++);
    }
    out.push_back(0);
    return out;
}

// Convert a null-terminated SQLWCHAR string to a narrow std::string (low byte
// only, so ASCII round-trips correctly; non-ASCII is lossy but these helpers
// are for tests, not production data).
inline std::string FromSqlWchar(const SQLWCHAR* s) {
    std::string out;
    if (!s) return out;
    while (*s) {
        out.push_back((char)(*s & 0xFF));
        ++s;
    }
    return out;
}

// Length of a null-terminated SQLWCHAR string, in SQLWCHAR units.
inline size_t SqlWcharLen(const SQLWCHAR* s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) ++n;
    return n;
}

// The length that a function returns for a text that was cut. The driver manager of Windows
// calls the ...W function of the driver and then does not convert this length from UTF-16.
inline bool IsLengthOfCutText(long length, long expected) {
#ifdef _WIN32
    if (length == expected * (long)sizeof(SQLWCHAR)) return true;
#endif
    return length == expected;
}

// A function of the driver itself, for what a driver manager answers without asking it.
// driverHandle comes from SQLGetInfo(SQL_DRIVER_HSTMT) and the like. It is an object with
// virtual functions, so its first pointer leads into the driver.
template <typename Function>
Function DriverFunction(void* driverHandle, const char* name) {
#ifdef _WIN32
    HMODULE library = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            *(LPCSTR*)driverHandle, &library))
        return NULL;
    return (Function)GetProcAddress(library, name);
#else
    Dl_info info;
    if (!dladdr(*(void**)driverHandle, &info)) return NULL;
    void* library = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
    return library ? (Function)dlsym(library, name) : NULL;
#endif
}

// Base test fixture: ODBC environment + connection + auto-cleanup
class OdbcConnectedTest : public ::testing::Test {
public:
    SQLHENV hEnv = SQL_NULL_HENV;
    SQLHDBC hDbc = SQL_NULL_HDBC;
    SQLHSTMT hStmt = SQL_NULL_HSTMT;

    void SetUp() override {
        std::string connStr = GetConnectionString();
        if (connStr.empty()) {
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        }

        SQLRETURN ret;

        ret = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate ENV handle";

        ret = SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)odbcVersion, 0);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to set ODBC version";

        ret = SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate DBC handle";

        SQLCHAR outConnStr[1024];
        SQLSMALLINT outConnStrLen;
        ret = SQLDriverConnect(hDbc, NULL,
                               (SQLCHAR*)connStr.c_str(), SQL_NTS,
                               outConnStr, sizeof(outConnStr), &outConnStrLen,
                               SQL_DRIVER_NOPROMPT);
        ASSERT_TRUE(SQL_SUCCEEDED(ret))
            << "Failed to connect: " << GetOdbcError(SQL_HANDLE_DBC, hDbc);

        ret = SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate STMT handle";
    }

    void TearDown() override {
        if (hStmt != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            hStmt = SQL_NULL_HSTMT;
        }
        if (hDbc != SQL_NULL_HDBC) {
            SQLDisconnect(hDbc);
            SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
            hDbc = SQL_NULL_HDBC;
        }
        if (hEnv != SQL_NULL_HENV) {
            SQLFreeHandle(SQL_HANDLE_ENV, hEnv);
            hEnv = SQL_NULL_HENV;
        }
    }

    // Allocate a fresh statement handle (frees the previous one)
    void ReallocStmt() {
        if (hStmt != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            hStmt = SQL_NULL_HSTMT;
        }
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate statement";
    }

    // Allocate a second statement handle on the same connection
    SQLHSTMT AllocExtraStmt() {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt);
        EXPECT_TRUE(SQL_SUCCEEDED(ret)) << "Failed to allocate extra statement";
        return stmt;
    }

    // Execute SQL, ignoring errors (for DROP TABLE IF EXISTS patterns)
    void ExecIgnoreError(const char* sql) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt);
        SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    }

    int odbcVersion = SQL_OV_ODBC3;     // a test for ODBC 3.8 sets 380 before SetUp

    // Execute SQL and assert success
    void ExecDirect(const char* sql) {
        SQLRETURN ret = SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS);
        ASSERT_TRUE(SQL_SUCCEEDED(ret))
            << "SQL failed: " << sql << "\n"
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    // Commit the current transaction
    void Commit() {
        SQLRETURN ret = SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_COMMIT);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Commit failed";
    }

    // Rollback the current transaction
    void Rollback() {
        SQLRETURN ret = SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        ASSERT_TRUE(SQL_SUCCEEDED(ret)) << "Rollback failed";
    }
};

// RAII guard to create + drop a temporary table 
class TempTable {
public:
    TempTable(OdbcConnectedTest* test, const char* name, const char* columns)
        : test_(test), name_(name) {
        // Drop if exists (may fail, that's fine)
        std::string dropSql = "DROP TABLE " + name_;
        test_->ExecIgnoreError(dropSql.c_str());
        test_->Commit();
        test_->ReallocStmt();

        // Create
        std::string createSql = "CREATE TABLE " + name_ + " (" + columns + ")";
        test_->ExecDirect(createSql.c_str());
        test_->Commit();
        test_->ReallocStmt();
    }

    ~TempTable() {
        // Best-effort cleanup
        std::string dropSql = "DROP TABLE " + name_;
        test_->ExecIgnoreError(dropSql.c_str());
        // Commit the drop (ignore errors)
        SQLEndTran(SQL_HANDLE_DBC, test_->hDbc, SQL_COMMIT);
    }

private:
    OdbcConnectedTest* test_;
    std::string name_;
};

// True if the server is reached over a network, false with the embedded engine
inline bool IsOverNetwork(SQLHDBC hDbc) {
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    SQLCHAR protocol[40] = {};
    SQLLEN ind = SQL_NULL_DATA;
    SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt);
    if (SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)"SELECT RDB$GET_CONTEXT('SYSTEM', 'NETWORK_PROTOCOL') FROM RDB$DATABASE", SQL_NTS))
        && SQL_SUCCEEDED(SQLFetch(stmt)))
        SQLGetData(stmt, 1, SQL_C_CHAR, protocol, sizeof(protocol), &ind);
    SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    return ind != SQL_NULL_DATA;
}

// Returns the Firebird server major version number (e.g. 5 for Firebird 5.x, 6 for 6.x)
// via SQL_DBMS_VER which returns strings like "05.00.0001683" or "06.00.0001884".
inline int GetServerMajorVersion(SQLHDBC hDbc) {
    SQLCHAR version[32] = {};
    SQLSMALLINT len = 0;
    SQLGetInfo(hDbc, SQL_DBMS_VER, version, sizeof(version), &len);
    return std::atoi((char*)version);
}
