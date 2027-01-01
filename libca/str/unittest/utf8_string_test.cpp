#include <gtest/gtest.h>
#include "libca/str/utf8_string.hpp"
#include "libca/str/utf8_util.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <cstring>

// ============================================================================
// 分配计数探针（clone 单分配回归门）：替换全局 new/delete 做 delta 计数。
// 只计数不断言（断言只在 CloneSingleAllocation 系列），对其它测试零影响。
// 计数器为零初始化常量初始化，早于任何动态初始化的分配也安全计入，
// 测试一律取快照差值，不依赖绝对值。
// ============================================================================

namespace {

std::atomic<unsigned long long> g_probe_alloc_count{0};
std::atomic<unsigned long long> g_probe_alloc_bytes{0};

}   // namespace

void* operator new(std::size_t size) {
    if (void* p = std::malloc(size ? size : 1)) {
        g_probe_alloc_count.fetch_add(1, std::memory_order_relaxed);
        g_probe_alloc_bytes.fetch_add(size, std::memory_order_relaxed);
        return p;
    }
    throw std::bad_alloc{};
}

void* operator new[](std::size_t size) {
    if (void* p = std::malloc(size ? size : 1)) {
        g_probe_alloc_count.fetch_add(1, std::memory_order_relaxed);
        g_probe_alloc_bytes.fetch_add(size, std::memory_order_relaxed);
        return p;
    }
    throw std::bad_alloc{};
}

void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

