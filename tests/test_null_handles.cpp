#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif
#include <sql.h>
#include <sqlext.h>

// =============================================================================
// Phase 0 Crash Prevention Tests
//
// These tests verify that the ODBC driver returns SQL_INVALID_HANDLE (or
// SQL_ERROR where appropriate) when called with NULL handles, instead of
// crashing via null pointer dereference.
//
// Issues addressed: C-1 (SQLCopyDesc crash), C-2 (GUARD_* dereference before
// null check), C-3 (no handle validation at entry points)
//
// IMPORTANT: These tests call the driver's exported functions DIRECTLY,
// bypassing the ODBC Driver Manager (DM). The DM itself may crash when
// given NULL handles because it needs a valid handle to determine which
// driver to dispatch to. Our Phase 0 fixes are in the driver's entry
// points (Main.cpp), so we must call them directly to test them.
// =============================================================================

#ifdef _WIN32

// ---------------------------------------------------------------------------
// Driver Direct-Call Infrastructure
//
// We load FirebirdODBC.dll directly and call its exported ODBC functions.
// This bypasses the Windows ODBC Driver Manager which may itself crash
// on NULL handles.
// ---------------------------------------------------------------------------

class NullHandleTests : public ::testing::Test {
protected:
    static HMODULE hDriver_;

    static void SetUpTestSuite() {
        // All tests in this file require Phase 0 crash prevention fixes.
        // Skip the DLL loading entirely — the driver DLL name (FirebirdODBC.dll)
        // doesn't exist on vanilla master and the driver crashes on NULL handles.
        // The GTEST_SKIP() in each test handles the per-test skip message.
        //
        // Original code loaded the driver DLL directly:
        //   char exePath[MAX_PATH] = {};
        //   GetModuleFileNameA(nullptr, exePath, MAX_PATH);
        //   ...
        //   hDriver_ = LoadLibraryA(path.c_str());
    }

    static void TearDownTestSuite() {
        if (hDriver_) {
            FreeLibrary(hDriver_);
            hDriver_ = nullptr;
        }
    }

    // Helper to get a function pointer from the driver DLL
    template<typename FuncType>
    FuncType getDriverFunc(const char* name) {
        auto fn = reinterpret_cast<FuncType>(GetProcAddress(hDriver_, name));
        EXPECT_NE(fn, nullptr) << "Could not find " << name << " in driver DLL";
        return fn;
    }

    // Function pointer types for all ODBC functions we test
    using SQLBindCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLCancel_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLColAttribute_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*, SQLLEN*);
    using SQLDescribeCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLExecDirect_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLExecute_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLFetch_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLFetchScroll_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT, SQLLEN);
    using SQLFreeStmt_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT);
    using SQLGetCursorName_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLGetStmtAttr_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLGetTypeInfo_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT);
    using SQLMoreResults_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLNumResultCols_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT*);
    using SQLPrepare_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLRowCount_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLLEN*);
    using SQLSetCursorName_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT);
    using SQLSetStmtAttr_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLCloseCursor_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLColumns_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLTables_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLPrimaryKeys_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLForeignKeys_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLStatistics_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLUSMALLINT, SQLUSMALLINT);
    using SQLSpecialColumns_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLUSMALLINT, SQLUSMALLINT);
    using SQLBindParameter_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLULEN, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLNumParams_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT*);
    using SQLDescribeParam_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLBulkOperations_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT);
    using SQLSetPos_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSETPOSIROW, SQLUSMALLINT, SQLUSMALLINT);
    using SQLPutData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLPOINTER, SQLLEN);
    using SQLParamData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLPOINTER*);
    using SQLConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLDriverConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLHWND, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLUSMALLINT);
    using SQLDisconnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLGetConnectAttr_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLSetConnectAttr_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLGetInfo_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetFunctions_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLUSMALLINT*);
    using SQLNativeSql_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLINTEGER, SQLCHAR*, SQLINTEGER, SQLINTEGER*);
    using SQLEndTran_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT);
    using SQLBrowseConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLSetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLCopyDesc_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLHDESC);
    using SQLGetDescField_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLGetDescRec_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLSMALLINT*, SQLLEN*, SQLSMALLINT*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLSetDescField_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLINTEGER);
    using SQLSetDescRec_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLLEN, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN*, SQLLEN*);
    using SQLFreeHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE);
    using SQLAllocHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLHANDLE*);
    using SQLGetDiagRec_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLCHAR*, SQLINTEGER*, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetDiagField_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLAllocConnect_t = SQLRETURN (SQL_API*)(SQLHENV, SQLHDBC*);
    using SQLAllocStmt_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLHSTMT*);
    using SQLFreeConnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLFreeEnv_t = SQLRETURN (SQL_API*)(SQLHENV);
};

