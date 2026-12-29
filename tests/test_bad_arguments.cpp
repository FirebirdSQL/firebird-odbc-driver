// tests/test_bad_arguments.cpp — arguments that made the driver write where it must not

#include "test_helpers.h"

#include <string>

#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace {

class BadArgumentsTest : public OdbcConnectedTest {
protected:
    SQLHDESC RowDescriptor() {
        SQLHDESC desc = SQL_NULL_HDESC;
        SQLGetStmtAttr(hStmt, SQL_ATTR_APP_ROW_DESC, &desc, 0, nullptr);
        return desc;
    }
};

TEST_F(BadArgumentsTest, NegativeDescriptorRecordIsRefused) {
    SQLHDESC desc = RowDescriptor();
    SQLSMALLINT value = SQL_C_SLONG;

    EXPECT_EQ(SQLSetDescField(desc, -1, SQL_DESC_CONCISE_TYPE, (SQLPOINTER)(intptr_t)value, 0), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DESC, desc), "07009");
    EXPECT_EQ(SQLGetDescField(desc, -1, SQL_DESC_CONCISE_TYPE, &value, 0, nullptr), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_DESC, desc), "07009");

    SQLCHAR name[32] = {};
    SQLSMALLINT nameLength, type, subType, precision, scale, nullable;
    SQLLEN length;
    EXPECT_EQ(SQLGetDescRec(desc, -1, name, sizeof(name), &nameLength, &type, &subType,
                            &length, &precision, &scale, &nullable), SQL_ERROR);
}

TEST_F(BadArgumentsTest, CopyOfTheDescriptorKeepsTheLengthOfABoundColumn) {
    char buffer[20] = {};
    SQLLEN indicator = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindCol(hStmt, 1, SQL_C_CHAR, buffer, sizeof(buffer), &indicator)));

    SQLHDESC copy = SQL_NULL_HDESC;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DESC, hDbc, &copy)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLCopyDesc(RowDescriptor(), copy)));

    SQLLEN octetLength = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLGetDescField(copy, 1, SQL_DESC_OCTET_LENGTH, &octetLength, 0, nullptr)));
    EXPECT_EQ(octetLength, (SQLLEN)sizeof(buffer));
    SQLFreeHandle(SQL_HANDLE_DESC, copy);
}

TEST_F(BadArgumentsTest, DateFieldsOfADescriptorStayConsistent) {
    SQLHDESC desc = RowDescriptor();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLSetDescField(desc, 1, SQL_DESC_CONCISE_TYPE,
                                              (SQLPOINTER)(intptr_t)SQL_C_TYPE_TIMESTAMP, 0)));

    SQLSMALLINT type = 0, code = 0;
    SQLGetDescField(desc, 1, SQL_DESC_TYPE, &type, 0, nullptr);
    SQLGetDescField(desc, 1, SQL_DESC_DATETIME_INTERVAL_CODE, &code, 0, nullptr);
    EXPECT_EQ(type, SQL_DATETIME);
    EXPECT_EQ(code, SQL_CODE_TIMESTAMP);
}

TEST_F(BadArgumentsTest, TypeNameOfAnArrayWithLongBoundsIsComplete) {
    // Bounds that need more than the 80 bytes of the former buffer
    std::string bounds;
    for (int i = 0; i < 8; ++i)
        bounds += std::string(i ? "," : "") + "-30000:-29999";
    const std::string columns = "A INTEGER[" + bounds + "]";
    TempTable table(this, "ARRAY_NAME_TEST", columns.c_str());

    ASSERT_TRUE(SQL_SUCCEEDED(SQLColumns(hStmt, nullptr, 0, nullptr, 0,
        (SQLCHAR*)"ARRAY_NAME_TEST", SQL_NTS, nullptr, 0)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(hStmt)));
    SQLCHAR typeName[256] = {};
    SQLGetData(hStmt, 6, SQL_C_CHAR, typeName, sizeof(typeName), nullptr);
    // The catalog column holds 63 characters unless the connection is UTF8
    const std::string expected = "INTEGER[" + bounds + "]", name((char*)typeName);
    EXPECT_GE(name.size(), 63u);
    EXPECT_EQ(name, expected.substr(0, name.size()));
    ReallocStmt();
}

