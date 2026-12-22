#include "libca/crypto/ed25519.hpp"

#include "libca/crypto/crypto_util.hpp"
#include "libca/crypto/detail/curve25519.hpp"
#include "libca/crypto/sha512.hpp"

#include <cstring>

namespace ca::crypto {

using namespace ca;
using namespace ca::core;
using namespace ca::crypto::detail;

namespace {

// 群阶 L = 2^252 + 27742317777372353535851937790883648493（小端字节）。
constexpr i64 SCALAR_L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
};

struct EdPoint
{
    Fe X;
    Fe Y;
    Fe Z;
    Fe T;
};

// 扩展坐标（X:Y:Z:T）点加，pedersen/twisted Edwards 公式。
// 允许 p 与 q 别名：所有输入先落入临时变量，最后才写回 p。
void point_add(EdPoint& p, const EdPoint& q) noexcept
{
    Fe a, b, c, d, t, e, f, g, h;
    fe_sub(a, p.Y, p.X);
    fe_sub(t, q.Y, q.X);
    fe_mul(a, a, t);
    fe_add(b, p.X, p.Y);
    fe_add(t, q.X, q.Y);
    fe_mul(b, b, t);
    fe_mul(c, p.T, q.T);
    fe_mul(c, c, ED_D2);
    fe_mul(d, p.Z, q.Z);
    fe_add(d, d, d);
    fe_sub(e, b, a);
    fe_sub(f, d, c);
    fe_add(g, d, c);
    fe_add(h, b, a);
    fe_mul(p.X, e, f);
    fe_mul(p.Y, h, g);
    fe_mul(p.Z, g, f);
    fe_mul(p.T, e, h);
}

void point_cswap(EdPoint& p, EdPoint& q, u32 b) noexcept
{
    fe_cswap(p.X, q.X, b);
    fe_cswap(p.Y, q.Y, b);
    fe_cswap(p.Z, q.Z, b);
    fe_cswap(p.T, q.T, b);
}

// 标量乘法 out = [s]q；q 按值传入以允许 ladder 内的条件交换。
void point_scalarmult(EdPoint& out, EdPoint q, const u8 s[32]) noexcept
{
    EdPoint r;
    fe_0(r.X);
    fe_1(r.Y);
    fe_1(r.Z);
    fe_0(r.T);

    for (int i = 255; i >= 0; --i) {
        const u32 bit = (s[i >> 3] >> (i & 7)) & 1u;
        point_cswap(r, q, bit);
        point_add(q, r);
        point_add(r, r);
        point_cswap(r, q, bit);
    }
    out = r;
}

void point_scalarbase(EdPoint& out, const u8 s[32]) noexcept
{
    EdPoint base;
    fe_copy(base.X, ED_BASE_X);
    fe_copy(base.Y, ED_BASE_Y);
    fe_1(base.Z);
    fe_mul(base.T, base.X, base.Y);
    point_scalarmult(out, base, s);
}

void point_pack(u8 out[32], const EdPoint& p) noexcept
{
    Fe tx, ty, zi;
    fe_inv(zi, p.Z);
    fe_mul(tx, p.X, zi);
    fe_mul(ty, p.Y, zi);
    fe_pack(out, ty);
    out[31] ^= static_cast<u8>(fe_parity(tx) << 7);
}

// 解压公钥并取负：RFC 8032 验签等式需要 -A；返回 false 表示编码不是曲线上点。
bool point_unpack_neg(EdPoint& r, const u8 pk[32]) noexcept
{
    Fe t, chk, num, den, den2, den4, den6;
    fe_1(r.Z);
    fe_unpack(r.Y, pk);

    // 拒绝非规范 y 编码（y >= p）：重打包后必须与输入低 255 位逐字节一致。
    u8 y_encoded[32];
    fe_pack(y_encoded, r.Y);
    for (int i = 0; i < 31; ++i) {
        if (y_encoded[i] != pk[i])
            return false;
    }
    if (y_encoded[31] != static_cast<u8>(pk[31] & 0x7f))
        return false;

    fe_sq(num, r.Y);
    fe_mul(den, num, ED_D);
    fe_sub(num, num, r.Z);  // num = y^2 - 1
    fe_add(den, r.Z, den);  // den = 1 + d*y^2
    fe_sq(den2, den);
    fe_sq(den4, den2);
    fe_mul(den6, den4, den2);
    fe_mul(t, den6, num);
    fe_mul(t, t, den);
    fe_pow22523(t, t);
    fe_mul(t, t, num);
    fe_mul(t, t, den);
    fe_mul(t, t, den);
    fe_mul(r.X, t, den);
    fe_sq(chk, r.X);
    fe_mul(chk, chk, den);
    if (!fe_equal(chk, num))
        fe_mul(r.X, r.X, ED_SQRT_M1);
    fe_sq(chk, r.X);
    fe_mul(chk, chk, den);
    if (!fe_equal(chk, num))
        return false;
    if (fe_parity(r.X) == static_cast<int>(pk[31] >> 7))
        fe_sub(r.X, FE_ZERO, r.X);
    fe_mul(r.T, r.X, r.Y);
    return true;
}

// 64 字节小端数约减到模 L；x 允许基 256 的进位值，结果写入 r[32]。
void scalar_mod_l(u8 out[32], i64 x[64]) noexcept
{
    for (int i = 63; i >= 32; --i) {
        i64 carry = 0;
        for (int j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * SCALAR_L[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[i - 12] += carry;
        x[i] = 0;
    }

    i64 carry = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * SCALAR_L[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j)
        x[j] -= carry * SCALAR_L[j];
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        out[i] = static_cast<u8>(x[i] & 255);
    }
}

void reduce_scalar(u8 out[32], const u8 hash[64]) noexcept
{
    i64 x[64];
    for (int i = 0; i < 64; ++i)
        x[i] = hash[i];
    scalar_mod_l(out, x);
    secure_zero(x, sizeof(x));
}

bool scalar_less_than_l(const u8 scalar[32]) noexcept
{
    for (int i = 31; i >= 0; --i) {
        const u8 l = static_cast<u8>(SCALAR_L[i]);
        if (scalar[i] != l)
            return scalar[i] < l;
    }
    return false;
}

void expand_seed(const u8 seed[32], u8 scalar[32], u8 prefix[32]) noexcept
{
    u8 digest[64];
    SHA512 hash;
    hash.add(seed, ED25519_SEED_SIZE);
    hash.get_hash(digest);
    std::memcpy(scalar, digest, 32);
    std::memcpy(prefix, digest + 32, 32);
    scalar[0] &= 248;
    scalar[31] &= 127;
    scalar[31] |= 64;
    secure_zero(digest, sizeof(digest));
}

void hash_message(SHA512& hash, ByteSlice message)
{
    if (!message.empty())
        hash.add(message.data(), message.size());
}

}  // namespace

Result<Bytes, CryptoError> ed25519_public_key(ByteSlice seed)
{
    if (seed.size() != ED25519_SEED_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    u8 scalar[32], prefix[32];
    expand_seed(seed.data(), scalar, prefix);

    EdPoint pub;
    point_scalarbase(pub, scalar);
    u8 encoded[ED25519_PUBLIC_KEY_SIZE] = {};
    point_pack(encoded, pub);

    secure_zero(scalar, sizeof(scalar));
    secure_zero(prefix, sizeof(prefix));
    secure_zero(&pub, sizeof(pub));
    return Ok(Bytes::copy_from_slice(encoded, sizeof(encoded)));
}

Result<Bytes, CryptoError> ed25519_sign(ByteSlice seed, ByteSlice message)
{
    if (seed.size() != ED25519_SEED_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    u8 scalar[32], prefix[32];
    expand_seed(seed.data(), scalar, prefix);

    EdPoint pub_point;
    point_scalarbase(pub_point, scalar);
    u8 pub[ED25519_PUBLIC_KEY_SIZE] = {};
    point_pack(pub, pub_point);

    // r = SHA512(prefix || message) mod L；R = [r]B。
    u8 r_hash[64];
    {
        SHA512 hash;
        hash.add(prefix, sizeof(prefix));
        hash_message(hash, message);
        hash.get_hash(r_hash);
    }
    u8 r[32];
    reduce_scalar(r, r_hash);

    EdPoint r_point;
    point_scalarbase(r_point, r);
    u8 signature[ED25519_SIGNATURE_SIZE] = {};
    point_pack(signature, r_point);

    // k = SHA512(R || A || message) mod L；S = (r + k*a) mod L。
    u8 k_hash[64];
    {
        SHA512 hash;
        hash.add(signature, 32);
        hash.add(pub, sizeof(pub));
        hash_message(hash, message);
        hash.get_hash(k_hash);
    }
    u8 k[32];
    reduce_scalar(k, k_hash);

    i64 x[64] = {};
    for (int i = 0; i < 32; ++i)
        x[i] = r[i];
    for (int i = 0; i < 32; ++i)
        for (int j = 0; j < 32; ++j)
            x[i + j] += static_cast<i64>(k[i]) * static_cast<i64>(scalar[j]);
    scalar_mod_l(signature + 32, x);

    secure_zero(scalar, sizeof(scalar));
    secure_zero(prefix, sizeof(prefix));
    secure_zero(r_hash, sizeof(r_hash));
    secure_zero(k_hash, sizeof(k_hash));
    secure_zero(k, sizeof(k));
    secure_zero(r, sizeof(r));
    secure_zero(x, sizeof(x));
    secure_zero(&pub_point, sizeof(pub_point));
    secure_zero(&r_point, sizeof(r_point));

    return Ok(Bytes::copy_from_slice(signature, sizeof(signature)));
}

Result<bool, CryptoError> ed25519_verify(ByteSlice public_key, ByteSlice message,
                                         ByteSlice signature)
{
    if (public_key.size() != ED25519_PUBLIC_KEY_SIZE ||
        signature.size() != ED25519_SIGNATURE_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    const u8* pk = public_key.data();
    const u8* sig = signature.data();

    // 拒绝 S >= L（RFC 8032 §5.1.7 / 防签名延展性）。
    if (!scalar_less_than_l(sig + 32))
        return Ok(false);

    EdPoint neg_a;
    if (!point_unpack_neg(neg_a, pk))
        return Ok(false);

    u8 k_hash[64];
    {
        SHA512 hash;
        hash.add(sig, 32);
        hash.add(pk, ED25519_PUBLIC_KEY_SIZE);
        hash_message(hash, message);
        hash.get_hash(k_hash);
    }
    u8 k[32];
    reduce_scalar(k, k_hash);

    EdPoint lhs;
    point_scalarmult(lhs, neg_a, k);  // [k](-A)
    EdPoint sb;
    point_scalarbase(sb, sig + 32);   // [S]B
    point_add(lhs, sb);               // [S]B - [k]A

    u8 check[ED25519_PUBLIC_KEY_SIZE] = {};
    point_pack(check, lhs);
    const bool ok = constant_time_eq(ByteSlice(check, sizeof(check)), ByteSlice(sig, 32));

    secure_zero(k_hash, sizeof(k_hash));
    secure_zero(k, sizeof(k));
    secure_zero(check, sizeof(check));
    return Ok(ok);
}

}  // namespace ca::crypto
