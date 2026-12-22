#include <gtest/gtest.h>

#include "libca/crypto/chacha20_poly1305.hpp"
#include "libca/crypto/hex.hpp"
#include "libca/crypto/poly1305.hpp"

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

Bytes mutate_byte(const Bytes& data, ca::usize index, ca::u8 mask)
{
    BytesMut out = BytesMut::with_capacity(data.len());
    out.put_slice(data.as_ptr(), data.len());
    out.as_mut_ptr()[index] ^= mask;
    return out.freeze();
}

Bytes filled(ca::usize len, ca::u8 value)
{
    BytesMut out = BytesMut::with_capacity(len);
    for (ca::usize i = 0; i < len; ++i)
        out.put_u8(value);
    return out.freeze();
}

Bytes pattern(ca::usize len, ca::u8 mul, ca::u8 add)
{
    BytesMut out = BytesMut::with_capacity(len);
    for (ca::usize i = 0; i < len; ++i)
        out.put_u8(static_cast<ca::u8>(i * mul + add));
    return out.freeze();
}

}  // namespace

TEST(Poly1305Test, Rfc8439Vector)
{
    const Bytes key =
        hex_bytes("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
    const std::string message = "Cryptographic Forum Research Group";

    auto tag = poly1305_mac(view(key), ByteSlice(reinterpret_cast<const ca::u8*>(message.data()),
                                                  message.size()));
    ASSERT_TRUE(tag.is_ok());
    EXPECT_EQ(hex(tag.unwrap()), "a8061dc1305136c6c22b8baf0c0127a9");
}

TEST(Poly1305Test, BlockBoundaryVectors)
{
    // 独立参考实现（大整数 Poly1305，RFC 8439 公式）生成的边界长度向量。
    const Bytes key = pattern(POLY1305_KEY_SIZE, 1, 0);
    struct Case
    {
        ca::usize len;
        const char* tag;
    };
    const Case cases[] = {
        {16, "a438fd3012dfd5343a24319fac979eff"},
        {17, "c6ac9b188a8e6c83bbf68080665fc386"},
        {32, "22272d14815007432adde5a8d5d6424c"},
        {64, "55e564fff1b743fad219c5d22daede54"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.len);
        const Bytes message = pattern(c.len, 7, 3);
        auto tag = poly1305_mac(view(key), view(message));
        ASSERT_TRUE(tag.is_ok());
        EXPECT_EQ(hex(tag.unwrap()), c.tag);
    }
}

TEST(Poly1305Test, ZeroKeyZeroTagAndLengthChecks)
{
    const Bytes zero_key = filled(32, 0);
    auto tag = poly1305_mac(view(zero_key), ByteSlice());
    ASSERT_TRUE(tag.is_ok());
    EXPECT_EQ(hex(tag.unwrap()), "00000000000000000000000000000000");

    auto short_key = poly1305_mac(ByteSlice(zero_key.as_ptr(), 31), ByteSlice());
    EXPECT_TRUE(short_key.is_err());
    EXPECT_EQ(short_key.unwrap_err(), CryptoError::INVALID_ARGUMENT);
}

TEST(ChaCha20Poly1305Test, Rfc8439AeadVector)
{
    const Bytes key = hex_bytes(
        "808182838485868788898a8b8c8d8e8f"
        "909192939495969798999a9b9c9d9e9f");
    const Bytes nonce = hex_bytes("070000004041424344454647");
    const Bytes aad = hex_bytes("50515253c0c1c2c3c4c5c6c7");
    const std::string plaintext =
        "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";

    auto encrypted = chacha20_poly1305_encrypt(
        view(key), view(nonce),
        ByteSlice(reinterpret_cast<const ca::u8*>(plaintext.data()), plaintext.size()), view(aad));
    ASSERT_TRUE(encrypted.is_ok());
    const ChaCha20Poly1305Result result = encrypted.unwrap();
    EXPECT_EQ(hex(result.ciphertext),
              "d31a8d34648e60db7b86afbc53ef7ec2"
              "a4aded51296e08fea9e2b5a736ee62d6"
              "3dbea45e8ca9671282fafb69da92728b"
              "1a71de0a9e060b2905d6a5b67ecd3b36"
              "92ddbd7f2d778b8c9803aee328091b58"
              "fab324e4fad675945585808b4831d7bc"
              "3ff4def08e4b7a9de576d26586cec64b"
              "6116");
    EXPECT_EQ(hex(result.tag), "1ae10b594f09e26a7e902ecbd0600691");

    auto decrypted = chacha20_poly1305_decrypt(view(key), view(nonce), view(result.ciphertext),
                                               view(result.tag), view(aad));
    ASSERT_TRUE(decrypted.is_ok());
    const Bytes plain = decrypted.unwrap();
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(plain.as_ptr()), plain.len()), plaintext);
}

