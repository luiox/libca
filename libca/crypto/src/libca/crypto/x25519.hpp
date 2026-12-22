#pragma once

#include "crypto_error.hpp"

#include "libca/core/bytes.hpp"
#include "libca/core/result.hpp"

namespace ca::crypto {

constexpr ca::usize X25519_KEY_SIZE = 32;

/// @brief RFC 7748 X25519 原始标量乘法 X25519(scalar, u)。
/// @param scalar 32 字节标量；按 RFC 7748 钳位后参与计算（不要求调用方预钳位）。
/// @param u 32 字节 u 坐标小端编码；最高位按规范屏蔽，非规范值按模 p 处理。
/// @return 成功返回 32 字节小端结果；任一参数不是 32 字节返回 INVALID_ARGUMENT。
/// @note 本函数不做全零结果拒绝；协议层密钥交换应使用 x25519_shared_secret。
///       设计与取舍见 doc:crypto-design-x25519。
ca::Result<ca::core::Bytes, CryptoError> x25519_scalarmult(ca::core::ByteSlice scalar,
                                                           ca::core::ByteSlice u);

/// @brief 由 32 字节私钥计算 X25519 公钥（u = 9 的基点标量乘法）。
/// @param private_key 32 字节私钥。
/// @return 成功返回 32 字节公钥；长度非法返回 INVALID_ARGUMENT。
ca::Result<ca::core::Bytes, CryptoError> x25519_public_key(ca::core::ByteSlice private_key);

/// @brief 计算 X25519 共享密钥并拒绝全零输出。
/// @param private_key 32 字节己方私钥。
/// @param peer_public_key 32 字节对端公钥。
/// @return 成功返回 32 字节共享密钥；长度非法或结果为全零（小阶点输入）返回
///         INVALID_ARGUMENT。
ca::Result<ca::core::Bytes, CryptoError> x25519_shared_secret(
    ca::core::ByteSlice private_key, ca::core::ByteSlice peer_public_key);

}  // namespace ca::crypto
