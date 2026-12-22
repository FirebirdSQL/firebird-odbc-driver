// tests/test_client_library.cpp — CLIENT= library loading rules (issue #20, option A)
//
// Verifies that:
//  - a relative CLIENT= path is rejected with a clear ODBC error,
//  - an absolute path keeps working,
//  - a bare library name keeps working,
//  - a library that lacks the required entry point produces an error (not a crash).

#include "test_helpers.h"

#include <cctype>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

// Splits a connection string into "key=value" tokens, honouring braced values
// such as Driver={Firebird ODBC Driver (Debug)}.
class ConnString
{
public:
    explicit ConnString(const std::string& conn) : conn_(conn) {}

    // Rebuilds the string with the CLIENT= attribute replaced by `client`
    // (appended at the end if it was not present).
    std::string WithClient(const std::string& client) const
    {
        std::string out;
        size_t i = 0;
        while (i < conn_.size())
        {
            const std::string token = NextToken(i);
            if (KeyOf(token) == "CLIENT")
                continue;
            if (!out.empty())
                out += ';';
            out += token;
        }
        if (!out.empty())
            out += ';';
        out += "CLIENT=";
        out += client;
        return out;
    }

    // Returns the current CLIENT= value, or "" if absent.
    std::string ClientValue() const
    {
        size_t i = 0;
        while (i < conn_.size())
        {
            const std::string token = NextToken(i);
            if (KeyOf(token) == "CLIENT")
                return ValueOf(token);
        }
        return "";
    }

private:
    const std::string& conn_;

    std::string NextToken(size_t& i) const
    {
        const size_t start = i;
        bool inBrace = false;
        while (i < conn_.size())
        {
            const char c = conn_[i];
            if (c == '{') inBrace = true;
            else if (c == '}') inBrace = false;
            else if (c == ';' && !inBrace) break;
            ++i;
        }
        const std::string token = conn_.substr(start, i - start);
        if (i < conn_.size())
            ++i; // skip the ';'
        return token;
    }

    static std::string KeyOf(const std::string& token)
    {
        const size_t eq = token.find('=');
        std::string key = (eq == std::string::npos) ? token : token.substr(0, eq);
        size_t b = 0;
        while (b < key.size() && (key[b] == ' ' || key[b] == '\t')) ++b;
        size_t e = key.size();
        while (e > b && (key[e - 1] == ' ' || key[e - 1] == '\t')) --e;
        key = key.substr(b, e - b);
        for (auto& c : key)
            c = (char)std::toupper((unsigned char)c);
        return key;
    }

    static std::string ValueOf(const std::string& token)
    {
        const size_t eq = token.find('=');
        if (eq == std::string::npos)
            return "";
        return token.substr(eq + 1);
    }
};

struct Attempt
{
    SQLRETURN ret = SQL_ERROR;
    std::string sqlState;
    std::string message;
};

// Connects with fresh handles and returns the result plus diagnostics.
Attempt AttemptConnect(const std::string& conn)
{
    Attempt a;
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;

    SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
    SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
    SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc);

    SQLCHAR out[1024];
    SQLSMALLINT outLen = 0;
    a.ret = SQLDriverConnect(dbc, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS,
                             out, sizeof(out), &outLen, SQL_DRIVER_NOPROMPT);
    if (!SQL_SUCCEEDED(a.ret))
    {
        a.sqlState = GetSqlState(SQL_HANDLE_DBC, dbc);
        a.message = GetOdbcError(SQL_HANDLE_DBC, dbc);
    }
    else
    {
        SQLDisconnect(dbc);
    }

    SQLFreeHandle(SQL_HANDLE_DBC, dbc);
    SQLFreeHandle(SQL_HANDLE_ENV, env);
    return a;
}

} // namespace

class ClientLibraryTest : public ::testing::Test
{
protected:
    std::string baseConnStr;

    void SetUp() override
    {
        baseConnStr = GetConnectionString();
        if (baseConnStr.empty())
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
    }
};

