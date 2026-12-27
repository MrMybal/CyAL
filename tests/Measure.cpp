// Time of the reference voice and of Trim on every engine, beside the same work written in C++,
// then of the notes that go through a controller, of a few effects, of the instruments and of each
// function.
// Every measured signal is compared as well. The figures of docs/Measurements.fr.md come from
// here.
//
// CyALMeasure          measures, and writes tables in Markdown (half a minute)
// CyALMeasure --check  a very short run, for the regression suites
#include "Files.h"
#include "ReferenceVoice.h"
#include "cyal/CyAL.h"
#include "cyal/Native.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace {
using Clock = std::chrono::steady_clock;
using Buffer = std::vector<float>;
constexpr double sampleRate = 48000;
bool quick = false, wrong = false;
double since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}
struct Engine {
    std::string name;
    std::shared_ptr<const cyal::Executable> executable; // None for the version in C++.
};
// Plays whole blocks one after the other: a voice in sustain, or a gain.
using Play = std::function<void(Buffer& left, Buffer& right, std::uint32_t frames)>;
Play cyalVoices(const Engine& engine, const char* entry, int count, std::uint32_t block) {
    struct Group {
        std::vector<std::unique_ptr<cyal::Instance>> voices;
        Buffer own;
    };
    auto group = std::make_shared<Group>();
    group->own.resize(block);
    for (int i = 0; i < count; ++i) {
        auto voice = cyal::Instance::create(engine.executable, entry);
        if (!voice || !voice->prepare({sampleRate, block, 2}))
            throw std::runtime_error("a voice cannot be prepared");
        const cyal::ParameterEvent start[] = {{0, 0, 110.0 + 7 * i}, {0, 1, 1}};
        float* out = group->own.data();
        (void)voice->process({}, {&out, 1}, block, start);
        group->voices.push_back(std::move(voice));
    }
    return [group](Buffer& left, Buffer&, std::uint32_t frames) {
        std::fill(left.begin(), left.end(), 0.f);
        for (const auto& voice : group->voices) {
            float* out = group->own.data();
            (void)voice->process({}, {&out, 1}, frames, {});
            for (std::uint32_t i = 0; i < frames; ++i)
                left[i] += out[i];
        }
    };
}
Play writtenVoices(int count, std::uint32_t block, std::size_t step) {
    struct Group {
        cydsp::examples::VoicePatch<float> patch;
        std::vector<cydsp::examples::ReferenceVoice<float>> voices;
    };
    auto group = std::make_shared<Group>();
    cydsp::BiquadCoefficients filter;
    if (cydsp::designBiquad(cydsp::BiquadType::lowPass, sampleRate, 2400, 0.9, filter) !=
            cydsp::Status::ok ||
        group->patch.prepare(sampleRate, {}, filter, step) != cydsp::Status::ok)
        throw std::runtime_error("the C++ voice cannot be prepared");
    Buffer first(block);
    group->voices.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const cydsp::ParameterEvent start[] = {{1, 0, 110.0 + 7 * i}, {0, 0, 1}};
        (void)group->voices[static_cast<std::size_t>(i)].render(group->patch, start, first);
    }
    return [group](Buffer& left, Buffer&, std::uint32_t frames) {
        std::fill(left.begin(), left.end(), 0.f);
        for (auto& voice : group->voices)
            (void)voice.render(group->patch, {}, std::span(left).first(frames));
    };
}
Play cyalGain(const Engine& engine, std::uint32_t block) {
    std::shared_ptr<cyal::Instance> gain = cyal::Instance::create(engine.executable, "Trim");
    if (!gain || !gain->prepare({sampleRate, block, 0}))
        throw std::runtime_error("Trim cannot be prepared");
    auto in = std::make_shared<Buffer>(block, 0.7f);
    return [gain, in](Buffer& left, Buffer& right, std::uint32_t frames) {
        const float* inputs[] = {in->data(), in->data()};
        float* outputs[] = {left.data(), right.data()};
        (void)gain->process(inputs, outputs, frames, {});
    };
}
// Seconds per frame: the median of many short runs, which ignores the interruptions of the
// system. The last output goes to signal, for the comparison.
double measure(const Play& play, std::uint32_t block, Buffer& signal) {
    Buffer left(block), right(block);
    const auto blocks = [&](std::uint32_t count) {
        const auto start = Clock::now();
        for (std::uint32_t i = 0; i < count; ++i)
            play(left, right, block);
        return since(start);
    };
    // Past the attack and the decay, at the same frame for every engine.
    (void)blocks(9600 / block + 1);
    signal = left;
    if (quick)
        return blocks(1) / block;
    std::uint32_t count = 1;
    while (blocks(count) < 5e-4)
        count *= 2;
    std::vector<double> times;
    for (int i = 0; i < 61; ++i)
        times.push_back(blocks(count) / count / block);
    std::nth_element(times.begin(), times.begin() + 30, times.end());
    return times[30];
}
std::string text(const char* format, double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, format, value);
    return buffer;
}
void table(const std::string& title, const std::vector<Engine>& engines,
           const std::vector<std::uint32_t>& blocks,
           const std::function<Play(const Engine&, std::uint32_t)>& make, double divisor) {
    std::cout << "\n" << title << "\n\n| block |";
    for (const auto& engine : engines)
        std::cout << ' ' << engine.name << " |";
    std::cout << "\n| ---: |";
    for (std::size_t i = 0; i < engines.size(); ++i)
        std::cout << " ---: |";
    std::cout << '\n';
    for (const auto block : blocks) {
        std::cout << "| " << block << " |";
        Buffer expected;
        for (const auto& engine : engines) {
            Buffer signal;
            const auto seconds = measure(make(engine, block), block, signal);
            if (expected.empty())
                expected = signal;
            const bool same = signal == expected && signal != Buffer(block);
            wrong = wrong || !same;
            std::cout << ' ' << text("%.2f", seconds * 1e9 / divisor) << (same ? "" : " WRONG")
                      << " |" << std::flush;
        }
        std::cout << '\n';
    }
}
std::shared_ptr<const cyal::Program> program(const char* name) {
    const auto path = std::filesystem::path(CYAL_EXAMPLES) / name;
    std::ifstream file(path, std::ios::binary);
    const cyal::SourceFile source(name, {std::istreambuf_iterator<char>(file), {}});
    auto result = cyal::compile(source, nullptr, cyal::Library({path.parent_path()}).finder());
    if (!result.program)
        throw std::runtime_error("an example does not compile");
    return result.program;
}
// Prints the time of each step of the compilation, in milliseconds.
std::vector<Engine> build(const std::shared_ptr<const cyal::Program>& program, bool shown = true) {
    std::string error;
    std::vector<Engine> all{{"C++", nullptr}};
    double generate = 1e9, load = 1e9, link = 1e9, open = 1e9;
    std::shared_ptr<const cyal::native::ObjectCode> code;
    const auto best = [](double& time, const auto& step) {
        const auto start = Clock::now();
        auto result = step();
        time = std::min(time, since(start) * 1000);
        return result;
    };
    std::shared_ptr<const cyal::Executable> jit, module;
    for (int i = 0; i < (quick || !shown ? 1 : 10); ++i) {
        code = best(generate, [&] { return cyal::native::generate(*program, error); });
        if (!code)
            throw std::runtime_error(error);
        jit = best(load, [&] { return cyal::native::load(*code, error); });
        const auto path = test::newFile(".dll");
        if (!best(link, [&] { return cyal::native::link(*code, path, error); }))
            throw std::runtime_error(error);
        module = best(open, [&] { return cyal::loadModule(path, error); });
    }
    if (!jit || !module || !code->calls.empty())
        throw std::runtime_error("a module is not usable " + error);
    if (shown)
        std::cout << "| " << program->module() << " | " << text("%.0f", generate) << " | "
                  << text("%.1f", load) << " | " << text("%.0f", link) << " | "
                  << text("%.1f", open) << " |\n";
    all.push_back({"module", module});
    all.push_back({"JIT", jit});
    all.push_back({"evaluator", program});
    return all;
}
// One setting that moves without stopping, in every way that a host has. Before contract 3, only
// the last one gave a movement without steps.
void moves(const char* entry, const char* id, double low, double high,
           const std::vector<Engine>& engines) {
    struct Way {
        const char* name;
        bool base, modulation, each;
    };
    constexpr Way ways[] = {{"still", false, false, false},
                            {"ramp of the base", true, false, false},
                            {"ramp of the modulation", false, true, false},
                            {"both", true, true, false},
                            {"one event for each frame", true, false, true}};
    for (const std::uint32_t block : {64u, 512u}) {
        std::cout << "\n"
                  << entry << ", " << id << " moves, blocks of " << block
                  << ", ns per frame\n\n| |";
        for (const auto& engine : engines)
            std::cout << ' ' << engine.name << " |";
        std::cout << "\n| --- | ---: | ---: | ---: |\n";
        for (const auto& way : ways) {
            std::cout << "| " << way.name << " |";
            Buffer expected;
            for (const auto& engine : engines) {
                const auto effect = cyal::Instance::create(engine.executable, entry);
                if (!effect || !effect->prepare({sampleRate, block, block + 1}))
                    throw std::runtime_error("an effect cannot be prepared");
                const auto parameter = effect->findParameter(id).value();
                const Buffer in(block, 0.7f);
                std::vector<cyal::ParameterEvent> up, down; // One block after the other.
                for (const bool rising : {true, false}) {
                    auto& events = rising ? up : down;
                    const auto from = rising ? low : high, to = rising ? high : low;
                    if (way.each)
                        for (std::uint32_t i = 0; i < block; ++i)
                            events.push_back({i, parameter, from + (to - from) * i / block});
                    else if (way.base)
                        events.push_back({0, parameter, to, block});
                    if (way.modulation)
                        events.push_back({0, parameter, rising ? (high - low) / 4 : 0, block,
                                          cyal::EventKind::modulation});
                }
                bool rising = false, failed = false;
                Buffer signal;
                const auto seconds = measure(
                    [&](Buffer& left, Buffer& right, std::uint32_t frames) {
                        const float* inputs[] = {in.data(), in.data()};
                        float* outputs[] = {left.data(), right.data()};
                        rising = !rising;
                        const auto result =
                            effect->process(inputs, outputs, frames, rising ? up : down);
                        failed = failed || result.status != cyal::ProcessStatus::ok;
                    },
                    block, signal);
                if (expected.empty())
                    expected = signal;
                const bool same = !failed && signal == expected && signal != Buffer(block);
                wrong = wrong || !same;
                std::cout << ' ' << text("%.2f", seconds * 1e9) << (same ? "" : " WRONG") << " |"
                          << std::flush;
            }
            std::cout << '\n';
        }
    }
}
// Filters one after the other: how the time of the compilation follows the size.
void sizes() {
    std::cout << "\nFilters in series, mono, blocks of 64\n\n"
                 "| filters | generate, ms | ns per frame and filter |\n| ---: | ---: | ---: |\n";
    for (const int count : quick ? std::vector{3} : std::vector{10, 100, 300, 1000}) {
        std::string nodes, cables, before = "x";
        for (int i = 0; i < count; ++i) {
            const auto name = "f" + std::to_string(i);
            nodes += "node " + name + " = Filter();\n";
            cables += before + " -> " + name + ".x;\n";
            before = name + ".y";
        }
        const auto source =
            "module sizes;\nimport cy.dsp.{BiquadCell, PreparedBiquad};\n"
            "processor Filter { in audio<1> x; out audio<1> y; const PreparedBiquad p "
            "= PreparedBiquad.lowPass(sampleRate, 5000.0, 0.7); state BiquadCell f; "
            "sample { y = f.next(p, x); } }\n"
            "pub effect Chain { in audio<1> x; out audio<1> y;\n" +
            nodes + "graph {\n" + cables + before + " -> y; } }\n";
        const auto result = cyal::compile({"sizes.cyal", source});
        std::string error;
        const auto start = Clock::now();
        const auto code = result.program ? cyal::native::generate(*result.program, error) : nullptr;
        const auto time = since(start) * 1000;
        const auto jit = code ? cyal::native::load(*code, error) : nullptr;
        if (!jit)
            throw std::runtime_error("the filters cannot be compiled " + error);
        std::shared_ptr<cyal::Instance> chain = cyal::Instance::create(jit, "Chain");
        if (!chain || !chain->prepare({sampleRate, 64, 0}))
            throw std::runtime_error("the filters cannot be prepared");
        const Buffer in(64, 0.7f);
        Buffer signal;
        const auto seconds = measure(
            [&](Buffer& left, Buffer&, std::uint32_t frames) {
                const float* input = in.data();
                float* output = left.data();
                (void)chain->process({&input, 1}, {&output, 1}, frames, {});
            },
            64, signal);
        wrong = wrong || !(std::abs(signal[63] - 0.7f) < 0.01f); // They let a constant through.
        std::cout << "| " << count << " | " << text("%.0f", time) << " | "
                  << text("%.2f", seconds * 1e9 / count) << " |\n";
    }
}
// Keys pressed and released through StudioKeys, in blocks of 64 frames. The last column adds the
// router of the host.
void notes(const std::vector<Engine>& engines) {
    constexpr std::uint32_t frames = 64;
    std::cout << "\nStudioKeys, blocks of 64, ns per block\n\n| events |";
    for (const auto& engine : engines)
        std::cout << ' ' << engine.name << " |";
    std::cout << " module and router |\n| ---: | ---: | ---: | ---: | ---: |\n";
    for (const std::uint32_t count : {0u, 2u, 16u, 64u, 256u}) {
        std::vector<cyal::MidiEvent> midi;
        for (std::uint32_t i = 0; i < count; ++i)
            midi.push_back({i * frames / count, 0, i % 2, 1, 0, CYAL_NO_NOTE, 36.0 + i / 2 % 48,
                            0.75}); // Attack, release.
        std::vector<cyal::Action> expected;
        std::cout << "| " << count << " |";
        const auto cell = [&](const Engine& engine, cyal::NoteRouter* router) {
            const auto keys = cyal::Instance::create(engine.executable, "StudioKeys");
            if (!keys || !keys->prepare({sampleRate, frames, 256}))
                throw std::runtime_error("StudioKeys cannot be prepared");
            std::vector<cyal::Action> room(512);
            cyal::ActionList actions{room};
            bool failed = false;
            Buffer unused;
            const auto seconds = measure(
                [&](Buffer&, Buffer&, std::uint32_t length) {
                    const auto result = keys->process({}, {}, length, {{}, midi}, actions);
                    failed = failed || result.status != cyal::ProcessStatus::ok;
                    if (router) {
                        router->begin();
                        router->route(midi, actions.all());
                    }
                },
                frames, unused);
            const std::vector<cyal::Action> asked(actions.all().begin(), actions.all().end());
            if (expected.empty())
                expected = asked;
            const bool same =
                !failed && asked.size() == count / 2 * 3 && asked.size() == expected.size() &&
                (asked.empty() ||
                 std::memcmp(asked.data(), expected.data(), asked.size() * sizeof asked[0]) == 0) &&
                (!router || (router->heldNotes() == 0 && router->lostAttacks() == 0));
            wrong = wrong || !same;
            std::cout << ' ' << text("%.0f", seconds * 1e9 * frames) << (same ? "" : " WRONG")
                      << " |" << std::flush;
        };
        for (const auto& engine : engines)
            cell(engine, nullptr);
        cyal::NoteRouter router({3});
        cell(engines[0], &router);
        std::cout << '\n';
    }
}
// A row: one effect, with a noise that never repeats soon.
void effect(const std::vector<Engine>& engines, const char* entry, const std::string& name,
            std::uint32_t block) {
    std::cout << "| " << name << " |";
    Buffer expected;
    for (std::size_t i = 1; i < engines.size(); ++i) { // Without the C++.
        const auto instance = cyal::Instance::create(engines[i].executable, entry);
        if (!instance || !instance->prepare({sampleRate, block, 0}))
            throw std::runtime_error("an effect cannot be prepared");
        std::minstd_rand random(7);
        Buffer in(std::size_t{block} * 64);
        for (auto& x : in)
            x = 0.05f + 0.9f * static_cast<float>(random()) / 2147483648.f;
        const std::size_t channels = instance->entry().inputChannels;
        std::uint32_t turn = 0;
        bool failed = false;
        Buffer signal;
        const auto seconds = measure(
            [&](Buffer& left, Buffer& right, std::uint32_t frames) {
                const auto* from = in.data() + std::size_t{turn++ % 64} * block;
                const float* inputs[] = {from, from};
                float* outputs[] = {left.data(), right.data()};
                const auto result =
                    instance->process({inputs, channels}, {outputs, channels}, frames, {});
                failed = failed || result.status != cyal::ProcessStatus::ok;
            },
            block, signal);
        if (expected.empty())
            expected = signal;
        const bool same = !failed && signal == expected && signal != Buffer(block);
        wrong = wrong || !same;
        std::cout << ' ' << text("%.1f", seconds * 1e9) << (same ? "" : " WRONG") << " |"
                  << std::flush;
    }
    std::cout << '\n';
}
// What the host does outside of the audio: preparing a content, which reads all of it, then giving
// it.
void contents(const std::vector<Engine>& engines) {
    const std::size_t frames = quick ? 4800 : 480000;
    cyal::Resource::Sound sound;
    sound.channels.resize(2, Buffer(frames));
    std::minstd_rand random(7);
    for (auto& channel : sound.channels)
        for (auto& x : channel)
            x = static_cast<float>(random()) / 2147483648.f;
    Buffer waves(std::size_t{64} * 2048);
    std::copy_n(sound.channels[0].begin(), std::min(frames, waves.size()), waves.begin());
    const auto instance = cyal::Instance::create(engines[1].executable, "Sampler");
    if (!instance || !instance->prepare({sampleRate, 64, 0}))
        throw std::runtime_error("an instrument cannot be prepared");
    double times[3] = {1e9, 1e9, 1e9};
    for (int i = 0; i < (quick ? 1 : 5); ++i) {
        const auto start = Clock::now();
        const auto content = cyal::Resource::multisample({sound}, {cyal::Resource::Zone{}});
        times[0] = std::min(times[0], since(start));
        const auto then = Clock::now();
        wrong = wrong || instance->give(0, content) != cyal::ResourceStatus::ok;
        times[1] = std::min(times[1], since(then));
        const auto last = Clock::now();
        wrong = wrong || !cyal::Resource::wavetable({waves}, 2048);
        times[2] = std::min(times[2], since(last));
    }
    std::cout << "\nContents, in milliseconds (best of 5)\n\n| | |\n| --- | ---: |\n";
    const char* names[] = {"prepare 10 s of stereo", "give it", "prepare 64 waves of 2048 frames"};
    for (std::size_t i = 0; i < 3; ++i)
        std::cout << "| " << names[i] << " | " << text("%.4f", times[i] * 1000) << " |\n";
}
// Instruments with some held notes, in blocks of 64 and 512, then with as many attacks and
// releases in each block.
void instruments(const std::vector<Engine>& engines, const char* entry, const char* sounds) {
    std::vector<cyal::Resource::Sound> all(1);
    all[0].channels.resize(2, Buffer(96000));
    for (std::size_t i = 0; i < 96000; ++i)
        all[0].channels[0][i] = all[0].channels[1][i] = static_cast<float>(
            0.5 * std::sin(6.283185307179586 * static_cast<double>(i % 183) / 183));
    cyal::Resource::Zone zone;
    zone.loopEnd = 95892; // Whole periods: a held note never ends.
    const auto content = cyal::Resource::multisample(std::move(all), {zone});
    std::cout << '\n' << entry << ", ns per frame\n\n| notes | block |";
    for (std::size_t i = 1; i < engines.size(); ++i)
        std::cout << ' ' << engines[i].name << " |";
    std::cout << "\n| --- | ---: | ---: | ---: | ---: |\n";
    struct Case {
        std::uint32_t held, played, block;
    };
    for (const auto& [held, played, block] :
         {Case{0, 0, 512}, Case{1, 0, 512}, Case{8, 0, 512}, Case{16, 0, 512}, Case{16, 0, 64},
          Case{16, 0, 1}, Case{0, 4, 64}}) {
        std::cout << "| " << held << " held" << (played ? ", 4 attacks per block" : "") << " | "
                  << block << " |";
        Buffer expected;
        for (std::size_t i = 1; i < engines.size(); ++i) {
            const auto instance = cyal::Instance::create(engines[i].executable, entry);
            if (!instance || !instance->prepare({sampleRate, block, 64}))
                throw std::runtime_error("an instrument cannot be prepared");
            if (sounds && instance->give(instance->findResource(sounds).value(), content) !=
                              cyal::ResourceStatus::ok)
                throw std::runtime_error("a content is refused");
            std::vector<cyal::MidiEvent> first, each;
            for (std::uint32_t k = 0; k < held; ++k)
                first.push_back({0, 0, CYAL_NOTE_ON, 1, 0, k, 40.0 + 3 * k, 0.75});
            for (std::uint32_t k = 0; k < played; ++k) {
                each.push_back({k * 16, 0, CYAL_NOTE_ON, 1, 0, 100 + k, 50.0 + k, 0.75});
                each.push_back({k * 16 + 15, 0, CYAL_NOTE_STOP, 1, 0, 100 + k, 50.0 + k, 0});
            }
            std::vector<cyal::Action> room(256);
            cyal::ActionList actions{room};
            bool started = false, failed = false;
            Buffer signal;
            const auto seconds = measure(
                [&](Buffer& left, Buffer& right, std::uint32_t frames) {
                    float* outputs[] = {left.data(), right.data()};
                    const auto result = instance->process({}, outputs, frames,
                                                          {{}, started ? each : first}, actions);
                    started = true;
                    failed = failed || result.status != cyal::ProcessStatus::ok;
                },
                block, signal);
            if (expected.empty())
                expected = signal;
            const bool same =
                !failed && signal == expected && (signal != Buffer(block)) == (held + played > 0);
            wrong = wrong || !same;
            std::cout << ' ' << text("%.1f", seconds * 1e9) << (same ? "" : " WRONG") << " |"
                      << std::flush;
        }
        std::cout << '\n';
    }
}
void functions() {
    std::cout << "\nOne function on each frame, mono, blocks of 64, ns per frame\n\n"
                 "| y = | module | JIT | evaluator |\n| --- | ---: | ---: | ---: |\n";
    for (const char* formula : {"x", "abs(x)", "clamp(x, 0.2, 0.8)", "sqrt(x)", "exp(x)", "log(x)",
                                "pow(x, 1.7)", "sin(x)", "cos(x)", "tan(x)", "atan(x)", "tanh(x)",
                                "decibelsToGain(x)", "gainToDecibels(x)", "noise(1, now)"}) {
        const auto result = cyal::compile(
            {"function.cyal", "module function;\nimport cy.math.{abs, clamp, sqrt, exp, log, pow, "
                              "sin, cos, tan, atan, tanh, decibelsToGain, gainToDecibels, noise};\n"
                              "pub effect F { in audio<1> x; out audio<1> y; state int now = 0; "
                              "sample { now += 1; y = " +
                                  std::string(formula) + "; } }\n"});
        if (!result.program)
            throw std::runtime_error("a function does not compile");
        effect(build(result.program, false), "F", formula, 64);
    }
}
int run() {
    // One processor, without the changes of a busy system.
    SetThreadAffinityMask(GetCurrentThread(), 4);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    std::cout << "Compilation, in milliseconds (best of 10)\n\n"
                 "| program | generate | load, JIT | link | load, module |\n"
                 "| --- | ---: | ---: | ---: | ---: |\n";
    const auto voice = build(program("ReferenceVoice.cyal"));
    auto gain = build(program("Trim.cyal"));
    gain.erase(gain.begin());
    auto filter = build(program("StereoFilter.cyal"));
    filter.erase(filter.begin());
    auto keys = build(program("StudioKeys.cyal"));
    keys.erase(keys.begin());
    const auto drive = build(program("Studio.cyal")), chorus = build(program("Chorus.cyal")),
               reverb = build(program("Reverb.cyal")), echo = build(program("Echo.cyal")),
               synth = build(program("Synth.cyal")), sampler = build(program("Sampler.cyal"));
    const std::vector<std::uint32_t> blocks{1, 16, 17, 64, 512};
    for (const int count : {1, 8, 32})
        table(
            "ReferenceVoice, " + std::to_string(count) + " voice(s), ns per frame and voice", voice,
            blocks,
            [&](const Engine& engine, std::uint32_t block) {
                return engine.executable ? cyalVoices(engine, "ReferenceVoice", count, block)
                                         : writtenVoices(count, block, 1);
            },
            count);
    // The C++ version cuts its steps at the ends of the blocks: multiples of a step only.
    table(
        "SteppedVoice, 8 voices, ns per frame and voice", voice, {16, 64, 512},
        [&](const Engine& engine, std::uint32_t block) {
            return engine.executable ? cyalVoices(engine, "SteppedVoice", 8, block)
                                     : writtenVoices(8, block, 16);
        },
        8);
    table("Trim, stereo, ns per frame", gain, blocks, cyalGain, 1);
    moves("Trim", "amount", 0.2, 1.2, gain);
    moves("StereoFilter", "cutoff", 300, 6000, filter);
    notes(keys);
    for (const std::uint32_t block : {64u, 512u}) {
        std::cout << "\nEffects, stereo, blocks of " << block
                  << ", ns per frame\n\n| | module | JIT | evaluator |\n"
                     "| --- | ---: | ---: | ---: |\n";
        effect(drive, "SmoothDrive", "SmoothDrive", block);
        effect(chorus, "Chorus", "Chorus", block);
        effect(reverb, "Reverb", "Reverb", block);
        effect(echo, "Echo", "Echo", block);
    }
    instruments(synth, "Synth", nullptr);
    instruments(sampler, "Sampler", "sounds");
    contents(sampler);
    functions();
    sizes();
    return wrong;
}
} // namespace
int main(int count, char** values) {
    quick = count > 1 && std::string_view(values[1]) == "--check";
    try {
        return run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
