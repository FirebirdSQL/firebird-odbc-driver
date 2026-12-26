// tests/test_network.cpp - what only happens with a server at the other end of a network
//
// The tests run if the connection string names a server, such as
// Database=localhost:/path/test.fdb. Most of them go through a small proxy in this
// program, which can cut the connection, stay silent, or deliver several packets at once.

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "test_helpers.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#else
#include <dlfcn.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define closesocket close
#endif

namespace {

using Clock = std::chrono::steady_clock;

double Since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

void Pause(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }

// The connection string in parts: before the database, server, port, path, after it
struct Target {
    std::string before, host, port = "3050", path, after;

    explicit Target(const std::string& conn) {
        std::string lower = conn;
        for (char& c : lower) c = (char)tolower((unsigned char)c);
        size_t start = std::string::npos;
        for (const char* key : {"database=", "dbname="})
            if (start == std::string::npos && (start = lower.find(key)) != std::string::npos) start += strlen(key);
        if (start == std::string::npos) return;
        const size_t end = (std::min)(conn.find(';', start), conn.size());
        before = conn.substr(0, start);
        after = conn.substr(end);
        std::string db = conn.substr(start, end - start);

        size_t hostEnd;
        char portMark = '/';
        if (db.compare(0, 7, "inet://") == 0) {     // inet://host:port/path
            db.erase(0, 7);
            hostEnd = db.find('/');
            portMark = ':';
        } else                                      // host/port:path
            hostEnd = db.find(':');
        if (hostEnd == std::string::npos || hostEnd < 2) return;    // a path, also C:\...
        host = db.substr(0, hostEnd);
        path = db.substr(hostEnd + 1);
        const size_t mark = host.find(portMark);
        if (mark != std::string::npos) {
            port = host.substr(mark + 1);
            host.erase(mark);
        }
        if (host.find('/') != std::string::npos) host.clear();
    }
    std::string With(const std::string& server, const std::string& serverPort) const {
        return before + server + "/" + serverPort + ":" + path + after;
    }
};

class Proxy {
public:
    enum Mode { Forward, Silent };

    Proxy(const Target& target, Mode mode) : target(target), mode(mode) {
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
        if (bind(listener, (sockaddr*)&address, sizeof(address)) || listen(listener, 5)
            || getsockname(listener, (sockaddr*)&address, &size)) return;
        port = std::to_string(ntohs(address.sin_port));
        threads.emplace_back([this] { Accept(); });
    }
    ~Proxy() {
        stop = true;
        for (size_t i = 0; i < threads.size(); ++i) threads[i].join();  // Accept is first and adds the others
        closesocket(listener);
    }

    // Ends all connections
    void Cut() { ++cuts; }

