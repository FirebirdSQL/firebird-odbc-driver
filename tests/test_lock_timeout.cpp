// tests/test_lock_timeout.cpp — issue #62: LOCKTIMEOUT / NOWAIT transactions
//
// Two independent connections contend for the same row. The holder keeps its
// transaction open; the contender runs its update while the row is locked.
// Every contended execution is bounded: if the contender is still blocked when
// the deadline expires, the holder rolls back from the main thread so the
// worker is released and the test fails without hanging.

#include "test_helpers.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

const char* const kLockTable = "ODBC_TEST_LOCK_TIMEOUT";
const char* const kBlockedUpdate =
    "UPDATE ODBC_TEST_LOCK_TIMEOUT SET VAL = 'contender' WHERE ID = 1";
const char* const kHoldingUpdate =
    "UPDATE ODBC_TEST_LOCK_TIMEOUT SET VAL = 'blocker' WHERE ID = 1";

std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return text;
}

std::string AddConnectionAttribute(const std::string& base,
                                   const std::string& attribute) {
    std::string result = base;
    while (!result.empty() && result.back() == ';') {
        result.pop_back();
    }
    result += ';';
    result += attribute;
    return result;
}

struct ExecOutcome {
    SQLRETURN ret = SQL_ERROR;
    std::string state;
    std::string message;
    long long elapsedMs = 0;

    bool Succeeded() const { return SQL_SUCCEEDED(ret); }
};

ExecOutcome ExecDirectTimed(SQLHSTMT stmt, const char* sql) {
    ExecOutcome outcome;
    const auto start = std::chrono::steady_clock::now();
    outcome.ret = SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS);
    const auto end = std::chrono::steady_clock::now();
    outcome.elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(end - start)
            .count();
    outcome.state = GetSqlState(SQL_HANDLE_STMT, stmt);
    outcome.message = GetOdbcError(SQL_HANDLE_STMT, stmt);
    return outcome;
}

bool IsLockDiagnostic(const ExecOutcome& outcome) {
    if (outcome.state != "40001") {
        return false;
    }
    const std::string message = ToLower(outcome.message);
    return message.find("lock") != std::string::npos ||
           message.find("timeout") != std::string::npos ||
           message.find("deadlock") != std::string::npos;
}

struct ContentionResult {
    ExecOutcome outcome;
    bool forcedRelease = false;
};

