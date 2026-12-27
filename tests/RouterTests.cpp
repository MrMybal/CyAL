#include "Host.h"
// The host side of the notes: what a key started always ends, and only once.
using namespace cyal;
using test::Desk;
using test::midi;
using test::off;
using test::on;
namespace {
std::string studio(const std::string& transpose = "12.0", const std::string& split = "60.0") {
    auto text = test::studioKeys();
    text = test::replaced(text, "transpose = 12.0", "transpose = " + transpose);
    return test::replaced(text, "split = 60.0", "split = " + split);
}
constexpr NoteRouterOptions three{3};
// A program that passes everything on, and one that adds an octave below.
std::string through(const std::string& body) {
    return "module t;\npub midiEffect M { in midi x; out midi y; param double p = 0.0 id(\"p\"); " +
           body + " }\n";
}
const std::string whole = through("event x { y.send(x); }");
} // namespace
// The test that the plan asks for.
TEST(Router, aReleaseFollowsTheNoteReallyStarted) {
    for (const bool byProgram : {false, true})
        for (const double fade : {0.0, 0.01}) {
            Desk desk(studio(), "StudioKeys", three, fade);
            desk.block({on(5, 48, 0.75)});
            CHECK_EQUAL(desk.out(0), "5 on 60 0.75 1");
            const auto id = desk.router.output(0)[0].note;
            // The rule changes under the finger: a setting, or the text of the program.
            if (byProgram) {
                desk.publish(studio("7.0"));
                desk.block({});
            } else {
                const auto p = desk.player->findParameter("transpose");
                desk.block({}, {{0, p.value_or(99), 7.0}});
            }
            CHECK_EQUAL(desk.out(0), "");
            desk.block({off(9, 48, 0.25)});
            CHECK_EQUAL(desk.out(0), "9 off 60 0.25 1");
            CHECK_EQUAL(desk.router.output(0)[0].note, id);
            desk.block({on(0, 48), off(1, 48)});
            CHECK_EQUAL(desk.out(0), "0 on 55 0.5 1, 1 off 55 0 1");
            CHECK_EQUAL(desk.router.heldNotes(), 0u);
        }
}
TEST(Router, aSplitThatMovesReleasesOnTheRightOutput) {
    Desk desk(studio(), "StudioKeys", three);
    desk.block({on(0, 59), on(1, 60)});
    CHECK_EQUAL(desk.out(0) + " | " + desk.out(1), "0 on 71 0.5 1 | 1 on 60 0.5 1");
    desk.publish(studio("12.0", "10.0"));
    desk.block({off(2, 59), off(3, 60)});
    CHECK_EQUAL(desk.out(0) + " | " + desk.out(1), "2 off 71 0 1 | 3 off 60 0 1");
}
TEST(Router, aKeyboardThatDisappearsOnlyTakesItsNotes) {
    Desk desk(studio(), "StudioKeys", three);
    desk.block({on(0, 48, 0.5, 1), on(1, 48, 0.6, 2), on(2, 50, 0.5, 1),
                midi(3, CYAL_CONTROL_CHANGE, 64, 1, 1), midi(4, CYAL_CONTROL_CHANGE, 64, 1, 2)});
    CHECK_EQUAL(desk.out(0), "0 on 60 0.5 1, 1 off 60 0 1, 1 on 60 0.6 1, 2 on 62 0.5 1, "
                             "3 control 64 1 1, 4 control 64 1 1");
    desk.router.begin();
    desk.router.endSource(1);
    desk.step({});
    CHECK_EQUAL(desk.out(0), "0 off 62 0 1"); // The second keyboard still holds 60 and its pedal.
    desk.block({off(7, 48, 0, 1)});           // Too late: this source holds nothing.
    CHECK_EQUAL(desk.out(0), "");
    desk.block({off(7, 48, 0, 2), midi(8, CYAL_CONTROL_CHANGE, 64, 0, 2)});
    CHECK_EQUAL(desk.out(0), "7 off 60 0 1, 8 control 64 0 1");
    CHECK(desk.router.heldNotes() == 0 && desk.router.heldPedals() == 0);
}
TEST(Router, aPedalStaysDownWhileSomeoneHoldsIt) {
    Desk desk(whole, "M", {});
    const auto pedal = [](std::uint32_t frame, double value, std::uint32_t source) {
        return midi(frame, CYAL_CONTROL_CHANGE, 64, value, source);
    };
    desk.block({pedal(0, 1, 1), pedal(1, 0.75, 1), pedal(2, 1, 2), pedal(3, 0, 1), pedal(4, 0, 1)});
    CHECK_EQUAL(desk.out(0), "0 control 64 1 1, 1 control 64 0.75 1, 2 control 64 1 1");
    desk.router.begin();
    desk.router.endSource(2);
    desk.step({pedal(5, 0, 1)});
    CHECK_EQUAL(desk.out(0), "0 control 64 0 1, 5 control 64 0 1");
}
TEST(Router, everyPedalIsLifted) {
    // Sustain, sostenuto, soft and hold. The portamento (65) and the legato (68) are switches.
    Desk desk(whole, "M", {});
    std::vector<MidiEvent> down;
    for (std::uint32_t number = 64; number < 70; ++number)
        down.push_back(midi(number - 64, CYAL_CONTROL_CHANGE, number, 1, 3));
    desk.block(down);
    CHECK_EQUAL(desk.router.heldPedals(), 4u);
    desk.router.begin();
    desk.router.endSource(3);
    CHECK_EQUAL(desk.out(0),
                "0 control 64 0 1, 0 control 66 0 1, 0 control 67 0 1, 0 control 69 0 1");
}
TEST(Router, sameKeysOverlap) {
    // One keyboard repeats a key without a release: oldest attack first.
    Desk desk(through("event x.noteOn(k, v) { y.noteOn(k, v); y.noteOn(k + 12.0, v); }"), "M", {});
    desk.block({on(0, 40), on(1, 40, 0.25)});
    CHECK_EQUAL(desk.out(0), "0 on 40 0.5 1, 0 on 52 0.5 1, 1 off 40 0 1, 1 on 40 0.25 1, "
                             "1 off 52 0 1, 1 on 52 0.25 1");
    desk.block({off(0, 40), off(1, 40)});
    CHECK_EQUAL(desk.out(0), "1 off 40 0 1, 1 off 52 0 1");
    // Two keys reach the same note: it ends with the last one.
    desk.block({on(0, 40), on(1, 52), off(2, 40), off(3, 52)});
    CHECK_EQUAL(desk.out(0), "0 on 40 0.5 1, 0 on 52 0.5 1, 1 off 52 0 1, 1 on 52 0.5 1, "
                             "1 on 64 0.5 1, 2 off 40 0 1, 3 off 52 0 1, 3 off 64 0 1");
    // Notes with an identity do not depend on their order.
    auto first = on(0, 40), second = on(1, 40), end = off(2, 40);
    first.note = 7;
    second.note = 8;
    end.note = 8;
    desk.block({first, second, end});
    CHECK_EQUAL(desk.router.heldNotes(), 2u);
    end.note = 7;
    desk.block({end});
    CHECK_EQUAL(desk.router.heldNotes(), 0u);
}
TEST(Router, anIdentityFindsItsOwnNote) {
    // The same key twice, and the second attack is released first.
    Desk desk(through("event x.noteOn(k, v) { y.noteOn(k + 10.0 * v, v); }"), "M", {});
    auto first = on(0, 40, 0.1), second = on(1, 40, 0.2), end = off(2, 40);
    first.note = 7;
    second.note = end.note = 8;
    desk.block({first, second, end});
    CHECK_EQUAL(desk.out(0), "0 on 41 0.1 1, 1 on 42 0.2 1, 2 off 42 0 1");
    end.note = 7;
    desk.block({end});
    CHECK_EQUAL(desk.out(0), "2 off 41 0 1");
}
TEST(Router, aKeyboardDoesNotTakeWhatTheProgramStarted) {
    // Also for the source 0, which these notes and pedals do not have.
    Desk desk(through("event p { y.noteOn(70.0, 0.5); y.control(64.0, 1.0); }"
                      " event x { y.send(x); }"),
              "M", {});
    desk.block({on(0, 60)}, {{0, 0, 1.0}});
    desk.router.begin();
    desk.router.endSource(0);
    CHECK_EQUAL(desk.out(0), "0 off 60 0 1");
    CHECK(desk.router.heldNotes() == 1 && desk.router.heldPedals() == 1);
}
TEST(Router, aReleaseComesBeforeWhatFollowsIt) {
    // The program says nothing about the key that is lifted; then a setting plays the same note.
    Desk desk(through("event p { y.noteOn(60.0, 0.25); } event x.noteOn(k, v) { y.noteOn(k, v); }"),
              "M", {});
    desk.block({on(0, 60)});
    desk.block({off(2, 60)}, {{5, 0, 1.0}});
    CHECK_EQUAL(desk.out(0), "2 off 60 0 1, 5 on 60 0.25 1");
}
TEST(Router, everythingPasses) {
    Desk desk(whole, "M", {});
    auto other = midi(3, CYAL_OTHER_MIDI, 0, 0, 4, 0);
    desk.block({on(0, 60), midi(1, CYAL_NOTE_PRESSURE, 60, 0.3), midi(2, CYAL_NOTE_BEND, 60, -2.5),
                midi(2, CYAL_NOTE_PRESSURE, 61, 0.3), other, midi(4, CYAL_PITCH_BEND, 0, 0.123456),
                off(5, 60, 0.7)});
    CHECK_EQUAL(desk.out(0), "0 on 60 0.5 1, 1 note-pressure 60 0.3 1, 2 note-bend 60 -2.5 1, "
                             "3 other 0 0 0, 4 bend 0 0.123456 1, 5 off 60 0.7 1");
    CHECK_EQUAL(desk.router.output(0)[3].source, 4u);
    // An expression reaches the note where the program sent it.
    Desk up(through("event x.noteOn(k, v) { y.noteOn(k + 5.0, v, 9.0); }"
                    " event x { y.send(x); } event x.noteOff { }"),
            "M", {});
    up.block({on(0, 60), midi(1, CYAL_NOTE_BEND, 60, 1.5), off(2, 60)});
    CHECK_EQUAL(up.out(0), "0 on 65 0.5 9, 1 note-bend 65 1.5 9, 2 off 65 0 9");
    // All Notes Off of one keyboard.
    desk.block({on(0, 60, 0.5, 1), on(1, 62, 0.5, 2), midi(2, CYAL_CONTROL_CHANGE, 123, 0, 1)});
    CHECK_EQUAL(desk.out(0), "0 on 60 0.5 1, 1 on 62 0.5 1, 2 control 123 0 1, 2 off 60 0 1");
}
TEST(Router, theProgramMayEndANoteItself) {
    // On the release of another key, by the setting, or while the key goes down.
    Desk desk(
        through("event x.noteOn(k, v) { y.noteOn(k, v); if (v == 1.0) { y.noteOff(k, 0.4); } }"
                " event x.noteOff(k) { y.noteOff(k); y.noteOff(60.0); }"
                " event p { y.noteOff(60.0); }"),
        "M", {});
    desk.block({on(0, 50, 1), off(1, 50)});
    CHECK_EQUAL(desk.out(0),
                "0 on 50 1 1, 0 off 50 0.4 1"); // Already ended when the key is lifted.
    desk.block({on(0, 60), on(1, 62), off(2, 62)});
    CHECK_EQUAL(desk.out(0), "0 on 60 0.5 1, 1 on 62 0.5 1, 2 off 62 0 1"); // 60 has its own key.
    desk.block({}, {{4, 0, 1.0}});
    CHECK_EQUAL(desk.out(0), "4 off 60 0 1");
    desk.block({off(0, 60)});
    CHECK_EQUAL(desk.out(0), "");
    CHECK_EQUAL(desk.router.heldNotes(), 0u);
}
#ifdef CYAL_NATIVE
TEST(Router, notesWithoutAKeyEndWithTheSongOrTheProgram) {
    const auto text = test::studioKeys();
    const auto count = [](const Desk& desk, std::uint32_t kind) {
        const auto all = desk.router.output(0);
        return std::count_if(all.begin(), all.end(), [&](const auto& e) { return e.kind == kind; });
    };
    test::Song song{48000, 6000}; // A beat is 480 frames, a note 120.
    Desk desk(text, "Metronome", {});
    desk.block({on(0, 30)}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "0 on 30 0.5 1, 0 on 88 0.8 1");
    CHECK_EQUAL(desk.router.heldNotes(), 2u);
    song.playing = false;
    desk.block({}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "0 off 88 0 1"); // The key 30 is still down.
    song.playing = true;
    song.beat = 1;
    desk.block({}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "0 on 76 0.8 1");
    // Another program: the song goes on and does not start again.
    desk.publish(test::replaced(text, "sounding = 76.0;", "sounding = 77.0;"));
    desk.block({}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "0 off 76 0 1");
    for (int i = 0; i < 6; ++i)
        desk.block({}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "32 on 77 0.8 1");
    // The same program, compiled again: nothing changes.
    desk.publish(test::replaced(text, "sounding = 76.0;", "sounding = 77.0; "));
    desk.block({off(0, 30)}, {}, {}, song.block(64));
    CHECK_EQUAL(desk.out(0), "0 off 30 0 1");
    CHECK(count(desk, CYAL_NOTE_ON) == 0 && desk.router.heldNotes() == 1);
}
#endif
TEST(Router, aFullOutputNeverLeavesANoteOn) {
    Desk desk(whole, "M", {1, 4, 1, 6});
    std::vector<MidiEvent> many;
    for (std::uint32_t i = 0; i < 6; ++i)
        many.push_back(on(i, 40 + i));
    desk.block(many);
    CHECK_EQUAL(desk.router.output(0).size(), 4u); // Four notes at once.
    CHECK_EQUAL(desk.router.lostAttacks(), 2u);
    many.clear();
    for (std::uint32_t i = 0; i < 30; ++i)
        many.push_back(midi(i, CYAL_PRESSURE, 0, i / 30.0));
    for (std::uint32_t i = 0; i < 6; ++i)
        many.push_back(off(30 + i, 40 + i));
    desk.block(many);
    // The pressure takes the room left; the four releases still fit.
    CHECK_EQUAL(desk.router.output(0).size(), 11u);
    CHECK_EQUAL(desk.router.lostEvents(), 23u);
    CHECK_EQUAL(desk.router.output(0).back().kind, static_cast<std::uint32_t>(CYAL_NOTE_OFF));
    CHECK_EQUAL(desk.router.heldNotes(), 0u);
    // Two pedals, with room for one.
    desk.block({midi(0, CYAL_CONTROL_CHANGE, 64, 1), midi(1, CYAL_CONTROL_CHANGE, 66, 1)});
    CHECK_EQUAL(desk.out(0), "0 control 64 1 1");
    desk.router.begin();
    desk.router.endAll();
    CHECK_EQUAL(desk.out(0), "0 control 64 0 1");
}
TEST(Router, aLostReleaseEndsTheNotesOfTheProgram) {
    // The list of actions is full when the program wants to end its note.
    const auto text = through("event p { if (p > 0.5) { y.noteOn(70.0, 0.5); } else {"
                              " y.program(1.0); y.noteOff(70.0); } } event x { y.send(x); }");
    Desk desk(text, "M", {});
    desk.block({on(0, 60)}, {{0, 0, 1.0}});
    CHECK_EQUAL(desk.out(0), "0 on 70 0.5 1, 0 on 60 0.5 1");
    desk.room.resize(1);
    desk.block({}, {{8, 0, 0.0}});
    CHECK_EQUAL(desk.out(0), "8 program 1 0 1, 8 off 70 0 1");
    CHECK_EQUAL(desk.router.heldNotes(), 1u);
}
TEST(Router, oneGestureOneAction) {
    Desk desk(studio(), "StudioKeys", three);
    const auto cc = [](std::uint32_t frame, double number, double value) {
        return midi(frame, CYAL_CONTROL_CHANGE, number, value, 0, 1, 1);
    };
    desk.block({cc(3, 21, 0.25), cc(4, 22, 0.5), cc(5, 41, 1), cc(6, 41, 0)});
    std::vector<Action> asked;
    for (const auto& a : desk.actions)
        if (a.kind != CYAL_CONSUME)
            asked.push_back(a);
    const auto volume = desk.player->findControl("track/selected/volume");
    const auto play = desk.player->findControl("transport/play");
    CHECK(volume == 0u && play == 1u);
    CHECK_EQUAL(test::show(asked), "0:3 set 0 0.25 1, 1:5 press 0 0 1, 1:6 release 0 0 1");
    // The controller 22 is left to the application, which gives the priority it wants.
    CHECK(desk.router.consumed(0) && !desk.router.consumed(1) && desk.router.consumed(2));
    CHECK_EQUAL(desk.out(2), "");
    // The volume moves on the screen, and the song starts: the surface follows.
    desk.block({}, {}, {{2, volume.value_or(9), 0.75}}, {{1, CYAL_PLAYING, 0, 0, 4, 120, 0}});
    CHECK_EQUAL(desk.out(2), "1 control 41 1 1, 2 control 21 0.75 1");
    CHECK(!desk.router.consumed(0));
}
TEST(Router, whatTheProgramUsesIsTaken) {
    Desk desk(through("event x.noteOn(k, v) { if (k < 60.0) { y.noteOn(k, v); } }"
                      " event x.noteOff { y.program(1.0); } event x.pressure { y.send(x); }"),
              "M", {});
    desk.block({on(0, 50), on(1, 60), midi(2, CYAL_PRESSURE, 0, 1), midi(3, CYAL_PROGRAM, 1, 0),
                off(4, 50), off(5, 60)});
    std::string taken;
    for (std::uint32_t i = 0; i < 7; ++i)
        taken += desk.router.consumed(i) ? '1' : '0';
    CHECK_EQUAL(taken, "1010100"); // The key 60 belongs to the application, down and up.
}
