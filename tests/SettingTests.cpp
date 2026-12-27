#include "Engines.h"
#include <cmath>
#include <limits>
// What a host knows of the parameters, and how they move, on every engine.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Out = std::vector<float>;
using Signals = std::vector<Out>;
using Events = std::vector<ParameterEvent>;
constexpr auto modulation = EventKind::modulation;
std::string source(const std::string& declarations, const std::string& sample) {
    return "module t;\npub processor E {\n out audio<1> y;\n" + declarations + "\n sample { " +
           sample + " }\n}\n";
}
Out play(const std::string& text, const Events& events, std::uint32_t frames) {
    return test::everywhere(text, {}, frames, {events}).outputs.at(0);
}
const std::string plain =
    source("param double g = 0.0 range(0.0, 4.0) id(\"g\");", "y = float(g);");
} // namespace

TEST(Setting, theAuthorDescribesIt) {
    const auto program = test::valid(source(
        "param double time = 0.25 unit(seconds) smooth(0.5) range(0.0, 2.0) group(\"Écho\") "
        "id(\"t\");"
        " param float cut = 440.0 range(20.0, 2.0e4) scale(logarithmic) unit(hertz) id(\"cut\");"
        " param double count = 2.0 range(1.0, 8.0) step(1.0) unit(\"voix\") modulation(off) "
        "id(\"n\");"
        " param bool on = true id(\"on\");"
        " param choice kind = b choices(a id(\"first\"), b id(\"second\")) id(\"kind\");",
        "y = 0.0;"));
    const auto& p = program->entries()[0].parameters;
    CHECK(p.at(0).unit == CYAL_UNIT_SECONDS && p[0].smoothing == 0.5 && p[0].group == "Écho" &&
          p[0].modulatable && !p[0].logarithmic && p[0].step == 0);
    CHECK(p.at(1).unit == CYAL_UNIT_HERTZ && p[1].logarithmic && p[1].range->maximum == 20000);
    CHECK(p.at(2).unit == CYAL_UNIT_TEXT && p[2].unitText == "voix" && !p[2].modulatable &&
          p[2].step == 1);
    CHECK(p.at(3).type == NumberType::boolean && p[3].initial == 1);
    CHECK(p.at(4).choices.size() == 2 && p[4].choices[1].name == "b" &&
          p[4].choices[1].id == "second" && p[4].initial == 1);
    // The description of a module says the same.
    for (const auto& engine : test::engines(program)) {
        const auto instance = engine.instance("E");
        const auto* const* all = instance->entry().parameters;
        CHECK_EQUAL(std::string(all[0]->group), "Écho");
        CHECK_EQUAL(std::string(all[2]->unitText), "voix");
        CHECK_EQUAL(all[1]->flags,
                    std::uint32_t{CYAL_HAS_RANGE | CYAL_MODULATABLE | CYAL_LOGARITHMIC});
        CHECK(all[3]->type == CYAL_BOOL && all[3]->maximum == 1 && all[3]->step == 1);
        CHECK(all[4]->type == CYAL_CHOICE && all[4]->choiceCount == 2 && all[4]->maximum == 1);
        CHECK_EQUAL(std::string(all[4]->choices[0]->id), "first");
    }
}
TEST(Setting, mistakesInADescription) {
    const auto with = [](const std::string& words) {
        return source("param double g = 1.0 " + words + " id(\"g\");", "y = float(g);");
    };
    REFUSED(with("unit(volts)"), Code::unknownName, "volts");
    REFUSED(with("scale(square)"), Code::invalidArguments, "square");
    REFUSED(with("colour(red)"), Code::unknownName, "colour");
    REFUSED(with("range(0.0, 2.0) scale(logarithmic)"), Code::invalidRange, "scale");
    REFUSED(with("step(0.5)"), Code::invalidRange, "step");
    REFUSED(with("range(0.0, 2.0) step(-1.0)"), Code::invalidArguments, "-1.0");
    REFUSED(with("smooth(-1.0)"), Code::invalidArguments, "-1.0");
    REFUSED(with("group(\"a\") group(\"b\")"), Code::duplicateName, "group");
    REFUSED(with("choices(a id(\"a\"))"), Code::invalidType, "choices");
    const auto choice = [](const std::string& words, const std::string& body = "y = 0.0;") {
        return source("param choice c = " + words + " id(\"c\");", body);
    };
    REFUSED(choice("a"), Code::expected, "c");
    REFUSED(choice("z choices(a id(\"a\"))"), Code::unknownName, "z");
    REFUSED(choice("a choices(a id(\"a\"), b id(\"a\"))"), Code::duplicateIdentifier, "b");
    const std::string two = "a choices(a id(\"a\"), b id(\"b\"))";
    REFUSED(choice(two, "y = 0.0; if (c == c.d) { y = 1.0; }"), Code::unknownName, "d");
    REFUSED(choice(two, "y = c;"), Code::invalidType, "c");
    REFUSED(choice(two, "y = 0.0; if (c == 1.0) { y = 1.0; }"), Code::invalidType, "c == 1.0");
}
TEST(Setting, aRampIsAStraightLine) {
    // It starts at its frame and arrives after its length.
    CHECK(play(plain, {{2, 0, 1, 4}}, 8) == (Out{0, 0, 0, 0.25f, 0.5f, 0.75f, 1, 1}));
    CHECK(play(plain, {{0, 0, 2}, {1, 0, 4, 2}}, 5) == (Out{2, 2, 3, 4, 4}));
    // Another event starts from the value of the moment, or replaces the ramp at once.
    CHECK(play(plain, {{0, 0, 4, 4}, {2, 0, 0, 2}}, 6) == (Out{0, 1, 2, 1, 0, 0}));
    CHECK(play(plain, {{0, 0, 4, 4}, {2, 0, 3}}, 6) == (Out{0, 1, 3, 3, 3, 3}));
    CHECK(play(plain, {{0, 0, 4, 4}, {2, 0, 3}, {2, 0, 1, 2}}, 6) == (Out{0, 1, 3, 2, 1, 1}));
    // Every frame is computed from both ends: a long ramp does not drift.
    constexpr std::uint32_t frames = 30000;
    const auto long_ = play(plain, {{0, 0, 3, frames - 1}}, frames);
    for (std::uint32_t i = 0; i < frames; ++i)
        CHECK(std::abs(long_[i] - 3.0 * i / (frames - 1)) < 1e-6);
    CHECK_EQUAL(long_.back(), 3.f);
}
TEST(Setting, aModulationIsAddedAndNeverSaved) {
    // The sum is limited, not its parts.
    CHECK(play(plain,
               {{0, 0, 1},
                {1, 0, 0.5, 0, modulation},
                {2, 0, 9, 0, modulation},
                {3, 0, -9, 0, modulation},
                {4, 0, 2},
                {5, 0, 0, 0, modulation}},
               6) == (Out{1, 1.5f, 4, 0, 0, 2}));
    // Two ramps at the same time.
    CHECK(play(plain, {{0, 0, 2, 2}, {0, 0, 1, 4, modulation}}, 6) ==
          (Out{0, 1.25f, 2.5f, 2.75f, 3, 3}));
    for (const auto& engine : test::engines(plain)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 64, 8}));
        Out y(64);
        float* out = y.data();
        const Events events{{0, 0, 1.5, 100}, {3, 0, 2, 50, modulation}};
        CHECK(instance->process({}, {&out, 1}, 40, events).status == ProcessStatus::ok);
        CHECK_EQUAL(instance->parameter(0), 1.5); // Where the base goes, for a preset.
        // What is on its way goes on in another instance, but the preset does not know it.
        const auto state = instance->saveState();
        CHECK(state.settings.at(0).setting.base.elapsed == 39 ||
              state.settings.at(0).setting.base.elapsed == 40);
        CHECK_EQUAL(state.settings[0].setting.modulation.to, 2.0);
        instance->reset(); // The ramps end, the settings stay.
        CHECK(instance->process({}, {&out, 1}, 1, {}).status == ProcessStatus::ok);
        CHECK_EQUAL(y[0], 3.5f);
    }
}
TEST(Setting, theSizeOfTheBlocksChangesNothing) {
    // Smoothed or not, with bodies that run while the values move.
    const auto text = source("param double a = 1.0 range(0.0, 4.0) smooth(0.002) id(\"a\");"
                             " param float b = 0.5 range(-1.0, 1.0) id(\"b\");"
                             " param double c = 3.0 range(0.0, 10.0) step(0.5) id(\"c\"); param "
                             "bool d = false id(\"d\");"
                             " state double n = 0.0; event b { n += b; } event c { n -= c * 0.01; }"
                             " derived double k = a * c;",
                             "n = n * 0.999 + k; y = float(n * 0.01 + b); if (d) { y = -y; }");
    const Events events{{0, 0, 2},
                        {10, 1, -1, 777},
                        {40, 0, 4},
                        {41, 2, 9, 1500},
                        {90, 0, 1, 20},
                        {100, 0, 0.5, 3000, modulation},
                        {600, 1, 0.25},
                        {601, 1, 0.5, 100, modulation},
                        {1200, 2, 0},
                        {1200, 3, 1},
                        {2000, 1, -0.25, 1, modulation},
                        {2990, 0, 0, 5000}};
    Rendering expected;
    for (const auto& engine : test::engines(text)) {
        for (const std::uint32_t block : {3000u, 1u, 2u, 7u, 64u, 480u, 1024u, 2999u}) {
            const auto instance = engine.instance("E");
            const auto result = render(*instance, {}, 3000, events, block);
            if (expected.outputs.empty())
                expected = result;
            CHECK(result.result == ProcessResult{} && test::same(result, expected));
        }
    }
}
TEST(Setting, smoothing) {
    const auto text = source("param double g = 1.0 range(0.0, 8.0) smooth(0.001) id(\"g\");"
                             " state double n = 0.0; event g { n += 1.0; }",
                             "y = float(g + n * 100.0);");
    RenderOptions options;
    options.sampleRate = 4000; // Four frames.
    const auto at = [&](const Events& events, std::uint32_t frames) {
        return test::everywhere(text, {}, frames, {events}, options).outputs.at(0);
    };
    CHECK(at({{2, 0, 5}}, 8) == (Out{1, 1, 1, 102, 203, 304, 405, 405}));
    // What arrives before any sound is the starting point.
    CHECK(at({{0, 0, 5}}, 3) == (Out{105, 105, 105}));
    // The host gives its own ramp: nothing is added to it.
    CHECK(at({{1, 0, 3, 2}}, 5) == (Out{1, 1, 102, 203, 203}));
    // A value already there arrives at once, like the same note played again.
    CHECK(at({{0, 0, 2}, {3, 0, 2}}, 5) == (Out{102, 102, 102, 202, 202}));
}
TEST(Setting, bodiesFollowTheValue) {
    const auto text = source("param float g = 0.0 range(0.0, 8.0) id(\"g\"); state float n = 0.0;"
                             " event g { n += 1.0; }",
                             "y = g * 100.0 + n;");
    // Once at each arrival, even at the same value: a note may be played again.
    CHECK(play(text, {{1, 0, 2}, {2, 0, 2}, {4, 0, 0}, {4, 0, 3}}, 5) ==
          (Out{0, 201, 202, 202, 304}));
    // Then at each frame where a ramp changes the value.
    CHECK(play(text, {{1, 0, 4, 4}}, 7) == (Out{0, 0, 101, 202, 303, 404, 404}));
    CHECK(play(text, {{1, 0, 0, 4}}, 7) == Out(7));
    // Every value is new before the first body runs.
    const auto two = source("param double a = 0.0 id(\"a\"); param double b = 0.0 id(\"b\");"
                            " state double seen = 0.0; event a { seen = b; }",
                            "y = float(seen);");
    CHECK(play(two, {{0, 0, 4, 4}, {0, 1, 8, 4}}, 5) == (Out{0, 2, 4, 6, 8}));
}
TEST(Setting, bodiesRunWhenTheValueChangesInTheOrderOfTheProgram) {
    // On a ramp with steps, a body runs once for each step.
    const auto steps = source("param double g = 0.0 range(0.0, 8.0) step(4.0) id(\"g\");"
                              " state float n = 0.0; event g { n += 1.0; }",
                              "y = n;");
    CHECK(play(steps, {{0, 0, 8, 8}}, 10) == (Out{0, 0, 1, 1, 1, 1, 2, 2, 2, 2}));
    // The last ramp to start is the first in the program.
    const auto two = source("param double a = 0.0 id(\"a\"); param double b = 0.0 id(\"b\");"
                            " state double n = 0.0; event a { n = n * 10.0 + 1.0; }"
                            " event b { n = n * 10.0 + 2.0; }",
                            "y = float(n); n = 0.0;");
    CHECK(play(two, {{0, 1, 1, 3}, {1, 0, 1, 2}}, 5) == (Out{0, 2, 12, 12, 0}));
}
TEST(Setting, stepsBoolsAndChoices) {
    const auto steps =
        source("param double g = 1.0 range(1.0, 4.0) step(1.0) id(\"g\");", "y = float(g);");
    CHECK(play(steps, {{0, 0, 2.4}, {1, 0, 2.6}, {2, 0, 99}, {3, 0, 1, 4}}, 8) ==
          (Out{2, 3, 4, 4, 3, 3, 2, 1}));
    // The last step stays below the end of the range, and reaches it in spite of the rounding.
    const auto end = [](const std::string& range) {
        return source("param double g = 0.0 range(0.0, " + range + ") id(\"g\");", "y = float(g);");
    };
    CHECK(play(end("1.0) step(0.4"), {{1, 0, 1}, {2, 0, 0.9}}, 3) == (Out{0, 0.8f, 0.8f}));
    CHECK(play(end("0.3) step(0.1"), {{1, 0, 0.3}, {2, 0, 0.29}}, 3) == (Out{0, 0.3f, 0.3f}));
    const auto choice = source(
        "param choice c = low choices(low id(\"l\"), middle id(\"m\"), high id(\"h\")) id(\"c\");"
        " param bool on = false id(\"on\");",
        "y = 0.0; if (c == c.middle) { y = 1.0; } if (c == c.high) { y = 2.0; }"
        " if (c != c.low) { y += 10.0; } if (on) { y = -y; }");
    CHECK(play(choice, {{1, 0, 1}, {2, 0, 2}, {3, 1, 1}, {4, 0, 7}, {5, 0, -7}, {6, 1, 0}}, 7) ==
          (Out{0, 11, 12, -12, -12, 0, 0}));
}
TEST(Setting, wrongEventsChangeNothing) {
    const auto text = source("param double a = 1.0 range(0.0, 4.0) modulation(off) id(\"a\");"
                             " param double b = 1.0 id(\"b\"); param bool c = false id(\"c\");",
                             "y = float(a + b);");
    constexpr auto none = std::numeric_limits<double>::quiet_NaN();
    ParameterEvent note(0, 1, 1, 0, modulation), kind(0, 1, 1);
    note.note = 60;
    kind.kind = 2;
    using Status = ProcessStatus;
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 8, 4}));
        Out y(8, 7.f);
        float* out = y.data();
        for (const auto& [event, status] :
             {std::pair{ParameterEvent(0, 0, 1, 0, modulation), Status::notModulatable},
              {ParameterEvent(0, 2, 1, 0, modulation), Status::notModulatable},
              {note, Status::unknownNote},
              {kind, Status::unknownPort},
              {ParameterEvent(0, 3, 1), Status::unknownParameter},
              {ParameterEvent(0, 1, none, 5), Status::nonFiniteValue},
              {ParameterEvent(8, 1, 1, 5), Status::eventOutsideBlock}}) {
            const Events both{{0, 1, 3}, event};
            CHECK_EQUAL(static_cast<int>(instance->process({}, {&out, 1}, 8, both).status),
                        static_cast<int>(status));
            CHECK(y == Out(8, 7.f) && instance->parameter(1) == 1);
        }
        // Nor a state in which the first one has a modulation.
        std::vector<CyalSetting> settings(3);
        instance->save(settings, {});
        CHECK(instance->restore(settings, {}));
        for (double CyalGlide::* end : {&CyalGlide::from, &CyalGlide::to}) {
            auto other = settings;
            other[0].modulation.*end = 1;
            CHECK(!instance->restore(other, {}));
            other = settings;
            other[1].modulation.*end = 1;
            CHECK(instance->restore(other, {}));
        }
    }
}
TEST(Setting, aGraphPassesItOn) {
    const std::string inner =
        "module t;\nprocessor P { in audio<1> x; out audio<1> y; param double g"
        " = 1.0 range(0.0, 4.0) unit(gain) group(\"in\") id(\"g\");"
        " state double n = 0.0; event g { n += 1.0; }"
        " sample { y = x + float(g + n * 100.0); } }\n";
    const auto published = inner + "pub processor E { out audio<1> y; node a = P(); publish a.g as"
                                   " level group(\"out\") id(\"level\"); graph { a.y -> y; } }\n";
    CHECK(play(published, {{0, 0, 4, 2}}, 4) == (Out{1, 102.5f, 204, 204}));
    CHECK(play(published, {{0, 0, 2, 2}, {1, 0, 0.5, 0, modulation}}, 4) ==
          (Out{1, 202, 302.5f, 302.5f}));
    const auto program = test::valid(published);
    const auto& level = program->entries()[0].parameters.at(0);
    CHECK(level.group == "out" && level.unit == CYAL_UNIT_GAIN);
    // One setting of the parent for two nodes.
    const auto shared = inner + "pub processor E { out audio<1> y; param double g = 1.0 range(0.0,"
                                " 4.0) id(\"g\"); node a = P(); node b = P(); graph { g -> a.g;"
                                " g -> b.g; a.y -> b.x; b.y -> y; } }\n";
    CHECK(play(shared, {{1, 0, 2, 2}}, 4) == (Out{2, 2, 203, 404}));
    REFUSED(test::replaced(shared, "param double g = 1.0 range(0.0, 4.0) id(\"g\"); node",
                           "param double g = 1.0 range(0.0, 4.0) step(1.0) id(\"g\"); node"),
            Code::incompatibleConnection, "a.g");
}
TEST(Setting, derivedValuesFollowTheSettings) {
    const auto text =
        source("param double g = 1.0 range(0.0, 4.0) id(\"g\"); const double c = 2.0;"
               " derived double square = g * g; derived double w[2] = {square * c, c};",
               "y = float(w[0]);");
    CHECK(play(text, {{1, 0, 3}, {2, 0, 1, 2}}, 5) == (Out{2, 18, 18, 8, 2}));
    std::string fields;
    const auto program = test::valid(text);
    for (const auto& f : program->entries()[0].fields)
        fields += f.path + ' ';
    CHECK_EQUAL(fields, ""); // Computed again, not saved.
    // From one instance to another one, once at rest and in the middle of a ramp.
    for (const auto& engine : test::engines(text)) {
        const auto from = engine.instance("E"), to = engine.instance("E");
        CHECK(from->prepare({48000, 8, 4}) && to->prepare({48000, 8, 4}));
        Out still(1);
        float* first = still.data();
        const Events set{{0, 0, 2}};
        CHECK(from->process({}, {&first, 1}, 1, set).status == ProcessStatus::ok);
        CHECK(to->restoreState(from->saveState()));
        CHECK(to->process({}, {&first, 1}, 1, {}).status == ProcessStatus::ok);
        CHECK_EQUAL(still[0], 8.f);
        const auto a = engine.instance("E"), b = engine.instance("E");
        CHECK(a->prepare({48000, 8, 4}) && b->prepare({48000, 8, 4}));
        Out y(4), z(4);
        float *one = y.data(), *two = z.data();
        const Events events{{0, 0, 3, 6}};
        CHECK(a->process({}, {&one, 1}, 3, events).status == ProcessStatus::ok);
        CHECK(b->restoreState(a->saveState()));
        CHECK(a->process({}, {&one, 1}, 4, {}).status == ProcessStatus::ok);
        CHECK(b->process({}, {&two, 1}, 4, {}).status == ProcessStatus::ok);
        CHECK(y == z && y[3] == 18);
    }
    REFUSED(source("derived double g = 1.0; state double n = 0.0; derived double k = n;",
                   "y = float(k);"),
            Code::wrongRate, "n");
    REFUSED(source("param double g = 1.0 id(\"g\"); const double k = g;", "y = float(k);"),
            Code::wrongRate, "g");
    REFUSED(source("derived double k = 1.0;", "k = 2.0; y = 0.0;"), Code::invalidTarget, "k");
#ifdef CYAL_NATIVE
    // Settings that are impossible for the filter: the last ones stay.
    auto filter = source("param double f = 1000.0 id(\"f\"); derived PreparedBiquad p ="
                         " PreparedBiquad.lowPass(sampleRate, f, 0.7); state BiquadCell cell;",
                         "y = cell.next(p, 1.0);");
    filter.insert(filter.find('\n') + 1, "import cy.dsp.{PreparedBiquad, BiquadCell};\n");
    const auto still = play(filter, {}, 50);
    CHECK(play(filter, {{9, 0, 30000}, {20, 0, -5}}, 50) == still);
    CHECK(play(filter, {{9, 0, 30000}, {20, 0, 5000}}, 50) == play(filter, {{20, 0, 5000}}, 50));
    CHECK(!Instance::create(test::valid(filter), "E")->prepare({1500, 8, 0})); // At the start.
#endif
}
