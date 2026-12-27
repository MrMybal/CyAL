#pragma once
#include "cyal/Program.h"
#include <vector>
namespace cyal {
// The intermediate representation: one entry, nodes included, as short lists of operations. The
// evaluator runs it and the generator translates it. Every number has a slot of its own. A jump
// goes forward, or back a number of times known in advance: the work of a frame is bounded.
struct Plan {
    enum class Operation : std::uint8_t {
        copy,
        negate,
        add,
        subtract,
        multiply,
        divide,    // Of integers: towards zero, and 0 when dividing by zero.
        remainder, // Of integers: a - b * (a / b), and 0 when dividing by zero.
        toFloat,
        toInt, // Towards zero, at most the limits of the type. 0 for NaN.
        less,
        lessEqual,
        equal,
        invert,
        floor,
        lesser,       // left < right ? left : right
        greater,      // left > right ? left : right
        look,         // Constant at the place `left` of tables[right].
        fetch,        // Value at the place `left` of buffers[right], an array;
        put,          // the reverse, from `target`.
        recall,       // Value written `left` frames ago in buffers[right], a delay,
        recallBefore, // when the one of this frame is not there yet.
        record,       // Writes `left` in buffers[right], for this frame.
        clear,        // Forgets everything in buffers[right].
        call,         // calls[left]
        emit,         // emissions[left]
        skip,         // Passes over the next `right` operations,
        skipUnless,   // or does so when `left` is false.
        repeat,       // One more turn in `target`; goes back over `right` operations before this
                      // one, while there are fewer than `left` turns, a constant.
        require       // Refuses the preparation when `left` is false.
    };
    struct Instruction {
        Operation operation = Operation::copy;
        NumberType type = NumberType::float32; // Of the operands.
        std::uint32_t target = 0, left = 0, right = 0;
    };
    using Code = std::vector<Instruction>;
    struct Slot {
        // derived: computed again after a change of parameter, never saved.
        enum class Kind : std::uint8_t { temporary, constant, parameter, prepared, state, derived };
        Kind kind = Kind::temporary;
        NumberType type = NumberType::float32;
        std::uint32_t offset = 0; // In the memory of the instance or of the voice; from
                                  // parameter on.
        double initial = 0;
        std::uint32_t voice = 0; // Place in `voices`, from 1. 0: of the instance.
        // A parameter is a value that only the runtime changes.
        [[nodiscard]] bool isKept() const noexcept {
            return kind >= Kind::parameter;
        }
    };
    struct Object {
        std::uint32_t type = 0; // Index in primitives::types().
        std::uint32_t offset = 0;
        bool derived = false;    // Settings that events compute again.
        std::uint32_t voice = 0; // As a slot.
    };
    struct Call {
        std::uint32_t function = 0; // Index in primitives::functions().
        std::vector<std::uint32_t> objects, numbers;
    };
    // Constants in slots that follow each other, in the memory as well.
    struct Table {
        std::uint32_t first = 0, length = 0;
    };
    // A delay or an array. Its values are in the storage given by the host.
    struct Buffer {
        bool array = false;
        NumberType type = NumberType::float32;
        std::uint32_t offset = 0;  // Of its runtime::Buffer in the memory of the instance.
        std::uint32_t length = 0;  // Of an array.
        std::uint32_t longest = 0; // Slot of the longest delay.
        double initial = 0;        // Of an array.
        std::uint32_t voice = 0;   // As a slot.
    };
    // Something asked of the host.
    struct Emission {
        std::uint32_t kind = 0, port = 0;     // As runtime::emit.
        std::uint32_t numbers[3] = {0, 0, 0}; // Slots: number, value, channel.
    };
    // A signal, and the slot that holds it for the frame being computed. The signals are the audio
    // inputs, then those that one piece leaves to another one.
    struct Signal {
        std::uint32_t slot = 0, signal = 0;
    };
    // Computes some frames, all of them before the next piece.
    struct Piece {
        Code code;
        std::vector<Signal> loads, stores;
        [[nodiscard]] bool isEmpty() const noexcept {
            return code.empty() && stores.empty();
        }
    };
    // Copies of one node that share the notes. They have the same code, each with its memory; the
    // sum of their outputs goes to the next stage.
    struct Voices {
        std::uint32_t count = 0, places = 0, mode = 0; // places: with those that fade out.
        bool steals = true;
        std::uint32_t midiInput = 0;
        std::uint32_t glide = 0, bend = 0, unison = 0; // Slots.
        Piece piece;
        std::vector<std::uint32_t> outputs, sums; // Slots of a voice; signals that get the sum.
        std::vector<Code> events;                 // In the order of runtime::VoiceBodies.
        struct Parameter {
            std::uint32_t parameter = 0, slot = 0; // Of the entry; its value for the voice.
        };
        std::vector<Parameter> parameters;
        std::vector<std::uint32_t> states, memories; // As those of the instance.
        // In the memory of the instance: what the runtime knows of the notes, then the places,
        // and one more that is a voice ready to start.
        std::uint32_t keys = 0, place = 0, stride = 0;
        // In the memory of a voice: what a new one copies. The settings come last.
        std::uint32_t own = 0, ownEnd = 0, settings = 0, settingsEnd = 0;
        [[nodiscard]] std::uint32_t model() const noexcept {
            return place + places * stride;
        }
    };
    std::vector<Slot> slots;
    std::vector<Object> objects;
    std::vector<Call> calls;
    std::vector<Emission> emissions;
    std::vector<Table> tables;
    std::vector<Buffer> buffers;
    Code prepare;
    // The first stage, the voices of the first group, the second stage, and so on.
    std::vector<Piece> stages;
    std::vector<Voices> voices;
    std::uint32_t sums = 0;   // Signals after the audio inputs.
    std::vector<Code> events; // In the order of runtime::Bodies.
    std::vector<std::uint32_t> inputs, outputs, parameters, states; // Slots.
    std::vector<std::uint32_t> memories;                            // Objects to save.
    std::vector<std::uint32_t> resources;                           // Objects, one for each.
    std::vector<std::uint32_t> clock; // Slots, by runtime::ClockField. Empty without a song.
    std::uint32_t midiInputs = 0, midiOutputs = 0;
    std::uint32_t sampleRate = 0, quality = 0, latency = 0, tail = 0; // Slots.
    // By audio input port: the slot that tells whether it has a cable, or 0.
    std::vector<std::uint32_t> connections;
    // Places of what the runtime keeps in the memory of the instance.
    std::uint32_t settings = 0, active = 0, pointers = 0; // pointers: by signal.
    std::uint64_t memorySize = 0, memoryAlignment = 8;
};
} // namespace cyal
