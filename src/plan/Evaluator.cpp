#include "plan/Evaluator.h"
#include "plan/Arithmetic.h"
#include "primitives/Primitives.h"
#include "runtime/Voices.h"
#include <cfloat>
#include <limits>
namespace cyal {
static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559);
static_assert(FLT_EVAL_METHOD == 0, "a float operation must be computed as a float");
namespace {
using Operation = Plan::Operation;
// Memory of the instance, and of the voice at work. The preparation has none: it computes for the
// voices ready to start.
struct Memory {
    const Plan& plan;
    void* instance;
    void* voice = nullptr;
    // Where something is kept, from the number of its voices.
    [[nodiscard]] void* of(std::uint32_t voices) const noexcept {
        return !voices ? instance
               : voice ? voice
                       : runtime::at<void*>(instance, plan.voices[voices - 1].model());
    }
};
// A slot is a double, which also holds any float or int exactly, and a bool as 0 or 1.
double call(const Plan& plan, const Plan::Call& call, const double* slots,
            const Memory& memory) noexcept {
    void* objects[primitives::maximumArguments];
    double numbers[primitives::maximumArguments];
    for (std::size_t i = 0; i < call.objects.size(); ++i)
        objects[i] = runtime::at<void*>(memory.of(plan.objects[call.objects[i]].voice),
                                        plan.objects[call.objects[i]].offset);
    for (std::size_t i = 0; i < call.numbers.size(); ++i)
        numbers[i] = slots[call.numbers[i]];
    return primitives::functions()[call.function].run(objects, numbers);
}
// False when a constant is refused.
bool run(const Plan& plan, const Plan::Code& code, double* slots, const Memory& memory) noexcept {
    const auto buffer = [&](const Plan::Instruction& i) -> runtime::Buffer& {
        const auto& b = plan.buffers[i.right];
        return *runtime::at<runtime::Buffer>(memory.of(b.voice), b.offset);
    };
    for (std::size_t at = 0; at < code.size(); ++at) {
        const auto& i = code[at];
        switch (i.operation) {
        case Operation::copy:
            slots[i.target] = slots[i.left];
            break;
        case Operation::toFloat:
            slots[i.target] = static_cast<float>(slots[i.left]);
            break;
        case Operation::toInt:
            slots[i.target] = runtime::integer(slots[i.left]);
            break;
        case Operation::invert:
            slots[i.target] = slots[i.left] == 0;
            break;
        case Operation::floor:
            slots[i.target] = runtime::whole(slots[i.left]);
            break;
        case Operation::look: {
            const auto& table = plan.tables[i.right];
            slots[i.target] = slots[table.first + runtime::placeOf(slots[i.left], table.length)];
            break;
        }
        case Operation::fetch:
            slots[i.target] = runtime::element(buffer(i).data, static_cast<std::uint32_t>(i.type),
                                               plan.buffers[i.right].length, slots[i.left]);
            break;
        case Operation::put:
            runtime::setElement(buffer(i).data, static_cast<std::uint32_t>(i.type),
                                plan.buffers[i.right].length, slots[i.left], slots[i.target]);
            break;
        case Operation::recall:
        case Operation::recallBefore:
            slots[i.target] =
                runtime::recall(buffer(i), slots[i.left], i.operation == Operation::recallBefore);
            break;
        case Operation::record:
            runtime::record(buffer(i), static_cast<float>(slots[i.left]));
            break;
        case Operation::clear:
            buffer(i).filled = 0;
            break;
        case Operation::call:
            slots[i.target] = call(plan, plan.calls[i.left], slots, memory);
            break;
        case Operation::emit: {
            const auto& e = plan.emissions[i.left];
            if (memory.voice)
                runtime::ask(memory.instance, memory.voice, e.kind, slots[e.numbers[0]]);
            else
                runtime::emit(memory.instance, e.kind, e.port, slots[e.numbers[0]],
                              slots[e.numbers[1]], slots[e.numbers[2]]);
            break;
        }
        case Operation::skip:
            at += i.right;
            break;
        case Operation::skipUnless:
            at += slots[i.left] == 0 ? i.right : 0;
            break;
        case Operation::repeat:
            if (++slots[i.target] < slots[i.left])
                at -= i.right + 1;
            break;
        case Operation::require:
            if (slots[i.left] == 0)
                return false;
            break;
        default:
            slots[i.target] = calculate(i.operation, i.type, slots[i.left], slots[i.right]);
        }
    }
    return true;
}
const Plan& planOf(const runtime::Entry* entry) noexcept {
    return *static_cast<const EvaluatedEntry*>(entry)->plan;
}
double* slotsOf(const Plan& plan, void* memory) noexcept {
    return runtime::at<double>(memory, (plan.memorySize + 7) / 8 * 8);
}
runtime::Value value(const Plan::Slot& slot) noexcept {
    return {slot.offset, static_cast<std::uint32_t>(slot.type), slot.initial};
}
// group: of the voice at work, or 0. The slots of the other voices are left alone.
void load(const Plan& plan, double* slots, const Memory& memory, std::uint32_t group) noexcept {
    for (std::size_t i = 0; i < plan.slots.size(); ++i)
        if (const auto& slot = plan.slots[i]; slot.isKept() && (!slot.voice || slot.voice == group))
            slots[i] = runtime::read(memory.of(slot.voice), value(slot));
}
constexpr std::uint32_t everyGroup = ~0u;
void store(const Plan& plan, const double* slots, const Memory& memory, std::uint32_t group,
           Plan::Slot::Kind kind) noexcept {
    for (std::size_t i = 0; i < plan.slots.size(); ++i)
        if (const auto& slot = plan.slots[i];
            slot.kind == kind && (!slot.voice || slot.voice == group || group == everyGroup))
            runtime::write(memory.of(slot.voice), value(slot), slots[i]);
}
std::int32_t prepare(const runtime::Entry* entry, void* memory) {
    const auto& plan = planOf(entry);
    auto* slots = slotsOf(plan, memory);
    for (std::size_t i = 0; i < plan.slots.size(); ++i)
        slots[i] = plan.slots[i].initial;
    slots[plan.sampleRate] = runtime::at<runtime::Header>(memory, 0)->sampleRate;
    slots[plan.quality] = runtime::at<runtime::Header>(memory, 0)->quality;
    const Memory place{plan, memory};
    if (!run(plan, plan.prepare, slots, place))
        return 0;
    store(plan, slots, place, everyGroup, Plan::Slot::Kind::prepared);
    store(plan, slots, place, everyGroup, Plan::Slot::Kind::derived);
    return 1;
}
void event(const runtime::Entry* entry, void* memory, void* voice, std::uint32_t body) {
    const auto& plan = planOf(entry);
    std::uint32_t group = 0;
    if (voice) { // The bodies of each group follow those of the instance.
        const auto count = static_cast<std::uint32_t>(plan.voices[0].events.size());
        body -= static_cast<std::uint32_t>(plan.events.size());
        group = body / count + 1;
        body %= count;
    }
    const auto& code = group ? plan.voices[group - 1].events[body] : plan.events[body];
    if (code.empty())
        return;
    auto* slots = slotsOf(plan, memory);
    const Memory place{plan, memory, voice};
    load(plan, slots, place, group);
    run(plan, code, slots, place);
    store(plan, slots, place, group, Plan::Slot::Kind::state);
    store(plan, slots, place, group, Plan::Slot::Kind::derived);
}
std::uint32_t render(const runtime::Entry* entry, void* memory, void* voice, std::uint32_t number,
                     float* const* signals, float* const* outputs, std::uint32_t begin,
                     std::uint32_t end) {
    const auto& plan = planOf(entry);
    const auto stages = static_cast<std::uint32_t>(plan.stages.size());
    const auto group = voice ? number - stages + 1 : 0;
    const auto& piece = voice ? plan.voices[group - 1].piece : plan.stages[number];
    const std::vector<std::uint32_t> none;
    const auto& results = voice                  ? plan.voices[group - 1].outputs
                          : number + 1 == stages ? plan.outputs
                                                 : none;
    auto* slots = slotsOf(plan, memory);
    const Memory place{plan, memory, voice};
    load(plan, slots, place, group);
    auto frame = begin;
    while (frame < end) {
        runtime::at<runtime::Header>(memory, 0)->frame = frame;
        // Every input before the first output, which may share its memory.
        for (const auto& [slot, signal] : piece.loads)
            slots[slot] = signals[signal][frame];
        run(plan, piece.code, slots, place);
        for (const auto& [slot, signal] : piece.stores)
            signals[signal][frame] = static_cast<float>(slots[slot]);
        for (std::size_t c = 0; c < results.size(); ++c)
            outputs[c][frame] = static_cast<float>(slots[results[c]]);
        ++frame;
        if (voice && static_cast<runtime::Voice*>(voice)->ended)
            break;
    }
    store(plan, slots, place, group, Plan::Slot::Kind::state);
    return frame;
}
} // namespace
std::uint64_t evaluatorMemory(const Plan& plan) noexcept {
    return (plan.memorySize + 7) / 8 * 8 + plan.slots.size() * sizeof(double);
}
void useEvaluator(EvaluatedEntry& entry) noexcept {
    entry.shown.initialize = runtime::initialize;
    entry.shown.prepare = runtime::prepare;
    entry.shown.start = runtime::start;
    entry.shown.reset = runtime::reset;
    entry.shown.process = runtime::process;
    entry.shown.save = runtime::save;
    entry.shown.restore = runtime::restore;
    entry.shown.view = runtime::view;
    entry.shown.place = runtime::place;
    entry.shown.exchange = runtime::exchange;
    entry.shown.sounding = runtime::sounding;
    entry.shown.examine = runtime::examine;
    entry.shown.give = runtime::give;
    entry.shown.takeBack = runtime::takeBack;
    entry.voices = entry.groupCount ? &runtime::voiceWork : nullptr;
    entry.prepareCode = prepare;
    entry.eventCode = event;
}
runtime::Render evaluatorRender() noexcept {
    return render;
}
} // namespace cyal
