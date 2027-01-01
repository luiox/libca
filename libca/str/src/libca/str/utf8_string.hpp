/// @file utf8_string.hpp
/// @brief 不可变 UTF-8 字符串：拥有所有权的 Utf8String、非拥有视图 Utf8StringRef、码点迭代器 Utf8Iterator。
/// @author Canrad
/// @date 2026/05/31
/// @note 命名空间 ca::str，UTF-8 是唯一编码，按 u8 存储。
///       length() = 码点数（O(1)，构造时缓存）；byte_length() = 字节数；下标按码点访问是 O(n)。
///       比较/查找/前后缀按 UTF-8 字节序列，不做 Unicode 规范化。
///       选型：长期持有用 Utf8String；临时参数/切片用 Utf8StringRef；批量解析用 Utf8StringArena。

#pragma once

#include "libca/core/datatype.hpp"
#include "libca/core/result.hpp"
#include "libca/core/status.hpp"

#include "utf8_util.hpp"

#include <cstddef>
#include <functional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace ca::str {

// ============================================================================
// 前向声明
// ============================================================================

class Utf8String;
class Utf8Iterator;
class ZUtf8StringRef;


/// @brief 非拥有、不可变的 UTF-8 字符串视图（类似 Rust &str）。
/// @warning 不拥有数据，调用方须保证 data() 在视图使用期内有效。来自 Utf8String::ref()/slice()
///          的视图在原串销毁或移动后失效；来自 Utf8StringArena::intern() 的在 arena 销毁/clear() 后失效。
/// @note 不保证结尾 `\0`，故**不提供** c_str()（中段切片不能假设以 `\0` 结尾）。切片须落在码点边界。
class Utf8StringRef {
public:
    /// 空视图。
    Utf8StringRef() noexcept;

    /// @brief 从字节数据 + 码点数构造（不校验 UTF-8、不复制）。
    /// @param data UTF-8 字节指针  @param byte_length 字节长度  @param length 码点数
    Utf8StringRef(const u8* data, usize byte_length, usize length) noexcept;

    /// 从 Utf8String 构造视图（引用其内部数据）。
    Utf8StringRef(const Utf8String& str) noexcept;

    /// @brief 从 C 字符串构造视图。O(n) 计算码点数；空指针返回空视图。
    static Utf8StringRef from_cstr(const char* cstr) noexcept;
    /// @brief 从字节数据构造视图，不复制。cp_len 缺省时 O(n) 计算码点数。
    /// @warning 输入必须是合法 UTF-8；非法时码点数可能为 0，后续码点语义不再保证。调用方负责。
    static Utf8StringRef from_data(const u8* data, usize byte_len, usize cp_len = -1);

    /// @brief 从 std::string_view 构造视图，不复制。O(n) 计算码点数；空视图返回空视图。
    /// @warning 输入必须是合法 UTF-8；数据生命周期由调用方保证。
    static Utf8StringRef from_string_view(std::string_view sv) noexcept;

    /// 查找未命中 / 默认未知码点长度的哨兵值。
    static constexpr usize npos = usize(-1);

    // ---- 查询 ----

    // 码点个数（O(1)）
    usize length() const noexcept;

    // 字节长度（O(1)）
    usize byte_length() const noexcept;

    // 是否为空字符串
    bool is_empty() const noexcept;

    // 原始字节数据指针（非空终止）
    const u8* data() const noexcept;

    // ---- 标准库互操作（零拷贝） ----

    // 隐式转换为 std::string_view（零拷贝，不保证 \0 终止）
    operator std::string_view() const noexcept;

    // 不提供c_str的根本原因是 拿到原始的c风格字符串，如果UTF8字符串内部有\0，那么不能保证可用性，
    // 其次如果只为了方便提供一个const
    // char*版本的原始字符串，而且因为是ref，所以如果是别人字符串的中间切片的ref，也不能随意修改加\0
    // 所以c_str这种导出一个const char*的接口不能在0拷贝情况下存在
    // const char* c_str();

    // ---- 访问 ----

    // 按字节下标访问（O(1)），不进行边界检查
    u8 byte_at(usize index) const;

