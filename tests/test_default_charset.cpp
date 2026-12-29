// tests/test_default_charset.cpp - the character set of a connection without CHARSET

#include "test_helpers.h"
#include <algorithm>
#include <cctype>
#include <memory>
#include <utility>
#include <vector>

class DefaultCharsetTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!IsSkipped()) Reconnect("");
    }

#ifdef _WIN32
    // Windows only uses the character set of columns and blobs with this
    const std::string OWN_CHARSET = "COLUMNCHARSET=Y;";
#else
    const std::string OWN_CHARSET = "";
#endif

    // charset is what to add to the connection string without CHARSET
    void Reconnect(const std::string& charset) {
        if (hStmt) SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        hStmt = SQL_NULL_HSTMT;
        SQLDisconnect(hDbc);
        // The same handle: the settings of the last connection string must be gone
        std::string connection = GetConnectionString(), upper = connection;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return (char)toupper(c); });
        const size_t start = upper.find("CHARSET=");
        if (start != std::string::npos) {
            const size_t end = connection.find(';', start);
            connection.erase(start, end == std::string::npos ? std::string::npos : end - start + 1);
        }
        connection += ";" + charset;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, nullptr, (SQLCHAR*)connection.c_str(), SQL_NTS, nullptr, 0, nullptr,
                                                   SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    }

    std::string Query(const std::string& sql) {
        ReallocStmt();
        ExecDirect(sql.c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        char text[200] = "";
        SQLLEN ind = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind)));
        return text;
    }

    std::string ConnectionCharset() {
        return Query("SELECT TRIM(C.RDB$CHARACTER_SET_NAME) FROM MON$ATTACHMENTS A JOIN RDB$CHARACTER_SETS C "
                     "ON C.RDB$CHARACTER_SET_ID = A.MON$CHARACTER_SET_ID WHERE A.MON$ATTACHMENT_ID = CURRENT_CONNECTION");
    }
};

TEST_F(DefaultCharsetTest, IsNone) { EXPECT_EQ(ConnectionCharset(), "NONE"); }

TEST_F(DefaultCharsetTest, EmptyMeansDefault) {
    Reconnect("CHARSET=UTF8;");
    Reconnect("CHARSET=;");
    EXPECT_EQ(ConnectionCharset(), "NONE");
}

TEST_F(DefaultCharsetTest, OthersCanBeChosen) {
    for (const char* charset : {"NONE", "WIN1252", "ISO8859_1", "UTF8"}) {
        Reconnect(std::string("CHARSET=") + charset + ";");
        EXPECT_EQ(ConnectionCharset(), charset);
    }
}

TEST_F(DefaultCharsetTest, TextIsConverted) {
    Reconnect("CHARSET=UTF8;");
    TempTable table(this, "ODBC_TEST_CHARSET", "W VARCHAR(10) CHARACTER SET WIN1252, U VARCHAR(10) CHARACTER SET UTF8, N VARCHAR(10) CHARACTER SET NONE");
    ReallocStmt();
    char text[] = "\xC3\xA9\xE2\x82\xAC";       // e with acute accent, euro sign
    SQLLEN ind = SQL_NTS;
    for (SQLUSMALLINT i = 1; i <= 3; ++i)
        ASSERT_EQ(SQLBindParameter(hStmt, i, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, text, 0, &ind), SQL_SUCCESS);
    ExecDirect("INSERT INTO ODBC_TEST_CHARSET VALUES (?, ?, ?)");
    Commit();
    for (const char* column : {"W", "U", "N"}) EXPECT_EQ(Query(std::string("SELECT ") + column + " FROM ODBC_TEST_CHARSET"), text) << column;
    EXPECT_EQ(Query("SELECT OCTET_LENGTH(W) || ' ' || OCTET_LENGTH(U) || ' ' || OCTET_LENGTH(N) FROM ODBC_TEST_CHARSET"), "2 5 5");

    // With NONE, which is the default, the text comes as it is stored
    for (const char* charset : {"CHARSET=NONE;", ""}) {
        Reconnect(charset);
        EXPECT_EQ(Query("SELECT W FROM ODBC_TEST_CHARSET"), "\xE9\x80") << charset;
        EXPECT_EQ(Query("SELECT U FROM ODBC_TEST_CHARSET"), text) << charset;
    }
    ReallocStmt();
}