    std::string port;
    std::atomic<int> holdMs{0};     // collect for that long what goes to the server

private:
    static bool Readable(SOCKET s, int ms) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s, &set);
        timeval wait = {ms / 1000, (ms % 1000) * 1000};
        return select((int)s + 1, &set, nullptr, nullptr, &wait) > 0;
    }
    static void NoDelay(SOCKET s) {
        int on = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&on, sizeof(on));
    }
    void Accept() {
        while (!stop) {
            if (!Readable(listener, 20)) continue;
            SOCKET client = accept(listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            SOCKET server = INVALID_SOCKET;
            if (mode == Forward) {
                addrinfo hints = {}, *list = nullptr;
                hints.ai_socktype = SOCK_STREAM;
                if (getaddrinfo(target.host.c_str(), target.port.c_str(), &hints, &list) == 0)
                    for (addrinfo* a = list; a && server == INVALID_SOCKET; a = a->ai_next) {
                        server = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
                        if (server != INVALID_SOCKET && connect(server, a->ai_addr, (int)a->ai_addrlen)) {
                            closesocket(server);
                            server = INVALID_SOCKET;
                        }
                    }
                if (list) freeaddrinfo(list);
                if (server == INVALID_SOCKET) {
                    closesocket(client);
                    continue;
                }
                NoDelay(server);
            }
            NoDelay(client);
            threads.emplace_back([this, client, server] { Serve(client, server); });
        }
    }
    void Serve(SOCKET client, SOCKET server) {
        const int before = cuts;
        std::vector<char> buffer(65536), held;
        Clock::time_point heldSince;
        bool open = true;
        while (open && !stop && cuts == before) {
            if (Readable(client, 1)) {
                const int size = (int)recv(client, buffer.data(), (int)buffer.size(), 0);
                if (size <= 0) break;
                if (held.empty()) heldSince = Clock::now();
                held.insert(held.end(), buffer.data(), buffer.data() + size);
            }
            if (server == INVALID_SOCKET) {
                held.clear();
                continue;
            }
            if (!held.empty() && Since(heldSince) * 1000 >= holdMs) {
                open = Send(server, held.data(), held.size());
                held.clear();
            }
            if (open && Readable(server, 0)) {
                const int size = (int)recv(server, buffer.data(), (int)buffer.size(), 0);
                open = size > 0 && Send(client, buffer.data(), size);
            }
        }
        closesocket(client);
        if (server != INVALID_SOCKET) closesocket(server);
    }
    static bool Send(SOCKET s, const char* data, size_t size) {
#ifdef MSG_NOSIGNAL
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0;
#endif
        while (size) {
            const int sent = (int)send(s, data, (int)size, flags);
            if (sent <= 0) return false;
            data += sent;
            size -= sent;
        }
        return true;
    }

    Target target;
    Mode mode;
    SOCKET listener = INVALID_SOCKET;
    std::atomic<bool> stop{false};
    std::atomic<int> cuts{0};
    std::vector<std::thread> threads;
};

}  // namespace

class NetworkTest : public ::testing::Test {
protected:
    Target target{GetConnectionString()};
    std::unique_ptr<Proxy> proxy;
    SQLHENV env = SQL_NULL_HENV;
    SQLHDBC dbc = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;

    void SetUp() override {
        REQUIRE_FIREBIRD_CONNECTION();
        if (target.host.empty()) GTEST_SKIP() << "the connection string names no server";
#ifdef _WIN32
        WSADATA data;
        ASSERT_EQ(WSAStartup(MAKEWORD(2, 2), &data), 0);
#endif
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env), SQL_SUCCESS);
        ASSERT_EQ(SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0), SQL_SUCCESS);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc), SQL_SUCCESS);
    }
    void TearDown() override {
        if (stmt) SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        if (dbc) {
            SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_ROLLBACK);
            SQLDisconnect(dbc);
            SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        }
        if (env) SQLFreeHandle(SQL_HANDLE_ENV, env);
        proxy.reset();
#ifdef _WIN32
        if (env) WSACleanup();
#endif
    }

    SQLRETURN Connect(const std::string& conn) {
        return SQLDriverConnect(dbc, nullptr, (SQLCHAR*)conn.c_str(), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    }
    void ConnectThroughProxy() {
        proxy = std::make_unique<Proxy>(target, Proxy::Forward);
        ASSERT_FALSE(proxy->port.empty());
        ASSERT_TRUE(SQL_SUCCEEDED(Connect(target.With("127.0.0.1", proxy->port)))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
    }
    SQLRETURN Exec(const char* sql) { return SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS); }
    std::string Value(const char* sql) {
        char text[100] = "";
        if (!SQL_SUCCEEDED(Exec(sql)) || !SQL_SUCCEEDED(SQLFetch(stmt))) return GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLLEN ind = 0;
        SQLGetData(stmt, 1, SQL_C_CHAR, text, sizeof(text), &ind);
        SQLFreeStmt(stmt, SQL_CLOSE);
        return ind == SQL_NULL_DATA ? "null" : text;
    }
    // The connection is lost. Everything can be released, and the handle connects again.
    void CheckLostConnection() {
        EXPECT_EQ(Exec("SELECT 1 FROM RDB$DATABASE"), SQL_ERROR);
        SQLINTEGER dead = SQL_CD_FALSE;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetConnectAttr(dbc, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr)));
        EXPECT_EQ(dead, SQL_CD_TRUE);
        EXPECT_EQ(SQLFreeHandle(SQL_HANDLE_STMT, stmt), SQL_SUCCESS);
        stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDisconnect(dbc))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        ASSERT_TRUE(SQL_SUCCEEDED(Connect(target.With("127.0.0.1", proxy->port)))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
        EXPECT_EQ(Value("SELECT 7 FROM RDB$DATABASE"), "7");
    }
};

