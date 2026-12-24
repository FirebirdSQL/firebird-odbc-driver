// tests/test_wide_characters.cpp - SQL_C_WCHAR and the ...W functions with characters
// outside ASCII. SQLWCHAR is UTF-16 on every platform, wchar_t is not.

#include "test_helpers.h"
#include <algorithm>
#include <cctype>
#include <cwchar>
#include <ios>
#include <memory>

namespace {

// The standard library need not support strings of unsigned short, which SQLWCHAR
// is on Linux and macOS
struct WideTraits {
    typedef SQLWCHAR char_type;
    typedef unsigned int int_type;
    typedef std::streamoff off_type;
    typedef std::streampos pos_type;
    typedef std::mbstate_t state_type;
    static void assign(char_type& to, const char_type& from) { to = from; }
    static char_type* assign(char_type* to, size_t n, char_type c) { return std::fill_n(to, n, c), to; }
    static bool eq(char_type a, char_type b) { return a == b; }
    static bool lt(char_type a, char_type b) { return a < b; }
    static int compare(const char_type* a, const char_type* b, size_t n) {
        for (size_t i = 0; i < n; ++i)
            if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
        return 0;
    }
    static size_t length(const char_type* s) { return SqlWcharLen(s); }
    static const char_type* find(const char_type* s, size_t n, const char_type& c) {
        const char_type* found = std::find(s, s + n, c);
        return found == s + n ? nullptr : found;
    }
    static char_type* move(char_type* to, const char_type* from, size_t n) { return (char_type*)memmove(to, from, n * sizeof(char_type)); }
    static char_type* copy(char_type* to, const char_type* from, size_t n) { return (char_type*)memcpy(to, from, n * sizeof(char_type)); }
    static char_type to_char_type(int_type c) { return (char_type)c; }
    static int_type to_int_type(char_type c) { return c; }
    static bool eq_int_type(int_type a, int_type b) { return a == b; }
    static int_type eof() { return 0xffffffff; }
    static int_type not_eof(int_type c) { return c == eof() ? 0 : c; }
};

typedef std::basic_string<SQLWCHAR, WideTraits> Wide;

Wide W(std::initializer_list<int> units) {
    Wide text;
    for (int unit : units) text.push_back((SQLWCHAR)unit);
    return text;
}

Wide W(const std::string& ascii) { return Wide(ascii.begin(), ascii.end()); }

const Wide ACCENTS = W({'a', 0xe9, 0x20ac, 'z'});
const Wide EMOJI = W({0xd83d, 0xde00, 'z'});
const Wide CJK = W({0x65e5, 0x672c, 0x8a9e});
const SQLWCHAR FILL = 0xA5A5;

std::string WithCharset(std::string connection, const std::string& charset) {
    std::string upper = connection;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return (char)toupper(c); });
    const size_t start = upper.find("CHARSET=");
    if (start != std::string::npos) {
        const size_t end = connection.find(';', start);
        connection.erase(start, end == std::string::npos ? std::string::npos : end - start + 1);
    }
    if (!connection.empty() && connection.back() != ';') connection += ';';
    return connection + "CHARSET=" + charset + ";";
}

}  // namespace

class WideCharactersTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!IsSkipped()) Reconnect("UTF8");
    }

    void Reconnect(const std::string& charset) {
        if (hStmt) SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        hStmt = SQL_NULL_HSTMT;
        SQLDisconnect(hDbc);
        SQLFreeHandle(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &hDbc), SQL_SUCCESS);
        // After SQLDriverConnect, unixODBC would convert the text itself and call the
        // driver's functions without W
        Wide connection = W(WithCharset(GetConnectionString(), charset));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnectW(hDbc, nullptr, &connection[0], SQL_NTS, nullptr, 0, nullptr,
                                                    SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    }

    void ExecW(const Wide& sql) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirectW(hStmt, (SQLWCHAR*)sql.c_str(), SQL_NTS))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    }

    std::string State() { return GetSqlState(SQL_HANDLE_STMT, hStmt); }

    // Reads column 1 of the current row and checks the length and the bytes after it
    Wide Get(SQLUSMALLINT column = 1) {
        std::vector<SQLWCHAR> buffer(400, FILL);
        SQLLEN ind = -9;
        const SQLRETURN rc = SQLGetData(hStmt, column, SQL_C_WCHAR, buffer.data(), 300 * sizeof(SQLWCHAR), &ind);
        EXPECT_EQ(rc, SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        if (rc != SQL_SUCCESS || ind < 0) return Wide();
        const size_t length = ind / sizeof(SQLWCHAR);
        EXPECT_EQ(buffer[length], 0);
        EXPECT_EQ(buffer[length + 1], FILL);
        return Wide(buffer.data(), length);
    }

    Wide Query(const std::string& sql) {
        ReallocStmt();
        ExecDirect(sql.c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        return Get();
    }

    SQLRETURN Bind(const Wide& text, SQLLEN* ind, SQLSMALLINT sqlType = SQL_WVARCHAR, SQLULEN size = 100, SQLUSMALLINT number = 1) {
        return SQLBindParameter(hStmt, number, SQL_PARAM_INPUT, SQL_C_WCHAR, sqlType, size, 0, (SQLPOINTER)text.data(), 0, ind);
    }
};

// ----- reading -----

TEST_F(WideCharactersTest, EveryTextType) {
    const struct { const char* type; bool padded; bool all; } types[] = {
        {"VARCHAR(20) CHARACTER SET UTF8", false, true},   {"CHAR(6) CHARACTER SET UTF8", true, true},
        {"VARCHAR(20) CHARACTER SET WIN1252", false, false}, {"CHAR(6) CHARACTER SET WIN1252", true, false},
        {"BLOB SUB_TYPE TEXT CHARACTER SET UTF8", false, true}, {"BLOB SUB_TYPE TEXT CHARACTER SET WIN1252", false, false},
    };
    for (const auto& type : types) {
        for (const Wide& text : {W("abc"), W(""), ACCENTS, EMOJI, CJK}) {
            if (!type.all && (text == EMOJI || text == CJK)) continue;
            if (text.empty() && type.padded) continue;
            SCOPED_TRACE(std::string(type.type) + " " + testing::PrintToString(std::vector<int>(text.begin(), text.end())));
            Wide expected = text;
            if (type.padded) expected.append(6 - (text.size() - (text == EMOJI)), ' ');

            const Wide sql = W("SELECT CAST('") + text + W(std::string("' AS ") + type.type + ") FROM RDB$DATABASE");
            ReallocStmt();
            ExecW(sql);
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(Get(), expected);

            ReallocStmt();
            SQLWCHAR bound[40];
            std::fill(bound, bound + 40, FILL);
            SQLLEN ind = 0;
            SQLBindCol(hStmt, 1, SQL_C_WCHAR, bound, 30 * sizeof(SQLWCHAR), &ind);
            ExecW(sql);
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            ASSERT_EQ(ind, (SQLLEN)(expected.size() * sizeof(SQLWCHAR)));
            EXPECT_EQ(Wide(bound, expected.size()), expected);
            EXPECT_EQ(bound[expected.size()], 0);
            EXPECT_EQ(bound[expected.size() + 1], FILL);
        }
    }
}

// The rest of the text comes with the next calls, and the length is that of the rest
TEST_F(WideCharactersTest, InPieces) {
    for (const char* type : {"VARCHAR(50) CHARACTER SET UTF8", "CHAR(11) CHARACTER SET UTF8", "BLOB SUB_TYPE TEXT CHARACTER SET UTF8"}) {
        const Wide text = W("12") + ACCENTS + CJK + W("90");
        for (int room = 2; room <= 13; ++room) {
            SCOPED_TRACE(std::string(type) + " " + std::to_string(room));
            ReallocStmt();
            ExecW(W("SELECT CAST('") + text + W(std::string("' AS ") + type + ") FROM RDB$DATABASE"));
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            Wide all;
            SQLRETURN rc = SQL_SUCCESS_WITH_INFO;
            for (int call = 0; call < 20 && rc == SQL_SUCCESS_WITH_INFO; ++call) {
                SQLWCHAR buffer[20];
                std::fill(buffer, buffer + 20, FILL);
                SQLLEN ind = 0;
                rc = SQLGetData(hStmt, 1, SQL_C_WCHAR, buffer, room * sizeof(SQLWCHAR), &ind);
                ASSERT_TRUE(SQL_SUCCEEDED(rc)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(ind, (SQLLEN)((text.size() - all.size()) * sizeof(SQLWCHAR)));
                EXPECT_EQ(buffer[room], FILL);
                if (rc == SQL_SUCCESS_WITH_INFO) EXPECT_EQ(State(), "01004");
                all += buffer;
            }
            EXPECT_EQ(all, text);
            SQLWCHAR more[4];
            EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, more, sizeof(more), nullptr), SQL_NO_DATA);
        }
    }
}

TEST_F(WideCharactersTest, ManyRowsOfDifferentLength) {
    TempTable table(this, "ODBC_TEST_WIDE", "ID INTEGER, T VARCHAR(200) CHARACTER SET UTF8, C CHAR(3) CHARACTER SET UTF8");
    ReallocStmt();
    ExecDirect("EXECUTE BLOCK AS DECLARE I INTEGER = 0; BEGIN WHILE (I < 200) DO BEGIN "
               "INSERT INTO ODBC_TEST_WIDE VALUES (:I, LPAD('', MOD(:I * 37, 200), _UTF8 X'E282AC'), IIF(MOD(:I, 3) = 0, NULL, _UTF8 X'C3A9')); "
               "I = I + 1; END END");
    Commit();
    ReallocStmt();
    ExecDirect("SELECT T, C FROM ODBC_TEST_WIDE ORDER BY ID");
    for (int i = 0; i < 200; ++i) {
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        ASSERT_EQ(Get(1), Wide(i * 37 % 200, (SQLWCHAR)0x20ac)) << i;
        ASSERT_EQ(Get(2), i % 3 ? W({0xe9, ' ', ' '}) : Wide()) << i;
    }
    EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
}