namespace ca::str {

// ============================================================================
// 工具函数测试
// ============================================================================

TEST(Utf8UtilTest, CodePointBytes_Ascii) {
    EXPECT_EQ(utf8_code_point_bytes(0x00), 1);
    EXPECT_EQ(utf8_code_point_bytes(0x41), 1);   // 'A'
    EXPECT_EQ(utf8_code_point_bytes(0x7F), 1);
}

TEST(Utf8UtilTest, CodePointBytes_MultiByte) {
    EXPECT_EQ(utf8_code_point_bytes(0xC0), 2);
    EXPECT_EQ(utf8_code_point_bytes(0xDF), 2);
    EXPECT_EQ(utf8_code_point_bytes(0xE0), 3);
    EXPECT_EQ(utf8_code_point_bytes(0xEF), 3);
    EXPECT_EQ(utf8_code_point_bytes(0xF0), 4);
    EXPECT_EQ(utf8_code_point_bytes(0xF7), 4);
}

TEST(Utf8UtilTest, CodePointBytes_Invalid) {
    EXPECT_EQ(utf8_code_point_bytes(0xF8), 0);   // 11111xxx 非法
    EXPECT_EQ(utf8_code_point_bytes(0xFC), 0);
    EXPECT_EQ(utf8_code_point_bytes(0xFE), 0);
    EXPECT_EQ(utf8_code_point_bytes(0xFF), 0);
}

TEST(Utf8UtilTest, DecodeCodePoint) {
    // ASCII: 'A' = U+0041
    u8 ascii[] = {0x41};
    EXPECT_EQ(utf8_decode_code_point(ascii), 0x41);

    // 2 字节: U+00A9 (©)
    u8 two[] = {0xC2, 0xA9};
    EXPECT_EQ(utf8_decode_code_point(two), 0xA9);

    // 3 字节: U+4E2D (中)
    u8 three[] = {0xE4, 0xB8, 0xAD};
    EXPECT_EQ(utf8_decode_code_point(three), 0x4E2D);

    // 4 字节: U+1F600 (😀)
    u8 four[] = {0xF0, 0x9F, 0x98, 0x80};
    EXPECT_EQ(utf8_decode_code_point(four), 0x1F600);
}

TEST(Utf8UtilTest, EncodeCodePoint_Ascii) {
    u8   buf[4] = {};
    auto len    = utf8_encode_code_point(0x41, buf);
    EXPECT_EQ(len, 1);
    EXPECT_EQ(buf[0], 0x41);
}

TEST(Utf8UtilTest, EncodeCodePoint_MultiByte) {
    u8 buf[4] = {};

    // U+00A9 → 0xC2 0xA9
    auto len = utf8_encode_code_point(0xA9, buf);
    EXPECT_EQ(len, 2);
    EXPECT_EQ(buf[0], 0xC2);
    EXPECT_EQ(buf[1], 0xA9);

    // U+4E2D → 0xE4 0xB8 0xAD
    len = utf8_encode_code_point(0x4E2D, buf);
    EXPECT_EQ(len, 3);
    EXPECT_EQ(buf[0], 0xE4);
    EXPECT_EQ(buf[1], 0xB8);
    EXPECT_EQ(buf[2], 0xAD);

    // U+1F600 → 0xF0 0x9F 0x98 0x80
    len = utf8_encode_code_point(0x1F600, buf);
    EXPECT_EQ(len, 4);
    EXPECT_EQ(buf[0], 0xF0);
    EXPECT_EQ(buf[1], 0x9F);
    EXPECT_EQ(buf[2], 0x98);
    EXPECT_EQ(buf[3], 0x80);
}

TEST(Utf8UtilTest, EncodeCodePoint_Invalid) {
    u8 buf[4] = {};

    // 代理项非法
    EXPECT_EQ(utf8_encode_code_point(0xD800, buf), 0);
    EXPECT_EQ(utf8_encode_code_point(0xDFFF, buf), 0);

    // 超出范围
    EXPECT_EQ(utf8_encode_code_point(0x110000, buf), 0);
}

TEST(Utf8UtilTest, CountCodePoints) {
    // "A中😀" = 0x41 + 3 + 4 = 8 bytes, 3 code points
    u8    utf8[]      = {0x41, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    usize invalid_pos = 999;
    EXPECT_EQ(utf8_count_code_points(utf8, 8, &invalid_pos), 3);
    EXPECT_EQ(invalid_pos, 999);   // 未修改
}

TEST(Utf8UtilTest, CountCodePoints_Invalid) {
    // 非法续字节
    u8    bad[]       = {0xE4, 0x00, 0xAD};
    usize invalid_pos = 999;
    EXPECT_EQ(utf8_count_code_points(bad, 3, &invalid_pos), 0);
    EXPECT_EQ(invalid_pos, 1);   // 第二个字节非法
}

TEST(Utf8UtilTest, IsValid) {
    u8 valid[] = {0x41, 0xE4, 0xB8, 0xAD};
    EXPECT_TRUE(utf8_is_valid(valid, 4));

    u8 invalid[] = {0xE4, 0x00, 0xAD};
    EXPECT_FALSE(utf8_is_valid(invalid, 3));
}

TEST(Utf8UtilTest, IsValid_RejectsOverlong) {
    // C0 80（overlong NUL）与 E0 80 80（overlong U+0000）：形状合法但码点值非法。
    u8 overlong2[] = {0xC0, 0x80};
    EXPECT_FALSE(utf8_is_valid(overlong2, 2));
    EXPECT_EQ(utf8_count_code_points(overlong2, 2, nullptr), 0);

    u8 overlong3[] = {0xE0, 0x80, 0x80};
    EXPECT_FALSE(utf8_is_valid(overlong3, 3));
}

TEST(Utf8UtilTest, IsValid_RejectsSurrogates) {
    // ED A0 80 = UTF-16 代理项 U+D800 的 UTF-8 表达，标准要求拒绝。
    u8 surrogate[] = {0xED, 0xA0, 0x80};
    EXPECT_FALSE(utf8_is_valid(surrogate, 3));
    EXPECT_EQ(utf8_count_code_points(surrogate, 3, nullptr), 0);
}

TEST(Utf8UtilTest, IsValid_RejectsBeyondU10FFFF) {
    // F4 90 80 80 = U+110000，超出 Unicode 上限。
    u8 beyond[] = {0xF4, 0x90, 0x80, 0x80};
    EXPECT_FALSE(utf8_is_valid(beyond, 4));
    // U+10FFFF 本身合法（F4 8F BF BF）。
    u8 max_cp[] = {0xF4, 0x8F, 0xBF, 0xBF};
    EXPECT_TRUE(utf8_is_valid(max_cp, 4));
    EXPECT_EQ(utf8_count_code_points(max_cp, 4, nullptr), 1);
}

TEST(Utf8UtilTest, IteratorTerminatesOnTruncatedTail) {
    // 回归：from_data 不校验输入，截断的尾序列（0xC3 声称 2 字节但只剩 1）
    // 会让迭代器步进越过 end；钳制后 range-for 必须有界终止。
    u8            data[] = {0x41, 0xC3};
    Utf8StringRef ref(data, 2, 2);
    usize         count = 0;
    for (u32 cp [[maybe_unused]] : ref) {
        ++count;
        ASSERT_LT(count, 16u) << "iterator failed to terminate";
    }
    EXPECT_EQ(count, 2u);
}

// ============================================================================
// Utf8StringRef 测试
// ============================================================================

TEST(Utf8StringRefTest, DefaultConstructor) {
    Utf8StringRef ref;
    EXPECT_TRUE(ref.is_empty());
    EXPECT_EQ(ref.length(), 0);
    EXPECT_EQ(ref.byte_length(), 0);
    EXPECT_EQ(ref.data(), nullptr);
}

TEST(Utf8StringRefTest, ConstructFromData) {
    u8            data[] = {0x41, 0x42, 0x43};
    Utf8StringRef ref(data, 3, 3);
    EXPECT_EQ(ref.length(), 3);
    EXPECT_EQ(ref.byte_length(), 3);
    EXPECT_FALSE(ref.is_empty());
    EXPECT_EQ(ref.data(), data);
}

TEST(Utf8StringRefTest, ByteAt) {
    u8            data[] = {0x41, 0xE4, 0xB8, 0xAD};
    Utf8StringRef ref(data, 4, 2);
    EXPECT_EQ(ref.byte_at(0), 0x41);
    EXPECT_EQ(ref.byte_at(1), 0xE4);
}

TEST(Utf8StringRefTest, CodePointAt) {
    // "A中" = 0x41 (1B) + 0xE4 0xB8 0xAD (3B)
    u8            data[] = {0x41, 0xE4, 0xB8, 0xAD};
    Utf8StringRef ref(data, 4, 2);
    EXPECT_EQ(ref.code_point_at(0), 0x41);     // 'A'
    EXPECT_EQ(ref.code_point_at(1), 0x4E2D);   // '中'
}

TEST(Utf8StringRefTest, SliceByBytes) {
    // "AB中" = 0x41 0x42 0xE4 0xB8 0xAD
    u8            data[] = {0x41, 0x42, 0xE4, 0xB8, 0xAD};
    Utf8StringRef ref(data, 5, 3);

    // 取字节 [0..2) → "AB"
    auto s1 = ref.slice(0, 2);
    EXPECT_EQ(s1.byte_length(), 2);
    EXPECT_EQ(s1.length(), 2);
    EXPECT_EQ(s1.byte_at(0), 0x41);
    EXPECT_EQ(s1.byte_at(1), 0x42);

    // 取字节 [2..5) → "中"
    auto s2 = ref.slice(2, 5);
    EXPECT_EQ(s2.byte_length(), 3);
    EXPECT_EQ(s2.length(), 1);
    EXPECT_EQ(s2.code_point_at(0), 0x4E2D);
}

TEST(Utf8StringRefTest, SliceByCp) {
    u8            data[] = {0x41, 0x42, 0xE4, 0xB8, 0xAD};   // "AB中"
    Utf8StringRef ref(data, 5, 3);

    // 取第 1~2 码点 → "B中"
    auto s = ref.slice_by_cp(1, 2);
    EXPECT_EQ(s.byte_length(), 4);
    EXPECT_EQ(s.length(), 2);
    EXPECT_EQ(s.code_point_at(0), 0x42);
    EXPECT_EQ(s.code_point_at(1), 0x4E2D);
}

TEST(Utf8StringRefTest, Compare) {
    u8 abc[] = {0x41, 0x42, 0x43};   // "ABC"
    u8 abd[] = {0x41, 0x42, 0x44};   // "ABD"

    Utf8StringRef r1(abc, 3, 3);
    Utf8StringRef r2(abd, 3, 3);

    EXPECT_LT(r1.compare(r2), 0);
    EXPECT_GT(r2.compare(r1), 0);
    EXPECT_EQ(r1.compare(r1), 0);
}

TEST(Utf8StringRefTest, OrderingOperators) {
    auto abc    = Utf8StringRef::from_cstr("ABC");
    auto abd    = Utf8StringRef::from_cstr("ABD");
    auto longer = Utf8StringRef::from_cstr("ABCD");

    EXPECT_TRUE(abc < abd);
    EXPECT_TRUE(abd > abc);
    EXPECT_TRUE(abc <= abd);
    EXPECT_TRUE(abc <= abc);
    EXPECT_TRUE(abd >= abc);
    EXPECT_TRUE(abc < longer);

    EXPECT_TRUE(abc < "ABD");
    EXPECT_TRUE(abc <= "ABC");
    EXPECT_TRUE(abd > "ABC");
    EXPECT_TRUE(abd >= "ABD");
    EXPECT_TRUE("ABC" < abd);
    EXPECT_TRUE("ABD" > abc);
    EXPECT_TRUE("ABC" <= abc);
    EXPECT_TRUE("ABD" >= abd);

    std::vector<Utf8StringRef> items{abd, longer, abc};
    std::sort(items.begin(), items.end());
    EXPECT_TRUE(items[0] == "ABC");
    EXPECT_TRUE(items[1] == "ABCD");
    EXPECT_TRUE(items[2] == "ABD");

    std::map<Utf8StringRef, int> map;
    map[abd] = 2;
    map[abc] = 1;
    EXPECT_EQ(map.begin()->second, 1);
}

TEST(Utf8StringRefTest, Equals) {
    u8 a[] = {0x41, 0x42};
    u8 b[] = {0x41, 0x42};
    u8 c[] = {0x41, 0x43};

    Utf8StringRef r1(a, 2, 2);
    Utf8StringRef r2(b, 2, 2);
    Utf8StringRef r3(c, 2, 2);

    EXPECT_TRUE(r1.equals(r2));
    EXPECT_FALSE(r1.equals(r3));
    EXPECT_TRUE(r1 == r2);
    EXPECT_TRUE(r1 != r3);
}

TEST(Utf8StringRefTest, CompareWithCStrWithoutOwningString) {
    auto ref = Utf8StringRef::from_cstr("你好");
    EXPECT_EQ(ref.compare("你好"), 0);
    EXPECT_LT(ref.compare("你好啊"), 0);
    EXPECT_GT(ref.compare("你"), 0);
}

TEST(Utf8StringRefTest, EqualityWithCStrWithoutOwningString) {
    auto ref = Utf8StringRef::from_cstr("你好");
    EXPECT_TRUE(ref.equals("你好"));
    EXPECT_TRUE(ref == "你好");
    EXPECT_TRUE("你好" == ref);
    EXPECT_FALSE(ref == "你好啊");
    EXPECT_TRUE(ref != "你好啊");
    EXPECT_TRUE("你好啊" != ref);

    Utf8StringRef empty;
    EXPECT_TRUE(empty == nullptr);
    EXPECT_TRUE(nullptr == empty);
    EXPECT_FALSE(ref == nullptr);
}


// ============================================================================
// Utf8String 测试
// ============================================================================

TEST(Utf8StringTest, DefaultConstructor) {
    Utf8String s;
    EXPECT_TRUE(s.is_empty());
    EXPECT_EQ(s.length(), 0);
    EXPECT_EQ(s.byte_length(), 0);
    EXPECT_NE(s.data(), nullptr);   // 内部有 '\0'
    EXPECT_EQ(s.c_str()[0], '\0');
}

TEST(Utf8StringTest, ConstructFromBytes) {
    u8         hello[] = {0xE4, 0xBD, 0xA0, 0xE5, 0xA5, 0xBD};   // "你好"
    Utf8String s(hello, 6);
    EXPECT_EQ(s.length(), 2);
    EXPECT_EQ(s.byte_length(), 6);
    EXPECT_FALSE(s.is_empty());
}

TEST(Utf8StringTest, ConstructFromCStr) {
    Utf8String s("你好");
    EXPECT_EQ(s.length(), 2);
    EXPECT_EQ(s.byte_length(), 6);
    EXPECT_STREQ(s.c_str(), "你好");
}

TEST(Utf8StringTest, ConstructFromCStr_Null) {
    Utf8String s(static_cast<const char*>(nullptr));
    EXPECT_TRUE(s.is_empty());
}

TEST(Utf8StringTest, Clone) {
    Utf8String s1("Hello");
    Utf8String s2 = s1.clone();
    EXPECT_EQ(s2.length(), 5);
    EXPECT_EQ(s2.byte_length(), 5);
    EXPECT_STREQ(s2.c_str(), "Hello");
    // 不同缓冲区
    EXPECT_NE(s1.data(), s2.data());
}

TEST(Utf8StringTest, MoveConstructor) {
    Utf8String s1("ABC");
    auto*      original_data = s1.data();
    Utf8String s2(std::move(s1));
    EXPECT_EQ(s2.length(), 3);
    EXPECT_EQ(s2.data(), original_data);
    EXPECT_TRUE(s1.is_empty());   // 源被清空
}

TEST(Utf8StringTest, CloneAssignment) {
    Utf8String s1("Hello");
    Utf8String s2 = s1.clone();
    EXPECT_STREQ(s2.c_str(), "Hello");
    EXPECT_NE(s1.data(), s2.data());
}

TEST(Utf8StringTest, MoveAssignment) {
    Utf8String s1("Hello");
    Utf8String s2;
    auto*      original_data = s1.data();
    s2                       = std::move(s1);
    EXPECT_EQ(s2.data(), original_data);
    EXPECT_TRUE(s1.is_empty());
}

// moved-from 对象 data_ 为 nullptr，转 string_view 须回落空视图而非 UB。
TEST(Utf8StringTest, MovedFromConvertsToEmptyStringView) {
    Utf8String       s1("ABC");
    Utf8String       s2(std::move(s1));
    std::string_view view = static_cast<std::string_view>(s1);
    EXPECT_TRUE(view.empty());
    EXPECT_EQ(view.data(), nullptr);

    Utf8String s3;
    Utf8String s4("xyz");
    s4                     = std::move(s3);   // s3 成为 moved-from
    std::string_view view2 = static_cast<std::string_view>(s3);
    EXPECT_TRUE(view2.empty());
    EXPECT_EQ(view2.data(), nullptr);
}

TEST(Utf8StringTest, MoveSelfAssignment) {
    Utf8String s("Test");
    s = std::move(s);
    EXPECT_STREQ(s.c_str(), "Test");
}

TEST(Utf8StringTest, FromCodePoint) {
    auto s = Utf8String::from_code_point(0x4E2D);   // '中'
    EXPECT_EQ(s.length(), 1);
    EXPECT_EQ(s.byte_length(), 3);
    EXPECT_STREQ(s.c_str(), "中");
}

TEST(Utf8StringTest, FromCodePoint_Invalid) {
    EXPECT_THROW(Utf8String::from_code_point(0xD800), std::runtime_error);
    EXPECT_THROW(Utf8String::from_code_point(0x110000), std::runtime_error);
}

TEST(Utf8StringTest, FromData) {
    u8   data[] = {0xE4, 0xB8, 0xAD, 0xE5, 0x9B, 0xBD};   // "中国"
    auto s      = Utf8String::from_data(data, 6);
    EXPECT_EQ(s.length(), 2);
    EXPECT_STREQ(s.c_str(), "中国");
}

TEST(Utf8StringTest, FromDataUnchecked_PreservesInvalidUtf8) {
    // 0xFF 不是合法 UTF-8 首字节；from_data_unchecked 不抛异常，原样保留字节。
    u8   bad[] = {0xFF, 0x41, 0x42};
    auto s     = Utf8String::from_data_unchecked(bad, 3);
    EXPECT_FALSE(s.is_empty());
    EXPECT_EQ(s.byte_length(), 3u);
    // 码点数取保守值 = 字节长度
    EXPECT_EQ(s.length(), 3u);
    EXPECT_EQ(s.data()[0], 0xFF);
    EXPECT_EQ(s.data()[1], 0x41);
    EXPECT_EQ(s.data()[2], 0x42);
}

TEST(Utf8StringTest, FromDataUnchecked_AcceptsValidUtf8) {
    // 合法 UTF-8 字节也走原样保留路径（码点数仍是字节长度，与 intern_raw 语义一致）
    u8   data[] = {0xE4, 0xB8, 0xAD};   // "中"
    auto s      = Utf8String::from_data_unchecked(data, 3);
    EXPECT_EQ(s.byte_length(), 3u);
    EXPECT_EQ(s.length(), 3u);   // 保守值
    EXPECT_EQ(s.data()[0], 0xE4);
}

TEST(Utf8StringTest, FromDataUnchecked_NullOrEmptyReturnsEmpty) {
    EXPECT_TRUE(Utf8String::from_data_unchecked(nullptr, 3).is_empty());
    u8 data[] = {0x41};
    EXPECT_TRUE(Utf8String::from_data_unchecked(data, 0).is_empty());
}

TEST(Utf8StringTest, FromCStrFactory) {
    auto s = Utf8String::from_cstr("你好");
    EXPECT_EQ(s.length(), 2);
    EXPECT_EQ(s.byte_length(), 6);
    EXPECT_STREQ(s.c_str(), "你好");
}

TEST(Utf8StringTest, FromCStrFactoryNull) {
    auto s = Utf8String::from_cstr(nullptr);
    EXPECT_TRUE(s.is_empty());
    EXPECT_STREQ(s.c_str(), "");
}

TEST(Utf8StringTest, ByteAt) {
    Utf8String s("ABC");
    EXPECT_EQ(s.byte_at(0), 0x41);
    EXPECT_EQ(s.byte_at(1), 0x42);
    EXPECT_EQ(s.byte_at(2), 0x43);
}

TEST(Utf8StringTest, CodePointAt) {
    Utf8String s("A中😀");
    EXPECT_EQ(s.code_point_at(0), 0x41);      // 'A'
    EXPECT_EQ(s.code_point_at(1), 0x4E2D);    // '中'
    EXPECT_EQ(s.code_point_at(2), 0x1F600);   // '😀'
}

TEST(Utf8StringTest, CStr_NullTerminated) {
    Utf8String s("Hello");
    EXPECT_STREQ(s.c_str(), "Hello");
    // 验证 c_str() 的返回值确实指向内部缓冲区
    EXPECT_EQ(reinterpret_cast<const u8*>(s.c_str()), s.data());
}

TEST(Utf8StringTest, Ref) {
    Utf8String s("Test");
    auto       ref = s.ref();
    EXPECT_EQ(ref.length(), s.length());
    EXPECT_EQ(ref.byte_length(), s.byte_length());
    EXPECT_EQ(ref.data(), s.data());
}

TEST(Utf8StringTest, Slice) {
    // "AB中" → slice(2,5) → "中"
    Utf8String s("AB中");
    auto       ref = s.slice(2, 5);
    EXPECT_EQ(ref.length(), 1);
    EXPECT_EQ(ref.byte_length(), 3);
    EXPECT_EQ(ref.code_point_at(0), 0x4E2D);
}

TEST(Utf8StringTest, SliceByCp) {
    Utf8String s("AB中");
    // 取第 0~1 码点 → "AB"
    auto ref = s.slice_by_cp(0, 2);
    EXPECT_EQ(ref.length(), 2);
    EXPECT_EQ(ref.byte_length(), 2);

    // 取第 2~3 码点 → "中"
    ref = s.slice_by_cp(2, 1);
    EXPECT_EQ(ref.length(), 1);
    EXPECT_EQ(ref.code_point_at(0), 0x4E2D);
}

TEST(Utf8StringTest, Substr) {
    Utf8String s("Hello世界");
    // 取后 2 个码点 → "世界"
    auto sub = s.substr(5, 2);
    EXPECT_EQ(sub.length(), 2);
    EXPECT_EQ(sub.byte_length(), 6);
    EXPECT_STREQ(sub.c_str(), "世界");
}

// ---- to_lower / to_upper：ASCII 快路径 + 混合/边界 ----

TEST(Utf8StringRefTest, ToLowerAscii) {
    Utf8String s("Hello, WORLD 123!");
    EXPECT_STREQ(s.ref().to_lower().c_str(), "hello, world 123!");
}

TEST(Utf8StringRefTest, ToUpperAscii) {
    Utf8String s("Hello, world 123!");
    EXPECT_STREQ(s.ref().to_upper().c_str(), "HELLO, WORLD 123!");
}

TEST(Utf8StringRefTest, ToLowerUpperEmpty) {
    Utf8String s("");
    EXPECT_TRUE(s.ref().to_lower().is_empty());
    EXPECT_TRUE(s.ref().to_upper().is_empty());
}

TEST(Utf8StringRefTest, ToLowerMixedAsciiAndNonAscii) {
    // 非 ASCII 段落回 locale 感知路径；ASCII 段走快路径。二者拼接须正确。
    Utf8String s("AbC世界XyZ");
    auto       lower = s.ref().to_lower();
    EXPECT_STREQ(lower.c_str(), "abc世界xyz");
    EXPECT_EQ(lower.length(), 8);   // 6 ASCII + 2 CJK 码点
}

TEST(Utf8StringRefTest, ToUpperMixedAsciiAndNonAscii) {
    Utf8String s("aB世cD");
    EXPECT_STREQ(s.ref().to_upper().c_str(), "AB世CD");
}

TEST(Utf8StringRefTest, ToLowerLongCrossesBatchBoundary) {
    // 超过 ASCII 快路径内部 256 字节缓冲的边界，验证分段追加无遗漏。
    std::string src(1000, 'X');
    Utf8String  s(src.c_str());
    auto        lower = s.ref().to_lower();
    EXPECT_EQ(lower.byte_length(), 1000u);
    EXPECT_EQ(lower.c_str()[0], 'x');
    EXPECT_EQ(lower.c_str()[999], 'x');
    EXPECT_EQ(std::string(lower.c_str()), std::string(1000, 'x'));
}

TEST(Utf8StringTest, Compare) {
    Utf8String a("ABC");
    Utf8String b("ABD");

    EXPECT_LT(a.compare(b), 0);
    EXPECT_GT(b.compare(a), 0);
    EXPECT_EQ(a.compare(a), 0);

    // 与 StringRef 比较
    Utf8StringRef ref = b.ref();
    EXPECT_LT(a.compare(ref), 0);
}

TEST(Utf8StringTest, OrderingOperators) {
    Utf8String abc("ABC");
    Utf8String abd("ABD");
    auto       ref_abd = abd.ref();

    EXPECT_TRUE(abc < abd);
    EXPECT_TRUE(abd > abc);
    EXPECT_TRUE(abc <= abd);
    EXPECT_TRUE(abc <= abc);
    EXPECT_TRUE(abd >= abc);

    EXPECT_TRUE(abc < ref_abd);
    EXPECT_TRUE(ref_abd > abc);
    EXPECT_TRUE(abc < "ABD");
    EXPECT_TRUE(abd > "ABC");
    EXPECT_TRUE("ABC" < abd);
    EXPECT_TRUE("ABD" > abc);
    EXPECT_TRUE("ABC" <= abc);
    EXPECT_TRUE("ABD" >= abd);
    EXPECT_TRUE(static_cast<const char*>("ABC") < abd);
    EXPECT_TRUE(static_cast<const char*>("ABD") >= abd);
}

TEST(Utf8StringTest, Equals) {
    Utf8String a("Hello");
    Utf8String b("Hello");
    Utf8String c("World");

    EXPECT_TRUE(a.equals(b.ref()));
    EXPECT_FALSE(a.equals(c.ref()));
}

TEST(Utf8StringTest, EqualityOperators) {
    Utf8String a("Hi");
    Utf8String b("Hi");
    Utf8String c("Bye");

    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
    EXPECT_TRUE(a != c);
    EXPECT_FALSE(a != b);

    // Utf8String vs Utf8StringRef
    Utf8StringRef ref(reinterpret_cast<const u8*>("Hi"), 2, 2);
    EXPECT_TRUE(a == ref);
    EXPECT_TRUE(ref == a);
}

TEST(Utf8StringTest, CompareWithCStrWithoutTemporaryString) {
    Utf8String s("你好");
    EXPECT_EQ(s.compare("你好"), 0);
    EXPECT_LT(s.compare("你好啊"), 0);
    EXPECT_GT(s.compare("你"), 0);
}

TEST(Utf8StringTest, EqualityWithCStrWithoutTemporaryString) {
    Utf8String s("你好");
    EXPECT_TRUE(s.equals("你好"));
    EXPECT_TRUE(s == "你好");
    EXPECT_TRUE("你好" == s);
    EXPECT_FALSE(s == "你好啊");
    EXPECT_TRUE(s != "你好啊");
    EXPECT_TRUE("你好啊" != s);

    Utf8String empty;
    EXPECT_TRUE(empty == nullptr);
    EXPECT_TRUE(nullptr == empty);
    EXPECT_FALSE(s == nullptr);
}

TEST(Utf8StringTest, InvalidUtf8_Throws) {
    // 非法的首字节 0xFF
    u8 bad[] = {0xFF, 0x41, 0x42};
    EXPECT_THROW(Utf8String(bad, 3), std::runtime_error);

    // 非法续字节
    u8 bad2[] = {0xE4, 0x00, 0xAD};
    EXPECT_THROW(Utf8String(bad2, 3), std::runtime_error);

    // 截断的序列
    u8 bad3[] = {0xF0, 0x9F, 0x98};   // 4 字节序列缺 1 字节
    EXPECT_THROW(Utf8String(bad3, 3), std::runtime_error);
}

TEST(Utf8StringTest, UnicodeMixed) {
    // 混合 ASCII、2 字节、3 字节、4 字节
    const u8 mixed[] = {
        0x48,   // 'H' (1B)
        0xC3,
        0xA9,   // 'é' (2B) U+00E9
        0xE4,
        0xB8,
        0x96,   // '世' (3B) U+4E16
        0xF0,
        0x9F,
        0x8C,
        0x8D   // '🌍' (4B) U+1F30D
    };
    Utf8String s(mixed, 10);
    EXPECT_EQ(s.length(), 4);
    EXPECT_EQ(s.byte_length(), 10);
    EXPECT_EQ(s.code_point_at(0), 0x48);
    EXPECT_EQ(s.code_point_at(1), 0xE9);
    EXPECT_EQ(s.code_point_at(2), 0x4E16);
    EXPECT_EQ(s.code_point_at(3), 0x1F30D);
}

TEST(Utf8StringTest, EmptyStringConstructors) {
    Utf8String s1;
    EXPECT_TRUE(s1.is_empty());

    Utf8String s2(static_cast<const u8*>(nullptr), 0);
    EXPECT_TRUE(s2.is_empty());

    Utf8String s3("");
    EXPECT_TRUE(s3.is_empty());
}

TEST(Utf8StringTest, NullDataWithNonZeroLengthConstructsEmpty) {
    Utf8String s(static_cast<const u8*>(nullptr), 3);
    EXPECT_TRUE(s.is_empty());
    EXPECT_STREQ(s.c_str(), "");
}

TEST(Utf8StringTest, LargeString) {
    // 构造一个较长的字符串，确保无内存问题
    std::string large;
    for (int i = 0; i < 1000; ++i) {
        large += "中";
    }
    Utf8String s(large.c_str());
    EXPECT_EQ(s.length(), 1000);
    EXPECT_EQ(s.byte_length(), 3000);
    EXPECT_EQ(s.code_point_at(0), 0x4E2D);
    EXPECT_EQ(s.code_point_at(999), 0x4E2D);
}

// ============================================================================
// Utf8Iterator 测试
// ============================================================================

TEST(Utf8IteratorTest, RangeForLoop) {
    Utf8String s("A中😀");
    u32        expected[] = {0x41, 0x4E2D, 0x1F600};
    usize      idx        = 0;
    for (u32 cp : s) {
        EXPECT_EQ(cp, expected[idx]);
        ++idx;
    }
    EXPECT_EQ(idx, 3);
}

TEST(Utf8IteratorTest, EmptyString) {
    Utf8String empty;
    usize      count = 0;
    for (u32 cp : empty) {
        (void)cp;
        ++count;
    }
    EXPECT_EQ(count, 0);
}

TEST(Utf8IteratorTest, RefRangeForLoop) {
    u8            data[] = {0x41, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    Utf8StringRef ref(data, 8, 3);
    u32           expected[] = {0x41, 0x4E2D, 0x1F600};
    usize         idx        = 0;
    for (u32 cp : ref) {
        EXPECT_EQ(cp, expected[idx]);
        ++idx;
    }
    EXPECT_EQ(idx, 3);
}

TEST(Utf8IteratorTest, IteratorComparison) {
    Utf8String s("ABC");
    auto       it  = s.begin();
    auto       end = s.end();
    EXPECT_NE(it, end);
    EXPECT_EQ(*it, 0x41);
    ++it;
    EXPECT_EQ(*it, 0x42);
    ++it;
    EXPECT_EQ(*it, 0x43);
    ++it;
    EXPECT_EQ(it, end);
}

TEST(Utf8IteratorTest, BytePtr) {
    Utf8String s("AB");
    auto       it = s.begin();
    EXPECT_NE(it.byte_ptr(), nullptr);
    EXPECT_EQ(*it.byte_ptr(), 0x41);
}

TEST(Utf8IteratorTest, UnicodeMixedWithBuilder) {
    // for-range 配合 Utf8StringBuilder 使用
    Utf8String        s("Hello世界");
    Utf8StringBuilder b;
    for (u32 cp : s) {
        b.append_code_point(cp);
    }
    auto rebuilt = b.build();
    EXPECT_EQ(rebuilt, s);
}

// ============================================================================
// index_of / contains 测试
// ============================================================================

TEST(Utf8StringRefTest, IndexOfSubstring) {
    auto ref = Utf8StringRef::from_cstr("Hello世界");
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("世界")), 5);
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("Hello")), 0);
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("foo")), Utf8StringRef::npos);
}