// ===== Connecting =====

TEST_F(NetworkTest, UsesTheNetwork) {
    ConnectThroughProxy();
    EXPECT_EQ(Value("SELECT SUBSTRING(RDB$GET_CONTEXT('SYSTEM', 'NETWORK_PROTOCOL') FROM 1 FOR 3) FROM RDB$DATABASE"), "TCP");
}

TEST_F(NetworkTest, WrongPassword) {
    Target wrong = target;
    wrong.after += ";PWD=not-the-password";     // the last one counts
    std::string conn = wrong.With(target.host, target.port);
    for (size_t at; (at = conn.find("PWD=masterkey")) != std::string::npos;) conn.erase(at, 13);
    const auto start = Clock::now();
    ASSERT_EQ(Connect(conn), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, dbc), "28000") << GetOdbcError(SQL_HANDLE_DBC, dbc);
    EXPECT_LT(Since(start), 20);
    // The handle can be used for another try
    EXPECT_TRUE(SQL_SUCCEEDED(Connect(GetConnectionString()))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
}

TEST_F(NetworkTest, NoServerAtThatPort) {
    // A port that was free a moment ago
    const std::string port = Proxy(target, Proxy::Silent).port;
    const auto start = Clock::now();
    ASSERT_EQ(Connect(target.With("127.0.0.1", port)), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, dbc), "08001") << GetOdbcError(SQL_HANDLE_DBC, dbc);
    EXPECT_LT(Since(start), 20);
}

TEST_F(NetworkTest, UnknownHost) {
    ASSERT_EQ(Connect(target.With("no-such-host.invalid", "3050")), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, dbc), "08001") << GetOdbcError(SQL_HANDLE_DBC, dbc);
}

TEST_F(NetworkTest, LoginTimeoutWithASilentServer) {
    proxy = std::make_unique<Proxy>(target, Proxy::Silent);
    ASSERT_EQ(SQLSetConnectAttr(dbc, SQL_ATTR_LOGIN_TIMEOUT, (SQLPOINTER)2, 0), SQL_SUCCESS);
    std::atomic<bool> returned{false};
    std::thread limit([&] {     // so that a failure doesn't hang
        for (int i = 0; i < 200 && !returned; ++i) Pause(0.1);
        proxy->Cut();
    });
    const auto start = Clock::now();
    const SQLRETURN ret = Connect(target.With("127.0.0.1", proxy->port));
    const double seconds = Since(start);
    returned = true;
    limit.join();
    EXPECT_EQ(ret, SQL_ERROR);
    EXPECT_GT(seconds, 1);
    EXPECT_LT(seconds, 15);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DBC, dbc).substr(0, 2), "08") << GetOdbcError(SQL_HANDLE_DBC, dbc);
}

TEST_F(NetworkTest, Compression) {
    const char* const compressed = "SELECT RDB$GET_CONTEXT('SYSTEM', 'WIRE_COMPRESSED') FROM RDB$DATABASE";
    for (const char* option : {"N", "Y"}) {
        Target with = target;
        with.after += std::string(";EnableWireCompression=") + option;
        ASSERT_TRUE(SQL_SUCCEEDED(Connect(with.With(target.host, target.port)))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
        if (GetServerMajorVersion(dbc) >= 4)
            EXPECT_EQ(Value(compressed), *option == 'Y' ? "TRUE" : "FALSE");
        // Long values in both directions
        const std::string text(8000, 'x');
        ASSERT_EQ(SQLPrepare(stmt, (SQLCHAR*)"SELECT CHAR_LENGTH(REPLACE(CAST(? AS VARCHAR(8000)), 'y', '')) FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLLEN size = SQL_NTS;
        ASSERT_EQ(SQLBindParameter(stmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 8000, 0, (SQLPOINTER)text.c_str(), 0, &size), SQL_SUCCESS);
        SQLINTEGER length = 0;
        if (SQL_SUCCEEDED(SQLExecute(stmt)) && SQL_SUCCEEDED(SQLFetch(stmt)))
            SQLGetData(stmt, 1, SQL_C_SLONG, &length, 0, nullptr);
        EXPECT_EQ(length, 8000) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDisconnect(dbc)));
    }
}

// ===== A lost connection =====

TEST_F(NetworkTest, LostBetweenTwoCalls) {
    ConnectThroughProxy();
    EXPECT_EQ(Value("SELECT 1 FROM RDB$DATABASE"), "1");
    proxy->Cut();
    Pause(0.2);
    ASSERT_EQ(Exec("SELECT 1 FROM RDB$DATABASE"), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "08S01") << GetOdbcError(SQL_HANDLE_STMT, stmt);
    CheckLostConnection();
}

TEST_F(NetworkTest, LostInATransaction) {
    ConnectThroughProxy();
    ASSERT_EQ(SQLSetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0), SQL_SUCCESS);
    EXPECT_EQ(Value("SELECT 1 FROM RDB$DATABASE"), "1");
    proxy->Cut();
    Pause(0.2);
    EXPECT_EQ(SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT), SQL_ERROR);
    CheckLostConnection();
}

