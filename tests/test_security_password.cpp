// tests/test_security_password.cpp — Regression tests for CSecurityPassword.
//
// The SecurityPassword encode/decode pair obfuscates a password before it is
// persisted in a DSN (ODBC.INI). These tests pin the wire format (which must
// NOT change: values written by previous driver versions must keep decoding)
// and verify the hardening added for issue #3:
//   * no stack overflow for long passwords (callers size their buffers),
//   * decode fails cleanly on invalid input without leaving garbage behind.
//
// This is a pure-logic test: it includes SecurityPassword.h directly and needs
// no database connection.

#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "../SecurityPassword.h"
#include "test_helpers.h"

using namespace classSecurityPassword;

namespace {

// Helper: encode -> hex string.
std::string Encode(const char* password) {
    char buffer[8192];
    CSecurityPassword security;
    EXPECT_TRUE(security.encode(password, buffer, (int)sizeof(buffer)))
        << "encode failed for a buffer that should be large enough";
    return std::string(buffer);
}

// Helper: decode a hex string -> plaintext (empty on failure).
std::string Decode(const std::string& hex) {
    char buffer[8192];
    CSecurityPassword security;
    bool ok = security.decode(hex.c_str(), buffer, (int)sizeof(buffer));
    if (!ok) {
        return std::string();
    }
    return std::string(buffer);
}

}  // namespace

class SecurityPasswordTest : public ::testing::Test {};

// --- Values produced by the ORIGINAL (pre-hardening) code. These must keep
// --- decoding to the same plaintext, and encoding the same plaintext must
// --- still produce these exact strings.

TEST_F(SecurityPasswordTest, DecodesValueWrittenByCurrentCode) {
    struct Ref {
        const char* plaintext;
        const char* encoded;
    };
    static const Ref refs[] = {
        {"masterkey",
         "DKEBFJENHFCOBHGHLAIMNAAFICELEAEGDNMFNOGALAMHBBGCHFADNKCBPPGMANOGIEKENIOPHDIPBIECPLLLCBIKEJKMJLPLIB"},
        {"a",
         "DKEBFIGPHGINJEKLLCMJNAOHPOAGBNCEDLECFJGAHHIOJFKMLDMKNBOIPPAHBOCFDMEDFKGBHIIPJGKNFI"},
        {"ab",
         "DKKCFIOCHGCDJEGDLCKDNAODPOCEBNGEDLKEFJOEHHCFJFGFLDKFNBOFPPCGBOGGDMKGFKOGHICHJGGHDDEP"},
        {"",
         "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"},
        {"SuperSecretPassword123!@#",
         "PEIAAMCKAFONBMENIJAOAMABPOGJJDIEPOKLAKGLAPOGJNAEHJKBFEALPECJJKOGPCKNNIEFAOIPBIECMBPICLCHOLIMKCJJALCHILLMOCJIBLAGDKJOLCLMAPECNOLNMG"},
    };

    for (const Ref& ref : refs) {
        EXPECT_EQ(Encode(ref.plaintext), ref.encoded)
            << "encode changed the wire format for plaintext: " << ref.plaintext;
        EXPECT_EQ(Decode(ref.encoded), ref.plaintext)
            << "decode no longer reads a value written by previous code: " << ref.encoded;
    }
}

TEST_F(SecurityPasswordTest, DecodesLongValueWrittenByCurrentCode) {
    // 100-char plaintext ("abc...z" repeated), encoded by the original code.
    std::string plaintext;
    for (int i = 0; i < 100; ++i) {
        plaintext.push_back((char)('a' + (i % 26)));
    }
    const char* encoded =
        "DKKCFPEAHFOOJMIOLECPNNMAPHGDBDAHDPKLFMEBHKOHJJIPLJCINBOFDOMKJLKAPJIHFJGPLJEIBLCCJJOHLPCGBCIGPJEHBPMGPCCGFJCHHPGHFDMHLIIGNOAHDDGHBIGGJPEGHCKGNJKHPPOGNCEGDJAHFPIGLCOHJIOGLOCHBDIHPIEGBOMHFCMGLJIHNPAGDCGGBJGHDPKGJCAGHJMGJOEHHDKHNIKGPOOHNDEHJJOHLPCGBCIGPJEHBPMGPCCGFJCHHPGHFDMHLIIGNOAH";

    EXPECT_EQ(Encode(plaintext.c_str()), encoded);
    EXPECT_EQ(Decode(encoded), plaintext);
}

