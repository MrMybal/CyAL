#include "cyal/Document.h"
#include <charconv>
#include <cmath>
namespace cyal {
namespace {
// One card per line and sorted paths: two versions of the file compare and merge well.
constexpr std::string_view header = "cyal-layout 1";
void append(std::string& text, double value) {
    char number[32];
    text += ' ';
    text.append(number, std::to_chars(number, number + sizeof number, value).ptr);
}
std::string_view word(std::string_view& line) {
    const auto end = std::min(line.find(' '), line.size());
    const auto result = line.substr(0, end);
    line.remove_prefix(std::min(end + 1, line.size()));
    return result;
}
bool read(std::string_view text, double& value) {
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
}
} // namespace
std::string toText(const Layout& layout) {
    std::string text(header);
    text += '\n';
    for (const auto& [path, position] : layout) {
        text += path;
        append(text, position.x);
        append(text, position.y);
        text += '\n';
    }
    return text;
}
std::optional<Layout> parseLayout(std::string_view text) {
    Layout layout;
    bool first = true;
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (first) {
            if (line != header)
                return std::nullopt;
            first = false;
        } else if (!line.empty()) {
            const std::string path(word(line));
            const auto x = word(line);
            CardPosition position;
            if (path.empty() || !read(x, position.x) || !read(line, position.y) ||
                !layout.try_emplace(path, position).second)
                return std::nullopt;
        }
    }
    return first ? std::nullopt : std::optional(std::move(layout));
}
} // namespace cyal
