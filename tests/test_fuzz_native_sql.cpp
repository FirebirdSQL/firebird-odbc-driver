// Random SQL text for getNativeSql(), which rewrites every statement of a program in
// place, without a parser. The tests mainly look for memory errors, so they are most
// useful with AddressSanitizer: Invoke-Build test -Sanitizer Asan
//
// The texts only depend on the seed. FUZZ_SEED and FUZZ_COUNT (texts per
// configuration) are for longer runs. A failure prints the seed and the text.
#include "test_helpers.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

// Same numbers on every platform, unlike the distributions of <random>
class Random {
public:
    explicit Random(uint32_t seed) : state_(seed * 2654435769u + 1) {}
    uint32_t Below(uint32_t limit) {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 7;
        state_ ^= state_ << 17;
        return (uint32_t)((state_ >> 16) % limit);
    }
private:
    uint64_t state_;
};

unsigned FromEnvironment(const char* name, unsigned value) {
    const char* text = std::getenv(name);
    return text && *text ? (unsigned)std::strtoul(text, nullptr, 10) : value;
}

const char* const FRAGMENTS[] = {
    "{", "}", "{call ", "{ call", "{?=call ", "{? = call ", "{?", "{fn ", "{fn", "{ fn ", "{ts ", "{ts '2024-01-02 03:04:05'}",
    "{d '2024-01-02'}", "{t '03:04:05'}", "{d", "{t", "{oj ", "{OJ", "{INTERVAL ", "{interval '1' day}", "{escape '\\'}", "{escape",
    "(", ")", "((", "))", "()", ",", ",,", "?", "'", "\"", "''", "\"\"", "'a'", "\"Mixed Case\"", ".", "..", ";", "=", "*", "--", "/*", "*/",
    " ", "  ", "\t", "\r\n", "\n", "\\", "\xC3\xA9", "\xE2\x82\xAC", "\xFF", "\x80", "\x01",
    "SELECT ", "select", " FROM ", " WHERE ", " INSERT INTO ", "UPDATE ", " SET ", " VALUES ", " DELETE FROM ", " UNION ", " UNION ALL ", " ON ",
    " JOIN ", " LEFT OUTER JOIN ", " ORDER BY ", " INTO ", " AS ", "RDB$DATABASE", "SYSDBA.T", "\"SYSDBA\".\"T\"", "Abc", "aBC", "schema.table.column",
    "CREATE ", "ALTER ", "CREATE TABLE T (", "ALTER TABLE T ADD ", " TINYINT", " TINYINT ", " TINYINT,", "CREATE DATABASE ", "CREATE PROCEDURE ",
    "COMMIT", "COMMIT WORK", "ROLLBACK", "ROLLBACK TO ", "ROLLBACK WORK TO SAVEPOINT ", "SAVEPOINT ",
    "SET TRANSACTION ", "DECLARE TRANSACTION ", "LOCAL ", "NAME ", " USING ", " GO", "ISOLATION LEVEL ", "SNAPSHOT ", "TABLE STABILITY ", "READ ",
    "WRITE ", "ONLY ", "COMMITTED ", "RECORD_VERSION ", "NO ", "WAIT ", "LOCK TIMEOUT ", "99999", "5 ", "AUTOCOMMIT ", "NO_AUTO_UNDO ",
    "RESERVING ", " FOR ", "SHARED ", "PROTECTED ",
    "UCASE(", "LCASE(", "CONCAT(", "CONVERT(", "CONVERT(1, SQL_VARCHAR)", "SQL_INTEGER)", "LENGTH(", "DAYOFWEEK(", "DAYOFYEAR(", "HOUR(", "MONTH(",
    "NOW()", "CURDATE()", "USER()", "DATABASE()", "LOCATE(", "LEFT(", "SUBSTRING(", "IFNULL(", "TIMESTAMPADD(", "TRUNCATE(", "ROUND(", "LOG(", "NOFUNCTION(",
    "FUZZ_NONE", "FUZZ_IN", "FUZZ_OUT", "\"FUZZ_IN\"", "SYSDBA.FUZZ_IN", "\"SYSDBA\".\"FUZZ_OUT\"", "FUZZ_MISSING",
};

