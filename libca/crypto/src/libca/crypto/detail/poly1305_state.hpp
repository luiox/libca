#pragma once

#include "libca/crypto/crypto_util.hpp"

#include "libca/core/bytes.hpp"

#include <cstring>

namespace ca::crypto::detail {

// Poly1305 增量状态（RFC 8439 §2.5，26-bit limb 实现）。
// 一次性密钥语义由调用方保证；本类只做块累加与收尾，不做密钥派生。
class Poly1305State {
public:
    explicit Poly1305State(const ca::u8 key[32]) noexcept
    {
        r_[0] = load32(key + 0) & 0x3ffffffu;
        r_[1] = (load32(key + 3) >> 2) & 0x3ffff03u;
        r_[2] = (load32(key + 6) >> 4) & 0x3ffc0ffu;
        r_[3] = (load32(key + 9) >> 6) & 0x3f03fffu;
        r_[4] = (load32(key + 12) >> 8) & 0x00fffffu;

        s_[0] = load32(key + 16);
        s_[1] = load32(key + 20);
        s_[2] = load32(key + 24);
        s_[3] = load32(key + 28);

        for (int i = 0; i < 5; ++i)
            h_[i] = 0;
    }

    ~Poly1305State()
    {
        secure_zero(r_, sizeof(r_));
        secure_zero(h_, sizeof(h_));
        secure_zero(s_, sizeof(s_));
        secure_zero(buffer_, sizeof(buffer_));
    }

    Poly1305State(const Poly1305State&) = delete;
    Poly1305State& operator=(const Poly1305State&) = delete;

    void update(const ca::u8* data, ca::usize len) noexcept
    {
        if (len == 0)
            return;

        if (buffered_ > 0) {
            const ca::usize need = 16 - buffered_;
            const ca::usize take = len < need ? len : need;
            std::memcpy(buffer_ + buffered_, data, take);
            buffered_ += take;
            data += take;
            len -= take;
            if (buffered_ == 16) {
                process_block(buffer_, true);
                buffered_ = 0;
            }
        }

        while (len >= 16) {
            process_block(data, true);
            data += 16;
            len -= 16;
        }

        if (len > 0) {
            std::memcpy(buffer_, data, len);
            buffered_ = len;
        }
    }

    // 追加 16 字节对齐填充（pad16: (16 - len % 16) % 16 个 0）。
    void update_pad16(ca::usize data_len) noexcept
    {
        const ca::usize pad = (16 - (data_len & 15)) & 15;
        if (pad == 0)
            return;
        static constexpr ca::u8 kZeros[16] = {};
        update(kZeros, pad);
    }

    void finish(ca::u8 out[16]) noexcept
    {
        if (buffered_ > 0) {
            ca::u8 last[16] = {};
            std::memcpy(last, buffer_, buffered_);
            last[buffered_] = 1;  // 末块补 0x01 后按无隐式位处理
            process_block(last, false);
            buffered_ = 0;
        }

        ca::u32 h0 = h_[0], h1 = h_[1], h2 = h_[2], h3 = h_[3], h4 = h_[4];
        ca::u32 c;

        c = h1 >> 26;
        h1 &= 0x3ffffffu;
        h2 += c;
        c = h2 >> 26;
        h2 &= 0x3ffffffu;
        h3 += c;
        c = h3 >> 26;
        h3 &= 0x3ffffffu;
        h4 += c;
        c = h4 >> 26;
        h4 &= 0x3ffffffu;
        h0 += c * 5;
        c = h0 >> 26;
        h0 &= 0x3ffffffu;
        h1 += c;

        // 条件减去 p = 2^130 - 5，保证结果规范到 [0, p)。
        ca::u32 g0 = h0 + 5;
        c = g0 >> 26;
        g0 &= 0x3ffffffu;
        ca::u32 g1 = h1 + c;
        c = g1 >> 26;
        g1 &= 0x3ffffffu;
        ca::u32 g2 = h2 + c;
        c = g2 >> 26;
        g2 &= 0x3ffffffu;
        ca::u32 g3 = h3 + c;
        c = g3 >> 26;
        g3 &= 0x3ffffffu;
        ca::u32 g4 = h4 + c - (1u << 26);

        ca::u32 mask = (g4 >> 31) - 1u;
        g0 &= mask;
        g1 &= mask;
        g2 &= mask;
        g3 &= mask;
        g4 &= mask;
        mask = ~mask;
        h0 = (h0 & mask) | g0;
        h1 = (h1 & mask) | g1;
        h2 = (h2 & mask) | g2;
        h3 = (h3 & mask) | g3;
        h4 = (h4 & mask) | g4;

        // 128 位累加器 + s 模 2^128，小端序列化。
        const ca::u64 f0 = (static_cast<ca::u64>(h0) | (static_cast<ca::u64>(h1) << 26)) & 0xffffffffULL;
        const ca::u64 f1 = ((static_cast<ca::u64>(h1) >> 6) | (static_cast<ca::u64>(h2) << 20)) & 0xffffffffULL;
        const ca::u64 f2 = ((static_cast<ca::u64>(h2) >> 12) | (static_cast<ca::u64>(h3) << 14)) & 0xffffffffULL;
        const ca::u64 f3 = ((static_cast<ca::u64>(h3) >> 18) | (static_cast<ca::u64>(h4) << 8)) & 0xffffffffULL;

        ca::u64 t0 = f0 + s_[0];
        ca::u64 t1 = f1 + s_[1] + (t0 >> 32);
        ca::u64 t2 = f2 + s_[2] + (t1 >> 32);
        ca::u64 t3 = f3 + s_[3] + (t2 >> 32);

        store32(out + 0, static_cast<ca::u32>(t0));
        store32(out + 4, static_cast<ca::u32>(t1));
        store32(out + 8, static_cast<ca::u32>(t2));
        store32(out + 12, static_cast<ca::u32>(t3));
    }

private:
    static ca::u32 load32(const ca::u8* p) noexcept
    {
        return static_cast<ca::u32>(p[0]) |
               (static_cast<ca::u32>(p[1]) << 8) |
               (static_cast<ca::u32>(p[2]) << 16) |
               (static_cast<ca::u32>(p[3]) << 24);
    }

