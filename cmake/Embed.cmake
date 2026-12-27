# Writes a file as a C++ array, with its fingerprint.
file(READ "${INPUT}" bytes HEX)
file(SHA256 "${INPUT}" fingerprint)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
string(REGEX REPLACE "(................................................................................)" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}" "#include \"native/Support.h\"\nnamespace cyal::native {\nextern const unsigned char supportBitcode[] = {\n${bytes}};\nextern const std::size_t supportSize = sizeof supportBitcode;\nextern const char* const supportFingerprint = \"${fingerprint}\";\n} // namespace cyal::native\n")
