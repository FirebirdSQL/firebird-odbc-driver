// tests/test_threads.cpp - Several threads use the driver at the same time.
//
// ODBC lets every thread have its own connection, and several threads share one
// connection, each with its own statement. The tests check the results of every
// thread. Built with -Sanitizer Tsan they also find accesses without a lock.

#include "test_helpers.h"
#include <atomic>
#include <functional>
#include <thread>

class ThreadTest : public OdbcConnectedTest {
protected:
    enum { THREADS = 6 };

    // Runs work(thread) in all threads, which start together
    static void InThreads(const std::function<void(int)>& work, int count = THREADS) {
        std::atomic<int> ready(0);
        std::vector<std::thread> threads;
        for (int t = 0; t < count; ++t)
            threads.emplace_back([&, t] {
                ++ready;
                while (ready < count) std::this_thread::yield();
                work(t);
            });
        for (auto& thread : threads) thread.join();
    }

    static bool Connect(SQLHENV env, SQLHDBC& dbc, const std::string& options = "") {
        dbc = SQL_NULL_HDBC;
        if (!SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc))) {
            ADD_FAILURE() << GetOdbcError(SQL_HANDLE_ENV, env);
            return false;
        }
        const std::string conn = GetConnectionString() + options;
        if (!SQL_SUCCEEDED(SQLDriverConnect(dbc, NULL, (SQLCHAR*)conn.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT))) {
            ADD_FAILURE() << GetOdbcError(SQL_HANDLE_DBC, dbc);
            SQLFreeHandle(SQL_HANDLE_DBC, dbc);
            return false;
        }
        return true;
    }
    static void Disconnect(SQLHDBC dbc) {
        EXPECT_TRUE(SQL_SUCCEEDED(SQLDisconnect(dbc))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLFreeHandle(SQL_HANDLE_DBC, dbc)));
    }

    // Parameters, several rows, numbers and text; every value belongs to one thread
    static void Query(SQLHDBC dbc, int thread, int rounds) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        SQLINTEGER number = 0;
        SQLCHAR text[40];
        SQLLEN textLength = SQL_NTS;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLPrepare(stmt, (SQLCHAR*)"SELECT FIRST 5 CAST(? AS INTEGER) + 1, CAST(? AS VARCHAR(40)) || '!' FROM RDB$FIELDS", SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLBindParameter(stmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &number, 0, NULL);
        SQLBindParameter(stmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 40, 0, text, sizeof(text), &textLength);
        for (int i = 0; i < rounds && !HasFailure(); ++i) {
            number = thread * 1000 + i;
            const std::string value = "thread " + std::to_string(number);
            strcpy((char*)text, value.c_str());
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(stmt))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            int rows = 0;
            while (SQL_SUCCEEDED(SQLFetch(stmt))) {
                SQLINTEGER got = -1;
                SQLCHAR gotText[60] = {};
                SQLGetData(stmt, 1, SQL_C_SLONG, &got, 0, NULL);
                SQLGetData(stmt, 2, SQL_C_CHAR, gotText, sizeof(gotText), NULL);
                EXPECT_EQ(got, number + 1);
                EXPECT_EQ(std::string((char*)gotText), value + "!");
                ++rows;
            }
            EXPECT_EQ(rows, 5) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            SQLFreeStmt(stmt, SQL_CLOSE);
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    }
};

// ===== Each thread with its own connection =====

TEST_F(ThreadTest, OwnEnvironments) {
    InThreads([](int t) {
        for (int i = 0; i < 5; ++i) {
            SQLHENV env = SQL_NULL_HENV;
            SQLHDBC dbc;
            ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env)));
            SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
            if (Connect(env, dbc)) {
                Query(dbc, t, 3);
                Disconnect(dbc);
            }
            SQLFreeHandle(SQL_HANDLE_ENV, env);
        }
    });
}

TEST_F(ThreadTest, ConnectAndDisconnectInOneEnvironment) {
    InThreads([this](int t) {
        for (int i = 0; i < 8; ++i) {
            SQLHDBC dbc;
            if (!Connect(hEnv, dbc)) return;
            Query(dbc, t, 2);
            Disconnect(dbc);
        }
    });
}

// With SAFETHREAD=N the driver doesn't lock a connection, so each needs a thread of its own.
// The first statement of such a connection followed a null pointer (#364).
TEST_F(ThreadTest, EachValueOfSafeThread) {
    for (const char* option : {";SAFETHREAD=N", ";SAFETHREAD=Y"}) {
        SCOPED_TRACE(option);
        InThreads([&](int t) {
            for (int i = 0; i < 4 && !HasFailure(); ++i) {
                SQLHDBC dbc;
                if (!Connect(hEnv, dbc, option)) return;
                Query(dbc, t, 3);
                Disconnect(dbc);
            }
        });
    }
}

