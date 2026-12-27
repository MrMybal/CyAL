#pragma once
#include "cyal/Program.h"
#include "plan/Plan.h"
#include "runtime/Runtime.h"
namespace cyal {
// What each operation gives, for the evaluator and for the constants that the compiler needs to
// know. Every number is held by a double, which has room for any float, int or bool.
template <class T> double calculate(Plan::Operation operation, T left, T right) noexcept {
    using Operation = Plan::Operation;
    switch (operation) {
    case Operation::negate:
        return static_cast<T>(-left);
    case Operation::add:
        return static_cast<T>(left + right);
    case Operation::subtract:
        return static_cast<T>(left - right);
    case Operation::multiply:
        return static_cast<T>(left * right);
    case Operation::divide:
        return static_cast<T>(left / right);
    case Operation::less:
        return left < right;
    case Operation::lessEqual:
        return left <= right;
    case Operation::equal:
        return left == right;
    case Operation::lesser:
        return left < right ? left : right;
    case Operation::greater:
        return left > right ? left : right;
    default:
        return left;
    }
}
// Integers of 32 bits: a result that is too large turns around, and a division by zero gives 0.
// 64 bits hold every exact result.
template <>
inline double calculate(Plan::Operation operation, std::int64_t left, std::int64_t right) noexcept {
    using Operation = Plan::Operation;
    const auto wrapped = [](std::int64_t value) -> double {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(value));
    };
    switch (operation) {
    case Operation::negate:
        return wrapped(-left);
    case Operation::add:
        return wrapped(left + right);
    case Operation::subtract:
        return wrapped(left - right);
    case Operation::multiply:
        return wrapped(left * right);
    case Operation::divide:
        return runtime::quotient(static_cast<std::int32_t>(left), static_cast<std::int32_t>(right));
    case Operation::remainder:
        return runtime::remainder(static_cast<std::int32_t>(left),
                                  static_cast<std::int32_t>(right));
    case Operation::less:
        return left < right;
    case Operation::lessEqual:
        return left <= right;
    case Operation::equal:
        return left == right;
    default:
        return wrapped(left);
    }
}
// type: of the operands.
inline double calculate(Plan::Operation operation, NumberType type, double left,
                        double right) noexcept {
    switch (type) {
    case NumberType::float32:
        return calculate(operation, static_cast<float>(left), static_cast<float>(right));
    case NumberType::int32:
        return calculate(operation, static_cast<std::int64_t>(left),
                         static_cast<std::int64_t>(right));
    default:
        return calculate(operation, left, right);
    }
}
} // namespace cyal