TEST_F(WideCharactersTest, LongBlob) {
    ReallocStmt();
    ExecDirect("EXECUTE BLOCK RETURNS (B BLOB SUB_TYPE TEXT CHARACTER SET UTF8) AS DECLARE I INTEGER = 0; "
               "DECLARE T VARCHAR(4000) CHARACTER SET UTF8; BEGIN B = ''; T = LPAD('', 3999, _UTF8 X'E282AC') || 'x'; "
               "WHILE (I < 10) DO BEGIN B = B || T; I = I + 1; END SUSPEND; END");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    std::vector<SQLWCHAR> buffer(40001);
    SQLLEN ind = 0;
    ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, buffer.data(), buffer.size() * sizeof(SQLWCHAR), &ind), SQL_SUCCESS);
    ASSERT_EQ(ind, (SQLLEN)(40000 * sizeof(SQLWCHAR)));
    for (int i = 0; i < 40000; ++i) ASSERT_EQ(buffer[i], i % 4000 == 3999 ? 'x' : 0x20ac) << i;
}

TEST_F(WideCharactersTest, BinaryBlobAsHexadecimal) {
    EXPECT_EQ(Query("SELECT CAST(X'00FF1A' AS BLOB SUB_TYPE BINARY) FROM RDB$DATABASE"), W("00FF1A"));
}

TEST_F(WideCharactersTest, NumbersAndDates) {
    const struct { const char* value; const char* text; } cases[] = {
        {"CAST(0 AS INTEGER)", "0"}, {"CAST(-12345 AS SMALLINT)", "-12345"}, {"CAST(-2147483648 AS INTEGER)", "-2147483648"},
        {"CAST(-9223372036854775808 AS BIGINT)", "-9223372036854775808"}, {"CAST(-1234.56 AS NUMERIC(9,2))", "-1234.56"},
        {"CAST(1.5 AS DOUBLE PRECISION)", "1.5"}, {"CAST(-0.25 AS FLOAT)", "-0.25"},
        {"DATE '2024-02-29'", "2024-02-29"}, {"TIME '23:59:58'", "23:59:58"}, {"TIME '01:02:03.4567'", "01:02:03.4567"},
        {"TIMESTAMP '2024-02-29 01:02:03'", "2024-02-29 01:02:03"}, {"TIMESTAMP '0001-01-01 00:00:00.0001'", "0001-01-01 00:00:00.0001"},
    };
    for (const auto& c : cases) EXPECT_EQ(Query(std::string("SELECT ") + c.value + " FROM RDB$DATABASE"), W(c.text)) << c.value;
}

// The first digits were left out without an error, and one byte was written too many
TEST_F(WideCharactersTest, NumbersThatDoNotFit) {
    const struct { const char* value; const char* text; int whole; } cases[] = {
        {"CAST(-12345 AS INTEGER)", "-12345", 6}, {"CAST(1234.56 AS NUMERIC(9,2))", "1234.56", 4},
        {"CAST(987654321012 AS BIGINT)", "987654321012", 12},
    };
    for (const auto& c : cases) {
        const int length = (int)strlen(c.text);
        for (bool wide : {false, true}) {
            const int unit = wide ? (int)sizeof(SQLWCHAR) : 1;
            for (int room = 1; room <= length + 1; ++room) {
                SCOPED_TRACE(std::string(c.value) + (wide ? " wide " : " ") + std::to_string(room));
                ReallocStmt();
                ExecDirect((std::string("SELECT ") + c.value + " FROM RDB$DATABASE").c_str());
                ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
                unsigned char buffer[64];
                memset(buffer, 0xA5, sizeof(buffer));
                SQLLEN ind = 0;
                const SQLRETURN rc = SQLGetData(hStmt, 1, wide ? SQL_C_WCHAR : SQL_C_CHAR, buffer, room * unit, &ind);
                EXPECT_EQ(buffer[room * unit], 0xA5) << "written after the end";
                if (room <= c.whole) {
                    EXPECT_EQ(rc, SQL_ERROR);
                    EXPECT_EQ(State(), "22003");
                    continue;
                }
                EXPECT_EQ(rc, room > length ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO);
                EXPECT_EQ(ind, length * unit);
                std::string got;
                for (int i = 0; i < room - 1; ++i) got.push_back((char)buffer[i * unit]);
                EXPECT_EQ(got, std::string(c.text).substr(0, room - 1));
            }
        }
    }
}

TEST_F(WideCharactersTest, DateThatDoesNotFit) {
    ReallocStmt();
    ExecDirect("SELECT DATE '2024-02-29' FROM RDB$DATABASE");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLWCHAR buffer[12];
    std::fill(buffer, buffer + 12, FILL);
    SQLLEN ind = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, buffer, 5 * sizeof(SQLWCHAR), &ind), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(Wide(buffer), W("2024"));
    EXPECT_EQ(buffer[5], FILL);
    EXPECT_EQ(ind, (SQLLEN)(10 * sizeof(SQLWCHAR)));
}

// ----- parameters -----