// Runs the update on a worker thread. If it does not finish before deadlineMs,
// the holder rolls back so the blocked worker can return and the test fails.
ContentionResult RunContendedUpdate(SQLHDBC holder, SQLHSTMT contenderStmt,
                                    int deadlineMs) {
    std::promise<ExecOutcome> promise;
    std::future<ExecOutcome> future = promise.get_future();
    std::thread worker([&] {
        try {
            promise.set_value(ExecDirectTimed(contenderStmt, kBlockedUpdate));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
    });

    ContentionResult result;
    if (future.wait_for(std::chrono::milliseconds(deadlineMs)) ==
        std::future_status::ready) {
        result.outcome = future.get();
    } else {
        result.forcedRelease = true;
        // Release the row lock from this (main) thread so a driver that ignores
        // LOCKTIMEOUT cannot hang the test.
        SQLEndTran(SQL_HANDLE_DBC, holder, SQL_ROLLBACK);
        result.outcome = future.get();
    }
    worker.join();
    return result;
}

struct WaitThenReleaseResult {
    ExecOutcome outcome;
    bool completedBeforeRelease = false;
    bool completedAfterRelease = false;
};

// Starts the update, verifies it is still waiting while the holder keeps the
// lock, then rolls the holder back and expects the update to complete.
WaitThenReleaseResult RunWaitThenRelease(SQLHDBC holder, SQLHSTMT contenderStmt,
                                         int waitBeforeReleaseMs,
                                         int waitAfterReleaseMs) {
    std::promise<ExecOutcome> promise;
    std::future<ExecOutcome> future = promise.get_future();
    std::thread worker([&] {
        try {
            promise.set_value(ExecDirectTimed(contenderStmt, kBlockedUpdate));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
    });

    WaitThenReleaseResult result;
    if (future.wait_for(std::chrono::milliseconds(waitBeforeReleaseMs)) ==
        std::future_status::ready) {
        result.completedBeforeRelease = true;
        result.outcome = future.get();
        worker.join();
        return result;
    }

    SQLEndTran(SQL_HANDLE_DBC, holder, SQL_ROLLBACK);
    if (future.wait_for(std::chrono::milliseconds(waitAfterReleaseMs)) ==
        std::future_status::ready) {
        result.completedAfterRelease = true;
        result.outcome = future.get();
    }
    worker.join();
    return result;
}

class LockTimeoutTest : public ::testing::Test {
protected:
    SQLHENV hEnv = SQL_NULL_HENV;
    std::vector<SQLHSTMT> statements_;
    std::vector<SQLHDBC> connections_;

    void SetUp() override {
        if (GetConnectionString().empty()) {
            GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";
        }

        ASSERT_TRUE(SQL_SUCCEEDED(
            SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &hEnv)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLSetEnvAttr(
            hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0)));

        std::string error;
        SQLHDBC setup = OpenConnection("", &error);
        ASSERT_TRUE(setup != SQL_NULL_HDBC) << error;
        SQLHSTMT setupStmt = AllocStatement(setup);

        ExecDirectTimed(setupStmt, "DROP TABLE ODBC_TEST_LOCK_TIMEOUT");
        SQLEndTran(SQL_HANDLE_DBC, setup, SQL_COMMIT);

        ExecOutcome create = ExecDirectTimed(
            setupStmt,
            "CREATE TABLE ODBC_TEST_LOCK_TIMEOUT "
            "(ID INTEGER NOT NULL PRIMARY KEY, VAL VARCHAR(30))");
        ASSERT_TRUE(create.Succeeded())
            << "CREATE TABLE failed: " << create.message;
        ASSERT_TRUE(SQL_SUCCEEDED(
            SQLEndTran(SQL_HANDLE_DBC, setup, SQL_COMMIT)));

        ExecOutcome insert = ExecDirectTimed(
            setupStmt,
            "INSERT INTO ODBC_TEST_LOCK_TIMEOUT VALUES (1, 'initial')");
        ASSERT_TRUE(insert.Succeeded())
            << "INSERT failed: " << insert.message;
        ASSERT_TRUE(SQL_SUCCEEDED(
            SQLEndTran(SQL_HANDLE_DBC, setup, SQL_COMMIT)));
    }

    void TearDown() override {
        for (SQLHDBC dbc : connections_) {
            if (dbc != SQL_NULL_HDBC) {
                SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_ROLLBACK);
            }
        }
        for (SQLHSTMT stmt : statements_) {
            if (stmt != SQL_NULL_HSTMT) {
                SQLFreeHandle(SQL_HANDLE_STMT, stmt);
            }
        }
        statements_.clear();
        for (SQLHDBC dbc : connections_) {
            if (dbc != SQL_NULL_HDBC) {
                SQLDisconnect(dbc);
                SQLFreeHandle(SQL_HANDLE_DBC, dbc);
            }
        }
        connections_.clear();
        if (hEnv != SQL_NULL_HENV) {
            SQLFreeHandle(SQL_HANDLE_ENV, hEnv);
            hEnv = SQL_NULL_HENV;
        }
    }

    SQLHDBC OpenConnection(const std::string& attribute, std::string* error) {
        const std::string connStr = attribute.empty()
            ? GetConnectionString()
            : AddConnectionAttribute(GetConnectionString(), attribute);
        SQLHDBC dbc = SQL_NULL_HDBC;
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc);
        if (!SQL_SUCCEEDED(ret)) {
            *error = "SQLAllocHandle(DBC) failed";
            return SQL_NULL_HDBC;
        }
        SQLCHAR outStr[1024];
        SQLSMALLINT outLen = 0;
        ret = SQLDriverConnect(dbc, NULL, (SQLCHAR*)connStr.c_str(), SQL_NTS,
                               outStr, sizeof(outStr), &outLen,
                               SQL_DRIVER_NOPROMPT);
        if (!SQL_SUCCEEDED(ret)) {
            *error = GetOdbcError(SQL_HANDLE_DBC, dbc);
            SQLFreeHandle(SQL_HANDLE_DBC, dbc);
            return SQL_NULL_HDBC;
        }
        connections_.push_back(dbc);
        return dbc;
    }

    SQLHSTMT AllocStatement(SQLHDBC dbc) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        if (SQL_SUCCEEDED(ret)) {
            statements_.push_back(stmt);
        }
        return stmt;
    }

    bool BeginHold(SQLHDBC& holder) {
        std::string error;
        holder = OpenConnection("", &error);
        if (holder == SQL_NULL_HDBC) {
            ADD_FAILURE() << "Blocker connect failed: " << error;
            return false;
        }
        if (!SQL_SUCCEEDED(SQLSetConnectAttr(
                holder, SQL_ATTR_AUTOCOMMIT,
                (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0))) {
            ADD_FAILURE() << "AUTOCOMMIT OFF failed on blocker";
            return false;
        }
        SQLHSTMT stmt = AllocStatement(holder);
        if (stmt == SQL_NULL_HSTMT) {
            ADD_FAILURE() << "Statement allocation failed on blocker";
            return false;
        }
        ExecOutcome update = ExecDirectTimed(stmt, kHoldingUpdate);
        if (!update.Succeeded()) {
            ADD_FAILURE() << "Blocker update failed: " << update.message;
            return false;
        }
        return true;
    }

    bool OpenContender(const std::string& attribute,
                       const char* transactionSql,
                       SQLHDBC& contender, SQLHSTMT& stmt) {
        std::string error;
        contender = OpenConnection(attribute, &error);
        if (contender == SQL_NULL_HDBC) {
            ADD_FAILURE() << "Contender connect failed: " << error;
            return false;
        }
        if (!SQL_SUCCEEDED(SQLSetConnectAttr(
                contender, SQL_ATTR_AUTOCOMMIT,
                (SQLPOINTER)SQL_AUTOCOMMIT_OFF, 0))) {
            ADD_FAILURE() << "AUTOCOMMIT OFF failed on contender";
            return false;
        }
        stmt = AllocStatement(contender);
        if (stmt == SQL_NULL_HSTMT) {
            ADD_FAILURE() << "Statement allocation failed on contender";
            return false;
        }
        if (transactionSql != nullptr) {
            ExecOutcome setup = ExecDirectTimed(stmt, transactionSql);
            if (!setup.Succeeded()) {
                ADD_FAILURE() << "Transaction setup failed: " << setup.message;
                return false;
            }
        }
        return true;
    }

    void ExpectTimeoutExpired(const ContentionResult& result,
                              long long maxMs) {
        EXPECT_FALSE(result.forcedRelease)
            << "Contender was still blocked at the deadline; holder had to "
               "roll back. Update returned " << result.outcome.ret
            << " after " << result.outcome.elapsedMs << " ms";
        EXPECT_EQ(result.outcome.ret, SQL_ERROR);
        EXPECT_TRUE(IsLockDiagnostic(result.outcome))
            << "Expected lock conflict diagnostic, got ["
            << result.outcome.state << "] " << result.outcome.message;
        EXPECT_GE(result.outcome.elapsedMs, 1000)
            << "Timeout expired too quickly: " << result.outcome.elapsedMs
            << " ms";
        EXPECT_LT(result.outcome.elapsedMs, maxMs)
            << "Timeout took too long: " << result.outcome.elapsedMs << " ms";
    }

    void ExpectNowaitFailed(const ContentionResult& result) {
        EXPECT_FALSE(result.forcedRelease)
            << "NOWAIT contender blocked until the holder rolled back";
        EXPECT_EQ(result.outcome.ret, SQL_ERROR);
        EXPECT_TRUE(IsLockDiagnostic(result.outcome))
            << "Expected lock conflict diagnostic, got ["
            << result.outcome.state << "] " << result.outcome.message;
        EXPECT_LT(result.outcome.elapsedMs, 1500)
            << "NOWAIT should fail immediately, took "
            << result.outcome.elapsedMs << " ms";
    }

    void ExpectWaitedThenSucceeded(const WaitThenReleaseResult& result,
                                   int waitBeforeReleaseMs) {
        EXPECT_FALSE(result.completedBeforeRelease)
            << "Zero timeout must keep waiting, but completed with ret "
            << result.outcome.ret << " after " << result.outcome.elapsedMs
            << " ms: [" << result.outcome.state << "] "
            << result.outcome.message;
        EXPECT_TRUE(result.completedAfterRelease)
            << "Contender did not complete after holder rolled back";
        EXPECT_TRUE(result.outcome.Succeeded())
            << "Update after lock release failed: [" << result.outcome.state
            << "] " << result.outcome.message;
        // The statement's clock starts inside the worker thread, a little after
        // the wait above began, so allow for that difference.
        EXPECT_GE(result.outcome.elapsedMs, waitBeforeReleaseMs - 250)
            << "Zero timeout did not wait: " << result.outcome.elapsedMs
            << " ms";
    }
};

}  // namespace

