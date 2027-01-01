// tests/test_wide_codec.cpp - conversion between Firebird's character sets and UTF-16

#ifdef _WIN32
#include <windows.h>
#endif
#include <gtest/gtest.h>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "IscDbc.h"
#include "WideCodec.h"

using namespace IscDbcLibrary;

namespace {

typedef std::vector<unsigned> Units;
enum { FSS = 3, UTF8 = 4 };
const bool OWN_CHARSET = true;      // as with COLUMNCHARSET=Y. This only matters on Windows

Units ToWide(int charset, const std::string& bytes) {
    std::vector<WideChar> out(bytes.size() + 2, 0x5a5a);
    const size_t length = WideCodec(charset, OWN_CHARSET).toWide(bytes.data(), bytes.size(), out.data());
    EXPECT_LE(length, bytes.size());
    EXPECT_EQ(out[bytes.size()], 0x5a5a) << "written after the end";
    return Units(out.begin(), out.begin() + length);
}

std::string FromWide(int charset, const Units& units, bool* lossy = nullptr, size_t size = (size_t)-1) {
    const std::vector<WideChar> in(units.begin(), units.end());
    if (size == (size_t)-1) size = units.size() * WideCodec::MAX_BYTES_PER_UNIT;
    std::string out(size + 1, '\x5a');
    const size_t length = WideCodec(charset, OWN_CHARSET).fromWide(in.data(), in.size(), &out[0], size, lossy);
    EXPECT_LE(length, size);
    EXPECT_EQ(out[size], '\x5a') << "written after the end";
    return out.substr(0, length);
}

Units Encode(unsigned c) {
    if (c < 0x10000) return Units(1, c);
    return {0xd800 + ((c - 0x10000) >> 10), 0xdc00 + ((c - 0x10000) & 0x3ff)};
}

}  // namespace

TEST(WideCodecTest, KnownUtf8) {
    EXPECT_EQ(ToWide(UTF8, "aZ"), (Units{'a', 'Z'}));
    EXPECT_EQ(ToWide(UTF8, "\xC3\xA9"), (Units{0xe9}));
    EXPECT_EQ(ToWide(UTF8, "\xE2\x82\xAC"), (Units{0x20ac}));
    EXPECT_EQ(ToWide(UTF8, "\xF0\x9F\x98\x80"), (Units{0xd83d, 0xde00}));
    EXPECT_EQ(ToWide(UTF8, "\xF4\x8F\xBF\xBF"), (Units{0xdbff, 0xdfff}));
    EXPECT_EQ(ToWide(UTF8, ""), Units{});
}

TEST(WideCodecTest, EveryCharacterThereAndBack) {
    std::vector<WideChar> all;
    size_t expected = 0;
    for (unsigned c = 1; c <= 0x10ffff; ++c) {
        if (c >= 0xd800 && c <= 0xdfff) continue;
        for (unsigned unit : Encode(c)) all.push_back((WideChar)unit);
        expected += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    }
    std::vector<char> bytes(expected);
    bool lossy = false;
    ASSERT_EQ(WideCodec(UTF8).fromWide(all.data(), all.size(), bytes.data(), bytes.size(), &lossy), expected);
    EXPECT_FALSE(lossy);
    std::vector<WideChar> back(bytes.size());
    ASSERT_EQ(WideCodec(UTF8).toWide(bytes.data(), bytes.size(), back.data()), all.size());
    back.resize(all.size());
    EXPECT_TRUE(back == all);
}

TEST(WideCodecTest, UnicodeFssKeepsSurrogates) {
    const Units emoji = {0xd83d, 0xde00};
    const std::string bytes = FromWide(FSS, emoji);
    EXPECT_EQ(bytes.size(), 6u);
    EXPECT_EQ(ToWide(FSS, bytes), emoji);
    EXPECT_EQ(ToWide(FSS, "\xE2\x82\xAC"), (Units{0x20ac}));
}