TEST(Utf8StringRefTest, IndexOfWithStart) {
    auto ref = Utf8StringRef::from_cstr("aaabaa");
    // 第一个 'a' 在 0
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("a"), 0), 0);
    // 从第 3 个码点开始找 'a' → 位置 4（第 3 个码点是 'b'）
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("a"), 3), 4);
    // 超出范围
    EXPECT_EQ(ref.index_of(Utf8StringRef::from_cstr("a"), 99), Utf8StringRef::npos);
}

TEST(Utf8StringRefTest, IndexOfCodePoint) {
    auto ref = Utf8StringRef::from_cstr("A中😀");
    EXPECT_EQ(ref.index_of(0x41), 0);      // 'A'
    EXPECT_EQ(ref.index_of(0x4E2D), 1);    // '中'
    EXPECT_EQ(ref.index_of(0x1F600), 2);   // '😀'
    EXPECT_EQ(ref.index_of(0x9999), Utf8StringRef::npos);
}

TEST(Utf8StringRefTest, IndexOfCodePointWithStart) {
    auto ref = Utf8StringRef::from_cstr("ABA");
    EXPECT_EQ(ref.index_of(0x41, 0), 0);   // 第一个 'A'
    EXPECT_EQ(ref.index_of(0x41, 1), 2);   // 从码点 1 开始找 'A'
}