// --- Round-trip across a range of lengths, including long passwords that used
// --- to overflow the fixed 256-byte caller buffers.

TEST_F(SecurityPasswordTest, RoundTripLongPasswords) {
    for (int length = 1; length <= 1000; ++length) {
        std::string password;
        password.reserve(length);
        for (int i = 0; i < length; ++i) {
            password.push_back((char)(33 + (i % 94)));  // printable ASCII
        }

        std::string encoded = Encode(password.c_str());
        EXPECT_EQ(encoded.size(), 2 * (40 + length));
        EXPECT_EQ(Decode(encoded), password)
            << "round-trip mismatch at length " << length;
    }
}

// --- Invalid inputs must fail cleanly and leave no garbage in the destination.

TEST_F(SecurityPasswordTest, RejectsInvalidInputWithoutGarbage) {
    const char* invalid[] = {
        "ABC",     // odd length
        "AAAA",    // too short (decodes to 2 bytes, fewer than the 40-byte key)
        "",        // empty
    };

    for (const char* input : invalid) {
        char buffer[64];
        std::memset(buffer, 0x7f, sizeof(buffer));
        CSecurityPassword security;
        bool ok = security.decode(input, buffer, (int)sizeof(buffer));
        EXPECT_FALSE(ok) << "decode accepted invalid input: " << input;
        EXPECT_EQ(buffer[0], '\0')
            << "decode left garbage for invalid input: " << input;
    }
}

TEST_F(SecurityPasswordTest, RejectsOutOfRangeCharacters) {
    // 80 characters = 40 decoded bytes (the key), but the last hex nibble is
    // 'Z' / lowercase, which is outside the 'A'..'P' alphabet the encoder uses.
    const char* withHighChar =
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAZ";
    const char* withLowercase =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

    char buffer[64];
    std::memset(buffer, 0x7f, sizeof(buffer));
    CSecurityPassword security;
    EXPECT_FALSE(security.decode(withHighChar, buffer, (int)sizeof(buffer)));
    EXPECT_EQ(buffer[0], '\0');

    std::memset(buffer, 0x7f, sizeof(buffer));
    EXPECT_FALSE(security.decode(withLowercase, buffer, (int)sizeof(buffer)));
    EXPECT_EQ(buffer[0], '\0');
}

TEST_F(SecurityPasswordTest, RejectsUndersizedDestination) {
    std::string encoded = Encode("masterkey");  // 98 hex chars -> 9-byte password

    char tiny[3];
    std::memset(tiny, 0x7f, sizeof(tiny));
    CSecurityPassword security;
    EXPECT_FALSE(security.decode(encoded.c_str(), tiny, (int)sizeof(tiny)));
    EXPECT_EQ(tiny[0], '\0');
}

TEST_F(SecurityPasswordTest, RejectsUndersizedEncodeBuffer) {
    char tiny[10];
    CSecurityPassword security;
    EXPECT_FALSE(security.encode("masterkey", tiny, (int)sizeof(tiny)));
}

// The connection string returned by the driver carries the encoded password;
// connecting again with it must work.
TEST(SecurityPasswordConnectionTest, ReturnedConnectionStringReconnects) {
    const std::string conn = GetConnectionString();
    if (conn.empty())
        GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION not set";

    SQLHENV env = SQL_NULL_HENV;
    ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env)));
    SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);

    std::string current = conn;
    for (int attempt = 0; attempt < 2; ++attempt) {
        SQLHDBC dbc = SQL_NULL_HDBC;
        ASSERT_TRUE(SQL_SUCCEEDED(SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc)));
        SQLCHAR out[2048] = {};
        SQLSMALLINT outLen = 0;
        const SQLRETURN ret = SQLDriverConnect(dbc, NULL, (SQLCHAR*)current.c_str(), SQL_NTS,
                                               out, sizeof(out), &outLen, SQL_DRIVER_NOPROMPT);
        EXPECT_TRUE(SQL_SUCCEEDED(ret)) << "attempt " << attempt << ": "
                                        << GetOdbcError(SQL_HANDLE_DBC, dbc);
        if (SQL_SUCCEEDED(ret)) {
            current = (const char*)out;
            SQLDisconnect(dbc);
        }
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
        if (!SQL_SUCCEEDED(ret))
            break;
    }
    SQLFreeHandle(SQL_HANDLE_ENV, env);
}