TEST_F(NetworkTest, LostDuringAnExecution) {
    ConnectThroughProxy();
    std::thread cutter([&] { Pause(0.5); proxy->Cut(); });
    const auto start = Clock::now();
    // The server goes on with this for some seconds
    const SQLRETURN ret = Exec("EXECUTE BLOCK AS DECLARE T TIMESTAMP = 'NOW'; BEGIN "
                               "WHILE (DATEDIFF(SECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < 5) DO BEGIN END END");
    cutter.join();
    EXPECT_EQ(ret, SQL_ERROR);
    EXPECT_LT(Since(start), 4);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "08S01") << GetOdbcError(SQL_HANDLE_STMT, stmt);
    CheckLostConnection();
}

TEST_F(NetworkTest, LostDuringAFetch) {
    ConnectThroughProxy();
    ASSERT_EQ(Exec("SELECT CAST(A.RDB$FIELD_NAME AS CHAR(2000)) FROM RDB$FIELDS A CROSS JOIN RDB$FIELDS B CROSS JOIN RDB$FIELDS C"), SQL_SUCCESS)
        << GetOdbcError(SQL_HANDLE_STMT, stmt);
    ASSERT_EQ(SQLFetch(stmt), SQL_SUCCESS);
    proxy->Cut();
    SQLRETURN ret = SQL_SUCCESS;
    int rows = 0;
    while (SQL_SUCCEEDED(ret = SQLFetch(stmt)) && ++rows < 100000) {}   // some rows have already arrived
    EXPECT_EQ(ret, SQL_ERROR) << "after " << rows << " rows";
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "08S01") << GetOdbcError(SQL_HANDLE_STMT, stmt);
    SQLFreeStmt(stmt, SQL_CLOSE);
    CheckLostConnection();
}

// ===== A cancel that the server receives together with the execution =====
//
// Firebird 5.0.4 never answers such an execution (Firebird issue #9459). A busy server is
// enough for that, here the proxy delivers both together. So the driver must wait with the cancel.