// Without CHARSET, the server still says which character set each column has, and wide
// text is converted from and to that
TEST_F(DefaultCharsetTest, WideTextUsesTheCharacterSetOfTheColumn) {
    Reconnect(OWN_CHARSET);
    TempTable table(this, "ODBC_TEST_CHARSET", "W VARCHAR(10) CHARACTER SET WIN1252, C VARCHAR(10) CHARACTER SET WIN1251, U VARCHAR(10) CHARACTER SET UTF8");
    ReallocStmt();
    SQLWCHAR latin[] = {0xe9, 0x20ac}, cyrillic[] = {0x416, 0x44f};
    SQLWCHAR* texts[] = {latin, cyrillic, cyrillic};
    SQLLEN ind = sizeof(latin);
    for (SQLUSMALLINT i = 1; i <= 3; ++i)
        ASSERT_EQ(SQLBindParameter(hStmt, i, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR, 10, 0, texts[i - 1], sizeof(latin), &ind), SQL_SUCCESS);
    ExecDirect("INSERT INTO ODBC_TEST_CHARSET VALUES (?, ?, ?)");
    Commit();
    EXPECT_EQ(Query("SELECT W FROM ODBC_TEST_CHARSET"), "\xE9\x80");
    EXPECT_EQ(Query("SELECT C FROM ODBC_TEST_CHARSET"), "\xC6\xFF");
    EXPECT_EQ(Query("SELECT U FROM ODBC_TEST_CHARSET"), "\xD0\x96\xD1\x8F");
    ReallocStmt();
    ExecDirect("SELECT W, C, U FROM ODBC_TEST_CHARSET");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    for (SQLUSMALLINT i = 1; i <= 3; ++i) {
        SQLWCHAR text[11] = {};
        EXPECT_EQ(SQLGetData(hStmt, i, SQL_C_WCHAR, text, sizeof(text), &ind), SQL_SUCCESS);
        EXPECT_EQ(ind, (SQLLEN)sizeof(latin)) << i;
        EXPECT_TRUE(std::equal(texts[i - 1], texts[i - 1] + 2, text)) << i;
    }
    ReallocStmt();
    // A character that isn't in the character set of the column
    ind = sizeof(SQLWCHAR);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR, 10, 0, cyrillic, sizeof(cyrillic), &ind), SQL_SUCCESS);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"UPDATE ODBC_TEST_CHARSET SET W = ?", SQL_NTS), SQL_ERROR);
    EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22018");
    ReallocStmt();
}

// The setting is off on Windows if nothing is said, and always on elsewhere
TEST_F(DefaultCharsetTest, ColumnCharset) {
    const auto read = [&](const char* sql) {
        ReallocStmt();
        ExecDirect(sql);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLWCHAR text[11] = {};
        SQLLEN ind = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, text, sizeof(text), &ind), SQL_SUCCESS);
        const std::vector<unsigned> units(text, text + ind / sizeof(SQLWCHAR));
        ReallocStmt();
        return units;
    };
    typedef std::vector<unsigned> Units;
    const char* column = "SELECT CAST(_WIN1251 x'C6' AS VARCHAR(5) CHARACTER SET WIN1251) FROM RDB$DATABASE";
    const char* blob = "SELECT CAST(_WIN1251 x'C6' AS BLOB SUB_TYPE TEXT CHARACTER SET WIN1251) FROM RDB$DATABASE";
    const char* utf8Blob = "SELECT CAST(_UTF8 x'C3A9' AS BLOB SUB_TYPE TEXT CHARACTER SET UTF8) FROM RDB$DATABASE";
#ifdef _WIN32
    const bool always = false;
    if (GetACP() != 1252) GTEST_SKIP() << "the code page is " << GetACP();
#else
    const bool always = true;
