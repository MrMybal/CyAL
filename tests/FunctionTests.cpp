#include "Engines.h"
#include <cmath>
#include <limits>
// Functions, integers and loops, on every engine.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Out = std::vector<float>;
using Signals = std::vector<Out>;
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinite = std::numeric_limits<float>::infinity();
// before: at the level of the module.
std::string effect(const std::string& before, const std::string& declarations,
                   const std::string& sample) {
    return "module t;\n" + before + "\npub processor E {\n in audio<1> x;\n out audio<1> y;\n" +
           declarations + "\n sample { " + sample + " }\n}\n";
}
Out play(const std::string& text, const Out& x, const BlockEvents& events = {}) {
    return test::everywhere(text, {x}, static_cast<std::uint32_t>(x.size()), events).outputs.at(0);
}
// The values of whole expressions, one for each frame.
Out values(const std::vector<std::string>& expressions, const std::string& before = {},
           const std::string& declarations = {}) {
    std::string body = "int r = 0; ";
    Out x;
    for (std::size_t i = 0; i < expressions.size(); ++i) {
        body += "if (x == " + std::to_string(i) + ".0) { r = " + expressions[i] + "; } ";
        x.push_back(static_cast<float>(i));
    }
    // Both halves of the number, since a float does not hold all of it.
    const auto low = play(effect(before, declarations, body + "y = float(r % 4096);"), x);
    auto result = play(effect(before, declarations, body + "y = float(r / 4096);"), x);
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = static_cast<float>(result[i] * 4096.0 + low[i]);
    return result;
}
} // namespace