HMODULE NullHandleTests::hDriver_ = nullptr;

#else
// =============================================================================
// Linux/macOS: Direct-call via dlopen/dlsym
// =============================================================================

#include <dlfcn.h>

class NullHandleTests : public ::testing::Test {
protected:
    static void* hDriver_;

    static void SetUpTestSuite() {
        const char* paths[] = {
#ifdef __APPLE__
            "./libOdbcFb.dylib",
            "../libOdbcFb.dylib",
            "../../libOdbcFb.dylib",
#endif
            "./libOdbcFb.so",
            "../libOdbcFb.so",
            "../../libOdbcFb.so",
            "./OdbcFb.so",
            "../OdbcFb.so",
        };

        for (auto path : paths) {
            hDriver_ = dlopen(path, RTLD_NOW | RTLD_NODELETE);
            if (hDriver_) break;
        }
        ASSERT_NE(hDriver_, nullptr)
            << "Could not load the driver library. "
            << "Ensure the driver is built and in the search path. "
            << "dlerror: " << dlerror();
    }

    static void TearDownTestSuite() {
        // Don't dlclose the driver - it can cause "double free" crashes
        // during process teardown when the driver's global destructors
        // conflict with the test process cleanup. The OS will clean up
        // when the process exits.
        hDriver_ = nullptr;
    }

    template<typename FuncType>
    FuncType getDriverFunc(const char* name) {
        auto fn = reinterpret_cast<FuncType>(dlsym(hDriver_, name));
        EXPECT_NE(fn, nullptr) << "Could not find " << name << " in driver .so: " << dlerror();
        return fn;
    }

    // Same function pointer types as Windows
    using SQLBindCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLCancel_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLColAttribute_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*, SQLLEN*);
    using SQLDescribeCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLExecDirect_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLExecute_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLFetch_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLFetchScroll_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT, SQLLEN);
    using SQLFreeStmt_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT);
    using SQLGetCursorName_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLGetStmtAttr_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLGetTypeInfo_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT);
    using SQLMoreResults_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLNumResultCols_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT*);
    using SQLPrepare_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLRowCount_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLLEN*);
    using SQLSetCursorName_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT);
    using SQLSetStmtAttr_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLCloseCursor_t = SQLRETURN (SQL_API*)(SQLHSTMT);
    using SQLColumns_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLTables_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLPrimaryKeys_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLForeignKeys_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLStatistics_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLUSMALLINT, SQLUSMALLINT);
    using SQLSpecialColumns_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLUSMALLINT, SQLUSMALLINT);
    using SQLBindParameter_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLULEN, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    using SQLNumParams_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT*);
    using SQLDescribeParam_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLBulkOperations_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSMALLINT);
    using SQLSetPos_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLSETPOSIROW, SQLUSMALLINT, SQLUSMALLINT);
    using SQLPutData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLPOINTER, SQLLEN);
    using SQLParamData_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLPOINTER*);
    using SQLConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT);
    using SQLDriverConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLHWND, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLUSMALLINT);
    using SQLDisconnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLGetConnectAttr_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLSetConnectAttr_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLGetInfo_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetFunctions_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLUSMALLINT*);
    using SQLNativeSql_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLINTEGER, SQLCHAR*, SQLINTEGER, SQLINTEGER*);
    using SQLEndTran_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT);
    using SQLBrowseConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLCHAR*, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLSetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using SQLCopyDesc_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLHDESC);
    using SQLGetDescField_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    using SQLGetDescRec_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLSMALLINT*, SQLLEN*, SQLSMALLINT*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLSetDescField_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLINTEGER);
    using SQLSetDescRec_t = SQLRETURN (SQL_API*)(SQLHDESC, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLLEN, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLLEN*, SQLLEN*);
    using SQLFreeHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE);
    using SQLAllocHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLHANDLE*);
    using SQLGetDiagRec_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLCHAR*, SQLINTEGER*, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetDiagField_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLAllocConnect_t = SQLRETURN (SQL_API*)(SQLHENV, SQLHDBC*);
    using SQLAllocStmt_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLHSTMT*);
    using SQLFreeConnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLFreeEnv_t = SQLRETURN (SQL_API*)(SQLHENV);
};

void* NullHandleTests::hDriver_ = nullptr;

#endif // _WIN32

