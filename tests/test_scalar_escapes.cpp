// tests/test_scalar_escapes.cpp — Verify ODBC scalar function escape sequences

#include "test_helpers.h"
#include <cstdlib>
#include <string>
#include <vector>

class ScalarEscapeTest : public OdbcConnectedTest {
protected:
    std::string ReadText(const char* sql, SQLLEN* indOut = nullptr) {
        ExecDirect(sql);

        SQLRETURN ret = SQLFetch(hStmt);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "SQLFetch failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        SQLCHAR buf[256] = {};
        SQLLEN ind = 0;
        ret = SQLGetData(hStmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
        EXPECT_TRUE(SQL_SUCCEEDED(ret))
            << "SQLGetData failed: " << GetOdbcError(SQL_HANDLE_STMT, hStmt);

        if (indOut != nullptr) {
            *indOut = ind;
        }

        std::string result;
        if (ind != SQL_NULL_DATA) {
            result = (char*)buf;
            while (!result.empty() && result.back() == ' ') {
                result.pop_back();
            }
        }
        SQLFreeStmt(hStmt, SQL_CLOSE);
        return result;
    }
};

TEST_F(ScalarEscapeTest, LogIsNaturalLog) {
    EXPECT_EQ(ReadText("SELECT {fn LOG(1)} FROM RDB$DATABASE"), "0");

    std::string expVal = ReadText("SELECT {fn LOG(EXP(1))} FROM RDB$DATABASE");
    EXPECT_NEAR(std::atof(expVal.c_str()), 1.0, 1e-9);
}

TEST_F(ScalarEscapeTest, LengthIgnoresTrailingBlanks) {
    EXPECT_EQ(ReadText("SELECT {fn LENGTH('abc   ')} FROM RDB$DATABASE"), "3");
    EXPECT_EQ(ReadText("SELECT {fn LENGTH('')} FROM RDB$DATABASE"), "0");

    SQLLEN ind = 0;
    ReadText("SELECT {fn LENGTH(CAST(NULL AS VARCHAR(5)))} FROM RDB$DATABASE", &ind);
    EXPECT_EQ(ind, SQL_NULL_DATA);
}

TEST_F(ScalarEscapeTest, DayOfYearIsOneBased) {
    EXPECT_EQ(ReadText("SELECT {fn DAYOFYEAR(DATE '2024-01-01')} FROM RDB$DATABASE"), "1");
    EXPECT_EQ(ReadText("SELECT {fn DAYOFYEAR(DATE '2024-12-31')} FROM RDB$DATABASE"), "366");
}

TEST_F(ScalarEscapeTest, DatabaseFunction) {
    SQLLEN ind = SQL_NULL_DATA;
    std::string val = ReadText("SELECT {fn DATABASE()} FROM RDB$DATABASE", &ind);
    EXPECT_NE(ind, SQL_NULL_DATA);
    EXPECT_FALSE(val.empty());
}

TEST_F(ScalarEscapeTest, DayFunctionsCanBeOperands) {
    // 2024-01-03 is a Wednesday, day 4 of the week.
    EXPECT_EQ(ReadText("SELECT 2 * {fn DAYOFWEEK(DATE '2024-01-03')} FROM RDB$DATABASE"), "8");
    EXPECT_EQ(ReadText("SELECT 2 * {fn DAYOFYEAR(DATE '2024-01-03')} FROM RDB$DATABASE"), "6");
}

TEST_F(ScalarEscapeTest, QuotedIdentifiersAreOneArgument) {
    const std::string from = " FROM (SELECT DATE '2024-01-01' AS \"d,1\", DATE '2024-01-02' AS \"d(1\","
        " 'ab ' AS \"it's\" FROM RDB$DATABASE)";
    EXPECT_EQ(ReadText(("SELECT {fn DAYOFYEAR(\"d,1\")}" + from).c_str()), "1");
    EXPECT_EQ(ReadText(("SELECT {fn DAYOFYEAR(\"d(1\")}" + from).c_str()), "2");
    EXPECT_EQ(ReadText(("SELECT {fn LENGTH(\"it's\")}" + from).c_str()), "2");
}

TEST_F(ScalarEscapeTest, EscapesCanBeNested) {
    EXPECT_EQ(ReadText("SELECT {fn LENGTH({fn CONCAT('a,b)', {fn RTRIM('c''  ')})})} FROM RDB$DATABASE"), "6");
}

// The translation is longer than the escape; many of them overran the buffer.
TEST_F(ScalarEscapeTest, ManyEscapesFitTheBuffer) {
    std::string sql = "SELECT 0";
    for (int i = 0; i < 400; ++i) {
        sql += "+{fn LENGTH('a')}";
    }
    sql += " FROM RDB$DATABASE";
    EXPECT_EQ(ReadText(sql.c_str()), "400");

    // SQLNativeSqlW can use only half of the buffer and report twice the length,
    // so give it room and check the text itself.
    std::vector<SQLCHAR> native(sql.size() * 8);
    SQLINTEGER length = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLNativeSql(hDbc, (SQLCHAR*)sql.c_str(), SQL_NTS,
        native.data(), (SQLINTEGER)native.size(), &length)));
    const std::string text((char*)native.data());
    EXPECT_EQ(text.find('{'), std::string::npos);
    const std::string end = " FROM RDB$DATABASE";
    ASSERT_GT(text.size(), end.size());
    EXPECT_EQ(text.substr(text.size() - end.size()), end);
}
