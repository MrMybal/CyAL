#include "Contents.h"
#include <atomic>
#include <cstdlib>
#include <limits>
#include <new>
namespace {
std::atomic<long> allocations{0}, releases{0};
void* allocate(std::size_t size) {
    ++allocations;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void release(void* memory) noexcept {
    ++releases;
    std::free(memory);
}
} // namespace
void* operator new(std::size_t size) {
    return allocate(size);
}
void* operator new[](std::size_t size) {
    return allocate(size);
}
void operator delete(void* memory) noexcept {
    release(memory);
}
void operator delete[](void* memory) noexcept {
    release(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    release(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    release(memory);
}
using namespace cyal;
TEST(RealTime, processingNeverAllocates) {
    for (const auto& engine : test::engines(test::trimText())) {
        const auto instance = engine.instance("Trim");
        CHECK(instance->prepare({48000, 64, 4}));
        std::vector<float> left(64, 1.f), right(64, -1.f);
        const float* in[] = {left.data(), right.data()};
        float* out[] = {left.data(), right.data()}; // In place.
        const ParameterEvent events[] = {{0, 0, 1.0}, {63, 0, 0.25}};
        const ParameterEvent late[] = {{64, 0, 1.0}};
        const auto before = allocations.load();
        const auto done = instance->process(in, out, 64, events);
        const auto refused = instance->process(in, out, 64, late);
        const auto after = allocations.load();
        CHECK(before > 0); // The counter is really in place.
        CHECK_EQUAL(after - before, 0);
        CHECK(done.status == ProcessStatus::ok);
        CHECK(refused.status == ProcessStatus::eventOutsideBlock);
        CHECK_EQUAL(left[62], 1.f);
        CHECK_EQUAL(left[63], 0.25f);
        CHECK_EQUAL(right[63], -0.25f);
    }
}
TEST(RealTime, aRefusedBlockChangesNothing) {
    for (const auto& engine : test::engines(test::trimText())) {
        const auto instance = engine.instance("Trim");
        std::vector<float> left(8, 1.f), right(8, 1.f), marked(8, 7.f);
        const float* in[] = {left.data(), right.data()};
        const float* missing[] = {left.data(), nullptr};
        float* out[] = {marked.data(), marked.data()};
        const ParameterEvent two[] = {{0, 0, 1.0}, {1, 0, 1.0}};
        const ParameterEvent wrongSecond[] = {{0, 0, 1.0}, {9, 0, 1.0}};
        using Status = ProcessStatus;
        CHECK(instance->process(in, out, 8, {}).status == Status::notPrepared);
        CHECK(!instance->prepare({0, 8, 1}));
        CHECK(!instance->prepare({std::numeric_limits<double>::quiet_NaN(), 8, 1}));
        CHECK(!instance->prepare({48000, 0, 1}));
        CHECK(instance->prepare({48000, 8, 1}));
        CHECK(instance->process(in, out, 9, {}).status == Status::blockTooLarge);
        CHECK(instance->process(in, out, 8, two).status == Status::tooManyEvents);
        CHECK(instance->process(missing, out, 8, {}).status == Status::wrongChannels);
        CHECK(instance->process({in, 1}, out, 8, {}).status == Status::wrongChannels);
        CHECK(instance->process(in, {}, 8, {}).status == Status::wrongChannels);
        CHECK(instance->prepare({48000, 8, 2}));
        CHECK(instance->process(in, out, 8, wrongSecond).status == Status::eventOutsideBlock);
        CHECK(marked == std::vector<float>(8, 7.f));
        CHECK_EQUAL(instance->parameter(0), 0.5);
        CHECK(instance->process(in, out, 0, {}).status == Status::ok);
    }
}
TEST(RealTime, memoryAndEventsNeverAllocate) {
    const auto text = "module t;\npub processor P { out audio<1> y; param float g = 1.0 id(\"g\");"
                      " state float n = 0.0; state bool up = true; event g { up = !up; }"
                      " sample { if (up) { n += g; } else { n -= g; } y = n; } }\n";
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("P");
        CHECK(instance->prepare({48000, 16, 2}));
        std::vector<float> y(16);
        float* out = y.data();
        const ParameterEvent events[] = {{4, 0, 2}, {10, 0, 3}};
        const auto before = allocations.load();
        const auto done = instance->process({}, {&out, 1}, 16, events);
        instance->reset();
        CHECK_EQUAL(allocations.load() - before, 0);
        CHECK(done.status == ProcessStatus::ok);
        CHECK_EQUAL(y[15], 4.f - 12.f + 18.f);
    }
}
TEST(RealTime, replacingAProgramNeverAllocatesNorFrees) {
    // The voice has parameters, events, values of its own and objects.
    const auto text = [](const std::string& step) {
        return "module t;\npub effect P { in audio<2> x; out audio<2> y; state float n = 0.0;"
               " param float g = 1.0 id(\"g\"); state double phase = 0.0;"
               " event g { phase = 0.0; } sample { n += " +
               step + "; phase += 0.25; y = x * g + n; } }\n";
    };
    const auto other = test::valid(text("2.0"));
    for (const auto& engine : test::engines(text("1.0"))) {
        const auto player = Player::create(test::valid(text("1.0")), "P", {{48000, 64, 4}, 0.002});
        std::vector<float> left(64), right(64);
        const float* in[] = {left.data(), right.data()};
        float* out[] = {left.data(), right.data()};
        const ParameterEvent events[] = {{1, 0, 0.5}, {40, 0, 0.75}};
        std::uint64_t revision = 0;
        // Continued exactly, faded, taken at a mark, waiting for the end of a fade, reset.
        for (int i = 0; i < 24; ++i) {
            std::shared_ptr<const Executable> next = other;
            if (i % 3 == 1)
                next = engine.executable;
            if (i % 3 == 2)
                next = test::valid(text("1.0")); // Only the player has it.
            CHECK(player->publish(std::move(next), ++revision,
                                  i % 4 ? Start::nextBlock : Start::nextMark) ==
                  PublishStatus::accepted);
            const auto before = allocations.load(), freed = releases.load();
            const auto done = player->process(in, out, 64, events, 20);
            const auto refused = player->process(in, out, 65, events);
            if (i % 5 == 0)
                player->reset();
            CHECK_EQUAL(allocations.load() - before, 0);
            CHECK_EQUAL(releases.load() - freed, 0);
            CHECK(done.status == ProcessStatus::ok);
            CHECK(refused.status == ProcessStatus::blockTooLarge);
        }
        CHECK(releases > 0 && player->playingRevision() > 10);
    }
}
TEST(RealTime, longDelaysAreFilledWithoutAnyAllocation) {
    const auto text = [](const std::string& more) {
        return "module t;\npub effect P { in audio<2> x; out audio<2> y; state delay<2> "
               "d(sampleRate)"
               " id(\"d\"); state double t[64] = 0.0; param double g = 0.5 id(\"g\"); sample {"
               " audio<2> old = d.read(g * sampleRate); d.write(x); t[g * 100.0] += 1.0; y = old" +
               more + "; } }\n";
    };
    for (const auto& engine : test::engines(text(" * 0.5"))) {
        const auto player = Player::create(test::valid(text("")), "P", {{48000, 64, 4}, 0.002});
        std::vector<float> left(64), right(64);
        const float* in[] = {left.data(), right.data()};
        float* out[] = {left.data(), right.data()};
        const ParameterEvent events[] = {{1, 0, 0.75, 1000},
                                         {40, 0, 0.1, 3000, EventKind::modulation}};
        const auto play = [&](int blocks) {
            for (int i = 0; i < blocks; ++i) {
                const auto before = allocations.load(), freed = releases.load();
                const auto done = player->process(in, out, 64, events);
                CHECK_EQUAL(allocations.load() - before, 0);
                CHECK_EQUAL(releases.load() - freed, 0);
                CHECK(done.status == ProcessStatus::ok);
            }
        };
        play(800);
        CHECK(player->publish(engine.executable, 1) == PublishStatus::accepted);
        play(3);
        CHECK_EQUAL(player->playingRevision(), 0u); // Still filled, a few values for each frame.
        play(800);
        CHECK_EQUAL(player->playingRevision(), 1u);
    }
}
TEST(RealTime, voicesAndTheirSoundsNeverAllocateNorFree) {
    // Notes that take each other's place, contents replaced under them, versions that hand their
    // voices over, and more ends than the list can tell.
    const auto text = [](const std::string& by) {
        return "module t;\nimport cy.sample.ZonePlayer;\nvoice V { in note note; out audio<2> y;"
               " resource multisample<2> w id(\"w\"); param double g = 0.5 range(0.0, 1.0)"
               " id(\"g\"); state ZonePlayer p(w); event note.on { p.start(note.key, note.velocity,"
               " note.turn); } event note.off { p.release(); } sample { y = float(g * note.velocity"
               " * " +
               by +
               ") * p.next(note.pitch); if (!p.active()) { note.end(); } } }\n"
               "pub instrument I { in midi x; out audio<2> y; node v = V() voices(6) unison(2)"
               " glide(0.01) id(\"v\"); publish v.w as w id(\"w\"); publish v.g as g id(\"g\");"
               " graph { x -> v.note; v.y -> y; } }\n";
    };
    const auto sounds = [](float level) {
        std::vector<Resource::Sound> all(1);
        all[0].channels = {std::vector<float>(700, level)};
        all[0].loopStart = 100;
        all[0].loopEnd = 600;
        all[0].loopUntilRelease = true;
        return Resource::multisample(std::move(all), {Resource::Zone{}});
    };
    const auto other = test::valid(text("0.5"));
    for (const auto& engine : test::engines(text("1.0"))) {
        const auto player = Player::create(engine.executable, "I", {{48000, 64, 64}, 0.002});
        std::vector<float> left(64), right(64);
        float* out[] = {left.data(), right.data()};
        std::vector<Action> room(40);
        std::vector<MidiEvent> notes;
        for (std::uint32_t i = 0; i < 60; ++i) {
            notes.push_back(
                test::midi(i, i % 11 == 10 ? CYAL_NOTE_STOP : i % 3 == 2, 40 + i % 9, 0.8));
            notes.back().note = i % 9;
        }
        const std::vector<ParameterEvent> single{{10, 0, 0.4, 100, EventKind::modulation, 3},
                                                 {40, 0, 0.1, 0, EventKind::modulation, 4}};
        std::size_t most = 0, told = 0, lost = 0;
        for (int i = 0; i < 80; ++i) {
            if (i % 2)
                CHECK(player->give("w", i % 7 ? sounds(static_cast<float>(i) / 80) : nullptr));
            if (i % 5 == 4)
                CHECK(player->publish(i % 2 ? other : engine.executable,
                                      static_cast<std::uint64_t>(i)) == PublishStatus::accepted);
            most = std::max(most, player->contents());
            const auto before = allocations.load(), freed = releases.load();
            ActionList list{std::span(room).first(i % 4 ? 40 : 3)};
            const auto done = player->process({}, out, 64, {single, notes, {}, {}}, list);
            CHECK_EQUAL(allocations.load() - before, 0);
            CHECK_EQUAL(releases.load() - freed, 0);
            CHECK(done.status == ProcessStatus::ok);
            told += list.count;
            lost += done.lostActions;
        }
        CHECK(most > 2 && told > 200 && lost > 5); // Each of these ways was really taken.
    }
}
TEST(RealTime, notesAndTheirRouterNeverAllocate) {
    // Everything at once: a program replaced while it receives notes, controls and a song that
    // loops, lists that overflow, a keyboard that disappears.
    const auto text = [](const std::string& by) {
        return "module t;\npub controller C { in midi x; in transport s; out midi y; out midi z;"
               " control k id(\"k\"); state double n = 0.0; event x { y.send(x); z.send(x); }"
               " event x.noteOn(key, v) { y.noteOn(key + " +
               by +
               ", v); z.noteOn(key, v); n = key; }"
               " event x.noteOff(key) { z.noteOff(key); }"
               " event k.changed(v) { k.set(v); y.control(64.0, v); }"
               " event s.jump { y.noteOn(n, 1.0); }"
               " sample { if (s.beat > 1.0) { z.control(1.0, 0.5); } } }\n";
    };
    const auto other = test::valid(text("12.0"));
    for (const auto& engine : test::engines(text("0.0"))) {
        const auto player = Player::create(engine.executable, "C", {{48000, 64, 64}, 0.002});
        NoteRouter router({2, 20, 4, 60});
        std::vector<Action> room(150);
        test::Song song;
        song.tempo = 900;
        song.loopEnd = 1.5;
        std::vector<MidiEvent> notes;
        for (std::uint32_t i = 0; i < 60; ++i)
            notes.push_back(test::midi(i, i % 7 == 6 ? CYAL_CONTROL_CHANGE : i % 3 == 2,
                                       i % 7 == 6 ? 64 : 40 + i % 25, i % 2, i % 4));
        const std::vector<ControlChange> changes{{0, 0, 1}, {63, 0, 0}};
        std::uint64_t revision = 0;
        bool lost = false;
        for (int i = 0; i < 60; ++i) {
            const auto positions = song.block(64);
            CHECK(player->publish(i % 2 ? other : engine.executable, ++revision,
                                  i % 3 ? Start::nextBlock : Start::nextMark) ==
                  PublishStatus::accepted);
            const auto before = allocations.load(), freed = releases.load();
            ActionList list{std::span(room).first(i % 5 ? 150 : 10)};
            const auto done =
                player->process({}, {}, 64, {{}, notes, changes, positions}, list, 30);
            router.begin();
            if (i % 8 == 0)
                router.endSource(1);
            router.route(notes, list.all(), done.lostRelease);
            if (i % 20 == 0)
                router.endAll();
            CHECK_EQUAL(allocations.load() - before, 0);
            CHECK_EQUAL(releases.load() - freed, 0);
            CHECK(done.status == ProcessStatus::ok);
            lost = lost || done.lostRelease;
        }
        CHECK(lost); // Each of these ways was really taken.
        CHECK(router.lostAttacks() > 0);
    }
}
