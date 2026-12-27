// tests/test_streamed_parameters.cpp - output parameters that are read in parts with
// SQLGetData (ODBC 3.8): SQL_PARAM_OUTPUT_STREAM and SQL_PARAM_INPUT_OUTPUT_STREAM

#include "test_helpers.h"
#include <algorithm>
#include <string>
#include <vector>

namespace {
const SQLSMALLINT OUTPUT_STREAM = 16;           // SQL_PARAM_OUTPUT_STREAM
const SQLSMALLINT INPUT_OUTPUT_STREAM = 8;      // SQL_PARAM_INPUT_OUTPUT_STREAM
const SQLRETURN DATA_AVAILABLE = 101;           // SQL_PARAM_DATA_AVAILABLE
const SQLSMALLINT APD_TYPE = -100;              // SQL_APD_TYPE
}

class StreamedParameterTest : public OdbcConnectedTest {
protected:
    // unixODBC refuses the new types for programs of older versions
    StreamedParameterTest() { odbcVersion = 380; }

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;
        table = std::make_unique<TempTable>(this, "ODBC_TEST_STREAM", "ID INTEGER, TXT BLOB SUB_TYPE TEXT, BIN BLOB SUB_TYPE BINARY");
        text = Pattern(100000, 'a', 26);
        binary = Pattern(70001, '\0', 251);
        SQLINTEGER id = 1;
        SQLLEN textLength = (SQLLEN)text.size(), binaryLength = (SQLLEN)binary.size();
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
        SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, text.size(), 0, &text[0], textLength, &textLength);
        SQLBindParameter(hStmt, 3, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_LONGVARBINARY, binary.size(), 0, &binary[0], binaryLength, &binaryLength);
        ExecDirect("INSERT INTO ODBC_TEST_STREAM VALUES (?, ?, ?)");
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        ExecDirect("CREATE OR ALTER PROCEDURE ODBC_TEST_STREAM_P (N INTEGER) RETURNS (TXT BLOB SUB_TYPE TEXT, NUM INTEGER, BIN BLOB SUB_TYPE BINARY, SHORT VARCHAR(20)) AS "
                   "BEGIN SELECT TXT, BIN FROM ODBC_TEST_STREAM WHERE ID = :N INTO TXT, BIN; NUM = N * 10; SHORT = 'short ' || N; "
                   "IF (N >= 100) THEN INSERT INTO ODBC_TEST_STREAM (ID) VALUES (:N); END");
        Commit();
        ReallocStmt();
    }
    void TearDown() override {
        if (table) {
            SQLCancel(hStmt);   // some tests stop between two parameters
            ReallocStmt();
            SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
            ExecIgnoreError("DROP PROCEDURE ODBC_TEST_STREAM_P");
            table.reset();
        }
        OdbcConnectedTest::TearDown();
    }

    static std::string Pattern(size_t length, char first, int values) {
        std::string result(length, ' ');
        for (size_t i = 0; i < length; ++i) result[i] = (char)(first + (i * 7 + i / 1000) % values);
        return result;
    }
    static SQLPOINTER Token(intptr_t n) { return (SQLPOINTER)n; }

    // Every output is streamed; the token is the number of the parameter
    void BindStreams() {
        ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &n, 0, NULL), SQL_SUCCESS);
        Stream(2, SQL_C_CHAR, SQL_LONGVARCHAR);
        Stream(3, SQL_C_SLONG, SQL_INTEGER);
        Stream(4, SQL_C_BINARY, SQL_LONGVARBINARY);
        Stream(5, SQL_C_CHAR, SQL_VARCHAR);
    }
    void Stream(int param, SQLSMALLINT cType, SQLSMALLINT sqlType) {
        ASSERT_EQ(SQLBindParameter(hStmt, (SQLUSMALLINT)param, OUTPUT_STREAM, cType, sqlType, 20, 0, Token(param), 0, NULL), SQL_SUCCESS)
            << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    SQLRETURN Call() { return SQLExecDirect(hStmt, (SQLCHAR*)"{call ODBC_TEST_STREAM_P(?, ?, ?, ?, ?)}", SQL_NTS); }

    void ExpectNext(int param) {
        SQLPOINTER token = nullptr;
        ASSERT_EQ(SQLParamData(hStmt, &token), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(token, Token(param));
    }
    // The value is not wanted. unixODBC goes on only if at least a part of it was read.
    void Skip(int param) {
        ASSERT_NO_FATAL_FAILURE(ExpectNext(param));
#ifndef _WIN32
        char part[20];
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, (SQLUSMALLINT)param, SQL_C_CHAR, part, sizeof(part), NULL))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
#endif
    }
    void ExpectEnd() {
        SQLPOINTER token = nullptr;
        EXPECT_EQ(SQLParamData(hStmt, &token), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }
    // Reads a value in parts of this many bytes
    std::string Read(int param, SQLSMALLINT cType, size_t size) {
        std::string result;
        std::vector<char> part(size + 1);
        for (;;) {
            SQLLEN length = -99;
            part[size] = '#';
            const SQLRETURN ret = SQLGetData(hStmt, (SQLUSMALLINT)param, cType, part.data(), (SQLLEN)size, &length);
            EXPECT_EQ(part[size], '#') << "written behind the buffer";
            if (ret == SQL_NO_DATA) return result;
            if (!SQL_SUCCEEDED(ret)) {
                ADD_FAILURE() << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                return result;
            }
            const size_t room = cType == SQL_C_BINARY ? size : size - 1;
            result.append(part.data(), (std::min)(room, (size_t)length));
            if (ret == SQL_SUCCESS) return result;
        }
    }
    // Another connection sees only what is committed
    int CommittedRows(int id) {
        SQLHDBC dbc = SQL_NULL_HDBC;
        SQLHSTMT stmt = SQL_NULL_HSTMT;
        SQLINTEGER count = -1;
        SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &dbc);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(dbc, NULL, (SQLCHAR*)GetConnectionString().c_str(), SQL_NTS, NULL, 0, NULL, SQL_DRIVER_NOPROMPT)));
        SQLAllocHandle(SQL_HANDLE_STMT, dbc, &stmt);
        EXPECT_TRUE(SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)("SELECT COUNT(*) FROM ODBC_TEST_STREAM WHERE ID = " + std::to_string(id)).c_str(), SQL_NTS)));
        SQLFetch(stmt);
        SQLGetData(stmt, 1, SQL_C_SLONG, &count, 0, NULL);
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        SQLDisconnect(dbc);
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        return count;
    }
    // The statement can be used for something else
    void ExpectUsable() {
        SQLFreeStmt(hStmt, SQL_RESET_PARAMS);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT 7 FROM RDB$DATABASE", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLINTEGER value = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &value, 0, NULL), SQL_SUCCESS);
        EXPECT_EQ(value, 7);
        SQLFreeStmt(hStmt, SQL_CLOSE);
    }

    std::unique_ptr<TempTable> table;
    std::string text, binary;
    SQLINTEGER n = 1;
};