#endif
    // The same handle: a setting of the last connection string must be gone
    for (const char* setting : {"", "COLUMNCHARSET=Y;", "", "ColumnCharset=N;", "CHARSET=NONE;columncharset=Y;"}) {
        SCOPED_TRACE(setting);
        Reconnect(setting);
        const bool own = always || strstr(setting, "=Y");
        EXPECT_EQ(read(column), own ? Units{0x416} : Units{0xc6});
        EXPECT_EQ(read(blob), own ? Units{0x416} : Units{0xc6});
        EXPECT_EQ(read(utf8Blob), own ? Units{0xe9} : (Units{0xc3, 0xa9}));
    }
    // It is also for a character set of the connection that differs from the code page,
    // and nothing changes with UTF8
    for (const char* setting : {"CHARSET=WIN1251;", "CHARSET=WIN1251;COLUMNCHARSET=Y;", "CHARSET=UTF8;", "CHARSET=UTF8;COLUMNCHARSET=Y;"}) {
        SCOPED_TRACE(setting);
        Reconnect(setting);
        const bool own = always || strstr(setting, "=Y") || strstr(setting, "UTF8");
        EXPECT_EQ(read(column), own ? Units{0x416} : Units{0xc6});
        EXPECT_EQ(read(blob), own ? Units{0x416} : Units{0xc6});
    }
    // And for the text of statements
    Reconnect("CHARSET=WIN1251;" + OWN_CHARSET);
    std::vector<SQLWCHAR> sql;
    for (const char c : std::string("SELECT CAST('@' AS VARCHAR(5) CHARACTER SET UTF8) FROM RDB$DATABASE")) sql.push_back(c == '@' ? 0x416 : (SQLWCHAR)c);
    ReallocStmt();
    ASSERT_EQ(SQLExecDirectW(hStmt, sql.data(), (SQLINTEGER)sql.size()), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLWCHAR text[11] = {};
    SQLLEN ind = 0;
    EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_WCHAR, text, sizeof(text), &ind), SQL_SUCCESS);
    EXPECT_EQ(ind, (SQLLEN)sizeof(SQLWCHAR));
    EXPECT_EQ(text[0], 0x416);
    ReallocStmt();
}

// Text blobs work the same way: the server reports their character set too
class WideBlobTest : public DefaultCharsetTest {
protected:
    using Wide = std::vector<SQLWCHAR>;
    enum Way { AT_ONCE, IN_PIECES, BOUND };

    void SetUp() override {
        DefaultCharsetTest::SetUp();
        if (!IsSkipped()) Reconnect(OWN_CHARSET);
    }

    void Create(const std::string& charset) {
        ReallocStmt();
        table.reset();
        table.reset(new TempTable(this, "ODBC_TEST_WIDE_BLOB", ("ID INTEGER, B BLOB SUB_TYPE TEXT CHARACTER SET " + charset).c_str()));
        ReallocStmt();
    }
    void TearDown() override {
        if (table) ReallocStmt();
        table.reset();
        DefaultCharsetTest::TearDown();
    }

