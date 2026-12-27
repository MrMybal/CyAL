// Time of what happens when a program is edited while it plays. The figures of
// docs/Measurements.fr.md come from here.
//
// CyALMeasureLive          measures, and writes tables in Markdown (half a minute)
// CyALMeasureLive --check  a very short run, for the regression suites
#include "Files.h"
#include "cyal/CyAL.h"
#include "cyal/Native.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <thread>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// After the header it needs.
#include <psapi.h>
namespace {
using Clock = std::chrono::steady_clock;
using Executable = std::shared_ptr<const cyal::Executable>;
constexpr double sampleRate = 48000;
constexpr std::uint32_t blockFrames = 64;
bool quick = false;
double since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
void require(bool condition, const std::string& what) {
    if (!condition)
        throw std::runtime_error(what);
}
struct Times {
    std::vector<double> all;
    double at(double part) {
        std::sort(all.begin(), all.end());
        return all[std::min(all.size() - 1, static_cast<std::size_t>(part * all.size()))];
    }
    std::string text(const char* format = "%.1f / %.1f") {
        char buffer[64];
        const auto median = at(0.5); // Sorts.
        std::snprintf(buffer, sizeof buffer, format, median, all.back());
        return buffer;
    }
};
std::string read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
std::shared_ptr<const cyal::Program> compile(const std::string& text) {
    auto result = cyal::compile({"measure.cyal", text});
    require(result.program != nullptr, "a program does not compile");
    return result.program;
}
std::string filters(int count) {
    std::string nodes, cables, before = "x";
    for (int i = 0; i < count; ++i) {
        const auto name = "f" + std::to_string(i);
        nodes += "node " + name + " = Filter();\n";
        cables += before + " -> " + name + ".x;\n";
        before = name + ".y";
    }
    return "module sizes;\nimport cy.dsp.{BiquadCell, PreparedBiquad};\n"
           "processor Filter { in audio<1> x; out audio<1> y; const PreparedBiquad p "
           "= PreparedBiquad.lowPass(sampleRate, 5000.0, 0.7); state BiquadCell f; "
           "sample { y = f.next(p, x) * 1.0; } }\n"
           "pub effect E { in audio<1> x; out audio<1> y;\n" +
           nodes + "graph {\n" + cables + before + " -> y; } }\n";
}
struct Subject {
    std::string name, entry, text;
    // The same text with another number inside: an edit.
    std::string from, before, after;
    std::string edited(int i) const {
        auto result = text;
        const auto at = result.find(from);
        require(at != std::string::npos, "an example has changed");
        return result.replace(at, from.size(), before + std::to_string(1000 + i) + after);
    }
};
// Plays without any device, at the pace of a sound card, on its own thread.
class Audio {
  public:
    Audio(std::vector<cyal::Player*> players, const CyalEntry& entry)
        : players_(std::move(players)), inputs_(entry.inputChannels),
          outputs_(entry.outputChannels), thread_([this] { run(); }) {
        SetThreadPriority(thread_.native_handle(), THREAD_PRIORITY_TIME_CRITICAL);
    }
    ~Audio() {
        stop();
    }
    void stop() {
        ending_ = true;
        if (thread_.joinable())
            thread_.join();
    }
    Times times; // Of each callback, in microseconds. To read after stop.

