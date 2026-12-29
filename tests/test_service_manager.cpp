// tests/test_service_manager.cpp — answers of the Firebird service manager
//
// The configuration dialog shows these answers. They come from the server, so
// their lengths cannot be trusted. A fake service supplies them here.

#ifdef _WIN32
#include <windows.h>
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "test_helpers.h"
#include "IscDbc.h"
#include "IscConnection.h"
#include "SQLException.h"
#include "Parameters.h"
#include "ServiceManager.h"

using namespace IscDbcLibrary;

namespace {

class FakeService : public Firebird::IServiceImpl<FakeService, Firebird::CheckStatusWrapper> {
public:
    std::string response;

    void addRef() override {}
    int release() override { return 1; }
    void deprecatedDetach(Firebird::CheckStatusWrapper*) override {}
    void detach(Firebird::CheckStatusWrapper*) override {}
    void cancel(Firebird::CheckStatusWrapper*) override {}
    void start(Firebird::CheckStatusWrapper*, unsigned, const unsigned char*) override {}
    void query(Firebird::CheckStatusWrapper*, unsigned, const unsigned char*, unsigned,
               const unsigned char*, unsigned bufferLength, unsigned char* buffer) override {
        memcpy(buffer, response.data(), std::min<size_t>(bufferLength, response.size()));
    }
};

std::string Number(unsigned value, int bytes) {
    std::string out;
    for (int i = 0; i < bytes; ++i)
        out += (char)(value >> (8 * i));
    return out;
}

std::string Text(char item, const std::string& text) {
    return item + Number((unsigned)text.size(), 2) + text;
}

class ServiceManagerTest : public ::testing::Test {
protected:
    // Bytes after the buffer that the driver was given; they must not change.
    static constexpr char kGuard = 0x5A;
    static constexpr size_t kGuardSize = 4096;

    CServiceManager services;
    FakeService service;
    Parameters properties;
    std::vector<char> out;

    void SetUp() override {
        const std::string client = ConnectionValue("CLIENT");
        services.GDS = new CFbDll;
        try {
            services.GDS->LoadDll(client.empty() ? nullptr : client.c_str(),
#ifdef _WIN32
                                  "fbclient.dll");
#else
                                  "libfbclient.so.2");
#endif
        }
        catch (const SQLException& error) {
            GTEST_SKIP() << error.getText();
        }
        services.svcHandle = &service;
    }

    void TearDown() override {
        services.svcHandle = nullptr;
    }

    void Answer(const std::string& response, size_t capacity) {
        service.response = response;
        out.assign(capacity + kGuardSize, kGuard);
    }

    bool GuardIsIntact(size_t capacity) const {
        return std::all_of(out.begin() + capacity, out.end(), [](char c) { return c == kGuard; });
    }
};

} // namespace

TEST_F(ServiceManagerTest, LineIsReadWhole) {
    Answer(Text(isc_info_svc_line, "gbak: writing table T") + (char)isc_info_end, 1024);
    int length = -1, errors = 0;
    EXPECT_TRUE(services.nextQuery(out.data(), 1024, length, errors));
    EXPECT_STREQ(out.data(), "gbak: writing table T");
    EXPECT_EQ(length, 21);
    EXPECT_EQ(errors, 0);
}

TEST_F(ServiceManagerTest, EmptyLineEndsTheOutput) {
    Answer(Text(isc_info_svc_line, "") + (char)isc_info_end, 1024);
    int length = -1, errors = 0;
    EXPECT_FALSE(services.nextQuery(out.data(), 1024, length, errors));
    EXPECT_STREQ(out.data(), "");
    EXPECT_EQ(length, 0);
}

TEST_F(ServiceManagerTest, LineLongerThanTheOutputIsCut) {
    Answer(Text(isc_info_svc_line, std::string(500, 'x')) + (char)isc_info_end, 64);
    int length = -1, errors = 0;
    services.nextQuery(out.data(), 64, length, errors);
    EXPECT_EQ(length, 63);
    EXPECT_EQ(std::string(out.data()), std::string(63, 'x'));
    EXPECT_TRUE(GuardIsIntact(64));
}

TEST_F(ServiceManagerTest, LineLengthBeyondTheAnswerIsLimited) {
    // The length says 65535, but the answer has room for 1021 at most.
    Answer((char)isc_info_svc_line + Number(0xFFFF, 2) + std::string(2000, 'x'), 4096);
    int length = -1, errors = 0;
    services.nextQuery(out.data(), 4096, length, errors);
    EXPECT_LE(length, 1021);
    EXPECT_EQ((int)strlen(out.data()), length);

    Answer((char)isc_info_svc_limbo_trans + Number(0xFFFF, 2) + std::string(2000, 'x'), 4096);
    services.nextQueryLimboTransactionInfo(out.data(), 4096, length);
    EXPECT_LE(length, 1021);
    EXPECT_EQ((int)strlen(out.data()), length);
}