class NetworkCancelTest : public NetworkTest {
protected:
    // An execution that takes one second, with a cancel after 20 ms
    void Check(bool withResultSet) {
        ConnectThroughProxy();
        typedef SQLRETURN (SQL_API *CancelFunction)(SQLHSTMT);
        SQLHSTMT driverStmt = stmt;
        CancelFunction cancel = &SQLCancel;
#ifndef _WIN32
        // unixODBC's own SQLCancel is not safe while the statement is used by another thread
        ASSERT_TRUE(SQL_SUCCEEDED(SQLGetInfo(dbc, SQL_DRIVER_HSTMT, &driverStmt, sizeof(driverStmt), nullptr)));
        Dl_info info;
        ASSERT_TRUE(dladdr(*(void**)driverStmt, &info));
        cancel = (CancelFunction)dlsym(dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD), "SQLCancel");
        ASSERT_TRUE(cancel);
#endif
        const std::string sql = std::string("EXECUTE BLOCK ") + (withResultSet ? "RETURNS (R INTEGER) " : "")
            + "AS DECLARE T TIMESTAMP = 'NOW'; BEGIN WHILE (DATEDIFF(MILLISECOND FROM T TO CAST('NOW' AS TIMESTAMP)) < 1000) DO BEGIN END "
            + (withResultSet ? "R = 1; SUSPEND; " : "") + "END";
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(SQLPrepare(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            proxy->holdMs = 100;
            std::atomic<bool> returned{false};
            std::thread canceller([&] {
                Pause(0.02);
                cancel(driverStmt);
                for (int n = 0; n < 100 && !returned; ++n) Pause(0.1);
                if (!returned) proxy->Cut();    // so that a failure doesn't hang
            });
            const auto start = Clock::now();
            SQLRETURN ret = SQLExecute(stmt);
            if (ret == SQL_SUCCESS && withResultSet) ret = SQLFetch(stmt);
            const double seconds = Since(start);
            returned = true;
            canceller.join();
            proxy->holdMs = 0;
            ASSERT_LT(seconds, 5) << "the execution was never answered";
            if (ret == SQL_ERROR)
                EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "HY008") << GetOdbcError(SQL_HANDLE_STMT, stmt);
            SQLFreeStmt(stmt, SQL_CLOSE);
            if (!withResultSet) EXPECT_EQ(ret, SQL_ERROR) << "the cancel was lost";
        }
        EXPECT_EQ(Value("SELECT 7 FROM RDB$DATABASE"), "7");
    }
};

TEST_F(NetworkCancelTest, Execution) { Check(false); }
TEST_F(NetworkCancelTest, ExecutionWithResultSet) { Check(true); }

// ===== Several clients at once =====

TEST_F(NetworkTest, SeveralClients) {
    ConnectThroughProxy();
    Exec("DROP TABLE ODBC_TEST_CLIENTS");
    ASSERT_TRUE(SQL_SUCCEEDED(Exec("CREATE TABLE ODBC_TEST_CLIENTS (CLIENT INTEGER, N INTEGER)"))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
    const int CLIENTS = 8, ROWS = 50;
    std::vector<std::thread> clients;
    std::mutex mutex;
    std::string errors;
    for (int c = 0; c < CLIENTS; ++c)
        clients.emplace_back([&, c] {
            SQLHDBC own = SQL_NULL_HDBC;
            SQLHSTMT insert = SQL_NULL_HSTMT;
            auto check = [&](SQLRETURN ret, SQLSMALLINT type, SQLHANDLE handle) {
                if (SQL_SUCCEEDED(ret)) return true;
                const std::string error = GetOdbcError(type, handle);
                std::lock_guard<std::mutex> lock(mutex);
                errors += error + "\n";
                return false;
            };
            SQLAllocHandle(SQL_HANDLE_DBC, env, &own);
            const std::string conn = GetConnectionString();
            if (check(SQLDriverConnect(own, nullptr, (SQLCHAR*)conn.c_str(), SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT), SQL_HANDLE_DBC, own)) {
                SQLAllocHandle(SQL_HANDLE_STMT, own, &insert);
                SQLINTEGER client = c, n = 0;
                SQLBindParameter(insert, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &client, 0, nullptr);
                SQLBindParameter(insert, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &n, 0, nullptr);
                bool ok = check(SQLPrepare(insert, (SQLCHAR*)"INSERT INTO ODBC_TEST_CLIENTS VALUES (?, ?)", SQL_NTS), SQL_HANDLE_STMT, insert);
                for (; ok && n < ROWS; ++n) ok = check(SQLExecute(insert), SQL_HANDLE_STMT, insert);
                SQLFreeHandle(SQL_HANDLE_STMT, insert);
                SQLDisconnect(own);
            }
            SQLFreeHandle(SQL_HANDLE_DBC, own);
        });
    for (auto& client : clients) client.join();
    EXPECT_EQ(errors, "");
    EXPECT_EQ(Value("SELECT COUNT(*) || ' ' || COUNT(DISTINCT CLIENT * 1000 + N) FROM ODBC_TEST_CLIENTS"),
              std::to_string(CLIENTS * ROWS) + " " + std::to_string(CLIENTS * ROWS));
    Exec("DROP TABLE ODBC_TEST_CLIENTS");
}