    // 按码点下标访问（O(n)），不进行边界检查
    u32 code_point_at(usize index) const;

    // ---- 切片（返回 Utf8StringRef，不分配内存） ----

    // 按字节区间 [byte_start, byte_end) 切片
    Utf8StringRef slice(usize byte_start, usize byte_end) const;

    // 按码点区间切片：从第 cp_start 个码点开始，取 cp_count 个码点
    Utf8StringRef slice_by_cp(usize cp_start, usize cp_count) const;

    // ---- 子串（返回 Utf8String，分配内存） ----

    // 按码点取子串：从第 cp_start 个码点开始，取 cp_count 个码点
    Utf8String substr(usize cp_start, usize cp_count) const;

    // ---- 前缀/后缀检查（字节级，O(n)）----

    bool starts_with(const Utf8StringRef& prefix) const noexcept;
    bool ends_with(const Utf8StringRef& suffix) const noexcept;

    // ---- 修剪（返回视图，不分配） ----

    Utf8StringRef trim() const noexcept;
    Utf8StringRef trim_start() const noexcept;
    Utf8StringRef trim_end() const noexcept;

    // ---- 拆分 ----

    std::vector<Utf8StringRef> split(const Utf8StringRef& delimiter) const;

    // ---- 大小写转换（返回 Utf8String，分配） ----

    Utf8String to_lower() const;
    Utf8String to_upper() const;

    // ---- 替换 ----

    Utf8String replace_all(const Utf8StringRef& from, const Utf8StringRef& to) const;

    // ---- 查找 ----

    // 查找子串首次出现的码点下标，未找到返回 npos
    usize index_of(const Utf8StringRef& needle) const noexcept;
    usize index_of(const Utf8StringRef& needle, usize start_cp) const noexcept;
    usize index_of(u32 code_point) const noexcept;
    usize index_of(u32 code_point, usize start_cp) const noexcept;

    // 是否包含子串
    bool contains(const Utf8StringRef& needle) const noexcept;

    // ---- 迭代器 ----

    Utf8Iterator begin() const noexcept;
    Utf8Iterator end() const noexcept;

    // ---- 比较 ----

    // 逐字节字典序比较
    int compare(const Utf8StringRef& other) const noexcept;
    int compare(const char* cstr) const noexcept;

    // 内容相等判断（逐字节比较）
    bool equals(const Utf8StringRef& other) const noexcept;
    bool equals(const char* cstr) const noexcept;

    bool operator==(const Utf8StringRef& other) const noexcept;
    bool operator==(const char* cstr) const noexcept;
    bool operator!=(const Utf8StringRef& other) const noexcept;
    bool operator!=(const char* cstr) const noexcept;

    // 创建标准库的字符串
    std::string to_std_string() const;

private:
    const u8* data_;
    usize     byte_length_;
    usize     length_;   // 码点个数
};


/// @brief 拥有所有权、不可变、内部以 `\0` 终止的 UTF-8 字符串。
/// @note 禁止隐式拷贝（须显式 clone()），可移动。保证结尾 `\0`，故提供 c_str()。
///       构造时校验 UTF-8 并缓存码点数。
class Utf8String {
public:
    // ---- 构造 / 析构 ----

    // 默认构造：空字符串
    Utf8String() noexcept;

    /// @brief 从字节数组复制构造并校验 UTF-8。@throw std::runtime_error 非法 UTF-8。
    Utf8String(const u8* data, usize byte_length);

    /// 从 C 字符串复制构造；空指针构造空字符串。
    explicit Utf8String(const char* cstr);

    // 拷贝构造（已删除，请使用 clone()）
    Utf8String(const Utf8String& other) = delete;

    // 移动构造
    Utf8String(Utf8String&& other) noexcept;

    // 析构
    ~Utf8String();

    // 拷贝赋值（已删除，请使用 clone()）
    Utf8String& operator=(const Utf8String& other) = delete;

    // 移动赋值
    Utf8String& operator=(Utf8String&& other) noexcept;

    /// 显式深拷贝（唯一的复制方式）。
    Utf8String clone() const;

