#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif
#include <sql.h>
#include <sqlext.h>

// These tests call the functions of the driver directly. A driver manager checks handles
// itself and would never pass a null handle to the driver.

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
    using SQLColAttribute_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*, SQLLEN*);
    using SQLDescribeCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLExecDirect_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLDisconnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLGetInfo_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLEndTran_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT);
    using SQLFreeHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE);
    using SQLAllocHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLHANDLE*);
    using SQLGetDiagRec_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLCHAR*, SQLINTEGER*, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetDiagField_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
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
    using SQLColAttribute_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*, SQLLEN*);
    using SQLDescribeCol_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*, SQLSMALLINT*, SQLULEN*, SQLSMALLINT*, SQLSMALLINT*);
    using SQLExecDirect_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    using SQLDisconnect_t = SQLRETURN (SQL_API*)(SQLHDBC);
    using SQLGetInfo_t = SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
    using SQLEndTran_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT);
    using SQLFreeHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE);
    using SQLAllocHandle_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLHANDLE*);
    using SQLGetDiagRec_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLCHAR*, SQLINTEGER*, SQLCHAR*, SQLSMALLINT, SQLSMALLINT*);
    using SQLGetDiagField_t = SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLSMALLINT, SQLSMALLINT, SQLPOINTER, SQLSMALLINT, SQLSMALLINT*);
};

void* NullHandleTests::hDriver_ = nullptr;

#endif // _WIN32

// Calls a function with 0 for every parameter, handles included
template <typename... Parameters>
static SQLRETURN CallWithZeros(SQLRETURN (SQL_API* function)(Parameters...)) {
    return function(Parameters()...);
}