TEST(Utf8StringRefTest, Contains) {
    auto ref = Utf8StringRef::from_cstr("Hello世界");
    EXPECT_TRUE(ref.contains(Utf8StringRef::from_cstr("世界")));
    EXPECT_TRUE(ref.contains(Utf8StringRef::from_cstr("Hello")));
    EXPECT_FALSE(ref.contains(Utf8StringRef::from_cstr("world")));
}

// Utf8String 版本（委托至 Utf8StringRef）
TEST(Utf8StringTest, IndexOfSubstring) {
    Utf8String s("Hello世界");
    EXPECT_EQ(s.index_of(Utf8StringRef::from_cstr("世界")), 5);
    EXPECT_EQ(s.index_of(Utf8StringRef::from_cstr("Hello")), 0);
}

TEST(Utf8StringTest, Contains) {
    Utf8String s("Hello世界");
    EXPECT_TRUE(s.contains(Utf8StringRef::from_cstr("世界")));
    EXPECT_FALSE(s.contains(Utf8StringRef::from_cstr("World")));
}

// ============================================================================
// from_cstr 测试
// ============================================================================

TEST(Utf8StringRefTest, FromCStr) {
    auto ref = Utf8StringRef::from_cstr("ABC");
    EXPECT_EQ(ref.length(), 3);
    EXPECT_EQ(ref.byte_length(), 3);
    EXPECT_EQ(ref.code_point_at(0), 0x41);

    // 中文
    auto ref2 = Utf8StringRef::from_cstr("你好");
    EXPECT_EQ(ref2.length(), 2);
    EXPECT_EQ(ref2.byte_length(), 6);

    // null 安全
    auto ref3 = Utf8StringRef::from_cstr(nullptr);
    EXPECT_TRUE(ref3.is_empty());
}

