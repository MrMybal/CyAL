#include "cyal/Source.h"
#include <algorithm>
namespace cyal {
SourceFile::SourceFile(std::string name, std::string text)
    : name_(std::move(name)), text_(std::move(text)), lines_{0} {
    if (text_.size() > maximumSize)
        return; // Refused by compile; offsets stay in 32 bits.
    for (std::uint32_t i = 0; i < text_.size(); ++i)
        if (text_[i] == '\n')
            lines_.push_back(i + 1);
}
std::string_view SourceFile::slice(Span span) const noexcept {
    const auto size = static_cast<std::uint32_t>(std::min(text_.size(), maximumSize));
    const auto begin = std::min(span.begin, size), end = std::clamp(span.end, begin, size);
    return std::string_view(text_).substr(begin, end - begin);
}
Position SourceFile::position(std::uint32_t offset) const noexcept {
    const auto next = std::upper_bound(lines_.begin(), lines_.end(), offset);
    const auto index = static_cast<std::uint32_t>(next - lines_.begin() - 1);
    std::uint32_t column = 1;
    for (const char c : slice({lines_[index], offset}))
        column += (static_cast<unsigned char>(c) & 0xC0) != 0x80; // Not a continuation byte.
    return {index + 1, column};
}
std::string_view SourceFile::line(std::uint32_t number) const noexcept {
    if (number == 0 || number > lines_.size())
        return {};
    const auto end = number < lines_.size() ? lines_[number] : UINT32_MAX;
    auto text = slice({lines_[number - 1], end});
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.remove_suffix(1);
    return text;
}
} // namespace cyal
