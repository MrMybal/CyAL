#include "plan/Lowering.h"
#include "Apart.h"
#include "Report.h"
#include "plan/Uses.h"
#include "primitives/Primitives.h"
#include "runtime/Voices.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
#include <span>
namespace cyal {
namespace {
using Slot = std::uint32_t;
// By channel; a single slot for a plain value. The other ports have no slot: for an input, the
// number of the input of the entry that feeds it, if any; for a MIDI output, the outputs of the
// entry that it reaches.
using Signal = std::vector<Slot>;
struct Wire {
    Signal slots;
    Slot connected = 0; // A bool.
    bool fed = false;   // Has a cable.
    // How late the signal is and how long it lasts, in frames, once the host has prepared.
    // Without a value: not at all.
    std::optional<Slot> late, tail;
};
using Operation = Plan::Operation;
using SlotKind = Plan::Slot::Kind;
class Lowering {
  public:
    Lowering(const model::Module& module, std::uint32_t& size) : module_(module), size_(size) {}
    std::optional<Lowered> run(const model::Processor& entry) {
        auto& [description, plan] = result_;
        const auto path = module_.name + '/' + entry.name;
        description.name = entry.name;
        description.path = path;
        description.role = entry.role;
        plan.stages.emplace_back();
        frame_ = code_ = &plan.stages.back().code;
        plan.memorySize = sizeof(runtime::Header);
        const auto settings = static_cast<std::uint32_t>(entry.parameters.size());
        plan.settings = reserve(settings * sizeof(CyalSetting), alignof(CyalSetting));
        plan.active = reserve(settings * sizeof(std::uint32_t), alignof(std::uint32_t));
        silence_ = constant(NumberType::float32, 0);
        nothing_ = constant(NumberType::float64, 0);
        always_ = constant(NumberType::boolean, 1);
        never_ = constant(NumberType::boolean, 0);
        // Always there: the evaluator and the host agree on them.
        plan.sampleRate = slot(SlotKind::prepared, NumberType::float64, 0);
        plan.quality = slot(SlotKind::prepared, NumberType::float64, 0);
        std::vector<Wire> ports(entry.ports.size());
        const model::Port* song = nullptr;
        for (std::size_t i = 0; i < entry.ports.size(); ++i) {
            const auto& port = entry.ports[i];
            auto& slots = ports[i].slots;
            description.ports.push_back(port);
            if (port.kind == PortKind::midi)
                slots.push_back(port.output ? plan.midiOutputs++ : plan.midiInputs++);
            if (port.kind == PortKind::transport) {
                slots.push_back(0);
                song = &port;
            }
            if (port.output || port.kind != PortKind::audio)
                continue;
            for (std::uint32_t c = 0; c < port.channels; ++c) {
                slots.push_back(temporary(NumberType::float32));
                plan.inputs.push_back(slots.back());
            }
            ports[i].fed = true;
            ports[i].connected =
                port.optional ? slot(SlotKind::parameter, NumberType::boolean, 0) : always_;
            plan.connections.push_back(port.optional ? ports[i].connected : 0);
        }
        std::vector<Slot> parameters;
        for (std::uint32_t i = 0; i < entry.parameters.size(); ++i) {
            const auto& p = entry.parameters[i];
            description.parameters.push_back(p);
            description.parameters.back().target =
                target(entry, i, path, &model::Processor::parameters);
            parameters.push_back(slot(SlotKind::parameter, p.type, p.initial));
        }
        for (const auto& control : entry.controls)
            description.controls.push_back({control.name, control.id});
        for (std::uint32_t i = 0; i < entry.resources.size(); ++i) {
            const auto& r = entry.resources[i];
            description.resources.push_back(r);
            description.resources.back().target =
                target(entry, i, path, &model::Processor::resources);
            plan.resources.push_back(object(primitives::resourceType));
            for (const auto* name : {"/before", "/elapsed", "/length"})
                resourceFields_.push_back({path + '/' + r.id + name, runtime::resourceFormat});
        }
        plan.parameters = parameters;
        bodies_ = runtime::bodiesOf(static_cast<std::uint32_t>(parameters.size()), plan.midiInputs,
                                    static_cast<std::uint32_t>(entry.controls.size()));
        plan.events.resize(bodies_.count);
        for (std::uint32_t i = 0; i < runtime::maximumArguments; ++i)
            arguments_[i] =
                placed(SlotKind::prepared, NumberType::float64, 0,
                       static_cast<std::uint32_t>(offsetof(runtime::Header, arguments) + 8 * i));
        if (song)
            followSong(path + '/' + song->id);
        expand(entry, path, ports, parameters, plan.resources);
        if (size_ > maximumSize)
            return std::nullopt; // Some outputs may have no slot.
        std::vector<Wire*> outputs;
        std::vector<std::string> paths;
        for (std::size_t i = 0; i < entry.ports.size(); ++i)
            if (isSignal(entry.ports[i]) && entry.ports[i].output) {
                outputs.push_back(&ports[i]);
                paths.push_back(path + '/' + entry.ports[i].id);
            }
        const auto late = align(outputs, paths);
        const auto tail = longest(outputs);
        announce(plan.latency, late);
        announce(plan.tail, tail);
        passFrame(plan.voices.empty());
        for (std::size_t i = 0; i < entry.ports.size(); ++i) {
            const auto& port = entry.ports[i];
            if (!port.output || !isSignal(port))
                continue;
            if (port.kind == PortKind::control)
                ports[i].slots = {limited(ports[i].slots[0], port.bipolar ? -1 : 0, 1)};
            plan.outputs.insert(plan.outputs.end(), ports[i].slots.begin(), ports[i].slots.end());
        }
        if (size_ > maximumSize)
            return std::nullopt;
        // Saved values come in this order: numbers, objects, resources, then those of each group
        // of voices.
        for (const auto* fields : {&objectFields_, &resourceFields_, &voiceFields_})
            description.fields.insert(description.fields.end(), fields->begin(), fields->end());
        std::size_t voiceOutputs = 0;
        for (const auto& voices : plan.voices) {
            voiceOutputs = std::max(voiceOutputs, voices.outputs.size());
            for (const auto& p : voices.parameters)
                description.parameters[p.parameter].perNote =
                    description.parameters[p.parameter].modulatable;
        }
        link();
        plan.pointers = reserve((plan.inputs.size() + plan.sums + voiceOutputs) * sizeof(void*),
                                alignof(void*));
        plan.memorySize = aligned(plan.memorySize, plan.memoryAlignment);
        return std::move(result_);
    }
    // Why there is no result.
    [[nodiscard]] Diagnostic failure(const model::Processor& entry) const {
        const auto name = '\'' + entry.name + '\'';
        if (deep_)
            return {DiagnosticCode::tooDeep,
                    Severity::error,
                    entry.span,
                    "the expressions of " + name +
                        " are too nested once the functions are unfolded",
                    {},
                    {}};
        return {DiagnosticCode::programTooLarge,
                Severity::error,
                entry.span,
                work_ > maximumWork
                    ? "the loops of " + name + " ask for more than " + std::to_string(maximumWork) +
                          " operations at once"
                    : "the module becomes too large once the nodes and the functions of " + name +
                          " are expanded (limit: " + std::to_string(maximumSize) + " elements)",
                {},
                {}};
    }

