// tests/test_iscdbc_unit.cpp — IscDbc classes used directly, without ODBC
//
// The ODBC functions convert fetched rows themselves and never get here, so the
// code covered by these tests cannot be reached through the driver manager.

#ifdef _WIN32
#include <windows.h>
#endif

#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <string>

#include "IscDbc.h"
#include "Connection.h"
#include "LoadFbClientDll.h"
#include "SQLException.h"
#include "DateTime.h"
#include "Parameters.h"
#include "ParametersEvents.h"

#ifdef _WIN32
UINT codePage = CP_ACP; // the driver defines it in Main.cpp, for WideCodec.cpp
#endif

using namespace IscDbcLibrary;

// ===== Conversion of text to a date =====

TEST(IscDbcDateTimeTest, OverlongTokenDoesNotOverflow) {
    // One token, far longer than the conversion's buffer: text, then digits.
    for (char c : {'x', '1'}) {
        const std::string text(400, c);
        try {
            DateTime::convert(text.c_str(), (int)text.size());
        }
        catch (const SQLException&) {
            // Not a date; that is the expected answer.
        }
    }
}

TEST(IscDbcDateTimeTest, DateIsStillConverted) {
    const char text[] = "12/31/2024";
    DateTime date = DateTime::convert(text, (int)sizeof(text) - 1);
    char out[20] = {};
    date.getString(sizeof(out), out);
    EXPECT_STREQ(out, "2024-12-31");
}

// ===== Parameter lists after clear() =====

TEST(IscDbcParametersTest, ClearResetsCount) {
    Parameters parameters;
    parameters.putValue("a", "1");
    parameters.putValue("b", "2");
    ASSERT_EQ(parameters.getCount(), 2);
    parameters.clear();
    EXPECT_EQ(parameters.getCount(), 0);
    parameters.putValue("c", "3");
    EXPECT_EQ(parameters.getCount(), 1);
}

TEST(IscDbcParametersTest, EventsClearResetsCount) {
    ParametersEvents* events = new ParametersEvents;
    events->putNameEvent("a");
    events->clear();
    // A stale count would walk the empty list here.
    EXPECT_FALSE(events->isChanged(0));
    events->release();
}

// ===== Reference counting =====

TEST(IscDbcServiceManagerTest, ReleaseReturnsRemainingCount) {
    ServiceManager* services = createServices();
    services->addRef();
    EXPECT_EQ(services->release(), 1);
    EXPECT_EQ(services->release(), 0);
}

// ===== CHAR columns =====

// Value of one keyword of FIREBIRD_ODBC_CONNECTION, or an empty string.
static std::string ConnectionValue(const std::string& key) {
    const char* env = std::getenv("FIREBIRD_ODBC_CONNECTION");
    const std::string all = ";" + std::string(env ? env : "") + ";";
    auto upper = [](std::string s) {
        for (char& c : s)
            c = (char)toupper((unsigned char)c);
        return s;
    };
    const size_t at = upper(all).find(";" + key + "=");
    if (at == std::string::npos)
        return "";
    const size_t begin = at + key.size() + 2;
    return all.substr(begin, all.find(';', begin) - begin);
}

TEST(IscDbcResultSetTest, AdjacentCharColumnsKeepTheirValues) {
    std::string database = ConnectionValue("DATABASE");
    if (database.empty())
        database = ConnectionValue("DBNAME");
    if (database.empty())
        GTEST_SKIP() << "FIREBIRD_ODBC_CONNECTION names no database";

    Connection* connection = createConnection();
    Properties* properties = connection->allocProperties();
    properties->putValue("user", ConnectionValue("UID").c_str());
    properties->putValue("password", ConnectionValue("PWD").c_str());
    properties->putValue("charset", "NONE");     // one byte for each character
    const std::string client = ConnectionValue("CLIENT");
    if (!client.empty())
        properties->putValue("client", client.c_str());

    try {
        connection->openDatabase(database.c_str(), properties);
        PreparedStatement* statement = connection->prepareStatement(
            "SELECT CAST('ab' AS CHAR(5)), CAST('cd' AS CHAR(5)), CAST('ef' AS CHAR(5))"
            " FROM RDB$DATABASE");
        ResultSet* rows = statement->executeQuery();
        ASSERT_TRUE(rows->next());
        // The values are copied by length; nothing is written into the row.
        EXPECT_STREQ(rows->getString(1), "ab   ");
        EXPECT_STREQ(rows->getString(2), "cd   ");
        EXPECT_STREQ(rows->getString(3), "ef   ");
        rows->release();
        statement->release();
    }
    catch (const SQLException& error) {
        ADD_FAILURE() << error.getText();
    }
    properties->release();
    connection->close();
}

// ===== Choice of the client library =====

namespace {

// A system library that is always present and is no Firebird client.
#ifdef _WIN32
const char* const notAClient = "kernel32.dll";
#elif defined(__APPLE__)
const char* const notAClient = "/usr/lib/libSystem.B.dylib";
#else
const char* const notAClient = "libm.so.6";
#endif

} // namespace

TEST(IscDbcClientLibraryTest, UnsuitableLibraryDoesNotHideTheDefault) {
    const char* env = std::getenv("FIREBIRD_ODBC_CONNECTION");
    const std::string conn = env ? env : "";
    const size_t start = conn.find("CLIENT=");
    if (start == std::string::npos)
        GTEST_SKIP() << "no CLIENT in connection string";
    const size_t value = start + 7;
    const std::string client = conn.substr(value, conn.find(';', value) - value);

    CFbDll dll;
    try {
        EXPECT_TRUE(dll.LoadDll(notAClient, client.c_str()));
        EXPECT_NE(dll._prov, nullptr);
    }
    catch (const SQLException& error) {
        ADD_FAILURE() << error.getText();
    }
}

TEST(IscDbcClientLibraryTest, ErrorNamesTheLibraryThatWasLoaded) {
    CFbDll dll;
    try {
        dll.LoadDll("no-such-client-library", notAClient);
        ADD_FAILURE() << "a library without the entry point was accepted";
    }
    catch (const SQLException& error) {
        EXPECT_NE(std::string(error.getText()).find(notAClient), std::string::npos)
            << error.getText();
    }
    EXPECT_FALSE(dll._Handle);
}