// Text after a bad byte used to be lost
TEST(WideCodecTest, BadBytesAreReplaced) {
    const struct { const char* bytes; Units units; } cases[] = {
        {"a\xFF""b", {'a', 0xfffd, 'b'}},
        {"\x80z", {0xfffd, 'z'}},
        {"\xC3", {0xfffd}},                                 // cut off
        {"\xE2\x82", {0xfffd, 0xfffd}},
        {"\xF0\x9F\x98", {0xfffd, 0xfffd, 0xfffd}},
        {"\xC3(", {0xfffd, '('}},
        {"\xC0\xAF", {0xfffd, 0xfffd}},                     // longer than necessary
        {"\xE0\x80\xAF", {0xfffd, 0xfffd, 0xfffd}},
        {"\xED\xA0\x80", {0xfffd, 0xfffd, 0xfffd}},         // surrogate
        {"\xF4\x90\x80\x80", {0xfffd, 0xfffd, 0xfffd, 0xfffd}},  // above U+10FFFF
        {"\xF8\x88\x80\x80\x80", {0xfffd, 0xfffd, 0xfffd, 0xfffd, 0xfffd}},
    };
    for (const auto& c : cases) EXPECT_EQ(ToWide(UTF8, c.bytes), c.units) << testing::PrintToString(c.bytes);
}

TEST(WideCodecTest, HalfCharactersAreLossy) {
    for (const Units& units : {Units{0xd83d}, Units{0xde00}, Units{0xde00, 0xd83d}, Units{0xd83d, 'a'}, Units{'a', 0xd83d}}) {
        bool lossy = false;
        const std::string bytes = FromWide(UTF8, units, &lossy);
        EXPECT_TRUE(lossy);
        EXPECT_EQ(bytes.size(), units.size());
    }
}

TEST(WideCodecTest, OnlyWholeCharactersAreWritten) {
    const Units text = {'a', 0xe9, 0x20ac, 0xd83d, 0xde00, 'z'};    // 1 + 2 + 3 + 4 + 1 bytes
    const size_t expected[] = {0, 1, 1, 3, 3, 3, 6, 6, 6, 6, 10, 11, 11};
    for (size_t size = 0; size < 13; ++size) EXPECT_EQ(FromWide(UTF8, text, nullptr, size).size(), expected[size]) << size;
}

TEST(WideCodecTest, NulIsACharacter) {
    EXPECT_EQ(ToWide(UTF8, std::string("a\0\xC3\xA9", 4)), (Units{'a', 0, 0xe9}));
    EXPECT_EQ(FromWide(UTF8, {'a', 0, 0xe9}), std::string("a\0\xC3\xA9", 4));
}

TEST(WideCodecTest, CountCharacters) {
    const WideCodec utf8(UTF8);
    EXPECT_EQ(utf8.countCharacters("", 0), 0u);
    EXPECT_EQ(utf8.countCharacters("abc  ", 5), 5u);
    EXPECT_EQ(utf8.countCharacters("\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80 ", 10), 4u);
    EXPECT_EQ(WideCodec(findCharsetsCode("WIN1252")).countCharacters("\xE9\x80 ", 3), 3u);
    EXPECT_EQ(WideCodec(findCharsetsCode("GBK"), OWN_CHARSET).countCharacters("\xD6\xD0\xCE\xC4 a", 6), 4u);
}