TEST(ChaCha20Poly1305Test, RejectsTamperedTagCiphertextAndAad)
{
    const Bytes key = filled(32, 0x42);
    const Bytes nonce = filled(12, 0x11);
    const std::string plaintext = "authenticated payload";
    const std::string aad = "header";

    auto encrypted = chacha20_poly1305_encrypt(
        view(key), view(nonce),
        ByteSlice(reinterpret_cast<const ca::u8*>(plaintext.data()), plaintext.size()),
        ByteSlice(reinterpret_cast<const ca::u8*>(aad.data()), aad.size()));
    ASSERT_TRUE(encrypted.is_ok());
    const ChaCha20Poly1305Result result = encrypted.unwrap();

    const Bytes bad_tag = mutate_byte(result.tag, 0, 0x01);
    auto failed_tag = chacha20_poly1305_decrypt(view(key), view(nonce), view(result.ciphertext),
                                                view(bad_tag), ByteSlice(reinterpret_cast<const ca::u8*>(aad.data()), aad.size()));
    ASSERT_TRUE(failed_tag.is_err());
    EXPECT_EQ(failed_tag.unwrap_err(), CryptoError::AUTHENTICATION_FAILED);

    const Bytes bad_ciphertext = mutate_byte(result.ciphertext, result.ciphertext.len() - 1, 0x80);
    auto failed_ciphertext = chacha20_poly1305_decrypt(
        view(key), view(nonce), view(bad_ciphertext), view(result.tag),
        ByteSlice(reinterpret_cast<const ca::u8*>(aad.data()), aad.size()));
    ASSERT_TRUE(failed_ciphertext.is_err());
    EXPECT_EQ(failed_ciphertext.unwrap_err(), CryptoError::AUTHENTICATION_FAILED);

    auto failed_aad = chacha20_poly1305_decrypt(view(key), view(nonce), view(result.ciphertext),
                                                view(result.tag), ByteSlice());
    ASSERT_TRUE(failed_aad.is_err());
    EXPECT_EQ(failed_aad.unwrap_err(), CryptoError::AUTHENTICATION_FAILED);
}

TEST(ChaCha20Poly1305Test, RoundTripsAcrossBlockAndPadBoundaries)
{
    const Bytes key = filled(32, 0x5a);
    Bytes nonce_data = Bytes::copy_from_slice(reinterpret_cast<const ca::u8*>("0123456789ab"), 12);

    const ca::usize lengths[] = {0, 1, 15, 16, 17, 63, 64, 65, 130};
    for (ca::usize len : lengths) {
        std::string plaintext(len, '\0');
        for (ca::usize i = 0; i < len; ++i)
            plaintext[i] = static_cast<char>(i * 37 + 11);
        const std::string aad_text(len % 19, 'A');

        auto encrypted = chacha20_poly1305_encrypt(
            view(key), view(nonce_data),
            ByteSlice(reinterpret_cast<const ca::u8*>(plaintext.data()), plaintext.size()),
            ByteSlice(reinterpret_cast<const ca::u8*>(aad_text.data()), aad_text.size()));
        ASSERT_TRUE(encrypted.is_ok()) << "len=" << len;
        const ChaCha20Poly1305Result result = encrypted.unwrap();

        auto decrypted = chacha20_poly1305_decrypt(
            view(key), view(nonce_data), view(result.ciphertext), view(result.tag),
            ByteSlice(reinterpret_cast<const ca::u8*>(aad_text.data()), aad_text.size()));
        ASSERT_TRUE(decrypted.is_ok()) << "len=" << len;
        const Bytes plain = decrypted.unwrap();
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(plain.as_ptr()), plain.len()), plaintext);
    }
}