const char* const STARTS[] = {
    "", "", "", "{call FUZZ_IN(", "{?=call FUZZ_OUT(", "{call FUZZ_NONE}", "{fn ", "SELECT {fn ", "(SELECT ", "SELECT ", "CREATE TABLE T (A TINYINT",
    "ALTER TABLE ", "SET TRANSACTION ", "DECLARE TRANSACTION NAME ", "SET TRANSACTION NAME ", "ROLLBACK ", "INSERT INTO ", "SELECT * FROM {oj ",
};

template <size_t N>
const char* Any(Random& random, const char* const (&values)[N]) {
    return values[random.Below(N)];
}

const char* const VALUES[] = {"1", "'a'", "'it''s'", "\"Name\"", "?", "ID", "", " ", "'x)y'", "'x,y'", "(1 + 2)", "SYSDBA.T.C", "NULL", "'\xE2\x82\xAC'", "CAST(A AS CHAR(3))"};

// {fn NAME(...)} with functions of every kind of translation
std::string FunctionCall(Random& random, int depth = 0) {
    static const char* const NAMES[] = {"UCASE", "LCASE", "LTRIM", "RTRIM", "SPACE", "SUBSTRING", "INSERT", "CONCAT", "LENGTH", "LEFT", "LOCATE", "REPLACE",
        "ABS", "LOG", "TRUNCATE", "RAND", "HOUR", "MINUTE", "SECOND", "YEAR", "MONTH", "DAYOFMONTH", "DAYOFWEEK", "DAYOFYEAR", "NOW", "CURDATE", "CURTIME",
        "USER", "DATABASE", "IFNULL", "TIMESTAMPDIFF", "UNKNOWN"};
    static const char* const TYPES[] = {"SQL_BIT", "SQL_CHAR", "SQL_REAL", "SQL_DATE", "SQL_FLOAT", "SQL_BIGINT", "SQL_DOUBLE", "SQL_BINARY", "SQL_INTEGER",
        "SQL_VARCHAR", "SQL_DECIMAL", "SQL_NUMERIC", "SQL_TINYINT", "SQL_SMALLINT", "SQL_VARBINARY", "SQL_TYPE_DATE", "SQL_TYPE_TIME", "SQL_TIMESTAMP",
        "SQL_LONGVARCHAR", "SQL_LONGVARBINARY", "SQL_TYPE_TIMESTAMP", "SQL_UNKNOWN"};
    auto value = [&]() { return depth < 3 && random.Below(4) == 0 ? FunctionCall(random, depth + 1) : std::string(Any(random, VALUES)); };
    if (random.Below(4) == 0) return "{fn CONVERT(" + value() + ", " + Any(random, TYPES) + ")}";
    std::string text = std::string("{fn ") + Any(random, NAMES) + "(";
    for (uint32_t n = 0, count = random.Below(5); n < count; ++n) text += (n ? ", " : "") + value();
    return text + ")}";
}

std::string ProcedureCall(Random& random) {
    static const char* const NAMES[] = {"FUZZ_NONE", "FUZZ_IN", "FUZZ_OUT", "fuzz_in", "\"FUZZ_IN\"", "SYSDBA.FUZZ_IN", "\"SYSDBA\".\"FUZZ_OUT\""};
    std::string text = std::string(random.Below(3) ? "{call " : "{? = call ") + Any(random, NAMES);
    if (random.Below(5) == 0) return text + "}";
    text += "(";
    for (uint32_t n = 0, count = random.Below(6); n < count; ++n) text += (n ? "," : "") + std::string(Any(random, VALUES));
    return text + ")}";
}