    // ---- 工厂方法 ----

    /// 从 C 字符串构造；空指针或非法 UTF-8 返回空字符串（不抛）。
    /// @warning 非法 UTF-8 会被**静默吞掉**成空字符串，数据损坏与本来就是空串
    ///          无法区分。来源不可信时用 try_from_cstr（Result 错误通道）代替。
    static Utf8String from_cstr(const char* cstr) noexcept;
    /// @brief 从字节数据复制构造并校验 UTF-8。@throw std::runtime_error 非法 UTF-8。
    static Utf8String from_data(const u8* data, usize byte_len, usize cp_len = -1);
    /// @brief try_from_data 的 C 字符串版本：错误经 Result 传播，不抛异常、不吞错。
    /// @return 合法返回 Ok(Utf8String)；空指针返回 Ok(空串)；非法 UTF-8 返回
    ///         Err(Status{INVALID_ARGUMENT})。
    static ca::core::StatusResult<Utf8String> try_from_cstr(const char* cstr) noexcept;
    /// @brief from_data 的 Result 版本：错误经 Result 传播，不抛异常。
    /// @return 合法返回 Ok(Utf8String)；data 为空/nullptr 返回 Ok(空串)；
    ///         非法 UTF-8 返回 Err(Status{INVALID_ARGUMENT})。
    /// @note 与抛异常的 from_data 并存：前者适合异常不友好的边界（解析器入口、
    ///       FFI），后者适合异常风格调用点。二者校验口径一致。
    static ca::core::StatusResult<Utf8String> try_from_data(const u8* data, usize byte_len) noexcept;
    /// @brief 从字节数据复制构造，**不校验 UTF-8**，按原始字节保留。
    /// @details 码点数 length 取保守值 byte_length（上界），与
    ///          `Utf8StringArena::intern_raw` 语义一致。用于字节流载体（CSV 等不规定编码
    ///          的格式），调用方须自行确保字节在预期语义下使用，长度查询等行为可能不准。
    ///          **不应**用于需要按码点迭代的场景。
    static Utf8String from_data_unchecked(const u8* data, usize byte_len) noexcept;
    /// @brief 从单个码点构造。@throw std::runtime_error 非法码点。
    static Utf8String from_code_point(u32 cp);

    // ---- 查询 ----

    // 码点个数（O(1)）
    usize length() const noexcept;

    // 字节长度（O(1)）
    usize byte_length() const noexcept;

    // 是否为空字符串
    bool is_empty() const noexcept;

    // 原始字节数据指针（内部存储以 '\0' 结尾）
    const u8* data() const noexcept;

    // C 风格字符串（O(1)，内部已有 '\0' 终止符；moved-from 对象返回 nullptr）
    const char* c_str() const noexcept;

    /// @brief 显式转换为 std::string_view（零拷贝，内部 \0 终止符不计入长度）。
    /// @note Utf8String 的唯一隐式视图出口是 Utf8StringRef；到 string_view 走显式，
    ///       与 ZUtf8StringRef 同口径，双隐式出口会在重载调用点产生同级竞争路径。
    ///       传 string_view 形参可写 f(s.ref())（Ref 到 string_view 仍为隐式）。
    explicit operator std::string_view() const noexcept;

    // ---- 访问 ----

    // 按字节下标访问（O(1)），不进行边界检查
    u8 byte_at(usize index) const;

    // 按码点下标访问（O(n) 扫描），不进行边界检查
    u32 code_point_at(usize index) const;

    // ---- 视图 / 切片 ----

    // 获取整个字符串的 Utf8StringRef 视图
    Utf8StringRef ref() const noexcept;

    // 按字节区间 [byte_start, byte_end) 切片，返回非拥有视图
    Utf8StringRef slice(usize byte_start, usize byte_end) const;

    // 按码点区间切片：从第 cp_start 个码点开始，取 cp_count 个码点
    Utf8StringRef slice_by_cp(usize cp_start, usize cp_count) const;

    // ---- 迭代器 ----

    Utf8Iterator begin() const noexcept;
    Utf8Iterator end() const noexcept;

