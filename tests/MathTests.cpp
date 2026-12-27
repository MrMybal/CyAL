#include "../support/Elementary.h"
#include "Engines.h"
#include "primitives/Primitives.h"
#include <bit>
#include <cmath>
#include <iomanip>
#include <limits>
#include <random>
// cy.math, on every engine.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Out = std::vector<float>;
constexpr double infinite = std::numeric_limits<double>::infinity();
constexpr double notANumber = std::numeric_limits<double>::quiet_NaN();
std::string effect(const std::string& declarations, const std::string& sample) {
    return "module t;\nimport cy.math.{abs, min, max, clamp, floor, sqrt, exp, log, pow, sin, cos,"
           " tan, atan, tanh, decibelsToGain, gainToDecibels, noise};\nimport"
           " cy.midi.{noteFrequency};\npub processor E {\n in audio<1> x;\n out audio<1> y;\n" +
           declarations + "\n sample { " + sample + " }\n}\n";
}
Out play(const std::string& text, const Out& x) {
    return test::everywhere(text, {x}, static_cast<std::uint32_t>(x.size())).outputs.at(0);
}
double call(std::string_view name, std::vector<double> numbers) {
    for (const auto& function : primitives::functions())
        if (function.library == "cy.math" && function.name == name) {
            CHECK(function.run && function.arguments.size() == numbers.size());
            return function.run(nullptr, numbers.data());
        }
    CHECK(false);
    return 0;
}
// Doubles between both.
std::uint64_t distance(double a, double b) {
    if (a == b || (a != a && b != b))
        return 0;
    const auto place = [](double x) { // Counted from the lowest one.
        const auto bits = std::bit_cast<std::uint64_t>(x);
        constexpr auto sign = std::uint64_t{1} << 63;
        return bits & sign ? sign - (bits & ~sign) : sign + bits;
    };
    return std::max(place(a), place(b)) - std::min(place(a), place(b));
}
struct Random {
    std::mt19937_64 numbers{2026};
    double operator()(double least, double most) {
        return least + (most - least) * static_cast<double>(numbers() >> 11) * 0x1p-53;
    }
    double magnitude(double least, double most) { // Powers of 2, both signs.
        const auto size = std::ldexp((*this)(1, 2), static_cast<int>((*this)(least, most)));
        return numbers() & 1 ? size : -size;
    }
};
} // namespace