    SQLRETURN Insert(Wide text, Way way) {
        ReallocStmt();
        SQLLEN ind = way == IN_PIECES ? SQL_DATA_AT_EXEC : (SQLLEN)(text.size() * sizeof(SQLWCHAR));
        EXPECT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WLONGVARCHAR, text.size(), 0, text.data(), 0, &ind), SQL_SUCCESS);
        SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_WIDE_BLOB (B) VALUES (?)", SQL_NTS);
        if (way == IN_PIECES) {
            SQLPOINTER token = nullptr;
            EXPECT_EQ(rc, SQL_NEED_DATA);
            EXPECT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA);
            for (size_t i = 0; i < text.size(); i += 3) {
                rc = SQLPutData(hStmt, &text[i], (SQLLEN)(std::min<size_t>(3, text.size() - i) * sizeof(SQLWCHAR)));
                if (rc != SQL_SUCCESS) return rc;
            }
            rc = SQLParamData(hStmt, &token);
        }
        return rc;
    }

    Wide Read(Way way, SQLULEN cursor = SQL_CURSOR_FORWARD_ONLY) {
        ReallocStmt();
        EXPECT_EQ(SQLSetStmtAttr(hStmt, SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)cursor, 0), SQL_SUCCESS);
        ExecDirect("SELECT B FROM ODBC_TEST_WIDE_BLOB");
        Wide all, piece(way == IN_PIECES ? 8 : 50000);
        const SQLLEN size = (SQLLEN)(piece.size() * sizeof(SQLWCHAR));
        SQLLEN ind = 0;
        if (way == BOUND) EXPECT_EQ(SQLBindCol(hStmt, 1, SQL_C_WCHAR, piece.data(), size, &ind), SQL_SUCCESS);
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        if (way == BOUND) return Wide(piece.begin(), piece.begin() + ind / sizeof(SQLWCHAR));
        for (SQLRETURN rc = SQL_SUCCESS_WITH_INFO; rc == SQL_SUCCESS_WITH_INFO;) {
            rc = SQLGetData(hStmt, 1, SQL_C_WCHAR, piece.data(), size, &ind);
            if (!SQL_SUCCEEDED(rc)) { ADD_FAILURE() << GetOdbcError(SQL_HANDLE_STMT, hStmt); break; }
            const size_t units = rc == SQL_SUCCESS ? ind / sizeof(SQLWCHAR) : piece.size() - 1;
            all.insert(all.end(), piece.begin(), piece.begin() + units);
        }
        return all;
    }

    std::unique_ptr<TempTable> table;
    struct { const char* charset; Wide text; const char* bytes; } const cases[7] = {
        {"WIN1252", {0xe9, 0x20ac}, "\xE9\x80"},
        {"WIN1251", {0x416, 0x44f}, "\xC6\xFF"},
        {"ISO8859_1", {0xe9, 'x'}, "\xE9x"},
        {"SJIS_0208", {0x65e5, 'a', 0x672c}, "\x93\xFA" "a\x96\x7B"},
        {"BIG_5", {0x4e2d, 0x6587}, "\xA4\xA4\xA4\xE5"},
        {"UTF8", {0xe9, 0xd83d, 0xde00}, "\xC3\xA9\xF0\x9F\x98\x80"},
        // The bytes of whoever wrote them, taken as text of the system
#ifdef _WIN32
        {"NONE", {0xe9, 0x20ac}, GetACP() == 1252 ? "\xE9\x80" : NULL},
#else
        {"NONE", {0xe9, 0x20ac}, "\xC3\xA9\xE2\x82\xAC"},     // UTF-8 in a program without a locale
#endif
    };
};

