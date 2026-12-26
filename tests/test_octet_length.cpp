// tests/test_octet_length.cpp - lengths in bytes and in characters, of columns and parameters

#include "test_helpers.h"
#include <algorithm>
#include <cctype>

class OctetLengthTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (!IsSkipped()) Reconnect("UTF8");
    }

    void Reconnect(const std::string& charset) {
        if (hStmt) SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        hStmt = SQL_NULL_HSTMT;
        SQLDisconnect(hDbc);
        std::string connection = GetConnectionString(), upper = connection;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return (char)toupper(c); });
        const size_t start = upper.find("CHARSET=");
        if (start != std::string::npos) {
            const size_t end = connection.find(';', start);
            connection.erase(start, end == std::string::npos ? std::string::npos : end - start + 1);
        }
        connection += ";CHARSET=" + charset + ";";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, nullptr, (SQLCHAR*)connection.c_str(), SQL_NTS, nullptr, 0, nullptr,
                                                   SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    }

    SQLLEN Column(SQLUSMALLINT column, SQLUSMALLINT field) {
        SQLLEN value = -1;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLColAttribute(hStmt, column, field, nullptr, 0, nullptr, &value))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
        return value;
    }

    // From the descriptor of the columns or the parameters
    SQLLEN Record(SQLINTEGER descriptor, SQLSMALLINT record) {
        SQLHDESC desc = SQL_NULL_HDESC;
        EXPECT_EQ(SQLGetStmtAttr(hStmt, descriptor, &desc, 0, nullptr), SQL_SUCCESS);
        SQLLEN field = -1, length = -2;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDescField(desc, record, SQL_DESC_OCTET_LENGTH, &field, 0, nullptr)));
        SQLCHAR name[64];
        SQLSMALLINT nameLength, type, subType, precision, scale, nullable;
        EXPECT_TRUE(SQL_SUCCEEDED(SQLGetDescRec(desc, record, name, sizeof(name), &nameLength, &type, &subType, &length, &precision, &scale, &nullable)));
        EXPECT_EQ(field, length);
        return field;
    }

    // Sends text to columns, in one piece or with SQLPutData in pieces of that many bytes
    SQLRETURN Send(const std::string& sql, SQLSMALLINT cType, std::string text, size_t piece = 0) {
        ReallocStmt();
        SQLLEN ind = piece ? SQL_LEN_DATA_AT_EXEC((SQLLEN)text.size()) : (SQLLEN)text.size();
        const SQLUSMALLINT count = (SQLUSMALLINT)std::count(sql.begin(), sql.end(), '?');
        for (SQLUSMALLINT i = 1; i <= count; ++i)
            EXPECT_EQ(SQLBindParameter(hStmt, i, SQL_PARAM_INPUT, cType, SQL_VARCHAR, 10, 0, &text[0], 0, &ind), SQL_SUCCESS);
        SQLRETURN rc = SQLExecDirect(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS), put = SQL_SUCCESS;
        SQLPOINTER token = nullptr;
        while (rc == SQL_NEED_DATA && (rc = SQLParamData(hStmt, &token)) == SQL_NEED_DATA)
            for (size_t at = 0; at < text.size(); at += piece) {
                const SQLRETURN r = SQLPutData(hStmt, &text[at], (SQLLEN)(std::min)(piece, text.size() - at));
                EXPECT_TRUE(SQL_SUCCEEDED(r)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                if (r != SQL_SUCCESS) put = r;
            }
        state = SQL_SUCCEEDED(rc) && put != SQL_SUCCESS ? "01004" : rc == SQL_SUCCESS ? "" : GetSqlState(SQL_HANDLE_STMT, hStmt);
        if (SQL_SUCCEEDED(rc)) Commit(); else SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        return rc;
    }

    std::string Read(const std::string& sql) {
        ReallocStmt();
        ExecDirect(sql.c_str());
        EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
        char text[200] = "";
        SQLLEN ind = 0;
        EXPECT_EQ(SQLGetData(hStmt, 1, SQL_C_CHAR, text, sizeof(text), &ind), SQL_SUCCESS);
        ReallocStmt();
        return text;
    }

    static std::string Times(int n, const std::string& text) {
        std::string all;
        while (n--) all += text;
        return all;
    }

    std::string state;
    const std::string E_ACUTE = "\xC3\xA9", EURO = "\xE2\x82\xAC", EMOJI = "\xF0\x9F\x98\x80";
};