TEST_F(StreamedParameterTest, ReadsBlobsInParts) {
    BindStreams();
    for (size_t size : {1000, 32768, 200000}) {
        SCOPED_TRACE(size);
        ASSERT_EQ(Call(), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
        EXPECT_TRUE(Read(2, SQL_C_CHAR, size) == text);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(3));
        SQLINTEGER number = 0;
        EXPECT_EQ(SQLGetData(hStmt, 3, SQL_C_SLONG, &number, 0, NULL), SQL_SUCCESS);
        EXPECT_EQ(number, 10);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(4));
        EXPECT_TRUE(Read(4, SQL_C_BINARY, size) == binary);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(5));
        EXPECT_EQ(Read(5, SQL_C_CHAR, 4), "short 1");
        ExpectEnd();
    }
}

TEST_F(StreamedParameterTest, PreparedStatementRunsAgain) {
    BindStreams();
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"EXECUTE PROCEDURE ODBC_TEST_STREAM_P(?)", SQL_NTS), SQL_SUCCESS);
    for (n = 1; n <= 3; ++n) {
        SCOPED_TRACE(n);
        ASSERT_EQ(SQLExecute(hStmt), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
        SQLLEN length = 0;
        char part[11];
        if (n == 1) {
            EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, part, sizeof(part), &length), SQL_SUCCESS_WITH_INFO);
            EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004");
            EXPECT_EQ(std::string(part), text.substr(0, 10));
        } else {
            EXPECT_EQ(SQLGetData(hStmt, 2, SQL_C_CHAR, part, sizeof(part), &length), SQL_SUCCESS);
            EXPECT_EQ(length, SQL_NULL_DATA);
        }
        ASSERT_NO_FATAL_FAILURE(Skip(3));   // the rest of the last one is given up
        ASSERT_NO_FATAL_FAILURE(Skip(4));
        ASSERT_NO_FATAL_FAILURE(ExpectNext(5));
        EXPECT_EQ(Read(5, SQL_C_CHAR, 50), "short " + std::to_string(n));
        ExpectEnd();
    }
}