// Connection-level default transaction using the DSN LOCKTIMEOUT attribute.
TEST_F(LockTimeoutTest, ConnectionLockTimeoutExpires) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("LOCKTIMEOUT=2", nullptr, contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 6000);
    ExpectTimeoutExpired(result, 6000);
}

// Connection-level default transaction using the DSN NOWAIT attribute.
TEST_F(LockTimeoutTest, ConnectionNowaitFailsImmediately) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("NOWAIT=Y", nullptr, contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 3000);
    ExpectNowaitFailed(result);
}

// Connection-level default transaction with LOCKTIMEOUT=0: wait, no timeout.
TEST_F(LockTimeoutTest, ConnectionZeroTimeoutWaitsUntilReleased) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("LOCKTIMEOUT=0", nullptr, contender, stmt));

    const int waitMs = 1500;
    WaitThenReleaseResult result =
        RunWaitThenRelease(holder, stmt, waitMs, 5000);
    ExpectWaitedThenSucceeded(result, waitMs);
}

// Connection-scoped parameter transaction built by SET TRANSACTION.
TEST_F(LockTimeoutTest, ConnectionParamTransactionLockTimeoutExpires) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("", "SET TRANSACTION WAIT LOCK TIMEOUT 2",
                              contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 6000);
    ExpectTimeoutExpired(result, 6000);
}