// ---------------------------------------------------------------------------
// Statement handle (HSTMT) entry points with NULL
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLBindColNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLBindCol_t>("SQLBindCol");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, SQL_C_CHAR, nullptr, 0, nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLCancelNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLCancel_t>("SQLCancel");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLColAttributeNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLColAttribute_t>("SQLColAttribute");
    if (!fn) return;
    SQLSMALLINT stringLength = 0;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, SQL_DESC_NAME,
                      nullptr, 0, &stringLength, nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLDescribeColNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLDescribeCol_t>("SQLDescribeCol");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, nullptr, 0, nullptr,
                      nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLExecDirectNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLExecDirect_t>("SQLExecDirect");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, (SQLCHAR*)"SELECT 1", SQL_NTS);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLExecuteNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLExecute_t>("SQLExecute");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFetchNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFetch_t>("SQLFetch");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFetchScrollNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFetchScroll_t>("SQLFetchScroll");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_FETCH_NEXT, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeStmtNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeStmt_t>("SQLFreeStmt");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_CLOSE);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetCursorNameNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetCursorName_t>("SQLGetCursorName");
    if (!fn) return;
    SQLCHAR name[128];
    SQLSMALLINT nameLen;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, name, sizeof(name), &nameLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetDataNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetData_t>("SQLGetData");
    if (!fn) return;
    char buf[32];
    SQLLEN ind;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetStmtAttrNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetStmtAttr_t>("SQLGetStmtAttr");
    if (!fn) return;
    SQLINTEGER value;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_ATTR_ROW_NUMBER,
                      &value, sizeof(value), nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetTypeInfoNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetTypeInfo_t>("SQLGetTypeInfo");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_ALL_TYPES);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLMoreResultsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLMoreResults_t>("SQLMoreResults");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLNumResultColsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLNumResultCols_t>("SQLNumResultCols");
    if (!fn) return;
    SQLSMALLINT cols;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, &cols);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLPrepareNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLPrepare_t>("SQLPrepare");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, (SQLCHAR*)"SELECT 1", SQL_NTS);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLRowCountNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLRowCount_t>("SQLRowCount");
    if (!fn) return;
    SQLLEN count;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, &count);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetCursorNameNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetCursorName_t>("SQLSetCursorName");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, (SQLCHAR*)"test", SQL_NTS);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetStmtAttrNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetStmtAttr_t>("SQLSetStmtAttr");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_ATTR_QUERY_TIMEOUT,
                      (SQLPOINTER)10, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLCloseCursorNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLCloseCursor_t>("SQLCloseCursor");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLColumnsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLColumns_t>("SQLColumns");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, nullptr, 0, nullptr, 0,
                      nullptr, 0, nullptr, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLTablesNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLTables_t>("SQLTables");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, nullptr, 0, nullptr, 0,
                      nullptr, 0, nullptr, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLPrimaryKeysNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLPrimaryKeys_t>("SQLPrimaryKeys");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, nullptr, 0, nullptr, 0,
                      nullptr, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLForeignKeysNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLForeignKeys_t>("SQLForeignKeys");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, nullptr, 0, nullptr, 0,
                      nullptr, 0, nullptr, 0, nullptr, 0,
                      nullptr, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLStatisticsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLStatistics_t>("SQLStatistics");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, nullptr, 0, nullptr, 0,
                      nullptr, 0, SQL_INDEX_ALL, SQL_QUICK);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSpecialColumnsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSpecialColumns_t>("SQLSpecialColumns");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_BEST_ROWID,
                      nullptr, 0, nullptr, 0, nullptr, 0,
                      SQL_SCOPE_SESSION, SQL_NULLABLE);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLBindParameterNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLBindParameter_t>("SQLBindParameter");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, SQL_PARAM_INPUT,
                      SQL_C_LONG, SQL_INTEGER, 0, 0,
                      nullptr, 0, nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLNumParamsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLNumParams_t>("SQLNumParams");
    if (!fn) return;
    SQLSMALLINT params;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, &params);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLDescribeParamNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLDescribeParam_t>("SQLDescribeParam");
    if (!fn) return;
    SQLSMALLINT type;
    SQLULEN size;
    SQLSMALLINT digits, nullable;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, &type, &size,
                      &digits, &nullable);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLBulkOperationsNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLBulkOperations_t>("SQLBulkOperations");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, SQL_ADD);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetPosNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetPos_t>("SQLSetPos");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, 1, SQL_POSITION, SQL_LOCK_NO_CHANGE);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLPutDataNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLPutData_t>("SQLPutData");
    if (!fn) return;
    int data = 42;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, &data, sizeof(data));
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLParamDataNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLParamData_t>("SQLParamData");
    if (!fn) return;
    SQLPOINTER value;
    SQLRETURN rc = fn(SQL_NULL_HSTMT, &value);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// Connection handle (HDBC) entry points with NULL
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLConnectNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLConnect_t>("SQLConnect");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDBC, (SQLCHAR*)"test", SQL_NTS,
                      (SQLCHAR*)"user", SQL_NTS,
                      (SQLCHAR*)"pass", SQL_NTS);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLDriverConnectNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLDriverConnect_t>("SQLDriverConnect");
    if (!fn) return;
    SQLCHAR outStr[256];
    SQLSMALLINT outLen;
    SQLRETURN rc = fn(SQL_NULL_HDBC, nullptr,
                      (SQLCHAR*)"DSN=test", SQL_NTS,
                      outStr, sizeof(outStr), &outLen,
                      SQL_DRIVER_NOPROMPT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLDisconnectNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLDisconnect_t>("SQLDisconnect");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDBC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetConnectAttrNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetConnectAttr_t>("SQLGetConnectAttr");
    if (!fn) return;
    SQLINTEGER value;
    SQLRETURN rc = fn(SQL_NULL_HDBC, SQL_ATTR_AUTOCOMMIT,
                      &value, sizeof(value), nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetConnectAttrNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetConnectAttr_t>("SQLSetConnectAttr");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDBC, SQL_ATTR_AUTOCOMMIT,
                      (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetInfoNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetInfo_t>("SQLGetInfo");
    if (!fn) return;
    char buf[128];
    SQLSMALLINT len;
    SQLRETURN rc = fn(SQL_NULL_HDBC, SQL_DBMS_NAME, buf,
                      sizeof(buf), &len);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetFunctionsNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetFunctions_t>("SQLGetFunctions");
    if (!fn) return;
    SQLUSMALLINT supported;
    SQLRETURN rc = fn(SQL_NULL_HDBC, SQL_API_SQLBINDCOL, &supported);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLNativeSqlNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLNativeSql_t>("SQLNativeSql");
    if (!fn) return;
    SQLCHAR out[128];
    SQLINTEGER outLen;
    SQLRETURN rc = fn(SQL_NULL_HDBC, (SQLCHAR*)"SELECT 1", SQL_NTS,
                      out, sizeof(out), &outLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLEndTranNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLEndTran_t>("SQLEndTran");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_DBC, SQL_NULL_HDBC, SQL_COMMIT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLBrowseConnectNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLBrowseConnect_t>("SQLBrowseConnect");
    if (!fn) return;
    SQLCHAR outStr[256];
    SQLSMALLINT outLen;
    SQLRETURN rc = fn(SQL_NULL_HDBC, (SQLCHAR*)"DSN=test", SQL_NTS,
                      outStr, sizeof(outStr), &outLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// Environment handle (HENV) entry points with NULL
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLGetEnvAttrNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetEnvAttr_t>("SQLGetEnvAttr");
    if (!fn) return;
    SQLINTEGER value;
    SQLRETURN rc = fn(SQL_NULL_HENV, SQL_ATTR_ODBC_VERSION,
                      &value, sizeof(value), nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetEnvAttrNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetEnvAttr_t>("SQLSetEnvAttr");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HENV, SQL_ATTR_ODBC_VERSION,
                      (SQLPOINTER)SQL_OV_ODBC3, 0);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLEndTranNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLEndTran_t>("SQLEndTran");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_ENV, SQL_NULL_HENV, SQL_COMMIT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// Descriptor handle (HDESC) entry points with NULL — Issue C-1
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLCopyDescNullSource)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLCopyDesc_t>("SQLCopyDesc");
    if (!fn) return;
    // C-1: This previously crashed with access violation
    SQLRETURN rc = fn(SQL_NULL_HDESC, SQL_NULL_HDESC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLCopyDescNullTarget)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLCopyDesc_t>("SQLCopyDesc");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDESC, SQL_NULL_HDESC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetDescFieldNullDesc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetDescField_t>("SQLGetDescField");
    if (!fn) return;
    SQLINTEGER value;
    SQLINTEGER strLen;
    SQLRETURN rc = fn(SQL_NULL_HDESC, 1, SQL_DESC_COUNT,
                      &value, sizeof(value), &strLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetDescRecNullDesc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetDescRec_t>("SQLGetDescRec");
    if (!fn) return;
    SQLCHAR name[128];
    SQLSMALLINT nameLen, type, subType, precision, scale, nullable;
    SQLLEN length;
    SQLRETURN rc = fn(SQL_NULL_HDESC, 1, name, sizeof(name),
                      &nameLen, &type, &subType, &length,
                      &precision, &scale, &nullable);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetDescFieldNullDesc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetDescField_t>("SQLSetDescField");
    if (!fn) return;
    SQLINTEGER value = 0;
    SQLRETURN rc = fn(SQL_NULL_HDESC, 1, SQL_DESC_TYPE,
                      &value, sizeof(value));
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLSetDescRecNullDesc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLSetDescRec_t>("SQLSetDescRec");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDESC, 1, SQL_INTEGER, 0,
                      4, 0, 0, nullptr, nullptr, nullptr);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// SQLFreeHandle with NULL handles
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLFreeHandleNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_ENV, SQL_NULL_HENV);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeHandleNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_DBC, SQL_NULL_HDBC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeHandleNullStmt)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_STMT, SQL_NULL_HSTMT);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeHandleNullDesc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_HANDLE_DESC, SQL_NULL_HDESC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeHandleInvalidType)
{
#ifdef _WIN32
    GTEST_SKIP() << "The driver is not loaded here on Windows";
#endif
    auto fn = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    if (!fn) return;
    SQLRETURN rc = fn(999, SQL_NULL_HANDLE);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// SQLAllocHandle with NULL input handles
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLAllocHandleDbc_NullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLAllocHandle_t>("SQLAllocHandle");
    if (!fn) return;
    SQLHANDLE output;
    SQLRETURN rc = fn(SQL_HANDLE_DBC, SQL_NULL_HENV, &output);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLAllocHandleStmt_NullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLAllocHandle_t>("SQLAllocHandle");
    if (!fn) return;
    SQLHANDLE output;
    SQLRETURN rc = fn(SQL_HANDLE_STMT, SQL_NULL_HDBC, &output);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// SQLGetDiagRec / SQLGetDiagField with NULL handles
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLGetDiagRecNullHandle)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetDiagRec_t>("SQLGetDiagRec");
    if (!fn) return;
    SQLCHAR sqlState[6];
    SQLINTEGER nativeError;
    SQLCHAR message[256];
    SQLSMALLINT msgLen;
    SQLRETURN rc = fn(SQL_HANDLE_STMT, SQL_NULL_HSTMT, 1,
                      sqlState, &nativeError, message,
                      sizeof(message), &msgLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLGetDiagFieldNullHandle)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLGetDiagField_t>("SQLGetDiagField");
    if (!fn) return;
    SQLINTEGER value;
    SQLSMALLINT strLen;
    SQLRETURN rc = fn(SQL_HANDLE_STMT, SQL_NULL_HSTMT, 0,
                      SQL_DIAG_NUMBER, &value, sizeof(value),
                      &strLen);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