TEST(WideCodecTest, BytesOfCharacters) {
    const WideCodec utf8(UTF8);
    const std::string text = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80z";
    const size_t ends[] = {0, 1, 3, 6, 10, 11, 11, 11};
    for (size_t n = 0; n < 8; ++n) EXPECT_EQ(utf8.bytesOfCharacters(text.data(), text.size(), n), ends[n]) << n;
    EXPECT_EQ(utf8.bytesOfCharacters(text.data(), 5, 3), 5u);              // ends within the third
    EXPECT_EQ(utf8.bytesOfCharacters("a\x82\xAC", 3, 1), 1u);              // the rest of a character that was cut
    EXPECT_EQ(utf8.bytesOfCharacters("", 0, 0), 0u);
    EXPECT_EQ(WideCodec(findCharsetsCode("WIN1252")).bytesOfCharacters("\xE9\x80 ", 3, 2), 2u);
    // Characters of one, two and four bytes, on Windows with any code page of the system
    const struct { const char* name; const char* text; std::vector<size_t> ends; } others[] = {
        {"GBK", "\xD6\xD0\xCE\xC4 a", {0, 2, 4, 5, 6, 6}},
        {"GB_2312", "\xB0\xA1z", {0, 2, 3, 3}},
        {"BIG_5", "\xA4\x40\xA4\x40", {0, 2, 4, 4}},           // the second byte can be ASCII
        {"KSC_5601", "a\xB0\xA1", {0, 1, 3, 3}},
        {"EUCJ_0208", "\xA4\xA2\x8E\xB1", {0, 2, 4}},
        {"SJIS_0208", "\x82\xA0\xB1\x83\x5C", {0, 2, 3, 5}},   // B1 is a character of one byte
        {"CP943C", "\xB1\xFA\x40", {0, 1, 3}},
        {"GB18030", "\x81\x30\x81\x30\xD6\xD0z", {0, 4, 6, 7}},
        {"ISO8859_1", "\xE9\xE9", {0, 1, 2}},
    };
    for (const auto& c : others)
        for (size_t n = 0; n < c.ends.size(); ++n)
            EXPECT_EQ(WideCodec(findCharsetsCode(c.name)).bytesOfCharacters(c.text, strlen(c.text), n), c.ends[n]) << c.name << " " << n;
}

TEST(WideCodecTest, WideLength) {
    const WideChar text[] = {'a', 'b', 0, 'c'};
    EXPECT_EQ(wideLength(text), 2u);
    EXPECT_EQ(wideLength(text, 1), 1u);
    EXPECT_EQ(wideLength(text, 0), 0u);
}

TEST(WideCodecTest, OtherCharacterSets) {
    const struct { const char* name; const char* bytes; Units units; } cases[] = {
        {"WIN1252", "\x80\xE9", {0x20ac, 0xe9}},
        {"WIN1250", "\xE8\x9E", {0x10d, 0x17e}},
        {"WIN1251", "\xC6\xFF", {0x416, 0x44f}},
        {"ISO8859_1", "\xE9", {0xe9}},
        {"ISO8859_2", "\xB9", {0x161}},
        {"DOS850", "\x82", {0xe9}},
        {"KOI8R", "\xD0", {0x43f}},
        {"SJIS_0208", "\x82\xA0", {0x3042}},
        {"EUCJ_0208", "\xA4\xA2", {0x3042}},
        {"GB_2312", "\xB0\xA1", {0x554a}},
        {"BIG_5", "\xA4\x40", {0x4e00}},
        {"GB18030", "\x81\x30\x81\x30", {0x80}},
#ifndef __APPLE__       // its iconv only knows the characters up to U+FFFF
        {"GB18030", "\x95\x32\x82\x36", {0xd840, 0xdc00}},
#endif
        {"KSC_5601", "\xB0\xA1", {0xac00}},
        {"GBK", "\xD6\xD0", {0x4e2d}},
        {"CP943C", "\x82\xA0", {0x3042}},
        {"TIS620", "\xE0", {0xe40}},
        {"WIN1253", "\xE0", {0x3b0}},
        {"WIN1254", "\xF0", {0x11f}},
        {"WIN1255", "\xE0", {0x5d0}},
        {"WIN1256", "\xC7", {0x627}},
        {"WIN1257", "\xE0", {0x105}},
        {"WIN1258", "\xF0", {0x111}},
        {"DOS437", "\xE0", {0x3b1}},
        {"DOS737", "\xE0", {0x3c9}},
        {"DOS775", "\xE0", {0xd3}},
        {"DOS852", "\xE0", {0xd3}},
        {"DOS857", "\xE0", {0xd3}},
        {"DOS858", "\xD5", {0x20ac}},
        {"DOS860", "\xE0", {0x3b1}},
        {"DOS861", "\xE0", {0x3b1}},
        {"DOS862", "\x80", {0x5d0}},
        {"DOS863", "\xE0", {0x3b1}},
        {"DOS864", "\xE1", {0xfed3}},
        {"DOS865", "\xE0", {0x3b1}},
        {"DOS866", "\xE0", {0x440}},
        {"DOS869", "\xE0", {0x3b6}},
        {"ISO8859_3", "\xF8", {0x11d}},
        {"ISO8859_4", "\xE0", {0x101}},
        {"ISO8859_5", "\xE0", {0x440}},
        {"ISO8859_6", "\xE0", {0x640}},
        {"ISO8859_7", "\xE0", {0x3b0}},
        {"ISO8859_8", "\xE1", {0x5d1}},
        {"ISO8859_9", "\xF0", {0x11f}},
        {"ISO8859_13", "\xE0", {0x105}},
        {"KOI8U", "\xA4", {0x454}},
    };
    for (const auto& c : cases) {
        const int charset = findCharsetsCode(c.name);
        bool lossy = false;
        EXPECT_EQ(ToWide(charset, c.bytes), c.units) << c.name;
        EXPECT_EQ(FromWide(charset, c.units, &lossy), c.bytes) << c.name;
        EXPECT_FALSE(lossy) << c.name;
    }
}