// Every function that the driver exports. Not here: SQLAllocEnv, which has no handle to
// check, and SQLSetParam, which not all header files declare.
TEST_F(NullHandleTests, EveryFunctionRefusesNull) {
    ASSERT_NE(hDriver_, nullptr);
#define CHECK_FUNCTION(name)                                                        \
    if (auto function = getDriverFunc<decltype(&::name)>(#name))                    \
        EXPECT_EQ(CallWithZeros(function), SQL_INVALID_HANDLE) << #name

    CHECK_FUNCTION(SQLAllocConnect);
    CHECK_FUNCTION(SQLAllocStmt);
    CHECK_FUNCTION(SQLBindCol);
    CHECK_FUNCTION(SQLCancel);
    CHECK_FUNCTION(SQLCancelHandle);
    CHECK_FUNCTION(SQLColAttributes);
    CHECK_FUNCTION(SQLConnect);
    CHECK_FUNCTION(SQLDescribeCol);
    CHECK_FUNCTION(SQLDisconnect);
    CHECK_FUNCTION(SQLError);
    CHECK_FUNCTION(SQLExecDirect);
    CHECK_FUNCTION(SQLExecute);
    CHECK_FUNCTION(SQLFetch);
    CHECK_FUNCTION(SQLFreeConnect);
    CHECK_FUNCTION(SQLFreeEnv);
    CHECK_FUNCTION(SQLFreeStmt);
    CHECK_FUNCTION(SQLGetCursorName);
    CHECK_FUNCTION(SQLNumResultCols);
    CHECK_FUNCTION(SQLPrepare);
    CHECK_FUNCTION(SQLRowCount);
    CHECK_FUNCTION(SQLSetCursorName);
    CHECK_FUNCTION(SQLTransact);
    CHECK_FUNCTION(SQLColumns);
    CHECK_FUNCTION(SQLDriverConnect);
    CHECK_FUNCTION(SQLGetConnectOption);
    CHECK_FUNCTION(SQLGetData);
    CHECK_FUNCTION(SQLGetFunctions);
    CHECK_FUNCTION(SQLGetInfo);
    CHECK_FUNCTION(SQLGetStmtOption);
    CHECK_FUNCTION(SQLGetTypeInfo);
    CHECK_FUNCTION(SQLParamData);
    CHECK_FUNCTION(SQLPutData);
    CHECK_FUNCTION(SQLSetConnectOption);
    CHECK_FUNCTION(SQLSetStmtOption);
    CHECK_FUNCTION(SQLSpecialColumns);
    CHECK_FUNCTION(SQLStatistics);
    CHECK_FUNCTION(SQLTables);
    CHECK_FUNCTION(SQLBrowseConnect);
    CHECK_FUNCTION(SQLColumnPrivileges);
    CHECK_FUNCTION(SQLDataSources);
    CHECK_FUNCTION(SQLDescribeParam);
    CHECK_FUNCTION(SQLExtendedFetch);
    CHECK_FUNCTION(SQLForeignKeys);
    CHECK_FUNCTION(SQLMoreResults);
    CHECK_FUNCTION(SQLNativeSql);
    CHECK_FUNCTION(SQLNumParams);
    CHECK_FUNCTION(SQLParamOptions);
    CHECK_FUNCTION(SQLPrimaryKeys);
    CHECK_FUNCTION(SQLProcedureColumns);
    CHECK_FUNCTION(SQLProcedures);
    CHECK_FUNCTION(SQLSetPos);
    CHECK_FUNCTION(SQLSetScrollOptions);
    CHECK_FUNCTION(SQLTablePrivileges);
    CHECK_FUNCTION(SQLDrivers);
    CHECK_FUNCTION(SQLBindParameter);
    CHECK_FUNCTION(SQLAllocHandle);
    CHECK_FUNCTION(SQLBindParam);
    CHECK_FUNCTION(SQLCloseCursor);
    CHECK_FUNCTION(SQLColAttribute);
    CHECK_FUNCTION(SQLCopyDesc);
    CHECK_FUNCTION(SQLEndTran);
    CHECK_FUNCTION(SQLFetchScroll);
    CHECK_FUNCTION(SQLFreeHandle);
    CHECK_FUNCTION(SQLGetConnectAttr);
    CHECK_FUNCTION(SQLGetDescField);
    CHECK_FUNCTION(SQLGetDescRec);
    CHECK_FUNCTION(SQLGetDiagField);
    CHECK_FUNCTION(SQLGetDiagRec);
    CHECK_FUNCTION(SQLGetEnvAttr);
    CHECK_FUNCTION(SQLGetStmtAttr);
    CHECK_FUNCTION(SQLSetConnectAttr);
    CHECK_FUNCTION(SQLSetDescField);
    CHECK_FUNCTION(SQLSetDescRec);
    CHECK_FUNCTION(SQLSetEnvAttr);
    CHECK_FUNCTION(SQLSetStmtAttr);
    CHECK_FUNCTION(SQLBulkOperations);
    CHECK_FUNCTION(SQLConnectW);
    CHECK_FUNCTION(SQLDriverConnectW);
    CHECK_FUNCTION(SQLBrowseConnectW);
    CHECK_FUNCTION(SQLColAttributeW);
    CHECK_FUNCTION(SQLColAttributesW);
    CHECK_FUNCTION(SQLDescribeColW);
    CHECK_FUNCTION(SQLErrorW);
    CHECK_FUNCTION(SQLExecDirectW);
    CHECK_FUNCTION(SQLGetConnectAttrW);
    CHECK_FUNCTION(SQLGetCursorNameW);
    CHECK_FUNCTION(SQLGetDescFieldW);
    CHECK_FUNCTION(SQLGetDescRecW);
    CHECK_FUNCTION(SQLGetDiagFieldW);
    CHECK_FUNCTION(SQLGetDiagRecW);
    CHECK_FUNCTION(SQLPrepareW);
    CHECK_FUNCTION(SQLSetConnectAttrW);
    CHECK_FUNCTION(SQLSetCursorNameW);
    CHECK_FUNCTION(SQLSetDescFieldW);
    CHECK_FUNCTION(SQLSetStmtAttrW);
    CHECK_FUNCTION(SQLGetStmtAttrW);
    CHECK_FUNCTION(SQLColumnsW);
    CHECK_FUNCTION(SQLGetConnectOptionW);
    CHECK_FUNCTION(SQLGetInfoW);
    CHECK_FUNCTION(SQLGetTypeInfoW);
    CHECK_FUNCTION(SQLSetConnectOptionW);
    CHECK_FUNCTION(SQLSpecialColumnsW);
    CHECK_FUNCTION(SQLStatisticsW);
    CHECK_FUNCTION(SQLTablesW);
    CHECK_FUNCTION(SQLDataSourcesW);
    CHECK_FUNCTION(SQLColumnPrivilegesW);
    CHECK_FUNCTION(SQLForeignKeysW);
    CHECK_FUNCTION(SQLNativeSqlW);
    CHECK_FUNCTION(SQLPrimaryKeysW);
    CHECK_FUNCTION(SQLProcedureColumnsW);
    CHECK_FUNCTION(SQLProceduresW);
    CHECK_FUNCTION(SQLTablePrivilegesW);
    CHECK_FUNCTION(SQLDriversW);

#undef CHECK_FUNCTION
}

TEST_F(NullHandleTests, SetParam) {
    ASSERT_NE(hDriver_, nullptr);
    using SetParam = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLULEN,
                                          SQLSMALLINT, SQLPOINTER, SQLLEN*);
    if (auto function = getDriverFunc<SetParam>("SQLSetParam"))
        EXPECT_EQ(CallWithZeros(function), SQL_INVALID_HANDLE);
}

// Functions whose first parameter is the type of the handle
TEST_F(NullHandleTests, EveryHandleTypeRefusesNull) {
    ASSERT_NE(hDriver_, nullptr);
    auto allocate = getDriverFunc<SQLAllocHandle_t>("SQLAllocHandle");
    auto release = getDriverFunc<SQLFreeHandle_t>("SQLFreeHandle");
    auto endTran = getDriverFunc<SQLEndTran_t>("SQLEndTran");
    auto getRec = getDriverFunc<SQLGetDiagRec_t>("SQLGetDiagRec");
    auto getField = getDriverFunc<SQLGetDiagField_t>("SQLGetDiagField");
    ASSERT_TRUE(allocate && release && endTran && getRec && getField);

    for (SQLSMALLINT type : {SQL_HANDLE_ENV, SQL_HANDLE_DBC, SQL_HANDLE_STMT, SQL_HANDLE_DESC, 999}) {
        SCOPED_TRACE(type);
        SQLCHAR state[6], message[64];
        SQLINTEGER native = 0;
        SQLSMALLINT length = 0;
        EXPECT_EQ(release(type, SQL_NULL_HANDLE), SQL_INVALID_HANDLE);
        EXPECT_EQ(getRec(type, SQL_NULL_HANDLE, 1, state, &native, message, sizeof(message), &length),
                  SQL_INVALID_HANDLE);
        EXPECT_EQ(getField(type, SQL_NULL_HANDLE, 0, SQL_DIAG_NUMBER, &native, sizeof(native), &length),
                  SQL_INVALID_HANDLE);
        EXPECT_EQ(endTran(type, SQL_NULL_HANDLE, SQL_COMMIT), SQL_INVALID_HANDLE);
        if (type != SQL_HANDLE_ENV) {   // an environment has no parent
            SQLHANDLE output = SQL_NULL_HANDLE;
            EXPECT_EQ(allocate(type, SQL_NULL_HANDLE, &output), SQL_INVALID_HANDLE);
        }
    }
}

class StringHelpersTest : public NullHandleTests {
protected:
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
        SCOPED_TRACE(function);
        length = -1;
        EXPECT_EQ(Attribute(function, buffer, 0), SQL_SUCCESS_WITH_INFO);
        ExpectState("01004");
        EXPECT_EQ(length, kColumnLength * 2);
        // Half of a character is not a valid size
        EXPECT_EQ(Attribute(function, buffer, 1), SQL_ERROR);
        ExpectState("HY090");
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

TEST_F(StringHelpersTest, UnknownParameterTypesAreRefused)
{
    using BindParameter_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLUSMALLINT, SQLSMALLINT, SQLSMALLINT, SQLSMALLINT,
                                                 SQLULEN, SQLSMALLINT, SQLPOINTER, SQLLEN, SQLLEN*);
    auto bind = getDriverFunc<BindParameter_t>("SQLBindParameter");
    ASSERT_NE(bind, nullptr);
    SQLLEN ind = SQL_DATA_AT_EXEC;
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

// unixODBC reads the version back and warns about every connection if it is another one
TEST_F(StringHelpersTest, OdbcVersionIsReadBackAsItWasSet)
{
    using SetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER);
    using GetEnvAttr_t = SQLRETURN (SQL_API*)(SQLHENV, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    auto set = getDriverFunc<SetEnvAttr_t>("SQLSetEnvAttr");
    auto get = getDriverFunc<GetEnvAttr_t>("SQLGetEnvAttr");
    ASSERT_NE(set, nullptr);
    ASSERT_NE(get, nullptr);
    for (int version : {2, 380, 3}) {
        ASSERT_EQ(set(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)version, 0), SQL_SUCCESS);
        SQLINTEGER value = 0, length = 0;
        EXPECT_EQ(get(env, SQL_ATTR_ODBC_VERSION, &value, sizeof(value), &length), SQL_SUCCESS);
        EXPECT_EQ(value, version);
        EXPECT_EQ(length, (SQLINTEGER)sizeof(value));
        EXPECT_EQ(set(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)(intptr_t)381, 0), SQL_ERROR);
        EXPECT_EQ(get(env, SQL_ATTR_ODBC_VERSION, &value, sizeof(value), nullptr), SQL_SUCCESS);
        EXPECT_EQ(value, version);  // a refused version changes nothing
    }
}