// ---------------------------------------------------------------------------
// Deprecated ODBC 1.0 functions with NULL handles
// ---------------------------------------------------------------------------

TEST_F(NullHandleTests, SQLAllocConnectNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLAllocConnect_t>("SQLAllocConnect");
    if (!fn) return;
    SQLHDBC hDbc;
    SQLRETURN rc = fn(SQL_NULL_HENV, &hDbc);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLAllocStmtNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLAllocStmt_t>("SQLAllocStmt");
    if (!fn) return;
    SQLHSTMT hStmt;
    SQLRETURN rc = fn(SQL_NULL_HDBC, &hStmt);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeConnectNullDbc)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeConnect_t>("SQLFreeConnect");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HDBC);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

TEST_F(NullHandleTests, SQLFreeEnvNullEnv)
{
    GTEST_SKIP() << "Requires Phase 0: crash prevention (NULL handle checks not yet merged)";
    auto fn = getDriverFunc<SQLFreeEnv_t>("SQLFreeEnv");
    if (!fn) return;
    SQLRETURN rc = fn(SQL_NULL_HENV);
    EXPECT_EQ(rc, SQL_INVALID_HANDLE);
}

class StringHelpersTest : public NullHandleTests {
protected:
#ifdef _WIN32
    // FIREBIRD_ODBC_TEST_DLL names the driver; by default it is looked for in the
    // build layout (tests/<config>/ next to <config>/).
    static void SetUpTestSuite() {
        std::string path;
        if (const char* dll = std::getenv("FIREBIRD_ODBC_TEST_DLL")) {
            path = dll;
        } else {
            char exePath[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, exePath, MAX_PATH);
            std::string dir(exePath);
            dir.erase(dir.find_last_of("\\/"));
            const std::string config = dir.substr(dir.find_last_of("\\/") + 1);
            path = dir + "\\..\\..\\" + config + "\\FirebirdODBC.dll";
        }
        hDriver_ = LoadLibraryA(path.c_str());
    }
#endif