// ============================================================================
// build_or_empty 测试
// ============================================================================

TEST(Utf8StringBuilderTest, BuildOrEmpty_Valid) {
    Utf8StringBuilder b;
    b.append("Hello");
    auto s = b.build_or_empty();
    EXPECT_EQ(s.length(), 5);
    EXPECT_STREQ(s.c_str(), "Hello");
}

TEST(Utf8StringBuilderTest, AppendCharBufferWithExplicitLength) {
    const char        data[] = {'A', '\0', 'B', 'X'};
    Utf8StringBuilder b;

    EXPECT_EQ(&b.append(data, 3), &b);
    EXPECT_EQ(&b.append(static_cast<const char*>(nullptr), 0), &b);

    auto s = b.build();
    EXPECT_EQ(s.byte_length(), 3);
    EXPECT_EQ(std::memcmp(s.data(), data, 3), 0);
}

TEST(Utf8StringBuilderTest, BuildOrEmpty_Invalid) {
    // 通过 append raw bytes 放入非法序列
    u8                bad[] = {0xFF, 0xFE};
    Utf8StringBuilder b;
    b.append(bad, 2);
    auto s = b.build_or_empty();
    EXPECT_TRUE(s.is_empty());
}

// ============================================================================
// operator<< 测试
// ============================================================================

TEST(Utf8StringTest, StreamOutput) {
    Utf8String         s("Hello世界");
    std::ostringstream oss;
    oss << s;
    EXPECT_EQ(oss.str(), "Hello世界");
}

TEST(Utf8StringRefTest, StreamOutput) {
    auto               ref = Utf8StringRef::from_cstr("Test");
    std::ostringstream oss;
    oss << ref;
    EXPECT_EQ(oss.str(), "Test");
}

// ============================================================================
// to_std_string 测试
// ============================================================================

TEST(Utf8StringRefTest, ToStdString) {
    auto ref     = Utf8StringRef::from_cstr("Hello");
    auto std_str = ref.to_std_string();
    EXPECT_EQ(std_str, "Hello");
    EXPECT_EQ(std_str.size(), 5);
}

TEST(Utf8StringRefTest, ToStdString_Unicode) {
    auto ref     = Utf8StringRef::from_cstr("你好😀");
    auto std_str = ref.to_std_string();
    EXPECT_EQ(std_str, "你好😀");
    EXPECT_EQ(std_str.size(), 10);
}

TEST(Utf8StringRefTest, ToStdString_Empty) {
    Utf8StringRef ref;
    auto          std_str = ref.to_std_string();
    EXPECT_TRUE(std_str.empty());
}

TEST(Utf8StringTest, ToStdString) {
    Utf8String s("Hello");
    auto       std_str = s.to_std_string();
    EXPECT_EQ(std_str, "Hello");
    EXPECT_EQ(std_str.size(), 5);
}

TEST(Utf8StringTest, ToStdString_Unicode) {
    Utf8String s("你好😀");
    auto       std_str = s.to_std_string();
    EXPECT_EQ(std_str, "你好😀");
    EXPECT_EQ(std_str.size(), 10);
}

TEST(Utf8StringTest, ToStdString_Empty) {
    Utf8String s;
    auto       std_str = s.to_std_string();
    EXPECT_TRUE(std_str.empty());
}

TEST(Utf8StringTest, MovedFromStringRemainsUsableAsEmpty) {
    Utf8String source("value");
    Utf8String moved(std::move(source));

    EXPECT_TRUE(source.is_empty());
    EXPECT_TRUE(source.to_std_string().empty());
    EXPECT_TRUE(source.clone().is_empty());
    EXPECT_TRUE(source.begin() == source.end());
    EXPECT_TRUE(source == Utf8StringRef());
    EXPECT_TRUE(moved == "value");
}

TEST(Utf8StringTest, ToStdString_FromCStrRoundtrip) {
    Utf8String s("Hello世界");
    auto       std_str = s.to_std_string();
    EXPECT_EQ(std_str, "Hello世界");
    // 验证可重新构造 Utf8String
    Utf8String roundtrip(std_str.c_str());
    EXPECT_EQ(roundtrip, s);
}

TEST(ZUtf8StringRef, SimpleTest) {
    ZUtf8StringRef CONSTANT_RAW_STR = ZUtf8StringRef::from_static("CONSTANT_RAW_STR");
    // 不可用 EXPECT_EQ 比两个 const char*:那是地址比较,依赖编译器字面量合并
    // (release /GF 恰好同址,debug 必不同址)，按内容断言用 EXPECT_STREQ。
    EXPECT_STREQ(CONSTANT_RAW_STR.c_str(), "CONSTANT_RAW_STR");

    // ...
}

TEST(ZUtf8StringRef, FromStdStringCountsUtf8CodePoints) {
    std::string value = "你好😀";
    auto        ref   = ZUtf8StringRef::from_std_string(value);
    EXPECT_EQ(ref.byte_length(), value.size());
    EXPECT_EQ(ref.length(), 3);
    EXPECT_EQ(ref.c_str(), value.c_str());
}