TEST_F(WideCharactersTest, ParametersOfEveryTextType) {
    for (const char* type : {"VARCHAR(20) CHARACTER SET UTF8", "BLOB SUB_TYPE TEXT CHARACTER SET UTF8"}) {
        TempTable table(this, "ODBC_TEST_WIDE", (std::string("T ") + type).c_str());
        for (const Wide& text : {W("abc"), ACCENTS, EMOJI, CJK}) {
            for (bool terminated : {true, false}) {
                SCOPED_TRACE(std::string(type) + " " + testing::PrintToString(std::vector<int>(text.begin(), text.end())));
                ReallocStmt();
                ExecIgnoreError("DELETE FROM ODBC_TEST_WIDE");
                ReallocStmt();
                // What follows the text must neither be read nor changed
                Wide buffer = text + W({terminated ? 0 : 'X', 'Y'});
                const Wide before = buffer;
                SQLLEN ind = terminated ? SQL_NTS : (SQLLEN)(text.size() * sizeof(SQLWCHAR));
                ASSERT_EQ(Bind(buffer, &ind, *type == 'B' ? SQL_WLONGVARCHAR : SQL_WVARCHAR), SQL_SUCCESS);
                ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_WIDE VALUES (?)", SQL_NTS), SQL_SUCCESS);
                for (int i = 0; i < 2; ++i) ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(buffer, before);
                ReallocStmt();
                ExecDirect("SELECT T FROM ODBC_TEST_WIDE");
                for (int i = 0; i < 2; ++i) {
                    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
                    EXPECT_EQ(Get(), text);
                }
                ReallocStmt();      // the table cannot be dropped while it is read
            }
        }
    }
}

// Compared by the server, so that two mistakes cannot cancel each other out
TEST_F(WideCharactersTest, TheServerGetsTheRightCharacters) {
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(20) CHARACTER SET UTF8");
    ReallocStmt();
    const Wide text = W({0xe9, 0x20ac, 0xd83d, 0xde00});
    SQLLEN ind = SQL_NTS;
    Bind(text, &ind);
    ExecDirect("INSERT INTO ODBC_TEST_WIDE VALUES (?)");
    EXPECT_EQ(Query("SELECT COUNT(*) FROM ODBC_TEST_WIDE WHERE CAST(T AS VARCHAR(80) CHARACTER SET OCTETS) = X'C3A9E282ACF09F9880'"), W("1"));
    EXPECT_EQ(Query("SELECT CHAR_LENGTH(T) FROM ODBC_TEST_WIDE"), W("3"));
}

TEST_F(WideCharactersTest, ParameterFillsTheColumn) {
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(4) CHARACTER SET UTF8");
    ReallocStmt();
    const Wide text = W({0xd83d, 0xde00, 0xd83d, 0xde01, 0xd83d, 0xde02, 0xd83d, 0xde03});
    SQLLEN ind = SQL_NTS;
    Bind(text, &ind, SQL_WVARCHAR, 4);
    ExecDirect("INSERT INTO ODBC_TEST_WIDE VALUES (?)");
    EXPECT_EQ(Query("SELECT T FROM ODBC_TEST_WIDE"), text);
}

// The text was changed in the application's own buffer
TEST_F(WideCharactersTest, DatesCanBeSentAgain) {
    TempTable table(this, "ODBC_TEST_WIDE", "D DATE, TS TIMESTAMP");
    ReallocStmt();
    const Wide date = W("2024-02-29"), timestamp = W("{ts '2024-02-29 01:02:03'}");
    const Wide dateBefore(date.c_str()), timestampBefore(timestamp.c_str());
    SQLLEN ind = SQL_NTS;
    Bind(date, &ind, SQL_TYPE_DATE, 10, 1);
    Bind(timestamp, &ind, SQL_TYPE_TIMESTAMP, 24, 2);
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_WIDE VALUES (?, ?)", SQL_NTS), SQL_SUCCESS);
    for (int i = 0; i < 3; ++i) ASSERT_EQ(SQLExecute(hStmt), SQL_SUCCESS) << i << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(date, dateBefore);
    EXPECT_EQ(timestamp, timestampBefore);
    EXPECT_EQ(Query("SELECT COUNT(*) FROM ODBC_TEST_WIDE WHERE D = DATE '2024-02-29' AND TS = TIMESTAMP '2024-02-29 01:02:03'"), W("3"));
}

TEST_F(WideCharactersTest, HalfACharacterIsRefused) {
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(20) CHARACTER SET UTF8, B BLOB SUB_TYPE TEXT CHARACTER SET UTF8");
    for (const char* column : {"T", "B"}) {
        for (const Wide& text : {W({'a', 0xd83d}), W({0xde00, 'a'})}) {
            ReallocStmt();
            SQLLEN ind = SQL_NTS;
            Bind(text, &ind, *column == 'B' ? SQL_WLONGVARCHAR : SQL_WVARCHAR);
            EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)(std::string("INSERT INTO ODBC_TEST_WIDE (") + column + ") VALUES (?)").c_str(), SQL_NTS), SQL_ERROR);
            EXPECT_EQ(State(), "22018");
        }
    }
    EXPECT_EQ(Query("SELECT COUNT(*) FROM ODBC_TEST_WIDE"), W("0"));
}