std::string TransactionText(Random& random) {
    static const char* const STARTS[] = {"SET TRANSACTION", "SET TRANSACTION LOCAL", "SET TRANSACTION NAME FUZZ_T", "DECLARE TRANSACTION LOCAL",
        "DECLARE TRANSACTION NAME FUZZ_T", "SET TRANSACTION NAME FUZZ_T USING FUZZ_U"};
    static const char* const OPTIONS[] = {" READ ONLY", " READ WRITE", " WAIT", " NO WAIT", " WAIT LOCK TIMEOUT 5", " WAIT LOCK TIMEOUT 99999", " LOCK TIMEOUT 5",
        " ISOLATION LEVEL SNAPSHOT", " ISOLATION LEVEL SNAPSHOT TABLE STABILITY", " ISOLATION LEVEL READ COMMITTED", " READ COMMITTED RECORD_VERSION",
        " READ COMMITTED NO RECORD_VERSION", " READ UNCOMMITTED", " ISOLATION LEVEL READ ONLY", " AUTOCOMMIT", " NO_AUTO_UNDO", " NO RECORD_VERSION", " GO"};
    static const char* const MODES[] = {" FOR SHARED READ", " FOR SHARED WRITE", " FOR PROTECTED WRITE", " FOR EXCLUSIVE", " READ", " FOR", ""};
    static const char* const TABLES[] = {"T", "Abc", "\"Mixed Case\"", "\"open", "RDB$DATABASE", ""};
    std::string text = Any(random, STARTS);
    for (uint32_t n = random.Below(4); n > 0; --n) text += Any(random, OPTIONS);
    if (random.Below(2)) {
        text += " RESERVING ";
        for (uint32_t n = 0, count = 1 + random.Below(random.Below(20) ? 5 : 400); n < count; ++n) {
            text += (n ? ", " : "") + std::string(Any(random, TABLES));
            if (random.Below(30) == 0) text += std::string(random.Below(300), 'T');
            if (random.Below(4) == 0) text += Any(random, MODES);
        }
        text += Any(random, MODES);
    }
    if (random.Below(4) == 0) text += " USING FUZZ_U";
    return text;
}

std::string RandomText(Random& random) {
    std::string text;
    const uint32_t kind = random.Below(100);
    const uint32_t start = random.Below(12);
    if (start == 0) text = TransactionText(random);
    else if (start == 1) text = ProcedureCall(random);
    else if (start < 4) text = "SELECT " + FunctionCall(random) + " FROM T WHERE A = " + FunctionCall(random);
    else text = STARTS[random.Below(sizeof(STARTS) / sizeof(*STARTS))];
    // Well-formed texts mostly stay so
    const uint32_t count = start < 4 && random.Below(3) ? 0 : kind < 40 ? random.Below(5) : kind < 95 ? random.Below(20) : random.Below(150);
    for (uint32_t n = 0; n < count; ++n) {
        const uint32_t choice = random.Below(100);
        if (choice < 90)
            text += FRAGMENTS[random.Below(sizeof(FRAGMENTS) / sizeof(*FRAGMENTS))];
        else if (choice < 96)
            text += (char)(1 + random.Below(255));
        else {
            const uint32_t sizes[] = {1, 30, 31, 32, 63, 64, 128, 255, 256, 257, 600};
            text.append(sizes[random.Below(sizeof(sizes) / sizeof(*sizes))], "aB_ ("[random.Below(5)]);
        }
    }
    // Small damage
    if (!text.empty() && random.Below(4) == 0) text.erase(random.Below((uint32_t)text.size()), 1 + random.Below(3));
    if (!text.empty() && random.Below(4) == 0) text.resize(random.Below((uint32_t)text.size()));
    return text;
}

std::string Printable(const std::string& text) {
    std::string result;
    for (unsigned char c : text) {
        char hex[8];
        if (c >= ' ' && c < 127 && c != '\\') result += (char)c;
        else { snprintf(hex, sizeof(hex), "\\x%02X", c); result += hex; }
    }
    return result;
}

}  // namespace