    // ---- 子串 ----

    // 按码点取子串：从第 cp_start 个码点开始，取 cp_count 个码点
    Utf8String substr(usize cp_start, usize cp_count) const;

    // ---- 前缀/后缀 ----

    bool starts_with(const Utf8StringRef& prefix) const noexcept;
    bool ends_with(const Utf8StringRef& suffix) const noexcept;

    // ---- 修剪 ----

    Utf8StringRef trim() const noexcept;
    Utf8StringRef trim_start() const noexcept;
    Utf8StringRef trim_end() const noexcept;

    // ---- 拆分 ----

    std::vector<Utf8StringRef> split(const Utf8StringRef& delimiter) const;

    // ---- 大小写转换 ----

    Utf8String to_lower() const;
    Utf8String to_upper() const;

    // ---- 替换 ----

    Utf8String replace_all(const Utf8StringRef& from, const Utf8StringRef& to) const;

    // ---- 查找 ----

    usize index_of(const Utf8StringRef& needle) const noexcept;
    usize index_of(const Utf8StringRef& needle, usize start_cp) const noexcept;
    usize index_of(u32 code_point) const noexcept;
    usize index_of(u32 code_point, usize start_cp) const noexcept;
    bool  contains(const Utf8StringRef& needle) const noexcept;

    // ---- 比较 ----

    int  compare(const Utf8StringRef& other) const noexcept;
    int  compare(const Utf8String& other) const noexcept;
    int  compare(const char* cstr) const noexcept;
    bool equals(const Utf8StringRef& other) const noexcept;
    bool equals(const char* cstr) const noexcept;
    bool operator==(const Utf8String& other) const noexcept;
    bool operator==(const Utf8StringRef& other) const noexcept;
    bool operator==(const char* cstr) const noexcept;
    bool operator!=(const Utf8String& other) const noexcept;
    bool operator!=(const Utf8StringRef& other) const noexcept;
    bool operator!=(const char* cstr) const noexcept;

    // 创建标准库的字符串
    std::string to_std_string() const;

private:
    u8*   data_;
    usize byte_length_;
    usize length_;   // 码点个数（缓存）

    // 内部初始化：从 src 复制 byte_len 字节，校验 UTF-8，计算码点个数
    void init(const u8* src, usize byte_len);

    // 内部：从已校验字节 + 已知码点数复制构造，跳过重复校验/计数。
    // 调用方须保证 data 为合法 UTF-8 且 cp_count 准确（如刚经 utf8_count_code_points 得到）。
    static Utf8String from_validated(const u8* data, usize byte_len, usize cp_count);

    // 延迟初始化构造标记：仅限内部直配路径（clone 等），跳过默认构造的缓冲分配。
    struct uninitialized_t {
        explicit uninitialized_t() = default;
    };

    // 内部：不分配缓冲的构造（data_ 置空）。调用方随后直配目标容量并填齐三个字段；
    // 中途抛异常（如 bad_alloc）时 data_ 保持 nullptr，析构 delete[] 空指针安全。
    // 仅新增私有成员函数，不引入数据成员/虚函数，API/ABI 兼容。
    explicit Utf8String(uninitialized_t) noexcept
        : data_(nullptr)
        , byte_length_(0)
        , length_(0) {}

    friend class Utf8StringBuilder;
};


/// @brief 构建 Utf8String 的可变构建器（追加写入，build() 校验并产出）。
/// @note **Provisional**：暴露可变缓冲/容量语义，下游暂勿写入公共接口。
///       按长度 append 接受未校验字节，非法直到 build() 才暴露。
class Utf8StringBuilder {
public:
    Utf8StringBuilder() noexcept;
    Utf8StringBuilder(Utf8StringBuilder&& other) noexcept;
    ~Utf8StringBuilder();

    Utf8StringBuilder& operator=(Utf8StringBuilder&& other) noexcept;

    Utf8StringBuilder(const Utf8StringBuilder&)            = delete;
    Utf8StringBuilder& operator=(const Utf8StringBuilder&) = delete;

