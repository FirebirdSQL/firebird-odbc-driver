// Long and unusual names for the catalog functions, which copy them and put them
// into a query. Overflows show best with AddressSanitizer.
#include "test_helpers.h"

#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

// Text without a terminator, exactly as long as given
struct Name {
    explicit Name(const std::string& text) : data(new SQLCHAR[text.size() + 1]), length((SQLSMALLINT)text.size()) { memcpy(data.get(), text.data(), text.size()); }
    std::unique_ptr<SQLCHAR[]> data;
    SQLSMALLINT length;
};

}  // namespace

class CatalogLimitsTest : public OdbcConnectedTest {
protected:
    struct Function {
        const char* name;
        int arguments;
        std::function<SQLRETURN(SQLHSTMT, std::vector<SQLCHAR*>, std::vector<SQLSMALLINT>)> call;
    };

    // The arguments after those given are null pointers
    const std::vector<Function> functions = {
        {"SQLTables", 4, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLTables(h, p[0], n[0], p[1], n[1], p[2], n[2], p[3], n[3]); }},
        {"SQLColumns", 4, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLColumns(h, p[0], n[0], p[1], n[1], p[2], n[2], p[3], n[3]); }},
        {"SQLTablePrivileges", 3, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLTablePrivileges(h, p[0], n[0], p[1], n[1], p[2], n[2]); }},
        {"SQLColumnPrivileges", 4, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLColumnPrivileges(h, p[0], n[0], p[1], n[1], p[2], n[2], p[3], n[3]); }},
        {"SQLStatistics", 3, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLStatistics(h, p[0], n[0], p[1], n[1], p[2], n[2], SQL_INDEX_ALL, SQL_QUICK); }},
        {"SQLPrimaryKeys", 3, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLPrimaryKeys(h, p[0], n[0], p[1], n[1], p[2], n[2]); }},
        {"SQLForeignKeys", 6, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLForeignKeys(h, p[0], n[0], p[1], n[1], p[2], n[2], p[3], n[3], p[4], n[4], p[5], n[5]); }},
        {"SQLProcedures", 3, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLProcedures(h, p[0], n[0], p[1], n[1], p[2], n[2]); }},
        {"SQLProcedureColumns", 4, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLProcedureColumns(h, p[0], n[0], p[1], n[1], p[2], n[2], p[3], n[3]); }},
        {"SQLSpecialColumns", 3, [](SQLHSTMT h, std::vector<SQLCHAR*> p, std::vector<SQLSMALLINT> n) {
             return SQLSpecialColumns(h, SQL_BEST_ROWID, p[0], n[0], p[1], n[1], p[2], n[2], SQL_SCOPE_SESSION, SQL_NULLABLE); }},
    };

    // Each argument on its own, and all of them
    void TryAll(const std::string& text) {
        for (const auto& function : functions)
            for (int only = 0; only <= function.arguments; ++only) {
                SCOPED_TRACE(std::string(function.name) + ", argument " + std::to_string(only) + ", length " + std::to_string(text.size()));
                Name name(text), table("RDB$DATABASE");
                std::vector<SQLCHAR*> texts;
                std::vector<SQLSMALLINT> lengths;
                for (int n = 0; n < function.arguments; ++n) {
                    const bool given = n == only || only == function.arguments;
                    // The driver manager of Windows wants a name for some of them
                    texts.push_back(given ? name.data.get() : n % 3 == 2 ? table.data.get() : nullptr);
                    lengths.push_back(given ? name.length : n % 3 == 2 ? table.length : 0);
                }
                ASSERT_TRUE(SQL_SUCCEEDED(function.call(hStmt, texts, lengths))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                SQLRETURN ret;
                while (SQL_SUCCEEDED(ret = SQLFetch(hStmt))) {}
                EXPECT_EQ(ret, SQL_NO_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                SQLFreeStmt(hStmt, SQL_CLOSE);
            }
    }

    int Count(const char* table, const char* types) {
        EXPECT_TRUE(SQL_SUCCEEDED(SQLTables(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)table, SQL_NTS, (SQLCHAR*)types, SQL_NTS)))
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        int count = 0;
        while (SQL_SUCCEEDED(SQLFetch(hStmt))) ++count;
        SQLFreeStmt(hStmt, SQL_CLOSE);
        return count;
    }
};

TEST_F(CatalogLimitsTest, LongNames) {
    for (size_t length : {63, 255, 256, 1023, 1024, 5000, 32000}) TryAll(std::string(length, 'A'));
}

TEST_F(CatalogLimitsTest, LongPatterns) {
    for (size_t length : {254, 1024, 9000}) TryAll(std::string(length, 'A') + "%");
}

// Doubled in the query
TEST_F(CatalogLimitsTest, Apostrophes) {
    for (size_t length : {1, 2, 255, 256, 4000}) TryAll(std::string(length, '\''));
    TryAll("' or 1 = 1 --");
}

// Cut between two characters, or the server refuses the text. In other character
// sets than UTF8 these are other characters.
TEST_F(CatalogLimitsTest, LongNamesOfOtherLetters) {
    for (const char* first : {"", "a", "ab"}) {
        std::string text = first;
        for (int n = 0; n < 200; ++n) text += "\xC3\xA9";
        TryAll(text);
    }
}

TEST_F(CatalogLimitsTest, TableTypes) {
    EXPECT_EQ(Count("RDB$DATABASE", "TABLE,SYSTEM TABLE"), 1);
    EXPECT_EQ(Count("RDB$DATABASE", "'VIEW', 'SYSTEM TABLE'"), 1);
    EXPECT_EQ(Count("RDB$DATABASE", "TABLE"), 0);
    EXPECT_EQ(Count("RDB$DATABASE", (std::string(3000, 'X') + ",SYSTEM TABLE").c_str()), 1);
    EXPECT_EQ(Count("RDB$DATABASE", ("'" + std::string(3000, 'X') + "','SYSTEM TABLE'").c_str()), 1);
    std::string many = "SYSTEM TABLE";
    for (int n = 0; n < 500; ++n) many += ",TABLE";
    EXPECT_EQ(Count("RDB$DATABASE", many.c_str()), 1);
}

TEST_F(CatalogLimitsTest, LongCursorName) {
    Name name(std::string(5000, 'C'));
    SQLSetCursorName(hStmt, name.data.get(), name.length);  // may be refused
    ReallocStmt();
    EXPECT_EQ(Count("RDB$DATABASE", "SYSTEM TABLE"), 1);
}