TEST(ChaCha20Poly1305Test, IndependentVectorsAcrossFullBlocks)
{
    const Bytes key = pattern(CHACHA20_POLY1305_KEY_SIZE, 1, 0);
    const Bytes nonce = pattern(CHACHA20_POLY1305_NONCE_SIZE, 3, 1);

    // 明文 32B（整块）+ AAD 16B（整块）：验证 pad16 不追加多余块。
    {
        const Bytes plaintext = pattern(32, 11, 5);
        const Bytes aad = pattern(16, 13, 2);
        auto encrypted = chacha20_poly1305_encrypt(view(key), view(nonce), view(plaintext),
                                                    view(aad));
        ASSERT_TRUE(encrypted.is_ok());
        const ChaCha20Poly1305Result result = encrypted.unwrap();
        EXPECT_EQ(hex(result.ciphertext),
                  "42e2f622251ef8a2f9195c834117edd3f9f3fccdef36bfb6825d6a3a4dd469ca");
        EXPECT_EQ(hex(result.tag), "8437f55d70fe9f866bc3edc83800a5dd");

        auto decrypted = chacha20_poly1305_decrypt(view(key), view(nonce), view(result.ciphertext),
                                                    view(result.tag), view(aad));
        ASSERT_TRUE(decrypted.is_ok());
        const Bytes plain = decrypted.unwrap();
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(plain.as_ptr()), plain.len()),
                  std::string(reinterpret_cast<const char*>(plaintext.as_ptr()), plaintext.len()));
    }

    // 空明文 + 17B AAD（跨块）：纯认证数据场景。
    {
        const Bytes aad = pattern(17, 13, 2);
        auto encrypted = chacha20_poly1305_encrypt(view(key), view(nonce), ByteSlice(), view(aad));
        ASSERT_TRUE(encrypted.is_ok());
        const ChaCha20Poly1305Result result = encrypted.unwrap();
        EXPECT_EQ(result.ciphertext.len(), 0u);
        EXPECT_EQ(hex(result.tag), "933936c0f8aeb3e87ff007aafa030082");

        auto decrypted = chacha20_poly1305_decrypt(view(key), view(nonce), ByteSlice(),
                                                    view(result.tag), view(aad));
        ASSERT_TRUE(decrypted.is_ok());
        EXPECT_EQ(decrypted.unwrap().len(), 0u);
    }
}

TEST(ChaCha20Poly1305Test, RejectsInvalidArgumentLengths)
{
    const Bytes key = filled(32, 0);
    const Bytes nonce = filled(12, 0);
    const Bytes tag = filled(16, 0);

    EXPECT_EQ(chacha20_poly1305_encrypt(ByteSlice(key.as_ptr(), 31), view(nonce), ByteSlice(),
                                        ByteSlice())
                  .unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(chacha20_poly1305_encrypt(view(key), ByteSlice(nonce.as_ptr(), 11), ByteSlice(),
                                        ByteSlice())
                  .unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(chacha20_poly1305_decrypt(view(key), view(nonce), ByteSlice(), ByteSlice(),
                                        ByteSlice())
                  .unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
    EXPECT_EQ(chacha20_poly1305_decrypt(view(key), view(nonce), ByteSlice(),
                                        ByteSlice(tag.as_ptr(), 15), ByteSlice())
                  .unwrap_err(),
              CryptoError::INVALID_ARGUMENT);
}
