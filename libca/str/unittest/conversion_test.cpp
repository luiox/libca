#include <gtest/gtest.h>

#include <cstring>
#include <stdexcept>

#include <libca/str/utf8_util.hpp>
#include <libca/str/conversion.hpp>

namespace ca::str {

// ============================================================================
// Utf8String ↔ CString
// ============================================================================

TEST(ConversionTest, Utf8ToCString) {
    Utf8String u8("Hello 世界");
    auto       cs = to_cstring(u8.ref());
    EXPECT_EQ(cs.length(), u8.byte_length());
    EXPECT_STREQ(cs.c_str(), "Hello 世界");
}

TEST(ConversionTest, CStringToUtf8) {
    CString cs("ABC");
    auto    u8 = to_utf8_string(cs.ref());
    EXPECT_EQ(u8.length(), 3);
    EXPECT_EQ(u8.byte_length(), 3);
    EXPECT_EQ(u8.code_point_at(0), 'A');
}

TEST(ConversionTest, Utf8CStringRoundtrip) {
    Utf8String orig("Hello 世界 🌍");
    auto       cs   = to_cstring(orig.ref());
    auto       back = to_utf8_string(cs.ref());
    EXPECT_EQ(orig, back);
}

// ============================================================================
// Utf8String ↔ WString
// ============================================================================

TEST(ConversionTest, Utf8ToWString) {
    Utf8String u8("Hello");
    auto       ws = to_wstring(u8.ref());
    EXPECT_EQ(ws.length(), 5);
}

TEST(ConversionTest, WStringToUtf8) {
    WString ws(L"ABC");
    auto    u8 = to_utf8_string(ws.ref());
    EXPECT_EQ(u8.length(), 3);
    EXPECT_EQ(u8.code_point_at(0), 'A');
}

TEST(ConversionTest, Utf8WStringRoundtrip) {
    Utf8String orig("Hello World");
    auto       ws   = to_wstring(orig.ref());
    auto       back = to_utf8_string(ws.ref());
    EXPECT_EQ(orig, back);
}

TEST(ConversionTest, Utf8WStringUnicodeRoundtrip) {
    Utf8String orig("你好世界 😀");
    auto       ws   = to_wstring(orig.ref());
    auto       back = to_utf8_string(ws.ref());
    EXPECT_EQ(orig, back);
}

// ============================================================================
// CString ↔ WString
// ============================================================================

TEST(ConversionTest, CStringToWString) {
    CString cs("ABC");
    auto    ws = to_wstring(cs.ref());
    EXPECT_EQ(ws.length(), 3);
}

TEST(ConversionTest, WStringToCString) {
    WString ws(L"Hello");
    auto    cs = to_cstring(ws.ref());
    EXPECT_EQ(cs.length(), 5);
    EXPECT_STREQ(cs.c_str(), "Hello");
}

TEST(ConversionTest, CStringWStringRoundtrip) {
    CString orig("Hello World");
    auto    ws   = to_wstring(orig.ref());
    auto    back = to_cstring(ws.ref());
    EXPECT_TRUE(orig == back);
}

// ============================================================================
// UTF-8 ↔ raw UTF-16 工具
// ============================================================================

TEST(ConversionTest, Utf8ToUtf16Length) {
    // "AB" → 2 u16
    const u8 ascii[] = {0x41, 0x42};
    EXPECT_EQ(utf8_to_utf16_length(ascii, 2), 2);

    // '😀' (4字节) → 2 u16 (代理对)
    const u8 emoji[] = {0xF0, 0x9F, 0x98, 0x80};
    EXPECT_EQ(utf8_to_utf16_length(emoji, 4), 2);

    // "A😀" → 1 + 2 = 3 u16
    const u8 mix[] = {0x41, 0xF0, 0x9F, 0x98, 0x80};
    EXPECT_EQ(utf8_to_utf16_length(mix, 5), 3);
}

TEST(ConversionTest, Utf8ToUtf16) {
    const u8 input[]   = {0x41, 0xF0, 0x9F, 0x98, 0x80};   // "A😀"
    u16      output[4] = {};
    auto     n         = utf8_to_utf16(input, 5, output);
    EXPECT_EQ(n, 3);
    EXPECT_EQ(output[0], 0x41);
    EXPECT_EQ(output[1], 0xD83D);   // 😀 高位代理
    EXPECT_EQ(output[2], 0xDE00);   // 😀 低位代理
}

TEST(ConversionTest, Utf16ToUtf8Length) {
    // "AB" → 2 bytes
    const u16 ascii[] = {0x41, 0x42};
    EXPECT_EQ(utf16_to_utf8_length(ascii, 2), 2);

    // 代理对 → 4 bytes
    const u16 surrogates[] = {0xD83D, 0xDE00};
    EXPECT_EQ(utf16_to_utf8_length(surrogates, 2), 4);
}

TEST(ConversionTest, Utf16ToUtf8) {
    const u16 input[]   = {0x41, 0xD83D, 0xDE00};   // "A😀"
    u8        output[8] = {};
    auto      n         = utf16_to_utf8(input, 3, output);
    EXPECT_EQ(n, 5);
    EXPECT_EQ(output[0], 0x41);
    // bytes 1-4 should be 😀
    EXPECT_EQ(output[1], 0xF0);
    EXPECT_EQ(output[2], 0x9F);
    EXPECT_EQ(output[3], 0x98);
    EXPECT_EQ(output[4], 0x80);
}

TEST(ConversionTest, Utf16Utf8Roundtrip) {
    const u8 orig[] = {0x41, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    // UTF-8 → UTF-16
    u16  utf16[8] = {};
    auto n16      = utf8_to_utf16(orig, 8, utf16);
    EXPECT_GT(n16, 0);
    // UTF-16 → UTF-8
    u8   utf8[12] = {};
    auto n8       = utf16_to_utf8(utf16, n16, utf8);
    EXPECT_EQ(n8, 8);
    EXPECT_TRUE(std::memcmp(orig, utf8, 8) == 0);
}

TEST(ConversionTest, Utf16ToUtf8RejectsDanglingLeadSurrogate) {
    // 末尾孤立高代理：此前会越界读 utf16[i+1]，现应安全返回 0。
    const u16 dangling[] = {0x0041, 0xD83D};   // 'A' + 孤立高代理
    EXPECT_EQ(utf16_to_utf8_length(dangling, 2), 0u);
    u8 out[8] = {};
    EXPECT_EQ(utf16_to_utf8(dangling, 2, out), 0u);
}

TEST(ConversionTest, Utf16ToUtf8RejectsLeadWithoutTrail) {
    // 高代理后接非 trail 码元。
    const u16 bad[] = {0xD83D, 0x0041};
    EXPECT_EQ(utf16_to_utf8_length(bad, 2), 0u);
    u8 out[8] = {};
    EXPECT_EQ(utf16_to_utf8(bad, 2, out), 0u);
}

// ============================================================================
// UTF-8 ↔ UTF-32
// ============================================================================

TEST(ConversionTest, Utf8ToUtf32BasicAndAstral) {
    // 'A' + 中(U+4E2D) + 😀(U+1F600)
    const u8 input[] = {0x41, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    EXPECT_EQ(utf8_to_utf32_length(input, 8), 3u);
    u32  out[3] = {};
    auto n      = utf8_to_utf32(input, 8, out);
    ASSERT_EQ(n, 3u);
    EXPECT_EQ(out[0], 0x41u);
    EXPECT_EQ(out[1], 0x4E2Du);
    EXPECT_EQ(out[2], 0x1F600u);
}

TEST(ConversionTest, Utf32ToUtf8Roundtrip) {
    const u32 cps[] = {0x41, 0x4E2D, 0x1F600};
    auto      len   = utf32_to_utf8_length(cps, 3);
    ASSERT_EQ(len, 8u);
    u8   out[8] = {};
    auto n      = utf32_to_utf8(cps, 3, out);
    ASSERT_EQ(n, 8u);
    const u8 expect[] = {0x41, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    EXPECT_TRUE(std::memcmp(out, expect, 8) == 0);
}

TEST(ConversionTest, Utf32RejectsSurrogateAndOutOfRange) {
    u32 sur[] = {0xD800};
    EXPECT_EQ(utf32_to_utf8_length(sur, 1), 0u);
    u32 big[] = {0x110000};
    EXPECT_EQ(utf32_to_utf8_length(big, 1), 0u);
    u8 buf[4] = {};
    EXPECT_EQ(utf32_to_utf8(sur, 1, buf), 0u);
}

TEST(ConversionTest, Utf8ToUtf32RejectsInvalid) {
    const u8 bad[] = {0x80};   // 独立续字节，非法首字节
    EXPECT_EQ(utf8_to_utf32_length(bad, 1), 0u);
}

// ============================================================================
// Latin-1 ↔ UTF-8
// ============================================================================

TEST(ConversionTest, Latin1ToUtf8) {
    // 'A'(0x41) + é(0xE9, U+00E9) + ÿ(0xFF, U+00FF)
    const u8 latin1[] = {0x41, 0xE9, 0xFF};
    EXPECT_EQ(latin1_to_utf8_length(latin1, 3), 5u);   // 1 + 2 + 2
    u8   out[5] = {};
    auto n      = latin1_to_utf8(latin1, 3, out);
    ASSERT_EQ(n, 5u);
    const u8 expect[] = {0x41, 0xC3, 0xA9, 0xC3, 0xBF};
    EXPECT_TRUE(std::memcmp(out, expect, 5) == 0);
}

TEST(ConversionTest, Utf8ToLatin1Roundtrip) {
    const u8 utf8[] = {0x41, 0xC3, 0xA9, 0xC3, 0xBF};
    auto     len    = utf8_to_latin1_length(utf8, 5);
    ASSERT_EQ(len, 3u);
    u8   out[3] = {};
    auto n      = utf8_to_latin1(utf8, 5, out);
    ASSERT_EQ(n, 3u);
    const u8 expect[] = {0x41, 0xE9, 0xFF};
    EXPECT_TRUE(std::memcmp(out, expect, 3) == 0);
}

TEST(ConversionTest, Utf8ToLatin1RejectsUnrepresentable) {
    // 中(U+4E2D) 超出 Latin-1 范围
    const u8 utf8[] = {0xE4, 0xB8, 0xAD};
    EXPECT_EQ(utf8_to_latin1_length(utf8, 3), UTF8_TO_LATIN1_INVALID);
    u8 out[3] = {};
    EXPECT_EQ(utf8_to_latin1(utf8, 3, out), UTF8_TO_LATIN1_INVALID);
}

TEST(ConversionTest, Latin1EmptyInputs) {
    EXPECT_EQ(latin1_to_utf8_length(nullptr, 0), 0u);
    EXPECT_EQ(utf8_to_latin1_length(nullptr, 0), 0u);
}

// ============================================================================
// 空字符串转换
// ============================================================================

TEST(ConversionTest, EmptyUtf8ToCString) {
    Utf8String empty;
    auto       cs = to_cstring(empty.ref());
    EXPECT_TRUE(cs.is_empty());
}

TEST(ConversionTest, EmptyCStringToUtf8) {
    CString cs("");
    auto    u8 = to_utf8_string(cs.ref());
    EXPECT_TRUE(u8.is_empty());
}

TEST(ConversionTest, EmptyWStringToUtf8) {
    WString ws(L"");
    auto    u8 = to_utf8_string(ws.ref());
    EXPECT_TRUE(u8.is_empty());
}

// ============================================================================
// 非法续字节
// ============================================================================

// 合法首字节 + 非法续字节（0xE4 'z' 0xAD）此前被 utf8_decode_code_point 误解码为
// U+4EAD：utf8_code_point_bytes 只看首字节、decode 不校验续位，转换函数曾把非法
// 输入当合法处理（违反length 系列返回 0 / to_wstring 抛异常契约）。
TEST(ConversionTest, InvalidContinuationBytesRejected) {
    const u8 bad[]    = {0xE4, 'z', 0xAD};   // 3 字节前导 + 两个非 10xxxxxx 续字节
    u16      out16[4] = {};
    u32      out32[4] = {};

    EXPECT_EQ(utf8_to_utf16_length(bad, 3), 0u);
    EXPECT_EQ(utf8_to_utf16(bad, 3, out16), 0u);
    EXPECT_EQ(utf8_to_utf32_length(bad, 3), 0u);
    EXPECT_EQ(utf8_to_utf32(bad, 3, out32), 0u);
    EXPECT_EQ(utf8_to_latin1_length(bad, 3), UTF8_TO_LATIN1_INVALID);
    u8 latin1_out[4] = {};
    EXPECT_EQ(utf8_to_latin1(bad, 3, latin1_out), UTF8_TO_LATIN1_INVALID);

    auto unchecked = Utf8String::from_data_unchecked(bad, 3);
    EXPECT_THROW(to_wstring(unchecked.ref()), std::runtime_error);

    // 对照：合法序列不受影响
    const u8 good[] = {0xE4, 0xB8, 0xAD};   // U+4E2D "中"
    EXPECT_EQ(utf8_to_utf16_length(good, 3), 1u);
    EXPECT_EQ(utf8_to_utf32_length(good, 3), 1u);
}

// ============================================================================
// UTF-8 / US-ASCII / Latin-1 ↔ UTF-16（拥有型）
// ============================================================================

TEST(ConversionTest, OwnedUtf8ToUtf16Roundtrip) {
    const std::string utf8 = "A\xF0\x9F\x98\x80";   // "A😀"
    auto              to16 = utf8_to_utf16(utf8);
    ASSERT_TRUE(to16.is_ok()) << to16.unwrap_err().to_string();
    const std::u16string expected{0x0041, 0xD83D, 0xDE00};
    EXPECT_TRUE(to16.unwrap() == expected);

    auto back = utf16_to_utf8(expected);
    ASSERT_TRUE(back.is_ok()) << back.unwrap_err().to_string();
    EXPECT_EQ(back.unwrap(), utf8);
}

TEST(ConversionTest, OwnedUtf8ToUtf16EmptyIsOkNotError) {
    auto to16 = utf8_to_utf16("");
    ASSERT_TRUE(to16.is_ok());
    EXPECT_TRUE(to16.unwrap().empty());

    auto to8 = utf16_to_utf8(std::u16string_view{});
    ASSERT_TRUE(to8.is_ok());
    EXPECT_TRUE(to8.unwrap().empty());
}

TEST(ConversionTest, OwnedUtf8ToUtf16RejectsInvalid) {
    const std::string bad("\xFF", 1);
    auto              res = utf8_to_utf16(bad);
    ASSERT_TRUE(res.is_err());
    EXPECT_EQ(res.unwrap_err().code(), core::StatusCode::INVALID_ARGUMENT);
}

TEST(ConversionTest, OwnedUtf16ToUtf8RejectsLoneSurrogate) {
    const std::u16string lone{0xD83D};
    auto                 res = utf16_to_utf8(lone);
    ASSERT_TRUE(res.is_err());
    EXPECT_EQ(res.unwrap_err().code(), core::StatusCode::INVALID_ARGUMENT);
}

TEST(ConversionTest, OwnedAsciiRoundtrip) {
    auto to16 = ascii_to_utf16("ABC");
    ASSERT_TRUE(to16.is_ok()) << to16.unwrap_err().to_string();
    const std::u16string expected{0x0041, 0x0042, 0x0043};
    EXPECT_TRUE(to16.unwrap() == expected);

    auto back = utf16_to_ascii(expected);
    ASSERT_TRUE(back.is_ok()) << back.unwrap_err().to_string();
    EXPECT_EQ(back.unwrap(), "ABC");
}

TEST(ConversionTest, OwnedAsciiRejectsHighByte) {
    const std::string high("\x80", 1);
    auto              to16 = ascii_to_utf16(high);
    ASSERT_TRUE(to16.is_err());
    EXPECT_EQ(to16.unwrap_err().code(), core::StatusCode::INVALID_ARGUMENT);

    const std::u16string codepoint{0x4E2D};
    auto                 to8 = utf16_to_ascii(codepoint);
    ASSERT_TRUE(to8.is_err());
    EXPECT_EQ(to8.unwrap_err().code(), core::StatusCode::INVALID_ARGUMENT);
}

TEST(ConversionTest, OwnedLatin1Roundtrip) {
    const std::string latin1("\x00\x7F\x80\xFF", 4);
    auto              to16 = latin1_to_utf16(latin1);
    ASSERT_TRUE(to16.is_ok());
    const std::u16string expected{0x0000, 0x007F, 0x0080, 0x00FF};
    EXPECT_TRUE(to16.unwrap() == expected);

    auto back = utf16_to_latin1(expected);
    ASSERT_TRUE(back.is_ok());
    EXPECT_EQ(back.unwrap(), latin1);
}

TEST(ConversionTest, OwnedUtf16ToLatin1RejectsAboveU00FF) {
    const std::u16string codepoint{0x0100};
    auto                 res = utf16_to_latin1(codepoint);
    ASSERT_TRUE(res.is_err());
    EXPECT_EQ(res.unwrap_err().code(), core::StatusCode::INVALID_ARGUMENT);
}

// ascii_is_valid 是 charset 门面（ascii_to_utf8/utf8_to_ascii）与
// conversion 入口（ascii_to_utf16）共享的谓词：语义必须与两侧一致。
TEST(ConversionTest, AsciiIsValidSharedPredicate) {
    EXPECT_TRUE(ascii_is_valid(nullptr, 0));
    EXPECT_TRUE(ascii_is_valid(reinterpret_cast<const ca::u8*>("ABC\x7F"), 4));
    EXPECT_FALSE(ascii_is_valid(reinterpret_cast<const ca::u8*>("AB\x80"), 3));
    EXPECT_FALSE(ascii_is_valid(reinterpret_cast<const ca::u8*>("\xFF"), 1));
}

}   // namespace ca::str