class FuzzNativeSqlTest : public OdbcConnectedTest {
protected:
    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (IsSkipped()) return;
        for (const char* sql : {"CREATE OR ALTER PROCEDURE FUZZ_NONE AS BEGIN END",
                                "CREATE OR ALTER PROCEDURE FUZZ_IN (A INTEGER, B VARCHAR(20), C INTEGER) AS BEGIN END",
                                "CREATE OR ALTER PROCEDURE FUZZ_OUT (A INTEGER) RETURNS (R INTEGER) AS BEGIN R = A; SUSPEND; END"}) {
            ExecDirect(sql);
            ReallocStmt();
        }
    }

    void TearDown() override {
        // SET TRANSACTION in a text also changes the transactions of this connection,
        // which could stay open and keep the procedures locked
        if (hStmt != SQL_NULL_HSTMT && !IsSkipped()) {
            Reconnect("");
            for (const char* sql : {"DROP PROCEDURE FUZZ_NONE", "DROP PROCEDURE FUZZ_IN", "DROP PROCEDURE FUZZ_OUT"}) ExecIgnoreError(sql);
        }
        OdbcConnectedTest::TearDown();
    }

    void Reconnect(const std::string& options) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        hStmt = SQL_NULL_HSTMT;
        SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
        ASSERT_EQ(SQLDisconnect(hDbc), SQL_SUCCESS) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        std::string connection = GetConnectionString() + ";" + options;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLDriverConnect(hDbc, nullptr, (SQLCHAR*)connection.c_str(), SQL_NTS, nullptr, 0, nullptr,
                                                   SQL_DRIVER_NOPROMPT))) << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        ASSERT_EQ(SQLAllocHandle(SQL_HANDLE_STMT, hDbc, &hStmt), SQL_SUCCESS);
    }

    // The input and the output are on the heap and as short as allowed, which lets
    // AddressSanitizer see the first byte outside of them.
    void Translate(const std::string& text, bool terminated, SQLINTEGER size) {
        const size_t length = text.size();
        std::unique_ptr<SQLCHAR[]> in(new SQLCHAR[length + (terminated ? 1 : 0)]);
        memcpy(in.get(), text.data(), length);
        if (terminated) in[length] = 0;
        std::unique_ptr<SQLCHAR[]> out(new SQLCHAR[size]);
        memset(out.get(), 0x55, size);

        SQLINTEGER needed = -1;
        const SQLRETURN ret = SQLNativeSql(hDbc, in.get(), terminated ? SQL_NTS : (SQLINTEGER)length, out.get(), size, &needed);
        ASSERT_TRUE(ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO || ret == SQL_ERROR) << ret;
        EXPECT_EQ(memcmp(in.get(), text.data(), length), 0) << "the text of the program was changed";
        if (ret == SQL_ERROR) return;
        ASSERT_GE(needed, 0);
        const size_t written = strnlen((const char*)out.get(), size);
        ASSERT_LT(written, (size_t)size) << "not terminated";
        if (ret == SQL_SUCCESS) {
            EXPECT_EQ(written, (size_t)needed) << "wrong length: " << out.get();
        }
    }

    void Run(const std::string& options, uint32_t configuration) {
        ASSERT_NO_FATAL_FAILURE(Reconnect(options));
        const unsigned seed = FromEnvironment("FUZZ_SEED", 1), count = FromEnvironment("FUZZ_COUNT", 3000);
        Random random(seed * 16 + configuration);
        for (unsigned n = 0; n < count && !HasFailure(); ++n) {
            const std::string text = RandomText(random);
            const bool terminated = random.Below(2) == 0;
            const SQLINTEGER size = random.Below(4) ? 65536 : 1 + (SQLINTEGER)random.Below(64);
            SCOPED_TRACE("seed " + std::to_string(seed) + ", text " + std::to_string(n) + ": " + Printable(text));
            // Known before a crash
            if (std::getenv("FUZZ_PRINT")) { printf("%u %s\n", n, Printable(text).c_str()); fflush(stdout); }
            Translate(text, terminated, size);
        }
    }
};

