#pragma once
#include "cyal/Program.h"
#include "syntax/Lexer.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>
// What the author wrote, before any check. Every element keeps its place in the text, and File
// keeps all tokens, comments included. A statement goes from its first word to its semicolon.
namespace cyal::syntax {
// The text is empty when the name is missing; the parser has already reported it.
struct Name {
    std::string text;
    Span span;
};
using Identifier = std::optional<Name>; // Text of id("..."), span of the quoted text.
enum class TypeKind : std::uint8_t {
    invalid,
    float32,
    float64,
    boolean,
    int32,
    audio,
    midi,
    transport,
    note, // Of a port, as the next one.
    control,
    choice, // Of a parameter.
    delay,  // Of a state.
    named
};
struct TypeName {
    TypeKind kind = TypeKind::invalid;
    std::uint32_t channels = 0;   // Of audio, and of a delay that has one memory for each.
    std::string text;             // Imported type, or name of the format of an audio signal.
    std::optional<Name> constant; // That gives the number of channels.
    bool discrete = false;        // Written so.
    bool bipolar = false;         // Control only.
    Span span;
};
enum class Operator : std::uint8_t {
    none,
    add,
    subtract,
    multiply,
    divide,
    remainder,
    less,
    lessEqual,
    greater,
    greaterEqual,
    equal,
    notEqual,
    both,  // &&
    either // ||
};
struct Expression {
    enum class Kind : std::uint8_t {
        literal,
        name,
        member,
        element, // text[left]
        negate,
        invert,
        binary,
        convert,
        call
    };
    Kind kind = Kind::literal;
    Span span;
    std::string text;                 // Literal, true, false, or name.
    TypeName type;                    // Target of a conversion.
    Operator symbol = Operator::none; // Of a binary operation.
    std::optional<Name> owner;        // Of a call or a member: what comes before the point.
    Name called;                      // Of a call or a member.
    std::vector<std::unique_ptr<Expression>> arguments; // Of a call.
    std::uint32_t depth = 1;
    std::unique_ptr<Expression> left, right;
};
using ExpressionPtr = std::unique_ptr<Expression>;
struct Statement {
    // give: return value;
    // loop: for (int target = value; target test limit; target compound step)
    enum class Kind : std::uint8_t { assign, call, branch, give, loop };
    Kind kind = Kind::assign;
    Span span;                              // Of the first word, except for an assignment.
    Name target;                            // Assignment and loop.
    ExpressionPtr place;                    // Of the target: a channel, or a place of an array.
    std::optional<TypeName> declared;       // Local variable.
    Operator compound = Operator::none;     // add for +=, none for a plain =.
    ExpressionPtr value;                    // Value, call or condition. Null when missing.
    std::vector<Statement> body, otherwise; // Branch and loop; the second one, branch only.
    Operator test = Operator::none;         // Loop only, as the next ones.
    ExpressionPtr limit, step;              // step is null for ++ and --.
};
struct Port {
    bool output = false;
    TypeName type;
    bool optional = false;
    Name name;
    Identifier id;
    Span statement;
};
struct Constant {
    std::string text; // Without the sign; empty when missing. A name for a choice.
    bool negative = false;
    Span span;
};
struct Range {
    Constant minimum, maximum;
    Span span;
};
// What follows the value of a parameter, as unit(hertz): words, numbers and quoted texts.
struct Attribute {
    struct Value {
        enum class Kind : std::uint8_t { word, number, text } kind = Kind::word;
        Name name; // Word or text.
        Constant number;
        Identifier id; // Of a choice.
    };
    Name name;
    std::vector<Value> values;
    Span span{}; // Whole.
};
struct Parameter {
    TypeName type;
    Name name;
    Constant initial;
    std::optional<Range> range;
    std::vector<Attribute> attributes; // The other ones.
    Identifier id;
    Span statement;
};
// Kept from one frame to the next: a number, an array, an object of an imported type or a delay.
struct State {
    TypeName type;
    Name name;
    ExpressionPtr length; // Between brackets, for an array.
    ExpressionPtr size;   // Between parentheses, for a delay.
    std::optional<Constant> initial;
    Identifier id;
    Span statement;
};
// Computed when the host prepares, and again after each change of a parameter that it reads when
// it is derived.
struct Prepared {
    bool derived = false;
    TypeName type;
    Name name;
    ExpressionPtr length; // For an array.
    ExpressionPtr value;
    std::vector<ExpressionPtr> values; // Of an array.
    Span statement;
};
// What the processor tells of itself, as latency = 64.0;
struct Announcement {
    Name name;
    ExpressionPtr value; // Null for a word alone.
    Span statement;
};
struct Node {
    Name name, type;
    std::vector<Attribute> attributes; // Of a voice: how the notes share its copies.
    Identifier id;
    Span statement;
};
// resource kind<width> name words;
struct Resource {
    Name kind;
    std::optional<TypeName> width; // Only its channels, or the constant that gives them.
    Name name;
    std::vector<Attribute> attributes;
    Identifier id;
    Span statement;
};
struct Publication {
    Name node, parameter, name;
    std::vector<Attribute> attributes;
    Identifier id;
    Span statement;
};
struct Endpoint {
    std::optional<Name> node;
    Name port;
    Span span;
};
struct Connection {
    Endpoint from, to;
    Span span;
    Span statement;
};
template <class T> struct Body {
    Span keyword, open;
    std::vector<T> items;
};
struct Control {
    Name name;
    Identifier id;
    Span statement;
};
// event source { }  or  event source.kind(arguments) { }
struct Event {
    Name source;
    std::optional<Name> kind;
    std::vector<Name> arguments;
    Body<Statement> body;
};
struct Import {
    Name library;
    std::vector<Name> symbols;
    Span statement;
};
// Of the module: a number that every element sees.
struct Shared {
    bool isPublic = false;
    TypeName type;
    Name name;
    ExpressionPtr value;
};
struct Function {
    struct Argument {
        TypeName type;
        Name name;
    };
    bool isPublic = false;
    TypeName result;
    Name name;
    std::vector<Argument> arguments;
    Body<Statement> body;
};
using cyal::Role;
struct Processor {
    bool isPublic = false;
    bool damaged = false; // Has a syntax error: some of its elements may be missing.
    Role role = Role::processor;
    Name name;
    Span open;
    std::vector<Port> ports;
    std::vector<Parameter> parameters;
    std::vector<Resource> resources;
    std::vector<State> states;
    std::vector<Prepared> constants;
    std::vector<Announcement> announcements;
    std::vector<Control> controls;
    std::vector<Event> events;
    std::vector<Node> nodes;
    std::vector<Publication> publications;
    std::vector<Body<Statement>> samples;
    std::vector<Body<Connection>> graphs;
};
struct File {
    std::vector<Token> tokens;
    Name module;
    Span statement; // Of the module.
    std::vector<Import> imports;
    std::vector<Shared> constants;
    std::vector<Function> functions;
    std::vector<Processor> processors;
};
// Always returns a tree. After an error, reading resumes at the next declaration or statement.
[[nodiscard]] File parse(const SourceFile&, std::vector<Diagnostic>&);
// The name in `module name;`, at the start of the text. Empty when it is missing or wrong.
[[nodiscard]] std::string moduleOf(const SourceFile&);
} // namespace cyal::syntax