TEST_F(OctetLengthTest, Columns) {
    TempTable table(this, "ODBC_TEST_OCTETS", "V VARCHAR(10) CHARACTER SET UTF8, C CHAR(7) CHARACTER SET UTF8, F VARCHAR(5) CHARACTER SET UNICODE_FSS, "
                    "W VARCHAR(10) CHARACTER SET WIN1252, O VARCHAR(10) CHARACTER SET OCTETS, I INTEGER, N NUMERIC(9, 2), D DATE");
    const struct { const char* charset; SQLLEN octets[5]; } cases[] = {
        {"UTF8", {40, 28, 20, 40, 10}},         // the server converts to UTF-8
        {"WIN1252", {10, 7, 5, 10, 10}},
        {"NONE", {40, 28, 15, 10, 10}},         // as stored
    };
    const SQLLEN characters[] = {10, 7, 5, 10, 10};
    for (const auto& c : cases) {
        SCOPED_TRACE(c.charset);
        Reconnect(c.charset);
        ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"SELECT * FROM ODBC_TEST_OCTETS", SQL_NTS), SQL_SUCCESS);
        for (SQLUSMALLINT i = 1; i <= 5; ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(Column(i, SQL_DESC_OCTET_LENGTH), c.octets[i - 1]);
            EXPECT_EQ(Column(i, SQL_COLUMN_LENGTH), c.octets[i - 1]);
            EXPECT_EQ(Record(SQL_ATTR_IMP_ROW_DESC, i), c.octets[i - 1]);
            EXPECT_EQ(Column(i, SQL_DESC_LENGTH), characters[i - 1]);
            EXPECT_EQ(Column(i, SQL_DESC_DISPLAY_SIZE), i == 5 ? 20 : characters[i - 1]);  // hexadecimal digits
            SQLULEN size = 0;
            SQLSMALLINT nameLength, type, digits, nullable;
            EXPECT_TRUE(SQL_SUCCEEDED(SQLDescribeCol(hStmt, i, nullptr, 0, &nameLength, &type, &size, &digits, &nullable)));
            EXPECT_EQ(size, (SQLULEN)characters[i - 1]);
        }
        // Everything else can still hold the value as text
        for (SQLUSMALLINT i = 6; i <= 8; ++i) EXPECT_EQ(Column(i, SQL_DESC_OCTET_LENGTH), Column(i, SQL_DESC_DISPLAY_SIZE)) << i;
        ReallocStmt();
    }
}

// What an application does with it: the longest text fits
TEST_F(OctetLengthTest, BuffersOfThatSizeAreEnough) {
    TempTable table(this, "ODBC_TEST_OCTETS", "V VARCHAR(10) CHARACTER SET UTF8, C CHAR(10) CHARACTER SET UTF8, W VARCHAR(10) CHARACTER SET WIN1252");
    // In hexadecimal, as the driver manager of Windows converts the text of a statement
    const std::string emojis = "_UTF8 x'" + Times(10, "F09F9880") + "'";
    ExecDirect(("INSERT INTO ODBC_TEST_OCTETS VALUES (" + emojis + ", " + emojis + ", _WIN1252 x'" + Times(10, "80") + "')").c_str());
    Commit();
    ReallocStmt();
    ExecDirect("SELECT V, C, W FROM ODBC_TEST_OCTETS");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    for (SQLUSMALLINT i = 1; i <= 3; ++i) {
        std::string text((size_t)Column(i, SQL_DESC_OCTET_LENGTH) + 1, '\0');
        SQLLEN ind = 0;
        EXPECT_EQ(SQLGetData(hStmt, i, SQL_C_CHAR, &text[0], (SQLLEN)text.size(), &ind), SQL_SUCCESS) << i;
        EXPECT_EQ(std::string(text.c_str()), Times(10, i == 3 ? EURO : EMOJI)) << i;
    }
    ReallocStmt();
}