// The driver manager checks these arguments itself, so the driver is called directly.
class DirectBadArgumentsTest : public ::testing::Test {
protected:
    template <typename Function>
    Function Load(const char* name) {
#ifdef _WIN32
        return (Function)GetProcAddress(driver, name);
#else
        return (Function)dlsym(driver, name);
#endif
    }

    void SetUp() override {
        REQUIRE_FIREBIRD_CONNECTION();
        const std::string path = FindDriverLibrary();
#ifdef _WIN32
        driver = path.empty() ? nullptr : LoadLibraryA(path.c_str());
#else
        driver = path.empty() ? nullptr : dlopen(path.c_str(), RTLD_NOW | RTLD_NODELETE);
#endif
        if (!driver)
            GTEST_SKIP() << "the driver library cannot be loaded directly";

        auto alloc = Load<SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE, SQLHANDLE*)>("SQLAllocHandle");
        auto connect = Load<SQLRETURN (SQL_API*)(SQLHDBC, SQLHWND, SQLCHAR*, SQLSMALLINT, SQLCHAR*,
                                                 SQLSMALLINT, SQLSMALLINT*, SQLUSMALLINT)>("SQLDriverConnect");
        std::string text = GetConnectionString();
        ASSERT_TRUE(SQL_SUCCEEDED(alloc(SQL_HANDLE_ENV, nullptr, &env)));
        ASSERT_TRUE(SQL_SUCCEEDED(alloc(SQL_HANDLE_DBC, env, &dbc)));
        ASSERT_TRUE(SQL_SUCCEEDED(connect(dbc, nullptr, (SQLCHAR*)text.c_str(), SQL_NTS,
                                          nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT)));
        ASSERT_TRUE(SQL_SUCCEEDED(alloc(SQL_HANDLE_STMT, dbc, &stmt)));
    }

    void TearDown() override {
        if (!dbc)
            return;
        auto release = Load<SQLRETURN (SQL_API*)(SQLSMALLINT, SQLHANDLE)>("SQLFreeHandle");
        auto disconnect = Load<SQLRETURN (SQL_API*)(SQLHDBC)>("SQLDisconnect");
        if (stmt)
            release(SQL_HANDLE_STMT, stmt);
        disconnect(dbc);
        release(SQL_HANDLE_DBC, dbc);
        release(SQL_HANDLE_ENV, env);
    }

#ifdef _WIN32
    HMODULE driver = nullptr;
#else
    void* driver = nullptr;
#endif
    SQLHANDLE env = nullptr, dbc = nullptr, stmt = nullptr;
};

TEST_F(DirectBadArgumentsTest, CopyDescRefusesAStatement) {
    auto copyDesc = Load<SQLRETURN (SQL_API*)(SQLHDESC, SQLHDESC)>("SQLCopyDesc");
    EXPECT_EQ(copyDesc(stmt, stmt), SQL_INVALID_HANDLE);
}

TEST_F(DirectBadArgumentsTest, NullOutputPointers) {
    auto getFunctions = Load<SQLRETURN (SQL_API*)(SQLHDBC, SQLUSMALLINT, SQLUSMALLINT*)>("SQLGetFunctions");
    auto rowCount = Load<SQLRETURN (SQL_API*)(SQLHSTMT, SQLLEN*)>("SQLRowCount");
    auto paramData = Load<SQLRETURN (SQL_API*)(SQLHSTMT, SQLPOINTER*)>("SQLParamData");

    EXPECT_EQ(getFunctions(dbc, SQL_API_SQLFETCH, nullptr), SQL_ERROR);
    EXPECT_EQ(rowCount(stmt, nullptr), SQL_ERROR);
    paramData(stmt, nullptr);   // returns without writing
}

} // namespace
