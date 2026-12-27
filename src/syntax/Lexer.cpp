#include "syntax/Lexer.h"
#include "Report.h"
#include <algorithm>
#include <array>
namespace cyal::syntax {
namespace {
// The second half is reserved for the next milestones, so that programs written today keep
// their meaning.
constexpr std::string_view reserved[] = {
    "module",    "pub",       "processor", "effect",     "in",     "out",        "audio",
    "midi",      "float",     "double",    "param",      "node",   "publish",    "as",
    "sample",    "graph",     "import",    "state",      "voice",  "instrument", "midiEffect",
    "modulator", "sequencer", "analyzer",  "controller", "struct", "class",      "const",
    "bool",      "int",       "true",      "false",      "if",     "else",       "for",
    "while",     "return",    "event",     "block"};
constexpr bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}
constexpr bool isNameStart(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
constexpr bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
// Digits, a point and digits, then an optional exponent; or digits alone.
bool validNumber(std::string_view text) noexcept {
    std::size_t i = 0;
    const auto digits = [&] {
        const auto start = i;
        while (i < text.size() && isDigit(text[i]))
            ++i;
        return i > start;
    };
    if (!digits())
        return false;
    if (i == text.size())
        return true;
    if (text[i++] != '.' || !digits())
        return false;
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        ++i;
        if (i < text.size() && (text[i] == '+' || text[i] == '-'))
            ++i;
        if (!digits())
            return false;
    }
    return i == text.size();
}
} // namespace
std::span<const std::string_view> keywords() noexcept {
    return reserved;
}
bool isKeyword(std::string_view text) noexcept {
    return std::find(std::begin(reserved), std::end(reserved), text) != std::end(reserved);
}
std::vector<Token> tokenize(const SourceFile& source, std::vector<Diagnostic>& diagnostics) {
    const std::string_view text = source.text();
    const auto size = static_cast<std::uint32_t>(text.size());
    std::vector<Token> tokens;
    std::uint32_t at = 0;
    const auto peek = [&](std::uint32_t offset) { return offset < size ? text[offset] : '\0'; };
    const auto push = [&](TokenKind kind, std::uint32_t end) {
        tokens.push_back({kind, {at, end}});
        at = end;
    };
    const auto error = [&](DiagnosticCode code, Span span, std::string message) {
        report(diagnostics, {code, Severity::error, span, std::move(message), {}, {}});
    };
    if (text.starts_with("\xEF\xBB\xBF"))
        push(TokenKind::byteOrderMark, 3);
    while (at < size) {
        const char c = text[at];
        auto end = at + 1;
        if (isSpace(c)) {
            while (end < size && isSpace(text[end]))
                ++end;
            push(TokenKind::whitespace, end);
        } else if (c == '/' && peek(end) == '/') {
            while (end < size && text[end] != '\n' && text[end] != '\r')
                ++end;
            push(TokenKind::lineComment, end);
        } else if (c == '/' && peek(end) == '*') {
            const auto close = text.find("*/", at + 2);
            if (close == std::string_view::npos)
                error(DiagnosticCode::unterminatedComment, {at, at + 2},
                      "this comment is never closed");
            push(TokenKind::blockComment,
                 close == std::string_view::npos ? size : static_cast<std::uint32_t>(close + 2));
        } else if (isNameStart(c)) {
            while (end < size && (isNameStart(text[end]) || isDigit(text[end])))
                ++end;
            push(isKeyword(text.substr(at, end - at)) ? TokenKind::keyword : TokenKind::name, end);
        } else if (isDigit(c)) {
            // Takes everything that looks attached to the number, to report it once.
            while (end < size &&
                   (isNameStart(text[end]) || isDigit(text[end]) || text[end] == '.' ||
                    ((text[end] == '+' || text[end] == '-') &&
                     (text[end - 1] == 'e' || text[end - 1] == 'E'))))
                ++end;
            if (!validNumber(text.substr(at, end - at)))
                error(DiagnosticCode::invalidNumber, {at, end},
                      "'" + std::string(text.substr(at, end - at)) +
                          "' is not a number; write digits on both sides of the point, "
                          "without a suffix");
            push(TokenKind::number, end);
        } else if (c == '"') {
            while (end < size && text[end] != '"' && text[end] != '\n' && text[end] != '\r')
                ++end;
            if (peek(end) == '"')
                ++end;
            else
                error(DiagnosticCode::unterminatedString, {at, end},
                      "this text is not closed on its line");
            push(TokenKind::string, end);
        } else {
            static constexpr std::array<std::string_view, 12> pairs{
                "->", "+=", "-=", "*=", "/=", "%=", "<=", ">=", "==", "!=", "&&", "||"};
            if (std::find(pairs.begin(), pairs.end(), text.substr(at, 2)) != pairs.end()) {
                push(TokenKind::punctuation, at + 2);
            } else if (std::string_view("{}()[]<>,;.=+-*/%!").find(c) != std::string_view::npos) {
                push(TokenKind::punctuation, end);
            } else {
                while (end < size && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
                    ++end;
                const auto byte = static_cast<unsigned char>(c);
                error(DiagnosticCode::unknownCharacter, {at, end},
                      byte < 0x20 || byte == 0x7F
                          ? "unexpected control character"
                          : "unexpected character '" + std::string(text.substr(at, end - at)) +
                                "'");
                push(TokenKind::unknown, end);
            }
        }
    }
    tokens.push_back({TokenKind::endOfFile, {size, size}});
    return tokens;
}
} // namespace cyal::syntax
