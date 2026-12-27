#pragma once
#include "plan/Plan.h"
#include "runtime/Runtime.h"
namespace cyal {
// Reference meaning of the language: one operation at a time, in the written order, at the
// declared precision. Compiled versions are compared to it. It uses the runtime of the modules,
// with these functions in the place of compiled code.
struct EvaluatedEntry : runtime::Entry {
    const Plan* plan = nullptr;
};
void useEvaluator(EvaluatedEntry&) noexcept;
// Computes any stage and any voice.
[[nodiscard]] runtime::Render evaluatorRender() noexcept;
// Memory of an instance: the one of the plan, then a double per slot.
[[nodiscard]] std::uint64_t evaluatorMemory(const Plan&) noexcept;
} // namespace cyal