TEST(ZUtf8StringRef, ConvertsToUtf8StringRef) {
    auto          z   = ZUtf8StringRef::from_static("你好");
    Utf8StringRef ref = z;
    EXPECT_EQ(ref.byte_length(), 6);
    EXPECT_EQ(ref.length(), 2);
    EXPECT_TRUE(ref == "你好");
}

TEST(ZUtf8StringRef, EqualityWithCStrWithoutOwningString) {
    auto z = ZUtf8StringRef::from_static("你好");
    EXPECT_EQ(z.compare("你好"), 0);
    EXPECT_TRUE(z.equals("你好"));
    EXPECT_TRUE(z == "你好");
    EXPECT_TRUE("你好" == z);
    EXPECT_TRUE(z != "你好啊");
    EXPECT_TRUE("你好啊" != z);

    Utf8StringRef ref = Utf8StringRef::from_cstr("你好");
    EXPECT_TRUE(z == ref);
}

// ============================================================================
// string_view 互操作（issue #113 第一档）
// ============================================================================

TEST(Utf8StringRefStringViewTest, ConvertsToStringViewAscii) {
    Utf8StringRef    ref = Utf8StringRef::from_cstr("hello");
    std::string_view sv  = ref;   // 隐式转换，零拷贝
    EXPECT_EQ(sv, "hello");
    EXPECT_EQ(sv.size(), 5u);
}

TEST(Utf8StringRefStringViewTest, ConvertsToStringViewMultibyte) {
    Utf8StringRef    ref = Utf8StringRef::from_cstr("你好😀");
    std::string_view sv  = ref;
    EXPECT_EQ(sv.size(), ref.byte_length());   // 字节数，非码点数
    EXPECT_EQ(sv.size(), 10u);                 // 3 + 3 + 4
    EXPECT_EQ(sv, "你好😀");
}

TEST(Utf8StringRefStringViewTest, EmptyRefConvertsToEmptyView) {
    Utf8StringRef    ref;
    std::string_view sv = ref;
    EXPECT_TRUE(sv.empty());
    // 默认构造的 ref 内部 data 为 nullptr；nullptr 传 string_view 是 UB，须安全回落空视图。
    EXPECT_EQ(sv.data(), nullptr);
}

TEST(Utf8StringRefStringViewTest, NullPtrBackedRefIsSafe) {
    // 明确覆盖 nullptr 后端：from_data 传入空输入也产生空视图，确保转换无 UB。
    Utf8StringRef    ref = Utf8StringRef::from_cstr(nullptr);
    std::string_view sv  = ref;
    EXPECT_TRUE(sv.empty());
}

TEST(Utf8StringRefStringViewTest, SliceProducesIndependentView) {
    // Utf8StringRef 不保证 \0，但 string_view 只看 [data, data+size)，无需 \0
    Utf8StringRef    whole = Utf8StringRef::from_cstr("hello world");
    Utf8StringRef    mid   = whole.slice(6, 11);   // "world"
    std::string_view sv    = mid;
    EXPECT_EQ(sv, "world");
    EXPECT_EQ(sv.size(), 5u);
}

TEST(Utf8StringRefStringViewTest, FromStringViewRoundtrip) {
    std::string      original = "测试test";
    std::string_view sv(original);
    Utf8StringRef    ref = Utf8StringRef::from_string_view(sv);
    EXPECT_EQ(ref.byte_length(), original.size());
    EXPECT_EQ(ref.length(), 6u);   // 2 中文 + 4 ASCII
    EXPECT_TRUE(ref == "测试test");
    // 数据指针指向同一块内存（零拷贝）
    EXPECT_EQ(ref.data(), reinterpret_cast<const u8*>(sv.data()));
}

TEST(Utf8StringRefStringViewTest, FromEmptyStringView) {
    std::string_view sv;
    Utf8StringRef    ref = Utf8StringRef::from_string_view(sv);
    EXPECT_TRUE(ref.is_empty());
}

TEST(Utf8StringRefStringViewTest, UsableWithStdStringViewConsumer) {
    // 证明可作为接受 string_view 的标准库/用户 API 的实参
    Utf8StringRef ref          = Utf8StringRef::from_cstr("hello");
    auto          find_in_view = [](std::string_view v, char c) { return v.find(c); };
    EXPECT_EQ(find_in_view(ref, 'l'), 2u);
}

TEST(Utf8StringStringViewTest, ConvertsToStringViewExplicitly) {
    Utf8String s = Utf8String::from_cstr("hello");
    // 到 string_view 为显式转换：Utf8String 的唯一隐式视图出口是 Utf8StringRef
    // （与 ZUtf8StringRef 同口径，避免双隐式出口在重载调用点二义）。
    std::string_view sv = static_cast<std::string_view>(s);
    EXPECT_EQ(sv, "hello");
    EXPECT_EQ(sv.size(), 5u);
}

TEST(Utf8StringStringViewTest, ConvertsToStringViewMultibyte) {
    Utf8String       s  = Utf8String::from_cstr("你好😀");
    std::string_view sv = static_cast<std::string_view>(s);
    EXPECT_EQ(sv.size(), s.byte_length());
    EXPECT_EQ(sv, "你好😀");
}

TEST(Utf8StringStringViewTest, UsableWithStdStringViewConsumer) {
    Utf8String s = Utf8String::from_cstr("abcabc");

    // 传 string_view 形参的规范写法：经 ref() 一跳（Ref→string_view 仍隐式）
    auto find_in_view = [](std::string_view v, char c) { return v.find(c); };
    EXPECT_EQ(find_in_view(s.ref(), 'b'), 1u);

    std::string_view sv = static_cast<std::string_view>(s);
    EXPECT_EQ(sv.find('b'), 1u);
    EXPECT_EQ(sv.substr(3), "abc");
}

TEST(ZUtf8StringRefStringViewTest, ConvertsToStringView) {
    auto             z  = ZUtf8StringRef::from_static("hello");
    std::string_view sv = static_cast<std::string_view>(z);
    EXPECT_EQ(sv, "hello");
    EXPECT_EQ(sv.size(), 5u);
}

TEST(ZUtf8StringRefStringViewTest, ConvertsToStringViewMultibyte) {
    auto             z  = ZUtf8StringRef::from_static("你好");
    std::string_view sv = static_cast<std::string_view>(z);
    EXPECT_EQ(sv.size(), 6u);
    EXPECT_EQ(sv, "你好");
}

TEST(ZUtf8StringRefStringViewTest, NullPtrBackedIsSafe) {
    // from_static(nullptr) 产生 data_ 为 nullptr 的句柄；转换须安全回落，不能触发 UB。
    auto             z  = ZUtf8StringRef::from_static(nullptr);
    std::string_view sv = static_cast<std::string_view>(z);
    EXPECT_TRUE(sv.empty());
}

// ============================================================================
// 字符串操作：trim / split / starts_with / ends_with / replace_all
// （Utf8String 与 Utf8StringRef 双版本；此前成片零覆盖）
// ============================================================================

namespace {

// 把 Ref 列表转成 std::string 便于断言。
std::vector<std::string> to_std_vector(const std::vector<Utf8StringRef>& parts) {
    std::vector<std::string> out;
    out.reserve(parts.size());
    for (const auto& p : parts)
        out.emplace_back(reinterpret_cast<const char*>(p.data()), p.byte_length());
    return out;
}

std::string to_std(const Utf8StringRef& s) {
    return std::string(reinterpret_cast<const char*>(s.data()), s.byte_length());
}

}   // namespace

// ---- starts_with / ends_with ----

TEST(Utf8StringOpsTest, RefStartsAndEndsWith) {
    Utf8StringRef s = Utf8StringRef::from_cstr("hello.txt");
    EXPECT_TRUE(s.starts_with(Utf8StringRef::from_cstr("")));
    EXPECT_TRUE(s.starts_with(Utf8StringRef::from_cstr("hello")));
    EXPECT_TRUE(s.starts_with(Utf8StringRef::from_cstr("hello.txt")));
    EXPECT_FALSE(s.starts_with(Utf8StringRef::from_cstr("hello.txt!")));
    EXPECT_TRUE(s.ends_with(Utf8StringRef::from_cstr(".txt")));
    EXPECT_TRUE(s.ends_with(Utf8StringRef::from_cstr("")));
    EXPECT_TRUE(s.ends_with(Utf8StringRef::from_cstr("hello.txt")));
    EXPECT_FALSE(s.ends_with(Utf8StringRef::from_cstr("xhello.txt")));
}