TEST_F(WideBlobTest, UsesTheCharacterSetOfTheBlob) {
    for (const auto& c : cases) {
        if (!c.bytes) continue;
        SCOPED_TRACE(c.charset);
        Create(c.charset);
        for (const Way way : {AT_ONCE, IN_PIECES}) {
            ASSERT_EQ(Insert(c.text, way), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            Commit();
            EXPECT_EQ(Query("SELECT B FROM ODBC_TEST_WIDE_BLOB"), c.bytes) << way;
            for (const Way reading : {AT_ONCE, IN_PIECES, BOUND})
                for (const SQLULEN cursor : {SQL_CURSOR_FORWARD_ONLY, SQL_CURSOR_STATIC}) EXPECT_EQ(Read(reading, cursor), c.text) << way << reading << cursor;
            ReallocStmt();
            ExecDirect("DELETE FROM ODBC_TEST_WIDE_BLOB");
            Commit();
        }
    }
}

// The server converts what it sends then, whatever the character set of the blob is
TEST_F(WideBlobTest, WithCharset) {
    for (const auto& c : cases) {
        if (!strcmp(c.charset, "NONE")) continue;
        SCOPED_TRACE(c.charset);
        Reconnect("CHARSET=UTF8;");
        Create(c.charset);
        ASSERT_EQ(Insert(c.text, AT_ONCE), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        Commit();
        for (const char* charset : {"CHARSET=UTF8;", ""}) {
            Reconnect(charset + OWN_CHARSET);
            EXPECT_EQ(Read(AT_ONCE), c.text) << charset;
        }
        EXPECT_EQ(Query("SELECT B FROM ODBC_TEST_WIDE_BLOB"), c.bytes);
        ReallocStmt();
    }
    table.reset();
}

// More than a segment, so that characters of two bytes lie across the borders
TEST_F(WideBlobTest, LongText) {
    Create("SJIS_0208");
    Wide text(40001, 0x65e5);
    text[0] = 'a';
    for (const Way way : {AT_ONCE, IN_PIECES}) {
        ASSERT_EQ(Insert(text, way), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        Commit();
        EXPECT_EQ(Query("SELECT OCTET_LENGTH(B) FROM ODBC_TEST_WIDE_BLOB"), "80001");
        EXPECT_TRUE(Read(AT_ONCE) == text) << way;
        EXPECT_TRUE(Read(BOUND, SQL_CURSOR_STATIC) == text) << way;
        ReallocStmt();
        ExecDirect("DELETE FROM ODBC_TEST_WIDE_BLOB");
        Commit();
    }
}

// Before, they were stored as UTF-8 in a blob that says it is WIN1252
TEST_F(WideBlobTest, CharactersThatDoNotExistAreRefused) {
    Create("WIN1252");
    for (const Way way : {AT_ONCE, IN_PIECES}) {
        EXPECT_EQ(Insert({'a', 0x416}, way), SQL_ERROR) << way;
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "22018") << way;
        EXPECT_EQ(Query("SELECT COUNT(*) FROM ODBC_TEST_WIDE_BLOB"), "0") << way;
    }
}

// What changes when a program that used NONE, the default, sets CHARSET=UTF8. These are
// the reasons why UTF8 is not the default.
class CharsetChangeTest : public DefaultCharsetTest {
protected:
    void SetUp() override {
        DefaultCharsetTest::SetUp();
        if (IsSkipped()) return;
        Reconnect("");
        table.reset(new TempTable(this, "ODBC_TEST_CHARSET",
            "ID INTEGER, W VARCHAR(10) CHARACTER SET WIN1252, U VARCHAR(10) CHARACTER SET UTF8, N VARCHAR(10) CHARACTER SET NONE, "
            "O VARCHAR(10) CHARACTER SET OCTETS, L VARCHAR(20000) CHARACTER SET WIN1252, "
            "BW BLOB SUB_TYPE TEXT CHARACTER SET WIN1252, BN BLOB SUB_TYPE TEXT CHARACTER SET NONE"));
    }
    void TearDown() override {
        if (table) ReallocStmt();
        table.reset();
        DefaultCharsetTest::TearDown();
    }

    // Returns the SQLSTATE, or nothing
    std::string Try(const std::string& sql, std::string text = "", SQLSMALLINT type = SQL_VARCHAR) {
        ReallocStmt();
        SQLLEN ind = (SQLLEN)text.size();
        if (sql.find('?') != std::string::npos)
            EXPECT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, type, 10, 0, &text[0], 0, &ind), SQL_SUCCESS);
        SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS);
        SQLSMALLINT columns = 0;
        if (SQL_SUCCEEDED(rc)) SQLNumResultCols(hStmt, &columns);
        if (columns) rc = SQLFetch(hStmt);      // some errors only come with the row
        const std::string state = rc == SQL_ERROR ? GetSqlState(SQL_HANDLE_STMT, hStmt) : "";
        ReallocStmt();
        if (state.empty()) Commit(); else SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        return state;
    }

    std::string Get(const std::string& what) { return Query("SELECT " + what + " FROM ODBC_TEST_CHARSET"); }

    // The bytes in the database. The driver gives binary values as hexadecimal text (HEX_ENCODE needs Firebird 4)
    std::string Stored(const std::string& column, const char* charset) {
        return Get("CAST(CAST(" + column + " AS VARCHAR(20) CHARACTER SET " + charset + ") AS VARCHAR(20) CHARACTER SET OCTETS)");
    }

    std::unique_ptr<TempTable> table;
    const std::string E_UTF8 = "\xC3\xA9", E_1252 = "\xE9", EMOJI = "\xF0\x9F\x98\x80";
};

