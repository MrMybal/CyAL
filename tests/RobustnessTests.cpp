#include "Contents.h"
#ifdef _WIN32
#include "Threads.h"
#endif
#include "syntax/Lexer.h"
#include <random>
using namespace cyal;
namespace {
// Whatever the text: an answer, a cause for each refusal, and every byte kept.
bool survives(const std::string& text) {
    const SourceFile source("damaged.cyal", text);
    const auto result = compile(source);
    CHECK_EQUAL(result.program == nullptr, hasErrors(result.diagnostics));
    for (const auto& d : result.diagnostics) {
        CHECK(d.span.begin <= d.span.end && d.span.end <= text.size());
        CHECK(!format(source, d).empty());
    }
    std::vector<Diagnostic> ignored;
    std::string joined;
    for (const auto& token : syntax::tokenize(source, ignored))
        joined += source.slice(token.span);
    CHECK(joined == text);
    if (!result.program)
        return false;
    CHECK(!toJson(*result.program).empty());
    for (const auto& entry : result.program->entries()) {
        const auto instance = Instance::create(result.program, entry.name);
        const auto& shown = instance->entry();
        for (std::uint32_t i = 0; i < shown.resourceCount; ++i) {
            const std::vector<std::vector<float>> channels(
                std::max(shown.resources[i]->channels, 1u), {0.5f, 0.25f, 1.f, 0.f});
            const auto status =
                instance->give(i, shown.resources[i]->kind == CYAL_MULTISAMPLE
                                      ? Resource::multisample({{channels}}, {Resource::Zone{}})
                                      : Resource::sample({channels}));
            CHECK(status == ResourceStatus::ok || shown.resources[i]->kind > CYAL_MULTISAMPLE);
        }
        const std::vector<std::vector<float>> in(instance->inputChannels(), {1.f, 0.f});
        std::vector<MidiEvent> notes;
        std::vector<ControlChange> changes;
        for (std::uint32_t kind = 0; instance->entry().midiInputs && kind < CYAL_MIDI_KINDS; ++kind)
            notes.push_back(test::midi(kind / 8, kind, 60, 0.5));
        for (std::uint32_t i = 0; i < instance->entry().controlCount; ++i)
            changes.push_back({0, i, 0.5});
        const std::vector<SongPosition> song{{1, CYAL_PLAYING, 0, 0, 4, 120, 0}};
        const auto played = renderEvents(*instance, in, 2, {{}, notes, changes, song}, 1);
        CHECK(played.result.status == ProcessStatus::ok);
    }
    return true;
}
std::string repeat(std::string_view text, std::size_t count) {
    std::string result;
    for (std::size_t i = 0; i < count; ++i)
        result += text;
    return result;
}
// Every new word of the language for notes, controls and the song.
const std::string events =
    "module t;\npub controller C {\n    in midi x;\n    in transport s;\n    out midi y;\n"
    "    control k id(\"a/k\");\n    state double n = 0.0;\n"
    "    event x.noteOn(key, v, c) { y.noteOn(key + n, v, c); x.consume(); }\n"
    "    event x { y.send(x); y.pitchBend(0.5); }\n    event s.jump { n = s.beat; }\n"
    "    event k.changed(v) { k.set(v); k.press(); k.release(); }\n"
    "    sample { if (s.playing) { n += 1.0; y.control(7.0, n / 100.0); } }\n}\n"
    "pub midiEffect M { in midi i; out midi o; graph { i -> o; } }\n";
// And those for the voices and the sounds that the host gives.
const std::string voices =
    "module t;\nimport cy.sample.ZonePlayer;\nvoice V {\n    in note note;\n"
    "    out audio<2> y;\n    resource multisample<2> w id(\"w\");\n"
    "    param double g = 0.5 range(0.0, 1.0) id(\"g\");\n"
    "    derived double level = note.velocity * g;\n    state ZonePlayer p(w);\n"
    "    state int left = 3;\n    event note.on { p.start(note.key, note.velocity, note.turn); }\n"
    "    event note.off { p.release(); note.group(1); note.mute(p.group()); }\n"
    "    sample { y = float(level) * p.next(note.pitch + note.bend);\n"
    "        if (left < 1) { note.end(); } left -= 1; }\n}\n"
    "pub instrument I {\n    in midi x;\n    out audio<2> y;\n"
    "    resource sample<1> s id(\"s\");\n"
    "    node v = V() voices(4) mode(poly) steal(oldest) unison(2) glide(0.1) id(\"v\");\n"
    "    publish v.w as w id(\"w\");\n    graph { x -> v.note; v.y -> y; }\n}\n";
void damage(const std::string& whole) {
    const SourceFile source("whole", whole);
    std::vector<Diagnostic> ignored;
    std::vector<std::string> words;
    for (const auto& token : syntax::tokenize(source, ignored))
        words.emplace_back(source.slice(token.span));
    std::mt19937 random(20261226);
    const auto pick = [&] { return static_cast<std::size_t>(random() % words.size()); };
    int accepted = 0;
    for (int round = 0; round < 4000; ++round) {
        auto damaged = words;
        for (std::uint32_t i = 0, count = 1 + random() % 3; i < count; ++i)
            switch (random() % 3) {
            case 0:
                damaged[pick()].clear();
                break;
            case 1:
                damaged[pick()] += ' ' + words[pick()];
                break;
            default:
                std::swap(damaged[pick()], damaged[pick()]);
            }
        std::string text;
        for (const auto& word : damaged)
            text += word;
        accepted += survives(text);
    }
    CHECK(accepted > 0 && accepted < 4000); // Both answers were really exercised.
}
} // namespace
TEST(Robustness, everyUnfinishedText) {
    for (const auto& text : {test::trimText(), events, voices}) {
        int accepted = 0;
        for (std::size_t length = 0; length <= text.size(); ++length)
            accepted += survives(text.substr(0, length));
        CHECK(accepted >= 2); // Complete, with and without the last line ending.
    }
}
TEST(Robustness, wordsRemovedRepeatedOrSwapped) {
    damage(test::trimText());
    damage(events);
}
TEST(Robustness, voicesAndSoundsToo) {
    damage(voices);
}
TEST(Robustness, randomBytes) {
    std::mt19937 random(7);
    for (int round = 0; round < 2000; ++round) {
        auto text = test::trimText();
        for (std::uint32_t i = 0, count = 1 + random() % 4; i < count; ++i)
            text[random() % text.size()] = static_cast<char>(random() % 256);
        survives(text);
    }
}
TEST(Robustness, extremeSizes) {
    const auto refusedWith = [](const std::string& text, DiagnosticCode code) {
        const auto result = compile(SourceFile("large.cyal", text));
        CHECK(result.program == nullptr);
        CHECK(result.diagnostics.size() <= 1000);
        CHECK(std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                          [&](const Diagnostic& d) { return d.code == code; }));
    };
    using Code = DiagnosticCode;
    refusedWith(test::stereo("y = " + repeat("(", 100000) + "x;"), Code::tooDeep);
    refusedWith(test::stereo("y = " + repeat("-", 100000) + "x;"), Code::tooDeep);
    refusedWith(test::stereo("y = x" + repeat(" + x", 100000) + ";"), Code::tooDeep);
    refusedWith(repeat("@ ", 400000), Code::unknownCharacter);
    refusedWith(std::string(SourceFile::maximumSize + 1, ' '), Code::invalidSource);
    refusedWith("module a; // \xC3(", Code::invalidSource);
    refusedWith(test::stereo("y = x;", repeat("in audio<1> z;\n", 5000)), Code::programTooLarge);
    // Forty levels of two nodes describe a thousand billion of them.
    std::string levels = "module t;\nprocessor P0 { sample { } }\n";
    for (int i = 1; i <= 40; ++i) {
        const auto inner = "P" + std::to_string(i - 1);
        levels += "pub processor P" + std::to_string(i) + " { node a = " + inner +
                  "(); node b = " + inner + "(); graph { } }\n";
    }
    refusedWith(levels, Code::programTooLarge);
    // The same with something that goes through them all. Versions before 0.7 stopped suddenly.
    levels = "module t;\nprocessor P0 { in audio<1> x; out control c; sample { c = x; } }\n";
    for (int i = 1; i <= 40; ++i) {
        const auto inner = "P" + std::to_string(i - 1);
        levels += "pub processor P" + std::to_string(i) +
                  " { in audio<1> x; out control c; node a = " + inner + "(); node b = " + inner +
                  "(); graph { x -> a.x; x -> b.x; b.c -> c; } }\n";
    }
    refusedWith(levels, Code::programTooLarge);
}
TEST(Robustness, deepNestingHasALimit) {
    const auto nested = [](int depth) {
        std::string text = "module t;\n";
        for (int i = depth; i > 0; --i)
            text += "pub processor P" + std::to_string(i) + " { node a = P" +
                    std::to_string(i - 1) + "(); graph { } }\n";
        return compile(SourceFile("nested.cyal", text + "processor P0 { sample { } }\n"));
    };
    CHECK(nested(60).program != nullptr);
    const auto result = nested(2000);
    CHECK(result.program == nullptr);
    CHECK(result.diagnostics.at(0).code == DiagnosticCode::programTooLarge);
}
#ifdef _WIN32
TEST(Robustness, compilingNeedsLittleStack) {
    // The deepest texts that are accepted, and some that are not.
    const auto nested = [](std::string_view open, std::string_view close, std::size_t count) {
        return test::stereo("y = " + repeat(open, count) + "x" + repeat(close, count) + ";");
    };
    std::string branches = "y = x; " + repeat("if (true) { ", 250) + repeat("}", 250);
    std::string chain = "module t;\nprocessor P0 { sample { } }\n";
    for (int i = 1; i < 60; ++i)
        chain += "pub processor P" + std::to_string(i) + " { node a = P" + std::to_string(i - 1) +
                 "(); graph { } }\n";
    // Functions, loops and calls, one inside the other.
    const auto inside = [](std::string_view open, std::size_t count) {
        return repeat(open, count) + repeat("}", count);
    };
    std::string loops = "y = x; ";
    for (int i = 0; i < 250; ++i) {
        const auto name = "i" + std::to_string(i);
        loops += "for (int " + name + " = 0; " + name + " < 1; ++" + name + ") { ";
    }
    const auto called = [](const std::string& functions, const std::string& value) {
        return "module t;\nimport cy.math.sin;\n" + functions +
               "\npub effect E { in audio<2> x; out audio<2> y; sample { y = " + value + "; } }\n";
    };
    const auto line = [&](const std::string& before, const std::string& after, bool backwards) {
        std::string functions;
        for (int i = 0; i < (backwards ? 63 : 2000); ++i) {
            const auto other = backwards ? (i == 62 ? "v" : "f" + std::to_string(i + 1) + "(v)")
                                         : (i == 0 ? "v" : "f" + std::to_string(i - 1) + "(v)");
            functions +=
                "float f" + std::to_string(i) + "(float v) { " + before + other + after + " }\n";
        }
        return functions;
    };
    const auto plain = line("return ", " + 1.0;", false);
    const auto looped =
        line("if (v > 0.0) { for (int i = 0; i < 1; ++i) { v += ", "; } } return v;", false);
    const std::string one = "float f(float v) { return v; }";
    for (const auto& text :
         {test::stereo(loops + repeat("}", 250)), called(plain, "f150(x)"),
          called(looped, "f60(x)"), called(line("return ", ";", true), "f0(x)"),
          called(one, repeat("f(", 120) + "x" + repeat(")", 120)),
          called(one, repeat("f(-", 120) + "x" + repeat(")", 120)),
          called("", repeat("float(sin(", 60) + "x" + repeat("))", 60)),
          called("float f(float v) { " + inside("if (v > 0.0) { ", 240) + " return v; }", "f(x)")})
        test::onSmallStack(256, [&] { CHECK(survives(text)); });
    for (const auto& functions : {plain, looped})
        test::onSmallStack(256, [&] { CHECK(!survives(called(functions, "f1999(x)"))); });
    for (const auto& text :
         {nested("(", ")", 250), nested("-(", ")", 120), nested("float(", ")", 120),
          nested("(1.0 + ", ")", 120), nested("(", "", 100000), nested("float(", ")", 5000),
          test::stereo("y = x" + repeat(" + x", 250) + ";"), test::stereo(branches), chain,
          test::stereo("y = x; if (true) { }" + repeat(" else if (true) { }", 250))})
        test::onSmallStack(256, [&] { survives(text); });
}
#endif
