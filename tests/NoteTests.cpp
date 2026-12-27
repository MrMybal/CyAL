#include "Host.h"
#include "cyal/Player.h"
#include <cmath>
// The voices that an instrument plays: their notes, their expression and their end. Every sound is
// the one of the evaluator, given by each engine with each size of blocks.
using namespace cyal;
using Code = DiagnosticCode;
using test::everywhere;
using test::off;
using test::on;
using Signal = std::vector<float>;
namespace {
// Between two blocks, the notes and what they become, "10 60, 40 72 @7": frame, key, identity.
std::string ends(const Rendering& rendering) {
    std::string text;
    for (const auto& a : rendering.actions)
        if (a.kind == CYAL_NOTE_ENDED)
            text += (text.empty() ? "" : ", ") + std::to_string(a.frame) + ' ' +
                    test::number(a.number) +
                    (a.note == CYAL_NO_NOTE ? "" : " @" + std::to_string(a.note));
    return text;
}
// An instrument E made of one voice, whose outputs it gives as they are.
std::string instrument(const std::string& voice, const std::string& rules = "voices(4)",
                       const std::string& channels = "1", const std::string& more = {}) {
    return "module t;\nvoice V { in note note; out audio<" + channels + "> y; " + voice +
           " }\npub instrument E { in midi keys; out audio<" + channels + "> y; node v = V() " +
           rules + " id(\"v\"); " + more + " graph { keys -> v.note; v.y -> y; } }\n";
}
// Ends as soon as the key is up.
const std::string untilOff = " if (!note.held) { note.end(); }";
// Only something else ends it.
const std::string forEver = " if (note.key > 200.0) { note.end(); }";
MidiEvent with(MidiEvent event, std::uint32_t note, std::uint32_t ramp = 0) {
    event.note = note;
    event.ramp = ramp;
    return event;
}
MidiEvent say(std::uint32_t frame, std::uint32_t kind, double value,
              std::uint32_t note = CYAL_NO_NOTE, double key = 60, std::uint32_t ramp = 0) {
    return with(test::midi(frame, kind, key, value), note, ramp);
}
std::string shown(const Signal& signal) {
    std::string text;
    for (const float x : signal)
        text += (text.empty() ? "" : " ") + test::number(x);
    return text;
}
Signal constant(std::size_t count, float value) {
    return Signal(count, value);
}
// The values from a frame to another one.
Signal cut(const Signal& all, std::size_t from, std::size_t to) {
    return {all.begin() + std::ptrdiff_t(from), all.begin() + std::ptrdiff_t(to)};
}
Rendering play(const std::string& text, std::uint32_t frames, const std::vector<MidiEvent>& notes,
               const std::vector<ParameterEvent>& settings = {}, RenderOptions options = {}) {
    auto result = everywhere(text, {}, frames, {settings, notes}, options);
    if (result.outputs.empty()) // Already told.
        result.outputs.assign(16, Signal(frames));
    return result;
}
} // namespace
TEST(Notes, aVoiceLastsFromItsKeyToItsEnd) {
    const auto text =
        instrument("state float n = 0.0; state float r = 0.0;"
                   " event note.on { n = 0.5; } event note.off(speed) { r = float(speed); }"
                   " sample { n += 1.0; y = n + 100.0 * r; if (n >= 7.5) { note.end(); } }");
    const auto result = play(text, 12, {on(2, 60), off(5, 60, 0.25)});
    CHECK_EQUAL(shown(result.outputs[0]), "0 0 1.5 2.5 3.5 29.5 30.5 31.5 32.5 0 0 0");
    CHECK_EQUAL(ends(result), "8 60");
    // The key may be up before the first frame, and the voice over at its first one.
    const auto short_ = play(text, 12, {on(2, 60), off(2, 60, 0.5)});
    CHECK_EQUAL(short_.outputs[0][2], 51.5f);
    const auto one = play(instrument("sample { y = 1.0; note.end(); }"), 4, {on(1, 60), on(1, 61)});
    CHECK_EQUAL(shown(one.outputs[0]), "0 2 0 0");
    CHECK_EQUAL(ends(one), "1 60, 1 61");
}
TEST(Notes, aChordAddsItsVoices) {
    const auto text = instrument("sample { y = float(note.velocity);" + untilOff + " }");
    const auto result = play(
        text, 10,
        {on(0, 60, 0.5), on(2, 64, 0.25), on(4, 67, 0.125), off(6, 64), off(7, 60), off(8, 67)});
    CHECK_EQUAL(shown(result.outputs[0]), "0.5 0.5 0.75 0.75 0.875 0.875 0.875 0.625 0.125 0");
    CHECK_EQUAL(ends(result), "6 64, 7 60, 8 67");
    // A place serves again, with a new memory.
    const auto again =
        play(instrument("state float n = 0.0; sample { n += 1.0; y = n;" + untilOff + " }",
                        "voices(1) steal(none)"),
             8, {on(0, 60), off(2, 60), on(4, 60), off(7, 60)});
    CHECK_EQUAL(shown(again.outputs[0]), "1 2 3 0 1 2 3 4");
}
TEST(Notes, whatANoteSaysOfItself) {
    // Without any expression.
    const auto text = instrument(
        "sample { y[0] = float(note.key); y[1] = float(note.velocity); y[2] = float(note.pitch);"
        " y[3] = float(note.bend); y[4] = float(note.pressure); y[5] = float(note.volume);"
        " y[6] = float(note.pan); y[7] = float(note.timbre); y[8] = float(note.expression);"
        " y[9] = float(note.vibrato); y[10] = float(note.channel); y[11] = float(note.part);"
        " y[12] = float(note.parts); y[13] = float(note.turn); y[14] = 0.0;"
        " if (note.held) { y[14] = 1.0; }" +
            forEver + " }",
        "voices(4)", "15");
    const auto frame = [](const Rendering& r, std::size_t at) {
        std::string all;
        for (const auto& channel : r.outputs)
            all += (all.empty() ? "" : " ") + test::number(channel[at]);
        return all;
    };
    const auto first = play(text, 2, {test::midi(0, CYAL_NOTE_ON, 60, 0.5, 0, 3)});
    CHECK_EQUAL(frame(first, 0), "60 0.5 60 0 0 1 0.5 0.5 1 0 3 0 1 0 1");
    // Each expression at once, or in some frames.
    const auto said =
        play(text, 12,
             {on(0, 60, 1), say(1, CYAL_NOTE_BEND, 3), say(1, CYAL_NOTE_PRESSURE, 0.25),
              say(1, CYAL_NOTE_VOLUME, 2), say(1, CYAL_NOTE_PAN, 1), say(1, CYAL_NOTE_TIMBRE, 0),
              say(1, CYAL_NOTE_EXPRESSION, 0.75), say(1, CYAL_NOTE_VIBRATO, 1),
              say(4, CYAL_NOTE_BEND, -1, CYAL_NO_NOTE, 60, 4),
              say(4, CYAL_NOTE_VOLUME, 0, CYAL_NO_NOTE, 60, 2)});
    CHECK_EQUAL(frame(said, 1), "60 1 63 3 0.25 2 1 0 0.75 1 1 0 1 0 1");
    CHECK_EQUAL(shown(cut(said.outputs[2], 3, 10)), "63 63 62 61 60 59 59");
    CHECK_EQUAL(shown(cut(said.outputs[5], 3, 8)), "2 2 1 0 0");
    // The channel adds its own, and a later note receives it.
    const auto channel = play(text, 6,
                              {on(0, 60, 1), test::midi(1, CYAL_PITCH_BEND, 0, 0.5),
                               test::midi(2, CYAL_PRESSURE, 0, 0.5), say(3, CYAL_NOTE_BEND, 1),
                               off(5, 60), test::midi(5, CYAL_PITCH_BEND, 0, -1, 0, 2)});
    CHECK_EQUAL(shown(channel.outputs[2]), "60 61 61 62 62 62");
    CHECK_EQUAL(shown(channel.outputs[4]), "0 0 0.5 0.5 0.5 0.5");
    CHECK_EQUAL(shown(channel.outputs[14]), "1 1 1 1 1 0");
    const auto late = play(text, 3, {test::midi(0, CYAL_PITCH_BEND, 0, -1), on(1, 60, 1)});
    CHECK_EQUAL(shown(late.outputs[2]), "0 58 58");
    // What the whole keyboard said, without a channel, holds for one that speaks later.
    const auto keyboard =
        play(text, 4,
             {test::midi(0, CYAL_PITCH_BEND, 0, 1, 0, 0), test::midi(1, CYAL_NOTE_ON, 60, 1, 0, 2),
              test::midi(2, CYAL_PRESSURE, 0, 0.5, 0, 2)});
    CHECK_EQUAL(shown(keyboard.outputs[2]), "0 62 62 62");
    CHECK_EQUAL(shown(keyboard.outputs[4]), "0 0 0.5 0.5");
}
TEST(Notes, twoNotesOnOneKey) {
    // Told apart by their identity, each one with a glide of its own.
    const auto text = instrument("sample { y = 0.0; if (note.velocity > 0.5) { y[0] = "
                                 "float(note.pitch); } else { y[1] = float(note.pitch); }" +
                                     untilOff + " }",
                                 "voices(4)", "2");
    const auto result = play(
        text, 16,
        {with(on(0, 60, 0.25), 7), with(on(1, 60, 0.75), 8), say(2, CYAL_NOTE_BEND, 4, 7, 60, 4),
         say(2, CYAL_NOTE_BEND, -2, 8, 60, 2), with(off(8, 60), 8), with(off(12, 60), 7)});
    CHECK_EQUAL(shown(result.outputs[1]), "60 60 60 61 62 63 64 64 64 64 64 64 64 0 0 0");
    CHECK_EQUAL(shown(result.outputs[0]), "0 60 60 59 58 58 58 58 58 0 0 0 0 0 0 0");
    CHECK_EQUAL(ends(result), "8 60 @8, 12 60 @7");
    // Without an identity, the key that was pressed first is lifted first.
    const auto plain = play(text, 8, {on(0, 60, 0.25), on(1, 60, 0.75), off(3, 60), off(6, 60)});
    CHECK_EQUAL(shown(plain.outputs[1]), "60 60 60 60 0 0 0 0");
    CHECK_EQUAL(shown(plain.outputs[0]), "0 60 60 60 60 60 60 0");
    // Two keyboards, or two channels, are not one key.
    const auto two =
        play(text, 6, {on(0, 60, 0.25, 1), on(0, 60, 0.75, 2), off(2, 60, 0, 2), off(4, 60, 0, 1)});
    CHECK_EQUAL(shown(two.outputs[0]), "60 60 60 0 0 0");
    CHECK_EQUAL(shown(two.outputs[1]), "60 60 60 60 60 0");
    const auto channels = play(
        text, 6,
        {test::midi(0, CYAL_NOTE_ON, 60, 0.25, 0, 1), test::midi(0, CYAL_NOTE_ON, 60, 0.75, 0, 2),
         test::midi(2, CYAL_NOTE_OFF, 60, 0, 0, 2), test::midi(4, CYAL_NOTE_OFF, 60, 0, 0, 1)});
    CHECK_EQUAL(shown(channels.outputs[0]), "60 60 60 0 0 0");
    CHECK_EQUAL(shown(channels.outputs[1]), "60 60 60 60 60 0");
}
TEST(Notes, moreNotesThanVoices) {
    const auto body = "sample { y = float(note.velocity);" + untilOff + " }";
    // The oldest one leaves in 5 ms, on a straight line.
    const std::vector<MidiEvent> three{on(0, 60, 0.5), on(10, 62, 0.25), on(20, 64, 0.125),
                                       off(600, 62),   off(600, 64),     off(600, 60)};
    const auto oldest = play(instrument(body, "voices(2)"), 700, three);
    const auto& y = oldest.outputs[0];
    CHECK_EQUAL(y[19], 0.75f);
    CHECK_EQUAL(y[20], 0.875f);
    CHECK_EQUAL(y[260], 0.375f);
    for (std::size_t i = 21; i < 260; ++i)
        CHECK(y[i] < y[i - 1] && y[i - 1] - y[i] < 0.5f / 239);
    CHECK_EQUAL(ends(oldest), "259 60, 600 62, 600 64");
    // Or the new one is not played, and its end is told at once.
    const auto none = play(instrument(body, "voices(2) steal(none)"), 700, three);
    CHECK_EQUAL(none.outputs[0][300], 0.75f);
    CHECK_EQUAL(ends(none), "20 64, 600 60, 600 62");
    // A key that is up goes first.
    const auto released =
        play(instrument("sample { y = float(note.velocity);" + forEver + " }", "voices(2)"), 700,
             {on(0, 60, 0.5), on(10, 62, 0.25), off(15, 62), on(20, 64, 1)});
    CHECK_EQUAL(ends(released), "259 62");
    // The host may ask for less, never for more.
    RenderOptions options;
    options.voices = 1;
    const auto one =
        play(instrument(body, "voices(2)"), 700, {on(0, 60, 0.5), on(10, 62, 0.25)}, {}, options);
    CHECK_EQUAL(one.outputs[0][690], 0.25f);
    options.voices = 100;
    CHECK(test::same(play(instrument(body, "voices(2)"), 700, three, {}, options), oldest));
    // Many notes at one frame: more than the places kept for those that leave.
    std::vector<MidiEvent> many;
    for (int i = 0; i < 40; ++i)
        many.push_back(on(static_cast<std::uint32_t>(i / 20), 40 + i, 0.5));
    const auto flood = play(instrument(body, "voices(3)"), 400, many);
    CHECK_EQUAL(flood.outputs[0][399], 1.5f);
    CHECK_EQUAL(std::count_if(flood.actions.begin(), flood.actions.end(),
                              [](const auto& a) { return a.kind == CYAL_NOTE_ENDED; }),
                37);
}
TEST(Notes, thePedalHoldsWhatTheKeysLeave) {
    const auto text = instrument("sample { y = float(note.velocity);" + untilOff + " }");
    const auto control = [](std::uint32_t frame, double number, double value) {
        return test::midi(frame, CYAL_CONTROL_CHANGE, number, value);
    };
    const auto result = play(text, 10,
                             {on(0, 60, 0.5), control(1, 64, 1), off(2, 60), on(3, 62, 0.25),
                              control(5, 64, 0), off(7, 62)});
    CHECK_EQUAL(shown(result.outputs[0]), "0.5 0.5 0.5 0.75 0.75 0.75 0.25 0.25 0 0");
    CHECK_EQUAL(ends(result), "5 60, 7 62");
    // Down from its middle. The velocity of the release is the one of the key, not of the pedal,
    // whatever goes up in between.
    for (const std::string rules : {"voices(4)", "voices(1) mode(mono)"}) {
        const auto lifted = play(
            instrument("state float v = 0.0; event note.off(speed) { v = float(speed); } sample { "
                       "y = 1.0 + v; if (!note.held) { note.end(); } }",
                       rules),
            10,
            {on(0, 60), control(1, 64, 0.5), off(2, 60, 0.25), off(3, 60, 0.75), control(4, 123, 0),
             control(6, 64, 0.49)});
        CHECK_EQUAL(shown(lifted.outputs[0]), "1 1 1 1 1 1 1.25 0 0 0");
    }
    // Release of everything, reset of the controllers, and silence.
    const auto released = play(text, 8, {on(0, 60, 0.5), on(0, 62, 0.25), control(3, 123, 0)});
    CHECK_EQUAL(ends(released), "3 60, 3 62");
    const auto reset = play(
        text, 8,
        {on(0, 60, 0.5), control(1, 64, 1), off(2, 60), control(4, 121, 0), on(5, 62), off(6, 62)});
    CHECK_EQUAL(ends(reset), "4 60, 6 62"); // The pedal is up for the next ones too.
    const auto stopped = play(instrument("sample { y = 1.0;" + forEver + " }"), 400,
                              {on(0, 60, 0.5), control(10, 120, 0)});
    CHECK_EQUAL(ends(stopped), "249 60");
    CHECK_EQUAL(stopped.outputs[0][300], 0.f);
    // One note may be stopped alone, without its release.
    const auto stop = play(instrument("sample { y = 1.0;" + forEver + " }"), 400,
                           {with(on(0, 60), 1), with(on(0, 60), 2), say(10, CYAL_NOTE_STOP, 0, 2)});
    CHECK_EQUAL(ends(stop), "249 60 @2");
    CHECK_EQUAL(stop.outputs[0][399], 1.f);
}
TEST(Notes, oneNoteAtATime) {
    const std::string body = "state float n = 0.0; event note.on { n += 1.0; } sample { y[0] = "
                             "float(note.key); y[1] = float(note.pitch); y[2] = n;" +
                             untilOff + " }";
    const std::vector<MidiEvent> notes{on(0, 60), on(300, 64), off(600, 64), off(900, 60)};
    // The last key plays, and the one that is still down comes back.
    const auto mono = play(instrument(body, "voices(1) mode(mono)", "3"), 1000, notes);
    CHECK_EQUAL(mono.outputs[0][299], 60.f);
    CHECK_EQUAL(mono.outputs[0][560], 64.f); // After those that left.
    CHECK_EQUAL(mono.outputs[0][850], 60.f);
    CHECK_EQUAL(mono.outputs[2][850], 1.f); // Struck each time, with a new memory.
    CHECK_EQUAL(ends(mono), "839 64, 900 60");
    // Without a new attack: one voice for all of them, which glides.
    const auto legato =
        play(instrument(body, "voices(1) mode(legato) glide(0.0025)", "3"), 1000, notes);
    CHECK(legato.outputs[2] == [] {
        auto all = constant(1000, 0);
        std::fill_n(all.begin(), 901, 1.f);
        return all;
    }());
    CHECK_EQUAL(legato.outputs[0][300], 64.f);
    CHECK_EQUAL(legato.outputs[1][300], 60.f);
    CHECK_EQUAL(legato.outputs[1][301], 60.f + 4.f / 120.f);
    CHECK_EQUAL(legato.outputs[1][360], 62.f);
    CHECK_EQUAL(legato.outputs[1][420], 64.f);
    CHECK_EQUAL(legato.outputs[1][800], 60.f);
    CHECK_EQUAL(ends(legato), "600 64, 900 60");
    // A new phrase starts from its own pitch, and strikes again.
    const auto phrases = play(instrument(body, "voices(1) mode(legato) glide(0.0025)", "3"), 600,
                              {on(0, 60), off(100, 60), on(200, 72)});
    CHECK_EQUAL(phrases.outputs[1][200], 72.f);
    CHECK_EQUAL(phrases.outputs[2][200], 1.f);
    // A glide leaves from where the last one is, and a note held by the pedal goes on.
    const auto turned = play(instrument(body, "voices(1) mode(legato) glide(0.0025)", "3"), 400,
                             {on(0, 60), test::midi(10, CYAL_CONTROL_CHANGE, 64, 1), off(20, 60),
                              on(100, 72), on(160, 64)});
    CHECK_EQUAL(turned.outputs[1][160], 66.f);
    CHECK_EQUAL(turned.outputs[1][220], 65.f);
    CHECK_EQUAL(turned.outputs[1][280], 64.f);
    CHECK_EQUAL(turned.outputs[2][280], 1.f);
    // More keys than one keeps in mind: the first ones are over, and it is told.
    std::vector<MidiEvent> many;
    for (std::uint32_t i = 0; i < 18; ++i)
        many.push_back(on(i, 40 + i));
    const auto most = play(instrument(body, "voices(1) mode(mono)", "3"), 400, many);
    std::string first;
    for (const auto& a : most.actions)
        if (a.number < 42)
            first += test::number(a.number) + ' ';
    CHECK_EQUAL(first, "40 41 ");
}
TEST(Notes, theSongGoesOnUnderAGlide) {
    // A voice that moves is computed frame by frame: its place in the song is the same.
    const auto text = "module t;\nvoice V { in note note; in transport song; out audio<2> y;"
                      " sample { y[0] = float(song.beat); y[1] = float(note.pitch);" +
                      untilOff +
                      " } }\npub instrument E { in midi keys; in transport song; out audio<2> y;"
                      " node v = V() voices(2) id(\"v\"); graph { keys -> v.note; song -> v.song;"
                      " v.y -> y; } }\n";
    const std::vector<SongPosition> song{{0, CYAL_PLAYING, 0, 0, 4, 120, 0}};
    std::vector<MidiEvent> notes{on(0, 60)};
    const auto still = everywhere(text, {}, 200, {{}, notes, {}, song}, RenderOptions{}, "E");
    notes.push_back(say(20, CYAL_NOTE_BEND, 2, CYAL_NO_NOTE, 60, 100));
    const auto moving = everywhere(text, {}, 200, {{}, notes, {}, song}, RenderOptions{}, "E");
    CHECK(!still.outputs.empty() && !moving.outputs.empty());
    CHECK(still.outputs[0] == moving.outputs[0]);
    CHECK(still.outputs[0][199] > still.outputs[0][100] && still.outputs[0][100] > 0);
    CHECK_EQUAL(moving.outputs[1][199], 62.f);
}
TEST(Notes, glidesAndUnison) {
    const std::string pitch = "sample { y = float(note.pitch);" + forEver + " }";
    // From the last pitch, even with several voices.
    const auto glide =
        play(instrument(pitch, "voices(1) glide(0.0025)"), 400, {on(0, 60), on(100, 72)});
    CHECK_EQUAL(glide.outputs[0][99], 60.f);
    CHECK_EQUAL(glide.outputs[0][399], 72.f);
    const auto poly = play(instrument("sample { y = 0.0; if (note.key > 66.0) { y = "
                                      "float(note.pitch); }" +
                                          forEver + " }",
                                      "voices(4) glide(0.0025)"),
                           400, {on(0, 60), on(100, 72)});
    CHECK_EQUAL(poly.outputs[0][160], 66.f);
    CHECK_EQUAL(poly.outputs[0][220], 72.f);
    // Several voices for one note: they end together.
    const auto unison =
        play(instrument("sample { y[0] = 1.0; y[1] = float(note.part); y[2] = float(note.parts);"
                        " if (!note.held && note.part == 1) { note.end(); } if (!note.held) {"
                        " y[3] = 1.0; } else { y[3] = 0.0; } }",
                        "voices(6) unison(3)", "4"),
             8, {on(1, 60), off(4, 60)});
    CHECK_EQUAL(shown(unison.outputs[0]), "0 3 3 3 3 2 2 2");
    CHECK_EQUAL(unison.outputs[1][2], 3.f); // 0 + 1 + 2
    CHECK_EQUAL(unison.outputs[2][2], 9.f);
    CHECK_EQUAL(ends(unison), "");
    // The bend of the wheel, as a parameter too.
    const auto bend =
        play("module t; voice V { in note note; out audio<1> y; " + pitch +
                 " } pub instrument E { in midi keys; out audio<1> y; param double range = 12.0"
                 " range(0.0, 24.0) id(\"range\"); node v = V() voices(1) bend(range) id(\"v\");"
                 " graph { keys -> v.note; v.y -> y; } }",
             6, {on(0, 60), test::midi(1, CYAL_PITCH_BEND, 0, 1)}, {{3, 0, 24}, {5, 0, 6}});
    CHECK_EQUAL(shown(bend.outputs[0]), "60 72 72 84 84 66");
}
TEST(Notes, theTurnOfAKey) {
    const auto result =
        play(instrument("sample { y = float(note.turn) + 1.0;" + untilOff + " }"), 8,
             {on(0, 60), off(0, 60), on(1, 60), off(1, 60), on(2, 61), off(2, 61), on(3, 60),
              off(3, 60)});
    CHECK_EQUAL(shown(result.outputs[0]), "1 2 1 3 0 0 0 0");
}
TEST(Notes, aModulationOfOneNote) {
    const std::string text =
        instrument("param double cut = 100.0 range(0.0, 1000.0) modulation(on) id(\"cut\");"
                   " derived double twice = cut * 2.0;"
                   " sample { y = 0.0; if (note.velocity > 0.5) { y[0] = float(twice); }"
                   " else { y[1] = float(twice); }" +
                       untilOff + " }",
                   "voices(4)", "2", "publish v.cut as cut id(\"cut\");");
    const auto modulate = [](std::uint32_t frame, double value, std::uint32_t note,
                             std::uint32_t ramp = 0) {
        return ParameterEvent{frame, 0, value, ramp, EventKind::modulation, note};
    };
    const std::vector<MidiEvent> two{with(on(0, 60, 0.75), 7), with(on(0, 60, 0.25), 8)};
    const auto result = play(text, 10, two,
                             {modulate(2, 50, 7),
                              modulate(3, 10, CYAL_NO_NOTE),
                              {4, 0, 200},
                              modulate(5, 0, 7, 2),
                              modulate(8, -1000, 8)});
    CHECK_EQUAL(shown(result.outputs[0]), "200 200 300 320 520 520 470 420 420 420");
    CHECK_EQUAL(shown(result.outputs[1]), "200 200 200 220 420 420 420 420 0 0");
    // The next note of a place has none.
    const auto next =
        play(text, 6, {with(on(0, 60, 0.75), 7), with(off(2, 60), 7), with(on(4, 60, 0.75), 9)},
             {modulate(1, 50, 7)});
    CHECK_EQUAL(shown(next.outputs[0]), "200 300 300 0 200 200");
    // An identity that plays nothing is not an error: the note may be over.
    CHECK_EQUAL(play(text, 3, {}, {modulate(1, 50, 7)}).outputs[0][2], 0.f);
    // A parameter that no voice reads has no modulation of its own.
    const auto program = test::valid(
        "module t; voice V { in note note; out audio<1> y; sample { y = 1.0; note.end(); } }"
        " pub instrument E { in midi keys; out audio<1> y; param double g = 1.0 modulation(on)"
        " id(\"g\"); node v = V() voices(2) id(\"v\"); graph { keys -> v.note;"
        " v.y -> y; } }");
    const auto instance = Instance::create(program, "E");
    CHECK(!(instance->entry().parameters[0]->flags & CYAL_MODULATABLE_PER_NOTE));
    CHECK(!(instance->entry().flags & CYAL_PER_NOTE) &&
          (instance->entry().flags & CYAL_ENDS_NOTES));
}
TEST(Notes, groupsThatSilenceEachOther) {
    // As the open and the closed hats of a drum kit.
    const auto text = instrument("event note.on { if (note.key < 50.0) { note.group(1); } if "
                                 "(note.key == 41.0) { note.mute(1); } } sample { y = 1.0;" +
                                 forEver + " }");
    const auto result = play(text, 600, {on(0, 40), on(0, 60), on(100, 41), on(300, 61)});
    CHECK_EQUAL(ends(result), "339 40");
    CHECK_EQUAL(result.outputs[0][350], 3.f);
}
TEST(Notes, partsOfAVoice) {
    // A graph, whose nodes receive the note as well, with delays, settings and the song.
    const std::string text =
        "module t;\nimport cy.math.floor;\n"
        "processor Tone { in note note; out audio<1> y; param double detune = 0.0 id(\"d\");"
        " derived double step = (note.pitch + detune) / 1000.0; state double p = 0.0;"
        " sample { p += step; p -= floor(p); y = float(p); } }\n"
        "processor Late { in audio<1> x; in audio<1> z; out audio<1> y; state delay<1> d(9.0)"
        " id(\"d\"); sample { y = x + z + 0.5 * d.read(7.5); d.write(x); } }\n"
        "processor Gate { in note note; in audio<1> x; in transport song; out audio<1> y;"
        " state float g = 1.0; event song.start { g = 0.5; } event note.off(v) { g -= 0.25; }"
        " sample { y = x * g * float(note.velocity); if (!note.held) { g -= 0.0625;"
        " if (g <= 0.0) { note.end(); } } } }\n"
        "voice V { in note note; in transport song; out audio<1> y; node a = Tone() id(\"a\");"
        " node b = Tone() id(\"b\"); node late = Late() id(\"late\");"
        " node gate = Gate() id(\"gate\"); publish b.detune as detune id(\"detune\");"
        " graph { note -> a.note; note -> b.note; note -> gate.note; song -> gate.song;"
        " a.y -> late.x; b.y -> late.z; late.y -> gate.x; gate.y -> y; } }\n"
        "processor Mix { in audio<1> x; in audio<1> z; out audio<1> y; param float g = 0.5"
        " smooth(0.001) id(\"g\"); state float last = 0.0; sample { y = (x + z) * g + last *"
        " 0.25; last = x; } }\n"
        "pub instrument E { in midi keys; in transport song; in audio<1> input; out audio<1> y;"
        " node first = Mix() id(\"first\"); node v = V() voices(6) unison(2) id(\"v\");"
        " node mix = Mix() id(\"mix\"); publish v.detune as detune id(\"detune\");"
        " publish mix.g as g id(\"g\"); graph { keys -> v.note; song -> v.song;"
        " input -> first.x; first.y -> mix.x; v.y -> mix.z; mix.y -> y; } }\n";
    const std::vector<MidiEvent> notes{
        on(0, 60, 0.5), on(10, 64, 0.75), say(20, CYAL_NOTE_BEND, 2), on(30, 67, 0.5), off(50, 64),
        off(80, 60),    off(90, 67)};
    const std::vector<ParameterEvent> settings{{5, 0, 7}, {40, 1, 1}, {60, 0, -3, 20}};
    const std::vector<SongPosition> song{{15, CYAL_PLAYING, 0, 0, 4, 120, 0}};
    std::vector<float> input(200);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<float>(i % 13) / 13.f;
    const auto result =
        everywhere(text, {input}, 200, {settings, notes, {}, song}, RenderOptions{}, "E");
    CHECK(!result.outputs.empty() && result.outputs[0][70] != 0.f);
    // Everything is where the description says.
    const auto program = test::valid(text);
    if (!program)
        return;
    const auto& e = *program->find("E");
    CHECK_EQUAL(e.voices.size(), std::size_t{1});
    CHECK_EQUAL(e.voices.at(0).path, "t/E/v");
    CHECK_EQUAL(e.voices.at(0).most, 3u);
    CHECK_EQUAL(e.buffers.size(), std::size_t{1});
    CHECK_EQUAL(e.buffers.at(0).path, "t/E/v/late/d/0");
    CHECK(e.buffers.at(0).copies > 3);
    for (const auto& engine : test::engines(program)) { // A module says it as well.
        const auto instance = engine.instance("E");
        const auto& shown = instance->entry();
        CHECK_EQUAL(shown.voicesCount, 1u);
        const auto& voices = *shown.voices[0];
        CHECK(voices.most == 3 && voices.midiInput == 0 && !voices.reserved);
        CHECK_EQUAL(std::string(voices.name) + ' ' + voices.path, "v t/E/v");
    }
}
TEST(Notes, layersPlayTheSameKey) {
    // Its end is told once, when the last layer is silent.
    const auto text =
        "module t;\nvoice A { in note note; out audio<1> y; sample { y = 1.0;" + untilOff +
        " } }\nvoice B { in note note; out audio<1> y; state float n = 3.0; sample { y = 10.0;"
        " if (!note.held) { n -= 1.0; if (n <= 0.0) { note.end(); } } } }\n"
        "processor Sum { in audio<1> a; in audio<1> b; in audio<1> c; out audio<1> y;"
        " sample { y = a + b + c; } }\n"
        "pub instrument E { in midi keys; in midi other; out audio<1> y; node a = A() voices(4)"
        " id(\"a\"); node b = B() voices(4) id(\"b\"); node c = A() voices(2) id(\"c\");"
        " node sum = Sum() id(\"sum\"); graph { keys -> a.note; keys -> b.note; other -> c.note;"
        " a.y -> sum.a; b.y -> sum.b; c.y -> sum.c; sum.y -> y; } }\n";
    const auto result = play(text, 10,
                             {on(0, 60), test::midi(1, CYAL_NOTE_ON, 60, 1, 0, 1, 1), off(3, 60),
                              test::midi(6, CYAL_NOTE_OFF, 60, 0, 0, 1, 1)});
    CHECK_EQUAL(shown(result.outputs[0]), "11 12 12 12 11 11 1 0 0 0");
    CHECK_EQUAL(ends(result), "5 60, 6 60");
    CHECK_EQUAL(result.actions.at(0).port, 0u);
    CHECK_EQUAL(result.actions.at(1).port, 1u);
}
TEST(Notes, aStateGoesOnWithItsVoices) {
    const auto text = instrument(
        "param float level = 0.5 modulation(on) id(\"level\"); state delay<1> d(12.0) id(\"d\");"
        " state float n = 0.0; sample { n += 0.125; y = d.read(5.0) + n * level *"
        " float(note.pitch); d.write(y * 0.5);" +
            untilOff + " }",
        "voices(3) unison(1) glide(0.001) bend(2.0)", "1",
        "publish v.level as level id(\"level\");");
    const auto program = test::valid(text);
    const std::vector<MidiEvent> first{with(on(0, 60), 1), with(on(3, 64), 2),
                                       say(8, CYAL_NOTE_BEND, 3, 1, 60, 60)},
        later{say(5, CYAL_NOTE_PAN, 1, 2, 64), with(off(20, 60), 1), with(on(30, 71), 3),
              test::midi(35, CYAL_PITCH_BEND, 0, 1), with(off(60, 64), 2)};
    const std::vector<ParameterEvent> one{{10, 0, 0.25, 50, EventKind::modulation, 2}},
        two{{12, 0, 0.75}, {40, 0, 0.5, 4, EventKind::modulation, 3}};
    const auto part = [](Instance& instance, const std::vector<MidiEvent>& notes,
                         const std::vector<ParameterEvent>& settings, std::uint32_t frames) {
        Signal out(frames);
        float* outputs[] = {out.data()};
        std::vector<Action> room(64);
        ActionList actions{room};
        CHECK(instance.process({}, outputs, frames, {settings, notes}, actions).status ==
              ProcessStatus::ok);
        return out;
    };
    Signal expected;
    for (const auto& from : test::engines(program))
        for (const auto& to : test::engines(program)) {
            const auto a = from.instance("E"), b = to.instance("E");
            CHECK(a->prepare({48000, 128, 64}) && b->prepare({48000, 128, 64}));
            (void)part(*a, first, one, 32);
            const auto state = a->saveState();
            CHECK(b->restoreState(state));
            CHECK(test::same(b->saveState(), state));
            const auto rest = part(*a, later, two, 128);
            CHECK_EQUAL(shown(part(*b, later, two, 128)), shown(rest));
            if (expected.empty())
                expected = rest;
            CHECK(rest == expected);
            CHECK(rest[50] != 0.f);
            // Wrong values are refused, and change nothing.
            const auto now = b->saveState();
            const auto refused = [&](std::size_t field, double value, std::size_t place = 0) {
                auto wrong = state;
                wrong.values.at(field).values.at(place) = value;
                const bool accepted = b->restoreState(wrong);
                if (accepted || !test::same(b->saveState(), now))
                    test::fail(__FILE__, __LINE__,
                               "accepted: " + state.values.at(field).path + ' ' +
                                   state.values.at(field).format);
            };
            refused(0, std::nan("")); // The key, then whether it is down and the state.
            refused(0, 0.5, 14);
            refused(0, 7, 15);
            refused(0, CYAL_LEAVING, 15); // Without a frame left.
            for (std::size_t i = 0; i < state.values.size(); ++i)
                if (state.values[i].format.find("glide") != std::string::npos)
                    refused(i, std::nan(""));
        }
}
TEST(Notes, aStateKnowsTheNotesThatLeave) {
    // The last key went up and the one below is heard again, while the last note fades out: the
    // next note is not taken for this one, and every end is told.
    const auto text =
        instrument("sample { y = float(note.key);" + untilOff + " }", "voices(3) mode(mono)");
    for (const auto& engine : test::engines(text)) {
        const auto first = engine.instance("E"), next = engine.instance("E");
        CHECK(first->prepare({48000, 400, 8}) && next->prepare({48000, 400, 8}));
        std::vector<Action> room(8);
        Signal out(400);
        float* outputs[] = {out.data()};
        ActionList actions{room};
        const std::vector<MidiEvent> notes{on(0, 60), on(300, 64), off(310, 64)}, later{on(5, 67)};
        CHECK(first->process({}, outputs, 320, {{}, notes}, actions).status == ProcessStatus::ok);
        CHECK(next->restoreState(first->saveState()));
        std::string ended[2];
        for (int i = 0; i < 2; ++i) {
            CHECK((i ? next : first)->process({}, outputs, 400, {{}, later}, actions).status ==
                  ProcessStatus::ok);
            for (const auto& a : actions.all())
                ended[i] += std::to_string(a.frame) + ' ' + test::number(a.number) + ' ';
        }
        CHECK_EQUAL(ended[0], "229 64 ");
        CHECK_EQUAL(ended[1], ended[0]);
    }
}
TEST(Notes, aFadeStartedAtAnotherRateIsNotLouder) {
    const auto text = instrument("sample { y = 1.0;" + forEver + " }");
    for (const auto& engine : test::engines(text)) {
        const auto fast = engine.instance("E"), slow = engine.instance("E");
        CHECK(fast->prepare({96000, 64, 8}) && slow->prepare({8000, 64, 8}));
        std::vector<Action> room(8);
        Signal out(64);
        float* outputs[] = {out.data()};
        const std::vector<MidiEvent> notes{on(0, 60), test::midi(4, CYAL_NOTE_STOP, 60, 0)};
        ActionList actions{room};
        CHECK(fast->process({}, outputs, 64, {{}, notes}, actions).status == ProcessStatus::ok);
        auto state = fast->saveState();
        CHECK_EQUAL(state.values.at(0).values.at(16), 420.0); // Of 480 frames, 60 are played.
        for (const double left : {420.0, 4294967295.0}) {
            state.values[0].values[16] = left;
            CHECK(slow->restoreState(state));
            CHECK(slow->process({}, outputs, 64, {}, actions).status == ProcessStatus::ok);
            // The whole fade of this rate: 40 frames.
            CHECK_EQUAL(out[0], 1.f);
            CHECK_EQUAL(out[20], 0.5f);
            CHECK_EQUAL(out[40], 0.f);
        }
    }
}
TEST(Notes, theNotesThatSoundAreListed) {
    const auto text = instrument("sample { y = 1.0;" + forEver + " }", "voices(2) bend(2.0)");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 64, 64}));
        CHECK_EQUAL(instance->sounding({}), 0u);
        std::vector<Action> room(16);
        ActionList actions{room};
        float samples[64];
        float* outputs[] = {samples};
        const auto play = [&](std::vector<MidiEvent> notes) {
            CHECK(instance->process({}, outputs, 64, {{}, notes}, actions).status ==
                  ProcessStatus::ok);
        };
        play({with(on(0, 60, 0.25), 5), on(1, 64, 0.5, 9), say(2, CYAL_NOTE_BEND, 1, 5)});
        std::vector<CyalNote> notes(4);
        CHECK_EQUAL(instance->sounding(notes), 2u);
        CHECK(notes[0].note == 5 && notes[0].key == 60 && notes[0].pitch == 61 &&
              notes[0].velocity == 0.25 && notes[0].state == CYAL_HELD && notes[0].channel == 1);
        CHECK(notes[1].note == CYAL_NO_NOTE && notes[1].source == 9 && notes[1].pitch == 64);
        play({with(off(0, 60), 5), on(1, 67)});
        CHECK_EQUAL(instance->sounding(std::span(notes).first(1)), 3u); // More than the room.
        CHECK_EQUAL(instance->sounding(notes), 3u);
        CHECK_EQUAL(notes[0].state, std::uint32_t{CYAL_LEAVING});
        CHECK_EQUAL(notes[2].key, 67.0);
        instance->reset();
        CHECK_EQUAL(instance->sounding(notes), 0u);
    }
}
TEST(Notes, actionsWithoutRoom) {
    // The ones that are kept are the first ones, and the host knows that others are missing.
    const auto text = instrument("sample { y = 1.0;" + untilOff + " }", "voices(8)");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 64, 64}));
        std::vector<Action> room(2);
        ActionList actions{room};
        float samples[64];
        float* outputs[] = {samples};
        std::vector<MidiEvent> notes;
        for (int i = 0; i < 4; ++i)
            notes.push_back(on(0, 60 + i));
        for (int i = 0; i < 4; ++i)
            notes.push_back(off(10u * static_cast<std::uint32_t>(i) + 5, 63 - i));
        const auto result = instance->process({}, outputs, 64, {{}, notes}, actions);
        CHECK(result.status == ProcessStatus::ok && result.lostActions && !result.lostRelease);
        CHECK_EQUAL(actions.count, 2u);
        CHECK(room[0].frame == 5 && room[0].number == 63 && room[1].frame == 15 &&
              room[1].number == 62);
        CHECK_EQUAL(instance->sounding({}), 0u);
    }
}
TEST(Notes, theProgramChangesUnderTheNotes) {
    const auto text = [](const std::string& gain, const std::string& rules = "voices(4)",
                         const std::string& name = "v") {
        return "module t;\nvoice V { in note note; out audio<1> y; state float n = 0.0;"
               " sample { n += 1.0; y = n * " +
               gain + ";" + untilOff +
               " } }\npub instrument E { in midi keys; out audio<1> y; node " + name + " = V() " +
               rules + " id(\"" + name + "\"); graph { keys -> " + name + ".note; " + name +
               ".y -> y; } }\n";
    };
    constexpr std::uint32_t frames = 64;
    std::vector<Action> room(32);
    const auto play = [&](Player& player, const std::vector<MidiEvent>& notes,
                          std::uint32_t mark = Player::noMark) {
        Rendering block;
        block.outputs.assign(1, Signal(frames));
        float* outputs[] = {block.outputs[0].data()};
        ActionList actions{room};
        block.result = player.process({}, outputs, frames, {{}, notes}, actions, mark);
        CHECK(block.result.status == ProcessStatus::ok);
        block.actions.assign(actions.all().begin(), actions.all().end());
        return block;
    };
    const auto create = [&](const std::string& program) {
        auto player = Player::create(test::valid(program), "E", {{48000, frames, 32}, 0}, 1);
        CHECK(player != nullptr);
        return player;
    };
    const std::vector<MidiEvent> chord{with(on(0, 60), 1), with(on(4, 64), 2)};
    // The same program, compiled another way: exactly the same sound.
    for (const auto& engine : test::engines(test::valid(text("1.0")))) {
        const auto player = create(text("1.0")), alone = create(text("1.0"));
        for (auto* p : {player.get(), alone.get()})
            CHECK_EQUAL(play(*p, chord).outputs[0][63], 124.f);
        CHECK(player->publish(engine.executable, 2) == PublishStatus::accepted);
        CHECK(
            test::same(play(*player, {with(off(9, 60), 1)}), play(*alone, {with(off(9, 60), 1)})));
        CHECK_EQUAL(player->sounding({}), 1u);
    }
    // Another sound: the notes go on where they were.
    const auto player = create(text("1.0"));
    (void)play(*player, chord);
    CHECK(player->publish(test::valid(text("2.0")), 2) == PublishStatus::accepted);
    const auto next = play(*player, {with(off(9, 60), 1)});
    CHECK_EQUAL(next.outputs[0][0], 2.f * (65 + 61));
    CHECK_EQUAL(next.outputs[0][10], 2.f * 71);
    CHECK_EQUAL(ends(next), "9 60 @1");
    // With fewer voices, some notes find no place: the host knows it at once.
    std::vector<MidiEvent> many;
    for (std::uint32_t i = 0; i < 4; ++i)
        many.push_back(with(on(i, 70 + i), 10 + i));
    (void)play(*player, many);
    CHECK_EQUAL(player->sounding({}), 5u);
    CHECK(player->publish(test::valid(text("2.0", "voices(1)")), 3, Start::nextMark) ==
          PublishStatus::accepted);
    const auto fewer = play(*player, {with(off(40, 73), 13), with(off(41, 70), 10)}, 20);
    CHECK_EQUAL(player->sounding({}) +
                    static_cast<std::uint32_t>(
                        std::count_if(fewer.actions.begin(), fewer.actions.end(),
                                      [](const auto& a) { return a.kind == CYAL_NOTE_ENDED; })),
                5u);
    CHECK_EQUAL(fewer.actions.at(0).frame, 20u);
    // Another node: none of them goes on, and each end is told once.
    const auto renamed = create(text("1.0"));
    (void)play(*renamed, chord);
    CHECK(renamed->publish(test::valid(text("1.0", "voices(4)", "w")), 2) ==
          PublishStatus::accepted);
    CHECK_EQUAL(ends(play(*renamed, {with(off(9, 60), 1)})), "0 60 @1, 0 64 @2");
    // Another mode: the last note remains, over the one that is still held.
    const auto mono = create(text("1.0"));
    (void)play(*mono, chord);
    CHECK(mono->publish(test::valid(text("1.0", "voices(1) mode(mono)")), 2) ==
          PublishStatus::accepted);
    (void)play(*mono, {});
    std::vector<CyalNote> notes(8);
    CHECK_EQUAL(mono->sounding(notes), 2u);
    CHECK_EQUAL(ends(play(*mono, {with(off(0, 64), 2)})), "");
    for (int i = 0; i < 5; ++i)
        (void)play(*mono, {});
    CHECK_EQUAL(mono->sounding(notes), 1u);
    CHECK_EQUAL(notes[0].key, 60.0);
}
TEST(Notes, whatAVoiceCannotBe) {
    const std::string note = "in note note; out audio<1> y; ", ending = " note.end(); }";
    const auto voice = [&](const std::string& body, const std::string& rules = "voices(2)") {
        return "module t;\nvoice V { " + body +
               " }\npub instrument E { in midi keys; out audio<1> y; node v = V() " + rules +
               " id(\"v\"); graph { keys -> v.note; v.y -> y; } }\n";
    };
    const auto plain = note + "sample { y = 0.0;" + ending;
    CHECK(test::valid(voice(plain)) != nullptr);
    // Its ports.
    REFUSED(voice("in midi note; out audio<1> y; sample { y = 0.0; }"), Code::invalidType, "V");
    REFUSED(voice("in note note; in midi keys; out audio<1> y; sample { y = 0.0;" + ending),
            Code::notSupported, "midi");
    REFUSED(voice("in note note; in note other; out audio<1> y; sample { y = 0.0;" + ending),
            Code::invalidType, "note");
    REFUSED(voice("in note note; out note y; sample { note.end(); }"), Code::invalidType, "note");
    REFUSED("module t;\npub effect E { in note note; in audio<1> x; out audio<1> y; sample { y = "
            "x; } }\n",
            Code::invalidType, "note");
    REFUSED("module t;\npub instrument E { in midi keys; sample { } }\n", Code::invalidType, "E");
    // Its end.
    REFUSED(voice(note + "sample { y = 0.0; }"), Code::invalidBody, "V");
    // What it says of the note.
    REFUSED(voice(note + "sample { y = float(note.loudness);" + ending), Code::unknownName,
            "loudness");
    REFUSED(voice(note + "const double k = note.key; sample { y = 0.0;" + ending), Code::wrongRate,
            "note");
    REFUSED(voice(note + "derived double k = 1.0; event note.up { } sample { y = 0.0;" + ending),
            Code::unknownName, "up");
    REFUSED(voice(note + "sample { y = 0.0; note.mute(1);" + ending), Code::wrongRate, "mute");
    REFUSED(voice(note + "event note.on(a) { } sample { y = 0.0;" + ending), Code::invalidArguments,
            "a");
    // The rules of its copies.
    REFUSED(voice(plain, ""), Code::expected, "V");
    REFUSED(voice(plain, "voices(0)"), Code::outOfRange, "0");
    REFUSED(voice(plain, "voices(257)"), Code::outOfRange, "257");
    REFUSED(voice(plain, "voices(2) voices(3)"), Code::duplicateName, "voices");
    REFUSED(voice(plain, "voices(2) mode(solo)"), Code::invalidArguments, "solo");
    REFUSED(voice(plain, "voices(2) steal(newest)"), Code::invalidArguments, "newest");
    REFUSED(voice(plain, "voices(2) glide(61.0)"), Code::outOfRange, "61.0");
    REFUSED(voice(plain, "voices(2) bend(wheel)"), Code::unknownName, "wheel");
    REFUSED(voice(plain, "voices(2) unison(17)"), Code::outOfRange, "17");
    REFUSED(voice(plain, "voices(2) speed(1.0)"), Code::unknownName, "speed");
    // Where it is.
    REFUSED(
        "module t;\nprocessor P { in audio<1> x; out audio<1> y; sample { y = x; } }\npub effect "
        "E { in audio<1> x; out audio<1> y; node p = P() voices(2) id(\"p\"); graph { x -> "
        "p.x; p.y -> y; } }\n",
        Code::invalidType, "voices");
    REFUSED(
        "module t;\nvoice V { " + plain +
            " }\nvoice W { in note note; out audio<1> y; node v = V() voices(2) id(\"v\"); graph "
            "{ note -> v.note; v.y -> y; } }\n",
        Code::invalidType, "V");
    REFUSED(
        "module t;\nvoice V { " + plain +
            " }\ninstrument I { in midi keys; out audio<1> y; node v = V() voices(2) id(\"v\"); "
            "graph { keys -> v.note; v.y -> y; } }\nvoice W { in note note; out audio<1> y; node "
            "i = I() id(\"i\"); graph { i.y -> y; } }\n",
        Code::invalidType, "I");
    REFUSED("module t;\nvoice V { " + plain +
                " }\npub processor E { in audio<1> x; out audio<1> y; node v = V() voices(2) "
                "id(\"v\"); graph { x -> v.note; v.y -> y; } }\n",
            Code::incompatibleConnection, "v.note");
    // It is not an entry by itself.
    const auto alone = compile(SourceFile("t.cyal", "module t;\npub voice V { " + plain + " }\n"));
    CHECK(alone.program && alone.program->entries().empty());
}