  private:
    static constexpr std::uint32_t maximumSize = 1 << 18;
    static constexpr std::uint64_t maximumWork = 1 << 22;   // Operations, the turns included.
    static constexpr std::uint64_t maximumMemory = 1 << 30; // Of an instance, in bytes.
    // Of the calls of evaluate and run inside each other: the thread of a host has little stack.
    static constexpr std::uint32_t maximumLevel = 520; // An expression in branches takes 512.
    void stop() noexcept {
        size_ = maximumSize + 1;
    }
    // A few nested declarations can describe billions of nodes: everything created is counted,
    // and nothing more is created past the limit.
    bool grow() noexcept {
        size_ += size_ <= maximumSize;
        return size_ <= maximumSize;
    }
    static std::uint64_t aligned(std::uint64_t value, std::uint64_t alignment) noexcept {
        return (value + alignment - 1) / alignment * alignment;
    }
    // Where something is kept. A voice has its states and what depends on its note, then its
    // buffers, then the settings, which most voices share.
    enum class Region : std::uint8_t { instance, own, rooms, settings };
    struct Space {
        std::uint64_t size = 0, alignment = 8;
    };
    [[nodiscard]] Region ownRegion() const noexcept {
        return voice_ ? Region::own : Region::instance;
    }
    // Place in a region of the present voice.
    std::uint32_t reserve(Region region, std::uint64_t size, std::uint64_t alignment) {
        if (region == Region::instance)
            return reserve(size, alignment);
        auto& space = spaces_[static_cast<std::size_t>(region)];
        const auto offset = aligned(space.size, alignment);
        space = {offset + size, std::max(space.alignment, alignment)};
        return static_cast<std::uint32_t>(offset);
    }
    // Place in the memory of an instance.
    std::uint32_t reserve(std::uint64_t size, std::uint64_t alignment) {
        auto& plan = result_.plan;
        const auto offset = aligned(plan.memorySize, alignment);
        plan.memorySize = offset + size;
        plan.memoryAlignment = std::max(plan.memoryAlignment, alignment);
        return static_cast<std::uint32_t>(offset);
    }
    Slot placed(SlotKind kind, NumberType type, double initial, std::uint32_t offset,
                Region region = Region::instance) {
        auto& slots = result_.plan.slots;
        slots.push_back(
            {kind, type, offset, initial, region == Region::instance ? 0 : voiceNumber()});
        if (region == Region::settings)
            settingSlots_.push_back(static_cast<Slot>(slots.size() - 1));
        return static_cast<Slot>(slots.size() - 1);
    }
    Slot slot(SlotKind kind, NumberType type, double initial) {
        return slot(kind, type, initial, kind == SlotKind::state ? ownRegion() : Region::instance);
    }
    Slot slot(SlotKind kind, NumberType type, double initial, Region region) {
        if (!grow())
            return 0;
        const std::uint32_t size = type == NumberType::float64   ? 8
                                   : type == NumberType::boolean ? 1
                                                                 : 4;
        return placed(kind, type, initial,
                      kind >= SlotKind::parameter ? reserve(region, size, size) : 0, region);
    }
    // Of the present group, as in a slot.
    [[nodiscard]] std::uint32_t voiceNumber() const noexcept {
        return static_cast<std::uint32_t>(result_.plan.voices.size());
    }
    Slot constant(NumberType type, double value) {
        return slot(SlotKind::constant, type, value);
    }
    Slot fixed(NumberType type, double value) { // Where a local name hides the one above.
        return constant(type, value);
    }
    Slot temporary(NumberType type) {
        return slot(SlotKind::temporary, type, 0);
    }
    std::uint32_t object(std::uint32_t type, Region region = Region::instance) {
        if (!grow())
            return 0;
        const auto& layout = *primitives::types()[type].layout;
        auto& objects = result_.plan.objects;
        objects.push_back({type, reserve(region, layout.size, layout.alignment), false,
                           region == Region::instance ? 0 : voiceNumber()});
        if (region == Region::settings)
            settingObjects_.push_back(static_cast<std::uint32_t>(objects.size() - 1));
        return static_cast<std::uint32_t>(objects.size() - 1);
    }
    std::size_t add(const Plan::Instruction& instruction) {
        work_ += turns_;
        if (work_ > maximumWork)
            stop();
        if (grow())
            code_->push_back(instruction);
        return code_->size();
    }
    static bool isSignal(const model::Port& port) noexcept {
        return port.kind == PortKind::audio || port.kind == PortKind::control;
    }
    // NaN stays as it is.
    Slot limited(Slot value, double low, double high) {
        constexpr auto type = NumberType::float32;
        const auto above = emit(Operation::greater, type, constant(type, low), value);
        return emit(Operation::lesser, type, constant(type, high), above);
    }
    // --- Delays and arrays ---
    std::uint32_t buffer(Plan::Buffer made, const std::string& path) {
        if (!grow())
            return 0;
        auto& plan = result_.plan;
        made.offset = reserve(voice_ ? Region::rooms : Region::instance, sizeof(runtime::Buffer),
                              alignof(runtime::Buffer));
        made.voice = voice_ ? voiceNumber() : 0;
        plan.buffers.push_back(made);
        result_.description.buffers.push_back(
            {path, made.array, made.type, voice_ ? voice_->places : 1});
        return static_cast<std::uint32_t>(plan.buffers.size() - 1);
    }
    // --- What the host learns once it has prepared: latency and tail, in frames ---
    // Runs the function with the code of the preparation.
    template <class F> auto whenPreparing(F work) {
        const auto before = std::exchange(code_, &result_.plan.prepare);
        auto result = work();
        code_ = before;
        return result;
    }
    // A number of frames that the preparation gives to the frames and to the runtime, as a double.
    Slot kept(Slot value) {
        const auto result = slot(SlotKind::prepared, NumberType::float64, 0);
        copy(result, value);
        return result;
    }
    void announce(Slot& place, const std::optional<Slot>& frames) {
        place = whenPreparing([&] { return kept(frames.value_or(nothing_)); });
    }
    std::optional<Slot> most(const std::optional<Slot>& a, const std::optional<Slot>& b) {
        if (!a || !b || *a == *b)
            return a ? a : b;
        return whenPreparing([&] { return emit(Operation::greater, NumberType::float64, *a, *b); });
    }
    std::optional<Slot> sum(const std::optional<Slot>& a, const std::optional<Slot>& b) {
        if (!a || !b)
            return a ? a : b;
        return whenPreparing([&] { return emit(Operation::add, NumberType::float64, *a, *b); });
    }
    std::optional<Slot> longest(const std::vector<Wire*>& wires) {
        std::optional<Slot> result;
        for (const auto* wire : wires)
            if (wire->fed)
                result = most(result, wire->tail);
        return result;
    }
    // Delays the signals that are early, so that all of them are as late as the last one.
    std::optional<Slot> align(const std::vector<Wire*>& wires,
                              const std::vector<std::string>& paths) {
        std::optional<Slot> late;
        for (const auto* wire : wires)
            if (wire->fed)
                late = most(late, wire->late);
        for (std::size_t i = 0; i < wires.size(); ++i) {
            auto& wire = *wires[i];
            if (!wire.fed || wire.late == late)
                continue;
            const auto missing = whenPreparing([&] {
                return kept(emit(Operation::subtract, NumberType::float64, *late,
                                 wire.late.value_or(nothing_)));
            });
            for (std::size_t c = 0; c < wire.slots.size(); ++c) {
                Plan::Buffer made;
                made.longest = missing;
                const auto delay = buffer(made, paths[i] + "/alignment/" + std::to_string(c));
                add({Operation::record, NumberType::float32, 0, wire.slots[c], delay});
                wire.slots[c] = temporary(NumberType::float32);
                add({Operation::recall, NumberType::float32, wire.slots[c], missing, delay});
            }
            wire.late = late;
        }
        return late;
    }
    // Refuses the preparation when a number of frames makes no sense.
    Slot checked(Slot frames, bool whole) {
        constexpr auto type = NumberType::float64;
        const auto require = [&](Slot accepted) {
            add({Operation::require, NumberType::boolean, accepted, accepted, accepted});
        };
        if (whole) {
            const auto near = emit(Operation::add, type, frames, constant(type, 0.5));
            frames = emit(Operation::floor, type, near, near);
            require(
                emit(Operation::lessEqual, type, frames, constant(type, runtime::maximumFrames)));
        }
        require(emit(Operation::lessEqual, type, nothing_, frames));
        return frames;
    }
    Slot emit(Operation operation, NumberType type, Slot left, Slot right) {
        const auto result = operation == Operation::less || operation == Operation::lessEqual ||
                                    operation == Operation::equal
                                ? NumberType::boolean
                            : operation == Operation::toFloat ? NumberType::float32
                            : operation == Operation::toInt   ? NumberType::int32
                                                              : type;
        const auto target = temporary(result);
        add({operation, type, target, left, right});
        return target;
    }
    void copy(Slot target, Slot source) {
        add({Operation::copy, result_.plan.slots[target].type, target, source, source});
    }
    Slot copied(Slot source) {
        const auto target = temporary(result_.plan.slots[source].type);
        copy(target, source);
        return target;
    }
    // A jump is written first, and gets its length once the code it passes over is known.
    void land(std::size_t jump) {
        if (size_ <= maximumSize)
            (*code_)[jump - 1].right = static_cast<std::uint32_t>(code_->size() - jump);
    }
    static const char* format(NumberType type) noexcept {
        return type == NumberType::float32   ? "float32"
               : type == NumberType::float64 ? "float64"
               : type == NumberType::int32   ? "int32"
                                             : "bool";
    }
    void field(std::string path, NumberType type) {
        if (voice_)
            voiceFields_.push_back({std::move(path), format(type), voice_->places});
        else
            result_.description.fields.push_back({std::move(path), format(type)});
    }
    static std::uint32_t inner(const model::Parameter& p) noexcept {
        return p.parameter;
    }
    static std::uint32_t inner(const model::Resource& r) noexcept {
        return r.resource;
    }
    // Path of what a parameter or a resource stands for.
    template <class T>
    std::string target(const model::Processor& p, std::uint32_t index, const std::string& path,
                       std::vector<T> model::Processor::* list) const {
        const auto& found = (p.*list)[index];
        if (!found.published)
            return path + '/' + found.id;
        const auto& node = p.nodes[found.node];
        return target(module_.processors[node.processor], inner(found), path + '/' + node.id, list);
    }
    // The position of the song belongs to the instance: it is saved and continued like the rest.
    void followSong(const std::string& path) {
        static constexpr const char* names[] = {
            "beat", "tempo", "tempoIncrement", "barStart", "beatsPerBar", "elapsed", "moving"};
        static_assert(std::size(names) == runtime::clockFields);
        auto& plan = result_.plan;
        for (const auto* name : names) {
            clock_.push_back(slot(SlotKind::state, NumberType::float64, 0));
            plan.states.push_back(clock_.back());
            result_.description.fields.push_back({path + '/' + name, runtime::songFormat});
        }
        plan.clock = clock_;
    }
    // At the end of a piece of the program: the next frame of the song. With voices, the runtime
    // gives each piece the time it starts from, and a piece without code needs none.
    void passFrame(bool always) {
        if (clock_.empty() || (!always && code_->empty()))
            return;
        copy(clock_[runtime::clockElapsed],
             emit(Operation::add, NumberType::float64, clock_[runtime::clockElapsed],
                  clock_[runtime::clockMoving]));
    }
    Slot song(model::SongValue value) {
        using Value = model::SongValue;
        constexpr auto type = NumberType::float64;
        const auto operate = [&](Operation o, Slot a, Slot b) { return emit(o, type, a, b); };
        const auto beat = clock_[runtime::clockBeat], tempo = clock_[runtime::clockTempo],
                   n = clock_[runtime::clockElapsed], bar = clock_[runtime::clockBeatsPerBar],
                   first = clock_[runtime::clockBarStart];
        const auto added = [&] {
            return operate(Operation::multiply, clock_[runtime::clockIncrement], n);
        };
        switch (value) {
        case Value::playing:
            return emit(Operation::less, type, constant(type, 0), clock_[runtime::clockMoving]);
        case Value::tempo:
            return operate(Operation::add, tempo, added());
        case Value::beatsPerBar:
            return bar;
        case Value::beat: {
            // As the host does: the tempo grows by the same amount at each frame.
            const auto grown = operate(Operation::divide,
                                       operate(Operation::multiply, added(),
                                               operate(Operation::subtract, n, constant(type, 1))),
                                       constant(type, 2));
            const auto minutes =
                operate(Operation::multiply, constant(type, 60), result_.plan.sampleRate);
            return operate(
                Operation::add, beat,
                operate(Operation::divide,
                        operate(Operation::add, operate(Operation::multiply, tempo, n), grown),
                        minutes));
        }
        case Value::barStart:
            break;
        }
        // The bar that holds the present beat; without a signature, there is no other bar.
        const auto result = copied(first);
        const auto has = emit(Operation::less, type, constant(type, 0), bar);
        const auto unless = add({Operation::skipUnless, NumberType::boolean, has, has, 0});
        const auto bars =
            operate(Operation::divide, operate(Operation::subtract, song(Value::beat), first), bar);
        copy(result,
             operate(Operation::add, first,
                     operate(Operation::multiply, operate(Operation::floor, bars, bars), bar)));
        land(unless);
        return result;
    }
    // --- Sample bodies ---
    // What a name stands for at one point of the code. A value usually keeps the slot where it
    // was computed. A variable assigned in a branch gets slots of its own, written in place.
    struct Variable {
        Signal slots;
        bool own = false;
    };
    struct Scope {
        const model::Processor& processor;
        const std::vector<Slot>& parameters;
        const std::vector<Wire>& wires;
        // By declaration, then by channel: slots, objects or buffers.
        std::vector<Signal> memories;
        std::vector<std::uint32_t> constants;         // Slots, objects or tables.
        std::vector<Variable> ports, locals, numbers; // numbers: by memory.
        int depth = 0;                                // Of branches.
        std::vector<std::set<std::uint32_t>> reads{}; // By constant: parameters of the entry.
        // Of a function: where its value goes, and the jumps to its end.
        Slot result = 0;
        std::vector<std::size_t> returns{};
        const std::vector<std::uint32_t>* resources = nullptr; // Objects, by declaration.
    };
    using Target = model::Statement::Target;
    static Variable& variable(Scope& scope, Target target, std::uint32_t index) {
        return (target == Target::port    ? scope.ports
                : target == Target::local ? scope.locals
                                          : scope.numbers)[index];
    }
    // Written later under the same number: a value to keep needs a copy.
    bool changes(Slot slot) const {
        return own_.contains(slot) || result_.plan.slots[slot].kind == SlotKind::state;
    }
    static bool isNumber(const model::Memory& memory) noexcept {
        return !memory.object && !memory.delay && !memory.length;
    }
    void sample(const model::Processor& p, const std::string& path, std::vector<Wire>& ports,
                const std::vector<Slot>& parameters, const std::vector<std::uint32_t>& resources) {
        Scope scope{p, parameters, ports, {}, {}, {}, {}, {}, 0};
        scope.resources = &resources;
        declare(scope, path);
        const auto own = whenPreparing([&] { return timing(scope); });
        // One frame number is the same for everything that the processor computes at once.
        std::vector<Wire*> inputs;
        std::vector<std::string> paths;
        for (std::size_t i = 0; i < ports.size(); ++i)
            if (!p.ports[i].output && p.ports[i].kind == PortKind::audio) {
                inputs.push_back(&ports[i]);
                paths.push_back(path + '/' + p.ports[i].id);
            }
        const auto late = sum(align(inputs, paths), own.first);
        const auto tail = sum(longest(inputs), own.second);
        for (const auto& port : ports)
            scope.ports.push_back({port.slots, false});
        body(p.sample, scope);
        for (std::size_t i = 0; i < ports.size(); ++i) {
            ports[i].slots = scope.ports[i].slots;
            if (p.ports[i].output && isSignal(p.ports[i])) {
                ports[i].fed = true;
                ports[i].connected = always_;
                ports[i].late = late;
                ports[i].tail = tail;
            }
        }
        result_.description.unrepeatable = result_.description.unrepeatable || p.unrepeatable;
        for (const auto& event : p.events)
            for (const auto place : answers(p, event, ports, parameters)) {
                code_ = &bodyAt(place);
                body(event.body, scope, given(event));
                code_ = frame_;
            }
    }
    Plan::Code& bodyAt(std::uint32_t place) {
        return voice_ ? voice_->events[place] : result_.plan.events[place];
    }
    // The parameter of the entry behind a slot, unless the host cannot reach it.
    std::optional<std::uint32_t> hostParameter(Slot slot) const {
        if (voice_) {
            for (const auto& p : voice_->parameters)
                if (p.slot == slot)
                    return p.parameter;
            return std::nullopt;
        }
        const auto& known = result_.plan.parameters;
        const auto host = std::find(known.begin(), known.end(), slot);
        return host == known.end()
                   ? std::nullopt
                   : std::optional(static_cast<std::uint32_t>(host - known.begin()));
    }
    // Where an event is handled among the bodies of the entry, or of a voice. Nowhere for a
    // setting that the
    // host cannot reach, or for an input that receives nothing.
    std::vector<std::uint32_t> answers(const model::Processor& p, const model::Event& event,
                                       const std::vector<Wire>& ports,
                                       const std::vector<Slot>& parameters) const {
        using Source = model::Event::Source;
        if (event.body.statements.empty())
            return {};
        switch (event.source) {
        case Source::parameter:
            if (const auto host = hostParameter(parameters[event.index]))
                return {*host};
            return {};
        case Source::change:
            return {bodies_.changes + event.index};
        case Source::transport:
            if (ports[event.index].slots.empty())
                return {};
            return {(voice_ ? voiceBodies_.transport : bodies_.transport) + event.kind};
        case Source::note:
            if (ports[event.index].slots.empty())
                return {};
            return {event.kind ? voiceBodies_.off : voiceBodies_.on};
        case Source::midi:
            break;
        }
        const auto written = [&](std::uint32_t kind) {
            return std::any_of(p.events.begin(), p.events.end(), [&](const auto& e) {
                return e.source == Source::midi && e.index == event.index && e.kind == kind;
            });
        };
        std::vector<std::uint32_t> result;
        for (const auto input : ports[event.index].slots)
            for (std::uint32_t kind = 0; kind < CYAL_MIDI_KINDS; ++kind) {
                // A note that stops at once also goes up, for a program that does not tell them
                // apart: no note is left behind.
                const auto told = kind == CYAL_NOTE_STOP && !written(kind) && written(CYAL_NOTE_OFF)
                                      ? static_cast<std::uint32_t>(CYAL_NOTE_OFF)
                                      : kind;
                if (event.kind == told || (event.kind == model::Event::every && !written(told)))
                    result.push_back(bodies_.midi + input * CYAL_MIDI_KINDS + kind);
            }
        return result;
    }
    // The arguments that the body names, in the order of the language.
    std::vector<Slot> given(const model::Event& event) const {
        std::vector<Slot> all;
        if (event.source == model::Event::Source::midi) {
            if (event.kind != CYAL_PRESSURE && event.kind != CYAL_PITCH_BEND)
                all.push_back(arguments_[0]);
            if (event.kind != CYAL_PROGRAM && event.kind != CYAL_NOTE_STOP)
                all.push_back(arguments_[1]);
            all.push_back(arguments_[2]);
        } else if (event.source == model::Event::Source::change ||
                   event.source == model::Event::Source::note) {
            all.push_back(arguments_[0]);
        }
        all.resize(event.arguments);
        return all;
    }
    void declare(Scope& scope, const std::string& path) {
        auto& plan = result_.plan;
        for (const auto& memory : scope.processor.memories) {
            auto& places = scope.memories.emplace_back();
            for (std::uint32_t c = 0; c < std::max(memory.channels, 1u); ++c) {
                const auto own =
                    path + '/' + memory.id + (memory.channels ? '/' + std::to_string(c) : "");
                if (memory.object) {
                    places.push_back(object(*memory.object, ownRegion()));
                    (voice_ ? voice_->memories : plan.memories).push_back(places.back());
                    const auto& type = primitives::types()[*memory.object];
                    for (const auto name : type.fields)
                        if (grow())
                            (voice_ ? voiceObjectFields_ : objectFields_)
                                .push_back({own + '/' + std::string(name), std::string(type.format),
                                            voice_ ? voice_->places : 1});
                } else if (memory.delay || memory.length) {
                    Plan::Buffer made;
                    made.array = !memory.delay;
                    made.type = memory.type;
                    made.length = memory.length;
                    made.initial = memory.initial;
                    places.push_back(buffer(made, own));
                } else {
                    places.push_back(slot(SlotKind::state, memory.type, memory.initial));
                    (voice_ ? voice_->states : plan.states).push_back(places.back());
                    field(own, memory.type);
                }
            }
        }
        code_ = &plan.prepare;
        for (const auto& constant : scope.processor.constants) {
            if (constant.derived) {
                derive(constant, scope);
                continue;
            }
            scope.reads.emplace_back();
            if (constant.object) {
                scope.constants.push_back(object(*constant.object));
                const auto accepted = call(*constant.value, scope, scope.constants.back())[0];
                add({Operation::require, NumberType::boolean, accepted, accepted, accepted});
                continue;
            }
            Signal values;
            for (const auto& item : constant.values)
                values.push_back(evaluate(*item, scope)[0]);
            if (constant.value)
                values.push_back(evaluate(*constant.value, scope)[0]);
            const auto first = keep(SlotKind::prepared, constant, scope, Region::instance);
            for (std::size_t i = 0; i < values.size() && size_ <= maximumSize; ++i)
                copy(first + static_cast<Slot>(i), values[i]);
        }
        for (std::size_t i = 0; i < scope.memories.size(); ++i)
            if (const auto& memory = scope.processor.memories[i]; memory.delay && memory.size) {
                const auto longest = kept(checked(evaluate(*memory.size, scope)[0], false));
                for (const auto place : scope.memories[i])
                    if (size_ <= maximumSize)
                        plan.buffers[place].longest = longest;
            }
        code_ = frame_;
    }
    // Slots of a constant, one after the other: a table is read by place. Returns the first one.
    Slot keep(SlotKind kind, const model::Prepared& constant, Scope& scope, Region region) {
        auto& plan = result_.plan;
        const auto count = std::max<std::size_t>(constant.values.size(), 1);
        const auto first = static_cast<Slot>(plan.slots.size());
        for (std::size_t i = 0; i < count; ++i)
            slot(kind, constant.type, 0, region);
        scope.constants.push_back(size_ <= maximumSize ? first : 0);
        if (!constant.values.empty()) {
            plan.tables.push_back({first, static_cast<std::uint32_t>(count)});
            scope.constants.back() = static_cast<std::uint32_t>(plan.tables.size() - 1);
        }
        return first;
    }
    // Parameters of the entry that an expression depends on, and values of the note.
    static constexpr std::uint32_t noteRead = 1u << 24;
    void findReads(const model::Expression& e, const Scope& scope,
                   std::set<std::uint32_t>& found) const {
        using Kind = model::Expression::Kind;
        if (e.kind == Kind::parameter)
            if (const auto host = hostParameter(scope.parameters[e.index]))
                found.insert(*host);
        if (e.kind == Kind::note && hears(scope))
            found.insert(noteRead + e.index);
        if (e.kind == Kind::prepared || (e.kind == Kind::element && e.prepared))
            found.insert(scope.reads[e.index].begin(), scope.reads[e.index].end());
        for (const auto* inside : {e.left.get(), e.right.get()})
            if (inside)
                findReads(*inside, scope, found);
        for (const auto& argument : e.arguments)
            if (argument.number)
                findReads(*argument.number, scope, found);
    }
    // Computed three times: with the initial values when the host prepares, where settings that
    // are impossible are refused; with all the present ones; and after each change of one of them,
    // where settings that are impossible leave the last ones.
    void derive(const model::Prepared& constant, Scope& scope) {
        auto& plan = result_.plan;
        std::vector<Slot> initial;
        for (const auto parameter : scope.parameters) {
            const auto known = plan.slots[parameter];
            initial.push_back(known.kind == SlotKind::parameter ? fixed(known.type, known.initial)
                                                                : parameter);
        }
        std::set<std::uint32_t> reads;
        for (const auto& value : constant.values)
            findReads(*value, scope, reads);
        if (constant.value)
            findReads(*constant.value, scope, reads);
        // A value that depends on the note belongs to one voice; the voices share the other ones.
        const bool shares = voice_ && reads.lower_bound(noteRead) == reads.end();
        const auto region = shares ? Region::settings : ownRegion();
        Slot first = 0;
        if (constant.object) {
            scope.constants.push_back(object(*constant.object, region));
            if (size_ <= maximumSize)
                plan.objects.back().derived = true;
        } else {
            first = keep(SlotKind::derived, constant, scope, region);
        }
        const auto compute = [&](Scope& from, bool refuse) {
            if (constant.object) {
                const auto accepted = call(*constant.value, from, scope.constants.back())[0];
                if (refuse)
                    add({Operation::require, NumberType::boolean, accepted, accepted, accepted});
                return;
            }
            Signal values;
            for (const auto& item : constant.values)
                values.push_back(evaluate(*item, from)[0]);
            if (constant.value)
                values.push_back(evaluate(*constant.value, from)[0]);
            for (std::size_t i = 0; i < values.size() && size_ <= maximumSize; ++i)
                copy(first + static_cast<Slot>(i), values[i]);
        };
        Scope before{scope.processor, initial, scope.wires, {}, scope.constants, {}, {}, {}, 0};
        firstNote_ = true;
        compute(before, true);
        firstNote_ = false;
        Plan::Code work;
        code_ = &work;
        compute(scope, false);
        std::vector<std::uint32_t> places{!voice_  ? bodies_.derived
                                          : shares ? voiceBodies_.allSettings
                                                   : voiceBodies_.allOwn};
        for (const auto read : reads)
            places.push_back(read >= noteRead ? voiceBodies_.values + (read - noteRead)
                             : shares         ? voiceBodies_.settings + read
                                              : read);
        for (const auto place : places) {
            code_ = &bodyAt(place);
            for (const auto& instruction : work)
                add(instruction);
        }
        code_ = &plan.prepare;
        scope.reads.push_back(std::move(reads));
    }
    // Latency and tail of one processor, without what comes before it.
    std::pair<std::optional<Slot>, std::optional<Slot>> timing(Scope& scope) {
        const auto& p = scope.processor;
        std::optional<Slot> late, tail;
        if (p.latency)
            late = checked(evaluate(*p.latency, scope)[0], true);
        const auto has = [&](PortKind kind) {
            return std::any_of(p.ports.begin(), p.ports.end(),
                               [&](const auto& port) { return !port.output && port.kind == kind; });
        };
        // Nothing lasts without a memory, a song or a sound of its own.
        const bool lasts = !p.memories.empty() || has(PortKind::transport) ||
                           (!has(PortKind::audio) && !has(PortKind::midi) && !has(PortKind::note));
        if (p.tail)
            tail = checked(evaluate(*p.tail, scope)[0], false);
        else if (p.endless || lasts)
            tail = constant(NumberType::float64, std::numeric_limits<double>::infinity());
        return {late, tail};
    }
    void body(const model::Body& body, Scope& scope, const std::vector<Slot>& arguments = {}) {
        const auto& memories = scope.processor.memories;
        scope.locals.assign(body.locals, {});
        for (std::size_t i = 0; i < arguments.size(); ++i)
            scope.locals[i].slots = {arguments[i]};
        scope.numbers.assign(memories.size(), {});
        for (std::size_t i = 0; i < memories.size(); ++i)
            if (isNumber(memories[i]))
                scope.numbers[i].slots = scope.memories[i];
        run(body.statements, scope);
        // The new values may come from the old ones of other channels: none is lost before.
        std::vector<std::pair<Slot, Slot>> changed;
        for (std::size_t i = 0; i < memories.size(); ++i)
            for (std::size_t c = 0; c < scope.numbers[i].slots.size(); ++c)
                if (scope.numbers[i].slots[c] != scope.memories[i][c])
                    changed.push_back({scope.memories[i][c], scope.numbers[i].slots[c]});
        for (const auto& [to, from] : changed)
            copy(to, from);
    }
    // Counts a level of the recursion.
    struct Level {
        std::uint32_t& count;
        ~Level() {
            --count;
        }
    };
    bool shallow() noexcept {
        if (level_ > maximumLevel) {
            deep_ = true;
            stop();
        }
        return size_ <= maximumSize;
    }
    void run(std::span<const model::Statement> statements, Scope& scope) {
        const Level level{++level_};
        for (const auto& statement : statements) {
            if (!shallow())
                return;
            switch (statement.kind) {
            case model::Statement::Kind::assign:
                assign(statement, scope);
                break;
            case model::Statement::Kind::call:
                call(*statement.value, scope, 0);
                break;
            case model::Statement::Kind::branch:
                branch(statement, scope);
                break;
            case model::Statement::Kind::emit:
                ask(statement, scope);
                break;
            case model::Statement::Kind::record:
                record(statement, scope);
                break;
            case model::Statement::Kind::clear:
                for (const auto place : scope.memories[statement.index])
                    add({Operation::clear, NumberType::float32, 0, 0, place});
                break;
            case model::Statement::Kind::give:
                copy(scope.result, evaluate(*statement.value, scope)[0]);
                scope.returns.push_back(add({Operation::skip, NumberType::boolean, 0, 0, 0}));
                break;
            case model::Statement::Kind::repeat:
                repeat(statement, scope);
                break;
            }
        }
    }
    // The variable of the loop, and the number of turns already made.
    CYAL_APART void repeat(const model::Statement& statement, Scope& scope) {
        constexpr auto type = NumberType::int32;
        if (!scope.depth) // The outermost block prepares the inner ones.
            hold(statement, scope);
        const auto variable = temporary(type), made = temporary(type);
        own_.insert(variable);
        scope.locals[statement.index] = {{variable}, true};
        copy(variable, constant(type, statement.first));
        copy(made, constant(type, 0));
        const auto outside = std::exchange(
            turns_, std::min<std::uint64_t>(turns_ * statement.turns, maximumWork + 1));
        ++scope.depth;
        const auto start = code_->size();
        run(statement.body, scope);
        add({Operation::add, type, variable, variable, constant(type, statement.step)});
        add({Operation::repeat, type, made, constant(type, statement.turns),
             static_cast<std::uint32_t>(code_->size() - start)});
        --scope.depth;
        turns_ = outside;
    }
    // --- Functions, unfolded at each call and for each channel ---
    static bool gives(std::span<const model::Statement> statements) {
        return std::any_of(statements.begin(), statements.end(), [](const auto& s) {
            return s.kind == model::Statement::Kind::give || gives(s.body) || gives(s.otherwise);
        });
    }
    CYAL_APART Signal apply(const model::Expression& e, Scope& scope) {
        const Level level{++level_}; // Takes the stack of two.
        const auto& function = module_.functions[e.index];
        std::vector<Signal> numbers;
        for (const auto& argument : e.arguments)
            numbers.push_back(evaluate(*argument.number, scope));
        Signal results;
        for (std::size_t c = 0; c < std::max(e.type.channels, 1u); ++c)
            results.push_back(value(function, *inside(function, numbers, c)));
        return results;
    }
    // Away from the stack, since functions call others.
    CYAL_APART std::unique_ptr<Scope> inside(const model::Function& function,
                                             const std::vector<Signal>& numbers, std::size_t c) {
        auto result = std::make_unique<Scope>(alone_, noSlots_, noWires_);
        result->locals.assign(function.body.locals, {});
        for (std::size_t i = 0; i < numbers.size(); ++i)
            result->locals[i].slots = {numbers[i][numbers[i].size() > 1 ? c : 0]};
        return result;
    }
    Slot value(const model::Function& function, Scope& scope) {
        const std::span<const model::Statement> all = function.body.statements;
        // Most functions end with their only return: no jump, and no slot of its own.
        if (all.back().kind == model::Statement::Kind::give && !gives(all.first(all.size() - 1))) {
            run(all.first(all.size() - 1), scope);
            return evaluate(*all.back().value, scope)[0];
        }
        scope.result = temporary(function.result);
        own_.insert(scope.result);
        run(all, scope);
        for (const auto jump : scope.returns)
            land(jump);
        return scope.result;
    }
    CYAL_APART void record(const model::Statement& statement, Scope& scope) {
        const auto value = evaluate(*statement.value, scope);
        const auto& places = scope.memories[statement.index];
        for (std::size_t c = 0; c < places.size(); ++c)
            add({Operation::record, NumberType::float32, 0, value[value.size() > 1 ? c : 0],
                 places[c]});
    }
    CYAL_APART void ask(const model::Statement& statement, Scope& scope) {
        Plan::Emission emission;
        emission.kind = statement.action;
        for (std::size_t i = 0; i < 3; ++i)
            emission.numbers[i] =
                statement.numbers[i] ? evaluate(*statement.numbers[i], scope)[0] : silence_;
        const auto kind = statement.action & ~runtime::channelGiven;
        if (kind == CYAL_SET || kind == CYAL_PRESS || kind == CYAL_RELEASE)
            return ask(emission, {statement.index});
        ask(emission, scope.ports[statement.index].slots);
    }
    void ask(Plan::Emission emission, const Signal& places) {
        for (const auto place : places) {
            emission.port = place;
            result_.plan.emissions.push_back(emission);
            const auto index = static_cast<std::uint32_t>(result_.plan.emissions.size() - 1);
            add({Operation::emit, NumberType::float64, 0, index, index});
        }
    }
    CYAL_APART void assign(const model::Statement& statement, Scope& scope) {
        if (statement.target == Target::element) {
            const auto place = evaluate(*statement.place, scope)[0];
            const auto value = evaluate(*statement.value, scope)[0];
            add({Operation::put, statement.type.number, value, place,
                 scope.memories[statement.index][0]});
            return;
        }
        auto value = evaluate(*statement.value, scope);
        if (statement.channel != model::Expression::every) {
            auto& target = variable(scope, statement.target, statement.index);
            if (scope.depth)
                return copy(target.slots[statement.channel], value[0]);
            target.slots.resize(std::max(target.slots.size(), width(statement, scope)), silence_);
            target.slots[statement.channel] = changes(value[0]) ? copied(value[0]) : value[0];
            target.own = false;
            return;
        }
        if (value.size() < statement.type.channels)
            value = Signal(statement.type.channels, value[0]);
        auto& target = variable(scope, statement.target, statement.index);
        if (scope.depth) {
            for (std::size_t c = 0; c < value.size(); ++c)
                copy(target.slots[c], value[c]);
            return;
        }
        for (auto& slot : value)
            if (changes(slot))
                slot = copied(slot);
        target = {std::move(value), false};
    }
    static void assigned(const std::vector<model::Statement>& statements,
                         std::vector<const model::Statement*>& found) {
        for (const auto& statement : statements) {
            if (statement.kind == model::Statement::Kind::assign &&
                statement.target != Target::element)
                found.push_back(&statement);
            assigned(statement.body, found);
            assigned(statement.otherwise, found);
        }
    }
    // Slots of the whole variable that a statement changes, maybe for one channel only.
    static std::size_t width(const model::Statement& statement, const Scope& scope) {
        const auto one = [](std::uint32_t channels) { return std::max<std::size_t>(channels, 1); };
        if (statement.target == Target::port)
            return one(scope.processor.ports[statement.index].channels);
        if (statement.target == Target::memory)
            return scope.memories[statement.index].size();
        const auto& known = scope.locals[statement.index].slots;
        return known.empty() ? one(statement.type.channels) : known.size();
    }
    // Gives slots of their own to the variables that a branch or a loop assigns.
    CYAL_APART void hold(const model::Statement& statement, Scope& scope) {
        std::vector<const model::Statement*> changed;
        assigned(statement.body, changed);
        assigned(statement.otherwise, changed);
        for (const auto* assignment : changed) {
            auto& target = variable(scope, assignment->target, assignment->index);
            if (target.own)
                continue;
            Signal own;
            for (std::size_t c = 0; c < width(*assignment, scope); ++c) {
                own.push_back(temporary(assignment->type.number));
                own_.insert(own.back());
                if (c < target.slots.size())
                    copy(own.back(), target.slots[c]);
            }
            target = {std::move(own), true};
        }
    }
    void branch(const model::Statement& statement, Scope& scope) {
        const auto condition = evaluate(*statement.value, scope)[0];
        if (!scope.depth) // The outermost block prepares the inner ones.
            hold(statement, scope);
        ++scope.depth;
        const auto unless =
            add({Operation::skipUnless, NumberType::boolean, condition, condition, 0});
        run(statement.body, scope);
        if (!statement.otherwise.empty()) {
            const auto end = add({Operation::skip, NumberType::boolean, 0, 0, 0});
            land(unless);
            run(statement.otherwise, scope);
            land(end);
        } else {
            land(unless);
        }
        --scope.depth;
    }
    // Returns the slot of each result: a method runs for each memory of its object, and a function
    // for each channel. made: the prepared object of a maker.
    CYAL_APART Signal call(const model::Expression& e, Scope& scope, std::uint32_t made) {
        std::vector<Signal> numbers;
        for (const auto& argument : e.arguments)
            numbers.push_back(argument.number ? evaluate(*argument.number, scope) : Signal{});
        return call(e, scope, made, numbers);
    }
    CYAL_APART Signal call(const model::Expression& e, Scope& scope, std::uint32_t made,
                           const std::vector<Signal>& numbers) {
        using Kind = primitives::Function::Kind;
        const auto& function = primitives::functions()[e.index];
        const bool follows = function.follows != primitives::Function::Follows::nothing;
        const auto type =
            follows ? NumberType::float64 : function.result.value_or(NumberType::boolean);
        // What a player plays comes after it.
        const auto resource = function.reads() ? std::optional(e.object)
                              : function.kind == Kind::method
                                  ? scope.processor.memories[e.object].resource
                                  : std::nullopt;
        const std::size_t count = resource && !function.channel   ? 1
                                  : function.kind == Kind::method ? scope.memories[e.object].size()
                                                                  : std::max(e.type.channels, 1u);
        Signal results;
        for (std::size_t c = 0; c < count; ++c) {
            Plan::Call call;
            call.function = e.index;
            if (function.kind == Kind::method)
                call.objects.push_back(scope.memories[e.object][c]);
            else if (function.kind == Kind::maker)
                call.objects.push_back(made);
            if (resource)
                call.objects.push_back((*scope.resources)[*resource]);
            for (std::size_t i = 0; i < numbers.size(); ++i)
                if (e.arguments[i].number)
                    call.numbers.push_back(numbers[i][numbers[i].size() > 1 ? c : 0]);
                else
                    call.objects.push_back(scope.constants[e.arguments[i].constant]);
            if (function.channel)
                call.numbers.push_back(constant(NumberType::float64, static_cast<double>(c)));
            results.push_back(temporary(type));
            result_.plan.calls.push_back(std::move(call));
            const auto index = static_cast<std::uint32_t>(result_.plan.calls.size() - 1);
            add({Operation::call, type, results.back(), index, index});
            if (follows && e.type.number != NumberType::float64)
                results.back() =
                    emit(e.type.number == NumberType::int32 ? Operation::toInt : Operation::toFloat,
                         type, results.back(), results.back());
        }
        return results;
    }
    // Expects the inputs in ports, and adds the outputs.
    void expand(const model::Processor& p, const std::string& path, std::vector<Wire>& ports,
                const std::vector<Slot>& parameters, const std::vector<std::uint32_t>& resources) {
        if (p.nodes.empty() && p.outputs.empty())
            return sample(p, path, ports, parameters, resources);
        std::vector<std::vector<Wire>> nodes(p.nodes.size());
        const auto fetch = [&](const model::Source& source, std::uint32_t channels) {
            switch (source.kind) {
            case model::Source::Kind::port:
                return ports[source.port];
            case model::Source::Kind::node:
                return nodes[source.node][source.port]; // Fed and connected by itself.
            case model::Source::Kind::none:
                break;
            }
            Wire wire;
            wire.slots.assign(channels, silence_);
            wire.connected = never_;
            return wire;
        };
        const auto describe = [&](const model::Source& source, const std::string& to) {
            if (source.kind == model::Source::Kind::port)
                connect(path + '/' + p.ports[source.port].id, to);
            else if (source.kind == model::Source::Kind::node)
                connect(path + '/' + p.nodes[source.node].id + '/' +
                            type(p, source.node).ports[source.port].id,
                        to);
        };
        for (const auto n : p.order) {
            if (!grow())
                return;
            const auto& node = p.nodes[n];
            const auto& inside = type(p, n);
            const auto nodePath = path + '/' + node.id;
            result_.description.instances.push_back({node.name, node.id, nodePath, inside.name});
            nodes[n].resize(inside.ports.size());
            for (std::size_t i = 0; i < inside.ports.size(); ++i)
                if (inside.ports[i].output && inside.ports[i].kind == PortKind::midi) {
                    for (std::size_t o = 0; o < p.outputs.size(); ++o)
                        if (const auto& from = p.outputs[o];
                            from.kind == model::Source::Kind::node && from.node == n &&
                            from.port == i)
                            nodes[n][i].slots.insert(nodes[n][i].slots.end(),
                                                     ports[o].slots.begin(), ports[o].slots.end());
                } else if (!inside.ports[i].output) {
                    nodes[n][i] = fetch(p.inputs[n].ports[i], inside.ports[i].channels);
                    describe(p.inputs[n].ports[i], nodePath + '/' + inside.ports[i].id);
                }
            std::vector<Slot> settings;
            for (std::uint32_t i = 0; i < inside.parameters.size(); ++i) {
                const auto wired = p.inputs[n].parameters[i];
                const auto shared = wired ? wired : publication(p, n, i);
                settings.push_back(
                    shared ? parameters[*shared]
                           : constant(inside.parameters[i].type, inside.parameters[i].initial));
                if (wired)
                    connect(path + '/' + p.parameters[*wired].id,
                            nodePath + '/' + inside.parameters[i].id);
            }
            std::vector<std::uint32_t> given;
            for (std::uint32_t i = 0; i < inside.resources.size(); ++i) {
                const auto wired = p.inputs[n].resources[i];
                given.push_back(resources[wired ? *wired : publishedResource(p, n, i)]);
                if (wired)
                    connect(path + '/' + p.resources[*wired].id,
                            nodePath + '/' + inside.resources[i].id);
            }
            if (inside.role == Role::voice)
                multiply(node, inside, nodePath, nodes[n], settings, parameters, given);
            else
                expand(inside, nodePath, nodes[n], settings, given);
        }
        for (std::size_t i = 0; i < p.outputs.size(); ++i)
            if (p.ports[i].output) {
                if (isSignal(p.ports[i]))
                    ports[i] = fetch(p.outputs[i], p.ports[i].channels);
                else if (p.outputs[i].kind == model::Source::Kind::port)
                    pass(ports[p.outputs[i].port].slots, ports[i].slots);
                describe(p.outputs[i], path + '/' + p.ports[i].id);
            }
    }
    // --- Voices ---
    static bool hears(const Scope& scope) {
        const auto& ports = scope.processor.ports;
        for (std::size_t i = 0; i < ports.size(); ++i)
            if (ports[i].kind == PortKind::note)
                return !scope.wires[i].slots.empty();
        return false;
    }
    Slot noteValue(std::uint32_t value, NumberType type, const Scope& scope) {
        if (firstNote_ || !hears(scope))
            return constant(type, runtime::firstNote[value]);
        auto& known = noteSlots_[value];
        if (!known) {
            using runtime::Voice;
            const auto offset = value < runtime::noteChannel ? offsetof(Voice, numbers) + 8 * value
                                : value < runtime::noteHeld
                                    ? offsetof(Voice, wholes) + 4 * (value - runtime::noteChannel)
                                    : offsetof(Voice, held);
            known = grow() ? placed(SlotKind::parameter, type, runtime::firstNote[value],
                                    static_cast<std::uint32_t>(offset), Region::own)
                           : 0;
        }
        return known;
    }
    // The copies of a voice: they come after what is computed so far, and before the rest.
    CYAL_APART void multiply(const model::Node& node, const model::Processor& voice,
                             const std::string& path, std::vector<Wire>& ports,
                             const std::vector<Slot>& settings, const std::vector<Slot>& parameters,
                             const std::vector<std::uint32_t>& resources) {
        auto& plan = result_.plan;
        const auto note = static_cast<std::size_t>(
            std::find_if(voice.ports.begin(), voice.ports.end(),
                         [](const auto& p) { return p.kind == PortKind::note; }) -
            voice.ports.begin());
        if (ports[note].slots.empty()) { // Nobody plays it.
            for (std::size_t i = 0; i < ports.size(); ++i)
                if (voice.ports[i].output)
                    ports[i] = {Signal(voice.ports[i].channels, silence_), always_, true, {}, {}};
            return;
        }
        passFrame(false);
        const auto& rules = node.voices;
        const auto rule = [&](const model::VoiceRules::Number& number) {
            return number.parameter ? parameters[*number.parameter]
                                    : constant(NumberType::float64, number.value);
        };
        const auto alike =
            !rules.unison.parameter ? static_cast<std::uint32_t>(rules.unison.value) : 16u;
        plan.voices.emplace_back();
        auto& v = plan.voices.back();
        v.count = rules.count;
        // Enough for a note that takes the turn of another one, which fades out.
        v.places = v.count + std::min(v.count, std::max(8u, alike));
        v.mode = rules.mode;
        v.steals = rules.steals;
        v.midiInput = ports[note].slots[0];
        v.glide = rule(rules.glide);
        v.bend = rule(rules.bend);
        v.unison = rule(rules.unison);
        result_.description.voices.push_back({node.name, path,
                                              rules.mode != runtime::poly ? 1
                                              : rules.unison.parameter
                                                  ? v.count
                                                  : std::max(v.count / alike, 1u),
                                              v.midiInput});
        voiceBodies_ = runtime::voiceBodiesOf(static_cast<std::uint32_t>(plan.parameters.size()));
        v.events.resize(voiceBodies_.count);
        spaces_ = {};
        settingSlots_.clear();
        settingObjects_.clear();
        voiceObjectFields_.clear();
        noteSlots_ = {};
        const auto firstBuffer = plan.buffers.size();
        // Its own copy of each setting that the host reaches: a modulation may be for one note.
        std::vector<Slot> own;
        for (const auto setting : settings) {
            const auto host = hostParameter(setting);
            if (!host) {
                own.push_back(setting);
                continue;
            }
            const auto known = std::find_if(v.parameters.begin(), v.parameters.end(),
                                            [&](const auto& p) { return p.parameter == *host; });
            if (known == v.parameters.end()) {
                const auto shown = plan.slots[setting];
                own.push_back(
                    slot(SlotKind::parameter, shown.type, shown.initial, Region::settings));
                v.parameters.push_back({*host, own.back()});
            } else {
                own.push_back(known->slot);
            }
        }
        v.own = static_cast<std::uint32_t>(sizeof(runtime::Voice) +
                                           v.parameters.size() * sizeof(runtime::Modulation));
        spaces_[static_cast<std::size_t>(Region::own)].size = v.own;
        const auto fields = voiceFields_.size();
        voice_ = &v;
        frame_ = code_ = &v.piece.code;
        ports[note].slots = {0};
        expand(voice, path, ports, own, resources);
        passFrame(false);
        for (std::size_t i = 0; i < ports.size(); ++i) {
            if (!voice.ports[i].output)
                continue;
            for (auto& slot : ports[i].slots) {
                v.outputs.push_back(slot);
                v.sums.push_back(signal());
                slot = temporary(NumberType::float32);
                signals_[slot] = v.sums.back();
            }
            // Nothing is heard once the notes have ended.
            ports[i] = {std::move(ports[i].slots), always_, true, ports[i].late, {}};
        }
        voice_ = nullptr;
        settle(v, firstBuffer);
        describe(v, path, fields);
        plan.stages.emplace_back();
        frame_ = code_ = &plan.stages.back().code;
    }
    // Places in the memory of a voice, once its regions have their sizes.
    void settle(Plan::Voices& v, std::size_t firstBuffer) {
        auto& plan = result_.plan;
        const auto space = [&](Region region) { return spaces_[static_cast<std::size_t>(region)]; };
        const auto own = space(Region::own), rooms = space(Region::rooms),
                   settings = space(Region::settings);
        const auto alignment = std::max({own.alignment, rooms.alignment, settings.alignment});
        const auto ownEnd = aligned(own.size, 8), first = aligned(ownEnd, rooms.alignment),
                   next = aligned(first + rooms.size, settings.alignment),
                   end = aligned(next + settings.size, 8), stride = aligned(end, alignment);
        const auto total = stride * (v.places + 1);
        if (plan.memorySize + total > maximumMemory)
            return stop();
        v.ownEnd = static_cast<std::uint32_t>(ownEnd);
        v.settings = static_cast<std::uint32_t>(next);
        v.settingsEnd = static_cast<std::uint32_t>(end);
        v.stride = static_cast<std::uint32_t>(stride);
        for (const auto slot : settingSlots_)
            plan.slots[slot].offset += v.settings;
        for (const auto object : settingObjects_)
            plan.objects[object].offset += v.settings;
        for (auto i = firstBuffer; i < plan.buffers.size(); ++i)
            plan.buffers[i].offset += static_cast<std::uint32_t>(first);
        v.keys = reserve(sizeof(runtime::Keys), alignof(runtime::Keys));
        v.place = reserve(total, alignment);
    }
    // What a group saves, in the order of Choir::save. The numbers of its processors come from
    // `first` on in voiceFields_.
    void describe(const Plan::Voices& v, const std::string& path, std::size_t first) {
        std::vector<FieldDescription> all;
        all.push_back(
            {path + "/voice", runtime::voiceFormat, v.places * runtime::Choir::voiceNumbers});
        for (const auto& p : v.parameters)
            all.push_back({path + "/voice/" + result_.description.parameters[p.parameter].id,
                           runtime::glideFormat, v.places * 4});
        all.push_back({path + "/keys", runtime::groupStateFormat, runtime::Choir::keyNumbers});
        voiceFields_.insert(voiceFields_.begin() + static_cast<std::ptrdiff_t>(first), all.begin(),
                            all.end());
        voiceFields_.insert(voiceFields_.end(), voiceObjectFields_.begin(),
                            voiceObjectFields_.end());
    }
    // Room for a signal that one piece of the program leaves to another one.
    std::uint32_t signal() {
        return static_cast<std::uint32_t>(result_.plan.inputs.size()) + result_.plan.sums++;
    }
    // What each piece reads and leaves, now that the code is known.
    void link() {
        auto& plan = result_.plan;
        for (std::size_t c = 0; c < plan.inputs.size(); ++c)
            signals_[plan.inputs[c]] = static_cast<std::uint32_t>(c);
        std::vector<Plan::Piece*> pieces;
        for (std::size_t i = 0; i < plan.stages.size(); ++i) {
            pieces.push_back(&plan.stages[i]);
            if (i < plan.voices.size())
                pieces.push_back(&plan.voices[i].piece);
        }
        std::map<Slot, std::size_t> writers;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            std::set<Slot> read;
            for (const auto& instruction : pieces[i]->code)
                eachSlot(plan, instruction, [&](Slot slot, bool written) {
                    if (written)
                        writers[slot] = i;
                    else if (plan.slots[slot].kind == SlotKind::temporary)
                        read.insert(slot);
                });
            const auto last = [&](const std::vector<Slot>& outputs) {
                for (const auto slot : outputs)
                    if (plan.slots[slot].kind == SlotKind::temporary)
                        read.insert(slot);
            };
            if (i % 2)
                last(plan.voices[i / 2].outputs);
            if (i + 1 == pieces.size())
                last(plan.outputs);
            for (const auto slot : read) {
                auto known = signals_.find(slot);
                if (known == signals_.end()) {
                    const auto writer = writers.find(slot);
                    if (writer == writers.end() || writer->second == i)
                        continue;
                    known = signals_.emplace(slot, signal()).first;
                    pieces[writer->second]->stores.push_back({slot, known->second});
                }
                pieces[i]->loads.push_back({slot, known->second});
            }
        }
    }
    // A cable from a MIDI input to a MIDI output.
    void pass(const Signal& inputs, const Signal& outputs) {
        for (const auto input : inputs)
            for (std::uint32_t kind = 0; kind < CYAL_MIDI_KINDS; ++kind) {
                code_ = &result_.plan.events[bodies_.midi + input * CYAL_MIDI_KINDS + kind];
                ask({CYAL_SEND, 0, {silence_, silence_, silence_}}, outputs);
                code_ = frame_;
            }
    }
    const model::Processor& type(const model::Processor& p, std::uint32_t node) const {
        return module_.processors[p.nodes[node].processor];
    }
    static std::optional<std::uint32_t> publication(const model::Processor& p, std::uint32_t node,
                                                    std::uint32_t parameter) {
        for (std::uint32_t i = 0; i < p.parameters.size(); ++i) {
            const auto& own = p.parameters[i];
            if (own.published && own.node == node && own.parameter == parameter)
                return i;
        }
        return std::nullopt;
    }
    // There is one, or a cable: the analyzer has checked it.
    static std::uint32_t publishedResource(const model::Processor& p, std::uint32_t node,
                                           std::uint32_t resource) {
        std::uint32_t i = 0;
        while (!p.resources[i].published || p.resources[i].node != node ||
               p.resources[i].resource != resource)
            ++i;
        return i;
    }
    void connect(std::string from, std::string to) {
        if (grow())
            result_.description.connections.push_back({std::move(from), std::move(to)});
    }
    // --- Expressions ---
    Signal evaluate(const model::Expression& e, Scope& scope) {
        using Kind = model::Expression::Kind;
        const Level level{++level_};
        if (!shallow())
            return Signal(std::max<std::size_t>(e.type.channels, 1), 0);
        auto operation = Operation::copy;
        const auto part = [&](const Signal& all) {
            return e.channel == model::Expression::every ? all : Signal{all[e.channel]};
        };
        switch (e.kind) {
        case Kind::constant:
            return {constant(e.type.number, e.constant)};
        case Kind::port:
            return part(scope.ports[e.index].slots);
        case Kind::parameter:
            return {scope.parameters[e.index]};
        case Kind::local:
            return part(scope.locals[e.index].slots);
        case Kind::memory:
            return part(scope.numbers[e.index].slots);
        case Kind::prepared:
            return {scope.constants[e.index]};
        case Kind::sampleRate:
            return {result_.plan.sampleRate};
        case Kind::quality:
            return {result_.plan.quality};
        case Kind::connected:
            return {scope.wires[e.index].connected};
        case Kind::element: {
            const auto index = e.prepared ? scope.constants[e.index] : scope.memories[e.index][0];
            if (e.prepared && e.left->kind == Kind::constant)
                return {result_.plan.tables[index].first +
                        runtime::placeOf(e.left->constant, result_.plan.tables[index].length)};
            const auto place = evaluate(*e.left, scope)[0];
            const auto result = temporary(e.type.number);
            add({e.prepared ? Operation::look : Operation::fetch, e.type.number, result, place,
                 index});
            return {result};
        }
        case Kind::history:
            return history(e, evaluate(*e.left, scope), scope);
        case Kind::transport:
            return transport(e, scope);
        case Kind::note:
            return {noteValue(e.index, e.type.number, scope)};
        case Kind::call:
            return call(e, scope, 0);
        case Kind::apply:
            return apply(e, scope);
        case Kind::both:
        case Kind::either: {
            // The right side runs only when it decides.
            const auto result = copied(evaluate(*e.left, scope)[0]);
            const auto asks = e.kind == Kind::both
                                  ? result
                                  : emit(Operation::invert, NumberType::boolean, result, result);
            const auto unless = add({Operation::skipUnless, NumberType::boolean, asks, asks, 0});
            copy(result, evaluate(*e.right, scope)[0]);
            land(unless);
            return {result};
        }
        case Kind::convert:
            if (e.type.number == NumberType::float64)
                return evaluate(*e.left, scope); // Any operation accepts a float or an int there.
            operation = e.type.number == NumberType::int32 ? Operation::toInt : Operation::toFloat;
            break;
        case Kind::negate:
            operation = Operation::negate;
            break;
        case Kind::add:
            operation = Operation::add;
            break;
        case Kind::subtract:
            operation = Operation::subtract;
            break;
        case Kind::multiply:
            operation = Operation::multiply;
            break;
        case Kind::divide:
            operation = Operation::divide;
            break;
        case Kind::remainder:
            operation = Operation::remainder;
            break;
        case Kind::less:
            operation = Operation::less;
            break;
        case Kind::lessEqual:
            operation = Operation::lessEqual;
            break;
        case Kind::equal:
            operation = Operation::equal;
            break;
        case Kind::invert:
            operation = Operation::invert;
            break;
        }
        const auto left = evaluate(*e.left, scope);
        return combined(e, operation, left, e.right ? evaluate(*e.right, scope) : left);
    }
    // Channel by channel. A value that is alone goes with each of them.
    CYAL_APART Signal combined(const model::Expression& e, Operation operation, const Signal& left,
                               const Signal& right) {
        const auto type =
            e.kind == model::Expression::Kind::convert ? NumberType::float64 : precision(*e.left);
        Signal result(std::max<std::size_t>(e.type.channels, 1));
        for (std::size_t c = 0; c < result.size(); ++c)
            result[c] = emit(operation, type, left[left.size() > 1 ? c : 0],
                             right[right.size() > 1 ? c : 0]);
        return result;
    }
    CYAL_APART Signal transport(const model::Expression& e, const Scope& scope) {
        const auto& ports = scope.processor.ports;
        const auto port = std::find_if(ports.begin(), ports.end(),
                                       [](const auto& p) { return p.kind == PortKind::transport; });
        if (scope.ports[static_cast<std::size_t>(port - ports.begin())].slots.empty())
            return {constant(e.type.number, 0)}; // No cable: a song that never starts.
        return {song(static_cast<model::SongValue>(e.index))};
    }
    CYAL_APART Signal history(const model::Expression& e, const Signal& ages, const Scope& scope) {
        Signal results;
        for (const auto place : scope.memories[e.index]) {
            const auto age = ages[ages.size() > 1 ? results.size() : 0];
            results.push_back(temporary(NumberType::float32));
            add({e.prepared ? Operation::recallBefore : Operation::recall, NumberType::float32,
                 results.back(), age, place});
        }
        return results;
    }
    // Both operands of an operation have the type of the first one.
    static NumberType precision(const model::Expression& operand) noexcept {
        return operand.type.number;
    }
    const model::Module& module_;
    Lowered result_;
    Plan::Code* code_ = nullptr;  // Receives the operations.
    Plan::Code* frame_ = nullptr; // Those of the frames: a stage, or a voice.
    std::set<Slot> own_;          // Of variables written in place.
    std::vector<FieldDescription> objectFields_, resourceFields_, voiceFields_;
    Slot silence_ = 0, nothing_ = 0, always_ = 0, never_ = 0; // 0 as a float and a double.
    std::array<Slot, runtime::maximumArguments> arguments_{};
    std::vector<Slot> clock_; // By runtime::ClockField.
    runtime::Bodies bodies_{};
    std::map<Slot, std::uint32_t> signals_; // The slots that receive a signal, at each frame.
    // Of the voice being written, if any.
    Plan::Voices* voice_ = nullptr;
    runtime::VoiceBodies voiceBodies_{};
    std::array<Space, 4> spaces_{}; // By region.
    std::vector<std::uint32_t> settingSlots_, settingObjects_;
    std::vector<FieldDescription> voiceObjectFields_;
    std::array<Slot, runtime::noteValues> noteSlots_{};
    bool firstNote_ = false; // While the preparation computes the first values.
    // What a function sees around its arguments.
    const model::Processor alone_;
    const std::vector<Slot> noSlots_;
    const std::vector<Wire> noWires_;
    std::uint64_t turns_ = 1, work_ = 0; // Of the loops around, and altogether.
    std::uint32_t level_ = 0;
    bool deep_ = false;
    std::uint32_t& size_;
};
} // namespace
std::optional<Lowered> lower(const model::Module& module, const model::Processor& entry,
                             std::uint32_t& size, std::vector<Diagnostic>& diagnostics) {
    Lowering lowering(module, size);
    auto result = lowering.run(entry);
    if (!result)
        report(diagnostics, lowering.failure(entry));
    return result;
}
} // namespace cyal