// Also when the first call isn't a query
TEST_F(ThreadTest, FirstCallsWithoutSafeThread) {
    const std::function<SQLRETURN(SQLHDBC, SQLHSTMT)> calls[] = {
        [](SQLHDBC dbc, SQLHSTMT) {
            SQLCHAR text[50];
            SQLINTEGER length = 0;
            return SQLNativeSql(dbc, (SQLCHAR*)"SELECT 1 FROM RDB$DATABASE", SQL_NTS, text, sizeof(text), &length);
        },
        [](SQLHDBC, SQLHSTMT stmt) { return SQLExecDirect(stmt, (SQLCHAR*)"SET TRANSACTION READ WRITE RESERVING RDB$DATABASE FOR SHARED READ", SQL_NTS); },
        [](SQLHDBC, SQLHSTMT stmt) { return SQLTables(stmt, NULL, 0, NULL, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, NULL, 0); },
        [](SQLHDBC, SQLHSTMT stmt) { return SQLGetTypeInfo(stmt, SQL_INTEGER); },
        [](SQLHDBC dbc, SQLHSTMT) { return SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT); },
    };
    int number = 0;
    for (const auto& call : calls) {
        SCOPED_TRACE(number++);
        SQLHDBC dbc;
        ASSERT_TRUE(Connect(hEnv, dbc, ";SAFETHREAD=N"));
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt)));
        EXPECT_TRUE(SQL_SUCCEEDED(call(dbc, stmt))) << GetOdbcError(SQL_HANDLE_STMT, stmt) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        Disconnect(dbc);
    }
}

// The first connection loads the client library and the last one frees it
TEST_F(ThreadTest, WithoutAnotherConnection) {
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    hStmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDisconnect(hDbc)));
    InThreads([this](int t) {
        for (int i = 0; i < 8; ++i) {
            SQLHDBC dbc;
            if (!Connect(hEnv, dbc)) return;
            Query(dbc, t, 1);
            Disconnect(dbc);
        }
    });
    SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
    hDbc = SQL_NULL_HDBC;
}

// ===== One connection for all threads =====

// Without the connection of the other tests: these are the first ones of the process.
// The client library of Firebird 3 for Windows isn't safe for threads then.
class FirstConnectionsTest : public ThreadTest {
protected:
    void SetUp() override {
        if (GetConnectionString().empty()) GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetEnvAttr(hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0)));
    }
};

TEST_F(FirstConnectionsTest, ConnectAndQueryAtTheSameTime) {
    InThreads([this](int t) {
        SQLHDBC dbc;
        if (!Connect(hEnv, dbc)) return;
        Query(dbc, t, 3);
        Disconnect(dbc);
    });
}

TEST_F(ThreadTest, StatementsOfOneConnection) {
    InThreads([this](int t) { Query(hDbc, t, 40); });
}

TEST_F(ThreadTest, HandlesOfOneConnection) {
    InThreads([this](int) {
        for (int i = 0; i < 100; ++i) {
            SQLHSTMT stmts[3] = {};
            SQLHDESC desc = SQL_NULL_HDESC;
            for (auto& stmt : stmts) ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt)));
            EXPECT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DESC, hDbc, &desc)));
            SQLFreeHandle(SQL_HANDLE_DESC, desc);
            for (auto& stmt : stmts) EXPECT_TRUE(SQL_SUCCEEDED(SQLFreeHandle(SQL_HANDLE_STMT, stmt)));
        }
    });
}

TEST_F(ThreadTest, ErrorsBelongToTheirStatement) {
    InThreads([this](int t) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt)));
        const std::string table = "NO_TABLE_" + std::to_string(t);
        for (int i = 0; i < 30; ++i) {
            EXPECT_EQ(SQLExecDirect(stmt, (SQLCHAR*)("SELECT * FROM " + table).c_str(), SQL_NTS), SQL_ERROR);
            EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, stmt), "42S02");
            EXPECT_NE(GetOdbcError(SQL_HANDLE_STMT, stmt).find(table), std::string::npos);
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    });
}

TEST_F(ThreadTest, CatalogAndInformation) {
    InThreads([this](int t) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt)));
        for (int i = 0; i < 15; ++i) {
            SQLCHAR text[200];
            SQLUSMALLINT supported[SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];
            const SQLRETURN ret = (t + i) % 3 == 0 ? SQLTables(stmt, NULL, 0, NULL, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, NULL, 0)
                                : (t + i) % 3 == 1 ? SQLColumns(stmt, NULL, 0, NULL, 0, (SQLCHAR*)"RDB$DATABASE", SQL_NTS, NULL, 0)
                                                   : SQLGetTypeInfo(stmt, SQL_ALL_TYPES);
            ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            EXPECT_TRUE(SQL_SUCCEEDED(SQLFetch(stmt)));
            SQLFreeStmt(stmt, SQL_CLOSE);
            EXPECT_TRUE(SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DBMS_VER, text, sizeof(text), NULL)));
            EXPECT_TRUE(SQL_SUCCEEDED(SQLGetFunctions(hDbc, SQL_API_ODBC3_ALL_FUNCTIONS, supported)));
            EXPECT_TRUE(SQL_SUCCEEDED(SQLNativeSql(hDbc, (SQLCHAR*)"SELECT {fn UCASE('a')} FROM RDB$DATABASE", SQL_NTS, text, sizeof(text), NULL)));
            EXPECT_EQ(std::string((char*)text).find("{fn"), std::string::npos);
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    });
}

