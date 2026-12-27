#include "Engines.h"
#include "Files.h"
#include "Threads.h"
#include "cyal/Native.h"
#include "runtime/Runtime.h"
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
using namespace cyal;
extern "C" double cyal_exp(double);
extern "C" double cyal_sin(double);
extern "C" double cyal_cos(double);
namespace {
const char* const examples[] = {"Trim.cyal", "ReferenceVoice.cyal"};
std::string example(const char* name) {
    return test::readFile(std::filesystem::path(CYAL_EXAMPLES) / name);
}
std::shared_ptr<const native::ObjectCode> object(const std::string& text) {
    std::string error;
    auto result = native::generate(*test::valid(text), error);
    CHECK_EQUAL(error, "");
    return result;
}
std::filesystem::path module(const native::ObjectCode& code) {
    const auto path = test::newFile(".dll");
    std::string error;
    CHECK(native::link(code, path, error));
    CHECK_EQUAL(error, "");
    return path;
}
template <class T> T at(const std::string& bytes, std::size_t offset) {
    T value{};
    CHECK(offset + sizeof value <= bytes.size());
    if (offset + sizeof value <= bytes.size())
        std::memcpy(&value, bytes.data() + offset, sizeof value);
    return value;
}
// Everything a host reads, as text.
std::string describe(const CyalModule& m) {
    std::string text = std::string(m.name) + ' ' + std::to_string(m.abi) + '\n';
    const auto add = [&](const auto&... items) {
        const auto one = [&](const auto& item) {
            if constexpr (std::is_arithmetic_v<std::decay_t<decltype(item)>>)
                text += std::to_string(item) + ' ';
            else
                text += std::string(item) + ' ';
        };
        (one(items), ...);
        text += '\n';
    };
    for (std::uint32_t i = 0; i < m.entryCount; ++i) {
        const auto& e = *m.entries[i];
        add(e.size, e.name, e.path, e.role, e.flags, e.requirements, e.inputPorts, e.outputPorts,
            e.inputChannels, e.outputChannels, e.midiInputs, e.midiOutputs, e.midiKinds,
            e.voicesCount, e.valueCount, e.memorySize, e.memoryAlignment);
        for (std::uint32_t k = 0; k < e.portCount; ++k) {
            const auto& p = *e.ports[k];
            add(p.size, p.name, p.id, p.isOutput, p.kind, p.channels, p.flags,
                p.format ? p.format : "none");
        }
        for (std::uint32_t k = 0; k < e.parameterCount; ++k) {
            const auto& p = *e.parameters[k];
            add(p.size, p.name, p.id, p.type, p.flags, p.unit, p.group, p.unitText, p.initial,
                p.minimum, p.maximum, p.step, p.smoothing);
            for (std::uint32_t c = 0; c < p.choiceCount; ++c)
                add(p.choices[c]->size, p.choices[c]->name, p.choices[c]->id);
        }
        for (std::uint32_t k = 0; k < e.controlCount; ++k)
            add(e.controls[k]->size, e.controls[k]->name, e.controls[k]->id);
        for (std::uint32_t k = 0; k < e.fieldCount; ++k)
            add(e.fields[k]->size, e.fields[k]->copies, e.fields[k]->path, e.fields[k]->format);
        for (std::uint32_t k = 0; k < e.bufferCount; ++k)
            add(e.buffers[k]->size, e.buffers[k]->kind, e.buffers[k]->type, e.buffers[k]->copies,
                e.buffers[k]->path);
        for (std::uint32_t k = 0; k < e.voicesCount; ++k)
            add(e.voices[k]->size, e.voices[k]->most, e.voices[k]->midiInput, e.voices[k]->name,
                e.voices[k]->path);
    }
    return text;
}
std::int64_t distance(double a, double b) { // In representable values.
    if (std::isnan(a) || std::isnan(b))
        return std::isnan(a) && std::isnan(b) ? 0 : std::numeric_limits<std::int64_t>::max();
    const auto order = [](double x) {
        const auto bits = std::bit_cast<std::int64_t>(x);
        return bits < 0 ? std::numeric_limits<std::int64_t>::min() - bits : bits;
    };
    return std::abs(order(a) - order(b));
}
// Many filters in a row, with one published setting each.
std::string longChain(int nodes) {
    std::string text = "module t; import cy.dsp.{BiquadCell, PreparedBiquad};\n"
                       "processor F { in audio<1> x; out audio<1> y; param float g = 0.5 id(\"g\");"
                       " state BiquadCell f; state double s = 0.0; const PreparedBiquad c ="
                       " PreparedBiquad.lowPass(sampleRate, 2400.0, 0.9); event g { s += g; }"
                       " sample { s = s * 0.5 + x; if (s > 1.0) { s = 1.0; }"
                       " y = f.next(c, x * g) + float(s); } }\n"
                       "pub effect E { in audio<1> x; out audio<1> y;\n";
    std::string cables = "x -> n0.x;\n";
    for (int i = 0; i < nodes; ++i) {
        const auto n = "n" + std::to_string(i);
        text += "node " + n + " = F() id(\"" + n + "\"); publish " + n + ".g as g" + n + " id(\"g" +
                n + "\");\n";
        cables += n + ".y -> " +
                  (i + 1 < nodes ? "n" + std::to_string(i + 1) + ".x;\n" : std::string("y;\n"));
    }
    return text + "graph { " + cables + "} }\n";
}
} // namespace
TEST(Native, everyEngineShowsTheSameModule) {
    for (const auto* name : examples) {
        const auto engines = test::engines(example(name));
        const auto expected = describe(engines[0].executable->table());
        for (const auto& engine : engines)
            CHECK_EQUAL(describe(engine.executable->table()), expected);
        CHECK(std::string(engines.back().executable->table().compiler).find("LLVM") !=
              std::string::npos);
    }
}
TEST(Native, aModuleNeedsNoLibraryAndShowsOneFunction) {
    for (const auto* name : examples) {
        const auto bytes = test::readFile(module(*object(example(name))));
        const auto header = at<std::uint32_t>(bytes, 0x3C);
        CHECK(bytes.substr(header, 4) == std::string("PE\0\0", 4));
        const auto directory = [&](std::size_t index) { // Address and size, in a 64-bit image.
            return at<std::uint64_t>(bytes, header + 24 + 112 + 8 * index);
        };
        CHECK(directory(0) != 0);       // Exports.
        CHECK_EQUAL(directory(1), 0u);  // Imports.
        CHECK_EQUAL(directory(13), 0u); // Imports loaded later.
        CHECK(directory(3) != 0);       // Unwinding, for debuggers.
        CHECK(directory(5) != 0);       // It can be loaded anywhere.
        CHECK(bytes.size() < 48 * 1024);
    }
}
TEST(Native, theSameProgramGivesTheSameFile) {
    const auto text = example("ReferenceVoice.cyal");
    const auto first = object(text), second = object(text);
    CHECK(first->bytes == second->bytes);
    // Written twice in the same place: the file knows its own name.
    const auto path = module(*first);
    const auto bytes = test::readFile(path);
    std::string error;
    CHECK(native::link(*second, path, error));
    CHECK(test::readFile(path) == bytes);
    CHECK(object(test::replaced(text,
                                "2400.0, 0.9);\n    const PreparedExponentialAdsr shape =\n"
                                "        PreparedExponentialAdsr.timeConstants(sampleRate, 1",
                                "2500.0, 0.9);\n    const PreparedExponentialAdsr shape =\n"
                                "        PreparedExponentialAdsr.timeConstants(sampleRate, 1"))
              ->bytes != first->bytes);
}
TEST(Native, noCallRemainsInTheLoop) {
    // What the processor really runs, read by the disassembler of LLVM.
    const auto code = object(example("ReferenceVoice.cyal"));
    const auto path = test::newFile(".obj");
    std::ofstream(path, std::ios::binary)
        .write(code->bytes.data(), static_cast<std::streamsize>(code->bytes.size()));
    for (const std::string entry : {"ReferenceVoice", "SteppedVoice"}) {
        const auto command = "\"\"" CYAL_LLVM_FOLDER "/llvm-objdump.exe\" -d --no-show-raw-insn"
                             " --disassemble-symbols=" +
                             entry + ".render \"" + path.string() + "\"\"";
        std::string text;
        if (auto* output = _popen(command.c_str(), "r")) {
            char part[512];
            while (std::fgets(part, sizeof part, output))
                text += part;
            CHECK_EQUAL(_pclose(output), 0);
        }
        CHECK(text.find("mulss") != std::string::npos);
        CHECK(text.find("retq") != std::string::npos);
        CHECK(text.find("call") == std::string::npos);
        CHECK(text.find("ldmxcsr") == std::string::npos); // The mode of the host stays.
    }
}
TEST(Native, onlyItsOwnInterfaceNumber) {
    const auto handle = LoadLibraryW(module(*object(example("Trim.cyal"))).c_str());
    CHECK(handle != nullptr);
    if (!handle)
        return;
    const auto function = reinterpret_cast<CyalModuleFunction>(
        reinterpret_cast<void*>(GetProcAddress(handle, CYAL_MODULE_FUNCTION)));
    CHECK(function != nullptr && function(CYAL_MODULE_ABI) != nullptr);
    CHECK(function(CYAL_MODULE_ABI + 1) == nullptr);
    CHECK(function(0) == nullptr);
    FreeLibrary(handle);
}
TEST(Native, wrongFilesAreExplained) {
    std::string error;
    CHECK(loadModule(test::newFile(".dll"), error) == nullptr);
    CHECK(error.find("126") != std::string::npos); // Not found.
    const auto text = test::newFile(".dll");
    std::ofstream(text) << "not a module";
    CHECK(loadModule(text, error) == nullptr);
    CHECK(error.find("193") != std::string::npos); // Not a program.
    CHECK(loadModule("C:/Windows/System32/version.dll", error) == nullptr);
    CHECK(error.find("not a CyAL module") != std::string::npos);
    const auto code = object(example("Trim.cyal"));
    error.clear();
    CHECK(!native::link(*code, test::newFile("") / "missing" / "module.dll", error));
    CHECK(!error.empty());
    // A damaged object ends in a message, not in a crash.
    auto damaged = *code;
    damaged.bytes.resize(100);
    error.clear();
    CHECK(native::load(damaged, error) == nullptr);
    CHECK(!error.empty());
    error.clear();
    CHECK(!native::link(damaged, test::newFile(".dll"), error));
    CHECK(!error.empty());
}
TEST(Native, aModuleInUseIsNotReplaced) {
    const auto code = object(example("Trim.cyal"));
    const auto path = module(*code);
    const auto before = test::readFile(path);
    std::string error;
    {
        const auto loaded = loadModule(path, error);
        CHECK(loaded != nullptr);
        CHECK(!native::link(*object(example("ReferenceVoice.cyal")), path, error));
        CHECK(error.find("using it") != std::string::npos);
        CHECK(test::readFile(path) == before);
    }
    CHECK(native::link(*object(example("ReferenceVoice.cyal")), path, error));
    CHECK(test::readFile(path) != before);
    // Nothing else stays in the folder.
    for (const auto& file : std::filesystem::directory_iterator(path.parent_path()))
        CHECK(!file.is_directory());
}
TEST(Native, anInstanceKeepsItsCode) {
    for (auto& engine : test::engines(example("Trim.cyal"))) {
        const auto instance = engine.instance("Trim");
        const std::weak_ptr<const Executable> watched = engine.executable;
        engine.executable.reset();
        if (engine.name != "evaluator")
            CHECK(!watched.expired());
        const auto result = render(*instance, {{1.f, 2.f}, {3.f, 4.f}}, 2, {}, 2);
        CHECK(result.outputs == (std::vector<std::vector<float>>{{0.5f, 1.f}, {1.5f, 2.f}}));
    }
}
TEST(Native, manyModulesComeAndGo) {
    const auto code = object(example("Trim.cyal"));
    std::string error;
    std::vector<std::shared_ptr<const Executable>> kept;
    for (int i = 0; i < 200; ++i) {
        auto loaded = native::load(*code, error);
        CHECK(loaded != nullptr);
        if (i % 10 == 0)
            kept.push_back(std::move(loaded));
    }
    for (const auto& executable : kept)
        CHECK(render(*Instance::create(executable, "Trim"), {{2.f}, {4.f}}, 1, {}, 1).outputs ==
              (std::vector<std::vector<float>>{{1.f}, {2.f}}));
}
TEST(Native, codeInMemoryIsProtected) {
    std::string error;
    const auto jit = native::load(*object(example("ReferenceVoice.cyal")), error);
    CHECK(jit != nullptr);
    const auto protection = [](const void* address) {
        MEMORY_BASIC_INFORMATION information{};
        CHECK(VirtualQuery(address, &information, sizeof information) != 0);
        return information.Protect;
    };
    const auto* entry = jit->table().entries[0];
    const auto code = reinterpret_cast<const void*>(entry->process);
    CHECK_EQUAL(protection(code), static_cast<DWORD>(PAGE_EXECUTE_READ));
    CHECK_EQUAL(protection(entry), static_cast<DWORD>(PAGE_READONLY));
    // Windows can walk the stack through it, for a debugger or a crash report.
    const auto known = [](const void* function) {
        DWORD64 base = 0;
        return RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(function), &base, nullptr);
    };
    CHECK(known(code) != nullptr);
    CHECK(known(reinterpret_cast<const void*>(
              reinterpret_cast<const runtime::Entry*>(entry)->stages[0])) != nullptr);
}
TEST(Native, bigProgramsAreCutIntoParts) {
    // Whole, in a few parts, and in many, with the small stack of some audio threads.
    for (const int nodes : {20, 120, 1500}) {
        const auto text = longChain(nodes);
        const auto program = test::valid(text);
        const auto code = object(text);
        CHECK(code->calls.empty());
        std::string error;
        const auto jit = native::load(*code, error);
        std::vector<std::vector<float>> in{{1.f, 0.f, -1.f, 0.5f, 0.25f, 2.f}};
        const ParameterEvent events[] = {
            {1, 0, 0.75}, {2, static_cast<std::uint32_t>(nodes - 1), 2}, {2, 7, 0.1}};
        std::vector<float> outputs[2];
        std::unique_ptr<Instance> instances[] = {Instance::create(program, "E"),
                                                 Instance::create(jit, "E")};
        for (int i = 0; i < 2; ++i) {
            outputs[i].resize(6);
            CHECK(instances[i]->prepare({48000, 6, 3}));
            test::onSmallStack(128, [&] {
                const float* x = in[0].data();
                float* y = outputs[i].data();
                CHECK(instances[i]->process({&x, 1}, {&y, 1}, 6, events).status ==
                      ProcessStatus::ok);
            });
        }
        CHECK(outputs[0] == outputs[1]);
        CHECK(outputs[0][5] != 0);
        CHECK(test::same(instances[0]->saveState(), instances[1]->saveState()));
    }
}
TEST(Native, manyImportedFunctionsAreCutAsWell) {
    // Each one is a single operation of the program, and many instructions.
    std::string nodes, cables, before = "x";
    for (int i = 0; i < 1000; ++i) {
        const auto name = "f" + std::to_string(i);
        nodes += "node " + name + " = F(); ";
        cables += before + " -> " + name + ".x; ";
        before = name + ".y";
    }
    const auto start = test::workSeconds();
    const auto code = object("module t; import cy.dsp.{BiquadCell, PreparedBiquad};\n"
                             "processor F { in audio<1> x; out audio<1> y; state BiquadCell f;"
                             " const PreparedBiquad p = PreparedBiquad.lowPass(sampleRate, 5000.0,"
                             " 0.7); sample { y = f.next(p, x); } }\n"
                             "pub effect E { in audio<1> x; out audio<1> y; " +
                             nodes + "graph { " + cables + before + " -> y; } }");
    // Half a second, and 14 as a single function. The sanitizer takes 6 on a quiet machine.
#ifdef __SANITIZE_ADDRESS__
    constexpr double most = 30;
#else
    constexpr double most = 8;
#endif
    CHECK(test::workSeconds() - start < most);
    CHECK(code->calls.empty());
}
TEST(Native, theManifestDescribesTheFile) {
    const auto program = test::valid(example("Trim.cyal"));
    const auto text = native::manifest(*program, "folder/Trim.dll");
    for (const auto* part :
         {"\"library\": \"Trim.dll\"", "\"abi\": 5", "\"function\": \"cyal_module\"",
          "\"target\": \"x86_64-pc-windows-msvc\"", "\"module\": \"demo.level\"",
          "\"primitives\": \"CyDSP " CYAL_CYDSP_VERSION "\"", "\"id\": \"amount\""})
        CHECK(text.find(part) != std::string::npos);
    CHECK(text.find("folder") == std::string::npos);
}
TEST(Native, elementaryFunctions) {
    // At most one representable value away from the functions of the C++ library.
    std::int64_t furthest[3] = {};
    for (int i = -400000; i <= 400000; ++i) {
        const double x = i * 0.0017735, angle = i * 0.0000157;
        furthest[0] = std::max(furthest[0], distance(cyal_exp(x), std::exp(x)));
        furthest[1] = std::max(furthest[1], distance(cyal_sin(angle), std::sin(angle)));
        furthest[2] = std::max(furthest[2], distance(cyal_cos(angle), std::cos(angle)));
    }
    for (const auto most : furthest)
        CHECK(most <= 1);
    constexpr auto infinity = std::numeric_limits<double>::infinity();
    CHECK_EQUAL(cyal_exp(0), 1.0);
    CHECK_EQUAL(cyal_exp(-infinity), 0.0);
    CHECK_EQUAL(cyal_exp(infinity), infinity);
    CHECK_EQUAL(cyal_exp(709.8), infinity);
    CHECK(cyal_exp(709.7) < infinity);
    CHECK(cyal_exp(-745) > 0);
    CHECK_EQUAL(cyal_exp(-746), 0.0);
    CHECK(std::isnan(cyal_exp(std::numeric_limits<double>::quiet_NaN())));
    CHECK_EQUAL(cyal_sin(0), 0.0);
    CHECK_EQUAL(cyal_cos(0), 1.0);
}