TEST_F(WideCharactersTest, PutDataInPieces) {
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(20) CHARACTER SET UTF8, B BLOB SUB_TYPE TEXT CHARACTER SET UTF8");
    const Wide text = W("1") + ACCENTS + EMOJI + EMOJI + CJK;
    for (const char* column : {"T", "B"}) {
        // Pieces of 1 and 3 also cut the characters of two code units in half
        for (size_t size : {1, 2, 3, 5, 100}) {
            SCOPED_TRACE(std::string(column) + " " + std::to_string(size));
            ReallocStmt();
            ExecIgnoreError("DELETE FROM ODBC_TEST_WIDE");
            ReallocStmt();
            SQLLEN ind = SQL_DATA_AT_EXEC;
            ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, *column == 'B' ? SQL_WLONGVARCHAR : SQL_WVARCHAR, 100, 0,
                                       (SQLPOINTER)1, 0, &ind), SQL_SUCCESS);
            ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)(std::string("INSERT INTO ODBC_TEST_WIDE (") + column + ") VALUES (?)").c_str(), SQL_NTS), SQL_SUCCESS);
            for (int execution = 0; execution < 2; ++execution) {
                ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
                SQLPOINTER token = nullptr;
                ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
                for (size_t i = 0; i < text.size(); i += size) {
                    Wide piece = text.substr(i, size);
                    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &piece[0], piece.size() * sizeof(SQLWCHAR)))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                }
                ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            }
            ReallocStmt();
            ExecDirect((std::string("SELECT ") + column + " FROM ODBC_TEST_WIDE").c_str());
            for (int i = 0; i < 2; ++i) {
                ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
                EXPECT_EQ(Get(), text);
            }
        }
    }
}

TEST_F(WideCharactersTest, PutDataEndsWithinACharacter) {
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(20) CHARACTER SET UTF8, B BLOB SUB_TYPE TEXT CHARACTER SET UTF8");
    for (const char* column : {"T", "B"}) {
        SCOPED_TRACE(column);
        ReallocStmt();
        SQLLEN ind = SQL_DATA_AT_EXEC;
        SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, *column == 'B' ? SQL_WLONGVARCHAR : SQL_WVARCHAR, 100, 0, (SQLPOINTER)1, 0, &ind);
        ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)(std::string("INSERT INTO ODBC_TEST_WIDE (") + column + ") VALUES (?)").c_str(), SQL_NTS), SQL_SUCCESS);
        SQLPOINTER token = nullptr;
        ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA);
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
        Wide half = W({'a', 0xd83d});
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &half[0], 2 * sizeof(SQLWCHAR))));
        EXPECT_EQ(SQLParamData(hStmt, &token), SQL_ERROR);
        EXPECT_EQ(State(), "22018");

        // The statement can be used again, and nothing is left of the first value
        ASSERT_EQ(SQLExecute(hStmt), SQL_NEED_DATA) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
        Wide whole = W("ok");
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, &whole[0], SQL_NTS)));
        ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        EXPECT_EQ(Query(std::string("SELECT ") + column + " FROM ODBC_TEST_WIDE WHERE " + column + " IS NOT NULL"), W("ok"));
    }
}

// ----- the ...W functions -----