TEST_F(ClientLibraryTest, RelativePathIsRejected)
{
    const char* relatives[] = {
        "../fbclient.dll",
        "sub/fbclient.dll",
#ifdef _WIN32
        // On Unix a backslash or a colon is an ordinary file name character.
        "..\\fbclient.dll",
        "sub\\fbclient.dll",
        "C:fbclient.dll",
        "\\fbclient.dll",
#endif
    };

    const ConnString conn(baseConnStr);
    for (const char* rel : relatives)
    {
        const Attempt a = AttemptConnect(conn.WithClient(rel));
        EXPECT_FALSE(SQL_SUCCEEDED(a.ret))
            << "relative path should be rejected: " << rel;
        EXPECT_NE(a.message.find("relative path"), std::string::npos)
            << "expected a clear 'relative path' error for '" << rel
            << "': " << a.message;
    }
}

TEST_F(ClientLibraryTest, NetworkPathIsNotTreatedAsRelative)
{
#ifndef _WIN32
    GTEST_SKIP() << "Windows network paths";
#endif
    const char* paths[] = {
        "\\\\localhost\\no-such-share\\fbclient.dll",
        "//localhost/no-such-share/fbclient.dll",
    };

    const ConnString conn(baseConnStr);
    for (const char* path : paths)
    {
        // The library does not exist: loading may fail or fall back, but the
        // path itself must not be refused as relative.
        const Attempt a = AttemptConnect(conn.WithClient(path));
        EXPECT_EQ(a.message.find("relative path"), std::string::npos)
            << "absolute network path refused: " << path << ": " << a.message;
    }
}

TEST_F(ClientLibraryTest, AbsolutePathStillConnects)
{
    // The environment already provides an absolute CLIENT= path; connecting
    // with it must keep working.
    const Attempt a = AttemptConnect(baseConnStr);
    EXPECT_TRUE(SQL_SUCCEEDED(a.ret)) << a.message;
}

TEST_F(ClientLibraryTest, BareLibraryNameStillConnects)
{
#ifdef _WIN32
    const ConnString conn(baseConnStr);
    const std::string client = conn.ClientValue();
    if (client.empty())
        GTEST_SKIP() << "no CLIENT in connection string";

    // Put the directory of the configured (absolute) fbclient on PATH so the
    // bare name resolves exactly as it would for a normally installed client.
    const size_t slash = client.find_last_of("\\/");
    const std::string dir =
        (slash == std::string::npos) ? client : client.substr(0, slash);

    const char* oldPath = std::getenv("PATH");
    const std::string newPath = dir + ";" + (oldPath ? oldPath : "");
    SetEnvironmentVariableA("PATH", newPath.c_str());

    const Attempt a = AttemptConnect(conn.WithClient("fbclient.dll"));

    SetEnvironmentVariableA("PATH", oldPath ? oldPath : "");

    EXPECT_TRUE(SQL_SUCCEEDED(a.ret))
        << "bare library name should be found via PATH: " << a.message;
#else
    GTEST_SKIP() << "bare-name PATH search regression is Windows-only";
#endif
}

TEST_F(ClientLibraryTest, LibraryWithoutRequiredSymbolsFails)
{
#ifdef _WIN32
    // kernel32.dll is always present and never exports fb_get_master_interface.
    char sysDir[MAX_PATH];
    const UINT n = GetSystemDirectoryA(sysDir, MAX_PATH);
    ASSERT_GT(n, 0u);

    const ConnString conn(baseConnStr);
    const std::string dll = std::string(sysDir) + "\\kernel32.dll";
    const Attempt a = AttemptConnect(conn.WithClient(dll));

    EXPECT_FALSE(SQL_SUCCEEDED(a.ret))
        << "a library without the OOAPI entry point must not connect";
    EXPECT_NE(a.message.find("does not export"), std::string::npos)
        << "expected a clear 'does not export' error: " << a.message;
#else
    GTEST_SKIP() << "required-entry-point regression is Windows-only";
#endif
}