  private:
    void run() {
        times.all.reserve(1 << 20);
        std::vector<float> memory(blockFrames * 4, 0.25f);
        const float* in[] = {memory.data(), memory.data() + blockFrames};
        float* out[] = {memory.data() + 2 * blockFrames, memory.data() + 3 * blockFrames};
        const auto start = Clock::now();
        for (std::uint64_t block = 0; !ending_; ++block) {
            while (since(start) * sampleRate / 1000 < static_cast<double>(block * blockFrames))
                YieldProcessor();
            const auto begin = Clock::now();
            for (auto* player : players_)
                (void)player->process({in, inputs_}, {out, outputs_}, blockFrames, {});
            times.all.push_back(since(begin) * 1000);
        }
    }
    std::vector<cyal::Player*> players_;
    std::size_t inputs_, outputs_;
    std::atomic<bool> ending_{false};
    std::thread thread_;
};
const CyalEntry& entryOf(const cyal::Executable& executable, const std::string& name) {
    const auto& table = executable.table();
    for (std::uint32_t i = 0; i < table.entryCount; ++i)
        if (name == table.entries[i]->name)
            return *table.entries[i];
    throw std::runtime_error("an example has changed");
}
cyal::BuilderOptions options(const std::filesystem::path& cache) {
    cyal::BuilderOptions o{CYAL_TOOL, cache};
    o.quiet = {};
    o.timeout = std::chrono::seconds(150); // The sanitizer on a busy machine.
    o.compilerBytes = 16ull << 30;         // For the shadow memory of the sanitizer.
    return o;
}
cyal::Build next(cyal::Builder& builder) {
    auto build = builder.next(std::chrono::seconds(180));
    require(build && build->executable, build ? build->error : "no answer");
    return std::move(*build);
}
void delays(const std::vector<Subject>& subjects) {
    std::cout << "From an edit to the sound, in milliseconds (median / longest)\n\n"
                 "| program | new text analysed | heard, evaluator | machine code made | heard, "
                 "machine code | from the cache | module, KiB |\n"
                 "| --- | ---: | ---: | ---: | ---: | ---: | ---: |\n";
    for (const auto& subject : subjects) {
        const int edits = quick ? 2 : 15;
        const auto cache = test::newFile("-cache");
        Times analysed, evaluator, made, native, cached;
        std::uintmax_t bytes = 0;
        cyal::Document document("measure.cyal", subject.text);
        require(document.isValid(), "an example does not compile");
        const auto player =
            cyal::Player::create(document.program(), subject.entry, {{sampleRate, blockFrames, 4}});
        require(player != nullptr, "an example cannot be prepared");
        std::uint64_t revision = 0;
        {
            cyal::Builder builder(options(cache));
            Audio audio({player.get()}, entryOf(*document.program(), subject.entry));
            const auto heard = [&](Times& times, Clock::time_point start) {
                while (player->playingRevision() != revision)
                    YieldProcessor();
                times.all.push_back(since(start));
                Sleep(25); // The end of the fade.
            };
            for (int i = 0; i < edits; ++i) {
                const auto start = Clock::now();
                document.setText(document.revision(), subject.edited(i));
                require(document.isValid(), "an edit does not compile");
                analysed.all.push_back(since(start));
                (void)player->publish(document.program(), ++revision);
                heard(evaluator, start);
                const auto request = Clock::now();
                builder.request(1, revision, document.program());
                const auto build = next(builder);
                require(!build.fromCache, "an edit was already compiled");
                made.all.push_back(since(request));
                // Another number, to see it start.
                (void)player->publish(build.executable, ++revision);
                heard(native, request);
            }
        }
        cyal::Builder builder(options(cache));
        for (int i = 0; i < edits; ++i) {
            const auto program = compile(subject.edited(i));
            const auto request = Clock::now();
            builder.request(1, 1, program);
            require(next(builder).fromCache, "a module was not kept");
            cached.all.push_back(since(request));
        }
        for (const auto& file : std::filesystem::directory_iterator(cache))
            bytes = std::max(bytes, file.file_size());
        std::cout << "| " << subject.name << " | " << analysed.text("%.2f / %.2f") << " | "
                  << evaluator.text("%.2f / %.2f") << " | " << made.text("%.0f / %.0f") << " | "
                  << native.text("%.0f / %.0f") << " | " << cached.text() << " | "
                  << (bytes + 1023) / 1024 << " |\n"
                  << std::flush;
    }
}
PROCESS_MEMORY_COUNTERS memoryOf(HANDLE process) {
    PROCESS_MEMORY_COUNTERS counters{};
    K32GetProcessMemoryInfo(process, &counters, sizeof counters);
    return counters;
}
double megabytes(std::size_t bytes) {
    return static_cast<double>(bytes) / (1 << 20);
}
// Runs the tool until it ends, as a host would. Gives the memory it used at most, in MiB.
double tool(const std::filesystem::path& source, const std::filesystem::path& output,
            double* memory = nullptr) {
    auto command = std::wstring(L"\"") + std::filesystem::path(CYAL_TOOL).wstring() +
                   L"\" build \"" + source.wstring() + L"\" --output \"" + output.wstring() + L'"';
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION process{};
    const auto begin = Clock::now();
    require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &start, &process),
            "the tool cannot be started");
    WaitForSingleObject(process.hProcess, INFINITE);
    const auto time = since(begin);
    if (memory)
        *memory = megabytes(memoryOf(process.hProcess).PeakPagefileUsage);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    return time;
}
// The two ways to bring the result of another process into the host.
void loading(const Subject& subject) {
    Times object, link, orc, library;
    std::string error;
    double firstLoad = 0;
    const auto before = memoryOf(GetCurrentProcess()).WorkingSetSize;
    double added = 0;
    for (int i = 0; i < (quick ? 1 : 15); ++i) {
        const auto source = test::newFile(".cyal"), made = test::newFile(".obj"),
                   module = test::newFile(".dll");
        std::ofstream(source, std::ios::binary) << subject.edited(i);
        object.all.push_back(tool(source, made));
        auto start = Clock::now();
        const auto bytes = read(made);
        cyal::native::ObjectCode code;
        code.bytes.assign(bytes.begin(), bytes.end());
        const auto loaded = cyal::native::load(code, error);
        require(loaded != nullptr, error);
        if (i == 0) {
            firstLoad = since(start);
            added = megabytes(memoryOf(GetCurrentProcess()).WorkingSetSize - before);
        } else {
            orc.all.push_back(since(start));
        }
        link.all.push_back(tool(source, module));
        start = Clock::now();
        const auto opened = cyal::loadModule(module, error);
        require(opened != nullptr, error);
        library.all.push_back(since(start));
    }
    if (orc.all.empty())
        orc.all.push_back(firstLoad);
    std::cout << "\nObject file loaded by LLVM in the host, or library linked by LLD, "
              << subject.name
              << ", in milliseconds\n\n| way | separate process | load in the host | first load | "
                 "memory added to the host, MiB |\n| --- | ---: | ---: | ---: | ---: |\n| object | "
              << object.text("%.0f / %.0f") << " | " << orc.text() << " | "
              << static_cast<int>(firstLoad + 0.5) << " | " << static_cast<int>(added + 0.5)
              << " |\n| library | " << link.text("%.0f / %.0f") << " | " << library.text()
              << " | | |\n\nMemory of the compiler, MiB:";
    for (const int count : quick ? std::vector{1} : std::vector{1, 100, 1000}) {
        const auto source = test::newFile(".cyal");
        std::ofstream(source, std::ios::binary) << filters(count);
        double memory = 0;
        (void)tool(source, test::newFile(".dll"), &memory);
        std::cout << ' ' << count << (count > 1 ? " filters " : " filter ")
                  << static_cast<int>(memory + 0.5) << ';';
    }
    std::cout << '\n';
}
Executable machineCode(const std::shared_ptr<const cyal::Program>& program) {
    std::string error;
    const auto code = cyal::native::generate(*program, error);
    auto loaded = code ? cyal::native::load(*code, error) : nullptr;
    require(loaded != nullptr, error);
    return loaded;
}
// The block that takes a new version, alone on its thread.
void replacements() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    std::cout << "\nOne block of 64 frames of machine code, in microseconds (median / longest)\n\n"
                 "| filters | values kept | usual block | same program | another program | "
                 "during the fade |\n| ---: | ---: | ---: | ---: | ---: | ---: |\n";
    for (const int count : quick ? std::vector{1} : std::vector{1, 10, 100, 1000}) {
        auto text = filters(count);
        const auto first = machineCode(compile(text));
        text.replace(text.find("* 1.0"), 5, "* 0.5");
        const auto second = machineCode(compile(text));
        const auto player = cyal::Player::create(first, "E", {{sampleRate, blockFrames, 4}});
        require(player != nullptr, "the filters cannot be prepared");
        std::vector<float> samples(blockFrames, 0.25f), result(blockFrames);
        const float* in = samples.data();
        float* out = result.data();
        const auto block = [&](Times* times) {
            const auto start = Clock::now();
            (void)player->process({&in, 1}, {&out, 1}, blockFrames, {});
            if (times)
                times->all.push_back(since(start) * 1000);
        };
        Times usual, same, other, fade;
        std::uint64_t revision = 0;
        for (int i = 0; i < (quick ? 2 : 300); ++i) {
            const auto& present = i % 2 ? second : first;
            const auto& following = i % 2 ? first : second;
            for (int k = 0; k < 4; ++k)
                block(k ? &usual : nullptr);
            (void)player->publish(present, ++revision);
            block(&same);
            (void)player->publish(following, ++revision);
            block(&other);
            for (int k = 0; k < 16; ++k) // 20 ms in all.
                block(k < 13 ? &fade : nullptr);
        }
        std::cout << "| " << count << " | " << first->table().entries[0]->fieldCount << " | "
                  << usual.text() << " | " << same.text() << " | " << other.text() << " | "
                  << fade.text() << " |\n"
                  << std::flush;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
}
// Callbacks at the pace of a sound card, alone and while other programs are edited and compiled.
void pressure(const Subject& subject) {
    std::cout
        << "\nCallbacks of 64 frames, 16 programs of 10 filters, 1333 microseconds at most\n\n"
           "| meanwhile | callbacks | median, us | 99.9 %, us | longest, us | late |\n"
           "| --- | ---: | ---: | ---: | ---: | ---: |\n";
    const auto original = compile(subject.text);
    const auto& entry = entryOf(*original, subject.entry);
    const auto length = std::chrono::milliseconds(quick ? 100 : 6000);
    const auto report = [](const char* name, Times& times) {
        char line[160];
        const auto late =
            std::count_if(times.all.begin(), times.all.end(), [](double t) { return t > 1333; });
        std::snprintf(line, sizeof line, "| %s | %zu | %.1f | %.1f | %.1f | %d |\n", name,
                      times.all.size(), times.at(0.5), times.at(0.999), times.at(1),
                      static_cast<int>(late));
        std::cout << line << std::flush;
    };
    std::vector<std::unique_ptr<cyal::Player>> players;
    std::vector<cyal::Player*> list;
    for (int i = 0; i < 16; ++i) {
        players.push_back(cyal::Player::create(machineCode(original), subject.entry,
                                               {{sampleRate, blockFrames, 4}}));
        list.push_back(players.back().get());
    }
    {
        Audio audio(list, entry);
        std::this_thread::sleep_for(length);
        audio.stop();
        report("nothing", audio.times);
    }
    cyal::Builder builder(options(test::newFile("-cache")));
    Audio audio(list, entry);
    std::uint64_t revision = 0;
    int edits = 0;
    const auto end = Clock::now() + length;
    while (Clock::now() <
           end) { // As fast as two compilers can follow, on one player after the other.
        const auto track = static_cast<std::uint64_t>(edits) % 16;
        const auto program = compile(subject.edited(10000 + edits++));
        (void)list[track]->publish(program, ++revision);
        builder.request(track, revision, program);
        while (const auto build = builder.next())
            (void)list[build->document]->publish(build->executable, build->revision);
        std::this_thread::sleep_for(std::chrono::milliseconds(140));
    }
    audio.stop();
    report("edits, compilations and fades", audio.times);
    const auto counters = builder.counters();
    std::cout << '\n'
              << edits << " edits, " << counters.compiled << " compilations finished, "
              << counters.stopped << " interrupted, " << counters.failed << " failed\n";
    require(counters.failed == 0, "a compilation failed");
}
int run() {
    const auto example = [](const char* name) {
        return read(std::filesystem::path(CYAL_EXAMPLES) / name);
    };
    const Subject gain{"Trim", "Trim", example("Trim.cyal"), "x * gain;", "x * gain * 0.", ";"};
    const Subject voice{
        "ReferenceVoice", "ReferenceVoice", example("ReferenceVoice.cyal"), "0.25 * level", "0.",
        " * level"};
    const auto chain = [](int count) {
        return Subject{
            std::to_string(count) + " filters", "E", filters(count), "* 1.0", "* 0.", ""};
    };
    delays(quick ? std::vector{gain} : std::vector{gain, voice, chain(100), chain(1000)});
    loading(voice);
    replacements();
    pressure(chain(10));
    return 0;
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
