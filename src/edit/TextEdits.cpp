#include "edit/TextEdits.h"
#include <algorithm>
namespace cyal::edit {
using syntax::TokenKind;
namespace {
constexpr auto none = std::string_view::npos;
bool isBlank(char c) noexcept {
    return c == ' ' || c == '\t';
}
} // namespace
std::size_t TextEdits::tokenAt(std::uint32_t offset) const {
    const auto found = std::lower_bound(
        tokens_.begin(), tokens_.end(), offset,
        [](const syntax::Token& t, std::uint32_t at) { return t.span.begin < at; });
    return static_cast<std::size_t>(found - tokens_.begin());
}
std::string_view TextEdits::text(const syntax::Token& token) const {
    return source_.slice(token.span);
}
std::uint32_t TextEdits::lineStart(std::uint32_t offset) const {
    const auto before = source_.slice({0, offset}).rfind('\n');
    return before == none ? 0 : static_cast<std::uint32_t>(before + 1);
}
std::string TextEdits::indentation(std::uint32_t offset) const {
    const auto start = lineStart(offset);
    auto end = start;
    while (end < offset && isBlank(source_.text()[end]))
        ++end;
    return std::string(source_.slice({start, end}));
}
std::string TextEdits::lineBreak() const {
    const auto first = source_.text().find('\n');
    return first != std::string::npos && first > 0 && source_.text()[first - 1] == '\r' ? "\r\n"
                                                                                        : "\n";
}
// Comments of a part that is about to go. What follows a line comment starts a new line.
std::string TextEdits::comments(Span span) const {
    std::string kept;
    bool open = false;
    const auto separate = [&] {
        if (open)
            kept += lineBreak() + indentation(span.begin);
        else if (!kept.empty())
            kept += ' ';
        open = false;
    };
    auto i = tokenAt(span.begin);
    for (; i < tokens_.size() && tokens_[i].span.begin < span.end; ++i)
        if (tokens_[i].kind == TokenKind::lineComment ||
            tokens_[i].kind == TokenKind::blockComment) {
            separate();
            kept += text(tokens_[i]);
            open = tokens_[i].kind == TokenKind::lineComment;
        }
    const bool lineEnds =
        tokens_[i].kind == TokenKind::endOfFile ||
        (tokens_[i].kind == TokenKind::whitespace && text(tokens_[i]).find('\n') != none);
    if (open && !lineEnds)
        separate();
    return kept;
}
void TextEdits::insert(std::uint32_t at, std::string text) {
    changes_.push_back({{at, at}, std::move(text)});
}
void TextEdits::replace(Span code, const std::string& text) {
    const auto kept = comments(code);
    if (!kept.empty() && (isBlank(kept.back()) || kept.back() == '\n'))
        while (code.end < source_.text().size() && isBlank(source_.text()[code.end]))
            ++code.end; // Already indented.
    changes_.push_back({code, text + (text.empty() || kept.empty() ? "" : " ") + kept});
}
void TextEdits::addLine(std::uint32_t end, const std::string& indentation,
                        const std::string& text) {
    for (auto i = tokenAt(end); i < tokens_.size(); ++i) {
        const auto found = this->text(tokens_[i]);
        const auto line = found.find('\n');
        if (tokens_[i].kind == TokenKind::whitespace && line != none) {
            const bool windows = line > 0 && found[line - 1] == '\r';
            return insert(tokens_[i].span.begin + static_cast<std::uint32_t>(line) - windows,
                          (windows ? "\r\n" : "\n") + indentation + text);
        }
        // A comment at the end of the line belongs to what precedes it.
        if (!syntax::isTrivia(tokens_[i].kind) || line != none)
            break;
    }
    insert(end, ' ' + text);
}
void TextEdits::insertAfter(Span statement, const std::string& text) {
    addLine(statement.end, indentation(statement.begin), text);
}
void TextEdits::insertBeforeSemicolon(Span statement, const std::string& text) {
    auto last = tokenAt(statement.end - 1);
    do
        --last;
    while (syntax::isTrivia(tokens_[last].kind));
    insert(tokens_[last].span.end, ' ' + text);
}
void TextEdits::insertInside(Span brace, const std::string& text) {
    const auto outer = indentation(brace.begin);
    std::string unit = "    ";
    // The first indented line of the file shows the habit of its author.
    for (const auto& token : tokens_)
        if (token.kind == TokenKind::whitespace) {
            const auto space = this->text(token);
            const auto line = space.rfind('\n');
            if (line != none && line + 1 < space.size()) {
                unit = space.substr(line + 1);
                break;
            }
        }
    const bool closes = this->text(tokens_[tokenAt(brace.end)]) == "}";
    addLine(brace.end, outer + unit, closes ? text + ' ' : text);
}
void TextEdits::remove(std::vector<Span> statements) {
    std::sort(statements.begin(), statements.end(),
              [](Span a, Span b) { return a.begin < b.begin; });
    for (std::size_t i = 0; i < statements.size(); ++i) {
        auto span = statements[i];
        // Neighbours on the same line go together.
        const auto joins = [&](Span next) {
            for (auto t = tokenAt(span.end); tokens_[t].span.begin < next.begin; ++t)
                if (!syntax::isTrivia(tokens_[t].kind) || text(tokens_[t]).find('\n') != none)
                    return false;
            return true;
        };
        while (i + 1 < statements.size() && joins(statements[i + 1]))
            span.end = statements[++i].end;
        if (!comments(span).empty()) {
            replace(span, {});
            continue;
        }
        const auto& all = source_.text();
        const auto size = static_cast<std::uint32_t>(all.size());
        auto begin = span.begin, end = span.end;
        while (begin > 0 && isBlank(all[begin - 1]))
            --begin;
        while (end < size && isBlank(all[end]))
            ++end;
        const bool first = begin == 0 || all[begin - 1] == '\n';
        const auto line = end < size && all[end] == '\r' ? end + 1 : end;
        const bool last = line >= size || all[line] == '\n';
        if (first && last)
            changes_.push_back({{begin, std::min(line + 1, size)}, {}});
        else if (last)
            changes_.push_back({{begin, end}, {}});
        else
            changes_.push_back({{span.begin, end}, {}});
    }
}
std::string TextEdits::apply() const {
    auto changes = changes_;
    std::stable_sort(changes.begin(), changes.end(),
                     [](const Change& a, const Change& b) { return a.span.begin < b.span.begin; });
    std::string result;
    std::uint32_t at = 0;
    for (const auto& change : changes) {
        result += source_.slice({at, change.span.begin});
        result += change.text;
        at = change.span.end;
    }
    return result + source_.text().substr(at);
}
} // namespace cyal::edit