// The type of SQLGetData counts, or that of the binding with SQL_APD_TYPE
TEST_F(StreamedParameterTest, OtherTypes) {
    BindStreams();
    ASSERT_EQ(Call(), DATA_AVAILABLE);
    ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
    std::vector<SQLWCHAR> wide(text.size() + 1);
    SQLLEN length = 0;
    ASSERT_EQ(SQLGetData(hStmt, 2, SQL_C_WCHAR, wide.data(), (SQLLEN)(wide.size() * sizeof(SQLWCHAR)), &length), SQL_SUCCESS);
    EXPECT_EQ(length, (SQLLEN)(text.size() * sizeof(SQLWCHAR)));
    EXPECT_TRUE(std::equal(text.begin(), text.end(), wide.begin()));
    ASSERT_NO_FATAL_FAILURE(ExpectNext(3));
    EXPECT_EQ(Read(3, SQL_C_CHAR, 20), "10");
    ASSERT_NO_FATAL_FAILURE(Skip(4));
    ASSERT_NO_FATAL_FAILURE(ExpectNext(5));
#ifdef _WIN32    // unixODBC doesn't know SQL_APD_TYPE
    EXPECT_EQ(Read(5, APD_TYPE, 20), "short 1");
#else
    EXPECT_EQ(Read(5, SQL_C_DEFAULT, 20), "short 1");
#endif
    ExpectEnd();
}

// The bound parameters are filled, and only the others are streamed
TEST_F(StreamedParameterTest, TogetherWithBoundParameters) {
    SQLINTEGER number = 0;
    char shortText[21] = "";
    SQLLEN length = 0;
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &n, 0, NULL), SQL_SUCCESS);
    Stream(2, SQL_C_CHAR, SQL_LONGVARCHAR);
    ASSERT_EQ(SQLBindParameter(hStmt, 3, SQL_PARAM_OUTPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &number, 0, NULL), SQL_SUCCESS);
    Stream(4, SQL_C_BINARY, SQL_LONGVARBINARY);
    ASSERT_EQ(SQLBindParameter(hStmt, 5, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_VARCHAR, 20, 0, shortText, sizeof(shortText), &length), SQL_SUCCESS);
    ASSERT_EQ(Call(), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
    EXPECT_TRUE(Read(2, SQL_C_CHAR, 5000) == text);
    ASSERT_NO_FATAL_FAILURE(ExpectNext(4));
    EXPECT_TRUE(Read(4, SQL_C_BINARY, 5000) == binary);
    ExpectEnd();
    EXPECT_EQ(number, 10);
    EXPECT_STREQ(shortText, "short 1");

    // Bound with a buffer instead of the token
    std::vector<char> buffer(text.size() + 1);
    ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_LONGVARCHAR, text.size(), 0, buffer.data(), (SQLLEN)buffer.size(), &length), SQL_SUCCESS);
    ASSERT_EQ(Call(), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_NO_FATAL_FAILURE(Skip(4));
    ExpectEnd();
    EXPECT_TRUE(text == buffer.data());
}