TEST_F(WideCharactersTest, NamesOfColumnsAndTables) {
    const Wide name = W({'T', 0xe9, 0x20ac}) + CJK;
    const Wide quoted = W("\"") + name + W("\"");
    SQLExecDirectW(hStmt, (SQLWCHAR*)(W("DROP TABLE ") + quoted).c_str(), SQL_NTS);
    ReallocStmt();
    ExecW(W("CREATE TABLE ") + quoted + W(" (") + quoted + W(" INTEGER)"));
    ReallocStmt();
    ASSERT_EQ(SQLPrepareW(hStmt, (SQLWCHAR*)(W("SELECT * FROM ") + quoted).c_str(), SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    for (int room = 1; room <= (int)name.size() + 2; ++room) {
        SCOPED_TRACE(room);
        SQLWCHAR buffer[20];
        std::fill(buffer, buffer + 20, FILL);
        SQLSMALLINT length = -1, type, digits, nullable;
        SQLULEN size;
        const bool fits = room > (int)name.size();
        EXPECT_EQ(SQLDescribeColW(hStmt, 1, buffer, (SQLSMALLINT)room, &length, &type, &size, &digits, &nullable), fits ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO);
        EXPECT_EQ(Wide(buffer), name.substr(0, room - 1));
        EXPECT_EQ(buffer[room], FILL);
        EXPECT_EQ(length, (SQLSMALLINT)name.size());
        if (!fits) EXPECT_EQ(State(), "01004");

        std::fill(buffer, buffer + 20, FILL);
        EXPECT_EQ(SQLColAttributeW(hStmt, 1, SQL_DESC_NAME, buffer, (SQLSMALLINT)(room * sizeof(SQLWCHAR)), &length, nullptr), fits ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO);
        EXPECT_EQ(Wide(buffer), name.substr(0, room - 1));
        EXPECT_EQ(length, (SQLSMALLINT)(name.size() * sizeof(SQLWCHAR)));
    }

    ReallocStmt();
    ASSERT_EQ(SQLColumnsW(hStmt, nullptr, 0, nullptr, 0, (SQLWCHAR*)name.c_str(), SQL_NTS, nullptr, 0), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_EQ(Get(3), name);
    EXPECT_EQ(Get(4), name);

    ReallocStmt();
    ExecW(W("DROP TABLE ") + quoted);
}

TEST_F(WideCharactersTest, ErrorMessage) {
    const Wide name = ACCENTS + CJK;
    EXPECT_EQ(SQLExecDirectW(hStmt, (SQLWCHAR*)(W("SELECT \"") + name + W("\" FROM RDB$DATABASE")).c_str(), SQL_NTS), SQL_ERROR);
    SQLWCHAR state[7], message[600];
    std::fill(state, state + 7, FILL);
    SQLINTEGER native = 0;
    SQLSMALLINT length = 0;
    ASSERT_EQ(SQLGetDiagRecW(SQL_HANDLE_STMT, hStmt, 1, state, &native, message, 600, &length), SQL_SUCCESS);
    EXPECT_NE(Wide(message).find(name), Wide::npos);
    EXPECT_EQ(length, (SQLSMALLINT)Wide(message).size());
    EXPECT_EQ(Wide(state).size(), 5u);
    EXPECT_EQ(state[6], FILL);
}

// Issue #320: characters outside ASCII where a name is expected, and names with a percent sign
TEST_F(WideCharactersTest, MessageWithPartOfTheStatement) {
    for (const Wide& sql : {W("SELECT ") + CJK + W(" FROM RDB$DATABASE"), W("SELECT \"%s%n%s\" FROM RDB$DATABASE")}) {
        ReallocStmt();
        EXPECT_EQ(SQLExecDirectW(hStmt, (SQLWCHAR*)sql.c_str(), SQL_NTS), SQL_ERROR);
        SQLWCHAR state[6], message[600];
        SQLSMALLINT length = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDiagRecW(SQL_HANDLE_STMT, hStmt, 1, state, nullptr, message, 600, &length)));
        EXPECT_GT(length, 0);
    }
}

TEST_F(WideCharactersTest, StatementWithHalfACharacter) {
    const Wide sql = W("SELECT '") + W({0xd83d}) + W("' FROM RDB$DATABASE");
    EXPECT_EQ(SQLExecDirectW(hStmt, (SQLWCHAR*)sql.c_str(), SQL_NTS), SQL_ERROR);
    EXPECT_EQ(State(), "22018");
    EXPECT_EQ(SQLPrepareW(hStmt, (SQLWCHAR*)sql.c_str(), SQL_NTS), SQL_ERROR);
    EXPECT_EQ(State(), "22018");
}

TEST_F(WideCharactersTest, StatementWithALength) {
    const Wide sql = W("SELECT '") + ACCENTS + W("' FROM RDB$DATABASE") + W(" and more");
    ASSERT_EQ(SQLExecDirectW(hStmt, (SQLWCHAR*)sql.c_str(), (SQLINTEGER)sql.size() - 9), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_EQ(Get(), ACCENTS);
}

TEST_F(WideCharactersTest, NativeSqlAndInfo) {
    Wide sql = W("SELECT '") + ACCENTS + EMOJI + W("'");
    SQLWCHAR buffer[64];
    SQLINTEGER length = 0;
    ASSERT_EQ(SQLNativeSqlW(hDbc, &sql[0], SQL_NTS, buffer, 64, &length), SQL_SUCCESS);
    EXPECT_EQ(Wide(buffer), sql);
    EXPECT_EQ(length, (SQLINTEGER)sql.size());

    SQLSMALLINT bytes = 0;
    std::fill(buffer, buffer + 64, FILL);
    ASSERT_EQ(SQLGetInfoW(hDbc, SQL_DBMS_NAME, buffer, sizeof(buffer), &bytes), SQL_SUCCESS);
    const Wide name = buffer;
    EXPECT_EQ(bytes, (SQLSMALLINT)(name.size() * sizeof(SQLWCHAR)));
    std::fill(buffer, buffer + 64, FILL);
    EXPECT_EQ(SQLGetInfoW(hDbc, SQL_DBMS_NAME, buffer, 4 * sizeof(SQLWCHAR), &bytes), SQL_SUCCESS_WITH_INFO);
    EXPECT_EQ(Wide(buffer), name.substr(0, 3));
    EXPECT_EQ(buffer[4], FILL);
    EXPECT_EQ(bytes, (SQLSMALLINT)(name.size() * sizeof(SQLWCHAR)));
}

TEST_F(WideCharactersTest, ConnectAndCursorName) {
    SQLHDBC other = SQL_NULL_HDBC;
    ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_DBC, hEnv, &other), SQL_SUCCESS);
    Wide connection = W(WithCharset(GetConnectionString(), "UTF8"));
    SQLWCHAR out[2048];
    SQLSMALLINT length = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnectW(other, nullptr, &connection[0], SQL_NTS, out, 2048, &length, SQL_DRIVER_NOPROMPT)))
        << GetOdbcError(SQL_HANDLE_DBC, other);
    EXPECT_EQ(length, (SQLSMALLINT)Wide(out).size());
    EXPECT_NE(Wide(out).find(W("CHARSET=UTF8")), Wide::npos);
    SQLDisconnect(other);
    SQLFreeHandle(SQL_HANDLE_DBC, other);

    Wide name = W("MY_CURSOR");
    ASSERT_EQ(SQLSetCursorNameW(hStmt, &name[0], SQL_NTS), SQL_SUCCESS);
    SQLWCHAR buffer[32];
    ASSERT_EQ(SQLGetCursorNameW(hStmt, buffer, 32, &length), SQL_SUCCESS);
    EXPECT_EQ(Wide(buffer), name);
    EXPECT_EQ(length, 9);
}

