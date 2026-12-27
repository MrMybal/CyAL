#include "Engines.h"
#include "Files.h"
#include "cyal/Native.h"
#include <atomic>
#include <functional>
#include <set>
#include <thread>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// Programs compiled by other processes, and kept from one session to the next.
using namespace cyal;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
using Signal = std::vector<float>;
constexpr auto patience = 180s; // Never reached, but on a machine in trouble.
#ifdef __SANITIZE_ADDRESS__
constexpr std::uint64_t compilerBytes = 16ull << 30; // Its shadow memory.
#else
constexpr std::uint64_t compilerBytes = 2ull << 30;
#endif
fs::path newFolder() {
    auto path = test::newFile("-cache");
    path += fs::path(u8" d\u2019\u00e9t\u00e9"); // As in the folders of people.
    return path;
}
BuilderOptions options(const fs::path& cache, const fs::path& compiler = CYAL_TOOL) {
    BuilderOptions o;
    o.compiler = compiler;
    o.cache = cache;
    o.quiet = 0ms;
    o.timeout = 150s; // The sanitizer on a busy machine exceeds the 30 seconds of a user.
    o.compilerBytes = compilerBytes;
    return o;
}
BuilderOptions faulty(const char* fault, const fs::path& cache = newFolder()) {
    SetEnvironmentVariableA("CYAL_TEST_FAULT", fault);
    return options(cache, CYAL_FAULTY);
}
std::shared_ptr<const Program> gain(const std::string& value) {
    return test::valid(test::stereo("y = x * " + value + ";"));
}
Build one(Builder& builder, const std::shared_ptr<const Program>& program,
          std::uint64_t revision = 1) {
    builder.request(1, revision, program);
    auto build = builder.next(patience);
    CHECK(build.has_value());
    if (!build)
        return {};
    CHECK_EQUAL(build->document, 1u);
    CHECK_EQUAL(build->revision, revision);
    CHECK_EQUAL(build->executable == nullptr, !build->error.empty());
    return std::move(*build);
}
Build good(Builder& builder, const std::shared_ptr<const Program>& program) {
    auto build = one(builder, program);
    CHECK_EQUAL(build.error, "");
    if (build.executable) {
        const std::vector<Signal> in(2, Signal{0.25f, -1.f, 3.f});
        const auto sound = [&](std::shared_ptr<const Executable> e) {
            return render(*Instance::create(std::move(e), "E"), in, 3, {}, 3);
        };
        CHECK(test::same(sound(build.executable), sound(program)));
        CHECK(std::string(build.executable->table().compiler).find("LLVM") != std::string::npos);
    }
    return build;
}
std::vector<fs::path> files(const fs::path& folder) {
    std::vector<fs::path> all;
    for (const auto& item : fs::directory_iterator(folder))
        all.push_back(item.path());
    return all;
}
bool ends(const std::function<bool()>& condition) {
    const auto end = std::chrono::steady_clock::now() + patience;
    while (!condition())
        if (std::chrono::steady_clock::now() > end)
            return false;
        else
            std::this_thread::sleep_for(2ms);
    return true;
}
// The processes that signed the file, still running or not.
std::vector<DWORD> signatures(const fs::path& path) {
    std::ifstream file(path);
    std::vector<DWORD> all;
    for (DWORD id = 0; file >> id;)
        all.push_back(id);
    return all;
}
bool runs(DWORD id) {
    const auto process = OpenProcess(SYNCHRONIZE, FALSE, id);
    if (!process)
        return false;
    const bool result = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return result;
}
fs::path signHere() {
    const auto path = test::newFile(".txt");
    SetEnvironmentVariableA("CYAL_TEST_SIGN", path.string().c_str());
    return path;
}
} // namespace

