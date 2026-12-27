#include "cyal/Diagnostic.h"
#include "Words.h"
#include <algorithm>
namespace cyal {
bool hasErrors(const std::vector<Diagnostic>& diagnostics) noexcept {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
                       [](const Diagnostic& d) { return d.severity == Severity::error; });
}
std::string codeText(DiagnosticCode code) {
    return "CY0" + std::to_string(static_cast<unsigned>(code));
}
namespace {
std::string location(const SourceFile& source, Span span) {
    const auto at = source.position(span.begin);
    return source.name() + ':' + std::to_string(at.line) + ':' + std::to_string(at.column) + ": ";
}
// The marker repeats tabs, so that it lines up whatever their width.
std::string excerpt(const SourceFile& source, Span span) {
    const auto at = source.position(span.begin);
    const auto line = source.line(at.line);
    std::string marker;
    std::uint32_t column = 1;
    for (std::size_t i = 0; i < line.size() && column < at.column; ++i)
        if ((static_cast<unsigned char>(line[i]) & 0xC0) != 0x80) {
            marker += line[i] == '\t' ? '\t' : ' ';
            ++column;
        }
    const auto last = source.position(span.end);
    const auto width =
        last.line == at.line && last.column > at.column ? last.column - at.column : 1;
    return "    " + std::string(line) + "\n    " + marker + std::string(width, '^') + '\n';
}
} // namespace
std::string format(const SourceFile& compiled, const Diagnostic& d,
                   const std::vector<std::shared_ptr<const SourceFile>>& imported) {
    const auto file = [&](std::uint32_t number) -> const SourceFile& {
        return number && number <= imported.size() ? *imported[number - 1] : compiled;
    };
    const auto& source = file(d.file);
    std::string text = location(source, d.span);
    text += d.severity == Severity::error ? "error" : "warning";
    text += ' ' + codeText(d.code) + ": " + d.message + '\n';
    text += excerpt(source, d.span);
    if (!d.suggestion.empty())
        text += "    suggestion: " + d.suggestion + '\n';
    for (const auto& note : d.notes)
        text += location(file(note.file), note.span) + "note: " + note.message + '\n' +
                excerpt(file(note.file), note.span);
    return text;
}
} // namespace cyal
