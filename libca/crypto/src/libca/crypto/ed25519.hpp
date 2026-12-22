#pragma once

#include "crypto_error.hpp"

#include "libca/core/bytes.hpp"
#include "libca/core/result.hpp"

namespace ca::crypto {

constexpr ca::usize ED25519_SEED_SIZE = 32;
constexpr ca::usize ED25519_PUBLIC_KEY_SIZE = 32;
constexpr ca::usize ED25519_SIGNATURE_SIZE = 64;

/// @brief 由 32 字节种子派生 Ed25519 公钥（RFC 8032 §5.1.5）。
/// @param seed 32 字节私钥种子。
/// @return 成功返回 32 字节公钥；seed 长度非法返回 INVALID_ARGUMENT。
/// @note 设计与取舍见 doc:crypto-design-ed25519。
ca::Result<ca::core::Bytes, CryptoError> ed25519_public_key(ca::core::ByteSlice seed);

/// @brief 计算 Ed25519 确定性签名（RFC 8032 §5.1.6）。
/// @param seed 32 字节私钥种子。
/// @param message 待签名消息，任意长度。
/// @return 成功返回 64 字节签名（R||S）；seed 长度非法返回 INVALID_ARGUMENT。
ca::Result<ca::core::Bytes, CryptoError> ed25519_sign(ca::core::ByteSlice seed,
                                                      ca::core::ByteSlice message);

/// @brief 校验 Ed25519 签名（RFC 8032 §5.1.7）。
/// @param public_key 32 字节公钥。
/// @param message 原始消息，任意长度。
/// @param signature 64 字节签名（R||S）。
/// @return 成功返回 true 表示签名有效；签名或公钥不合法返回 false；
///         public_key/signature 长度非法返回 INVALID_ARGUMENT。
/// @note 校验前检查 S < 群阶 L，拒绝 non-canonical S（防签名延展性）；
///       公钥无法解码为曲线点时按验签失败处理（false）。
ca::Result<bool, CryptoError> ed25519_verify(ca::core::ByteSlice public_key,
                                             ca::core::ByteSlice message,
                                             ca::core::ByteSlice signature);

}  // namespace ca::crypto