TEST_F(ServiceManagerTest, UsersAreListed) {
    // Firebird 3+ also sends isc_spb_sec_admin, whose value 1 looks like isc_info_end.
    std::string users;
    for (const char* name : { "SYSDBA", "ANA", "X" })
        users += Text(isc_spb_sec_username, name)
            + Text(isc_spb_sec_firstname, "First") + Text(isc_spb_sec_middlename, "")
            + Text(isc_spb_sec_lastname, "Last")
            + (char)isc_spb_sec_userid + Number(7, 4)
            + (char)isc_spb_sec_groupid + Number(9, 4)
            + (char)isc_spb_sec_admin + Number(1, 4);
    Answer(Text(isc_info_svc_get_users, users) + (char)isc_info_end, 4096);

    int length = 0;
    ASSERT_TRUE(services.nextQueryUserInfo(out.data(), 4096, length));

    std::string names;
    int count = 0;
    for (const UserInfo* info = (const UserInfo*)out.data(); info; info = info->next, ++count) {
        ASSERT_EQ((uintptr_t)info % alignof(UserInfo), 0u);
        names += std::string(info->userName) + ' ';
        EXPECT_STREQ(info->firstName, "First");
        EXPECT_STREQ(info->middleName, "");
        EXPECT_STREQ(info->lastName, "Last");
        EXPECT_EQ(info->userId, 7);
        EXPECT_EQ(info->groupId, 9);
    }
    EXPECT_EQ(count, 3);
    EXPECT_EQ(names, "SYSDBA ANA X ");
    EXPECT_TRUE(GuardIsIntact(4096));
}

TEST_F(ServiceManagerTest, UsersThatDoNotFitAreLeftOut) {
    std::string users;
    for (int i = 0; i < 100; ++i)
        users += Text(isc_spb_sec_username, "USER" + std::to_string(i))
            + Text(isc_spb_sec_firstname, std::string(20, 'f'));
    const size_t capacity = 1000;
    Answer(Text(isc_info_svc_get_users, users) + (char)isc_info_end, capacity);

    int length = 0;
    ASSERT_TRUE(services.nextQueryUserInfo(out.data(), (int)capacity, length));
    EXPECT_LE(length, (int)capacity);
    EXPECT_TRUE(GuardIsIntact(capacity));

    int count = 0;
    for (const UserInfo* info = (const UserInfo*)out.data(); info; info = info->next, ++count)
        EXPECT_EQ(std::string(info->userName), "USER" + std::to_string(count));
    EXPECT_GT(count, 1);
    EXPECT_LT(count, 100);
}

TEST_F(ServiceManagerTest, BrokenUserAnswersAreRejected) {
    const std::string name = Text(isc_spb_sec_username, "ANA");
    const std::string cut = (char)isc_spb_sec_username + Number(0xFFFF, 2) + "ANA";
    const std::string all[] = {
        "",
        std::string(1, (char)isc_info_svc_get_users),
        (char)isc_info_svc_get_users + Number(0xFFFF, 2) + cut,
        Text(isc_info_svc_get_users, Text(isc_spb_sec_firstname, "no user before")),
        Text(isc_info_svc_get_users, (char)isc_spb_sec_userid + Number(7, 4)),
        Text(isc_info_svc_get_users, name + (char)isc_spb_sec_userid + "\1"),
        Text(isc_info_svc_get_users, name + (char)isc_spb_sec_lastname + Number(500, 2) + "L"),
        Text(isc_info_svc_get_users, name + "\x63unknown"),
    };
    for (const std::string& response : all) {
        Answer(response, 1024);
        int length = 0;
        services.nextQueryUserInfo(out.data(), 1024, length);
        EXPECT_GE(length, 0);
        EXPECT_LE(length, 1024);
        EXPECT_TRUE(GuardIsIntact(1024));
    }
}

TEST_F(ServiceManagerTest, LongServerNameAndMissingValuesAreHandled) {
    services.svcHandle = nullptr;
    const std::string client = ConnectionValue("CLIENT");
    if (!client.empty())
        properties.putValue("client", client.c_str());
    // Neither a user nor a database, and a name that is no valid host.
    properties.putValue("serverName", std::string(2000, '.').c_str());
    EXPECT_THROW(services.startBackupDatabase(&properties, 0), std::exception);
    services.svcHandle = nullptr;
}