    static void store32(ca::u8* p, ca::u32 v) noexcept
    {
        p[0] = static_cast<ca::u8>(v & 0xff);
        p[1] = static_cast<ca::u8>((v >> 8) & 0xff);
        p[2] = static_cast<ca::u8>((v >> 16) & 0xff);
        p[3] = static_cast<ca::u8>((v >> 24) & 0xff);
    }

    // full_block=true 时补 2^128 隐式位（完整 16 字节块）；false 用于末块（已补 0x01）。
    void process_block(const ca::u8 block[16], bool full_block) noexcept
    {
        h_[0] += load32(block + 0) & 0x3ffffffu;
        h_[1] += (load32(block + 3) >> 2) & 0x3ffffffu;
        h_[2] += (load32(block + 6) >> 4) & 0x3ffffffu;
        h_[3] += (load32(block + 9) >> 6) & 0x3ffffffu;
        h_[4] += (load32(block + 12) >> 8) | (full_block ? (1u << 24) : 0u);

        const ca::u32 r0 = r_[0];
        const ca::u32 r1 = r_[1];
        const ca::u32 r2 = r_[2];
        const ca::u32 r3 = r_[3];
        const ca::u32 r4 = r_[4];
        const ca::u32 s1 = r1 * 5;
        const ca::u32 s2 = r2 * 5;
        const ca::u32 s3 = r3 * 5;
        const ca::u32 s4 = r4 * 5;

        ca::u64 d0 = static_cast<ca::u64>(h_[0]) * r0 +
                     static_cast<ca::u64>(h_[1]) * s4 +
                     static_cast<ca::u64>(h_[2]) * s3 +
                     static_cast<ca::u64>(h_[3]) * s2 +
                     static_cast<ca::u64>(h_[4]) * s1;
        ca::u64 d1 = static_cast<ca::u64>(h_[0]) * r1 +
                     static_cast<ca::u64>(h_[1]) * r0 +
                     static_cast<ca::u64>(h_[2]) * s4 +
                     static_cast<ca::u64>(h_[3]) * s3 +
                     static_cast<ca::u64>(h_[4]) * s2;
        ca::u64 d2 = static_cast<ca::u64>(h_[0]) * r2 +
                     static_cast<ca::u64>(h_[1]) * r1 +
                     static_cast<ca::u64>(h_[2]) * r0 +
                     static_cast<ca::u64>(h_[3]) * s4 +
                     static_cast<ca::u64>(h_[4]) * s3;
        ca::u64 d3 = static_cast<ca::u64>(h_[0]) * r3 +
                     static_cast<ca::u64>(h_[1]) * r2 +
                     static_cast<ca::u64>(h_[2]) * r1 +
                     static_cast<ca::u64>(h_[3]) * r0 +
                     static_cast<ca::u64>(h_[4]) * s4;
        ca::u64 d4 = static_cast<ca::u64>(h_[0]) * r4 +
                     static_cast<ca::u64>(h_[1]) * r3 +
                     static_cast<ca::u64>(h_[2]) * r2 +
                     static_cast<ca::u64>(h_[3]) * r1 +
                     static_cast<ca::u64>(h_[4]) * r0;

        ca::u32 c;
        c = static_cast<ca::u32>(d0 >> 26);
        h_[0] = static_cast<ca::u32>(d0) & 0x3ffffffu;
        d1 += c;
        c = static_cast<ca::u32>(d1 >> 26);
        h_[1] = static_cast<ca::u32>(d1) & 0x3ffffffu;
        d2 += c;
        c = static_cast<ca::u32>(d2 >> 26);
        h_[2] = static_cast<ca::u32>(d2) & 0x3ffffffu;
        d3 += c;
        c = static_cast<ca::u32>(d3 >> 26);
        h_[3] = static_cast<ca::u32>(d3) & 0x3ffffffu;
        d4 += c;
        c = static_cast<ca::u32>(d4 >> 26);
        h_[4] = static_cast<ca::u32>(d4) & 0x3ffffffu;
        h_[0] += c * 5;
        c = h_[0] >> 26;
        h_[0] &= 0x3ffffffu;
        h_[1] += c;
    }

    ca::u32 r_[5] = {};
    ca::u32 h_[5] = {};
    ca::u32 s_[4] = {};
    ca::u8 buffer_[16] = {};
    ca::usize buffered_ = 0;
};

}  // namespace ca::crypto::detail
