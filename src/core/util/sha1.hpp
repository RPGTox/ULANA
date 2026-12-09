// SHA-1 (RFC 3174) and base64 (RFC 4648), small self-contained: the WebSocket upgrade handshake (RFC 6455)
// needs base64(SHA-1(key + GUID)). Not for security.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ulana {

std::array<std::uint8_t, 20> sha1(std::string_view data);
std::string base64_encode(std::string_view bytes);

}  // namespace ulana