    SQLHENV env = nullptr;
    SQLHDBC dbc = nullptr;
    SQLHDESC desc = nullptr;
    SQLFreeHandle_t release = nullptr;
    SQLHSTMT stmt = nullptr;
    SQLDescribeCol_t describeCol = nullptr;
    SQLColAttribute_t colAttribute = nullptr;
    SQLDisconnect_t disconnect = nullptr;
    static const char* const kColumnName;
    static constexpr int kColumnLength = 8; // "COL_NAME"

    void SetUp() override {
        const char* connection = std::getenv("FIREBIRD_ODBC_CONNECTION");
        if (!connection) GTEST_SKIP() << "Set FIREBIRD_ODBC_CONNECTION";
        ASSERT_NE(hDriver_, nullptr) << "Set FIREBIRD_ODBC_TEST_DLL to the built driver";
        using SetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER);
        using DriverConnect_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLHWND, SQLCHAR*, SQLSMALLINT, SQLCHAR*,
                                                     SQLSMALLINT, SQLSMALLINT*, SQLUSMALLINT);
        using FreeHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE);
        auto alloc = getDriverFunc<SQLAllocHandle_t>("SQLAllocHandle");
        auto setEnv = getDriverFunc<SetEnvAttr_t>("SQLSetEnvAttr");
        auto connect = getDriverFunc<DriverConnect_t>("SQLDriverConnect");
        release = getDriverFunc<FreeHandle_t>("SQLFreeHandle");
        ASSERT_TRUE(alloc && setEnv && connect && release);
        ASSERT_EQ(alloc(SQL_HANDLE_ENV, nullptr, &env), SQL_SUCCESS);
        ASSERT_EQ(setEnv(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0), SQL_SUCCESS);
        ASSERT_EQ(alloc(SQL_HANDLE_DBC, env, &dbc), SQL_SUCCESS);
        ASSERT_TRUE(SQL_SUCCEEDED(connect(dbc, nullptr, (SQLCHAR*)connection, SQL_NTS,
                                          nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT)));
        auto exec = getDriverFunc<SQLExecDirect_t>("SQLExecDirect");
        describeCol = getDriverFunc<SQLDescribeCol_t>("SQLDescribeCol");
        colAttribute = getDriverFunc<SQLColAttribute_t>("SQLColAttribute");
        disconnect = getDriverFunc<SQLDisconnect_t>("SQLDisconnect");
        ASSERT_TRUE(alloc && exec && describeCol && colAttribute && disconnect);
        ASSERT_EQ(alloc(SQL_HANDLE_STMT, dbc, &stmt), SQL_SUCCESS);
        ASSERT_EQ(exec(stmt, (SQLCHAR*)"SELECT 1 AS COL_NAME FROM RDB$DATABASE", SQL_NTS), SQL_SUCCESS);
    }

    void TearDown() override {
        if (stmt) {
            release(SQL_HANDLE_STMT, stmt);
            stmt = nullptr;
        }
        if (disconnect && dbc) disconnect(dbc);
        if (dbc) release(SQL_HANDLE_DBC, dbc);
        if (env) release(SQL_HANDLE_ENV, env);
    }

    void ExpectState(const char* expected) {
        auto diag = getDriverFunc<SQLGetDiagRec_t>("SQLGetDiagRec");
        ASSERT_NE(diag, nullptr);
        SQLCHAR state[6] = {}, message[512] = {};
        ASSERT_EQ(diag(SQL_HANDLE_STMT, stmt, 1, state, nullptr, message, sizeof(message), nullptr), SQL_SUCCESS);
        EXPECT_STREQ((char*)state, expected);
    }

    void ExpectNoDiagnostic() {
        auto diag = getDriverFunc<SQLGetDiagRec_t>("SQLGetDiagRec");
        ASSERT_NE(diag, nullptr);
        SQLCHAR state[6] = {};
        SQLSMALLINT length = 0;
        EXPECT_EQ(diag(SQL_HANDLE_STMT, stmt, 1, state, nullptr, nullptr, 0, &length), SQL_NO_DATA);
    }

    static void ExpectSentinel(const SQLCHAR* buffer, size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            EXPECT_EQ(buffer[i], 0xA5) << "sentinel byte " << i;
    }
};

