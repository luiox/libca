#include "libca/crypto/poly1305.hpp"

#include "libca/crypto/detail/poly1305_state.hpp"

namespace ca::crypto {

using namespace ca;
using namespace ca::core;

Result<Bytes, CryptoError> poly1305_mac(ByteSlice key, ByteSlice message)
{
    if (key.size() != POLY1305_KEY_SIZE)
        return Err(CryptoError::INVALID_ARGUMENT);

    detail::Poly1305State state(key.data());
    state.update(message.data(), message.size());

    u8 tag[POLY1305_TAG_SIZE] = {};
    state.finish(tag);
    return Ok(Bytes::copy_from_slice(tag, POLY1305_TAG_SIZE));
}

}  // namespace ca::crypto