TEST_F(StringHelpersTest, CopyDescRefusesANullTargetOrSource) {
    using CopyDesc = SQLRETURN (SQL_API*)(SQLHDESC, SQLHDESC);
    using GetStmtAttr = SQLRETURN (SQL_API*)(SQLHSTMT, SQLINTEGER, SQLPOINTER, SQLINTEGER, SQLINTEGER*);
    auto copy = getDriverFunc<CopyDesc>("SQLCopyDesc");
    auto getAttr = getDriverFunc<GetStmtAttr>("SQLGetStmtAttr");
    ASSERT_TRUE(copy && getAttr);
    SQLHDESC descriptor = SQL_NULL_HDESC;
    ASSERT_EQ(getAttr(stmt, SQL_ATTR_APP_ROW_DESC, &descriptor, 0, nullptr), SQL_SUCCESS);
    ASSERT_TRUE(descriptor);
    EXPECT_EQ(copy(descriptor, SQL_NULL_HDESC), SQL_INVALID_HANDLE);
    EXPECT_EQ(copy(SQL_NULL_HDESC, descriptor), SQL_INVALID_HANDLE);
}

// The driver manager refuses these itself, but not every program has one
TEST_F(StringHelpersTest, StatementTextWithInvalidLengthRejected) {
    using Wide_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLWCHAR*, SQLINTEGER);
    using Narrow_t = SQLRETURN (SQL_API*)(SQLHSTMT, SQLCHAR*, SQLINTEGER);
    // On the heap and without a terminator: AddressSanitizer notices when more is read
    const std::string text = "SELECT 1 FROM RDB$DATABASE";
    std::vector<SQLWCHAR> wide(text.begin(), text.end());
    std::vector<SQLCHAR> narrow(text.begin(), text.end());
    for (const char* name : {"SQLPrepareW", "SQLExecDirectW"}) {
        SCOPED_TRACE(name);
        auto call = getDriverFunc<Wide_t>(name);
        ASSERT_NE(call, nullptr);
        for (int length : {0, -2, -5, -100000}) {
            EXPECT_EQ(call(stmt, wide.data(), length), SQL_ERROR) << length;
            ExpectState("HY090");
        }
        EXPECT_EQ(call(stmt, nullptr, SQL_NTS), SQL_ERROR);
        ExpectState("HY009");
    }
    for (const char* name : {"SQLPrepare", "SQLExecDirect"}) {
        SCOPED_TRACE(name);
        auto call = getDriverFunc<Narrow_t>(name);
        ASSERT_NE(call, nullptr);
        for (int length : {0, -2, -5, -100000}) {
            EXPECT_EQ(call(stmt, narrow.data(), length), SQL_ERROR) << length;
            ExpectState("HY090");
        }
        EXPECT_EQ(call(stmt, nullptr, SQL_NTS), SQL_ERROR);
        ExpectState("HY009");
    }
}