TEST(Utf8StringOpsTest, EmptyPrefixAndSuffixAreSafe) {
    Utf8StringRef empty;
    Utf8StringRef value = Utf8StringRef::from_cstr("value");

    EXPECT_TRUE(empty.starts_with(Utf8StringRef()));
    EXPECT_TRUE(empty.ends_with(Utf8StringRef()));
    EXPECT_TRUE(value.starts_with(empty));
    EXPECT_TRUE(value.ends_with(empty));
    EXPECT_TRUE(empty.begin() == empty.end());
}

TEST(Utf8StringOpsTest, RefStartsAndEndsWithMultibyte) {
    // 多字节内容按字节级匹配，中文前后缀不误判。
    Utf8StringRef s = Utf8StringRef::from_cstr("你好世界");
    EXPECT_TRUE(s.starts_with(Utf8StringRef::from_cstr("你好")));
    EXPECT_TRUE(s.ends_with(Utf8StringRef::from_cstr("世界")));
    EXPECT_FALSE(s.starts_with(Utf8StringRef::from_cstr("世界")));
    // 部分码点字节序列不构成假阳性前缀（"你" 的前 2 字节 != "好" 的前 2 字节）。
    EXPECT_FALSE(s.starts_with(Utf8StringRef::from_cstr("好")));
}

TEST(Utf8StringOpsTest, StringStartsAndEndsWith) {
    Utf8String s("prefix-suffix");
    EXPECT_TRUE(s.starts_with(Utf8StringRef::from_cstr("prefix-")));
    EXPECT_TRUE(s.ends_with(Utf8StringRef::from_cstr("-suffix")));
    EXPECT_FALSE(s.starts_with(Utf8StringRef::from_cstr("suffix")));
    EXPECT_FALSE(s.ends_with(Utf8StringRef::from_cstr("prefix")));
}

// ---- trim 家族 ----

TEST(Utf8StringOpsTest, RefTrimFamily) {
    auto s       = Utf8StringRef::from_cstr("  \t 你好 \t ");
    auto trimmed = s.trim();
    EXPECT_EQ(to_std(trimmed), "你好");

    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("xx").trim_start()), "xx");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("  xx").trim_start()), "xx");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("xx  ").trim_start()), "xx  ");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("").trim_start()), "");

    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("xx").trim_end()), "xx");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("xx  ").trim_end()), "xx");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("  xx").trim_end()), "  xx");
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr("").trim_end()), "");

    // 全空白：trim 后为空。
    EXPECT_EQ(to_std(Utf8StringRef::from_cstr(" \t\r\n ").trim()), "");
}

TEST(Utf8StringOpsTest, StringTrimFamilyReturnsViewOfSelf) {
    Utf8String s("  hello  ");
    auto       trimmed = s.trim();
    EXPECT_EQ(to_std(trimmed), "hello");
    // trim 返回视图：指向原字符串缓冲内部（可能带偏移），不做拷贝分配。
    EXPECT_GE(trimmed.data(), s.data());
    EXPECT_LE(trimmed.data() + trimmed.byte_length(), s.data() + s.byte_length());
}

// ---- split ----

TEST(Utf8StringOpsTest, RefSplitBasics) {
    auto parts = Utf8StringRef::from_cstr("a,b,c").split(Utf8StringRef::from_cstr(","));
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"a", "b", "c"}));

    // 连续分隔符保留空段。
    parts = Utf8StringRef::from_cstr("a,,b").split(Utf8StringRef::from_cstr(","));
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"a", "", "b"}));

    // 尾随分隔符产生尾部空段（与 StringUtil 的 getline 版语义不同，钉住本契约）。
    parts = Utf8StringRef::from_cstr("a,").split(Utf8StringRef::from_cstr(","));
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"a", ""}));

    // 无分隔符命中：整串一段。
    parts = Utf8StringRef::from_cstr("abc").split(Utf8StringRef::from_cstr(","));
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"abc"}));

    // 空输入返回空向量；空分隔符返回整串一段。
    EXPECT_TRUE(Utf8StringRef::from_cstr("").split(Utf8StringRef::from_cstr(",")).empty());
    parts = Utf8StringRef::from_cstr("abc").split(Utf8StringRef::from_cstr(""));
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"abc"}));
}

TEST(Utf8StringOpsTest, RefSplitMultibyteDelimiter) {
    auto parts = Utf8StringRef::from_cstr("a，b，c").split(Utf8StringRef::from_cstr("，"));   // 全角逗号 U+FF0C
    EXPECT_EQ(to_std_vector(parts), (std::vector<std::string>{"a", "b", "c"}));
}

TEST(Utf8StringOpsTest, StringSplit) {
    Utf8String s("one::two::three");
    auto       parts = s.split(Utf8StringRef::from_cstr("::"));
    ASSERT_EQ(parts.size(), 3u);
    EXPECT_EQ(to_std(parts[0]), "one");
    EXPECT_EQ(to_std(parts[1]), "two");
    EXPECT_EQ(to_std(parts[2]), "three");
}

// ---- replace_all ----