#ifndef _WIN32
// ----- other character sets; on Windows these use the code page of the system -----

TEST_F(WideCharactersTest, ConnectionWithWin1252) {
    Reconnect("WIN1252");
    TempTable table(this, "ODBC_TEST_WIDE", "T VARCHAR(20) CHARACTER SET UTF8, W VARCHAR(20) CHARACTER SET WIN1252, B BLOB SUB_TYPE TEXT CHARACTER SET UTF8");
    ReallocStmt();
    SQLLEN ind = SQL_NTS;
    Bind(ACCENTS, &ind, SQL_WVARCHAR, 20, 1);
    Bind(ACCENTS, &ind, SQL_WVARCHAR, 20, 2);
    Bind(ACCENTS, &ind, SQL_WLONGVARCHAR, 20, 3);
    ExecDirect("INSERT INTO ODBC_TEST_WIDE VALUES (?, ?, ?)");
    for (const char* column : {"T", "W", "B"}) EXPECT_EQ(Query(std::string("SELECT ") + column + " FROM ODBC_TEST_WIDE"), ACCENTS) << column;
    EXPECT_EQ(Query("SELECT COUNT(*) FROM ODBC_TEST_WIDE WHERE CAST(T AS VARCHAR(80) CHARACTER SET OCTETS) = X'61C3A9E282AC7A'"), W("1"));

    ReallocStmt();
    Bind(CJK, &ind);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_WIDE (T) VALUES (?)", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(State(), "22018");
    ReallocStmt();
    EXPECT_EQ(SQLExecDirectW(hStmt, (SQLWCHAR*)(W("SELECT '") + CJK + W("' FROM RDB$DATABASE")).c_str(), SQL_NTS), SQL_ERROR);
    EXPECT_EQ(State(), "22018");
}

// Was taken for ISO8859_1
TEST_F(WideCharactersTest, ConnectionWithIso8859_13) {
    Reconnect("ISO8859_13");
    const Wide text = W({0x101, 0x17e});
    ExecW(W("SELECT '") + text + W("' FROM RDB$DATABASE"));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_EQ(Get(), text);
}
#endif

// A column without a character set may hold anything. All of it is returned.
TEST_F(WideCharactersTest, BadBytesInAColumnWithoutCharacterSet) {
    const Wide text = Query("SELECT CAST(X'61FF7A' AS VARCHAR(3) CHARACTER SET NONE) FROM RDB$DATABASE");
    ASSERT_EQ(text.size(), 3u);
    EXPECT_EQ(text[0], 'a');
    EXPECT_EQ(text[2], 'z');
}

// Each type starts at the beginning, and gets the text of the current row
TEST_F(WideCharactersTest, SameColumnWithDifferentTypes) {
    const char* columns[] = {"CAST(T AS CHAR(5) CHARACTER SET UTF8)", "CAST(T AS VARCHAR(5) CHARACTER SET UTF8)",
                             "CAST(T AS BLOB SUB_TYPE TEXT CHARACTER SET UTF8)"};
    for (const char* column : columns) {
        SCOPED_TRACE(column);
        ReallocStmt();
        ExecDirect(("SELECT " + std::string(column) + " FROM (SELECT _UTF8 X'C3A962636465' T, 1 N FROM RDB$DATABASE UNION ALL "
                    "SELECT _UTF8 X'7677787962', 2 FROM RDB$DATABASE) ORDER BY N").c_str());
        const std::string narrow[] = {"\xC3\xA9" "bcde", "vwxyb"};
        const Wide wide[] = {W({0xe9, 'b', 'c', 'd', 'e'}), W("vwxyb")};
        for (int row = 0; row < 2; ++row) {
            SCOPED_TRACE(row);
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            // In the second row, the first type isn't the one that was read last
            for (int turn = 0; turn < 3; ++turn) {
                char text[40] = "";
                SQLWCHAR wideText[40] = {};
                SQLLEN ind = 0;
                ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_SUCCESS);
                EXPECT_EQ(std::string(text), narrow[row]);
                EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_NO_DATA);
                // Only a part, so that the next type must start again
                ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, wideText, 3 * sizeof(SQLWCHAR), &ind), SQL_SUCCESS_WITH_INFO);
                EXPECT_EQ(Wide(wideText), wide[row].substr(0, 2));
                ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, wideText, sizeof(wideText), &ind), SQL_SUCCESS);
                EXPECT_EQ(Wide(wideText), wide[row].substr(2));
            }
        }
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
    }
}