// Statement-local parameter transaction built by SET TRANSACTION LOCAL.
TEST_F(LockTimeoutTest, LocalTransactionLockTimeoutExpires) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender(
        "", "SET TRANSACTION LOCAL WAIT LOCK TIMEOUT 2", contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 6000);
    ExpectTimeoutExpired(result, 6000);
}

// Statement-local parameter transaction with NO WAIT.
TEST_F(LockTimeoutTest, LocalTransactionNowaitFailsImmediately) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("", "SET TRANSACTION LOCAL NO WAIT",
                              contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 3000);
    ExpectNowaitFailed(result);
}

// Statement-local parameter transaction with zero timeout: wait until release.
TEST_F(LockTimeoutTest, LocalTransactionZeroTimeoutWaitsUntilReleased) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender(
        "", "SET TRANSACTION LOCAL WAIT LOCK TIMEOUT 0", contender, stmt));

    const int waitMs = 1500;
    WaitThenReleaseResult result =
        RunWaitThenRelease(holder, stmt, waitMs, 5000);
    ExpectWaitedThenSucceeded(result, waitMs);
}

// NOWAIT is stronger than LOCKTIMEOUT.
TEST_F(LockTimeoutTest, ConnectionNowaitIgnoresLockTimeout) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("NOWAIT=Y;LOCKTIMEOUT=30", nullptr, contender, stmt));

    ContentionResult result = RunContendedUpdate(holder, stmt, 3000);
    ExpectNowaitFailed(result);
}

