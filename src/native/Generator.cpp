#include "cyal/Native.h"
#include "native/Llvm.h"
#include "native/Support.h"
#include "plan/CompiledEntry.h"
#include "plan/Uses.h"
#include "primitives/Primitives.h"
#include "runtime/Voices.h"
#include <algorithm>
#include <array>
#include <map>
#include <set>
namespace cyal::native {
namespace {
using namespace llvm;
using Operation = Plan::Operation;
using SlotKind = Plan::Slot::Kind;
constexpr const char* triple = "x86_64-pc-windows-msvc";
// A list of operations up to this weight becomes one function, which keeps its values in registers
// and on the stack during a block. The time LLVM needs grows much faster than the size, as does
// the stack of the audio thread: a longer list is cut into parts of about this weight, which leave
// their values in the memory of the instance. An imported function, put in place, weighs as much
// as many operations. Chosen by measurement, see docs/Measurements.fr.md.
constexpr std::size_t partWeight = 1000, callWeight = 20;

// Everything LLVM allocated for one module.
struct Work {
    const Api& api;
    Context context;
    Module module = nullptr;
    Builder builder;
    Machine machine = nullptr;
    std::string error;
    explicit Work(const Api& a)
        : api(a), context(a.ContextCreate()), builder(a.CreateBuilderInContext(context)) {
        // Without this, LLVM ends the process on an error.
        api.ContextSetDiagnosticHandler(
            context,
            [](Diagnostic diagnostic, void* self) {
                auto& work = *static_cast<Work*>(self);
                if (work.api.GetDiagInfoSeverity(diagnostic) != 0 || !work.error.empty())
                    return;
                work.error = work.take(work.api.GetDiagInfoDescription(diagnostic));
            },
            this);
    }
    ~Work() {
        api.DisposeBuilder(builder);
        if (module)
            api.DisposeModule(module);
        if (machine)
            api.DisposeTargetMachine(machine);
        api.ContextDispose(context);
    }
    Work(const Work&) = delete;
    Work& operator=(const Work&) = delete;
    std::string take(char* text) const {
        std::string result = text ? text : "";
        if (text)
            api.DisposeMessage(text);
        return result;
    }
    bool fail(std::string reason) {
        if (error.empty())
            error = reason.empty() ? "unknown error of LLVM" : std::move(reason);
        return false;
    }
};
struct Types {
    Type i8, i32, i64, f32, f64, none, pointer;
    explicit Types(const Work& w)
        : i8(w.api.Int8TypeInContext(w.context)), i32(w.api.Int32TypeInContext(w.context)),
          i64(w.api.Int64TypeInContext(w.context)), f32(w.api.FloatTypeInContext(w.context)),
          f64(w.api.DoubleTypeInContext(w.context)), none(w.api.VoidTypeInContext(w.context)),
          pointer(w.api.PointerTypeInContext(w.context, 0)) {}
    // In memory, where a bool takes a byte.
    [[nodiscard]] Type stored(NumberType type) const {
        return type == NumberType::float32   ? f32
               : type == NumberType::float64 ? f64
               : type == NumberType::int32   ? i32
                                             : i8;
    }
};

Value makeFunction(const Work& w, const std::string& name, Type result,
                   std::vector<Type> parameters) {
    const auto& api = w.api;
    auto* made = api.AddFunction(w.module, name.c_str(),
                                 api.FunctionType(result, parameters.data(),
                                                  static_cast<unsigned>(parameters.size()), false));
    // Same processor as the support code, or nothing could be put in place.
    auto* model = api.GetNamedFunction(w.module, "cyal_wrapped_saw");
    for (const std::string_view key : {"target-cpu", "target-features", "tune-cpu"})
        if (auto* found = api.GetStringAttributeAtIndex(model, functionIndex, key.data(),
                                                        static_cast<unsigned>(key.size())))
            api.AddAttributeAtIndex(made, functionIndex, found);
    for (const std::string_view key : {"nounwind", "uwtable"})
        if (auto* found = api.GetEnumAttributeAtIndex(
                model, functionIndex, api.GetEnumAttributeKindForName(key.data(), key.size())))
            api.AddAttributeAtIndex(made, functionIndex, found);
    return made;
}

std::string partName(const std::string& function, std::size_t index) {
    return function + ".part" + std::to_string(index);
}

// Translates one list of operations into a function. LLVM turns the local variables into values
// by itself: every slot is first a place of its own, as in the evaluator.
class Section {
  public:
    enum class Kind : std::uint8_t { prepare, event, frame };
    // group: of the voice that runs the code, from 1, or 0. The rest is for the frames.
    struct Job {
        Kind kind = Kind::prepare;
        std::uint32_t group = 0;
        const Plan::Piece* piece = nullptr;
        const std::vector<std::uint32_t>* results = nullptr; // Slots of the outputs.
    };
    Section(Work& work, const Types& types, const Plan& plan, const Job& job)
        : w_(work), api_(work.api), b_(work.builder), t_(types), plan_(plan), kind_(job.kind),
          work_(job), places_(plan.slots.size()), objects_(plan.objects.size()) {}
    // Returns the number of parts it was cut into, or 0.
    std::size_t write(Value function, const std::string& name, const Plan::Code& code) {
        const auto parts = cuts(code);
        std::vector<Value> functions;
        if (parts.size() > 1) {
            findPrivateSlots(code, parts);
            std::size_t begin = 0;
            for (const auto end : parts) {
                functions.push_back(part(partName(name, functions.size()), code, begin, end));
                begin = end;
            }
        }
        start(function, 1, 2);
        if (functions.empty()) {
            findUses(code, 0, code.size());
            open();
        } else {
            findUses(code, 0, 0);
            placeInMemory();
        }
        if (kind_ == Kind::prepare)
            for (const auto& [slot, offset] :
                 {std::pair{plan_.sampleRate, offsetof(runtime::Header, sampleRate)},
                  std::pair{plan_.quality, offsetof(runtime::Header, quality)}})
                store(slot, api_.BuildLoad2(b_, t_.f64, address(memory_, offset), ""));
        const auto work = [&] {
            if (functions.empty())
                operations(code, 0, code.size());
            for (auto* f : functions) {
                Value arguments[] = {memory_, voice_ ? voice_ : api_.ConstNull(t_.pointer)};
                auto* accepted =
                    api_.BuildCall2(b_, api_.GlobalGetValueType(f), f, arguments, 2, "");
                if (kind_ == Kind::prepare)
                    require(api_.BuildICmp(b_, IntNE, accepted, integer(0), ""));
            }
        };
        const bool asks = std::any_of(code.begin(), code.end(),
                                      [](const auto& i) { return i.operation == Operation::emit; });
        auto* reached = kind_ == Kind::frame ? loop(work, asks) : nullptr;
        if (!reached)
            work();
        if (functions.empty())
            close();
        if (kind_ == Kind::prepare)
            finish();
        else if (reached)
            api_.BuildRet(b_, reached);
        else
            api_.BuildRetVoid(b_);
        return functions.size();
    }

