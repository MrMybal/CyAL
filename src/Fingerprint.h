#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
namespace cyal {
// SHA-256: two different contents never get the same one in practice.
using Fingerprint = std::array<std::uint8_t, 32>;
[[nodiscard]] Fingerprint fingerprint(std::string_view content);
[[nodiscard]] std::string toHex(const Fingerprint&);
} // namespace cyal
