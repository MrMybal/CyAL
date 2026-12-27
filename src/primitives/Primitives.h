#pragma once
#include "cyal/Program.h"
#include "runtime/Runtime.h"
#include <optional>
#include <string_view>
#include <vector>
// What a program can import. Each name stands for a function of support/Support.cpp, which is
// linked here for the evaluator and built into every compiled module.
namespace cyal::primitives {
struct Type {
    std::string_view library, name;
    bool prepared = false; // Settings shared and constant, otherwise the memory of one instance.
    // Of the saved fields. Another meaning of the same fields needs another format.
    std::string_view format;
    std::vector<std::string_view> fields;
    const char* symbol = nullptr;
    const runtime::ObjectType* layout = nullptr;
    // Of a player: the resource given when it is declared, that its functions receive after it.
    std::optional<ResourceKind> plays = std::nullopt;
    bool inPlace = false; // Never copied while a program runs: it is large, or the host has it.
};
struct Argument {
    std::optional<std::uint32_t> object; // Index in types().
    NumberType number = NumberType::float64;
};
struct Function {
    enum class Kind : std::uint8_t {
        function, // name(...)
        method,   // object.name(...)
        maker,    // Type.name(...): computes prepared settings, or refuses them.
        reading,  // resource.name(...)
        value     // resource.name
    };
    Kind kind = Kind::function;
    std::string_view library;
    std::uint32_t owner = 0; // Index in types(), except for a plain function.
    std::string_view name;
    std::vector<Argument> arguments;
    std::optional<NumberType> result;
    // C function: the object, then the arguments in order. A bool is returned as an int32.
    const char* symbol = nullptr;
    double (*run)(void* const* objects, const double* numbers) = nullptr;
    // reals: works on doubles, and rounds its result when the arguments are float. numbers: the
    // same, and with int as well.
    enum class Follows : std::uint8_t { nothing, reals, numbers };
    Follows follows = Follows::nothing;
    std::string_view names{}, about{}; // Of the arguments, separated by spaces; one line of text.
    std::uint32_t kinds = 0;           // Of the resources that have it, one bit for each.
    // Called for each channel of the resource, with its number as the last argument, a double.
    // Otherwise what reads a resource gives a single value.
    bool channel = false;
    [[nodiscard]] bool reads() const noexcept {
        return kind == Kind::reading || kind == Kind::value;
    }
};
inline constexpr std::size_t maximumArguments = 8; // Object included.
// The last type, without a name: a runtime::Resource in the memory of an instance.
inline constexpr std::uint32_t resourceType = 6;
[[nodiscard]] const std::vector<Type>& types();
[[nodiscard]] const std::vector<Function>& functions();
} // namespace cyal::primitives