TEST(Builder, compilesInAnotherProcess) {
    const auto cache = newFolder();
    Builder builder(options(cache));
    CHECK(!builder.next());
    const auto build = good(builder, gain("0.5"));
    CHECK(!build.fromCache);
    CHECK(build.time > 1ms);
    CHECK_EQUAL(builder.counters().compiled, 1u);
    CHECK_EQUAL(files(cache).size(), 1u); // The module, and no trace of the work.
    CHECK(!builder.next());
}
TEST(Builder, theCompilerReadsTheSameProgram) {
    // It receives the text without its spaces and comments.
    for (const auto* name : {"Trim.cyal", "ReferenceVoice.cyal"}) {
        const auto program = test::valid(test::readFile(fs::path(CYAL_EXAMPLES) / name));
        const auto again = test::valid(program->code());
        CHECK_EQUAL(toJson(*again), toJson(*program));
        CHECK_EQUAL(std::string(again->table().source), program->table().source);
        Builder builder(options(newFolder()));
        CHECK_EQUAL(one(builder, program).error, "");
    }
}
TEST(Builder, theCompilerReadsTheImportedFiles) {
    const std::string first = "module a;\npub float f(float v) { return v * K; }\n",
                      second =
                          "module b.c;\nimport a.f;\npub float g(float v) { return f(v) + 1.0; }\n",
                      text = "module t;\nimport b.c.g;\npub processor E { in audio<1> x; "
                             "out audio<1> y; sample { y = g(x); } }\n";
    Builder builder(options(newFolder()));
    std::shared_ptr<const Executable> modules[2];
    for (const int k : {2, 3}) {
        const auto find = [&](std::string_view module) {
            return FoundModule{
                std::make_shared<const SourceFile>(
                    "somewhere",
                    module == "a" ? test::replaced(first, "K", std::to_string(k) + ".0") : second),
                {}};
        };
        const auto program = compile(SourceFile("test.cyal", text), nullptr, find).program;
        CHECK(program != nullptr);
        const auto build = one(builder, program);
        CHECK_EQUAL(build.error, "");
        const auto instance = Instance::create(build.executable, "E");
        CHECK(instance && render(*instance, {{1, -2}}, 2, {}, 64).outputs ==
                              (std::vector<std::vector<float>>{{k + 1.f, 1.f - 2 * k}}));
    }
    CHECK_EQUAL(builder.counters().compiled, 2u); // The text alone does not name a program.
}
TEST(Builder, aFaultyCompilerOnlyLosesItsAnswer) {
    const struct {
        const char *fault, *error;
    } cases[] = {{"crash", "stopped suddenly"},     {"abort", "stopped suddenly"},
                 {"message", "something is wrong"}, {"nothing", "made no module"},
                 {"garbage", "cannot be loaded"},   {"another", "not the same version"}};
    std::string error;
    const auto other = test::newFile(".dll");
    CHECK(native::link(*native::generate(*gain("3.0"), error), other, error));
    SetEnvironmentVariableA("CYAL_TEST_MODULE", other.string().c_str());
    for (const auto& c : cases) {
        const auto cache = newFolder();
        Builder builder(faulty(c.fault, cache));
        const auto build = one(builder, gain("0.5"));
        CHECK(!build.executable);
        if (build.error.find(c.error) == std::string::npos)
            test::fail(__FILE__, __LINE__, std::string(c.fault) + ": " + build.error);
        CHECK_EQUAL(builder.counters().failed, 1u);
        CHECK(files(cache).empty());
        // The same folder serves again with a good one.
        Builder repaired(options(cache));
        (void)good(repaired, gain("0.5"));
    }
}
TEST(Builder, aCompilerThatHangsIsStopped) {
    const auto signs = signHere();
    const auto cache = newFolder();
    auto o = faulty("hang", cache);
    o.timeout = 3000ms;
    Builder builder(o);
    const auto start = std::chrono::steady_clock::now();
    const auto build = one(builder, gain("0.5"));
    CHECK(std::chrono::steady_clock::now() - start < 10s);
    CHECK(build.error.find("3000 ms") != std::string::npos);
    const auto ids = signatures(signs);
    CHECK_EQUAL(ids.size(), 2u); // The program it had started as well.
    for (const auto id : ids)
        CHECK(!runs(id));
    CHECK(files(cache).empty());
}
TEST(Builder, aCompilerThatTakesAllTheMemoryIsStopped) {
    auto o = faulty("memory");
    o.compilerBytes = 512 << 20;
    Builder builder(o);
    const auto error = one(builder, gain("0.5")).error;
    CHECK(error.find("no memory after") != std::string::npos);
}
TEST(Builder, aNewerRevisionStopsTheOlderOne) {
    const auto signs = signHere();
    const auto cache = newFolder();
    Builder builder(faulty("hang", cache));
    builder.request(1, 1, gain("0.5"));
    CHECK(ends([&] { return signatures(signs).size() == 2; }));
    SetEnvironmentVariableA("CYAL_TEST_FAULT", "message");
    const auto start = std::chrono::steady_clock::now();
    const auto build = one(builder, gain("0.6"), 2);
    CHECK(std::chrono::steady_clock::now() - start < 10s); // Far from the limit of time.
    CHECK(build.error.find("something is wrong") != std::string::npos);
    CHECK_EQUAL(builder.counters().stopped, 1u);
    CHECK(!builder.next(50ms));
    for (const auto id : signatures(signs))
        CHECK(!runs(id));
    // Nothing more for a closed document, nor for a closed application.
    SetEnvironmentVariableA("CYAL_TEST_FAULT", "hang");
    builder.request(2, 1, gain("0.7"));
    CHECK(ends([&] { return signatures(signs).size() == 4; }));
    builder.forget(2);
    CHECK(ends([&] { return builder.counters().stopped == 2; }));
    CHECK(!builder.next(50ms));
    auto closed = std::make_unique<Builder>(faulty("hang", cache));
    closed->request(1, 1, gain("0.8"));
    CHECK(ends([&] { return signatures(signs).size() == 6; }));
    const auto closing = std::chrono::steady_clock::now();
    closed.reset();
    CHECK(std::chrono::steady_clock::now() - closing < 10s);
    for (const auto id : signatures(signs))
        CHECK(!runs(id));
    CHECK(files(cache).empty());
}
TEST(Builder, theCompilerDiesWithTheApplication) {
    const auto signs = signHere();
    HANDLE read = nullptr, write = nullptr;
    SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
    CHECK(CreatePipe(&read, &write, &inherited, 0));
    SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = read;
    PROCESS_INFORMATION host{};
    SetEnvironmentVariableA("CYAL_TEST_FAULT", "hang");
    std::wstring command;
    for (const auto& part :
         {fs::path(CYAL_DYING_HOST), fs::path(CYAL_FAULTY), test::newFile("-cache")})
        command += L'"' + part.wstring() + L"\" ";
    CHECK(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                         nullptr, &start, &host));
    CloseHandle(read);
    CHECK(ends([&] { return signatures(signs).size() == 2; }));
    for (const auto id : signatures(signs))
        CHECK(runs(id));
    DWORD written = 0, code = 0;
    CHECK(WriteFile(write, "die\n", 4, &written, nullptr));
    WaitForSingleObject(host.hProcess, INFINITE);
    GetExitCodeProcess(host.hProcess, &code);
    CHECK_EQUAL(code, 7u);
    for (const auto id : signatures(signs))
        CHECK(ends([&] { return !runs(id); }));
    for (const auto handle : {write, host.hProcess, host.hThread})
        CloseHandle(handle);
}
TEST(Builder, aBurstOfEditsIsCompiledOnce) {
    auto o = options(newFolder());
    o.quiet = 300ms;
    Builder builder(o);
    for (std::uint64_t i = 1; i <= 100; ++i)
        builder.request(1, i, gain("0." + std::to_string(i)));
    const auto build = builder.next(patience);
    CHECK(build && build->revision == 100 && build->executable);
    CHECK(!builder.next(50ms));
    CHECK_EQUAL(builder.counters().compiled, 1u);
    CHECK_EQUAL(builder.counters().stopped, 0u); // Nothing started before the end of the burst.
    // An answer that nobody took is worth nothing after another edit.
    builder.request(1, 101, gain("0.1"));
    CHECK(ends([&] { return builder.counters().compiled == 2; }));
    builder.request(1, 102, gain("0.2"));
    const auto last = builder.next(patience);
    CHECK(last && last->revision == 102);
}
TEST(Builder, aLateAnswerIsNeverGiven) {
    // Edits that arrive at any moment of the work, which is short: everything is in the cache.
    Builder builder(options(newFolder()));
    const auto first = gain("0.5"), second = gain("0.6");
    const std::vector<Build> loaded{good(builder, first), good(builder, second)};
    for (std::uint64_t i = 10; i < 1010; i += 2) {
        builder.request(1, i, first);
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(i % 200);
        while (std::chrono::steady_clock::now() < until)
            YieldProcessor();
        builder.request(1, i + 1, second);
        const auto build = builder.next(patience);
        CHECK(build && build->revision == i + 1 && build->executable == loaded[1].executable);
        CHECK(!builder.next());
    }
}
TEST(Builder, oneCompilationForTheSameProgram) {
    Builder builder(options(newFolder()));
    std::set<std::uint64_t> documents;
    for (std::uint64_t i = 1; i <= 8; ++i)
        builder.request(i, 1, gain("0.5"));
    std::set<const Executable*> modules;
    for (int i = 0; i < 8; ++i)
        if (const auto build = builder.next(patience)) {
            CHECK_EQUAL(build->error, "");
            documents.insert(build->document);
            modules.insert(build->executable.get());
        }
    CHECK_EQUAL(documents.size(), 8u);
    CHECK_EQUAL(builder.counters().compiled, 1u);
    CHECK_EQUAL(builder.counters().fromCache, 7u);
    // Asked again while it is being made: the answer is for the latest revision.
    const auto program = gain("0.6");
    builder.request(1, 2, program);
    builder.request(1, 3, program);
    std::this_thread::sleep_for(20ms);
    builder.request(1, 4, program);
    const auto build = builder.next(patience);
    CHECK(build && build->revision == 4 && build->executable);
    CHECK(!builder.next(50ms));
    CHECK_EQUAL(builder.counters().stopped, 0u);
}

