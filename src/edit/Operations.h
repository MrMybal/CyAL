#pragma once
#include "cyal/Document.h"
namespace cyal::edit {
struct Draft {
    std::string name, text;
    Layout layout;
};
// Changes the draft, or leaves it as it is and explains why. A stale operation was made for an
// older text: it never replaces a cable its author may not have seen.
[[nodiscard]] EditResult apply(Draft&, const std::string& processor, const Operation&, bool stale,
                               const Finder&);
[[nodiscard]] std::optional<GraphDescription> describe(const SourceFile&, const Layout&,
                                                       std::string_view processor, const Finder&);
} // namespace cyal::edit
