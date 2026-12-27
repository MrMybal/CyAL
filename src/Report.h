#pragma once
#include "cyal/Diagnostic.h"
#include <utility>
namespace cyal {
// A damaged file cannot fill the memory with reports. Warnings stop first, so that a full list
// always contains an error.
inline void report(std::vector<Diagnostic>& diagnostics, Diagnostic diagnostic) {
    constexpr std::size_t maximum = 1000;
    if (diagnostics.size() < (diagnostic.severity == Severity::error ? maximum : maximum / 2))
        diagnostics.push_back(std::move(diagnostic));
}
} // namespace cyal
