#pragma once
#include "cyal/Diagnostic.h"
#include <span>
#include <string_view>
#include <vector>
namespace cyal::syntax {
enum class TokenKind : std::uint8_t {
    endOfFile,
    byteOrderMark,
    whitespace,
    lineComment,
    blockComment,
    unknown, // Reported here, then ignored by the parser.
    name,
    keyword,
    number,
    string,
    punctuation
};
struct Token {
    TokenKind kind = TokenKind::endOfFile;
    Span span;
};
[[nodiscard]] constexpr bool isTrivia(TokenKind kind) noexcept {
    return kind >= TokenKind::byteOrderMark && kind <= TokenKind::unknown;
}
// Tokens cover every byte of the source, in order and without a hole: joining their text gives
// the file back. Editing tools rely on it.
[[nodiscard]] std::vector<Token> tokenize(const SourceFile&, std::vector<Diagnostic>&);
// In no particular order.
[[nodiscard]] std::span<const std::string_view> keywords() noexcept;
[[nodiscard]] bool isKeyword(std::string_view) noexcept;
} // namespace cyal::syntax