TEST_F(FuzzNativeSqlTest, Default) { Run("", 0); }
TEST_F(FuzzNativeSqlTest, QuotedIdentifiers) { Run("AUTOQUOTED=Y;", 1); }
TEST_F(FuzzNativeSqlTest, RemovedSchema) { Run("USESCHEMA=1;", 2); }
TEST_F(FuzzNativeSqlTest, FullSchema) { Run("USESCHEMA=2;", 3); }
TEST_F(FuzzNativeSqlTest, QuotedIdentifiersAndRemovedSchema) { Run("AUTOQUOTED=Y;USESCHEMA=1;", 4); }
TEST_F(FuzzNativeSqlTest, Dialect1) { Run("DIALECT=1;", 5); }

// The errors that the random texts found, or that were next to them

class NativeSqlLimitsTest : public FuzzNativeSqlTest {
protected:
    // Exactly as long as needed, for AddressSanitizer
    std::string Native(const std::string& text, SQLRETURN expected = SQL_SUCCESS) {
        std::unique_ptr<SQLCHAR[]> in(new SQLCHAR[text.size()]);
        memcpy(in.get(), text.data(), text.size());
        std::vector<SQLCHAR> out(4 * text.size() + 1000);
        SQLINTEGER length = -1;
        EXPECT_EQ(SQLNativeSql(hDbc, in.get(), (SQLINTEGER)text.size(), out.data(), (SQLINTEGER)out.size(), &length), expected)
            << GetOdbcError(SQL_HANDLE_DBC, hDbc);
        EXPECT_EQ(std::string((char*)in.get(), text.size()), text) << "the text of the program was changed";
        if (expected != SQL_SUCCESS) return GetOdbcError(SQL_HANDLE_DBC, hDbc);
        EXPECT_EQ((size_t)length, strlen((char*)out.data()));
        return (char*)out.data();
    }
};

TEST_F(NativeSqlLimitsTest, BlanksInFrontOfTheProcedure) {
    for (size_t blanks : {1, 10, 13, 14, 100, 5000})
        EXPECT_EQ(Native("{call" + std::string(blanks, ' ') + "FUZZ_IN(1, 'a', 2)}"), "execute procedure FUZZ_IN(1, 'a', 2)") << blanks;
}

TEST_F(NativeSqlLimitsTest, LongProcedureNames) {
    for (const char* options : {"", "USESCHEMA=1;"}) {
        Reconnect(options);
        for (size_t length : {63, 255, 256, 257, 1000, 20000}) {
            SCOPED_TRACE(options + std::to_string(length));
            EXPECT_NE(Native("{call " + std::string(length, 'A') + "(1)}", SQL_ERROR).find("Unknown procedure 'AAA"), std::string::npos);
        }
    }
}

TEST_F(NativeSqlLimitsTest, ApostropheInAProcedureName) {
    EXPECT_NE(Native("{call A'B'C(1)}", SQL_ERROR).find("Unknown procedure 'A'B'C'"), std::string::npos);
}

TEST_F(NativeSqlLimitsTest, IncompleteSequences) {
    for (const char* text : {"{", "{ ", "{f", "{fn", "{?", "{?=", "{call", "{call ", "{call \"", "{call FUZZ_OUT(1,", "{call FUZZ_IN(1,", "{call FUZZ_IN(",
                             "{call FUZZ_NONE(", "S", "SE", "SET", "{d", "'", "\"a", "(", "(SELECT 1"}) {
        SCOPED_TRACE(text);
        std::unique_ptr<SQLCHAR[]> in(new SQLCHAR[strlen(text)]);
        memcpy(in.get(), text, strlen(text));
        SQLCHAR out[200];
        SQLINTEGER length = -1;
        if (SQL_SUCCEEDED(SQLNativeSql(hDbc, in.get(), (SQLINTEGER)strlen(text), out, sizeof(out), &length))) {
            EXPECT_EQ((size_t)length, strlen((char*)out)) << out;
        }
    }
}

