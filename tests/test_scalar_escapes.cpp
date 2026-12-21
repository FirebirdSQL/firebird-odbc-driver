// tests/test_scalar_escapes.cpp — Verify ODBC scalar function escape sequences

#include "test_helpers.h"
#include <cstdlib>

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
