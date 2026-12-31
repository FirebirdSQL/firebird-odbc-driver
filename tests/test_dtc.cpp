// tests/test_dtc.cpp — transactions of the Microsoft DTC
//
// They only run where the MSDTC service is already running: a test does not
// start services of the computer.

#include "test_helpers.h"
#include <string>

#ifdef _WIN32

#include <transact.h>
#include <txdtc.h>

#ifndef SQL_ATTR_ENLIST_IN_DTC
#define SQL_ATTR_ENLIST_IN_DTC 1207
#endif

namespace {

bool IsDtcRunning() {
    SC_HANDLE manager = OpenSCManagerA(nullptr, nullptr, SC_MANAGER_CONNECT);
    SC_HANDLE service = manager ? OpenServiceA(manager, "MSDTC", SERVICE_QUERY_STATUS) : nullptr;
    SERVICE_STATUS status = {};
    const bool running = service && QueryServiceStatus(service, &status) &&
                         status.dwCurrentState == SERVICE_RUNNING;
    if (service) CloseServiceHandle(service);
    if (manager) CloseServiceHandle(manager);
    return running;
}

} // namespace

class DtcTest : public OdbcConnectedTest {
protected:
    ITransactionDispenser* dispenser = nullptr;
    ITransaction* transaction = nullptr;

    void SetUp() override {
        if (!IsDtcRunning())
            GTEST_SKIP() << "the MSDTC service is not running";
        OdbcConnectedTest::SetUp();
        if (IsSkipped() || HasFatalFailure())
            return;

        using GetTransactionManager =
            HRESULT(__cdecl*)(char*, char*, REFIID, DWORD, WORD, void*, void**);
        HMODULE library = LoadLibraryExA("xolehlp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        ASSERT_NE(library, nullptr);
        auto getManager = (GetTransactionManager)GetProcAddress(library, "DtcGetTransactionManager");
        ASSERT_NE(getManager, nullptr);
        ASSERT_TRUE(SUCCEEDED(getManager(nullptr, nullptr, __uuidof(ITransactionDispenser),
                                         0, 0, nullptr, (void**)&dispenser)));

        ExecIgnoreError("DROP TABLE DTC_TEST");
        ExecDirect("CREATE TABLE DTC_TEST (ID INTEGER)");
        ReallocStmt();
    }

    void TearDown() override {
        if (transaction) transaction->Release();
        if (dispenser) {
            dispenser->Release();
            ExecIgnoreError("DROP TABLE DTC_TEST");
        }
        OdbcConnectedTest::TearDown();
    }

    void Begin() {
        if (transaction) transaction->Release();
        transaction = nullptr;
        ASSERT_TRUE(SUCCEEDED(dispenser->BeginTransaction(
            nullptr, ISOLATIONLEVEL_READCOMMITTED, 0, nullptr, &transaction)));
    }

    static SQLRETURN Enlist(SQLHDBC dbc, ITransaction* tx) {
        return SQLSetConnectAttr(dbc, SQL_ATTR_ENLIST_IN_DTC, tx, SQL_IS_POINTER);
    }

    // Returns once the outcome is decided; the connections may commit a little later.
    HRESULT CommitDtc() {
        return transaction->Commit(FALSE, XACTTC_SYNC_PHASEONE, 0);
    }

    static SQLRETURN Insert(SQLHDBC dbc) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        const SQLRETURN ret = SQLExecDirect(stmt, (SQLCHAR*)"INSERT INTO DTC_TEST VALUES (1)", SQL_NTS);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return ret;
    }

    SQLHDBC Connect() {
        SQLHDBC dbc = SQL_NULL_HDBC;
        SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc);
        const SQLRETURN ret = SQLDriverConnect(dbc, nullptr, (SQLCHAR*)GetConnectionString().c_str(),
                                               SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
        EXPECT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_DBC, dbc);
        return dbc;
    }

    static void Close(SQLHDBC dbc) {
        SQLDisconnect(dbc);
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
    }

    // Rows that another connection sees.
    int CommittedRows() {
        SQLHDBC dbc = Connect();
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLINTEGER count = -1;
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        SQLExecDirect(stmt, (SQLCHAR*)"SELECT COUNT(*) FROM DTC_TEST", SQL_NTS);
        SQLFetch(stmt);
        SQLGetData(stmt, 1, SQL_C_SLONG, &count, 0, nullptr);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        Close(dbc);
        return count;
    }

    static SQLINTEGER ConnectionId(SQLHDBC dbc) {
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLINTEGER id = 0;
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        SQLExecDirect(stmt, (SQLCHAR*)"SELECT CURRENT_CONNECTION FROM RDB$DATABASE", SQL_NTS);
        SQLFetch(stmt);
        SQLGetData(stmt, 1, SQL_C_SLONG, &id, 0, nullptr);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return id;
    }

    // The server ends the connection, as an administrator or a network failure would.
    void Kill(SQLHDBC dbc, SQLINTEGER id) {
        SQLHDBC killer = Connect();
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLAllocHandle(SQL_HANDLE_STMT, killer, &stmt);
        const std::string sql = "DELETE FROM MON$ATTACHMENTS WHERE MON$ATTACHMENT_ID = " + std::to_string(id);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql.c_str(), SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        Close(killer);

        SQLINTEGER dead = SQL_CD_FALSE;
        for (int i = 0; i < 100 && dead != SQL_CD_TRUE; ++i) {
            Sleep(50);
            SQLGetConnectAttr(dbc, SQL_ATTR_CONNECTION_DEAD, &dead, 0, nullptr);
        }
        ASSERT_EQ(dead, SQL_CD_TRUE);
    }

    int WaitForCommittedRows(int expected) {
        int count = CommittedRows();
        for (int i = 0; i < 100 && count != expected; ++i) {
            Sleep(100);
            count = CommittedRows();
        }
        return count;
    }
};