TEST_F(NativeSqlLimitsTest, TextOfTheProgramIsNotChanged) {
    EXPECT_EQ(Native("(SELECT 1 FROM RDB$DATABASE) UNION (SELECT 2 FROM RDB$DATABASE)"),
              " SELECT 1 FROM RDB$DATABASE  UNION  SELECT 2 FROM RDB$DATABASE ");
}

TEST_F(NativeSqlLimitsTest, SchemaRemovedAndIdentifiersQuoted) {
    Reconnect("AUTOQUOTED=Y;USESCHEMA=1;");
    EXPECT_EQ(Native("SELECT Ab, Cd, Ef FROM SYSDBA.Gh WHERE Ij = 1"), "SELECT \"Ab\", \"Cd\", \"Ef\" FROM \"Gh\" WHERE \"Ij\" = 1");
}

TEST_F(NativeSqlLimitsTest, LongValueInConvert) {
    const std::string value(9000, '7');
    EXPECT_EQ(Native("SELECT {fn CONVERT('" + value + "', SQL_VARCHAR)} FROM RDB$DATABASE"),
              "SELECT  cast('" + value + "' as varchar)  FROM RDB$DATABASE");
}

// Names have up to 255 bytes and all of them have to fit in the buffer. Too many
// are an error, and no longer written behind it.
TEST_F(NativeSqlLimitsTest, ReservedTables) {
    const std::string start = "SET TRANSACTION READ WRITE RESERVING ";
    auto list = [](size_t count, size_t length) {
        std::string tables;
        for (size_t n = 0; n < count; ++n) tables += (n ? ", " : "") + std::string(length, 'T');
        return tables;
    };
    const std::string error = "RESERVING has too many or too long table names";
    EXPECT_EQ(Native(start + list(1, 31) + " FOR SHARED WRITE").substr(0, start.size()), start);
    EXPECT_EQ(Native(start + list(200, 1) + " FOR SHARED WRITE").substr(0, start.size()), start);
    EXPECT_EQ(Native(start + list(1, 255) + " FOR SHARED WRITE").substr(0, start.size()), start);
    EXPECT_NE(Native(start + list(1, 256) + " FOR SHARED WRITE", SQL_ERROR).find(error), std::string::npos);
    EXPECT_NE(Native(start + list(257, 1) + " FOR SHARED WRITE", SQL_ERROR).find(error), std::string::npos);
    EXPECT_NE(Native(start + list(100, 60) + " FOR SHARED WRITE", SQL_ERROR).find(error), std::string::npos);
    EXPECT_NE(Native(start + "\"" + std::string(6000, 'T') + "\" FOR SHARED WRITE", SQL_ERROR).find(error), std::string::npos);
}

// The search in the list of names went wrong when only some of them had USING
TEST_F(NativeSqlLimitsTest, NamedTransactionsWithAndWithoutUsing) {
    for (int n = 0; n < 12; ++n)
        Native("DECLARE TRANSACTION NAME FUZZ_N" + std::to_string(n) + " READ WRITE" + (n % 3 ? "" : " USING FUZZ_USING"));
    for (int n = 0; n < 12; ++n) {
        Native("SET TRANSACTION NAME FUZZ_N" + std::to_string(n));
        Native("SET TRANSACTION NAME FUZZ_N" + std::to_string(n) + " USING FUZZ_USING", n % 3 ? SQL_ERROR : SQL_SUCCESS);
    }
}

// The names given to catalog functions take the same way as those of procedures
TEST_F(NativeSqlLimitsTest, NamesInCatalogFunctions) {
    TempTable table(this, "\"FUZZ'S TABLE\"", "ID INTEGER");
    ReallocStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLTables(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)"FUZZ'S TABLE", SQL_NTS, nullptr, 0))) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    EXPECT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    ReallocStmt();
    const std::string name(300, 'A'), pattern = name + "%";
    for (const std::string& text : {name, pattern}) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLTables(hStmt, nullptr, 0, nullptr, 0, (SQLCHAR*)text.c_str(), SQL_NTS, nullptr, 0)));
        EXPECT_EQ(SQLFetch(hStmt), SQL_NO_DATA);
        ReallocStmt();
    }
}
