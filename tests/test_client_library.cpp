// tests/test_client_library.cpp — CLIENT= library loading rules (issue #20, option A)
//
// Verifies that:
//  - a relative CLIENT= path is found in the application's folder,
//  - or, as in earlier versions, from the current directory,
//  - an absolute path keeps working,
//  - a bare library name keeps working,
//  - a library that lacks the required entry point produces an error (not a crash).

#include "test_helpers.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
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

std::filesystem::path ApplicationFolder()
{
#ifdef _WIN32
    char module[MAX_PATH] = {};
    GetModuleFileNameA(NULL, module, MAX_PATH);
    return std::filesystem::path(module).parent_path();
#else
    char module[4096] = {};
    const ssize_t length = readlink("/proc/self/exe", module, sizeof(module) - 1);
    return std::filesystem::path(std::string(module, length > 0 ? length : 0)).parent_path();
#endif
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

TEST_F(ClientLibraryTest, MissingRelativeLibraryIsReported)
{
    const ConnString conn(baseConnStr);
    const Attempt a = AttemptConnect(conn.WithClient("no-such-folder/fbclient.dll"));
    EXPECT_FALSE(SQL_SUCCEEDED(a.ret));
    EXPECT_NE(a.message.find("no-such-folder"), std::string::npos) << a.message;
}

TEST_F(ClientLibraryTest, RelativePathStartsAtTheApplicationFolder)
{
    const std::filesystem::path client = ConnString(baseConnStr).ClientValue();
    if (client.empty())
        GTEST_SKIP() << "no CLIENT in connection string";
    std::error_code error;
    const auto relative = std::filesystem::relative(client, ApplicationFolder(), error);
    if (error || relative.empty() || !relative.has_parent_path())
        GTEST_SKIP() << "the client cannot be reached by a relative path";

    // From a current directory where the relative path means nothing.
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(previous.root_path());
    const Attempt a = AttemptConnect(ConnString(baseConnStr).WithClient(relative.string()));
    std::filesystem::current_path(previous);

    EXPECT_TRUE(SQL_SUCCEEDED(a.ret)) << relative << ": " << a.message;
}

TEST_F(ClientLibraryTest, RelativePathIsStillLoadedFromTheCurrentDirectory)
{
    const std::filesystem::path client = ConnString(baseConnStr).ClientValue();
    if (client.empty() || !client.has_parent_path())
        GTEST_SKIP() << "no absolute CLIENT in connection string";

    std::filesystem::path relative = std::filesystem::path(".") / client.filename();
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(client.parent_path());
    const Attempt a = AttemptConnect(
        ConnString(baseConnStr).WithClient(relative.make_preferred().string()));
    std::filesystem::current_path(previous);

    // As in earlier versions, the library is loaded. An embedded engine may
    // still fail to find its plugins when the client was loaded this way.
    EXPECT_EQ(a.message.find("failed to load"), std::string::npos) << a.message;
}

TEST_F(ClientLibraryTest, DriveWithoutFolderIsRejected)
{
#ifndef _WIN32
    GTEST_SKIP() << "Windows drive letters";
#endif
    const Attempt a = AttemptConnect(ConnString(baseConnStr).WithClient("C:fbclient.dll"));
    EXPECT_FALSE(SQL_SUCCEEDED(a.ret));
    EXPECT_NE(a.message.find("no folder"), std::string::npos) << a.message;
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
        // The library does not exist, so it must be reported under the name
        // it was given, not under one in the application's folder.
        const Attempt a = AttemptConnect(conn.WithClient(path));
        EXPECT_FALSE(SQL_SUCCEEDED(a.ret));
        EXPECT_NE(a.message.find(std::string("'") + path + "' failed to load"), std::string::npos)
            << path << ": " << a.message;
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
    // A system library that is always present and is no Firebird client.
#ifdef _WIN32
    char sysDir[MAX_PATH];
    const UINT n = GetSystemDirectoryA(sysDir, MAX_PATH);
    ASSERT_GT(n, 0u);
    const std::string library = std::string(sysDir) + "\\kernel32.dll";
#elif defined(__APPLE__)
    const std::string library = "/usr/lib/libSystem.B.dylib";
#else
    const std::string library = "libm.so.6";
#endif

    const Attempt a = AttemptConnect(ConnString(baseConnStr).WithClient(library));

    EXPECT_FALSE(SQL_SUCCEEDED(a.ret))
        << "a library without the OOAPI entry point must not connect";
    EXPECT_NE(a.message.find("does not export"), std::string::npos)
        << "expected a clear 'does not export' error: " << a.message;
}