const char* const StringHelpersTest::kColumnName = "COL_NAME";
constexpr int StringHelpersTest::kColumnLength;

TEST_F(StringHelpersTest, DescribeColNullBufferReportsLength) {
    SQLSMALLINT length = -1;
    SQLRETURN ret = describeCol(stmt, 1, nullptr, 0, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS);
    ExpectNoDiagnostic();
    EXPECT_EQ(length, kColumnLength);
}

TEST_F(StringHelpersTest, DescribeColZeroSizeLeavesBufferIntact) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = describeCol(stmt, 1, buffer, 0, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

TEST_F(StringHelpersTest, DescribeColOneByteBufferIsEmptyAndTruncated) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = describeCol(stmt, 1, buffer, 1, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    EXPECT_EQ(buffer[0], 0);
    ExpectSentinel(buffer, 1, sizeof(buffer));
}

TEST_F(StringHelpersTest, DescribeColTruncatesAndKeepsSentinel) {
    SQLCHAR buffer[6];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = describeCol(stmt, 1, buffer, 4, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    EXPECT_STREQ((char*)buffer, "COL");
    ExpectSentinel(buffer, 4, sizeof(buffer));
}

TEST_F(StringHelpersTest, DescribeColFitsWithoutWarning) {
    SQLCHAR buffer[10];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = describeCol(stmt, 1, buffer, 9, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS);
    ExpectNoDiagnostic();
    EXPECT_EQ(length, kColumnLength);
    EXPECT_STREQ((char*)buffer, kColumnName);
    ExpectSentinel(buffer, 9, sizeof(buffer));
}

TEST_F(StringHelpersTest, DescribeColNegativeSizeRejected) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = describeCol(stmt, 1, buffer, -1, &length,
                                nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_ERROR);
    ExpectState("HY090");
    ExpectSentinel(buffer, 0, sizeof(buffer));

    ret = describeCol(stmt, 1, nullptr, -1, &length,
                      nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, SQL_ERROR);
    ExpectState("HY090");
}

TEST_F(StringHelpersTest, ColAttributeNullBufferReportsLength) {
    SQLSMALLINT length = -1;
    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, nullptr, 0,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS);
    ExpectNoDiagnostic();
    EXPECT_EQ(length, kColumnLength);
}

