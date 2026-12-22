#pragma once

#include "crypto_error.hpp"

#include "libca/core/bytes.hpp"
#include "libca/core/result.hpp"

namespace ca::crypto {

constexpr ca::usize CHACHA20_POLY1305_KEY_SIZE = 32;
constexpr ca::usize CHACHA20_POLY1305_NONCE_SIZE = 12;
constexpr ca::usize CHACHA20_POLY1305_TAG_SIZE = 16;

/// @brief ChaCha20-Poly1305 认证加密结果：密文与认证标签分离返回。
struct ChaCha20Poly1305Result
{
    ca::core::Bytes ciphertext;  ///< 与明文等长的密文
    ca::core::Bytes tag;         ///< CHACHA20_POLY1305_TAG_SIZE 字节标签
};

/// @brief ChaCha20-Poly1305 认证加密（RFC 8439 §2.8）。
/// @param key CHACHA20_POLY1305_KEY_SIZE（32）字节密钥。
/// @param nonce CHACHA20_POLY1305_NONCE_SIZE（12）字节 nonce。
/// @param plaintext 任意长度明文。
/// @param aad 附加认证数据（不加密但参与认证），可为空。
/// @return 成功返回密文与 16 字节标签；key/nonce 长度非法返回 INVALID_ARGUMENT。
/// @note 内置实现、无外部依赖；Poly1305 使用一次性密钥，禁止重复 nonce+key。
///       设计与取舍见 doc:crypto-design-chacha20-poly1305。
ca::Result<ChaCha20Poly1305Result, CryptoError> chacha20_poly1305_encrypt(
    ca::core::ByteSlice key, ca::core::ByteSlice nonce, ca::core::ByteSlice plaintext,
    ca::core::ByteSlice aad);

/// @brief ChaCha20-Poly1305 认证解密（RFC 8439 §2.8）。
/// @param key CHACHA20_POLY1305_KEY_SIZE（32）字节密钥。
/// @param nonce CHACHA20_POLY1305_NONCE_SIZE（12）字节 nonce。
/// @param ciphertext 密文。
/// @param tag CHACHA20_POLY1305_TAG_SIZE（16）字节认证标签。
/// @param aad 附加认证数据，须与加密侧一致，可为空。
/// @return 成功返回明文；标签或 AAD 不匹配返回 AUTHENTICATION_FAILED；
///         key/nonce/tag 长度非法返回 INVALID_ARGUMENT。
/// @note 先在常量时间内校验标签，认证失败时不返回明文。
ca::Result<ca::core::Bytes, CryptoError> chacha20_poly1305_decrypt(
    ca::core::ByteSlice key, ca::core::ByteSlice nonce, ca::core::ByteSlice ciphertext,
    ca::core::ByteSlice tag, ca::core::ByteSlice aad);

}  // namespace ca::crypto
