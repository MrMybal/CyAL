#pragma once
#include <algorithm>
#include <string>
#include <string_view>
namespace cyal {
inline bool validIdentifier(std::string_view text) {
    return !text.empty() && text.size() <= 64 && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '-' || c == '_' || c == '.';
    });
}
// The name when it is free, otherwise base-2, base-3 and so on.
template <class Used>
std::string freeIdentifier(const std::string& name, const std::string& base, const Used& used) {
    if (validIdentifier(name) && !used(name))
        return name;
    for (std::size_t i = 2;; ++i)
        if (auto id = base.substr(0, 56) + '-' + std::to_string(i); !used(id))
            return id;
}
} // namespace cyal
