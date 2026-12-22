#include <gtest/gtest.h>

#include "libca/crypto/hex.hpp"
#include "libca/crypto/x25519.hpp"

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

std::string hex(const Bytes& data)
{
    return hex_encode(view(data));
}

Bytes filled(ca::usize len, ca::u8 value)
{
    BytesMut out = BytesMut::with_capacity(len);
    for (ca::usize i = 0; i < len; ++i)
        out.put_u8(value);
    return out.freeze();
}

Bytes with_high_bit_set(const Bytes& data)
{
    BytesMut out = BytesMut::with_capacity(data.len());
    out.put_slice(data.as_ptr(), data.len());
    out.as_mut_ptr()[data.len() - 1] |= 0x80;
    return out.freeze();
}

}  // namespace

TEST(X25519Test, Rfc7748ScalarMultVectors)
{
    const Bytes scalar1 =
        hex_bytes("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
    const Bytes u1 =
        hex_bytes("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
    auto out1 = x25519_scalarmult(view(scalar1), view(u1));
    ASSERT_TRUE(out1.is_ok());
    EXPECT_EQ(hex(out1.unwrap()), "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");

    const Bytes scalar2 =
        hex_bytes("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d");
    const Bytes u2 =
        hex_bytes("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493");
    auto out2 = x25519_scalarmult(view(scalar2), view(u2));
    ASSERT_TRUE(out2.is_ok());
    EXPECT_EQ(hex(out2.unwrap()), "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
}

TEST(X25519Test, Rfc7748IteratedVector)
{
    Bytes k = hex_bytes("0900000000000000000000000000000000000000000000000000000000000000");
    Bytes u = k;
    for (int i = 0; i < 1000; ++i) {
        auto next = x25519_scalarmult(view(k), view(u));
        ASSERT_TRUE(next.is_ok());
        u = k;
        k = next.unwrap();
        if (i == 0)
            EXPECT_EQ(hex(k), "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
    }
    EXPECT_EQ(hex(k), "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");
}

TEST(X25519Test, Rfc7748DiffieHellmanExample)
{
    const Bytes alice_priv =
        hex_bytes("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    const Bytes bob_priv =
        hex_bytes("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");

    auto alice_pub = x25519_public_key(view(alice_priv));
    auto bob_pub = x25519_public_key(view(bob_priv));
    ASSERT_TRUE(alice_pub.is_ok());
    ASSERT_TRUE(bob_pub.is_ok());
    EXPECT_EQ(hex(alice_pub.unwrap()), "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    EXPECT_EQ(hex(bob_pub.unwrap()), "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");

    auto shared_a = x25519_shared_secret(view(alice_priv), view(bob_pub.unwrap()));
    auto shared_b = x25519_shared_secret(view(bob_priv), view(alice_pub.unwrap()));
    ASSERT_TRUE(shared_a.is_ok());
    ASSERT_TRUE(shared_b.is_ok());
    const std::string expected = "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742";
    EXPECT_EQ(hex(shared_a.unwrap()), expected);
    EXPECT_EQ(hex(shared_b.unwrap()), expected);

    // u 坐标最高位按 RFC 7748 屏蔽，置位后结果不变。
    const Bytes masked_bob_pub = with_high_bit_set(bob_pub.unwrap());
    auto shared_masked = x25519_shared_secret(view(alice_priv), view(masked_bob_pub));
    ASSERT_TRUE(shared_masked.is_ok());
    EXPECT_EQ(hex(shared_masked.unwrap()), expected);
}

TEST(X25519Test, RejectsAllZeroSharedSecretAndInvalidLengths)
{
    const Bytes alice_priv =
        hex_bytes("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    const Bytes zero_pub = filled(X25519_KEY_SIZE, 0);

    auto raw = x25519_scalarmult(view(alice_priv), view(zero_pub));
    ASSERT_TRUE(raw.is_ok());
    const Bytes raw_bytes = raw.unwrap();
    ca::u8 acc = 0;
    for (ca::usize i = 0; i < raw_bytes.len(); ++i)
        acc |= raw_bytes.as_ptr()[i];
    EXPECT_EQ(acc, 0);

    auto shared = x25519_shared_secret(view(alice_priv), view(zero_pub));
    ASSERT_TRUE(shared.is_err());
    EXPECT_EQ(shared.unwrap_err(), CryptoError::INVALID_ARGUMENT);

    EXPECT_EQ(x25519_public_key(ByteSlice(alice_priv.as_ptr(), 31)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(x25519_scalarmult(ByteSlice(alice_priv.as_ptr(), 31), view(zero_pub)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(x25519_shared_secret(view(alice_priv), ByteSlice(zero_pub.as_ptr(), 33)).unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
}
