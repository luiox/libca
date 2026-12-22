#include "libca/crypto/chacha20_poly1305.hpp"

#include "libca/crypto/chacha20.hpp"
#include "libca/crypto/crypto_util.hpp"
#include "libca/crypto/detail/poly1305_state.hpp"
#include "libca/crypto/poly1305.hpp"

#include <cstring>

namespace ca::crypto {

using namespace ca;
using namespace ca::core;

namespace {

// 由 ChaCha20 块函数（counter=0）生成 Poly1305 一次性密钥（RFC 8439 §2.6）。
Result<Bytes, CryptoError> poly1305_one_time_key(ByteSlice key, ByteSlice nonce)
{
    auto block = chacha20_block(key, 0, nonce);
    if (block.is_err())
        return Err(block.unwrap_err());
    return Ok(block.unwrap().slice(0, POLY1305_KEY_SIZE));
}

Result<Bytes, CryptoError> compute_tag(ByteSlice key, ByteSlice nonce, ByteSlice ciphertext,
                                       ByteSlice aad)
{
    auto otk_result = poly1305_one_time_key(key, nonce);
    if (otk_result.is_err())
        return Err(otk_result.unwrap_err());

    const Bytes otk = otk_result.unwrap();
    detail::Poly1305State mac(otk.as_ptr());
    mac.update(aad.data(), aad.size());
    mac.update_pad16(aad.size());
    mac.update(ciphertext.data(), ciphertext.size());
    mac.update_pad16(ciphertext.size());

    // 长度尾部：u64 little-endian 的 AAD 长度与密文长度（RFC 8439 §2.8）。
    u8 lengths[16];
    u64 aad_len = static_cast<u64>(aad.size());
    u64 ct_len = static_cast<u64>(ciphertext.size());
    for (int i = 0; i < 8; ++i) {
        lengths[i] = static_cast<u8>((aad_len >> (8 * i)) & 0xff);
        lengths[8 + i] = static_cast<u8>((ct_len >> (8 * i)) & 0xff);
    }
    mac.update(lengths, sizeof(lengths));

    u8 tag[CHACHA20_POLY1305_TAG_SIZE] = {};
    mac.finish(tag);
    return Ok(Bytes::copy_from_slice(tag, sizeof(tag)));
}

}  // namespace

Result<ChaCha20Poly1305Result, CryptoError> chacha20_poly1305_encrypt(
    ByteSlice key, ByteSlice nonce, ByteSlice plaintext, ByteSlice aad)
{
    if (key.size() != CHACHA20_POLY1305_KEY_SIZE || nonce.size() != CHACHA20_POLY1305_NONCE_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    auto ciphertext = chacha20_xor(key, 1, nonce, plaintext);
    if (ciphertext.is_err())
        return Err(ciphertext.unwrap_err());

    const Bytes cipher_bytes = ciphertext.unwrap();
    auto tag = compute_tag(key, nonce, ByteSlice(cipher_bytes.as_ptr(), cipher_bytes.len()), aad);
    if (tag.is_err())
        return Err(tag.unwrap_err());

    ChaCha20Poly1305Result result;
    result.ciphertext = cipher_bytes;
    result.tag = tag.unwrap();
    return Ok(result);
}

Result<Bytes, CryptoError> chacha20_poly1305_decrypt(ByteSlice key, ByteSlice nonce,
                                                     ByteSlice ciphertext, ByteSlice tag,
                                                     ByteSlice aad)
{
    if (key.size() != CHACHA20_POLY1305_KEY_SIZE || nonce.size() != CHACHA20_POLY1305_NONCE_SIZE ||
        tag.size() != CHACHA20_POLY1305_TAG_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    auto expected = compute_tag(key, nonce, ciphertext, aad);
    if (expected.is_err())
        return Err(expected.unwrap_err());

    const Bytes expected_bytes = expected.unwrap();
    if (!constant_time_eq(ByteSlice(expected_bytes.as_ptr(), expected_bytes.len()), tag))
        return Err(CryptoError::AUTHENTICATION_FAILED);

    return chacha20_xor(key, 1, nonce, ciphertext);
}

}  // namespace ca::crypto
