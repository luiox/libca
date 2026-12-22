#include <gtest/gtest.h>

#include "libca/crypto/ed25519.hpp"
#include "libca/crypto/hex.hpp"

#include <string>

using namespace ca::crypto;
using namespace ca::core;

namespace {

Bytes hex_bytes(const std::string& text)
{
    auto decoded = hex_decode(text);
    EXPECT_TRUE(decoded.is_ok());
    if (decoded.is_err())
        return {};
    return decoded.unwrap();
}

ByteSlice view(const Bytes& data)
{
    return ByteSlice(data.as_ptr(), data.len());
}

ByteSlice text_view(const std::string& text)
{
    return ByteSlice(reinterpret_cast<const ca::u8*>(text.data()), text.size());
}

std::string hex(const Bytes& data)
{
    return hex_encode(view(data));
}

struct Ed25519Vector
{
    const char* seed;
    const char* public_key;
    const char* message_hex;
    const char* signature;
};

Bytes from_hex_allow_empty(const char* text)
{
    const std::string hex_text = text ? text : "";
    if (hex_text.empty())
        return {};
    return hex_bytes(hex_text);
}

}  // namespace

TEST(Ed25519Test, Rfc8032TestVectors)
{
    const Ed25519Vector vectors[] = {
        {
            "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
            "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
            "",
            "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
        },
        {
            "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
            "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
            "72",
            "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
            "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
        },
        {
            "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
            "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025",
            "af82",
            "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
            "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a",
        },
    };

    for (const Ed25519Vector& v : vectors) {
        SCOPED_TRACE(v.seed);
        const Bytes seed = hex_bytes(v.seed);
        const Bytes expected_pub = hex_bytes(v.public_key);
        const Bytes expected_sig = hex_bytes(v.signature);
        const Bytes message = from_hex_allow_empty(v.message_hex);

        auto pub = ed25519_public_key(view(seed));
        ASSERT_TRUE(pub.is_ok());
        EXPECT_EQ(hex(pub.unwrap()), v.public_key);

        auto sig = ed25519_sign(view(seed), view(message));
        ASSERT_TRUE(sig.is_ok());
        EXPECT_EQ(hex(sig.unwrap()), v.signature);

        auto verified = ed25519_verify(view(expected_pub), view(message), view(expected_sig));
        ASSERT_TRUE(verified.is_ok());
        EXPECT_TRUE(verified.unwrap());
    }
}

TEST(Ed25519Test, RejectsTamperedMessageSignatureAndPublicKey)
{
    const Bytes seed =
        hex_bytes("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb");
    const Bytes public_key =
        hex_bytes("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const std::string message = "ed25519 test message";

    auto sig_result = ed25519_sign(view(seed), text_view(message));
    ASSERT_TRUE(sig_result.is_ok());
    const Bytes sig = sig_result.unwrap();

    auto ok = ed25519_verify(view(public_key), text_view(message), view(sig));
    ASSERT_TRUE(ok.is_ok());
    EXPECT_TRUE(ok.unwrap());

    auto bad_message = ed25519_verify(view(public_key), text_view(message + "!"), view(sig));
    ASSERT_TRUE(bad_message.is_ok());
    EXPECT_FALSE(bad_message.unwrap());

    BytesMut bad_sig_buf = BytesMut::with_capacity(sig.len());
    bad_sig_buf.put_slice(sig.as_ptr(), sig.len());
    bad_sig_buf.as_mut_ptr()[0] ^= 0x01;
    const Bytes bad_sig = bad_sig_buf.freeze();
    auto bad_sig_result = ed25519_verify(view(public_key), text_view(message), view(bad_sig));
    ASSERT_TRUE(bad_sig_result.is_ok());
    EXPECT_FALSE(bad_sig_result.unwrap());

    // y = 2 的压缩编码不是曲线点，按验签失败处理。
    const Bytes malformed_pub = hex_bytes(
        "0200000000000000000000000000000000000000000000000000000000000000");
    auto malformed = ed25519_verify(view(malformed_pub), text_view(message), view(sig));
    ASSERT_TRUE(malformed.is_ok());
    EXPECT_FALSE(malformed.unwrap());
}

TEST(Ed25519Test, RejectsNonCanonicalS)
{
    const Bytes pub =
        hex_bytes("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const Bytes message;
    // RFC 8032 TEST 1 的 S 加上群阶 L（仍 < 2^256）；S >= L 必须拒绝。
    const Bytes malleated_sig = hex_bytes(
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
        "4c8c7872aa064e049dbb3013fbf29380d25bf5f0595bbe24655141438e7a101b");

    auto verified = ed25519_verify(view(pub), view(message), view(malleated_sig));
    ASSERT_TRUE(verified.is_ok());
    EXPECT_FALSE(verified.unwrap());
}

TEST(Ed25519Test, RejectsNonCanonicalPublicKeyEncoding)
{
    // y = p 的 32 字节编码不是规范点编码（y 必须先 < p）。
    const Bytes pub =
        hex_bytes("edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f");
    const Bytes sig =
        hex_bytes("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                  "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");

    auto verified = ed25519_verify(view(pub), ByteSlice(), view(sig));
    ASSERT_TRUE(verified.is_ok());
    EXPECT_FALSE(verified.unwrap());
}

TEST(Ed25519Test, RejectsInvalidLengths)
{
    const Bytes seed =
        hex_bytes("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    const Bytes pub =
        hex_bytes("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const Bytes sig =
        hex_bytes("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                  "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");

    EXPECT_EQ(ed25519_public_key(ByteSlice(seed.as_ptr(), 31)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(ed25519_sign(ByteSlice(seed.as_ptr(), 33), ByteSlice()).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(ed25519_verify(ByteSlice(pub.as_ptr(), 31), ByteSlice(), view(sig)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(ed25519_verify(view(pub), ByteSlice(), ByteSlice(sig.as_ptr(), 63)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
}