    Utf8StringBuilder& append(const Utf8StringRef& str);
    Utf8StringBuilder& append(const Utf8String& str);
    Utf8StringBuilder& append(const char* cstr);
    /// @brief 追加指定长度的 char 字节序列，不要求以 NUL 结尾。
    Utf8StringBuilder& append(const char* data, usize byte_length);
    Utf8StringBuilder& append(const u8* data, usize byte_length);
    bool               append_code_point(u32 cp);

    void  reserve(usize byte_capacity);
    usize capacity() const noexcept;
    usize byte_length() const noexcept;
    bool  is_empty() const noexcept;
    void  clear() noexcept;

    Utf8String build() const;
    Utf8String build_or_empty() const noexcept;

private:
    u8*                    buffer_;
    usize                  byte_length_;
    usize                  capacity_;
    static constexpr usize DEFAULT_CAPACITY = 64;
    void                   grow(usize min_capacity);
};


/// @brief 前向迭代器，解引用得到 u32 码点，O(1) 步进。配合范围 for 使用。
class Utf8Iterator {
public:
    using iterator_category = std::forward_iterator_tag;
    using value_type        = u32;
    using difference_type   = std::ptrdiff_t;
    using pointer           = const u32*;
    using reference         = u32;

    Utf8Iterator() noexcept
        : pos_(nullptr)
        , end_(nullptr) {}
    Utf8Iterator(const u8* pos, const u8* end) noexcept
        : pos_(pos)
        , end_(end) {}

    u32 operator*() const noexcept { return utf8_decode_code_point(pos_); }

    Utf8Iterator& operator++() noexcept {
        // 步进后钳制到 end_：截断/非规范输入（如尾字节声称多字节但已到末尾）
        // 会让 pos_ 越过 end_，导致 range-for 不终止与越界解码。安全版本按
        // 单字节回退步进，配合钳制保证有界收敛。
        pos_ += utf8_code_point_bytes_safe(*pos_);
        if (pos_ > end_)
            pos_ = end_;
        return *this;
    }

    Utf8Iterator operator++(int) noexcept {
        Utf8Iterator tmp = *this;
        pos_ += utf8_code_point_bytes_safe(*pos_);
        if (pos_ > end_)
            pos_ = end_;
        return tmp;
    }

    bool operator==(const Utf8Iterator& other) const noexcept { return pos_ == other.pos_; }

    bool operator!=(const Utf8Iterator& other) const noexcept { return pos_ != other.pos_; }

    const u8* byte_ptr() const noexcept { return pos_; }

private:
    const u8* pos_;
    const u8* end_;
};


// ============================================================================
// 非成员比较运算符（对称比较）
// ============================================================================