  private:
    Block block(const char* name) {
        return api_.AppendBasicBlockInContext(w_.context, function_, name);
    }
    Value integer(std::uint64_t value) const {
        return api_.ConstInt(t_.i32, value, false);
    }
    Value address(Value base, std::uint64_t offset) const {
        auto* index = api_.ConstInt(t_.i64, offset, false);
        return api_.BuildInBoundsGEP2(b_, t_.i8, base, &index, 1, "");
    }
    // Where something is kept, from the number of its voices: the preparation computes for the
    // ones that are ready to start.
    Value place(std::uint32_t voices, std::uint64_t offset) const {
        if (voices && !voice_)
            return address(memory_, plan_.voices[voices - 1].model() + offset);
        return address(voices ? voice_ : memory_, offset);
    }
    template <class T> Value place(const T& kept) const {
        return place(kept.voice, kept.offset);
    }
    const primitives::Type& typeOf(std::uint32_t object) const {
        return primitives::types()[plan_.objects[object].type];
    }
    void start(Value function, unsigned memory, unsigned voice) {
        function_ = function;
        memory_ = api_.GetParam(function, memory);
        voice_ = work_.group ? api_.GetParam(function, voice) : nullptr;
        refused_ = nullptr;
        api_.PositionBuilderAtEnd(b_, block("entry"));
    }
    void require(Value accepted) {
        if (!refused_)
            refused_ = block("refused");
        auto* next = block("");
        api_.BuildCondBr(b_, accepted, next, refused_);
        api_.PositionBuilderAtEnd(b_, next);
    }
    void finish() {
        api_.BuildRet(b_, integer(1));
        if (!refused_)
            return;
        api_.PositionBuilderAtEnd(b_, refused_);
        api_.BuildRet(b_, integer(0));
    }
    // --- What the code touches ---
    template <class F>
    void eachSlot(const Plan::Code& code, std::size_t begin, std::size_t end, F use) const {
        for (auto at = begin; at < end; ++at)
            cyal::eachSlot(plan_, code[at], [&](std::uint32_t slot, bool) { use(slot); });
    }
    // The slots that a frame receives or gives.
    template <class F> void eachPassed(F use) const {
        for (const auto* signals : {&work_.piece->loads, &work_.piece->stores})
            for (const auto& s : *signals)
                use(s.slot);
        for (const auto slot : *work_.results)
            use(slot);
    }
    void findUses(const Plan::Code& code, std::size_t begin, std::size_t end) {
        const auto use = [&](std::uint32_t slot) { slots_.insert(slot); };
        eachSlot(code, begin, end, use);
        for (auto at = begin; at < end; ++at)
            if (code[at].operation == Operation::call) {
                const auto& objects = plan_.calls[code[at].left].objects;
                usedObjects_.insert(objects.begin(), objects.end());
            }
        if (kind_ == Kind::frame) {
            eachPassed(use);
        } else if (kind_ == Kind::prepare) {
            use(plan_.sampleRate);
            use(plan_.quality);
        }
    }
    // Whether this code may write a slot of this kind.
    [[nodiscard]] bool changes(SlotKind kind) const noexcept {
        return kind == SlotKind::prepared  ? kind_ == Kind::prepare
               : kind == SlotKind::derived ? kind_ != Kind::frame
                                           : kind == SlotKind::state && kind_ != Kind::prepare;
    }
    // --- One function ---
    // Local copies let LLVM keep the values in registers: the outputs could otherwise share the
    // memory of the instance, as far as it knows.
    void open() {
        for (const auto index : slots_) {
            const auto& slot = plan_.slots[index];
            if (slot.kind == SlotKind::constant)
                continue;
            places_[index] = api_.BuildAlloca(b_, t_.stored(slot.type), "");
            if (slot.isKept() && !(kind_ == Kind::prepare && changes(slot.kind)))
                copy(slot.type, place(slot), places_[index]);
        }
        for (const auto index : usedObjects_) {
            if (typeOf(index).inPlace) {
                objects_[index] = place(plan_.objects[index]);
                continue;
            }
            const auto& layout = *typeOf(index).layout;
            objects_[index] = api_.BuildAlloca(b_, api_.ArrayType2(t_.i8, layout.size), "");
            api_.SetAlignment(objects_[index], layout.alignment);
            copyObject(index, objects_[index], place(plan_.objects[index]));
        }
    }
    void close() {
        for (const auto index : slots_)
            if (changes(plan_.slots[index].kind))
                copy(plan_.slots[index].type, places_[index], place(plan_.slots[index]));
        for (const auto index : usedObjects_)
            if (!typeOf(index).inPlace && (typeOf(index).prepared == (kind_ == Kind::prepare) ||
                                           (plan_.objects[index].derived && kind_ == Kind::event)))
                copyObject(index, place(plan_.objects[index]), objects_[index]);
    }
    void copy(NumberType type, Value from, Value to) {
        api_.BuildStore(b_, api_.BuildLoad2(b_, t_.stored(type), from, ""), to);
    }
    void copyObject(std::uint32_t index, Value to, Value from) {
        const auto& layout = *typeOf(index).layout;
        api_.BuildMemCpy(b_, to, layout.alignment, from, layout.alignment,
                         api_.ConstInt(t_.i64, layout.size, false));
    }
    // --- Several parts ---
    // Ends of the parts: a single one for a short list. A jump stays inside its part, and so does
    // a loop.
    static std::vector<std::size_t> cuts(const Plan::Code& code) {
        const auto weight = [](const Plan::Instruction& i) {
            return i.operation == Operation::call || i.operation == Operation::emit ? callWeight
                                                                                    : 1;
        };
        std::vector<std::size_t> ends;
        std::map<std::size_t, std::size_t> loops; // By start, the end of the longest one.
        for (std::size_t at = 0; at < code.size(); ++at)
            if (code[at].operation == Operation::repeat)
                loops[at - code[at].right] = at + 1;
        std::size_t sinceCut = 0, landing = 0;
        for (std::size_t at = 0; at < code.size(); ++at) {
            if (at >= landing && sinceCut >= partWeight) {
                ends.push_back(at);
                sinceCut = 0;
            }
            sinceCut += weight(code[at]);
            if (const auto loop = loops.find(at); loop != loops.end())
                landing = std::max(landing, loop->second);
            if (code[at].operation == Operation::skip ||
                code[at].operation == Operation::skipUnless)
                landing = std::max(landing, at + 1 + code[at].right);
        }
        ends.push_back(code.size());
        return ends;
    }
    // Values that a single part uses stay out of the memory.
    void findPrivateSlots(const Plan::Code& code, const std::vector<std::size_t>& parts) {
        owners_.assign(plan_.slots.size(), nobody);
        std::size_t begin = 0;
        for (std::uint32_t part = 1; part <= parts.size(); ++part) {
            eachSlot(code, begin, parts[part - 1], [&](std::uint32_t slot) {
                owners_[slot] = owners_[slot] == nobody || owners_[slot] == part ? part : everybody;
            });
            begin = parts[part - 1];
        }
        if (kind_ == Kind::frame)
            eachPassed([&](std::uint32_t slot) { owners_[slot] = everybody; });
    }
    void placeInMemory() {
        const auto temporaries = evaluatorMemory(plan_) - 8 * plan_.slots.size();
        for (const auto index : slots_) {
            const auto& slot = plan_.slots[index];
            places_[index] =
                slot.isKept() ? place(slot) : address(memory_, temporaries + 8 * index);
        }
    }
    Value part(const std::string& name, const Plan::Code& code, std::size_t begin,
               std::size_t end) {
        auto* made = makeFunction(w_, name, t_.i32, {t_.pointer, t_.pointer});
        const std::string_view apart = "noinline";
        api_.AddAttributeAtIndex(
            made, functionIndex,
            api_.CreateEnumAttribute(
                w_.context, api_.GetEnumAttributeKindForName(apart.data(), apart.size()), 0));
        start(made, 0, 1);
        findUses(code, begin, end);
        placeInMemory();
        for (const auto index : slots_)
            if (plan_.slots[index].kind == SlotKind::temporary && owners_[index] != everybody)
                places_[index] = api_.BuildAlloca(b_, t_.stored(plan_.slots[index].type), "");
        for (const auto index : usedObjects_)
            objects_[index] = place(plan_.objects[index]);
        operations(code, begin, end);
        finish();
        slots_.clear();
        usedObjects_.clear();
        return made;
    }
    // --- Frames ---
    // dated: the actions of the program need the frame. Returns the one after the last.
    template <class F> Value loop(F work, bool dated) {
        const auto channel = [&](unsigned parameter, std::size_t index) {
            return api_.BuildLoad2(b_, t_.pointer,
                                   address(api_.GetParam(function_, parameter), 8 * index), "");
        };
        std::vector<Value> inputs, outputs;
        for (const auto& load : work_.piece->loads)
            inputs.push_back(channel(4, load.signal));
        for (const auto& store : work_.piece->stores)
            outputs.push_back(channel(4, store.signal));
        for (std::size_t c = 0; c < work_.results->size(); ++c)
            outputs.push_back(channel(5, c));
        auto* begin = api_.BuildZExt(b_, api_.GetParam(function_, 6), t_.i64, "");
        auto* end = api_.BuildZExt(b_, api_.GetParam(function_, 7), t_.i64, "");
        auto* before = api_.GetInsertBlock(b_);
        auto* body = block("frame");
        // The caller never asks for an empty range.
        api_.BuildBr(b_, body);
        api_.PositionBuilderAtEnd(b_, body);
        auto* frame = api_.BuildPhi(b_, t_.i64, "at");
        const auto sample = [&](Value channel) {
            return api_.BuildInBoundsGEP2(b_, t_.f32, channel, &frame, 1, "");
        };
        // Every input before the first output, which may share its memory.
        for (std::size_t c = 0; c < inputs.size(); ++c)
            store(work_.piece->loads[c].slot, api_.BuildLoad2(b_, t_.f32, sample(inputs[c]), ""));
        if (dated)
            api_.BuildStore(b_, api_.BuildTrunc(b_, frame, t_.i32, ""),
                            address(memory_, offsetof(runtime::Header, frame)));
        work();
        std::vector<Value> samples;
        for (const auto& given : work_.piece->stores)
            samples.push_back(value(given.slot, NumberType::float32));
        for (const auto slot : *work_.results)
            samples.push_back(value(slot, NumberType::float32));
        for (std::size_t c = 0; c < outputs.size(); ++c)
            api_.BuildStore(b_, samples[c], sample(outputs[c]));
        auto* next = api_.BuildNUWAdd(b_, frame, api_.ConstInt(t_.i64, 1, false), "");
        auto* after = block("end");
        auto* last = api_.GetInsertBlock(b_);
        auto* done = api_.BuildICmp(b_, IntEQ, next, end, "");
        if (voice_) { // It may be over earlier.
            auto* ended =
                api_.BuildLoad2(b_, t_.i32, address(voice_, offsetof(runtime::Voice, ended)), "");
            done = api_.BuildOr(b_, done, api_.BuildICmp(b_, IntNE, ended, integer(0), ""), "");
        }
        api_.BuildCondBr(b_, done, after, body);
        Value values[] = {begin, next};
        Block blocks[] = {before, last};
        api_.AddIncoming(frame, values, blocks, 2);
        api_.PositionBuilderAtEnd(b_, after);
        return api_.BuildTrunc(b_, next, t_.i32, "");
    }
    // --- Operations ---
    Value value(std::uint32_t index, NumberType type) {
        const auto& slot = plan_.slots[index];
        auto* result =
            slot.kind == SlotKind::constant
                ? (slot.type == NumberType::boolean ? api_.ConstInt(t_.i8, slot.initial != 0, false)
                   : slot.type == NumberType::int32
                       ? integer(
                             static_cast<std::uint32_t>(static_cast<std::int32_t>(slot.initial)))
                       : api_.ConstReal(t_.stored(slot.type), slot.initial))
                : api_.BuildLoad2(b_, t_.stored(slot.type), places_[index], "");
        // Every operation on doubles accepts a float or an int, which has the same value.
        if (slot.type == NumberType::int32 && type == NumberType::float64)
            return api_.BuildSIToFP(b_, result, t_.f64, "");
        return slot.type == NumberType::float32 && type == NumberType::float64
                   ? api_.BuildFPExt(b_, result, t_.f64, "")
                   : result;
    }
    void store(std::uint32_t slot, Value number) {
        api_.BuildStore(b_, number, places_[slot]);
    }
    Value condition(std::uint32_t slot) {
        return api_.BuildICmp(b_, IntNE, value(slot, NumberType::boolean),
                              api_.ConstInt(t_.i8, 0, false), "");
    }
    Value byte(Value condition) {
        return api_.BuildZExt(b_, condition, t_.i8, "");
    }
    void operations(const Plan::Code& code, std::size_t begin, std::size_t end) {
        // A block starts wherever a jump lands.
        std::map<std::size_t, Block> blocks;
        const auto landing = [&](std::size_t at) {
            auto& found = blocks[at];
            if (!found)
                found = block("");
            return found;
        };
        for (auto at = begin; at < end; ++at)
            if (code[at].operation == Operation::repeat)
                (void)landing(at - code[at].right);
        for (auto at = begin; at <= end; ++at) {
            if (const auto found = blocks.find(at); found != blocks.end()) {
                if (!api_.GetBasicBlockTerminator(api_.GetInsertBlock(b_)))
                    api_.BuildBr(b_, found->second);
                api_.PositionBuilderAtEnd(b_, found->second);
            }
            if (at == end)
                break;
            const auto& i = code[at];
            switch (i.operation) {
            case Operation::skip:
                api_.BuildBr(b_, landing(at + 1 + i.right));
                (void)landing(at + 1);
                break;
            case Operation::skipUnless: {
                auto* test = condition(i.left);
                auto* next = landing(at + 1);
                api_.BuildCondBr(b_, test, next, landing(at + 1 + i.right));
                break;
            }
            case Operation::repeat: {
                auto* made = api_.BuildAdd(b_, value(i.target, i.type), integer(1), "");
                store(i.target, made);
                auto* more = api_.BuildICmp(b_, IntSLT, made, value(i.left, i.type), "");
                auto* next = landing(at + 1);
                api_.BuildCondBr(b_, more, landing(at - i.right), next);
                break;
            }
            case Operation::require:
                require(condition(i.left));
                break;
            case Operation::call:
                call(plan_.calls[i.left], i.target);
                break;
            case Operation::emit:
                emit(plan_.emissions[i.left]);
                break;
            case Operation::put: {
                const auto& b = plan_.buffers[i.right];
                support("cyal_put",
                        {buffer(i), integer(static_cast<std::uint32_t>(b.type)), integer(b.length),
                         value(i.left, NumberType::float64), wide(i.target)});
                break;
            }
            case Operation::record:
                support("cyal_record", {buffer(i), value(i.left, NumberType::float32)});
                break;
            case Operation::clear:
                support("cyal_clear", {buffer(i)});
                break;
            default:
                store(i.target, compute(i));
            }
        }
    }
    Value buffer(const Plan::Instruction& i) const {
        return place(plan_.buffers[i.right]);
    }
    // As a double, whatever its type.
    Value wide(std::uint32_t slot) {
        return plan_.slots[slot].type == NumberType::boolean
                   ? api_.BuildSelect(b_, condition(slot), api_.ConstReal(t_.f64, 1),
                                      api_.ConstReal(t_.f64, 0), "")
                   : value(slot, NumberType::float64);
    }
    Value narrow(Value number, NumberType type) {
        if (type == NumberType::float32)
            return api_.BuildFPTrunc(b_, number, t_.f32, "");
        if (type == NumberType::int32)
            return support("cyal_integer", {number});
        return type == NumberType::float64
                   ? number
                   : byte(api_.BuildFCmp(b_, RealUNE, number, api_.ConstReal(t_.f64, 0), ""));
    }
    Value element(const Plan::Instruction& i) {
        const bool constant = i.operation == Operation::look;
        const auto length = constant ? plan_.tables[i.right].length : plan_.buffers[i.right].length;
        auto* from = constant ? place(plan_.slots[plan_.tables[i.right].first]) : buffer(i);
        return narrow(support(constant ? "cyal_element" : "cyal_fetch",
                              {from, integer(static_cast<std::uint32_t>(i.type)), integer(length),
                               value(i.left, NumberType::float64)}),
                      i.type);
    }
    Value compute(const Plan::Instruction& i) {
        if (i.operation == Operation::look || i.operation == Operation::fetch)
            return element(i);
        if (i.operation == Operation::recall || i.operation == Operation::recallBefore)
            return support("cyal_recall", {buffer(i), value(i.left, NumberType::float64),
                                           integer(i.operation == Operation::recallBefore)});
        if (i.operation == Operation::invert)
            return byte(api_.BuildNot(b_, condition(i.left), ""));
        if (i.operation == Operation::toFloat)
            return api_.BuildFPTrunc(b_, value(i.left, NumberType::float64), t_.f32, "");
        if (i.operation == Operation::toInt)
            return support("cyal_integer", {value(i.left, NumberType::float64)});
        if (i.operation == Operation::floor)
            return support("cyal_floor", {value(i.left, NumberType::float64)});
        auto* left = value(i.left, i.type);
        if (i.operation == Operation::copy)
            return left;
        const bool whole = i.type == NumberType::int32;
        if (i.operation == Operation::negate)
            return whole ? api_.BuildNeg(b_, left, "") : api_.BuildFNeg(b_, left, "");
        auto* right = value(i.right, i.type);
        if (whole)
            return wholeResult(i.operation, left, right);
        // Plain operations: no freedom to reorder, to fuse or to ignore NaN.
        switch (i.operation) {
        case Operation::add:
            return api_.BuildFAdd(b_, left, right, "");
        case Operation::subtract:
            return api_.BuildFSub(b_, left, right, "");
        case Operation::multiply:
            return api_.BuildFMul(b_, left, right, "");
        case Operation::divide:
            return api_.BuildFDiv(b_, left, right, "");
        case Operation::lesser:
            return api_.BuildSelect(b_, api_.BuildFCmp(b_, RealOLT, left, right, ""), left, right,
                                    "");
        case Operation::greater:
            return api_.BuildSelect(b_, api_.BuildFCmp(b_, RealOGT, left, right, ""), left, right,
                                    "");
        case Operation::less:
            return byte(api_.BuildFCmp(b_, RealOLT, left, right, ""));
        case Operation::lessEqual:
            return byte(api_.BuildFCmp(b_, RealOLE, left, right, ""));
        default:
            return byte(i.type == NumberType::boolean
                            ? api_.BuildICmp(b_, IntEQ, left, right, "")
                            : api_.BuildFCmp(b_, RealOEQ, left, right, ""));
        }
    }
    // Integers turn around when the result is too large.
    Value wholeResult(Operation operation, Value left, Value right) {
        switch (operation) {
        case Operation::add:
            return api_.BuildAdd(b_, left, right, "");
        case Operation::subtract:
            return api_.BuildSub(b_, left, right, "");
        case Operation::multiply:
            return api_.BuildMul(b_, left, right, "");
        case Operation::divide:
            return support("cyal_quotient", {left, right});
        case Operation::remainder:
            return support("cyal_remainder", {left, right});
        case Operation::less:
            return byte(api_.BuildICmp(b_, IntSLT, left, right, ""));
        case Operation::lessEqual:
            return byte(api_.BuildICmp(b_, IntSLE, left, right, ""));
        default:
            return byte(api_.BuildICmp(b_, IntEQ, left, right, ""));
        }
    }
    // Null when the function is missing.
    Value support(const char* name, std::vector<Value> arguments) {
        auto* function = api_.GetNamedFunction(w_.module, name);
        if (!function) {
            w_.fail("the support code has no " + std::string(name));
            return nullptr;
        }
        return api_.BuildCall2(b_, api_.GlobalGetValueType(function), function, arguments.data(),
                               static_cast<unsigned>(arguments.size()), "");
    }
    void emit(const Plan::Emission& e) {
        if (voice_ && e.kind == runtime::voiceEnd) {
            support("cyal_voice_end", {voice_});
            return;
        }
        if (voice_) {
            support("cyal_ask",
                    {memory_, voice_, integer(e.kind), value(e.numbers[0], NumberType::float64)});
            return;
        }
        std::vector<Value> arguments{memory_, integer(e.kind), integer(e.port)};
        for (const auto slot : e.numbers)
            arguments.push_back(value(slot, NumberType::float64));
        support("cyal_emit", std::move(arguments));
    }
    void call(const Plan::Call& call, std::uint32_t target) {
        const auto& description = primitives::functions()[call.function];
        std::vector<Value> arguments;
        for (const auto object : call.objects)
            arguments.push_back(objects_[object]);
        std::size_t number = 0;
        for (const auto& argument : description.arguments)
            if (!argument.object)
                arguments.push_back(value(call.numbers[number++], argument.number));
        if (description.channel)
            arguments.push_back(value(call.numbers[number], NumberType::float64));
        auto* result = support(description.symbol, arguments);
        if (!result)
            return;
        if (description.result && *description.result != NumberType::boolean)
            store(target, result);
        else if (description.result || description.kind == primitives::Function::Kind::maker)
            store(target, byte(api_.BuildICmp(b_, IntNE, result, integer(0), "")));
    }
    Work& w_;
    const Api& api_;
    Builder b_;
    const Types& t_;
    const Plan& plan_;
    Kind kind_;
    Job work_;
    Value function_ = nullptr, memory_ = nullptr, voice_ = nullptr;
    Block refused_ = nullptr;
    std::set<std::uint32_t> slots_, usedObjects_; // Of the function being written.
    std::vector<Value> places_, objects_;         // Addresses.
    static constexpr std::uint32_t nobody = 0, everybody = ~0u;
    std::vector<std::uint32_t> owners_; // Part that uses a slot, counted from 1.
};

// Builds the whole module around the support code.
class Generator {
  public:
    Generator(Work& work, const Program& program) : w_(work), api_(work.api), program_(program) {}
    bool run() {
        // The numbers of the evaluator and of the generator come from the same source file.
        auto* buffer = api_.CreateMemoryBufferWithMemoryRange(
            reinterpret_cast<const char*>(supportBitcode), supportSize, "support", false);
        const bool unread = api_.ParseBitcodeInContext2(w_.context, buffer, &w_.module) != 0;
        api_.DisposeMemoryBuffer(buffer);
        if (unread)
            return w_.fail("the support code cannot be read");
        types_.emplace(w_);
        auto* runtime = api_.GetNamedGlobal(w_.module, "cyal_runtime");
        if (!runtime)
            return w_.fail("the support code has no runtime");
        runtime_ = api_.GetOperand(api_.GetInitializer(runtime), 0);
        std::vector<Value> entries;
        for (const auto& entry : program_.entries())
            entries.push_back(entryTable(*program_.compiled(entry.name)));
        moduleFunction(entries);
        // Everything else belongs to the module, and disappears when it is not used.
        for (auto* f = api_.GetFirstFunction(w_.module); f; f = api_.GetNextFunction(f))
            hide(f);
        for (auto* g = api_.GetFirstGlobal(w_.module); g; g = api_.GetNextGlobal(g))
            hide(g);
        return w_.error.empty();
    }
    // Names of the functions that run for each frame.
    [[nodiscard]] const std::vector<std::string>& frames() const noexcept {
        return frames_;
    }