TEST_F(WideCharactersTest, BoundColumnAndGetData) {
    for (const char* type : {"CHAR(5)", "VARCHAR(5)"}) {
        SCOPED_TRACE(type);
        ReallocStmt();
        ExecDirect(("SELECT CAST(T AS " + std::string(type) + " CHARACTER SET UTF8) FROM (SELECT 'first' T, 1 N FROM RDB$DATABASE UNION ALL "
                    "SELECT 'other', 2 FROM RDB$DATABASE UNION ALL SELECT 'third', 3 FROM RDB$DATABASE) ORDER BY N").c_str());
        SQLWCHAR bound[10] = {};
        SQLLEN boundInd = 0;
        ASSERT_EQ(SQLBindCol(hStmt, 1, SQL_C_WCHAR, bound, sizeof(bound), &boundInd), SQL_SUCCESS);
        for (const char* expected : {"first", "other", "third"}) {
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            EXPECT_EQ(Wide(bound), W(expected));
            SQLWCHAR text[10] = {};
            SQLLEN ind = 0;
            ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, text, sizeof(text), &ind), SQL_SUCCESS);
            EXPECT_EQ(Wide(text), W(expected));
            char narrow[10] = "";
            ASSERT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, narrow, sizeof(narrow), &ind), SQL_SUCCESS);
            EXPECT_STREQ(narrow, expected);
        }
    }
}

// CHAR(n) has n characters, not n bytes, and not as many as the server has room for
TEST_F(WideCharactersTest, CharColumnReadAsBytes) {
    const struct { const char* hex; std::string value; } cases[] = {
        {"C3A9C3A9C3A9C3A9C3A9", "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"},
        {"F09F9880F09F9880F09F9880F09F9880F09F9880", "\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"},
        {"C3A962", "\xC3\xA9" "b   "},
        {"6162636465", "abcde"},
        {"20", "     "},
    };
    for (const auto& c : cases) {
        const std::string sql = std::string("SELECT CAST(_UTF8 X'") + c.hex + "' AS CHAR(5) CHARACTER SET UTF8) FROM RDB$DATABASE";
        for (SQLSMALLINT type : {SQL_C_CHAR, SQL_C_BINARY}) {
            SCOPED_TRACE(std::string(c.hex) + (type == SQL_C_CHAR ? " char" : " binary"));
            char text[60];
            SQLLEN ind = 0;

            ReallocStmt();
            ExecDirect(sql.c_str());
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            ASSERT_EQ(SQLGetData(hStmt, 1, type, text, sizeof(text), &ind), SQL_SUCCESS);
            ASSERT_EQ(ind, (SQLLEN)c.value.size());
            EXPECT_EQ(std::string(text, ind), c.value);
            EXPECT_EQ(SQLGetData(hStmt, 1, type, text, sizeof(text), &ind), SQL_NO_DATA);

            // Bound
            ReallocStmt();
            ASSERT_EQ(SQLBindCol(hStmt, 1, type, text, sizeof(text), &ind), SQL_SUCCESS);
            ExecDirect(sql.c_str());
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            ASSERT_EQ(ind, (SQLLEN)c.value.size());
            EXPECT_EQ(std::string(text, ind), c.value);

            // In pieces
            ReallocStmt();
            ExecDirect(sql.c_str());
            ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
            std::string all;
            SQLRETURN ret;
            while (SQL_SUCCEEDED(ret = SQLGetData(hStmt, 1, type, text, 4, &ind))) {
                // The driver terminates text for SQL_C_BINARY too
                all.append(text, ind < 3 ? ind : 3);
                ASSERT_LE(all.size(), c.value.size());
            }
            EXPECT_EQ(ret, SQL_NO_DATA);
            EXPECT_EQ(all, c.value);
        }
    }
}

// Without a version that fits, the driver manager of Windows takes the driver for an
// old one, and refuses SQL_C_GUID
TEST_F(WideCharactersTest, OdbcVersionFitsItsPrescribedForm) {
    SQLWCHAR wide[6] = {};
    SQLSMALLINT length = 0;
    ASSERT_EQ(SQLGetInfoW(hDbc, SQL_DRIVER_ODBC_VER, wide, sizeof(wide), &length), SQL_SUCCESS);
    EXPECT_EQ(Wide(wide), W("03.51"));
    EXPECT_EQ(length, 5 * (int)sizeof(SQLWCHAR));
    char narrow[6] = "";
    ASSERT_EQ(SQLGetInfo(hDbc, SQL_DRIVER_ODBC_VER, narrow, sizeof(narrow), &length), SQL_SUCCESS);
    EXPECT_STREQ(narrow, "03.51");
}
