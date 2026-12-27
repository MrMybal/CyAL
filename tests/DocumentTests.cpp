#include "Programs.h"
#include "TrimExpected.h"
using namespace cyal;
namespace trim = test::trim;
namespace {
std::vector<std::vector<float>> channels(const trim::Stereo& signal) {
    return {{signal[0].begin(), signal[0].end()}, {signal[1].begin(), signal[1].end()}};
}
// What a listener hears: the last valid program, with a gain event found by identifier.
std::vector<std::vector<float>> heard(const Document& document, bool automation = false) {
    const auto instance = Instance::create(document.program(), "Trim");
    CHECK(instance != nullptr);
    if (!instance)
        return {};
    std::vector<ParameterEvent> events;
    if (automation) {
        const auto amount = instance->findParameter("amount");
        CHECK(amount.has_value());
        events.push_back({trim::eventFrame, amount.value_or(0), trim::eventValue});
    }
    return render(*instance, channels(trim::input), trim::frames, events, 3).outputs;
}
const InsertNode second{"Level", "second", "main-level/y", "result", {}, {}};
bool applied(const EditResult& result) {
    if (result.status != EditStatus::applied)
        std::cerr << result.message << '\n';
    return result.status == EditStatus::applied;
}
bool reports(const Document& document, DiagnosticCode code) {
    return std::any_of(
        document.diagnostics().begin(), document.diagnostics().end(),
        [&](const Diagnostic& d) { return d.code == code && d.severity == Severity::error; });
}
} // namespace
TEST(Document, insertFromTheGraph) {
    const auto original = test::trimText();
    Document document("Trim.cyal", original);
    CHECK(heard(document) == channels(trim::initial));
    const auto result = document.edit(document.revision(), "Trim", {second});
    CHECK(applied(result));
    CHECK(result.created == std::vector<std::string>{"second"});
    // Three lines differ, everything else is byte for byte the same.
    auto expected = test::replaced(original, "    node level = Level() id(\"main-level\");\n",
                                   "    node level = Level() id(\"main-level\");\n"
                                   "    node second = Level();\n");
    expected = test::replaced(expected, "        level.y -> result;\n",
                              "        level.y -> second.x;\n"
                              "        second.y -> result;\n");
    CHECK_EQUAL(document.source().text(), expected);
    CHECK(document.isValid());
    CHECK(heard(document) == channels(trim::twice));
    CHECK(heard(document, true) == channels(trim::twiceChanged));
    // Saved then opened again.
    const Document reopened("Trim.cyal", document.source().text());
    CHECK_EQUAL(toJson(*reopened.program()), toJson(*document.program()));
    const auto& instances = reopened.program()->find("Trim")->instances;
    CHECK_EQUAL(instances.size(), 2u);
    CHECK_EQUAL(instances.at(0).path, "demo.level/Trim/main-level");
    CHECK_EQUAL(instances.at(1).path, "demo.level/Trim/second");
    // One gesture, one undo.
    CHECK(document.undo());
    CHECK_EQUAL(document.source().text(), original);
    CHECK_EQUAL(document.revision(), 3u); // Never goes back: 2 stays the revision of the edit.
    CHECK(heard(document) == channels(trim::initial));
    CHECK(!document.undo());
    CHECK(document.redo());
    CHECK_EQUAL(document.source().text(), expected);
    CHECK(!document.redo());
}
TEST(Document, formulaChangedAfterTheGraph) {
    Document document("Trim.cyal", test::trimText());
    CHECK(applied(document.edit(document.revision(), "Trim", {second})));
    CHECK(applied(document.setText(
        document.revision(), test::replaced(document.source().text(), "x * gain", "x - gain"))));
    auto expected = channels(trim::input);
    for (auto& channel : expected)
        for (auto& sample : channel)
            sample = sample - 0.5f - 0.5f;
    CHECK(heard(document) == expected);
}
TEST(Document, renameKeepsPositionAndAutomation) {
    Document document("Trim.cyal", test::trimText());
    CHECK(applied(
        document.edit(document.revision(), "Trim",
                      {second, MoveCard{"main-level", 120, 80}, MoveCard{"second", 300, 80}})));
    CHECK(applied(
        document.edit(document.revision(), "Trim",
                      {RenameNode{"main-level", "input"}, RenameNode{"second", "output"}})));
    const auto& text = document.source().text();
    // The identifier already written stays; the missing one is added.
    CHECK(text.find("node input = Level() id(\"main-level\");") != std::string::npos);
    CHECK(text.find("node output = Level() id(\"second\");") != std::string::npos);
    CHECK(text.find("publish input.gain as amount id(\"amount\");") != std::string::npos);
    CHECK(heard(document, true) == channels(trim::twiceChanged));
    const auto graph = document.graph("Trim");
    CHECK(graph.has_value());
    int found = 0;
    for (const auto& card : graph->cards) {
        if (card.name == "input")
            found += card.position == CardPosition{120, 80};
        if (card.name == "output")
            found += card.position == CardPosition{300, 80};
    }
    CHECK_EQUAL(found, 2);
    // The same rename typed in the text, with its identifier.
    CHECK(applied(document.setText(
        document.revision(),
        test::replaced(test::replaced(test::replaced(text, "node input", "node first"),
                                      "publish input.gain", "publish first.gain"),
                       "source -> input.x;\n        input.y",
                       "source -> first.x;\n        first.y"))));
    CHECK(document.isValid());
    CHECK(document.graph("Trim")->cards.at(2).name == "first");
    CHECK(document.graph("Trim")->cards.at(2).position == (CardPosition{120, 80}));
}
TEST(Document, layoutNeverCompiles) {
    Document document("Trim.cyal", test::trimText());
    const auto program = document.program();
    const auto revision = document.revision();
    CHECK(applied(document.edit(revision, "Trim", {MoveCard{"main-level", 10, 20}})));
    CHECK_EQUAL(document.revision(), revision);
    CHECK_EQUAL(document.source().text(), test::trimText());
    CHECK(document.program() == program);
    CHECK(document.undo());
    CHECK(document.layout().empty());
    CHECK(document.redo());
    CHECK(document.layout().at("demo.level/Trim/main-level") == (CardPosition{10, 20}));
    // Spaces and comments change the text, not the program: what plays is not replaced.
    CHECK(applied(document.setText(
        revision, "// title\n" + test::replaced(test::trimText(), "x * gain", "x*gain"))));
    CHECK(document.revision() > revision);
    CHECK(document.program() == program);
    CHECK(applied(document.setText(document.revision(),
                                   test::replaced(test::trimText(), "x * gain", "gain * x"))));
    CHECK(document.program() != program);
}
TEST(Document, removalAndPositionAreUndoneTogether) {
    Document document("Trim.cyal", test::trimText());
    CHECK(applied(document.edit(document.revision(), "Trim", {MoveCard{"main-level", 10, 20}})));
    CHECK(applied(document.edit(document.revision(), "Trim", {RemoveNode{"main-level"}})));
    CHECK(document.layout().empty());
    // Its cables and the setting it published went with it: the text is still a valid program.
    CHECK(document.isValid());
    CHECK(document.program()->find("Trim")->parameters.empty());
    CHECK(document.graph("Trim")->cables.empty());
    CHECK(document.undo());
    CHECK_EQUAL(document.source().text(), test::trimText());
    CHECK(document.layout().at("demo.level/Trim/main-level") == (CardPosition{10, 20}));
}
TEST(Document, aDiagnosticBelongsToACardOrACable) {
    const auto inside = [](Span part, Span whole) {
        return whole.begin <= part.begin && part.end <= whole.end;
    };
    const auto text =
        test::replaced(test::trimText(), "in  audio<2> x;", "in  audio<2> x; in midi keys;");
    Document document("Trim.cyal", text);
    CHECK(applied(document.edit(1, "Trim", {Connect{"source", "main-level/keys"}})));
    CHECK(applied(
        document.setText(2, test::replaced(document.source().text(), "node level = Level()",
                                           "node other = Missing(); node level = Level()"))));
    int cards = 0, cables = 0;
    const auto graph = document.graph("Trim");
    for (const auto& d : document.diagnostics()) {
        for (const auto& card : graph->cards)
            cards += inside(d.span, card.span) && card.path == "demo.level/Trim/other";
        for (const auto& cable : graph->cables)
            cables += inside(d.span, cable.span) && cable.to == "main-level/keys";
    }
    CHECK_EQUAL(cards, 1);
    CHECK_EQUAL(cables, 1);
}
TEST(Document, identifierCopiedInTheText) {
    const auto original = test::trimText();
    Document document("Trim.cyal", original);
    const auto kept = document.program();
    const std::string line = "    node level = Level() id(\"main-level\");\n";
    const auto copied =
        test::replaced(original, line, line + "    node copy = Level() id(\"main-level\");\n");
    CHECK(applied(document.setText(document.revision(), copied)));
    CHECK(!document.isValid() && document.program() == kept);
    CHECK(reports(document, DiagnosticCode::duplicateIdentifier));
    for (const auto& d : document.diagnostics())
        if (d.code == DiagnosticCode::duplicateIdentifier) {
            CHECK_EQUAL(document.source().position(d.span.begin).line, 18u);
            CHECK_EQUAL(document.source().position(d.notes.at(0).span.begin).line, 17u);
            CHECK_EQUAL(d.suggestion, "id(\"copy\")");
        }
    // The graph does not guess which of the two is meant.
    CHECK(document.edit(document.revision(), "Trim", {RemoveNode{"main-level"}}).status ==
          EditStatus::ambiguous);
    CHECK(applied(document.setText(document.revision(),
                                   test::replaced(copied, "copy = Level() id(\"main-level\")",
                                                  "copy = Level() id(\"copy\")"))));
    CHECK(document.isValid());
    // The same copy from the graph gets its own identifier at once.
    Document other("Trim.cyal", original);
    const auto result = other.edit(other.revision(), "Trim", {CopyNode{"main-level", {}}});
    CHECK(applied(result) && other.isValid());
    CHECK(result.created == std::vector<std::string>{"level2"});
    CHECK(other.source().text().find("node level2 = Level() id(\"level2\");") != std::string::npos);
}
TEST(Document, everyTextErrorKeepsTheLastValidProgram) {
    const auto good = test::trimText();
    Document document("draft.cyal", "module");
    CHECK(document.program() == nullptr && !document.isValid());
    CHECK(applied(document.setText(document.revision(), good)));
    const auto kept = document.program();
    const std::string wrong[] = {
        // An audio output into a MIDI input.
        test::replaced(test::replaced(good, "in  audio<2> x;", "in  audio<2> x; in midi keys;"),
                       "source -> level.x;", "source -> level.keys;"),
        // An instantaneous loop.
        test::replaced(good, "source -> level.x;", "level.y -> level.x;"),
        // An unfinished expression.
        test::replaced(good, "x * gain", "x *"),
        // The file while it is being cut and pasted.
        "",
    };
    const DiagnosticCode codes[] = {DiagnosticCode::incompatibleConnection,
                                    DiagnosticCode::instantaneousCycle, DiagnosticCode::expected,
                                    DiagnosticCode::expected};
    for (std::size_t i = 0; i < std::size(wrong); ++i) {
        CHECK(applied(document.setText(document.revision(), wrong[i])));
        CHECK(reports(document, codes[i]));
        CHECK(!document.isValid());
        CHECK_EQUAL(document.source().text(), wrong[i]); // The draft is not lost.
        CHECK_EQUAL(document.validSource().text(), good);
        CHECK(document.program() == kept);
        CHECK(heard(document) == channels(trim::initial));
    }
    CHECK(applied(
        document.setText(document.revision(), test::replaced(good, "x * gain", "x * gain * 0.5"))));
    CHECK(document.isValid() && document.diagnostics().empty());
    CHECK(heard(document) == channels(trim::twice));
}
TEST(Document, draftBrokenThenRepairedFromTheGraph) {
    const auto text =
        test::replaced(test::trimText(), "in  audio<2> x;", "in  audio<2> x;\n    in  midi keys;");
    Document document("Trim.cyal", text);
    const auto kept = document.program();
    CHECK(applied(
        document.edit(document.revision(), "Trim", {Connect{"source", "main-level/keys"}})));
    CHECK(reports(document, DiagnosticCode::incompatibleConnection));
    CHECK(!document.isValid() && document.program() == kept);
    CHECK(heard(document) == channels(trim::initial));
    // A comment typed in the broken draft survives the repair.
    CHECK(applied(document.setText(document.revision(),
                                   test::replaced(document.source().text(), "source -> level.keys;",
                                                  "source -> level.keys; // to check"))));
    CHECK(document.program() == kept);
    CHECK(applied(
        document.edit(document.revision(), "Trim", {Disconnect{"source", "main-level/keys"}})));
    CHECK(document.isValid());
    CHECK(document.source().text().find("// to check") != std::string::npos);
    // A loop, then its undo.
    CHECK(applied(
        document.edit(document.revision(), "Trim", {Connect{"main-level/y", "main-level/x"}})));
    CHECK(reports(document, DiagnosticCode::instantaneousCycle) && !document.isValid());
    CHECK(document.undo() && document.isValid());
    CHECK(heard(document) == channels(trim::initial));
    // Broken in one processor, the text can still be edited by the graph in another one.
    CHECK(applied(document.setText(document.revision(),
                                   test::replaced(document.source().text(), "x * gain", "x * "))));
    CHECK(applied(document.edit(document.revision(), "Trim", {second})));
    CHECK(!document.isValid());
    CHECK(document.edit(document.revision(), "Level", {MoveCard{"x", 0, 0}}).status ==
          EditStatus::applied);
    CHECK(applied(document.setText(
        document.revision(), test::replaced(document.source().text(), "x * ;", "x * gain;"))));
    CHECK(document.isValid());
    CHECK(heard(document) == channels(trim::twice));
}
TEST(Document, crossedEdits) {
    Document document("Trim.cyal", test::trimText());
    const auto old = document.revision();
    CHECK(applied(document.setText(old, "// typed meanwhile\n" + test::trimText())));
    const auto typed = document.source().text();
    // A text made from an old revision would erase the new one.
    CHECK(document.setText(old, test::trimText()).status == EditStatus::conflict);
    CHECK_EQUAL(document.source().text(), typed);
    // A graph gesture still finds its targets: it is applied to the present text.
    const auto late = document.edit(old, "Trim", {second});
    CHECK(applied(late) && late.rebased);
    CHECK(document.source().text().starts_with("// typed meanwhile\n"));
    CHECK(heard(document) == channels(trim::twice));
    // The cable it was made for is gone, or an unseen one took its place.
    const auto now = document.source().text();
    CHECK(
        document.edit(old, "Trim", {InsertNode{"Level", "third", "main-level/y", "result", {}, {}}})
            .status == EditStatus::conflict);
    CHECK(document.edit(old, "Trim", {Connect{"source", "result"}}).status == EditStatus::conflict);
    CHECK_EQUAL(document.source().text(), now);
    CHECK(document.setText(document.revision() + 1, "").status == EditStatus::conflict);
}
TEST(Document, aGestureIsAllOrNothing) {
    Document document("Trim.cyal", test::trimText());
    const auto revision = document.revision();
    const auto result = document.edit(
        revision, "Trim", {second, MoveCard{"second", 1, 1}, Connect{"second/y", "nowhere"}});
    CHECK(result.status == EditStatus::unknownElement);
    CHECK(result.created.empty());
    CHECK_EQUAL(document.source().text(), test::trimText());
    CHECK(document.layout().empty() && document.revision() == revision && !document.undo());
}
TEST(Document, aNewEditForgetsTheRedo) {
    Document document("Trim.cyal", test::trimText());
    CHECK(applied(document.edit(document.revision(), "Trim", {second})));
    CHECK(document.undo());
    CHECK(applied(document.edit(document.revision(), "Trim", {AddNode{"Level", "other", {}}})));
    CHECK(!document.redo());
    CHECK(document.edit(document.revision(), "Trim", {Connect{"source", "main-level/x"}}).status ==
          EditStatus::unchanged);
    CHECK(document.undo());
    CHECK_EQUAL(document.source().text(), test::trimText());
}
TEST(Document, aRunningInstanceKeepsItsProgram) {
    Document document("Trim.cyal", test::trimText());
    const auto playing = Instance::create(document.program(), "Trim");
    CHECK(applied(document.setText(document.revision(),
                                   test::replaced(test::trimText(), "gain = 0.5", "gain = 1.0"))));
    CHECK(render(*playing, channels(trim::input), trim::frames, {}, 4).outputs ==
          channels(trim::initial));
    CHECK_EQUAL(heard(document).at(0).at(0), 1.f);
}
TEST(Document, layoutFile) {
    const Layout layout{{"demo.level/Trim/main-level", {120.5, -80}},
                        {"demo.level/Trim/source", {0, 1e6}}};
    const auto text = toText(layout);
    CHECK_EQUAL(text, "cyal-layout 1\n"
                      "demo.level/Trim/main-level 120.5 -80\n"
                      "demo.level/Trim/source 0 1e+06\n");
    CHECK(parseLayout(text) == layout);
    CHECK(parseLayout("cyal-layout 1\r\na 1 2\r\n\r\n") == (Layout{{"a", {1, 2}}}));
    CHECK(parseLayout(toText({})) == Layout{});
    for (const auto* damaged :
         {"", "cyal-layout 2\n", "cyal-layout 1\na 1\n", "cyal-layout 1\na 1 nan\n",
          "cyal-layout 1\na 1 2 3\n", "cyal-layout 1\na 1 2\na 3 4\n", "a 1 2\n"})
        CHECK(!parseLayout(damaged).has_value());
    // Positions of absent nodes are kept: the node may only be missing from the draft.
    Document document("Trim.cyal", test::trimText(), layout);
    CHECK(applied(document.setText(document.revision(), "module demo.level;")));
    CHECK(document.layout() == layout);
}
