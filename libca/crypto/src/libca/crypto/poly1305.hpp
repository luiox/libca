#pragma once

#include "crypto_error.hpp"

#include "libca/core/bytes.hpp"
#include "libca/core/result.hpp"

namespace ca::crypto {

constexpr ca::usize POLY1305_KEY_SIZE = 32;
constexpr ca::usize POLY1305_TAG_SIZE = 16;

/// @brief 计算 Poly1305 一次性消息认证码（RFC 8439 §2.5）。
/// @param key 32 字节一次性密钥（r||s），同一密钥不得复用认证多条消息。
/// @param message 待认证消息，任意长度。
/// @return 成功返回 POLY1305_TAG_SIZE（16）字节标签；
///         key 长度不是 32 返回 INVALID_ARGUMENT。
/// @note 标签比较需用 constant_time_eq，避免时序侧信道；本函数只生成标签不校验。
///       设计与取舍见 doc:crypto-design-chacha20-poly1305。
ca::Result<ca::core::Bytes, CryptoError> poly1305_mac(ca::core::ByteSlice key,
                                                      ca::core::ByteSlice message);

}  // namespace ca::crypto