  private:
    void hide(Value item) {
        std::size_t size = 0;
        const auto* text = api_.GetValueName2(item, &size);
        const std::string_view name(text, size);
        for (const auto* kept :
             {CYAL_MODULE_FUNCTION, "memcpy", "memset", "_fltused", "__chkstk", "llvm.used"})
            if (name == kept)
                return;
        if (!api_.IsDeclaration(item))
            api_.SetLinkage(item, InternalLinkage);
    }
    // --- Constants ---
    Value integer(std::uint64_t value) {
        return api_.ConstInt(types_->i32, value, false);
    }
    Value wide(std::uint64_t value) {
        return api_.ConstInt(types_->i64, value, false);
    }
    Value real(double value) {
        return api_.ConstReal(types_->f64, value);
    }
    Value nothing() {
        return api_.ConstNull(types_->pointer);
    }
    Value structure(std::vector<Value> fields, std::size_t expected) {
        auto* result = api_.ConstStructInContext(w_.context, fields.data(),
                                                 static_cast<unsigned>(fields.size()), false);
        // The layout of the C header, or the module would be nonsense.
        if (api_.ABISizeOfType(api_.GetModuleDataLayout(w_.module), api_.TypeOf(result)) !=
            expected)
            w_.fail("a table of the module has the wrong size");
        return result;
    }
    Value global(Value content, const char* name = "") {
        auto* result = api_.AddGlobal(w_.module, api_.TypeOf(content), name);
        api_.SetInitializer(result, content);
        api_.SetGlobalConstant(result, true);
        api_.SetUnnamedAddress(result, GlobalUnnamedAddress);
        return result;
    }
    Value text(std::string_view value) {
        auto& known = texts_[std::string(value)];
        if (!known)
            known = global(api_.ConstStringInContext(w_.context, value.data(),
                                                     static_cast<unsigned>(value.size()), false));
        return known;
    }
    template <class T, class F> Value table(const std::vector<T>& items, F write) {
        if (items.empty())
            return nothing();
        std::vector<Value> all;
        for (const auto& item : items)
            all.push_back(write(item));
        return global(api_.ConstArray2(api_.TypeOf(all[0]), all.data(), all.size()));
    }
    Value values(const std::vector<runtime::Value>& all) {
        return table(all, [&](const runtime::Value& v) {
            return structure({integer(v.offset), integer(v.type), real(v.initial)}, sizeof v);
        });
    }
    // Addresses of descriptions that may have different sizes in another version.
    template <class T, class F> Value list(const std::vector<T>& items, F write) {
        return table(items, [&](const T& item) { return global(write(item)); });
    }
    Value entryTable(const CompiledEntry& entry) {
        const auto& shown = entry.entry.shown;
        const auto& name = entry.description.name;
        std::size_t parameter = 0;
        std::vector<Value> fields;
        for (const auto number : {shown.size, shown.role, shown.flags, shown.requirements})
            fields.push_back(integer(number));
        fields.push_back(text(name));
        fields.push_back(text(entry.description.path));
        fields.push_back(list(entry.ports, [&](const CyalPort& p) {
            return structure({integer(p.size), integer(p.kind), integer(p.isOutput),
                              integer(p.channels), integer(p.flags), integer(0), text(p.name),
                              text(p.id), p.format ? text(p.format) : nothing()},
                             sizeof p);
        }));
        fields.push_back(list(entry.parameters, [&](const CyalParameter& p) {
            auto* choices = list(entry.choices[parameter++], [&](const CyalChoice& c) {
                return structure({integer(c.size), integer(0), text(c.name), text(c.id)}, sizeof c);
            });
            return structure({integer(p.size), integer(p.type), integer(p.flags), integer(p.unit),
                              integer(p.choiceCount), integer(0), text(p.name), text(p.id),
                              text(p.group), text(p.unitText), real(p.initial), real(p.minimum),
                              real(p.maximum), real(p.step), real(p.smoothing), choices},
                             sizeof p);
        }));
        fields.push_back(list(entry.controls, [&](const CyalControl& c) {
            return structure({integer(c.size), integer(0), text(c.name), text(c.id)}, sizeof c);
        }));
        fields.push_back(list(entry.fields, [&](const CyalField& f) {
            return structure({integer(f.size), integer(f.copies), text(f.path), text(f.format)},
                             sizeof f);
        }));
        fields.push_back(list(entry.buffers, [&](const CyalBuffer& b) {
            return structure({integer(b.size), integer(b.kind), integer(b.type), integer(b.copies),
                              text(b.path)},
                             sizeof b);
        }));
        fields.push_back(list(entry.voices, [&](const CyalVoices& v) {
            return structure({integer(v.size), integer(v.most), integer(v.midiInput), integer(0),
                              text(v.name), text(v.path)},
                             sizeof v);
        }));
        fields.push_back(list(entry.resources, [&](const CyalResource& r) {
            return structure({integer(r.size), integer(r.kind), integer(r.channels), integer(0),
                              text(r.name), text(r.id), text(r.format)},
                             sizeof r);
        }));
        for (const auto number :
             {shown.portCount, shown.parameterCount, shown.controlCount, shown.fieldCount,
              shown.bufferCount, shown.voicesCount, shown.resourceCount, shown.reserved,
              shown.valueCount, shown.inputPorts, shown.outputPorts, shown.inputChannels,
              shown.outputChannels, shown.midiInputs, shown.midiOutputs, shown.midiKinds})
            fields.push_back(integer(number));
        fields.push_back(wide(shown.memorySize));
        fields.push_back(wide(shown.memoryAlignment));
        // The functions of the runtime, where the support code wrote them.
        const auto first = static_cast<unsigned>(fields.size());
        for (unsigned i = 0; i < 14; ++i)
            fields.push_back(api_.GetOperand(runtime_, first + i));
        const auto& e = entry.entry;
        std::vector<Value> all{
            structure(std::move(fields), sizeof shown),
            integer(e.stateCount),
            integer(e.objectCount),
            values(entry.parameterValues),
            values(entry.states),
            objects(entry.plan, entry.plan.memories),
            values(entry.clock),
            table(entry.rooms,
                  [&](const runtime::Room& r) {
                      return structure({integer(r.offset), integer(r.type), integer(r.isArray),
                                        integer(r.length), integer(r.longest), integer(r.group),
                                        real(r.initial)},
                                       sizeof r);
                  }),
            table(entry.resourcePlaces, [&](std::uint32_t place) { return integer(place); }),
            table(entry.connections, [&](std::uint32_t place) { return integer(place); }),
            voiceGroups(entry),
            entry.groups.empty() ? nothing() : api_.GetNamedGlobal(w_.module, "cyal_voice_work"),
            stages(entry),
            prepareFunction(entry),
            eventFunction(entry)};
        for (const auto place : {e.settings, e.moving, e.signals, e.latency, e.tail, e.sums,
                                 e.voiceOutputs, e.groupCount})
            all.push_back(integer(place));
        return global(structure(std::move(all), sizeof(runtime::Entry)));
    }
    Value objects(const Plan& plan, const std::vector<std::uint32_t>& memories) {
        return table(memories, [&](std::uint32_t index) {
            const auto& object = plan.objects[index];
            auto* type = api_.GetNamedGlobal(w_.module, primitives::types()[object.type].symbol);
            return structure({type, wide(object.offset)}, sizeof(runtime::Object));
        });
    }
    Value voiceGroups(const CompiledEntry& entry) {
        std::vector<std::uint32_t> all(entry.groups.size());
        for (std::uint32_t i = 0; i < all.size(); ++i)
            all[i] = i;
        const auto constant = [&](const runtime::Value& v) {
            return structure({integer(v.offset), integer(v.type), real(v.initial)}, sizeof v);
        };
        return table(all, [&](std::uint32_t i) {
            const auto& g = entry.groups[i];
            const auto& voices = entry.plan.voices[i];
            std::vector<Value> fields;
            for (const auto number :
                 {g.count, g.places, g.mode, g.steals, g.midiInput, g.parameterCount, g.stateCount,
                  g.objectCount, g.outputCount, g.keys, g.place, g.stride, g.own, g.ownEnd,
                  g.settings, g.settingsEnd})
                fields.push_back(integer(number));
            for (const auto& rule : {g.glide, g.bend, g.unison})
                fields.push_back(constant(rule));
            fields.push_back(
                table(entry.voiceParts[i].parameters, [&](const runtime::VoiceParameter& p) {
                    return structure({integer(p.parameter), integer(p.offset)}, sizeof p);
                }));
            fields.push_back(values(entry.voiceParts[i].states));
            fields.push_back(objects(entry.plan, voices.memories));
            fields.push_back(table(voices.sums, [&](std::uint32_t s) { return integer(s); }));
            fields.push_back(
                frameFunction(entry, ".voice." + std::to_string(i),
                              {Section::Kind::frame, i + 1, &voices.piece, &voices.outputs}));
            return structure(std::move(fields), sizeof g);
        });
    }
    Value stages(const CompiledEntry& entry) {
        std::vector<std::uint32_t> all(entry.stages.size());
        for (std::uint32_t i = 0; i < all.size(); ++i)
            all[i] = i;
        static const std::vector<std::uint32_t> none;
        return table(all, [&](std::uint32_t i) {
            const bool last = i + 1 == all.size();
            return entry.stages[i]
                       ? frameFunction(entry, i ? ".render." + std::to_string(i) : ".render",
                                       {Section::Kind::frame, 0, &entry.plan.stages[i],
                                        last ? &entry.plan.outputs : &none})
                       : nothing();
        });
    }
    // --- Functions ---
    Value function(const std::string& name, Type result, std::vector<Type> parameters) {
        return makeFunction(w_, name, result, std::move(parameters));
    }
    std::size_t section(Value made, const std::string& name, const Plan& plan,
                        const Plan::Code& code, const Section::Job& job) {
        return Section(w_, *types_, plan, job).write(made, name, code);
    }
    Value prepareFunction(const CompiledEntry& entry) {
        const auto name = entry.description.name + ".prepare";
        auto* made = function(name, types_->i32, {types_->pointer, types_->pointer});
        section(made, name, entry.plan, entry.plan.prepare, {});
        return made;
    }
    Value eventFunction(const CompiledEntry& entry) {
        const std::vector<Type> types{types_->pointer, types_->pointer, types_->pointer,
                                      types_->i32};
        std::vector<Value> bodies;
        const auto add = [&](const std::vector<Plan::Code>& all, std::uint32_t group) {
            for (const auto& code : all) {
                const auto i = bodies.size();
                bodies.push_back(nullptr);
                if (code.empty())
                    continue;
                const auto& parameters = entry.description.parameters;
                const auto name = entry.description.name + ".event." +
                                  (i < parameters.size() ? parameters[i].name : std::to_string(i));
                bodies.back() = function(name, types_->none, types);
                section(bodies.back(), name, entry.plan, code, {Section::Kind::event, group});
            }
        };
        add(entry.plan.events, 0);
        for (std::uint32_t i = 0; i < entry.plan.voices.size(); ++i)
            add(entry.plan.voices[i].events, i + 1);
        auto* made = function(entry.description.name + ".event", types_->none, types);
        const auto block = [&] { return api_.AppendBasicBlockInContext(w_.context, made, ""); };
        auto* start = block();
        auto* end = block();
        api_.PositionBuilderAtEnd(w_.builder, end);
        api_.BuildRetVoid(w_.builder);
        api_.PositionBuilderAtEnd(w_.builder, start);
        auto* choice = api_.BuildSwitch(w_.builder, api_.GetParam(made, 3), end,
                                        static_cast<unsigned>(bodies.size()));
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (!bodies[i])
                continue;
            auto* chosen = block();
            api_.AddCase(choice, integer(i), chosen);
            api_.PositionBuilderAtEnd(w_.builder, chosen);
            Value arguments[] = {api_.GetParam(made, 0), api_.GetParam(made, 1),
                                 api_.GetParam(made, 2), api_.GetParam(made, 3)};
            api_.BuildCall2(w_.builder, api_.GlobalGetValueType(bodies[i]), bodies[i], arguments, 4,
                            "");
            api_.BuildBr(w_.builder, end);
        }
        return made;
    }
    // Of a stage or of a voice.
    Value frameFunction(const CompiledEntry& entry, const std::string& suffix,
                        const Section::Job& job) {
        const auto name = entry.description.name + suffix;
        const auto pointer = types_->pointer, number = types_->i32;
        auto* made = function(
            name, number, {pointer, pointer, pointer, number, pointer, pointer, number, number});
        const auto parts = section(made, name, entry.plan, job.piece->code, job);
        frames_.push_back(name);
        for (std::size_t i = 0; i < parts; ++i)
            frames_.push_back(partName(name, i));
        return made;
    }
    void moduleFunction(const std::vector<Value>& entries) {
        auto* module = global(structure(
            {integer(sizeof(CyalModule)), integer(CYAL_MODULE_ABI), text(program_.module()),
             text(compilerName()), table(entries, [](Value entry) { return entry; }),
             integer(entries.size()), integer(0), text(program_.table().source)},
            sizeof(CyalModule)));
        auto* made = function(CYAL_MODULE_FUNCTION, types_->pointer, {types_->i32});
        const auto block = [&] { return api_.AppendBasicBlockInContext(w_.context, made, ""); };
        auto *start = block(), *known = block(), *unknown = block();
        api_.PositionBuilderAtEnd(w_.builder, start);
        auto* same =
            api_.BuildICmp(w_.builder, IntEQ, api_.GetParam(made, 0), integer(CYAL_MODULE_ABI), "");
        api_.BuildCondBr(w_.builder, same, known, unknown);
        api_.PositionBuilderAtEnd(w_.builder, known);
        api_.BuildRet(w_.builder, module);
        api_.PositionBuilderAtEnd(w_.builder, unknown);
        api_.BuildRet(w_.builder, nothing());
    }
    static std::string compilerName() {
        return std::string("CyAL ") + version() + ", LLVM " CYAL_LLVM_VERSION;
    }
    Work& w_;
    const Api& api_;
    const Program& program_;
    std::optional<Types> types_;
    Value runtime_ = nullptr;
    std::map<std::string, Value> texts_;
    std::vector<std::string> frames_;
};
// Names of the functions that remain in the optimized code of the frames. LLVM may have replaced
// or removed any function since they were written: only the names are sure.
std::vector<std::string> remainingCalls(const Api& api, Module module,
                                        const std::vector<std::string>& frames) {
    const std::set<std::string> parts(frames.begin(), frames.end());
    std::set<std::string> names;
    for (const auto& frame : frames) {
        auto* function = api.GetNamedFunction(module, frame.c_str());
        for (auto* block = function ? api.GetFirstBasicBlock(function) : nullptr; block;
             block = api.GetNextBasicBlock(block))
            for (auto* i = api.GetFirstInstruction(block); i; i = api.GetNextInstruction(i)) {
                if (!api.IsACallInst(i))
                    continue;
                auto* called = api.IsAFunction(api.GetCalledValue(i));
                std::size_t size = 0;
                const auto* text = called ? api.GetValueName2(called, &size) : "";
                const auto name = called ? std::string(text, size) : "an address";
                // Bounded and written for this, or operations of LLVM that become a few
                // instructions.
                bool harmless = name == "cyal_emit" || name.starts_with("cyal_math_") ||
                                name.starts_with("cyal_sound_") ||
                                name.find("@math@cyal@@") != std::string::npos ||
                                name.find("@sounds@cyal@@") != std::string::npos;
                for (const auto* known :
                     {"llvm.abs.", "llvm.assume", "llvm.fabs.", "llvm.lifetime.", "llvm.smax.",
                      "llvm.smin.", "llvm.sqrt.", "llvm.umax.", "llvm.umin.",
                      "llvm.vector.reduce."})
                    harmless = harmless || name.starts_with(known);
                // Silence written in a whole block: memset is in the module, and bounded.
                harmless = harmless || name.starts_with("llvm.memset.");
                if (name.starts_with("llvm.memcpy.")) {
                    auto* length = api.IsAConstantInt(api.GetOperand(i, 2));
                    harmless = length && api.ConstIntGetZExtValue(length) <= 128;
                }
                if (!harmless && !parts.contains(name))
                    names.insert(name);
            }
    }
    return {names.begin(), names.end()};
}
} // namespace
std::shared_ptr<const ObjectCode> generate(const Program& program, std::string& error,
                                           const GenerateOptions& options) {
    const auto* api = load(error);
    if (!api)
        return nullptr;
    Work work(*api);
    auto result = std::make_shared<ObjectCode>();
    const auto emit = [&] {
        Target target = nullptr;
        char* text = nullptr;
        if (api->GetTargetFromTriple(triple, &target, &text))
            return work.fail(work.take(text));
        work.machine = api->CreateTargetMachine(target, triple, "x86-64", "", CodeGenLevelDefault,
                                                RelocPIC, CodeModelDefault);
        Generator generator(work, program);
        if (!generator.run())
            return false;
        // An error of the generator stops here, instead of making wrong code.
        const bool wrong = api->VerifyModule(work.module, ReturnStatusAction, &text) != 0;
        if (auto reason = work.take(text); wrong)
            return work.fail(std::move(reason));
        auto* passes = api->CreatePassBuilderOptions();
        api->PassBuilderOptionsSetSLPVectorization(passes, true); // As Clang does.
        // First without what this program does not use: most of the support code.
        const auto failed = message(
            *api, api->RunPasses(work.module, "globaldce,default<O2>", work.machine, passes));
        api->DisposePassBuilderOptions(passes);
        if (!failed.empty() || !work.error.empty())
            return work.fail(failed);
        result->calls = remainingCalls(*api, work.module, generator.frames());
        if (options.keepText)
            result->text = work.take(api->PrintModuleToString(work.module));
        Buffer buffer = nullptr;
        if (api->TargetMachineEmitToMemoryBuffer(work.machine, work.module, ObjectFile, &text,
                                                 &buffer))
            return work.fail(work.take(text));
        const auto* start = api->GetBufferStart(buffer);
        result->bytes.assign(start, start + api->GetBufferSize(buffer));
        api->DisposeMemoryBuffer(buffer);
        return work.error.empty();
    };
    if (emit())
        return result;
    error = work.error;
    return nullptr;
}
} // namespace cyal::native