// In these, a letter and an accent after it can be one character
TEST(WideCodecTest, LettersBeforeAccents) {
    const struct { const char* name; const char* bytes; Units units; } cases[] = {
        {"WIN1255", "\xE0", {0x5d0}},
        {"WIN1255", "\xE0\xE1", {0x5d0, 0x5d1}},
        {"WIN1255", "\xE0 \xE1", {0x5d0, ' ', 0x5d1}},
        {"WIN1258", "\xF0" "a", {0x111, 'a'}},
        {"WIN1258", "\xE9", {0xe9}},
        {"WIN1258", "\xF0\xFA", {0x111, 0xfa}},
    };
    for (const auto& c : cases) {
        EXPECT_EQ(ToWide(findCharsetsCode(c.name), c.bytes), c.units) << c.name;
        EXPECT_EQ(WideCodec(findCharsetsCode(c.name), OWN_CHARSET).countCharacters(c.bytes, strlen(c.bytes)), c.units.size()) << c.name;
    }
    // Nothing is left for the next text
    EXPECT_EQ(ToWide(findCharsetsCode("WIN1255"), "\xE0"), Units{0x5d0});
    EXPECT_EQ(ToWide(findCharsetsCode("WIN1255"), "\xE1"), Units{0x5d1});
}

#ifdef _WIN32
// Without COLUMNCHARSET=Y, the code page of the system decides, and what doesn't exist is replaced
TEST(WideCodecTest, CodePageOfTheSystem) {
    if (GetACP() != 1252) GTEST_SKIP() << "the code page is " << GetACP();
    for (const char* name : {"WIN1251", "WIN1252", "SJIS_0208", "NONE"}) {
        const WideCodec codec(findCharsetsCode(name));
        WideChar wide[2] = {};
        EXPECT_EQ(codec.toWide("\xC6\xFF", 2, wide), 2u) << name;
        EXPECT_EQ(wide[0], 0xc6) << name;
        EXPECT_EQ(wide[1], 0xff) << name;
        const WideChar text[] = {0xe9, 0x416};
        char bytes[8] = {};
        bool lossy = false;
        EXPECT_EQ(codec.fromWide(text, 2, bytes, sizeof(bytes), &lossy), 2u) << name;
        EXPECT_STREQ(bytes, "\xE9?") << name;
        EXPECT_FALSE(lossy) << name;
    }
}
#endif