// A program that sends UTF-8 without saying so stored it in a WIN1252 column as it was. It
// gets it back unchanged, but it is not right for others. With UTF8 the server converts it.
TEST_F(CharsetChangeTest, Utf8StoredUnconvertedIsReadDifferently) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (W) VALUES (?)", E_UTF8), "");
    EXPECT_EQ(Get("W"), E_UTF8);
    EXPECT_EQ(Stored("W", "WIN1252"), "C3A9");
    Reconnect("CHARSET=UTF8;");
    EXPECT_EQ(Get("W"), "\xC3\x83\xC2\xA9");
    // The way to repair such rows
    ASSERT_EQ(Try("UPDATE ODBC_TEST_CHARSET SET W = CAST(CAST(W AS VARCHAR(10) CHARACTER SET OCTETS) AS VARCHAR(10) CHARACTER SET UTF8)"), "");
    EXPECT_EQ(Stored("W", "WIN1252"), "E9");
    EXPECT_EQ(Get("W"), E_UTF8);
}

// Text that was stored right is read as UTF-8 then, not as it is stored
TEST_F(CharsetChangeTest, CodePageTextIsReadAsUtf8) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (W, BW, U) VALUES (_WIN1252 x'E9', _WIN1252 x'E9', _UTF8 x'C3A9')"), "");
    for (const char* column : {"W", "BW"}) EXPECT_EQ(Get(column), E_1252) << column;
    EXPECT_EQ(Get("U"), E_UTF8);
    Reconnect("CHARSET=UTF8;");
    for (const char* column : {"W", "BW", "U"}) EXPECT_EQ(Get(column), E_UTF8) << column;
    Reconnect("CHARSET=WIN1252;");
    for (const char* column : {"W", "BW", "U"}) EXPECT_EQ(Get(column), E_1252) << column;
}

// Text that can't be right is refused, and never changes what is stored
TEST_F(CharsetChangeTest, WrongTextIsRefused) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (ID, W, U, BW) VALUES (1, 'old', 'old', 'old')"), "");
    Reconnect("CHARSET=UTF8;");
    for (const char* column : {"W", "U", "BW"}) {
        SCOPED_TRACE(column);
        const std::string update = std::string("UPDATE ODBC_TEST_CHARSET SET ") + column + " = ?";
        const SQLSMALLINT type = *column == 'B' ? SQL_LONGVARCHAR : SQL_VARCHAR;
        EXPECT_NE(Try(update, E_1252, type), "");                               // not UTF-8
        if (*column != 'U') EXPECT_NE(Try(update, EMOJI, type), "");            // not in WIN1252
        EXPECT_EQ(Get(column), "old");
        EXPECT_EQ(Try(update, E_UTF8, type), "");
        EXPECT_EQ(Get(column), E_UTF8);
    }
    EXPECT_EQ(Get("ID"), "1");
    EXPECT_NE(Try("SELECT ID FROM ODBC_TEST_CHARSET WHERE W = ?", E_1252), "");
}

// Nobody knows the character set of these, so the bytes stay as they are
TEST_F(CharsetChangeTest, ColumnsWithoutCharacterSetKeepTheirBytes) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (N, O, BN) VALUES (x'E980', x'E98000FF', x'E980')"), "");
    for (const char* charset : {"", "CHARSET=UTF8;"}) {
        SCOPED_TRACE(charset);
        Reconnect(charset);
        for (const char* column : {"N", "BN"}) EXPECT_EQ(Get(column), "\xE9\x80") << column;
        EXPECT_EQ(Get("O"), "E98000FF");      // binary, so it is read as hexadecimal text
        const std::pair<std::string, std::string> texts[] = {{E_1252, "E9"}, {E_UTF8, "C3A9"}, {EMOJI, "F09F9880"}};
        for (const auto& [text, hex] : texts)
            for (const char* column : {"N", "O", "BN"}) {
                ASSERT_EQ(Try(std::string("UPDATE ODBC_TEST_CHARSET SET ") + column + " = ?", text, *column == 'B' ? SQL_LONGVARCHAR : SQL_VARCHAR), "") << column;
                EXPECT_EQ(Get(column), *column == 'O' ? hex : text) << column;
            }
        ASSERT_EQ(Try("UPDATE ODBC_TEST_CHARSET SET N = x'E980', O = x'E98000FF', BN = x'E980'"), "");
    }
}

