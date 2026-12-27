#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace cyal {
// Bytes [begin, end[ of a source file.
struct Span {
    std::uint32_t begin = 0, end = 0;
    friend bool operator==(const Span&, const Span&) = default;
};
// Both start at 1. A column is one Unicode code point; a tab counts as one.
struct Position {
    std::uint32_t line = 1, column = 1;
    friend bool operator==(const Position&, const Position&) = default;
};
// UTF-8 text kept byte for byte, with the name shown in diagnostics.
class SourceFile {
  public:
    static constexpr std::size_t maximumSize = 1024 * 1024;
    SourceFile() : SourceFile({}, {}) {}
    SourceFile(std::string name, std::string text);
    [[nodiscard]] const std::string& name() const noexcept {
        return name_;
    }
    [[nodiscard]] const std::string& text() const noexcept {
        return text_;
    }
    [[nodiscard]] std::string_view slice(Span) const noexcept;
    [[nodiscard]] Position position(std::uint32_t offset) const noexcept;
    // Without its line ending; empty past the end.
    [[nodiscard]] std::string_view line(std::uint32_t number) const noexcept;

  private:
    std::string name_, text_;
    std::vector<std::uint32_t> lines_; // Offset of the first byte of each line.
};
} // namespace cyal
