#include "Host.h"
#include <random>
// Notes, controls and the song while programs are replaced.
using namespace cyal;
using test::midi;
using test::off;
using test::on;
using test::show;
namespace {
using Status = PublishStatus;
constexpr std::uint32_t frames = 64;
std::string midiEffect(const std::string& body) {
    return "module t;\npub midiEffect M { in midi x; out midi y; " + body + " }\n";
}
struct Block {
    ProcessResult result;
    std::vector<Action> actions;
    std::vector<float> output;
};
Block play(Player& player, const BlockEvents& events, std::uint32_t outputs = 0,
           std::uint32_t mark = Player::noMark, std::size_t room = 64) {
    std::vector<Action> memory(room);
    ActionList list{memory};
    Block block;
    block.output.resize(frames);
    float* out = block.output.data();
    block.result = player.process({}, {&out, outputs}, frames, events, list, mark);
    CHECK(block.result.status == ProcessStatus::ok);
    block.actions.assign(list.all().begin(), list.all().end());
    return block;
}
std::unique_ptr<Player> player(const std::string& text, std::string_view entry, double fade = 0) {
    auto result = Player::create(test::valid(text), entry, {{48000, frames, 32}, fade}, 1);
    CHECK(result != nullptr);
    return result;
}
} // namespace
// The same program, taken in the middle of blocks, asks exactly the same things.
TEST(Player, theSameActionsAcrossVersions) {
#ifdef CYAL_NATIVE
    const auto text = test::studioKeys();
    const std::vector<std::string> entries{"StudioKeys", "Metronome"};
#else
    const auto text =
        "module t;\npub controller K { in midi x; in midi z; in transport song; out midi y;"
        " control a id(\"a\"); control b id(\"b\"); state double n = 0.0;"
        " event x { n += 1.0; y.send(x); x.consume(); } event z.noteOn(k) { y.noteOn(k + n, 0.5); }"
        " event a.changed(v) { b.set(v + n); } event song.jump { y.program(n); }"
        " sample { if (song.beat - song.barStart < 0.001) { b.press(); } } }\n";
    const std::vector<std::string> entries{"K"};
#endif
    std::mt19937 random(20261226);
    const auto program = test::valid(text);
    const auto engines = test::engines(program);
    for (const auto& name : entries) {
        const auto alone = Instance::create(program, name);
        const auto replaced = Player::create(program, name, {{48000, frames, 32}, 0.01}, 1);
        CHECK(alone->prepare({48000, frames, 32}));
        const auto& entry = alone->entry();
        test::Song song;
        song.tempo = 900;
        song.loopEnd = 4;
        std::size_t asked = 0;
        for (int i = 0; i < 400; ++i) {
            std::vector<MidiEvent> notes;
            std::vector<ControlChange> changes;
            for (std::uint32_t frame = random() % 20; frame < frames; frame += random() % 20) {
                notes.push_back(midi(frame, random() % CYAL_MIDI_KINDS, random() % 128,
                                     random() % 5 / 4.0, random() % 2, 1 + random() % 16,
                                     random() % entry.midiInputs));
                if (entry.controlCount && random() % 2)
                    changes.push_back({frame, random() % entry.controlCount, 0.5});
            }
            if (i % 50 == 20)
                song.playing = !song.playing;
            const auto positions = song.block(frames);
            const BlockEvents events{{}, notes, changes, positions};
            std::vector<Action> memory(512);
            ActionList list{memory};
            CHECK(alone->process({}, {}, frames, events, list).status == ProcessStatus::ok);
            CHECK(replaced->publish(engines[random() % engines.size()].executable, 1,
                                    random() % 3 ? Start::nextMark : Start::nextBlock) ==
                  Status::accepted);
            const auto block = play(*replaced, events, 0, random() % 80, 512);
            CHECK_EQUAL(block.actions.size(), list.all().size());
            CHECK(test::same(block.actions, list.all()));
            asked += list.count;
        }
        CHECK(asked > 50);
        CHECK(replaced->collect() <= 2);
    }
}
TEST(Player, onlyTheNewVersionAsks) {
    const auto p = player(midiEffect("event x.noteOn(k, v) { y.noteOn(k, v); }"), "M", 0.002);
    CHECK_EQUAL(show(play(*p, {{}, std::vector{on(3, 60)}}).actions), "0:3 on 60 0.5 1");
    CHECK(p->publish(test::valid(midiEffect("event x.noteOn(k, v) { y.noteOn(k + 12.0, v); }")),
                     2) == Status::accepted);
    // The fade lasts 96 frames. The previous program ends its notes first.
    const std::vector<MidiEvent> notes{on(0, 60), on(40, 61)};
    CHECK_EQUAL(show(play(*p, {{}, notes}).actions),
                "0:0 end 0 0 1, 0:0 on 72 0.5 1, 0:40 on 73 0.5 1");
    CHECK_EQUAL(show(play(*p, {{}, notes}).actions), "0:0 on 72 0.5 1, 0:40 on 73 0.5 1");
}
TEST(Player, bothVersionsHearTheNotesDuringAFade) {
    const auto text = [](const std::string& more) {
        return "module t;\npub processor P { in midi x; out audio<1> y; state float n = 0.0;"
               " event x.noteOn { n += 1.0; } sample { y = n" +
               more + "; } }\n";
    };
    const auto p = player(text(""), "P", 0.002);
    CHECK(p->publish(test::valid(text(" * 1.0")), 2) == Status::accepted);
    const auto block = play(*p, {{}, std::vector{on(10, 60)}}, 1);
    for (std::uint32_t i = 0; i < frames; ++i)
        CHECK_EQUAL(block.output[i], i < 10 ? 0.f : 1.f);
    CHECK(block.actions.empty()); // Without a MIDI output, no note has to end.
}
TEST(Player, anotherProgramAtAMark) {
    const auto text = [](const std::string& by) {
        return midiEffect("event x.noteOn(k, v) { y.noteOn(k + " + by + ", v); }");
    };
    const auto p = player(text("0.0"), "M");
    CHECK(p->publish(test::valid(text("12.0")), 2, Start::nextMark) == Status::accepted);
    const std::vector<MidiEvent> notes{on(3, 60), on(20, 61), on(20, 62), on(40, 63)};
    const auto block = play(*p, {{}, notes}, 0, 20);
    CHECK_EQUAL(show(block.actions), "0:3 on 60 0.5 1, 0:20 end 0 0 1, 0:20 on 73 0.5 1, "
                                     "0:20 on 74 0.5 1, 0:40 on 75 0.5 1");
    CHECK_EQUAL(block.actions.at(1).handled, 1u); // Before both notes of the frame 20.
    CHECK_EQUAL(block.actions.at(1).cause, std::uint32_t{CYAL_NO_CAUSE});
    CHECK_EQUAL(block.actions.at(4).index, 3u);
    CHECK_EQUAL(block.actions.at(4).handled, 4u);
    // Back to the first one: the same rule.
    CHECK(p->goBack());
    const auto back = play(*p, {{}, notes}, 0, Player::noMark, 3);
    CHECK_EQUAL(show(back.actions), "0:0 end 0 0 1, 0:3 on 60 0.5 1, 0:20 on 61 0.5 1");
    CHECK(back.result.lostActions && !back.result.lostRelease);
    // Without any room, the host still knows that notes have to end.
    CHECK(p->publish(test::valid(text("7.0")), 3) == Status::accepted);
    const auto full = play(*p, {}, 0, Player::noMark, 0);
    CHECK(full.result.lostActions && full.result.lostRelease && full.actions.empty());
}
TEST(Player, controlsKeepTheirNumbers) {
    const auto text = [](const std::string& controls, const std::string& body) {
        return "module t;\npub controller C { in midi x; " + controls + body + " }\n";
    };
    const std::string a = "control a id(\"track/a\"); ", b = "control b id(\"b\"); ",
                      c = "control c id(\"c\"); ";
    const auto p = player(text(a + b, "event a.changed(v) { b.set(v); }"), "C");
    CHECK(p->findControl("track/a") == 0u && p->findControl("b") == 1u && !p->findControl("c"));
    const std::vector<ControlChange> changes{{1, 0, 0.25}, {2, 1, 0.5}};
    CHECK_EQUAL(show(play(*p, {{}, {}, changes}).actions), "1:1 set 0 0.25 1");
    // The second version forgets a, and its own list starts with c.
    CHECK(p->publish(
              test::valid(text(c + b, "event b.changed(v) { c.set(v); c.press(); c.release(); }")),
              2) == Status::accepted);
    CHECK(p->findControl("track/a") == 0u && p->findControl("b") == 1u &&
          p->findControl("c") == 2u);
    const auto second = play(*p, {{}, {}, changes});
    CHECK_EQUAL(show(second.actions), "2:2 set 0 0.5 1, 2:2 press 0 0 1, 2:2 release 0 0 1");
    CHECK(second.actions.at(0).cause == CYAL_CAUSE_CHANGE);
    CHECK_EQUAL(second.actions.at(0).index, 1u); // In the list of the host.
    CHECK(p->publish(test::valid(text(a, "event a.changed(v) { a.set(v * 2.0); }")), 3) ==
          Status::accepted);
    for (int i = 0; i < 3; ++i) // The other numbers stay valid once only this version plays.
        CHECK_EQUAL(show(play(*p, {{}, {}, changes}).actions), "0:1 set 0 0.5 1");
    // There is a limit, as for the parameters.
    std::string many;
    for (int i = 0; i < 40; ++i) {
        const auto name = "k" + std::to_string(i);
        many += "control " + name + " id(\"" + name + "\"); ";
    }
    auto status = Status::accepted;
    CHECK(Player::create(test::valid(text(many, "event x { k0.press(); }")), "C",
                         {{48000, frames, 32}, 0, 39}, 1, &status) == nullptr);
    CHECK(status == Status::tooManyParameters);
}
TEST(Player, theSongGoesOnInAnotherProgram) {
    const auto text = [](const std::string& more) {
        return "module t;\npub processor P { in transport s; out audio<1> y; sample { y = 0.0;"
               " if (s.playing) { y = float(s.beat)" +
               more + "; } } }\n";
    };
    const auto p = player(text(""), "P");
    const std::vector<SongPosition> once{{0, CYAL_PLAYING, 0, 0, 4, 1000, 0}};
    float last = play(*p, {{}, {}, {}, once}, 1).output.back();
    CHECK(last > 0);
    for (std::uint64_t revision = 2; revision < 5; ++revision) {
        CHECK(p->publish(test::valid(text(" * " + std::to_string(revision) + ".0 / " +
                                          std::to_string(revision) + ".0")),
                         revision) == Status::accepted);
        // The host may give the position again or not.
        const auto block = play(*p, {}, 1);
        CHECK(block.output.front() > last);
        CHECK(std::abs(block.output.front() - last - 1000.0 / 60 / 48000) < 1e-6);
        last = block.output.back();
    }
    p->reset();
    CHECK_EQUAL(play(*p, {}, 1).output.back(), 0.f);
}
TEST(Player, aBlockWithAWrongEventChangesNothing) {
    const auto p =
        player(midiEffect("state double n = 0.0; event x { n += 1.0; y.program(n); }"), "M");
    CHECK(p->publish(test::valid(midiEffect("event x { y.program(9.0); }")), 2) ==
          Status::accepted);
    std::vector<Action> room(8);
    ActionList list{room, 5};
    const std::vector<MidiEvent> wrong{on(0, 60), midi(1, CYAL_NOTE_ON, 60, 1, 0, 1, 7)};
    CHECK(p->process({}, {}, frames, {{}, wrong}, list).status == ProcessStatus::unknownPort);
    CHECK_EQUAL(list.count, 0u);
    CHECK_EQUAL(p->playingRevision(), 1u); // The new version still waits.
    const std::vector<ControlChange> none{{0, 0, 1}};
    CHECK(p->process({}, {}, frames, {{}, {}, none}, list).status == ProcessStatus::unknownPort);
    CHECK_EQUAL(show(play(*p, {{}, std::vector{on(0, 60)}}).actions),
                "0:0 end 0 0 1, 0:0 program 9 0 1");
}