TEST(WideCodecTest, CharactersThatDoNotExist) {
    const int charset = findCharsetsCode("WIN1252");
    bool lossy = false;
    EXPECT_EQ(FromWide(charset, {'a', 0x416, 0xe9, 'z'}, &lossy), "a?\xE9z");
    EXPECT_TRUE(lossy);
    lossy = false;
    const std::string pair = FromWide(charset, {'a', 0xd83d, 0xde00, 'z'}, &lossy);
    EXPECT_TRUE(pair == "a?z" || pair == "a??z") << pair;       // one for each half on Windows
    EXPECT_TRUE(lossy);
    lossy = false;
    EXPECT_EQ(FromWide(charset, {'?', 0xe9}, &lossy), "?\xE9");
    EXPECT_FALSE(lossy);
#ifndef __APPLE__       // its iconv writes an A and doesn't say so
    // Something similar isn't the same: a letter with a macron, which looks like an A
    FromWide(charset, {0x100}, &lossy);
    EXPECT_TRUE(lossy);
#endif
    EXPECT_EQ(ToWide(charset, "a\x81z").front(), 'a');
    EXPECT_EQ(ToWide(charset, "a\x81z").back(), 'z');
}

TEST(WideCodecTest, NoRoomInOtherCharacterSets) {
    const int charset = findCharsetsCode("SJIS_0208");
    EXPECT_EQ(FromWide(charset, {0x3042, 0x3042}, nullptr, 3), "\x82\xA0");
    EXPECT_EQ(FromWide(charset, {0x3042, 0x3042}, nullptr, 1), "");
    // Every size, with characters of one and two bytes, and one that does not exist
#ifdef _WIN32
    const Units missing = {0xe9};       // a pair would become two of them there
#else
    const Units missing = {0xd83d, 0xde00};
#endif
    Units text = {0x3042, 'a'};
    text.insert(text.end(), missing.begin(), missing.end());
    text.insert(text.end(), {0x3042, 'b', 0x3042});
    const std::string all = "\x82\xA0" "a?\x82\xA0" "b\x82\xA0";
    const size_t ends[] = {0, 0, 2, 3, 4, 4, 6, 7, 7, 9, 9};
    for (size_t size = 0; size < 11; ++size) {
        SCOPED_TRACE(size);
        bool lossy = false;
        EXPECT_EQ(FromWide(charset, text, &lossy, size), all.substr(0, ends[size]));
        EXPECT_EQ(lossy, size >= 4);
    }
}

TEST(WideCodecTest, ManyThreads) {
    std::vector<std::thread> threads;
    std::vector<int> wrong(8);
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([t, &wrong] {
            const WideCodec codec(findCharsetsCode(t % 2 ? "WIN1251" : "WIN1252"), OWN_CHARSET);
            const char bytes[] = "\xC6\xFF";
            for (int i = 0; i < 2000; ++i) {
                WideChar wide[2];
                char back[8];
                const size_t length = codec.toWide(bytes, 2, wide);
                if (length != 2 || wide[0] != (t % 2 ? 0x416 : 0xc6) || codec.fromWide(wide, 2, back, 8) != 2 ||
                    back[0] != bytes[0] || back[1] != bytes[1]) ++wrong[t];
            }
        });
    }
    for (auto& thread : threads) thread.join();
    for (int count : wrong) EXPECT_EQ(count, 0);
}

// The numbers are those of RDB$CHARACTER_SETS
TEST(CharacterSetTest, Names) {
    const struct { const char* name; int code, size; } cases[] = {
        {"NONE", 0, 1}, {"UTF8", 4, 4}, {"UNICODE_FSS", 3, 3}, {"SJIS_0208", 5, 2}, {"EUCJ_0208", 6, 2},
        {"ISO8859_1", 21, 1}, {"ISO8859_13", 40, 1}, {"GB_2312", 57, 2}, {"WIN1257", 60, 1},
        {"KOI8R", 63, 1}, {"KOI8U", 64, 1}, {"WIN1258", 65, 1}, {"TIS620", 66, 1}, {"GBK", 67, 2},
        {"CP943C", 68, 2}, {"GB18030", 69, 4}, {"utf8", 4, 4},
    };
    for (const auto& c : cases) {
        EXPECT_EQ(findCharsetsCode(c.name), c.code) << c.name;
        EXPECT_EQ(getCharsetSize(c.code), c.size) << c.name;
    }
    EXPECT_EQ(findCharsetsCode("UTF8X"), 0);
    EXPECT_EQ(getCharsetSize(70), 1);
}
