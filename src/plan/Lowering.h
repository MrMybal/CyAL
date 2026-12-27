#pragma once
#include "plan/Plan.h"
#include "semantics/Model.h"
#include <optional>
namespace cyal {
struct Lowered {
    EntryDescription description;
    Plan plan;
};
// Flattens a public processor and its nodes. The size counts everything created for the module so
// far. Past the limit, the result is empty and an error is added.
[[nodiscard]] std::optional<Lowered> lower(const model::Module&, const model::Processor& entry,
                                           std::uint32_t& size, std::vector<Diagnostic>&);
} // namespace cyal