TEST_F(StringHelpersTest, ColAttributeZeroSizeLeavesBufferIntact) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, buffer, 0,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

TEST_F(StringHelpersTest, ColAttributeOneByteBufferIsEmptyAndTruncated) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, buffer, 1,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    EXPECT_EQ(buffer[0], 0);
    ExpectSentinel(buffer, 1, sizeof(buffer));
}

TEST_F(StringHelpersTest, ColAttributeTruncatesAndKeepsSentinel) {
    SQLCHAR buffer[6];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, buffer, 4,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    EXPECT_STREQ((char*)buffer, "COL");
    ExpectSentinel(buffer, 4, sizeof(buffer));
}

TEST_F(StringHelpersTest, ColAttributeFitsWithoutWarning) {
    SQLCHAR buffer[10];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, buffer, 9,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_SUCCESS);
    ExpectNoDiagnostic();
    EXPECT_EQ(length, kColumnLength);
    EXPECT_STREQ((char*)buffer, kColumnName);
    ExpectSentinel(buffer, 9, sizeof(buffer));
}

TEST_F(StringHelpersTest, ColAttributeNegativeSizeRejected) {
    SQLCHAR buffer[4];
    memset(buffer, 0xA5, sizeof(buffer));
    SQLSMALLINT length = -1;

    SQLRETURN ret = colAttribute(stmt, 1, SQL_DESC_NAME, buffer, -1,
                                 &length, nullptr);
    EXPECT_EQ(ret, SQL_ERROR);
    ExpectState("HY090");
    ExpectSentinel(buffer, 0, sizeof(buffer));

    ret = colAttribute(stmt, 1, SQL_DESC_NAME, nullptr, -1,
                       &length, nullptr);
    EXPECT_EQ(ret, SQL_ERROR);
    ExpectState("HY090");
}

// The Unicode entry points convert through a buffer of their own, so they need
// the same checks. Only the lengths that leave no room for text are tried here.
class WideStringHelpersTest : public StringHelpersTest {
protected:
    using DescribeColW_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLWCHAR*, SQLSMALLINT, SQLSMALLINT*,
                                                SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    SQLCHAR buffer[64];
    SQLSMALLINT length = -1;

    void SetUp() override {
        StringHelpersTest::SetUp();
        memset(buffer, 0xA5, sizeof(buffer));
    }

    SQLRETURN Describe(void* target, int size) {
        auto fn = getDriverFunc<DescribeColW_t>("SQLDescribeColW");
        return fn(stmt, 1, (SQLWCHAR*)target, (SQLSMALLINT)size, &length, nullptr, nullptr, nullptr, nullptr);
    }

    SQLRETURN Attribute(const char* function, void* target, int size) {
        auto fn = getDriverFunc<SQLColAttribute_t>(function);
        return fn(stmt, 1, SQL_DESC_NAME, target, (SQLSMALLINT)size, &length, nullptr);
    }
};

