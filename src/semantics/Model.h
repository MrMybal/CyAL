#pragma once
#include "cyal/Program.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>
// The typed graph: names are resolved to indices, literals have a type, node order is known.
namespace cyal::model {
struct ValueType {
    NumberType number = NumberType::float32;
    std::uint32_t channels = 0; // 0 for a plain value, which applies to every channel.
    friend bool operator==(const ValueType&, const ValueType&) = default;
};
struct Expression;
using ExpressionPtr = std::unique_ptr<Expression>;
// One argument of a call: a number, or an object among the memories or the constants.
struct Argument {
    ExpressionPtr number;
    std::uint32_t constant = 0; // Index of the prepared object when there is no number.
};
// What a program reads of the song.
enum class SongValue : std::uint8_t { playing, tempo, beat, barStart, beatsPerBar };
struct Expression {
    enum class Kind : std::uint8_t {
        constant,
        port,
        parameter,
        local,
        memory,
        prepared,
        sampleRate,
        transport,
        note,      // Of what plays it: a runtime::NoteValue.
        connected, // Whether an optional port has a cable.
        quality,
        element, // Of a memory or a constant that is an array: left is the place.
        history, // Of a delay: left is the age. Channel by channel, as its memory.
        negate,
        add,
        subtract,
        multiply,
        divide,
        remainder, // Of integers.
        convert,
        less,
        lessEqual,
        equal,
        invert,
        both,
        either,
        call, // Of a primitive.
        apply // Of a function of the module, for each channel.
    };
    Kind kind = Kind::constant;
    ValueType type;
    // Port, parameter, local, memory, constant, primitive, function, SongValue or NoteValue.
    std::uint32_t index = 0;
    double constant = 0;           // Already rounded to its type.
    std::uint32_t channel = every; // Of a signal, when only one is read.
    static constexpr std::uint32_t every = ~0u;
    bool prepared = false; // Element of a constant. History read before the present frame.
    ExpressionPtr left, right;
    std::uint32_t object = 0; // Memory a method works on, or resource that is read.
    std::vector<Argument> arguments;
};
struct Statement {
    // give: the result of a function. repeat: a loop.
    enum class Kind : std::uint8_t { assign, call, branch, emit, record, clear, give, repeat };
    enum class Target : std::uint8_t { port, local, memory, element };
    Kind kind = Kind::assign;
    Target target = Target::local;
    std::uint32_t index = 0;
    std::uint32_t channel = Expression::every; // When only one is written.
    ValueType type;      // Of the target; a plain value is repeated on each channel.
    ExpressionPtr value; // Value, call or condition; what a delay receives.
    ExpressionPtr place; // Of an element.
    std::vector<Statement> body, otherwise;
    // To emit: index is the MIDI output, the control or the note input.
    std::uint32_t action = 0; // As runtime::emit.
    ExpressionPtr numbers[3]; // Number, value and channel; null when it has none.
    // To repeat: index is the variable, a local.
    std::int32_t first = 0, step = 1;
    std::uint32_t turns = 0;
};
struct Body {
    std::vector<Statement> statements;
    std::uint32_t locals = 0;
};
// The first locals of the body receive the arguments.
struct Event {
    enum class Source : std::uint8_t { parameter, midi, change, transport, note };
    static constexpr std::uint32_t every = CYAL_MIDI_KINDS;
    Source source = Source::parameter;
    std::uint32_t index = 0; // Parameter, port or control.
    // Of a MIDI event, or every for the kinds without a body of their own. Of the transport:
    // start, stop or jump. Of a note: on or off.
    std::uint32_t kind = 0;
    std::uint32_t arguments = 0;
    Body body;
};
struct Control {
    std::string name, id;
    Span span;
};
struct Port : PortDescription {
    Span span;
};
// Of the processor itself, or of one of its nodes when published.
struct Parameter : ParameterDescription {
    bool published = false;
    std::uint32_t node = 0, parameter = 0; // Published only.
    Span span;
};
struct Resource : ResourceDescription {
    bool published = false;
    std::uint32_t node = 0, resource = 0; // Published only.
    Span span;
};
// Kept from one frame to the next.
struct Memory {
    std::string name, id;
    std::optional<std::uint32_t> object; // Type of the primitive, otherwise a number.
    NumberType type = NumberType::float32;
    double initial = 0;
    std::uint32_t channels = 0; // One memory for each. 0: a single one, for a plain value.
    std::uint32_t length = 0;   // Of an array.
    bool delay = false;
    ExpressionPtr size;                    // Of a delay: the longest one, in frames.
    std::optional<std::uint32_t> resource; // That a player plays.
    Span span;
};
// Computed once for a sample rate, in the order of the text.
struct Prepared {
    std::string name;
    std::optional<std::uint32_t> object;
    NumberType type = NumberType::float32;
    ExpressionPtr value;               // For an object, the call that makes it.
    std::vector<ExpressionPtr> values; // Of an array.
    bool derived = false;        // Computed again after each change of a parameter that it reads.
    std::optional<double> known; // By the compiler already.
    Span span;
};
// How the notes share the copies of a voice.
struct VoiceRules {
    struct Number {
        double value = 0;
        std::optional<std::uint32_t> parameter; // Own one, instead of the value.
    };
    std::uint32_t count = 0; // 0: not a voice.
    std::uint32_t mode = 0;  // As voiceModes.
    bool steals = true;
    Number glide{}, bend{2, {}}, unison{1, {}}; // Seconds, semitones, voices.
};
struct Node {
    std::string name, id;
    std::uint32_t processor = 0;
    Span span;
    VoiceRules voices{};
    Span statement{};
};
// What feeds an audio input or an output of the graph.
struct Source {
    enum class Kind : std::uint8_t { none, port, node };
    Kind kind = Kind::none;
    std::uint32_t node = 0, port = 0;
    Span span;
};
struct NodeInputs {
    std::vector<Source> ports;                            // By port of the node.
    std::vector<std::optional<std::uint32_t>> parameters; // Own parameter wired to each one.
    std::vector<std::optional<std::uint32_t>> resources;  // The same.
};
struct Processor {
    std::string name;
    Role role = Role::processor;
    bool isPublic = false;
    std::uint32_t file = 0; // Of its spans, as in a diagnostic.
    Span span;
    std::vector<Port> ports;
    std::vector<Parameter> parameters;
    std::vector<Resource> resources;
    std::vector<Node> nodes;
    // Written as samples:
    std::vector<Memory> memories;
    std::vector<Prepared> constants;
    ExpressionPtr latency, tail; // In frames. Null when nothing is said.
    bool endless = false, unrepeatable = false;
    bool ends = false;   // Its note, itself or by one of its nodes.
    bool sounds = false; // Has voices, itself or in one of its nodes.
    Body sample;
    std::vector<Control> controls;
    std::vector<Event> events;
    // Written as a graph:
    std::vector<NodeInputs> inputs; // By node.
    std::vector<Source> outputs;    // By port.
    std::vector<std::uint32_t> order;
};
// Gives a value that depends on its arguments only, and on the sample rate.
struct Function {
    std::string name;
    std::vector<NumberType> arguments; // The first locals of the body.
    NumberType result = NumberType::float32;
    Body body;
};
// Everything that the entries need, from all the files.
struct Module {
    std::string name;
    std::vector<Function> functions;
    std::vector<Processor> processors;
};
} // namespace cyal::model