TEST_F(OctetLengthTest, Parameters) {
    TempTable table(this, "ODBC_TEST_OCTETS", "V VARCHAR(10) CHARACTER SET UTF8, O VARCHAR(10) CHARACTER SET OCTETS");
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_OCTETS VALUES (?, ?)", SQL_NTS), SQL_SUCCESS);
    EXPECT_EQ(Record(SQL_ATTR_IMP_PARAM_DESC, 1), 40);
    EXPECT_EQ(Record(SQL_ATTR_IMP_PARAM_DESC, 2), 10);
    ReallocStmt();
}

// Text of n characters that takes more than n bytes was cut to n bytes
TEST_F(OctetLengthTest, FullLengthParameters) {
    TempTable table(this, "ODBC_TEST_OCTETS", "ID INTEGER, V VARCHAR(10) CHARACTER SET UTF8, C CHAR(10) CHARACTER SET UTF8, W VARCHAR(10) CHARACTER SET WIN1252");
    int id = 0;
    for (const std::string& character : {std::string("a"), E_ACUTE, EURO, EMOJI})
        for (SQLSMALLINT cType : {SQL_C_CHAR, SQL_C_BINARY})
            for (size_t piece : {0, 1, 7, 100}) {      // 1 and 7 split characters
                const std::string text = Times(10, character);
                const bool win = character != EMOJI;
                SCOPED_TRACE(text + " type " + std::to_string(cType) + " pieces " + std::to_string(piece));
                ++id;
                EXPECT_EQ(Send("INSERT INTO ODBC_TEST_OCTETS (ID, V, C" + std::string(win ? ", W" : "") + ") VALUES (" + std::to_string(id) +
                               (win ? ", ?, ?, ?)" : ", ?, ?)"), cType, text, piece), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                for (const char* column : {"V", "C", "W"})
                    if (win || *column != 'W')
                        EXPECT_EQ(Read(std::string("SELECT ") + column + " FROM ODBC_TEST_OCTETS WHERE ID = " + std::to_string(id)), text) << column;
            }
}

// Text that is too long is still cut with a warning, but between characters
TEST_F(OctetLengthTest, TooLongParametersAreCutAtCharacters) {
    TempTable table(this, "ODBC_TEST_OCTETS", "ID INTEGER, V VARCHAR(10) CHARACTER SET UTF8");
    int id = 0;
    for (const std::string& text : {std::string("0123456789ab"), Times(11, E_ACUTE), Times(9, "a") + EMOJI + EURO, Times(12, EMOJI)}) {
        const std::string expected = text[0] == '0' ? "0123456789" : text[0] == 'a' ? Times(9, "a") + EMOJI : Times(10, text[0] == E_ACUTE[0] ? E_ACUTE : EMOJI);
        for (size_t piece : {0, 1, 3, 100}) {
            SCOPED_TRACE(text + " pieces " + std::to_string(piece));
            ++id;
            EXPECT_TRUE(SQL_SUCCEEDED(Send("INSERT INTO ODBC_TEST_OCTETS VALUES (" + std::to_string(id) + ", ?)", SQL_C_CHAR, text, piece)))
                << GetOdbcError(SQL_HANDLE_STMT, hStmt);
            EXPECT_EQ(state, "01004");
            EXPECT_EQ(Read("SELECT V FROM ODBC_TEST_OCTETS WHERE ID = " + std::to_string(id)), expected);
        }
    }
    // Bytes are refused, not cut
    EXPECT_EQ(Send("INSERT INTO ODBC_TEST_OCTETS VALUES (0, ?)", SQL_C_BINARY, Times(11, E_ACUTE)), SQL_ERROR);
    EXPECT_EQ(state, "22001");
    EXPECT_EQ(Send("INSERT INTO ODBC_TEST_OCTETS VALUES (0, ?)", SQL_C_BINARY, Times(41, "a")), SQL_ERROR);
    EXPECT_EQ(state, "22001");
}

// The length of one row must not limit the next
TEST_F(OctetLengthTest, RepeatedAndArrays) {
    TempTable table(this, "ODBC_TEST_OCTETS", "ID INTEGER, V VARCHAR(10) CHARACTER SET UTF8");
    const std::string texts[] = {"abc", Times(10, E_ACUTE), "", Times(10, EMOJI), "a", Times(10, EURO)};
    const int rows = 6;
    char buffer[rows][50] = {};
    SQLLEN ind[rows];
    SQLINTEGER ids[rows];
    for (int i = 0; i < rows; ++i) {
        memcpy(buffer[i], texts[i].c_str(), texts[i].size() + 1);
        ind[i] = SQL_NTS;
        ids[i] = i;
    }
    SQLHSTMT bound = hStmt;
    ASSERT_EQ(SQLPrepare(bound, (SQLCHAR*)"INSERT INTO ODBC_TEST_OCTETS VALUES (?, ?)", SQL_NTS), SQL_SUCCESS);
    for (int i = 0; i < rows; ++i) {
        ASSERT_EQ(SQLBindParameter(bound, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &ids[i], 0, nullptr), SQL_SUCCESS);
        ASSERT_EQ(SQLBindParameter(bound, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, buffer[i], sizeof(buffer[i]), &ind[i]), SQL_SUCCESS);
        EXPECT_EQ(SQLExecute(bound), SQL_SUCCESS) << i << GetOdbcError(SQL_HANDLE_STMT, bound);
    }
    Commit();
    for (int i = 0; i < rows; ++i) EXPECT_EQ(Read("SELECT V FROM ODBC_TEST_OCTETS WHERE ID = " + std::to_string(i)), texts[i]) << i;

    for (int i = 0; i < rows; ++i) ids[i] += 100;
    ReallocStmt();
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)(intptr_t)rows, 0);
    ASSERT_EQ(SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, ids, 0, nullptr), SQL_SUCCESS);
    ASSERT_EQ(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, buffer, sizeof(buffer[0]), ind), SQL_SUCCESS);
    EXPECT_EQ(SQLExecDirect(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_OCTETS VALUES (?, ?)", SQL_NTS), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    Commit();
    for (int i = 0; i < rows; ++i) EXPECT_EQ(Read("SELECT V FROM ODBC_TEST_OCTETS WHERE ID = " + std::to_string(i + 100)), texts[i]) << i;
}

// The same for character sets where a character has two bytes
TEST_F(OctetLengthTest, OtherMultibyteCharacterSets) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "HEX_ENCODE needs Firebird 4";
    TempTable table(this, "ODBC_TEST_OCTETS", "ID INTEGER, V VARCHAR(10) CHARACTER SET UTF8");
    const struct { const char* charset; std::string character, utf8; } cases[] = {
        {"SJIS_0208", "\x82\xA0", "E38182"}, {"GBK", "\xD6\xD0", "E4B8AD"}, {"BIG_5", "\xA4\x40", "E4B880"},
        {"EUCJ_0208", "\xA4\xA2", "E38182"}, {"GB18030", "\xD6\xD0", "E4B8AD"}};
    int id = 0;
    for (const auto& c : cases)
        for (size_t piece : {0, 3})
            for (int count : {10, 11}) {
                SCOPED_TRACE(c.charset + std::string(" pieces ") + std::to_string(piece) + " count " + std::to_string(count));
                Reconnect(c.charset);
                ++id;
                EXPECT_TRUE(SQL_SUCCEEDED(Send("INSERT INTO ODBC_TEST_OCTETS VALUES (" + std::to_string(id) + ", ?)", SQL_C_CHAR,
                                               Times(count, c.character), piece))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
                EXPECT_EQ(state, count == 10 ? "" : "01004");
                EXPECT_EQ(Read("SELECT HEX_ENCODE(CAST(V AS VARCHAR(40) CHARACTER SET OCTETS)) FROM ODBC_TEST_OCTETS WHERE ID = " + std::to_string(id)),
                          Times(10, c.utf8));
            }
}