// Expressions that mix them with other text work with NONE, and need a cast with UTF8
TEST_F(CharsetChangeTest, ExpressionsWithColumnsWithoutCharacterSet) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (N) VALUES (x'E9')"), "");
    const char* expressions[] = {"N || 'x'", "COALESCE(N, 'x')", "CAST(N AS VARCHAR(10))"};
    for (const char* expression : expressions) EXPECT_EQ(Get(expression).substr(0, 1), E_1252) << expression;
    Reconnect("CHARSET=UTF8;");
    for (const char* expression : expressions) EXPECT_NE(Try(std::string("SELECT ") + expression + " FROM ODBC_TEST_CHARSET"), "") << expression;
    for (const char* expression : {"N", "TRIM(N)", "UPPER(N)"}) EXPECT_EQ(Get(expression), E_1252) << expression;
    EXPECT_EQ(Get("CAST(N AS VARCHAR(10) CHARACTER SET WIN1252) || 'x'"), E_UTF8 + "x");
    // ASCII is no problem
    ASSERT_EQ(Try("UPDATE ODBC_TEST_CHARSET SET N = 'abc'"), "");
    for (const char* expression : expressions) EXPECT_EQ(Get(expression).substr(0, 3), "abc") << expression;
}

// A literal takes the character set of the connection with it into such a column. Programs
// that use wide text store UTF-8 there then, next to older rows in another encoding.
TEST_F(CharsetChangeTest, LiteralsInColumnsWithoutCharacterSet) {
    Reconnect("CHARSET=UTF8;");
    std::vector<SQLWCHAR> sql;
    for (const char c : std::string("INSERT INTO ODBC_TEST_CHARSET (N, W) VALUES ('@', '@')")) sql.push_back(c == '@' ? 0xe9 : (SQLWCHAR)c);
    ReallocStmt();
    ASSERT_EQ(SQLExecDirectW(hStmt, sql.data(), (SQLINTEGER)sql.size()), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();
    EXPECT_EQ(Stored("N", "NONE"), "C3A9");
    EXPECT_EQ(Stored("W", "WIN1252"), "E9");
}

// The server has 32765 bytes for a value, which are 8191 characters in UTF8
TEST_F(CharsetChangeTest, LongTextOfOtherCharacterSets) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (L) VALUES (RPAD('a', 8191, 'b'))"), "");
    auto length = [&](const std::string& what) {
        ReallocStmt();
        ExecDirect(("SELECT " + what + " FROM ODBC_TEST_CHARSET").c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        std::vector<char> text(40000);
        SQLLEN ind = -1;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text.data(), (SQLLEN)text.size(), &ind), SQL_SUCCESS);
        ReallocStmt();
        return ind;
    };
    Reconnect("CHARSET=UTF8;");
    EXPECT_EQ(length("L"), 8191);
    ASSERT_EQ(Try("UPDATE ODBC_TEST_CHARSET SET L = L || 'c'"), "");
    EXPECT_NE(Try("SELECT L FROM ODBC_TEST_CHARSET"), "");      // an error, not text that was cut
    EXPECT_EQ(length("CAST(L AS BLOB SUB_TYPE TEXT)"), 8192);
    for (const char* charset : {"CHARSET=WIN1252;", ""}) {
        Reconnect(charset);
        EXPECT_EQ(length("L"), 8192) << charset;
    }
}

