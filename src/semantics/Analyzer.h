#pragma once
#include "semantics/Model.h"
#include "syntax/Parser.h"
#include <vector>
namespace cyal {
struct Unit {
    const syntax::File* file = nullptr;
    std::uint32_t number = 0; // As in a diagnostic.
};
// Expects files without syntax errors, each one after those that it imports; the last one is the
// text compiled. Processors come out in dependency order: a node only refers to an earlier one.
// Stops after a file that is wrong. The result is usable only when no error was added.
[[nodiscard]] model::Module analyze(const std::vector<Unit>&, std::vector<Diagnostic>&);
} // namespace cyal
