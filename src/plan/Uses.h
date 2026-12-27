#pragma once
#include "plan/Plan.h"
namespace cyal {
// Calls use(slot, written) for every slot that an operation touches.
template <class F> void eachSlot(const Plan& plan, const Plan::Instruction& i, F use) {
    using Operation = Plan::Operation;
    switch (i.operation) {
    case Operation::skip:
    case Operation::clear:
        break;
    case Operation::call:
        for (const auto slot : plan.calls[i.left].numbers)
            use(slot, false);
        use(i.target, true);
        break;
    case Operation::emit:
        for (const auto slot : plan.emissions[i.left].numbers)
            use(slot, false);
        break;
    case Operation::skipUnless:
    case Operation::require:
    case Operation::record:
        use(i.left, false);
        break;
    case Operation::put:
        use(i.left, false);
        use(i.target, false);
        break;
    case Operation::repeat: // On the right, a distance.
    case Operation::look:   // On the right, the place of a table or of a buffer.
    case Operation::fetch:
    case Operation::recall:
    case Operation::recallBefore:
        use(i.left, false);
        use(i.target, true);
        break;
    default:
        use(i.left, false);
        use(i.right, false);
        use(i.target, true);
    }
}
} // namespace cyal
