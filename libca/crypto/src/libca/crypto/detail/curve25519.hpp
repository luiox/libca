#pragma once

#include "libca/core/bytes.hpp"

namespace ca::crypto::detail {

// Curve25519/Ed25519 共用域算术（GF(2^255 - 19)）。
// 表示：16 个 16-bit 有符号 limb（base 2^16），与 TweetNaCl 口径一致；
// 只用 64-bit 整数中间量，不依赖 __int128，MSVC/GCC/嵌入式 C 均可平移植。
// 本文件是模块内部实现，不属于公开 API。

using Fe = ca::i64[16];

inline const Fe FE_ZERO = {0};
inline const Fe FE_ONE = {1};

// Ed25519 曲线常量：d = -121665 / 121666，2d，基点 X/Y，sqrt(-1)。
inline const Fe ED_D = {
    0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
    0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203,
};
inline const Fe ED_D2 = {
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406,
};
inline const Fe ED_BASE_X = {
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169,
};
inline const Fe ED_BASE_Y = {
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
};
inline const Fe ED_SQRT_M1 = {
    0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
    0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83,
};

inline void fe_copy(Fe o, const Fe a) noexcept
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i];
}

inline void fe_0(Fe o) noexcept
{
    for (int i = 0; i < 16; ++i)
        o[i] = 0;
}

inline void fe_1(Fe o) noexcept
{
    fe_0(o);
    o[0] = 1;
}

// 带偏置计算进位，允许输入 limb 为负：o[i] 先加 2^16 使 c = floor/2^16，
// 再用 c - 1 作为真实进位，最后 limb 落回 [0, 2^16)。
inline void fe_carry(Fe o) noexcept
{
    for (int i = 0; i < 16; ++i) {
        o[i] += 65536;
        ca::i64 c = o[i] >> 16;
        if (i < 15)
            o[i + 1] += c - 1;
        else
            o[0] += 38 * (c - 1);  // 2^256 ≡ 38 (mod p)
        o[i] -= c * 65536;
    }
}

inline void fe_add(Fe o, const Fe a, const Fe b) noexcept
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] + b[i];
}

inline void fe_sub(Fe o, const Fe a, const Fe b) noexcept
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] - b[i];
}

// o = a * b；允许 o 与 a/b 别名（先累计乘积再写回）。
inline void fe_mul(Fe o, const Fe a, const Fe b) noexcept
{
    ca::i64 t[31] = {};
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j)
            t[i + j] += a[i] * b[j];
    // 2^256 ≡ 38，t[16..30] 折回低 15 个 limb；t[15] 仍属有效低位。
    for (int i = 0; i < 15; ++i)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i)
        o[i] = t[i];
    fe_carry(o);
    fe_carry(o);
}

inline void fe_sq(Fe o, const Fe a) noexcept
{
    fe_mul(o, a, a);
}

// 条件交换（b = 0/1）；mask 构造避免分支。
inline void fe_sel(Fe p, Fe q, int b) noexcept
{
    ca::i64 c = ~(static_cast<ca::i64>(b) - 1);
    for (int i = 0; i < 16; ++i) {
        ca::i64 t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

inline void fe_cswap(Fe p, Fe q, ca::u32 b) noexcept
{
    fe_sel(p, q, static_cast<int>(b & 1u));
}

// 序列化为 32 字节小端规范编码（0 <= 值 < p）。
inline void fe_pack(ca::u8 out[32], const Fe n) noexcept
{
    Fe t, m;
    fe_copy(t, n);
    fe_carry(t);
    fe_carry(t);
    fe_carry(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        ca::i64 b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        fe_sel(t, m, static_cast<int>(1 - b));
    }
    for (int i = 0; i < 16; ++i) {
        out[2 * i] = static_cast<ca::u8>(t[i] & 0xff);
        out[2 * i + 1] = static_cast<ca::u8>((t[i] >> 8) & 0xff);
    }
}

// 32 字节小端解码；忽略最高位（X25519 u 坐标屏蔽 / Ed25519 y 符号位分离）。
inline void fe_unpack(Fe o, const ca::u8 in[32]) noexcept
{
    for (int i = 0; i < 16; ++i)
        o[i] = in[2 * i] + (static_cast<ca::i64>(in[2 * i + 1]) * 256);
    o[15] &= 0x7fff;
}

// o = a^(p - 2)，即域逆元。
inline void fe_inv(Fe o, const Fe a) noexcept
{
    Fe c;
    fe_copy(c, a);
    for (int i = 253; i >= 0; --i) {
        fe_sq(c, c);
        if (i != 2 && i != 4)
            fe_mul(c, c, a);
    }
    fe_copy(o, c);
}

// o = a^((p - 5) / 8)，用于 Ed25519 解压时求平方根。
inline void fe_pow22523(Fe o, const Fe a) noexcept
{
    Fe c;
    fe_copy(c, a);
    for (int i = 250; i >= 0; --i) {
        fe_sq(c, c);
        if (i != 1)
            fe_mul(c, c, a);
    }
    fe_copy(o, c);
}

inline bool fe_equal(const Fe a, const Fe b) noexcept
{
    ca::u8 pa[32], pb[32];
    fe_pack(pa, a);
    fe_pack(pb, b);
    ca::u8 diff = 0;
    for (int i = 0; i < 32; ++i)
        diff |= static_cast<ca::u8>(pa[i] ^ pb[i]);
    return diff == 0;
}

// 规范编码的最低位（Ed25519 压缩点符号位）。
inline int fe_parity(const Fe a) noexcept
{
    ca::u8 packed[32];
    fe_pack(packed, a);
    return packed[0] & 1;
}

}  // namespace ca::crypto::detail