// The server refuses limits that are negative or above 32767 seconds. Data
// sources can contain them, as LOCKTIMEOUT had no effect for a long time.
TEST_F(LockTimeoutTest, ConnectionLimitsOutOfRangeStillWork) {
    for (const char* limit : {"-1", "32767", "32768", "100000", "99999999999", "x"}) {
        SCOPED_TRACE(limit);
        SQLHDBC dbc = SQL_NULL_HDBC;
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        ASSERT_TRUE(OpenContender(std::string("LOCKTIMEOUT=") + limit, nullptr, dbc, stmt));
        ExecOutcome update = ExecDirectTimed(stmt, kBlockedUpdate);
        EXPECT_TRUE(update.Succeeded()) << update.message;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_ROLLBACK)));
    }
}

TEST_F(LockTimeoutTest, SetTransactionChecksItsLimit) {
    SQLHDBC dbc = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("", nullptr, dbc, stmt));
    EXPECT_FALSE(ExecDirectTimed(stmt, "SET TRANSACTION LOCAL WAIT LOCK TIMEOUT 32768").Succeeded());

    ExecOutcome set = ExecDirectTimed(
        stmt, "SET TRANSACTION LOCAL WAIT LOCK TIMEOUT 32767 ISOLATION LEVEL READ COMMITTED RECORD_VERSION");
    EXPECT_TRUE(set.Succeeded()) << set.message;
    ExecOutcome update = ExecDirectTimed(stmt, kBlockedUpdate);
    EXPECT_TRUE(update.Succeeded()) << update.message;
}

// Only the statement fails: the transaction keeps its work and can go on.
TEST_F(LockTimeoutTest, TransactionGoesOnAfterATimeout) {
    SQLHDBC holder = SQL_NULL_HDBC;
    ASSERT_TRUE(BeginHold(holder));

    SQLHDBC contender = SQL_NULL_HDBC;
    SQLHSTMT stmt = SQL_NULL_HSTMT;
    ASSERT_TRUE(OpenContender("LOCKTIMEOUT=1", nullptr, contender, stmt));
    ExecOutcome before = ExecDirectTimed(stmt, "INSERT INTO ODBC_TEST_LOCK_TIMEOUT VALUES (2, 'before')");
    ASSERT_TRUE(before.Succeeded()) << before.message;

    ContentionResult blocked = RunContendedUpdate(holder, stmt, 6000);
    EXPECT_FALSE(blocked.forcedRelease);
    EXPECT_TRUE(IsLockDiagnostic(blocked.outcome)) << blocked.outcome.state << " " << blocked.outcome.message;

    ASSERT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_DBC, holder, SQL_ROLLBACK)));
    ExecOutcome again = ExecDirectTimed(stmt, kBlockedUpdate);
    EXPECT_TRUE(again.Succeeded()) << again.message;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLEndTran(SQL_HANDLE_DBC, contender, SQL_COMMIT)));

    SQLHSTMT count = AllocStatement(holder);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(
        count, (SQLCHAR*)"SELECT COUNT(*) FROM ODBC_TEST_LOCK_TIMEOUT WHERE VAL IN ('before', 'contender')", SQL_NTS)));
    ASSERT_EQ(SQLFetch(count), SQL_SUCCESS);
    SQLINTEGER rows = 0;
    ASSERT_EQ(SQLGetData(count, 1, SQL_C_SLONG, &rows, 0, nullptr), SQL_SUCCESS);
    EXPECT_EQ(rows, 2);
}
