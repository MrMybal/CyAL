#pragma once
#include "syntax/Lexer.h"
#include <string>
#include <vector>
namespace cyal::edit {
// Changes prepared on one version of a text, then applied together. Everything else stays byte
// for byte the same. No change ever deletes a comment.
class TextEdits {
  public:
    // Both must outlive this object.
    TextEdits(const SourceFile& source, const std::vector<syntax::Token>& tokens)
        : source_(source), tokens_(tokens) {}
    void insert(std::uint32_t at, std::string text);
    void replace(Span code, const std::string& text);
    // On its own line when the previous statement ends one, on the same line otherwise.
    void insertAfter(Span statement, const std::string& text);
    void insertBeforeSemicolon(Span statement, const std::string& text);
    // First statement of a block, in the style of the text around it.
    void insertInside(Span openingBrace, const std::string& text);
    // Whole statements, in any order. A line left empty disappears.
    void remove(std::vector<Span> statements);
    [[nodiscard]] std::string apply() const;

  private:
    struct Change {
        Span span;
        std::string text;
    };
    [[nodiscard]] std::size_t tokenAt(std::uint32_t offset) const;
    [[nodiscard]] std::string_view text(const syntax::Token&) const;
    [[nodiscard]] std::uint32_t lineStart(std::uint32_t offset) const;
    [[nodiscard]] std::string indentation(std::uint32_t offset) const;
    [[nodiscard]] std::string lineBreak() const;
    [[nodiscard]] std::string comments(Span) const;
    void addLine(std::uint32_t end, const std::string& indentation, const std::string& text);
    const SourceFile& source_;
    const std::vector<syntax::Token>& tokens_;
    std::vector<Change> changes_;
};
} // namespace cyal::edit