TEST_F(DtcTest, CommitAndAbortEndTheWork) {
    // Several rounds: the connection has to be free to enlist again after each.
    int expected = 0;
    for (int round = 0; round < 3; ++round) {
        Begin();
        ASSERT_TRUE(SQL_SUCCEEDED(Enlist(hDbc, transaction))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_TRUE(SQL_SUCCEEDED(Insert(hDbc)));
        EXPECT_EQ(CommittedRows(), expected);
        EXPECT_EQ(CommitDtc(), S_OK);
        ++expected;
        if (round > 0)      // the first round enlists again without waiting
            EXPECT_EQ(WaitForCommittedRows(expected), expected);

        Begin();
        ASSERT_TRUE(SQL_SUCCEEDED(Enlist(hDbc, transaction))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_TRUE(SQL_SUCCEEDED(Insert(hDbc)));
        EXPECT_TRUE(SUCCEEDED(transaction->Abort(nullptr, FALSE, FALSE)));
        EXPECT_EQ(WaitForCommittedRows(expected), expected);
    }
}

TEST_F(DtcTest, TwoConnectionsCommitTogether) {
    SQLHDBC other = Connect();
    Begin();
    ASSERT_TRUE(SQL_SUCCEEDED(Enlist(hDbc, transaction))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(Enlist(other, transaction))) << GetOdbcError(SQL_HANDLE_DBC, other);
    EXPECT_TRUE(SQL_SUCCEEDED(Insert(hDbc)));
    EXPECT_TRUE(SQL_SUCCEEDED(Insert(other)));
    EXPECT_EQ(CommitDtc(), S_OK);
    EXPECT_EQ(WaitForCommittedRows(2), 2);
    Close(other);
}

TEST_F(DtcTest, ConnectionFreedBeforeTheTransactionEnds) {
    for (bool commit : { false, true }) {
        SQLHDBC other = Connect();
        Begin();
        ASSERT_TRUE(SQL_SUCCEEDED(Enlist(other, transaction))) << GetOdbcError(SQL_HANDLE_DBC, other);
        Close(other);
        // The driver must not touch the freed connection.
        // It did no work, so it does not keep the others from committing.
        if (commit)
            EXPECT_EQ(CommitDtc(), S_OK);
        else
            transaction->Abort(nullptr, FALSE, FALSE);
    }
}

// The work of a lost connection is gone. If the driver still agreed to commit, the
// other databases of the transaction would keep their part of it. These run alone when
// the tests use a server: see $killingTests in firebird-odbc-driver.build.ps1.
TEST_F(DtcTest, LostWorkPreventsTheCommitOfTheOthers) {
    SQLHDBC other = Connect();
    const SQLINTEGER id = ConnectionId(other);
    Begin();
    ASSERT_TRUE(SQL_SUCCEEDED(Enlist(hDbc, transaction))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
    ASSERT_TRUE(SQL_SUCCEEDED(Enlist(other, transaction))) << GetOdbcError(SQL_HANDLE_DBC, other);
    ASSERT_TRUE(SQL_SUCCEEDED(Insert(hDbc)));
    ASSERT_TRUE(SQL_SUCCEEDED(Insert(other)));

    ASSERT_NO_FATAL_FAILURE(Kill(other, id));
    EXPECT_TRUE(SQL_SUCCEEDED(SQLDisconnect(other))) << GetOdbcError(SQL_HANDLE_DBC, other);
    SQLFreeHandle(SQL_HANDLE_DBC, other);

    const HRESULT result = CommitDtc();
    EXPECT_TRUE(FAILED(result)) << "the coordinator was told that the lost work is committed";
    Sleep(1000);    // a wrong commit of the other connection may come a little later
    EXPECT_EQ(CommittedRows(), 0);
}

// With a single participant the coordinator leaves the decision to the driver.
TEST_F(DtcTest, LostWorkOfTheOnlyConnection) {
    SQLHDBC other = Connect();
    const SQLINTEGER id = ConnectionId(other);
    Begin();
    ASSERT_TRUE(SQL_SUCCEEDED(Enlist(other, transaction))) << GetOdbcError(SQL_HANDLE_DBC, other);
    ASSERT_TRUE(SQL_SUCCEEDED(Insert(other)));

    ASSERT_NO_FATAL_FAILURE(Kill(other, id));
    EXPECT_TRUE(SQL_SUCCEEDED(SQLDisconnect(other))) << GetOdbcError(SQL_HANDLE_DBC, other);
    SQLFreeHandle(SQL_HANDLE_DBC, other);

    EXPECT_TRUE(FAILED(CommitDtc()));
    EXPECT_EQ(CommittedRows(), 0);
}

#endif // _WIN32