TEST(Math, functionsOfTheLanguage) {
    const auto one = [](const std::string& expression, float x) {
        return play(effect("", "y = " + expression + ";"), {x}).at(0);
    };
    CHECK_EQUAL(one("abs(x)", -2.5f), 2.5f);
    CHECK_EQUAL(one("min(x, 1.0) + max(x, 7.0)", 3), 8.f);
    CHECK_EQUAL(one("clamp(x, -1.0, 1.0)", -3), -1.f);
    CHECK_EQUAL(one("floor(x)", -2.5f), -3.f);
    CHECK_EQUAL(one("sqrt(x)", 6.25f), 2.5f);
    CHECK_EQUAL(one("exp(x)", 1), std::exp(1.f));
    CHECK_EQUAL(one("log(x)", 10), std::log(10.f));
    CHECK_EQUAL(one("pow(x, 3)", 5), 125.f);
    CHECK_EQUAL(one("sin(x) * 2", 0.5f), std::sin(0.5f) * 2);
    CHECK_EQUAL(one("cos(x)", 0.5f), std::cos(0.5f));
    CHECK_EQUAL(one("tan(x)", 0.5f), std::tan(0.5f));
    CHECK_EQUAL(one("atan(x)", 1), std::atan(1.f));
    CHECK_EQUAL(one("tanh(x)", 0.25f), std::tanh(0.25f));
    CHECK_EQUAL(one("decibelsToGain(x)", 20), 10.f);
    CHECK_EQUAL(one("gainToDecibels(x)", 100), 40.f);
    CHECK_EQUAL(one("float(noteFrequency(x))", 81), 880.f);
}
TEST(Math, followsTheTypeOfItsArguments) {
    // With float only, the result is a float; one double is enough to have a double.
    CHECK(test::valid(effect("", "y = min(x, 0.1) + sin(x);")) != nullptr);
    REFUSED(effect("const double d = 0.1;", "y = min(x, d);"), Code::precisionLoss, "min(x, d)");
    REFUSED(effect("const double d = 0.1;", "y = x; y += tanh(d);"), Code::precisionLoss,
            "tanh(d)");
    CHECK(play(effect("const float third = 0.1; const double same = 0.1;",
                      "y = 0; if (max(third, 0.0) == same) { y = 1; } if (max(same, 0.0) == same)"
                      " { y += 2; }"),
               {0}) == Out{2});
    // An int stays one where every result is one; elsewhere it is read as a double.
    CHECK(play(effect("state int n = -2147483648;",
                      "int a = abs(n); int b = max(n, -5) + min(7, n + 1) % 100 + clamp(n, 1, 9);"
                      " y = float(b); if (a == 2147483647) { y += 1000; }"),
               {0}) == Out{949});
    CHECK(play(effect("state int n = 9;", "double r = sqrt(n); y = float(r + pow(n, 0.5));"),
               {0}) == Out{6});
    CHECK(play(effect("", "y = 0; if (sqrt(9) > 2) { y = 1; } if (abs(-9) == 9) { y += 2; }"),
               {0}) == Out{3});
    REFUSED(effect("state int n = 9;", "int r = sqrt(n); y = x;"), Code::integerMix, "sqrt(n)");
    REFUSED(effect("state int n = 9;", "y = min(x, n);"), Code::integerMix, "n");
    REFUSED(effect("state bool b = true;", "y = abs(b); "), Code::invalidType, "b");
    REFUSED(effect("", "y = min(x);"), Code::invalidArguments, "min(x)");
    // On each channel, and in every body.
    const auto wide =
        test::replaced(test::stereo("y = max(x, 0.0) * k;", "const float k = float(sqrt(4.0));"),
                       "module test;", "module test; import cy.math.{max, sqrt};");
    CHECK(test::everywhere(wide, {{1, -1}, {-3, 4}}, 2).outputs ==
          (std::vector<Out>{{2, 0}, {0, 8}}));
}
TEST(Math, noiseOnlyDependsOnItsArguments) {
    const auto text = effect("state int at = 0;", "y = noise(5, at); at += 1;");
    const auto first = play(text, Out(64)), again = play(text, Out(64));
    CHECK(first == again);
    CHECK(play(test::replaced(text, "5", "6"), Out(64)) != first);
    double sum = 0, square = 0, linked = 0, before = 0, least = 1, most = -1;
    constexpr int count = 200000;
    for (int i = 0; i < count; ++i) {
        const auto value = call("noise", {-3, static_cast<double>(i - count / 2)});
        sum += value;
        square += value * value;
        linked += value * before;
        before = value;
        least = std::min(least, value);
        most = std::max(most, value);
    }
    CHECK(least >= -1 && least < -0.9999 && most < 1 && most > 0.9999);
    CHECK(std::abs(sum / count) < 0.01);
    CHECK(std::abs(square / count - 1.0 / 3) < 0.01);
    CHECK(std::abs(linked / count) < 0.01);
    // As in every other version of CyAL.
    CHECK_EQUAL(call("noise", {0, 0}), 0.7666215896606445);
    CHECK_EQUAL(call("noise", {-3, -100000}), 0.4000082015991211);
}
TEST(Math, accuracy) {
    // In doubles from the functions of the C library, which may be wrong by one as well.
    Random random;
    const auto check = [&](std::string_view name, std::uint64_t limit, double x, double expected) {
        const auto found = call(name, {x});
        if (distance(found, expected) > limit)
            std::cerr << std::setprecision(17) << name << '(' << x << ") = " << found << ", not "
                      << expected << '\n';
        CHECK(distance(found, expected) <= limit);
    };
    for (int i = 0; i < 20000; ++i) {
        double x = random(-740, 709);
        check("exp", 2, x, std::exp(x));
        x = std::abs(random.magnitude(-1070, 1023));
        check("log", 2, x, std::log(x));
        check("sqrt", 0, x, std::sqrt(x));
        x = random(0.5, 2);
        check("log", 2, x, std::log(x));
        check("gainToDecibels", 3, x, 20 * std::log10(x));
        for (const double angle :
             {random.magnitude(-20, 3), random.magnitude(3, 40), random.magnitude(17, 1023),
              std::floor(random(1, 1e9)) * 1.5707963267948966}) {
            check("sin", 2, angle, std::sin(angle));
            check("cos", 2, angle, std::cos(angle));
            check("tan", 3, angle, std::tan(angle));
        }
        x = random.magnitude(-20, 20);
        check("atan", 3, x, std::atan(x));
        x = random.magnitude(-20, 5);
        check("tanh", 3, x, std::tanh(x));
        const double base = std::abs(random.magnitude(-300, 300));
        const double power = random(-700, 700) / std::log(base);
        CHECK(distance(call("pow", {base, power}), std::pow(base, power)) <= 2);
        const double decibels = random(-159, 60);
        CHECK(std::abs(call("decibelsToGain", {decibels}) / std::pow(10, decibels / 20) - 1) <
              1e-14);
    }
    // Computed with sixty digits.
    const double gains[][2] = {{-159, 1.1220184543019634e-08},
                               {-120.5, 9.440608762859233e-07},
                               {-96.3, 1.5310874616820307e-05},
                               {-60, 0.001},
                               {-24.1, 0.06237348354824192},
                               {-6, 0.5011872336272722},
                               {6, 1.9952623149688795},
                               {59.9, 988.5530946569387},
                               {300, 1e15},
                               {1000, 1e50}};
    for (const auto& [decibels, gain] : gains)
        CHECK(distance(call("decibelsToGain", {decibels}), gain) <= 1);
    // Whole powers of whole numbers are exact.
    for (int a = -12; a <= 12; ++a)
        for (int n = 0; n <= 14; ++n) {
            double expected = 1;
            for (int i = 0; i < n; ++i)
                expected *= a;
            CHECK_EQUAL(call("pow", {static_cast<double>(a), static_cast<double>(n)}), expected);
        }
}
TEST(Math, limitsOfEachFunction) {
    const auto isNaN = [](double x) { return x != x; };
    for (const auto* name : {"sin", "cos", "tan"})
        for (const double x : {infinite, -infinite, notANumber})
            CHECK(isNaN(call(name, {x})));
    for (const auto* name :
         {"exp", "log", "sqrt", "atan", "tanh", "floor", "abs", "decibelsToGain", "gainToDecibels"})
        CHECK(isNaN(call(name, {notANumber})));
    CHECK_EQUAL(call("log", {0}), -infinite);
    CHECK_EQUAL(call("log", {infinite}), infinite);
    CHECK(isNaN(call("log", {-1})) && isNaN(call("sqrt", {-1})));
    CHECK_EQUAL(call("exp", {infinite}), infinite);
    CHECK_EQUAL(call("exp", {-infinite}), 0.0);
    CHECK_EQUAL(call("atan", {infinite}), 1.5707963267948966);
    CHECK_EQUAL(call("atan", {-infinite}), -1.5707963267948966);
    CHECK_EQUAL(call("tanh", {infinite}), 1.0);
    CHECK_EQUAL(call("tanh", {-infinite}), -1.0);
    CHECK_EQUAL(call("decibelsToGain", {0}), 1.0);
    CHECK_EQUAL(call("decibelsToGain", {-160}), 0.0);
    CHECK_EQUAL(call("decibelsToGain", {-infinite}), 0.0);
    CHECK_EQUAL(call("decibelsToGain", {infinite}), infinite);
    CHECK_EQUAL(call("gainToDecibels", {1}), 0.0);
    CHECK_EQUAL(call("gainToDecibels", {0}), -160.0);
    CHECK_EQUAL(call("gainToDecibels", {1e-9}), -160.0);
    CHECK_EQUAL(call("gainToDecibels", {-1}), -160.0);
    CHECK_EQUAL(call("gainToDecibels", {infinite}), infinite);
    // The second argument when a number is missing, so that a limit always does its work.
    CHECK_EQUAL(call("min", {notANumber, 2}), 2.0);
    CHECK_EQUAL(call("max", {notANumber, 2}), 2.0);
    CHECK_EQUAL(call("clamp", {notANumber, 1, 2}), 1.0);
    // Powers as in C.
    const double cases[][3] = {{0, 0, 1},
                               {notANumber, 0, 1},
                               {1, notANumber, 1},
                               {0, 2, 0},
                               {0, -2, infinite},
                               {-0.0, -3, -infinite},
                               {-8, 3, -512},
                               {-8, 2, 64},
                               {2, infinite, infinite},
                               {0.5, infinite, 0},
                               {2, -infinite, 0},
                               {-1, infinite, 1},
                               {infinite, -1, 0},
                               {-infinite, 3, -infinite},
                               {2, 1024, infinite},
                               {2, -1080, 0},
                               {2, 1e300, infinite},
                               {-2, 1e300, infinite},
                               {0.5, 1e300, 0},
                               {-1, 1e300, 1},
                               {-1, 3, -1}};
    for (const auto& [x, y, expected] : cases) {
        CHECK_EQUAL(call("pow", {x, y}), expected);
        CHECK_EQUAL(std::pow(x, y), expected);
    }
    CHECK(isNaN(call("pow", {-8, 0.5})) && isNaN(call("pow", {notANumber, 1})));
}
#ifdef CYAL_NATIVE
TEST(Math, everyCompilerGivesTheSameBits) {
    // Clang wrote the functions in use; here, the compiler of the tests reads the same text.
    Random random;
    const auto same = [](std::string_view name, const std::vector<double>& x, double here) {
        const auto there = call(name, x);
        CHECK(std::bit_cast<std::uint64_t>(there) == std::bit_cast<std::uint64_t>(here) ||
              (there != there && here != here));
    };
    for (int i = 0; i < 20000; ++i) {
        const double x = i % 3 ? random.magnitude(-1070, 1023) : random(-10, 10);
        const double z = i % 2 ? random.magnitude(-60, 60) : random(-10, 10);
        same("exp", {x}, math::exp(x));
        same("log", {x}, math::log(x));
        same("sqrt", {x}, math::squareRoot(x));
        same("sin", {x}, math::sin(x));
        same("cos", {x}, math::cos(x));
        same("tan", {x}, math::tan(x));
        same("atan", {x}, math::atan(x));
        same("tanh", {x}, math::tanh(x));
        same("pow", {x, z}, math::pow(x, z));
        same("pow", {z, x}, math::pow(z, x));
        same("floor", {x}, runtime::whole(x));
        same("decibelsToGain", {x}, math::decibelsToGain(x));
        same("gainToDecibels", {x}, math::gainToDecibels(x));
        same("clamp", {x, z, 1}, math::clamped(x, z, 1));
        same("noise", {static_cast<double>(i), 7}, math::noise(i, 7));
    }
}
#endif