TEST(Utf8StringOpsTest, RefReplaceAll) {
    auto r =
        Utf8StringRef::from_cstr("a-b-c").replace_all(Utf8StringRef::from_cstr("-"), Utf8StringRef::from_cstr("+"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("a+b+c"));

    // 无命中返回原文。
    r = Utf8StringRef::from_cstr("abc").replace_all(Utf8StringRef::from_cstr("x"), Utf8StringRef::from_cstr("y"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("abc"));

    // 空查找串返回原文拷贝（契约：不做任何替换）。
    r = Utf8StringRef::from_cstr("abc").replace_all(Utf8StringRef::from_cstr(""), Utf8StringRef::from_cstr("X"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("abc"));

    // 替换串比原串长 / 短。
    r = Utf8StringRef::from_cstr("aa").replace_all(Utf8StringRef::from_cstr("a"), Utf8StringRef::from_cstr("xyz"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("xyzxyz"));
    r = Utf8StringRef::from_cstr("xyzxyz").replace_all(Utf8StringRef::from_cstr("xyz"), Utf8StringRef::from_cstr("a"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("aa"));

    // 替换结果不递归替换（新插入内容不再匹配）。
    r = Utf8StringRef::from_cstr("ab").replace_all(Utf8StringRef::from_cstr("a"), Utf8StringRef::from_cstr("ba"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("bab"));

    // 多字节内容替换。
    r = Utf8StringRef::from_cstr("你好，世界，!")
            .replace_all(Utf8StringRef::from_cstr("，"), Utf8StringRef::from_cstr(", "));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("你好, 世界, !"));
}

TEST(Utf8StringOpsTest, StringReplaceAll) {
    Utf8String s("path\\to\\file");
    auto       r = s.replace_all(Utf8StringRef::from_cstr("\\"), Utf8StringRef::from_cstr("/"));
    EXPECT_EQ(r, Utf8StringRef::from_cstr("path/to/file"));
    // 原 string 不被修改。
    EXPECT_EQ(s, Utf8StringRef::from_cstr("path\\to\\file"));
}

// ---- try_from_data / try_from_cstr（Result 错误通道）----

TEST(Utf8StringTest, TryFromDataValidInput) {
    const u8 valid[] = "h\xE4\xB8\xAD";   // "h中"
    auto     result  = Utf8String::try_from_data(valid, sizeof(valid) - 1);
    ASSERT_TRUE(result.is_ok());
    auto s = std::move(result).unwrap();
    EXPECT_EQ(s.byte_length(), 4u);
    EXPECT_EQ(s.length(), 2u);
}

TEST(Utf8StringTest, TryFromDataInvalidReturnsErr) {
    const u8 invalid[] = "\xC3\x28";   // 非法首字节+续字节组合
    auto     result    = Utf8String::try_from_data(invalid, sizeof(invalid) - 1);
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().code(), ca::core::StatusCode::INVALID_ARGUMENT);
}

TEST(Utf8StringTest, TryFromDataEmptyAndNull) {
    auto r1 = Utf8String::try_from_data(nullptr, 0);
    ASSERT_TRUE(r1.is_ok());
    EXPECT_TRUE(std::move(r1).unwrap().is_empty());

    const u8 dummy[] = "x";
    auto     r2      = Utf8String::try_from_data(dummy, 0);
    ASSERT_TRUE(r2.is_ok());
    EXPECT_TRUE(std::move(r2).unwrap().is_empty());
}

TEST(Utf8StringTest, TryFromCstrMatchesContract) {
    auto ok = Utf8String::try_from_cstr("hello");
    ASSERT_TRUE(ok.is_ok());
    EXPECT_EQ(std::move(ok).unwrap(), Utf8StringRef::from_cstr("hello"));

    // 空指针 → Ok(空串)，与 from_cstr 的空指针行为对齐。
    auto nil = Utf8String::try_from_cstr(nullptr);
    ASSERT_TRUE(nil.is_ok());
    EXPECT_TRUE(std::move(nil).unwrap().is_empty());

    // 非法 UTF-8 → Err（对照：from_cstr 吞错返回空串）。
    const char bad[] = {'a', '\xFF', 'b', '\0'};
    auto       err   = Utf8String::try_from_cstr(bad);
    ASSERT_TRUE(err.is_err());
    EXPECT_EQ(err.unwrap_err().code(), ca::core::StatusCode::INVALID_ARGUMENT);
    // 对照吞错契约：from_cstr 同输入静默返回空串。
    EXPECT_TRUE(Utf8String::from_cstr(bad).is_empty());
}


// ============================================================================
// string_view 比较运算符测试
// ============================================================================

TEST(Utf8StringRefTest, EqualsStringView) {
    auto             ref = Utf8StringRef::from_cstr("owner/name");
    std::string_view sv("owner/name");
    std::string_view other("owner/other");

    EXPECT_TRUE(ref == sv);
    EXPECT_FALSE(ref != sv);
    EXPECT_TRUE(ref != other);
    EXPECT_FALSE(ref == other);

    // 对称方向
    EXPECT_TRUE(sv == ref);
    EXPECT_FALSE(sv != ref);
    EXPECT_TRUE(other != ref);

    // 长度不同短路（含空串）
    EXPECT_TRUE(ref != std::string_view(""));
    EXPECT_TRUE(ref == Utf8StringRef::from_cstr("owner/name"));
}

TEST(Utf8StringRefTest, EmptyComparisonsAreSafe) {
    Utf8StringRef  empty;
    Utf8StringRef  other_empty = Utf8StringRef::from_cstr(nullptr);
    Utf8String     owned_empty;
    ZUtf8StringRef null_z = ZUtf8StringRef::from_static(nullptr);

    EXPECT_TRUE(empty == other_empty);
    EXPECT_EQ(empty.compare(other_empty), 0);
    EXPECT_TRUE(empty == std::string_view{});
    EXPECT_TRUE(owned_empty == null_z);
    EXPECT_TRUE(null_z == owned_empty);
}

TEST(Utf8StringRefTest, EqualsStringViewNonUtf8Bytes) {
    // 逐字节比较不要求合法 UTF-8：边界侧 std::string 可能携带任意字节
    const ca::str::Utf8StringRef ref(reinterpret_cast<const ca::u8*>("\xC0\x80"), 2, 2);
    const std::string            raw(std::string("\xC0") + "\x80");
    EXPECT_TRUE(ref == std::string_view(raw));
}


TEST(Utf8StringRefTest, EqualsZUtf8StringRefNoAmbiguity) {
    // ZUtf8StringRef 到 Utf8StringRef 的隐式转换与直接重载共同保证比较无二义。
    const Utf8StringRef name = Utf8StringRef::from_cstr("<init>");
    EXPECT_TRUE(name == ZUtf8StringRef::from_static("<init>"));
    EXPECT_FALSE(name != ZUtf8StringRef::from_static("<init>"));
    EXPECT_TRUE(name != ZUtf8StringRef::from_static("<clinit>"));
    EXPECT_FALSE(name == ZUtf8StringRef::from_static("<clinit>"));
}

TEST(Utf8StringRefTest, EqualsZUtf8StringRefAndUtf8String) {
    Utf8String     owned("name");
    ZUtf8StringRef z = ZUtf8StringRef::from_static("name");

    EXPECT_TRUE(owned == z);
    EXPECT_TRUE(z == owned);
    EXPECT_FALSE(owned != z);
    EXPECT_FALSE(z != owned);
}

TEST(Utf8StringRefTest, EqualsZUtf8StringRefAndStringView) {
    ZUtf8StringRef   z = ZUtf8StringRef::from_static("name");
    std::string_view view("name");

    EXPECT_TRUE(z == view);
    EXPECT_TRUE(view == z);
    EXPECT_FALSE(z != view);
    EXPECT_FALSE(view != z);
}

TEST(Utf8StringRefTest, EqualsZUtf8StringRefSelfNoAmbiguity) {
    // (Utf8StringRef, ZUtf8StringRef) 自由重载引入后,Z==Z 曾在成员
    // operator==(const Utf8StringRef&) 与该自由重载间二义(C2593)，
    // 各胜一个实参。补 (Z, Z) 直接重载解歧;比较语义为逐字节内容比较,
    // 与字面量是否被编译器合并同址无关。
    const auto a1 = ZUtf8StringRef::from_static("name");
    const auto a2 = ZUtf8StringRef::from_static("name");
    const auto b  = ZUtf8StringRef::from_static("other");
    const auto n1 = ZUtf8StringRef::from_static(nullptr);
    const auto n2 = ZUtf8StringRef::from_static(nullptr);

    EXPECT_TRUE(a1 == a2);
    EXPECT_FALSE(a1 != a2);
    EXPECT_TRUE(a1 != b);
    EXPECT_FALSE(a1 == b);
    EXPECT_TRUE(a1 == a1);
    EXPECT_TRUE(n1 == n2);
    EXPECT_TRUE(n1 != a1);
}


// from_static 缓存治理（issue #229）：clear_static_cache 出口 + 容量上限后的
// 行为不变（未命中仅计算不缓存，返回值始终正确）。
TEST(ZUtf8StringRef, FromStaticCacheClearKeepsCorrectness) {
    auto before = ZUtf8StringRef::from_static("cache_clear_probe");
    EXPECT_STREQ(before.c_str(), "cache_clear_probe");
    EXPECT_EQ(before.byte_length(), 17);

    ZUtf8StringRef::clear_static_cache();

    // 清空后同一字面量再次构造，值仍正确（地址相同，重新入表）。
    auto after = ZUtf8StringRef::from_static("cache_clear_probe");
    EXPECT_STREQ(after.c_str(), "cache_clear_probe");
    EXPECT_EQ(after.byte_length(), 17);
    EXPECT_EQ(after.length(), 17);
}

// ============================================================================
// clone 分配计数回归（0.0.11）：钉死 clone() 单分配契约。
// 修前基线（探针实测）：每次 clone 双分配，默认构造先 new 1 字节缓冲、
// 随即 delete 再直配 byte_length+1，即 100 次 clone = 200 allocs / 1900 bytes；
// 修后应为 100 allocs / 1800 bytes（17 字节串每次恰一次 new[18]）。
// ============================================================================

TEST(Utf8StringTest, CloneSingleAllocation) {
    const Utf8String         s("clone_alloc_probe");   // 17 字节，非空直配路径
    const unsigned long long kIterations = 100;

    const auto count_before = g_probe_alloc_count.load(std::memory_order_relaxed);
    const auto bytes_before = g_probe_alloc_bytes.load(std::memory_order_relaxed);
    for (unsigned long long i = 0; i < kIterations; ++i) {
        auto c = s.clone();
        static_cast<void>(c);
    }
    const auto allocs = g_probe_alloc_count.load(std::memory_order_relaxed) - count_before;
    const auto bytes  = g_probe_alloc_bytes.load(std::memory_order_relaxed) - bytes_before;

    // 每次 clone 恰好 1 次 new[]：目标容量单分配，不容先 new 后 delete 的双分配回归。
    EXPECT_EQ(allocs, kIterations) << "clone x" << kIterations << " 分配次数=" << allocs;
    // 字节数同时钉死直配目标容量：每次 new[byte_length+1]，不多分配。
    EXPECT_EQ(bytes, kIterations * (s.byte_length() + 1))
        << "clone x" << kIterations << " 分配字节=" << bytes << "，期望=" << kIterations * (s.byte_length() + 1);
}

TEST(Utf8StringTest, CloneEmptySingleAllocation) {
    const Utf8String empty;
    const auto       count_before = g_probe_alloc_count.load(std::memory_order_relaxed);
    auto             c            = empty.clone();
    const auto       allocs       = g_probe_alloc_count.load(std::memory_order_relaxed) - count_before;

    EXPECT_TRUE(c.is_empty());
    EXPECT_EQ(allocs, 1ull) << "空串 clone 分配次数=" << allocs << "（走默认构造单分配路径）";
}

}   // namespace ca::str