TEST_F(StreamedParameterTest, OnlyTheAvailableParameterCanBeRead) {
    BindStreams();
    ASSERT_EQ(Call(), DATA_AVAILABLE);
    SQLINTEGER number = 0;
    EXPECT_EQ(SQLGetData(hStmt, 3, SQL_C_SLONG, &number, 0, NULL), SQL_ERROR);  // SQLParamData comes first
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY010");
    ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
    for (int param : {1, 3, 6}) {
        EXPECT_EQ(SQLGetData(hStmt, (SQLUSMALLINT)param, SQL_C_SLONG, &number, 0, NULL), SQL_ERROR) << param;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "07009") << param;
    }
    EXPECT_TRUE(Read(2, SQL_C_CHAR, 5000) == text);
}

// The first value is input that is sent at execution, and the token serves both
TEST_F(StreamedParameterTest, InputAtExecution) {
    SQLLEN atExecution = SQL_DATA_AT_EXEC;
    for (SQLSMALLINT type : {(SQLSMALLINT)SQL_PARAM_INPUT, INPUT_OUTPUT_STREAM}) {
        SCOPED_TRACE(type);
        ASSERT_EQ(SQLBindParameter(hStmt, 1, type, SQL_C_SLONG, SQL_INTEGER, 0, 0, Token(1), 0, &atExecution), SQL_SUCCESS);
        ASSERT_EQ(SQLBindParameter(hStmt, 2, INPUT_OUTPUT_STREAM, SQL_C_CHAR, SQL_LONGVARCHAR, 0, 0, Token(2), 0, &atExecution), SQL_SUCCESS);
        for (int i = 0; i < 2; ++i) {
            ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"{call ODBC_TEST_STREAM_P(?, ?)}", SQL_NTS), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            SQLPOINTER token = nullptr;
            ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
            ASSERT_EQ(token, Token(1));
            ASSERT_EQ(SQLPutData(hStmt, &n, 0), SQL_SUCCESS);
            ASSERT_EQ(SQLParamData(hStmt, &token), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);  // executed
#ifdef _WIN32
            ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
#else       // unixODBC expects SQLGetData at once
            ASSERT_EQ(token, Token(2));
#endif
            EXPECT_TRUE(Read(2, SQL_C_CHAR, 5000) == text);
            ExpectEnd();
        }
        ReallocStmt();
    }
}

// Without data at execution there is no value, only a token that is no address
TEST_F(StreamedParameterTest, InputWithoutDataAtExecutionIsRefused) {
    SQLLEN length = 4;
    for (SQLLEN* indicator : {(SQLLEN*)nullptr, &length}) {
        ASSERT_EQ(SQLBindParameter(hStmt, 1, INPUT_OUTPUT_STREAM, SQL_C_SLONG, SQL_INTEGER, 0, 0, Token(1), 0, indicator), SQL_SUCCESS);
        EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", SQL_NTS), SQL_ERROR);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HY090");
    }
    length = SQL_NULL_DATA;     // NULL needs no value
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLINTEGER value = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_SLONG, &value, 0, &length), SQL_SUCCESS);
    EXPECT_EQ(length, SQL_NULL_DATA);
}

TEST_F(StreamedParameterTest, OtherStatementsRefuseThem) {
    Stream(1, SQL_C_SLONG, SQL_INTEGER);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", SQL_NTS), SQL_ERROR);
    ReallocStmt();
    BindStreams();
    ASSERT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)2, 0), SQL_SUCCESS);
    EXPECT_EQ(Call(), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "HYC00");
}

TEST_F(StreamedParameterTest, InsertReturning) {
    Stream(1, SQL_C_CHAR, SQL_VARCHAR);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_STREAM (ID) VALUES (55) RETURNING 'row ' || ID", SQL_NTS), DATA_AVAILABLE)
        << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_NO_FATAL_FAILURE(ExpectNext(1));
    EXPECT_EQ(Read(1, SQL_C_CHAR, 3), "row 55");
    ExpectEnd();
    EXPECT_EQ(CommittedRows(55), 1);
}