TEST(Function, isUnfoldedWhereItIsCalled) {
    const std::string saturate = "pub float bend(float x, float drive) { return x * drive - 1.0; }";
    CHECK(play(effect(saturate, "param float d = 3.0 id(\"d\");", "y = bend(x, d) + bend(1.0, x);"),
               {1, 2, -4}) == (Out{2, 6, -18}));
    // With variables, and through another function, wherever they are in the text.
    CHECK(play(effect("float twice(float v) { return sum(v, v); }"
                      " float sum(float a, float b) { float r = a; r += b; return r; }",
                      "", "y = twice(twice(x));"),
               {1, 3}) == (Out{4, 12}));
    // Called first from the other side of an if, and from a loop.
    CHECK(
        play(effect("float f(float v) { if (v > 0.0) { return v; } else { return g(v); } }"
                    " float g(float v) { float r = 0.0; for (int i = 0; i < 2; ++i) { r += h(v); }"
                    " return r; } float h(float v) { return v - 1.0; }",
                    "", "y = f(x);"),
             {3, -3}) == (Out{3, -8}));
    // The variables of a call are its own.
    CHECK(play(effect("float f(float a) { float t = a + 1.0; a = t * t; return a; }", "",
                      "float a = 5.0; float t = f(a); y = t + a + f(x);"),
               {1}) == Out{45});
}
TEST(Function, everyPathGivesAValue) {
    const std::string sign = "float sign(float v) { if (v > 0.0) { return 1.0; }"
                             " if (v < 0.0) { return -1.0; } else { return 0.0; } }";
    CHECK(play(effect(sign, "", "y = sign(x);"), {5, -2, 0, notANumber}) == (Out{1, -1, 0, 0}));
    CHECK(play(effect("double f(double v) { double r = v; if (v > 1.0) { r = 2.0;"
                      " if (v > 2.0) { return 10.0; } r += 1.0; } return r * 2.0; }",
                      "", "y = float(f(x) + f(x + 1.0));"),
               {0, 1, 1.5f, 3}) == (Out{2, 8, 16, 20}));
    REFUSED(effect("float f(float v) { if (v > 0.0) { return 1.0; } }", "", "y = f(x);"),
            Code::outputNotWritten, "f");
    REFUSED(effect("float f(float v) { return v; v = 1.0; }", "", "y = f(x);"), Code::invalidBody,
            "v");
    REFUSED(effect("float f(float v) { float w = v; }", "", "y = f(x);"), Code::outputNotWritten,
            "f");
    REFUSED(effect("", "", "y = x; return x;"), Code::invalidBody, "return");
}
TEST(Function, typesOfItsArguments) {
    const std::string all = "double mix(float a, double b, int c, bool d) {"
                            " if (d) { return a + b * c; } return 0.0; }";
    CHECK(play(effect(all, "", "y = float(mix(x, 0.5, 3, x > 1.0));"), {1, 2}) == (Out{0, 3.5f}));
    REFUSED(effect(all, "", "y = float(mix(0.1 + 0.5, x, 2.0, true));"), Code::integerMix, "2.0");
    REFUSED(effect(all, "", "y = float(mix(x, 0.5, 3, x));"), Code::invalidType, "x");
    REFUSED(effect(all, "", "y = float(mix(x, 0.5, 3));"), Code::invalidArguments,
            "mix(x, 0.5, 3)");
    REFUSED(effect(all, "", "double w = 0.1; y = float(mix(w, 0.5, 3, true));"),
            Code::precisionLoss, "w");
    REFUSED(effect(all, "", "y = mix(x, 0.5, 3, true);"), Code::precisionLoss,
            "mix(x, 0.5, 3, true)");
    REFUSED(effect("float f(audio<2> v) { return 0.0; }", "", "y = x;"), Code::invalidType,
            "audio<2>");
    // On each channel of a signal, like the other operations.
    const auto wide =
        test::replaced(test::stereo("y = scale(x, 2.0) + scale(1.0, x);"), "module test;",
                       "module test; float scale(float v, float k) { if (v > 9.0)"
                       " { return 9.0; } return v * k; }");
    CHECK(test::everywhere(wide, {{1, 20}, {3, 4}}, 2).outputs == (Signals{{3, 29}, {9, 12}}));
}
TEST(Function, onlySeesItsArguments) {
    REFUSED(
        effect("float f(float v) { return v * g; }", "param float g = 1.0 id(\"g\");", "y = f(x);"),
        Code::unknownName, "g");
    REFUSED(effect("float f(float v) { return v * k; }", "const float k = 1.0;", "y = f(x);"),
            Code::unknownName, "k");
    REFUSED(effect("float f(float v) { return g(v); } float g(float v) { return f(v); }", "",
                   "y = f(x);"),
            Code::recursiveType, "f");
    REFUSED(effect("float f(float v) { return f(v); }", "", "y = x;"), Code::recursiveType, "f");
    REFUSED(effect("float f(float v) { return v; } int f(int v) { return v; }", "", "y = x;"),
            Code::duplicateName, "f");
    REFUSED(effect("float f(float v, float v) { return v; }", "", "y = x;"), Code::duplicateName,
            "v");
    REFUSED(effect("", "", "y = missing(x);"), Code::unknownName, "missing");
    // sampleRate and the constants of the module are the same everywhere.
    CHECK(play(effect("const float half = 0.5; float f(float v) {"
                      " return v * half * float(sampleRate / 48000.0); }",
                      "", "y = f(x);"),
               {4}) == Out{2});
}
TEST(Function, runsInEveryBody) {
    const std::string twice = "double twice(double v) { if (v > 100.0) { return 100.0; }"
                              " return v * 2.0; }";
    const auto text = effect(twice,
                             "param float g = 1.0 id(\"g\"); const double c = twice(3.0);"
                             " derived double d = twice(g); state double last = 0.0;"
                             " event g { last = twice(g + 1.0); }",
                             "y = float(c * 10000.0 + d * 100.0 + last);");
    CHECK(play(text, {0, 0, 0}, {.parameters = {}}) == (Out{60200, 60200, 60200}));
    BlockEvents events;
    const ParameterEvent change[] = {{1, 0, 3}};
    events.parameters = change;
    CHECK(play(text, {0, 0, 0}, events) == (Out{60200, 60608, 60608}));
}
TEST(Function, deepUnfoldingIsRefused) {
    // Each function calls the one before twice: the size doubles each time.
    std::string many = "float f0(float v) { return v + 1.0; }";
    for (int i = 1; i <= 30; ++i)
        many += " float f" + std::to_string(i) + "(float v) { return f" + std::to_string(i - 1) +
                "(v) + f" + std::to_string(i - 1) + "(v); }";
    REFUSED(effect(many, "", "y = f30(x);"), Code::programTooLarge, "E");
    CHECK(play(effect(many, "", "y = f3(x);"), {1}) == Out{16});
    // One inside the other: the stack of the compiler stays small.
    std::string chain = "float g0(float v) { return v + 1.0; }";
    for (int i = 1; i <= 2000; ++i)
        chain += " float g" + std::to_string(i) + "(float v) { return g" + std::to_string(i - 1) +
                 "(v) + 1.0; }";
    REFUSED(effect(chain, "", "y = g2000(x);"), Code::tooDeep, "E");
    CHECK(play(effect(chain, "", "y = g150(x);"), {1}) == Out{152});
}
TEST(Integer, turnsAroundAndDividesTowardsZero) {
    const Out expected{-2147483648.f,
                       2147483647.f,
                       -2147483648.f,
                       1,
                       3,
                       -3,
                       -3,
                       3,
                       0,
                       -2147483648.f,
                       1,
                       -1,
                       1,
                       0,
                       0,
                       7,
                       -7,
                       0};
    const auto found = values(
        {"big + 1", "small - 1", "-small", "big * big", "7 / 2", "-7 / 2", "7 / -2", "-7 / -2",
         "7 / zero", "small / (zero - 1)", "7 % 2", "-7 % 2", "7 % -2", "7 % zero",
         "small % (zero - 1)", "1 + 2 * 3", "7 / (zero - 1)", "zero"},
        "", "state int big = 2147483647; state int small = -2147483648; state int zero = 0;");
    CHECK(found == expected);
    // The compiler knows the same results: these values are lengths and constants.
    CHECK(
        values({"a", "b", "c", "d", "e"},
               "const int big = 2147483647; const int a = big + 1; const int b = -7 / 2;"
               " const int c = -7 % 2; const int d = 7 / (big - big); const int e = big * big;") ==
        (Out{-2147483648.f, -3, -1, 0, 1}));
}
TEST(Integer, conversionsAreWritten) {
    CHECK(values({"int(2.9)", "int(-2.9)", "int(1.0e20)", "int(-1.0e20)", "int(x * nothing)",
                  "int(0.1 * 30.0)"},
                 "",
                 "state float nothing = 0.0;") == (Out{2, -2, 2147483647.f, -2147483648.f, 0, 3}));
    CHECK(play(effect("", "", "y = float(int(x));"),
               {1.9f, -1.9f, infinite, -infinite, notANumber}) ==
          (Out{1, -1, 2147483648.f, -2147483648.f, 0}));
    // A double holds any int.
    CHECK(play(effect("", "state int n = 16777217;", "double d = n; y = float(d - 16777216.0);"),
               {0}) == Out{1});
    REFUSED(effect("", "state int n = 1;", "y = n;"), Code::integerMix, "n");
    REFUSED(effect("", "state int n = 1;", "y = x * n;"), Code::integerMix, "n");
    REFUSED(effect("", "state int n = 1;", "n = x; y = x;"), Code::integerMix, "x");
    REFUSED(effect("", "state int n = 1; state double d = 0.0;", "n = d; y = x;"), Code::integerMix,
            "d");
    REFUSED(effect("", "state int n = 1;", "n += 1.0; y = x;"), Code::integerMix, "1.0");
    REFUSED(effect("", "state int n = 1; state bool b = true;", "n = b; y = x;"), Code::invalidType,
            "b");
    REFUSED(effect("", "", "y = x % 2.0;"), Code::invalidType, "x % 2.0");
}
TEST(Integer, aNumberWithoutAPointTakesTheTypeAround) {
    CHECK(play(test::replaced(effect("", "", "y = x * 2 + 1;"), "E", "E"), {3}) == Out{7});
    CHECK(play(effect("", "const double d = 3; state float f = 2; param float g = 4 id(\"g\");",
                      "y = float(d) + f + g; if (x == 1) { y = 1; }"),
               {0, 1}) == (Out{9, 1}));
    REFUSED(effect("", "", "y = x + 16777217;"), Code::unrepresentableNumber, "16777217");
    REFUSED(effect("", "state int n = 2147483648;", "y = x;"), Code::unrepresentableNumber,
            "2147483648");
    REFUSED(effect("", "state int n = 1.0;", "y = x;"), Code::integerMix, "1.0");
    REFUSED(effect("", "state int n = 1.5;", "y = x;"), Code::integerMix, "1.5");
    CHECK(values({"-2147483648", "2147483647"}) == (Out{-2147483648.f, 2147483647.f}));
}
TEST(Integer, comparisonsAreExact) {
    // Two neighbours that a float does not tell apart.
    CHECK(play(effect("", "state int a = 16777216; state int b = 16777217;",
                      "y = 0; if (a < b) { y += 1; } if (a == b) { y += 2; } if (b <= a)"
                      " { y += 4; } if (a != b) { y += 8; } if (-b < -a) { y += 16; }"),
               {0}) == Out{25});
    // Numbers alone are int as well, as long as none has a point.
    CHECK(play(effect("", "",
                      "y = 0; if (2147483647 == 2147483646) { y += 1; } if (7 % 4 == 3)"
                      " { y += 2; } if (7 / 2 == 3) { y += 4; } if (7.0 / 2 == 3) { y += 8; }"),
               {0}) == Out{6});
}
TEST(Integer, parametersAndState) {
    const auto text = effect("",
                             "param int n = 3 range(-2, 10) id(\"n\");"
                             " param int free = 1 id(\"free\"); state int sum = 0;"
                             " event n { sum += n; }",
                             "sum += 1; y = float(sum * 100 + n + free);");
    BlockEvents events;
    const ParameterEvent changes[] = {{1, 0, 4.6}, {2, 0, 99}, {3, 0, -7}, {3, 1, 2.5}};
    events.parameters = changes;
    CHECK(play(text, {0, 0, 0, 0}, events) == (Out{104, 706, 1811, 1701}));
    const auto program = test::valid(text);
    const auto& p = program->entries()[0].parameters;
    CHECK(p[0].type == NumberType::int32 && p[0].step == 1 && p[1].step == 0);
    CHECK_EQUAL(program->table().entries[0]->parameters[0]->type, std::uint32_t{CYAL_INT});
    CHECK_EQUAL(program->entries()[0].fields.at(0).format, std::string("int32"));
    // The state comes back as it was, even with a large number.
    for (const auto& engine :
         test::engines(effect("", "state int n = 2147483600; state int a[3] = 7;",
                              "n += 40; a[1] += n; y = float(n % 100 + a[1] % 100);"))) {
        const auto one = engine.instance("E"), two = engine.instance("E");
        const float x = 0;
        const float* in = &x;
        float y[2]{};
        float* out[] = {&y[0], &y[1]};
        CHECK(one->prepare({48000, 8, 1}) && two->prepare({48000, 8, 1}));
        CHECK(one->process({&in, 1}, {&out[0], 1}, 1, {}).status == ProcessStatus::ok);
        CHECK(two->restoreState(one->saveState()));
        CHECK(one->process({&in, 1}, {&out[0], 1}, 1, {}).status == ProcessStatus::ok);
        CHECK(two->process({&in, 1}, {&out[1], 1}, 1, {}).status == ProcessStatus::ok);
        CHECK_EQUAL(y[0], y[1]);
        auto wrong = one->saveState();
        wrong.values.at(0).values.at(0) = 0.5;
        CHECK(!two->restoreState(wrong));
    }
    REFUSED(effect("", "param int n = 3 smooth(0.1) id(\"n\");", "y = x;"), Code::invalidType,
            "smooth");
    REFUSED(effect("", "param int n = 3 range(0, 9) step(0.5) id(\"n\");", "y = x;"),
            Code::invalidRange, "step");
}
TEST(Integer, arraysAndPlaces) {
    CHECK(play(effect("",
                      "const int notes[4] = {3, -5, 2147483647, 8}; state int seen[4] = 0;"
                      " state int at = 0;",
                      "seen[at] = notes[at]; y = float(seen[at] / 8 + at); at = (at + 1) % 4;"),
               {0, 0, 0, 0, 0}) == (Out{0, 1, 268435457.f, 4, 0}));
    CHECK(play(effect("", "const float t[3] = {5, 6, 7};", "y = t[2] + float(t.length);"), {0}) ==
          Out{10});
    REFUSED(effect("", "const float t[3] = {5, 6, 7};", "y = t[1 + 2];"), Code::outOfRange,
            "1 + 2");
}
TEST(Loop, runsItsBodyAKnownNumberOfTimes) {
    const auto count = [](const std::string& head) {
        return play(effect("", "",
                           "int n = 0; int last = 0; for (int i = " + head +
                               ") { n += 1; last = i; } y = float(n * 1000 + last);"),
                    {0})
            .at(0);
    };
    CHECK_EQUAL(count("0; i < 5; ++i"), 5004.f);
    CHECK_EQUAL(count("0; i <= 5; i++"), 6005.f);
    CHECK_EQUAL(count("5; i > 0; --i"), 5001.f);
    CHECK_EQUAL(count("5; i >= 0; i--"), 6000.f);
    CHECK_EQUAL(count("0; i < 10; i += 3"), 4009.f);
    CHECK_EQUAL(count("10; i > 0; i -= 4"), 3002.f);
    CHECK_EQUAL(count("3; i < 3; ++i"), 0.f);
    CHECK_EQUAL(count("2147483646; i <= 2147483647; ++i"),
                static_cast<float>(static_cast<std::int32_t>(2000u + 2147483647u)));
    CHECK_EQUAL(count("-2; i < 2 * 3 - 4; i += 1 + 1"), 2000.f);
}
TEST(Loop, keepsWhatItChanges) {
    CHECK(play(effect("", "state float memory[8] = 0.0; state int at = 0;",
                      "memory[at] = x; at = (at + 1) % memory.length; float sum = 0.0;"
                      " for (int i = 0; i < memory.length; ++i) { if (memory[i] > 0.0)"
                      " { sum += memory[i]; } } y = sum;"),
               {1, -2, 3, 4}) == (Out{1, 1, 4, 8}));
    // One inside the other, with a limit that depends on the first one.
    CHECK(play(effect("", "",
                      "int n = 0; for (int i = 0; i < 4; ++i) { for (int k = 0; k <= i; ++k)"
                      " { n += i * k; } } y = float(n);"),
               {0}) == Out{25});
    CHECK(play(effect("float power(float v, int n) { float r = 1.0; for (int i = 0; i < 8; ++i)"
                      " { if (i == n) { return r; } r *= v; } return r; }",
                      "", "y = power(x, 3) + power(2.0, 99);"),
               {2, 3}) == (Out{264, 283}));
    // In every body.
    const ParameterEvent change[] = {{1, 0, 3}};
    BlockEvents moved;
    moved.parameters = change;
    CHECK(play(effect("",
                      "param float g = 2.0 id(\"g\"); state int sum = 0;"
                      " event g { for (int i = 0; i < 3; ++i) { sum += i; } }",
                      "y = float(sum);"),
               {0, 0, 0}, moved) == (Out{0, 3, 3}));
}
TEST(Loop, readsEveryChannel) {
    const auto text =
        test::stereo("float sum = 0.0; for (int c = 0; c < 2; ++c) { sum += x[c]; }"
                     " for (int c = 0; c < 2; ++c) { y[c] = sum * float(c + 1) + x[1 - c]; }");
    CHECK(test::everywhere(text, {{1, 2}, {10, 20}}, 2).outputs == (Signals{{21, 42}, {23, 46}}));
    // Deeper in the body: in an if, or in another loop.
    CHECK(test::everywhere(
              test::stereo("y = x; for (int c = 0; c < 2; ++c) { if (x[0] > 1.0) { y[c] = 5.0; }"
                           " for (int i = 0; i < 3; ++i) { y[c] += float(c); } }"),
              {{1, 2}, {10, 20}}, 2)
              .outputs == (Signals{{1, 5}, {13, 8}}));
    // Written out turn by turn, so not without end.
    const auto turns = [](const char* count) {
        return test::stereo("y = x; for (int i = 0; i < " + std::string(count) +
                            "; ++i) { y[i % 2] += 1.0; }");
    };
    CHECK(test::valid(turns("4096")) != nullptr);
    REFUSED(turns("4097"), Code::programTooLarge, "i");
    REFUSED(test::stereo("y = x; for (int c = 0; c < 3; ++c) { y[c] = 0.0; }"), Code::outOfRange,
            "c");
    REFUSED(test::stereo("for (int c = 0; c < 1; ++c) { y[c] = 0.0; }"), Code::outputNotWritten,
            "y");
}
TEST(Loop, isBounded) {
    const auto with = [](const std::string& head, const std::string& body = "") {
        return effect("", "state int n = 4; state delay line(8);",
                      "y = x; for (int i = " + head + ") { " + body + " }");
    };
    REFUSED(with("0; i < n; ++i"), Code::wrongRate, "n");
    REFUSED(with("0; i < 5; --i"), Code::outOfRange, "i");
    REFUSED(with("0; i < 5; i += 0"), Code::outOfRange, "i");
    REFUSED(with("0; i < 70000; ++i"), Code::outOfRange, "i");
    REFUSED(with("0; i < 5; ++i", "i = 3;"), Code::invalidTarget, "i");
    REFUSED(with("0; i < 5; ++i", "line.write(x);"), Code::invalidTarget, "line.write(x)");
    REFUSED(with("0; i < 5.0; ++i"), Code::integerMix, "5.0");
    REFUSED(with("0; i < 5; ++i", "int x = 0;"), Code::duplicateName, "x");
    REFUSED(with("0; i < 0; ++i", "z = 0;"), Code::unknownName, "z");
    REFUSED(effect("", "", "y = x; while (true) { }"), Code::notSupported, "while");
    REFUSED(effect("", "", "for (int i = 0; i < 0; ++i) { y = x; }"), Code::outputNotWritten, "y");
    REFUSED(effect("", "",
                   "int n = 0; for (int i = 0; i < 60000; ++i) { for (int k = 0; k < 100;"
                   " ++k) { n += k; } } y = float(n);"),
            Code::programTooLarge, "E");
    // One after the other, they only add up.
    const std::string many = "for (int i = 0; i < 60000; ++i) { n += i; } ";
    CHECK(test::valid(effect("", "", "int n = 0; " + many + many + many + "y = float(n);")) !=
          nullptr);
}
TEST(Loop, constantsOfTheModule) {
    const std::string sizes = "const int width = 2; const int length = width * 4;"
                              " const float level = 0.5;";
    const auto text =
        "module t; " + sizes +
        " pub processor E { in audio<width> x; out audio<width> y; const int last ="
        " length - 1; state float past[length] = 0.0; state delay<width> line(length);"
        " sample { audio<width> w = x; for (int c = 0; c < width; ++c) { y[c] = w[c] *"
        " level + past[last]; } past[last] += 1.0; line.write(x); } }";
    CHECK(test::everywhere(text, {{2, 4}, {6, 8}}, 2).outputs == (Signals{{1, 3}, {3, 5}}));
    const auto program = test::valid(text);
    CHECK_EQUAL(program->entries()[0].ports[0].format, std::string("stereo"));
    CHECK_EQUAL(
        test::valid(test::replaced(text, "width = 2", "width = 6"))->entries()[0].ports[0].channels,
        6u);
    REFUSED(test::replaced(text, "width = 2", "width = 65"), Code::invalidChannelCount, "width");
    // The second one of a name does not replace the first one.
    CHECK_EQUAL(compile(SourceFile("test.cyal", test::replaced(text, "const int length",
                                                               "const int width = 65; const int "
                                                               "length")))
                    .diagnostics.size(),
                std::size_t{1});
    REFUSED("module t; const int a = b; const int b = 1; pub processor E { out audio<1> y;"
            " sample { y = float(a); } }",
            Code::wrongRate, "b");
    REFUSED("module t; const double a = sampleRate; pub processor E { out audio<1> y;"
            " sample { y = float(a); } }",
            Code::wrongRate, "sampleRate");
}
TEST(Function, aConstFloatGivesFrames) {
    // The runtime reads these numbers as doubles, whatever the type of the constant.
    const std::string text = "module t; pub effect E { in audio<1> x; out audio<1> y;"
                             " const float seconds = 480; const int frames = 12;"
                             " latency = frames; tail = seconds; state delay line(seconds);"
                             " sample { line.write(x); y = line.read(frames); } }";
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 8, 1}));
        CHECK_EQUAL(instance->latency(), 12u);
        CHECK(instance->tail() == 480u);
    }
}