TEST_F(ThreadTest, InsertsOfOneConnection) {
    TempTable table(this, "ODBC_TEST_THREADS", "T INTEGER, N INTEGER");
    ReallocStmt();
    const int ROWS = 60;
    InThreads([&](int t) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &stmt)));
        SQLINTEGER thread = t, n = 0;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(stmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_THREADS VALUES (?, ?)", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLBindParameter(stmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &thread, 0, NULL);
        SQLBindParameter(stmt, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &n, 0, NULL);
        for (; n < ROWS; ++n) {
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(stmt))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            SQLLEN count = 0;
            SQLRowCount(stmt, &count);
            EXPECT_EQ(count, 1);
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
    });
    ExecDirect("SELECT COUNT(*), COUNT(DISTINCT T * 1000 + N) FROM ODBC_TEST_THREADS");
    SQLINTEGER rows = 0, different = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &rows, 0, NULL);
    SQLGetData(hStmt, 2, SQL_C_SLONG, &different, 0, NULL);
    EXPECT_EQ(rows, THREADS * ROWS);
    EXPECT_EQ(different, THREADS * ROWS);
    ReallocStmt();
}

// ===== Transactions =====

// SQLEndTran for the environment ends the transactions of all its connections
TEST_F(ThreadTest, CommitOfTheEnvironment) {
    TempTable table(this, "ODBC_TEST_THREADS", "T INTEGER, N INTEGER");
    ReallocStmt();
    const int ROWS = 20;
    InThreads([&](int t) {
        SQLHDBC dbc;
        if (!Connect(hEnv, dbc)) return;
        SQLSetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0);
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt)));
        for (int n = 0; n < ROWS; ++n) {
            const std::string sql = "INSERT INTO ODBC_TEST_THREADS VALUES (" + std::to_string(t) + ", " + std::to_string(n) + ")";
            EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, stmt);
            EXPECT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT))) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        Disconnect(dbc);
    });
    EXPECT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_ENV, hEnv, SQL_COMMIT))) << GetOdbcError(SQL_HANDLE_ENV, hEnv);
    ExecDirect("SELECT COUNT(*) FROM ODBC_TEST_THREADS");
    SQLINTEGER rows = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQLGetData(hStmt, 1, SQL_C_SLONG, &rows, 0, NULL);
    EXPECT_EQ(rows, THREADS * ROWS);
    ReallocStmt();
}

TEST_F(ThreadTest, EnvironmentCommitsWhileOthersConnect) {
#ifdef _WIN32
    // SQLEndTran holds the driver manager's lock of the environment and waits for a
    // connection, SQLDriverConnect holds the connection and waits for the environment
    GTEST_SKIP() << "The driver manager of Windows has a deadlock here, without calling the driver";
#endif
    std::atomic<int> running(THREADS - 1);
    InThreads([&](int t) {
        if (t == 0) {
            while (running)
                EXPECT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_ENV, hEnv, SQL_COMMIT))) << GetOdbcError(SQL_HANDLE_ENV, hEnv);
            return;
        }
        for (int i = 0; i < 6; ++i) {
            SQLHDBC dbc;
            if (!Connect(hEnv, dbc)) break;
            Disconnect(dbc);
        }
        --running;
    });
}

// Driver managers end the transactions of an environment one connection at a time,
// so this calls the driver itself. The failed connection must not harm the other one.
TEST_F(ThreadTest, CommitOfTheEnvironmentAfterAFailedConnection) {
    SQLHENV env = SQL_NULL_HENV;
    if (!SQL_SUCCEEDED(SQLGetInfo(hDbc, SQL_DRIVER_HENV, &env, sizeof(env), NULL)) || !env)
        GTEST_SKIP() << "the driver's handle is not available";
    typedef SQLRETURN (SQL_API *EndTran)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT);
    const EndTran endTran = DriverFunction<EndTran>(env, "SQLEndTran");
    ASSERT_TRUE(endTran != NULL);

    SQLHDBC failed = SQL_NULL_HDBC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &failed)));
    std::string wrong = GetConnectionString();
    const size_t at = wrong.find("Database=");
    ASSERT_NE(at, std::string::npos);
    wrong.replace(at, wrong.find(';', at) - at, "Database=/no/such/database");
    EXPECT_EQ(SQLDriverConnect(failed, NULL, (SQLCHAR*)wrong.c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT), SQL_ERROR);
    EXPECT_EQ(endTran(SQL_HANDLE_ENV, env, SQL_COMMIT), SQL_SUCCESS);
    SQLFreeHandle(SQL_HANDLE_DBC, failed);
    ExecDirect("SELECT 1 FROM RDB$DATABASE");
}