// The same limit for a type without its own character set, which has that of the connection
TEST_F(CharsetChangeTest, LongCasts) {
    EXPECT_EQ(Try("SELECT CAST('a' AS VARCHAR(8192)) FROM RDB$DATABASE"), "");
    Reconnect("CHARSET=UTF8;");
    EXPECT_EQ(Try("SELECT CAST('a' AS VARCHAR(8191)) FROM RDB$DATABASE"), "");
    EXPECT_NE(Try("SELECT CAST('a' AS VARCHAR(8192)) FROM RDB$DATABASE"), "");
    EXPECT_EQ(Try("SELECT CAST('a' AS VARCHAR(32765) CHARACTER SET WIN1252) FROM RDB$DATABASE"), "");
}

// Buffers for the described number of characters are too small then: a warning, and nothing is lost
TEST_F(CharsetChangeTest, BuffersForCharacters) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (W) VALUES (_WIN1252 x'E9E9E9E9E9E9E9E9E9E9')"), "");
    std::string expected;
    for (int i = 0; i < 10; ++i) expected += E_UTF8;
    for (const char* charset : {"", "CHARSET=UTF8;"}) {
        SCOPED_TRACE(charset);
        Reconnect(charset);
        ReallocStmt();
        ExecDirect("SELECT W FROM ODBC_TEST_CHARSET");
        ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        SQLULEN size = 0;
        SQLSMALLINT nameLength, type, digits, nullable;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDescribeCol(hStmt, 1, nullptr, 0, &nameLength, &type, &size, &digits, &nullable)));
        ASSERT_EQ(size, 10u);
        char text[11];
        SQLLEN ind = 0;
        if (!*charset) {
            EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_SUCCESS);
            continue;
        }
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_SUCCESS_WITH_INFO);
        EXPECT_EQ(GetSqlState(SQL_HANDLE_STMT, hStmt), "01004");
        EXPECT_EQ(ind, 20);
        std::string all = text;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_SUCCESS);
        EXPECT_EQ(all + text, expected);
        SQLLEN octets = 0;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLColAttribute(hStmt, 1, SQL_DESC_OCTET_LENGTH, nullptr, 0, nullptr, &octets)));
        EXPECT_GE(octets, 20);
    }
    ReallocStmt();
}

TEST_F(CharsetChangeTest, SearchFindsText) {
    ASSERT_EQ(Try("INSERT INTO ODBC_TEST_CHARSET (ID, W, U) VALUES (7, _WIN1252 x'E9', _UTF8 x'C3A9')"), "");
    Reconnect("CHARSET=UTF8;");
    for (const char* column : {"W", "U"}) {
        EXPECT_EQ(Get("COUNT(NULLIF(" + std::string(column) + ", _UTF8 x'C3A9'))"), "0") << column;
        ReallocStmt();
        std::string text = E_UTF8;
        SQLLEN ind = SQL_NTS;
        ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, &text[0], 0, &ind), SQL_SUCCESS);
        ExecDirect((std::string("SELECT ID FROM ODBC_TEST_CHARSET WHERE ") + column + " = ?").c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS) << column;
    }
    ReallocStmt();
}

#ifndef _WIN32
// The driver manager of Windows converts the names from its code page
TEST_F(CharsetChangeTest, NamesInTheCatalog) {
    Reconnect("CHARSET=UTF8;");
    const std::string name = "ODBC_TEST_\xC3\x89";
    TempTable other(this, ("\"" + name + "\"").c_str(), ("\"" + E_UTF8 + "\" INTEGER").c_str());
    char text[100] = "";
    SQLLEN ind = 0;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLTables(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)name.c_str(), SQL_NTS, nullptr, 0)));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 3, SQL_C_CHAR, text, sizeof(text), &ind)));
    EXPECT_EQ(std::string(text), name);
    ReallocStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLColumns(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)name.c_str(), SQL_NTS, nullptr, 0)));
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    EXPECT_TRUE(SQL_SUCCEEDED(SQLGetData(hStmt, 4, SQL_C_CHAR, text, sizeof(text), &ind)));
    EXPECT_EQ(std::string(text), E_UTF8);
    ReallocStmt();
}
#endif