TEST(Cache, survivesTheApplication) {
    const auto cache = newFolder();
    const auto text = test::stereo("y = x * 0.5;");
    {
        Builder builder(options(cache));
        CHECK(!good(builder, test::valid(text)).fromCache);
        CHECK(good(builder, test::valid(text)).fromCache); // Still loaded.
    }
    Builder builder(options(cache));
    // Neither comments nor spaces count: they change nothing to hear.
    CHECK(good(builder, test::valid("// A note\n" + test::replaced(text, "* 0.5", "*   0.5")))
              .fromCache);
    CHECK_EQUAL(builder.counters().compiled, 0u);
    CHECK(!good(builder, gain("0.6")).fromCache);
}
TEST(Cache, worksWithoutTheCompiler) {
    const auto cache = newFolder();
    {
        Builder builder(options(cache));
        (void)good(builder, gain("0.5"));
    }
    for (const auto& missing : {fs::path(), cache / "missing.exe"}) {
        Builder builder(options(cache, missing));
        CHECK(good(builder, gain("0.5")).fromCache);
        const auto unknown = one(builder, gain("0.6"));
        CHECK(!unknown.executable);
        CHECK(unknown.error.find("compiler is missing") != std::string::npos);
    }
}
TEST(Cache, followsTheCompiler) {
    // Another build of the compiler, with other primitives inside for example.
    const auto cache = newFolder(), folder = newFolder(), compiler = folder / "cyalc.exe";
    fs::create_directories(folder);
    fs::copy_file(CYAL_TOOL, compiler);
    const auto change = [&] {
        CHECK(ends([&] { // An antivirus may be reading it.
            std::ofstream file(compiler, std::ios::binary | std::ios::app);
            file << '\0';
            return file.good();
        }));
    };
    Builder builder(options(cache, compiler));
    CHECK(!good(builder, gain("0.5")).fromCache);
    CHECK(good(builder, gain("0.5")).fromCache);
    change(); // While the application runs.
    CHECK(!good(builder, gain("0.5")).fromCache);
    CHECK_EQUAL(files(cache).size(), 2u);
    CHECK(ends([&] {
        std::error_code inUse;
        return fs::remove(compiler, inUse);
    }));
    CHECK(good(builder, gain("0.5")).fromCache); // Either one gives the same samples.
}
TEST(Cache, refusesDamagedFiles) {
    const auto cache = newFolder();
    fs::path other;
    {
        Builder builder(options(cache));
        (void)good(builder, gain("0.7"));
        other = files(cache).at(0);
        (void)good(builder, gain("0.5"));
    }
    auto path = files(cache).at(0);
    if (path == other)
        path = files(cache).at(1);
    const auto whole = test::readFile(path), wrong = test::readFile(other);
    const auto changed = [&](std::size_t at) {
        auto bytes = whole;
        bytes[at] = static_cast<char>(bytes[at] ^ 1);
        return bytes;
    };
    std::vector<std::string> damaged{"",
                                     whole.substr(0, 10),
                                     whole.substr(0, whole.size() / 2),
                                     wrong,
                                     whole.substr(0, whole.size() - 1),
                                     whole + "x",
                                     changed(0),
                                     changed(whole.size() / 2),
                                     changed(whole.size() - 1)};
    for (const auto& bytes : damaged) {
        {
            std::ofstream file(path, std::ios::binary);
            file << bytes;
            CHECK(file.good());
        }
        {
            // Without the compiler, it is only missing.
            Builder builder(options(cache, {}));
            CHECK(!one(builder, gain("0.5")).executable);
            CHECK_EQUAL(builder.counters().refused, 1u);
            CHECK(!fs::exists(path));
        }
        std::ofstream(path, std::ios::binary) << bytes;
        Builder builder(options(cache));
        CHECK(!good(builder, gain("0.5")).fromCache);
        CHECK_EQUAL(builder.counters().refused, 1u);
        CHECK(test::readFile(path) == whole); // The same compiler makes the same file.
    }
}
TEST(Cache, keepsItsSize) {
    const auto cache = newFolder();
    fs::create_directories(cache / "work-123-4");
    fs::create_directories(cache / "work-of-today");
    for (const auto* name : {"notes.txt", "other.dll", "work-123-4/program.cyal"})
        std::ofstream(cache / name) << std::string(100000, 'x');
    fs::last_write_time(cache / "work-123-4",
                        fs::file_time_type::clock::now() - std::chrono::hours(25));
    auto o = options(cache);
    std::uintmax_t size = 0;
    {
        Builder builder(o);
        for (const auto* value : {"0.1", "0.2", "0.3"}) {
            (void)good(builder, gain(value));
            std::this_thread::sleep_for(20ms); // Another date.
        }
        (void)good(builder, gain("0.1")); // Used again: 0.2 is now the oldest one.
        CHECK(!fs::exists(cache / "work-123-4"));
        for (const auto& file : files(cache))
            if (file.filename().string().size() == 53)
                size = std::max(size, fs::file_size(file));
    }
    CHECK(size > 1000);
    o.cacheBytes = 2 * size + 100;
    Builder builder(o);
    CHECK(good(builder, gain("0.1")).fromCache);
    CHECK(good(builder, gain("0.3")).fromCache);
    CHECK(!good(builder, gain("0.2")).fromCache);
    // What is not ours stays: three files, and two modules.
    CHECK(fs::exists(cache / "notes.txt") && fs::exists(cache / "other.dll"));
    CHECK(fs::exists(cache / "work-of-today"));
    CHECK(files(cache).size() <= 6);
}
TEST(Cache, severalApplicationsShareIt) {
    // All of them compile the same programs at the same moment.
    const auto cache = newFolder();
    const std::vector<std::shared_ptr<const Program>> programs{gain("0.5"), gain("0.6")};
    std::vector<std::unique_ptr<Builder>> builders;
    for (int i = 0; i < 4; ++i)
        builders.push_back(std::make_unique<Builder>(options(cache)));
    for (const auto& builder : builders)
        for (std::size_t i = 0; i < programs.size(); ++i)
            builder->request(i, 1, programs[i]);
    std::vector<Build> all; // Every module stays in use.
    for (const auto& builder : builders)
        for (std::size_t i = 0; i < programs.size(); ++i) {
            all.push_back(builder->next(patience).value_or(Build{}));
            CHECK_EQUAL(all.back().error, "");
            CHECK(all.back().executable != nullptr);
        }
    for (const auto& builder : builders)
        CHECK_EQUAL(builder->counters().refused, 0u);
    CHECK_EQUAL(files(cache).size(), 2u);
}
TEST(Cache, aFolderThatCannotBeWritten) {
    const auto file = test::newFile(".txt");
    std::ofstream(file) << "not a folder";
    Builder builder(options(file));
    CHECK(one(builder, gain("0.5")).error.find("cannot be written") != std::string::npos);
}
