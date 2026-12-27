#include "Programs.h"
using namespace cyal;
using Code = DiagnosticCode;
namespace {
// The only error of a program, with its source.
struct Refusal {
    SourceFile source;
    Diagnostic error;
    explicit Refusal(const std::string& text) : source("test.cyal", text) {
        std::size_t errors = 0;
        for (const auto& d : compile(source).diagnostics)
            if (d.severity == Severity::error && ++errors == 1)
                error = d;
        CHECK_EQUAL(errors, 1u);
    }
};
std::string trimWith(std::string_view from, std::string_view to) {
    return test::replaced(test::trimText(), from, to);
}
std::string graph(const std::string& cables, const std::string& nodes = {}) {
    return "module test;\n"
           "processor P { in audio<2> x; out audio<2> y; param float g = 1.0 id(\"g\");"
           " sample { y = x * g; } }\n"
           "processor M { in midi keys; in audio<1> m; out audio<2> y; sample { float v = m; y = "
           "v; } }\n"
           "pub effect E { in audio<2> x; out audio<2> y; param float own = 1.0 id(\"own\");\n"
           "node a = P(); node b = P(); node m = M(); " +
           nodes + "\ngraph { " + cables + " } }\n";
}
} // namespace
TEST(Analyzer, wrongPortIsShownWithItsPlaceAndCause) {
    const Refusal refusal(graph("x -> m.keys;\n"));
    const auto shown = format(refusal.source, refusal.error);
    CHECK_EQUAL(shown.substr(0, shown.find('\n')),
                "test.cyal:6:14: error CY0401: audio<2> input 'x' "
                "cannot feed midi input 'm.keys'");
    CHECK(shown.find("test.cyal:4:28: note: 'x' declared here") != std::string::npos);
}
TEST(Analyzer, connections) {
    REFUSED(graph("x -> m.m;"), Code::channelMismatch, "m.m");
    REFUSED(graph("x -> a.g;"), Code::incompatibleConnection, "a.g");
    REFUSED(graph("a.x -> y;"), Code::wrongDirection, "a.x");
    REFUSED(graph("x -> a.y;"), Code::wrongDirection, "a.y");
    REFUSED(graph("y -> a.x;"), Code::wrongDirection, "y");
    REFUSED(graph("x -> a.x; b.y -> a.x;"), Code::inputAlreadyDriven, "a.x");
    REFUSED(graph("x -> a.z;"), Code::unknownName, "z");
    REFUSED(graph("x -> c.x;"), Code::unknownName, "c");
    REFUSED(graph("x -> a;"), Code::unknownName, "a");
    CHECK(test::valid(graph("x -> a.x; a.y -> b.x; b.y -> y; own -> a.g; own -> b.g;")) != nullptr);
}
TEST(Analyzer, instantaneousCycles) {
    REFUSED(graph("a.y -> b.x; b.y -> a.x;"), Code::instantaneousCycle, "b.y -> a.x");
    REFUSED(graph("a.y -> a.x; a.y -> y;"), Code::instantaneousCycle, "a.y -> a.x");
    // Only the nodes of the loop, in the direction of the signal.
    const Refusal refusal(graph("x -> b.x; b.y -> y; c.y -> a.x; a.y -> c.x;", "node c = P();"));
    CHECK(refusal.error.code == Code::instantaneousCycle);
    CHECK_EQUAL(refusal.source.slice(refusal.error.span), "a.y -> c.x");
    CHECK_EQUAL(refusal.error.notes.size(), 1u);
    CHECK(refusal.error.message.ends_with(": c -> a -> c") ||
          refusal.error.message.ends_with(": a -> c -> a"));
}
TEST(Analyzer, identities) {
    // The same identifier twice: both places and a free identifier.
    const Refusal refusal(trimWith("    publish level.gain",
                                   "    node copy = Level() id(\"main-level\");\n"
                                   "    publish level.gain"));
    CHECK(refusal.error.code == Code::duplicateIdentifier);
    CHECK(refusal.source.position(refusal.error.span.begin) == (Position{18, 28}));
    CHECK_EQUAL(refusal.error.notes.size(), 1u);
    CHECK(refusal.source.position(refusal.error.notes.at(0).span.begin) == (Position{17, 29}));
    CHECK_EQUAL(refusal.error.suggestion, "id(\"copy\")");
    // A name without id counts as an identifier.
    REFUSED(trimWith("id(\"main-level\")", "id(\"result\")"), Code::duplicateIdentifier,
            "\"result\"");
    REFUSED(trimWith("node level = Level() id(\"main-level\")",
                     "node level = Level(); node source = Level()"),
            Code::duplicateName, "source");
    REFUSED(trimWith(" id(\"gain\")", ""), Code::missingIdentifier, "gain");
    REFUSED(trimWith(" id(\"amount\")", ""), Code::missingIdentifier, "amount");
    REFUSED(trimWith("id(\"amount\")", "id(\"a/b\")"), Code::invalidIdentifier, "\"a/b\"");
    REFUSED(trimWith("id(\"amount\")", "id(\"\")"), Code::invalidIdentifier, "\"\"");
}
TEST(Analyzer, suggestedIdentifierIsFree) {
    // Neither the name nor the identifier can be reused, and c-2 is taken too.
    const Refusal refusal(
        "module t; processor P { in audio<1> a id(\"c\"); in audio<1> e id(\"c-2\");"
        " in audio<1> c; sample { } }");
    CHECK_EQUAL(refusal.error.suggestion, "id(\"c-3\")");
}
TEST(Analyzer, precision) {
    REFUSED(test::stereo("double wide = 0.1; y = x * wide;"), Code::precisionLoss, "x * wide");
    CHECK(test::valid(test::stereo("double wide = 0.1; y = float(x * wide);")) != nullptr);
    CHECK(test::valid(test::stereo("double wide = 0.1; wide *= 2.0; y = x;")) != nullptr);
    REFUSED(test::stereo("double wide = 0.1; y = x; y += wide;"), Code::precisionLoss, "wide");
    CHECK(test::valid(test::stereo("y = x * 2;")) != nullptr);
    REFUSED(test::stereo("y = x * 1.0e39;"), Code::unrepresentableNumber, "1.0e39");
    CHECK(test::valid(test::stereo("double wide = 1.0e39; y = x;")) != nullptr);
}
TEST(Analyzer, bodies) {
    REFUSED(test::stereo("y = z;"), Code::unknownName, "z");
    REFUSED(test::stereo("z = x;"), Code::unknownName, "z");
    REFUSED(test::stereo("x = x; y = x;"), Code::invalidTarget, "x");
    REFUSED(test::stereo("g = 1.0; y = x;", "param float g = 1.0 id(\"g\");"), Code::invalidTarget,
            "g");
    REFUSED(test::stereo("y = y * x;"), Code::outputNotWritten, "y");
    REFUSED(test::stereo(""), Code::outputNotWritten, "y");
    REFUSED(test::stereo("audio<3> w = x; y = x;"), Code::channelMismatch, "x");
    REFUSED(test::stereo("audio<3> w = 1.0; y = x * w;"), Code::channelMismatch, "x * w");
    REFUSED(test::stereo("float a = x; y = x;"), Code::channelMismatch, "x");
    REFUSED(test::stereo("float a = 1.0; float a = 2.0; y = x;"), Code::duplicateName, "a");
    REFUSED(test::stereo("y = x; } sample { y = x;"), Code::invalidBody, "sample");
    REFUSED("module t; pub processor P { }", Code::invalidBody, "P");
    REFUSED("module t; pub effect P { in audio<2> x; sample { } }", Code::invalidType, "P");
}
TEST(Analyzer, settings) {
    const auto with = [](const std::string& parameter) {
        return test::stereo("y = x;", parameter);
    };
    REFUSED(with("param float g = 3.0 range(0.0, 2.0) id(\"g\");"), Code::invalidRange, "3.0");
    REFUSED(with("param float g = 1.0 range(2.0, 0.0) id(\"g\");"), Code::invalidRange,
            "range(2.0, 0.0)");
    REFUSED(with("param midi g = 1.0 id(\"g\");"), Code::invalidType, "midi");
    CHECK(test::valid(with("param double g = -1.5 range(-2.0, 0.0) id(\"g\");")) != nullptr);
    // One source per setting.
    REFUSED(graph("own -> a.g;", "publish a.g as h id(\"h\");"), Code::parameterAlreadyDriven,
            "a.g");
    REFUSED(graph("own -> a.g; own -> a.g;"), Code::parameterAlreadyDriven, "a.g");
    REFUSED(graph("", "publish a.g as h id(\"h\"); publish a.g as i id(\"i\");"),
            Code::parameterAlreadyDriven, "i");
    REFUSED(trimWith("publish level.gain", "publish level.volume"), Code::unknownName, "volume");
}
TEST(Analyzer, types) {
    REFUSED(trimWith("= Level()", "= Levels()"), Code::unknownName, "Levels");
    REFUSED(
        "module t; processor A { node b = B(); graph { } } processor B { node a = A(); graph { } }",
        Code::recursiveType, "A");
    REFUSED("module t; processor A { sample { } } processor A { sample { } }", Code::duplicateName,
            "A");
    // The author may declare a processor after its use.
    CHECK(test::valid(
              "module t; processor A { node b = B(); graph { } } processor B { sample { } }") !=
          nullptr);
}
TEST(Analyzer, forgottenCablesAreOnlyWarnings) {
    const auto result = compile(SourceFile("test.cyal", trimWith("source -> level.x;", "")));
    CHECK(result.program != nullptr);
    CHECK_EQUAL(result.diagnostics.size(), 1u);
    CHECK(result.diagnostics.at(0).code == Code::unconnected);
    CHECK_EQUAL(result.diagnostics.at(0).message, "nothing feeds 'level.x'");
}
