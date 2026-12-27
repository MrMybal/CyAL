#pragma once
#include <cstddef>
// support/Support.cpp as bitcode, written by the build.
namespace cyal::native {
extern const unsigned char supportBitcode[];
extern const std::size_t supportSize;
extern const char* const supportFingerprint; // SHA-256.
} // namespace cyal::native