TEST_F(StreamedParameterTest, ReturnValue) {
    ExecDirect("CREATE OR ALTER PROCEDURE ODBC_TEST_STREAM_P (N INTEGER) RETURNS (R BLOB SUB_TYPE TEXT) AS "
               "BEGIN SELECT TXT FROM ODBC_TEST_STREAM WHERE ID = :N INTO R; END");
    Commit();
    ReallocStmt();
    Stream(1, SQL_C_CHAR, SQL_LONGVARCHAR);
    ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &n, 0, NULL), SQL_SUCCESS);
    ASSERT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"{? = call ODBC_TEST_STREAM_P(?)}", SQL_NTS), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_NO_FATAL_FAILURE(ExpectNext(1));
    EXPECT_TRUE(Read(1, SQL_C_CHAR, 5000) == text);
    ExpectEnd();
}

// ===== Giving up the rest =====

// With autocommit, what the procedure has done is committed at the end, however it comes
TEST_F(StreamedParameterTest, CommitsWhenTheProgramStops) {
    SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
    const char* ways[] = {"end", "SQLMoreResults", "SQLFreeStmt", "SQLCancel", "SQLFreeHandle"};
    for (int way = 0; way < 5; ++way) {
#ifndef _WIN32
        if (way == 2 || way == 4) continue;     // unixODBC refuses them, SQLCancel is the way there
#endif
        for (bool reading : {false, true}) {
            SCOPED_TRACE(std::string(ways[way]) + (reading ? ", after a part" : ", at once"));
            n = 100 + way * 2 + reading;
            BindStreams();
            ASSERT_EQ(Call(), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(CommittedRows(n), 0);     // the values are still to come
            if (reading) {
                for (int param = 2; param < 5; ++param) ASSERT_NO_FATAL_FAILURE(Skip(param));
                ASSERT_NO_FATAL_FAILURE(ExpectNext(5));
                char part[3];
                EXPECT_EQ(SQLGetData(hStmt, 5, SQL_C_CHAR, part, sizeof(part), NULL), SQL_SUCCESS_WITH_INFO);
            }
            switch (way) {
            case 0:
                for (int param = 2; !reading && param <= 5; ++param) ASSERT_NO_FATAL_FAILURE(Skip(param));
                ExpectEnd();
                break;
            case 1: EXPECT_EQ(SQLMoreResults(hStmt), SQL_NO_DATA); break;
            case 2: EXPECT_EQ(SQLFreeStmt(hStmt, SQL_CLOSE), SQL_SUCCESS); break;
            case 3: EXPECT_EQ(SQLCancel(hStmt), SQL_SUCCESS); break;
            case 4: ReallocStmt(); break;
            }
            EXPECT_EQ(CommittedRows(n), 1);
            ReallocStmt();
        }
    }
}

TEST_F(StreamedParameterTest, StatementWorksAfterGivingUp) {
#ifdef _WIN32
    const int ways = 2;
#else
    const int ways = 1;     // unixODBC refuses SQLFreeStmt here
#endif
    for (int way = 0; way < ways; ++way) {
        BindStreams();
        ASSERT_EQ(Call(), DATA_AVAILABLE);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
        EXPECT_EQ(way ? SQLFreeStmt(hStmt, SQL_CLOSE) : SQLCancel(hStmt), SQL_SUCCESS);
        SQLPOINTER token = nullptr;
        EXPECT_EQ(SQLParamData(hStmt, &token), SQL_ERROR);
        ASSERT_EQ(Call(), DATA_AVAILABLE) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_NO_FATAL_FAILURE(ExpectNext(2));
        EXPECT_TRUE(Read(2, SQL_C_CHAR, 5000) == text);
        EXPECT_EQ(SQLCancel(hStmt), SQL_SUCCESS);
        ASSERT_NO_FATAL_FAILURE(ExpectUsable());
    }
}