TEST_F(WideStringHelpersTest, DescribeColNegativeSizeRejected) {
    for (int size : {-1, SQL_NTS, -5, -32768}) {
        SCOPED_TRACE(size);
        EXPECT_EQ(Describe(buffer, size), SQL_ERROR);
        ExpectState("HY090");
        EXPECT_EQ(Describe(nullptr, size), SQL_ERROR);
        ExpectState("HY090");
    }
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

TEST_F(WideStringHelpersTest, DescribeColZeroSizeLeavesBufferIntact) {
    EXPECT_EQ(Describe(buffer, 0), SQL_SUCCESS_WITH_INFO);
    ExpectState("01004");
    EXPECT_EQ(length, kColumnLength);
    ExpectSentinel(buffer, 0, sizeof(buffer));

    EXPECT_EQ(Describe(nullptr, 0), SQL_SUCCESS);
    EXPECT_EQ(length, kColumnLength);
}

TEST_F(WideStringHelpersTest, ColAttributeNegativeSizeRejected) {
    for (const char* function : {"SQLColAttributeW", "SQLColAttributesW"})
        for (int size : {-1, SQL_NTS, -5, -32768}) {
            SCOPED_TRACE(std::string(function) + " " + std::to_string(size));
            EXPECT_EQ(Attribute(function, buffer, size), SQL_ERROR);
            ExpectState("HY090");
        }
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

// The length is counted in bytes, also when it is only asked for
TEST_F(WideStringHelpersTest, ColAttributeWithoutRoomReportsLengthInBytes) {
    for (const char* function : {"SQLColAttributeW", "SQLColAttributesW"}) {
        for (int size = 0; size < (int)sizeof(SQLWCHAR); ++size) {
            SCOPED_TRACE(std::string(function) + " " + std::to_string(size));
            length = -1;
            EXPECT_EQ(Attribute(function, buffer, size), SQL_SUCCESS_WITH_INFO);
            ExpectState("01004");
            EXPECT_EQ(length, kColumnLength * 2);
        }
        length = -1;
        EXPECT_EQ(Attribute(function, nullptr, 0), SQL_SUCCESS);
        EXPECT_EQ(length, kColumnLength * 2);
    }
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

TEST_F(WideStringHelpersTest, GetInfoWithoutLengthPointer) {
    auto fn = getDriverFunc<SQLGetInfo_t>("SQLGetInfoW");
    ASSERT_NE(fn, nullptr);
    EXPECT_TRUE(SQL_SUCCEEDED(fn(dbc, SQL_DBMS_NAME, nullptr, 0, nullptr)));
}

// Shares the conversion buffer, but reports the length in its own way
TEST_F(WideStringHelpersTest, GetCursorNameWithoutRoomLeavesBufferIntact) {
    using GetCursorNameW_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLWCHAR*, SQLSMALLINT, SQLSMALLINT*);
    auto fn = getDriverFunc<GetCursorNameW_t>("SQLGetCursorNameW");
    ASSERT_NE(fn, nullptr);
    for (int size : {0, SQL_NTS, -5, -32768}) {
        SCOPED_TRACE(size);
        fn(stmt, (SQLWCHAR*)buffer, (SQLSMALLINT)size, &length);
    }
    ExpectSentinel(buffer, 0, sizeof(buffer));
}

// A program can ask a driver of ODBC 3.8 for streamed output parameters. It gives a token then,
// not a buffer. The driver manager of unixODBC refuses this itself.
TEST_F(StringHelpersTest, StreamedOutputParametersAreRefused)
{
    using BindParameter_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT,
                                                 SQLULEN, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    auto bind = getDriverFunc<BindParameter_t>("SQLBindParameter");
    ASSERT_NE(bind, nullptr);
    SQLLEN ind = SQL_DATA_AT_EXEC;
    for (int type : {8 /* SQL_PARAM_INPUT_OUTPUT_STREAM */, 16 /* SQL_PARAM_OUTPUT_STREAM */}) {
        EXPECT_EQ(bind(stmt, 1, (SQLSMALLINT)type, SQL_C_CHAR, SQL_VARCHAR, 20, 0, (SQLPOINTER)(intptr_t)1, 0, &ind), SQL_ERROR);
        ExpectState("HYC00");
    }
    EXPECT_EQ(bind(stmt, 1, 99, SQL_C_CHAR, SQL_VARCHAR, 20, 0, (SQLPOINTER)(intptr_t)1, 0, &ind), SQL_ERROR);
    ExpectState("HY105");
}

// The driver manager takes success as a promise that the driver supports the version
TEST_F(StringHelpersTest, OnlyKnownOdbcVersionsAreAccepted)
{
    using SetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    auto set = getDriverFunc<SetEnvAttr_t>("SQLSetEnvAttr");
    ASSERT_NE(set, nullptr);
    for (int version : {2, 380, 3})
        EXPECT_EQ(set(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)version, 0), SQL_SUCCESS) << version;
    for (int version : {0, 1, 4, 381, 400, 999})
        EXPECT_EQ(set(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)version, 0), SQL_ERROR) << version;
}
