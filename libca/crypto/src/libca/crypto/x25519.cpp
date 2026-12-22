#include "libca/crypto/x25519.hpp"

#include "libca/crypto/crypto_util.hpp"
#include "libca/crypto/detail/curve25519.hpp"

#include <cstring>

namespace ca::crypto {

using namespace ca;
using namespace ca::core;
using namespace ca::crypto::detail;

namespace {

// RFC 7748 §5：decodeScalar25519 钳位 + decodeUCoordinate 屏蔽最高位，
// 再执行 Montgomery ladder（a24 = 121665）。
void x25519_scalarmult_impl(u8 out[X25519_KEY_SIZE], const u8 scalar[X25519_KEY_SIZE],
                            const u8 u[X25519_KEY_SIZE]) noexcept
{
    u8 k[X25519_KEY_SIZE];
    std::memcpy(k, scalar, X25519_KEY_SIZE);
    k[0] &= 248;
    k[31] &= 127;
    k[31] |= 64;

    Fe x1, x2, z2, x3, z3;
    fe_unpack(x1, u);  // 同时屏蔽最高位
    fe_1(x2);
    fe_0(z2);
    fe_copy(x3, x1);
    fe_1(z3);

    Fe a24 = {0xDB41, 1};  // 121665 = a24

    Fe a, aa, b, bb, e, c, d, da, cb, tmp;
    u32 swap = 0;
    for (int t = 254; t >= 0; --t) {
        const u32 bit = (k[t >> 3] >> (t & 7)) & 1u;
        swap ^= bit;
        fe_cswap(x2, x3, swap);
        fe_cswap(z2, z3, swap);
        swap = bit;

        fe_add(a, x2, z2);
        fe_sq(aa, a);
        fe_sub(b, x2, z2);
        fe_sq(bb, b);
        fe_sub(e, aa, bb);

        fe_add(c, x3, z3);
        fe_sub(d, x3, z3);
        fe_mul(da, d, a);
        fe_mul(cb, c, b);

        fe_add(tmp, da, cb);
        fe_sq(x3, tmp);
        fe_sub(tmp, da, cb);
        fe_sq(tmp, tmp);
        fe_mul(z3, x1, tmp);

        fe_mul(x2, aa, bb);
        fe_mul(tmp, e, a24);
        fe_add(tmp, aa, tmp);
        fe_mul(z2, e, tmp);
    }

    fe_cswap(x2, x3, swap);
    fe_cswap(z2, z3, swap);

    Fe zi, result;
    fe_inv(zi, z2);
    fe_mul(result, x2, zi);
    fe_pack(out, result);

    secure_zero(k, sizeof(k));
    secure_zero(x2, sizeof(x2));
    secure_zero(z2, sizeof(z2));
    secure_zero(x3, sizeof(x3));
    secure_zero(z3, sizeof(z3));
    secure_zero(zi, sizeof(zi));
    secure_zero(result, sizeof(result));
    secure_zero(a, sizeof(a));
    secure_zero(aa, sizeof(aa));
    secure_zero(b, sizeof(b));
    secure_zero(bb, sizeof(bb));
    secure_zero(e, sizeof(e));
    secure_zero(c, sizeof(c));
    secure_zero(d, sizeof(d));
    secure_zero(da, sizeof(da));
    secure_zero(cb, sizeof(cb));
    secure_zero(tmp, sizeof(tmp));
}

}  // namespace

Result<Bytes, CryptoError> x25519_scalarmult(ByteSlice scalar, ByteSlice u)
{
    if (scalar.size() != X25519_KEY_SIZE || u.size() != X25519_KEY_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    u8 out[X25519_KEY_SIZE] = {};
    x25519_scalarmult_impl(out, scalar.data(), u.data());
    return Ok(Bytes::copy_from_slice(out, sizeof(out)));
}

Result<Bytes, CryptoError> x25519_public_key(ByteSlice private_key)
{
    if (private_key.size() != X25519_KEY_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    u8 basepoint[X25519_KEY_SIZE] = {9};
    u8 out[X25519_KEY_SIZE] = {};
    x25519_scalarmult_impl(out, private_key.data(), basepoint);
    return Ok(Bytes::copy_from_slice(out, sizeof(out)));
}

Result<Bytes, CryptoError> x25519_shared_secret(ByteSlice private_key,
                                                ByteSlice peer_public_key)
{
    if (private_key.size() != X25519_KEY_SIZE || peer_public_key.size() != X25519_KEY_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    u8 out[X25519_KEY_SIZE] = {};
    x25519_scalarmult_impl(out, private_key.data(), peer_public_key.data());

    // 小阶点输入会产生全零共享密钥；按位或用常量时间检查并拒绝。
    u8 acc = 0;
    for (usize i = 0; i < X25519_KEY_SIZE; ++i)
        acc |= out[i];
    if (acc == 0) {
        secure_zero(out, sizeof(out));
        return Err(CryptoError::INVALID_ARGUMENT);
    }

    return Ok(Bytes::copy_from_slice(out, sizeof(out)));
}

}  // namespace ca::crypto