/// @brief 提供 `Utf8StringRef == Utf8String` 的对称相等比较。
bool operator==(const Utf8StringRef& lhs, const Utf8String& rhs) noexcept;
/// @brief 提供 `Utf8StringRef != Utf8String` 的对称不等比较。
bool operator!=(const Utf8StringRef& lhs, const Utf8String& rhs) noexcept;
/// @brief 提供 `Utf8StringRef == std::string_view` 的对称相等比较（逐字节，不校验 UTF-8）。
bool operator==(const Utf8StringRef& lhs, std::string_view rhs) noexcept;
/// @brief 提供 `Utf8StringRef != std::string_view` 的对称不等比较。
bool operator!=(const Utf8StringRef& lhs, std::string_view rhs) noexcept;
/// @brief 提供 `std::string_view == Utf8StringRef` 的对称相等比较。
bool operator==(std::string_view lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `std::string_view != Utf8StringRef` 的对称不等比较。
bool operator!=(std::string_view lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较两个视图；`Utf8String` 可隐式转为视图参与比较。
bool operator<(const Utf8StringRef& lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较两个视图；`Utf8String` 可隐式转为视图参与比较。
bool operator>(const Utf8StringRef& lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较两个视图；`Utf8String` 可隐式转为视图参与比较。
bool operator<=(const Utf8StringRef& lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较两个视图；`Utf8String` 可隐式转为视图参与比较。
bool operator>=(const Utf8StringRef& lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较视图和 C 字符串；空指针按空串处理。
bool operator<(const Utf8StringRef& lhs, const char* rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较视图和 C 字符串；空指针按空串处理。
bool operator>(const Utf8StringRef& lhs, const char* rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较视图和 C 字符串；空指针按空串处理。
bool operator<=(const Utf8StringRef& lhs, const char* rhs) noexcept;
/// @brief 按 UTF-8 字节字典序比较视图和 C 字符串；空指针按空串处理。
bool operator>=(const Utf8StringRef& lhs, const char* rhs) noexcept;
/// @brief 提供 `const char* == Utf8StringRef` 的对称相等比较；空指针按空串处理。
bool operator==(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* != Utf8StringRef` 的对称不等比较；空指针按空串处理。
bool operator!=(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* < Utf8StringRef` 的对称字典序比较；空指针按空串处理。
bool operator<(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* > Utf8StringRef` 的对称字典序比较；空指针按空串处理。
bool operator>(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* <= Utf8StringRef` 的对称字典序比较；空指针按空串处理。
bool operator<=(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* >= Utf8StringRef` 的对称字典序比较；空指针按空串处理。
bool operator>=(const char* lhs, const Utf8StringRef& rhs) noexcept;
/// @brief 提供 `const char* == Utf8String` 的对称相等比较；空指针按空串处理。
bool operator==(const char* lhs, const Utf8String& rhs) noexcept;
/// @brief 提供 `const char* != Utf8String` 的对称不等比较；空指针按空串处理。
bool operator!=(const char* lhs, const Utf8String& rhs) noexcept;
bool operator==(const char* lhs, const ZUtf8StringRef& rhs) noexcept;
bool operator!=(const char* lhs, const ZUtf8StringRef& rhs) noexcept;

/// 按分隔符拆分为视图列表
std::vector<Utf8StringRef> split(const Utf8StringRef& str, const Utf8StringRef& delimiter);

/// 用分隔符连接多个字符串
Utf8String join(const std::vector<Utf8StringRef>& parts, const Utf8StringRef& separator);

/// 流输出
std::ostream& operator<<(std::ostream& os, const Utf8StringRef& s);
std::ostream& operator<<(std::ostream& os, const Utf8String& s);

/// @brief 零结尾 UTF-8 字符串视图：保证 `\0` 终止、零拷贝、可做字面量缓存。
/// @note **Provisional**：专为字面量/全局常量设计，只有 from_static() 吃全局缓存表。
///       实例应做成 static / 全局变量，避免重复计算码点。
///       解决了"字面量既不必分配(Utf8String)、又不能丢 `\0` 保证(Utf8StringRef)"的两难。
/// @warning from_std_string() 的视图依赖传入 std::string 的生命周期；
///          from_static() 按 const char* 地址缓存，依赖字面量地址稳定（不保证跨串去重）。
class ZUtf8StringRef {
public:
    /// @brief 从 C 字符串构造（仅建议字面量/全局常量）。命中全局缓存表优化；不保证去重。
    /// @note 缓存命中走读锁（shared_mutex），多线程热路径不串行化；缓存条目有上限
    ///       （超出后仅计算不缓存），并可用 clear_static_cache() 整体清空。
    static ZUtf8StringRef from_static(const char* cstr);

    /// @brief 清空 from_static 的全局缓存表（测试或内存压力时使用）。
    static void clear_static_cache();

    /// 从 Utf8String 转换（其保证末尾 `\0`）。
    static ZUtf8StringRef from_utf8_string(const Utf8String& s);

    /// @brief 从 std::string 转换。@warning 视图寿命受该 std::string 约束，调用方自负。
    static ZUtf8StringRef from_std_string(const std::string& s);

    // 不提供从普通 Utf8StringRef 的隐式转换，防止传入不保证 \0 的视图

    const u8* data() const { return data_; }
    usize     byte_length() const { return byte_length_; }
    usize     length() const { return cp_length_; }
    // 安全，保证 \0；空句柄（from_static(nullptr)）返回 nullptr
    const char*   c_str() const { return reinterpret_cast<const char*>(data_); }
    Utf8StringRef ref() const noexcept;
                  operator Utf8StringRef() const noexcept;
    /// @brief 显式转换为 std::string_view，避免与 Utf8StringRef 的隐式转换产生二义。
    explicit operator std::string_view() const noexcept {
        // nullptr 传给 string_view(const CharT*, n) 是 UB（即便 n==0），空句柄须回落默认构造。
        return data_ ? std::string_view(reinterpret_cast<const char*>(data_),
                                        static_cast<std::string_view::size_type>(byte_length_))
                     : std::string_view{};
    }

    int  compare(const Utf8StringRef& other) const noexcept;
    int  compare(const char* cstr) const noexcept;
    bool equals(const Utf8StringRef& other) const noexcept;
    bool equals(const char* cstr) const noexcept;
    bool operator==(const Utf8StringRef& other) const noexcept;
    bool operator==(const char* cstr) const noexcept;
    bool operator!=(const Utf8StringRef& other) const noexcept;
    bool operator!=(const char* cstr) const noexcept;

private:
    const u8* data_;
    usize     byte_length_;
    usize     cp_length_;

    ZUtf8StringRef(const u8* d, usize bl, usize cl)
        : data_(d)
        , byte_length_(bl)
        , cp_length_(cl) {}
};

/// @brief `Utf8StringRef == ZUtf8StringRef` 的直接重载。
///
/// ZUtf8StringRef 可隐式转 Utf8StringRef；本重载让右侧类型直接匹配，避免
/// 与其它视图比较路径发生二义（C2593）。
bool operator==(const Utf8StringRef& lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief `Utf8StringRef != ZUtf8StringRef` 的直接重载（同上，解除二义）。
bool operator!=(const Utf8StringRef& lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief 提供 Utf8String 与 ZUtf8StringRef 的直接相等比较。
bool operator==(const Utf8String& lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief 提供 Utf8String 与 ZUtf8StringRef 的直接不等比较。
bool operator!=(const Utf8String& lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief 提供 ZUtf8StringRef 与 Utf8String 的反向相等比较。
bool operator==(const ZUtf8StringRef& lhs, const Utf8String& rhs) noexcept;
/// @brief 提供 ZUtf8StringRef 与 Utf8String 的反向不等比较。
bool operator!=(const ZUtf8StringRef& lhs, const Utf8String& rhs) noexcept;
/// @brief 提供 ZUtf8StringRef 与 std::string_view 的直接相等比较。
bool operator==(const ZUtf8StringRef& lhs, std::string_view rhs) noexcept;
/// @brief 提供 ZUtf8StringRef 与 std::string_view 的直接不等比较。
bool operator!=(const ZUtf8StringRef& lhs, std::string_view rhs) noexcept;
/// @brief 提供 std::string_view 与 ZUtf8StringRef 的反向相等比较。
bool operator==(std::string_view lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief 提供 std::string_view 与 ZUtf8StringRef 的反向不等比较。
bool operator!=(std::string_view lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief `ZUtf8StringRef == ZUtf8StringRef` 的直接重载。
///
/// 成员 operator==(const Utf8StringRef&) 左实参精确、右实参需转换；非成员
/// (Utf8StringRef, ZUtf8StringRef) 恰好相反，二者对 Z==Z 各胜一个实参互不
/// 相让（C2593）。本重载两侧精确匹配解歧，比较语义为逐字节内容比较。
bool operator==(const ZUtf8StringRef& lhs, const ZUtf8StringRef& rhs) noexcept;
/// @brief `ZUtf8StringRef != ZUtf8StringRef` 的直接重载（同上，解二义）。
bool operator!=(const ZUtf8StringRef& lhs, const ZUtf8StringRef& rhs) noexcept;


}   // namespace ca::str


// ============================================================================
// std::hash 特化
// ============================================================================

namespace std {

template<>
struct hash<ca::str::Utf8String> {
    size_t operator()(const ca::str::Utf8String& s) const noexcept;
};

template<>
struct hash<ca::str::Utf8StringRef> {
    size_t operator()(const ca::str::Utf8StringRef& s) const noexcept;
};

}   // namespace std
