#pragma once
#include "Test.h"
#include "Words.h"
#include "cyal/CyAL.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
namespace test {
inline std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}
inline std::string trimText() {
    return readFile(std::filesystem::path(CYAL_EXAMPLES) / "Trim.cyal");
}
inline std::string replaced(std::string text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    CHECK(at != std::string::npos);
    CHECK(text.find(from, at + 1) == std::string::npos); // Only one place can be meant.
    return at == std::string::npos ? text : text.replace(at, from.size(), to);
}
// It may import the modules of the examples.
inline std::shared_ptr<const cyal::Program> valid(const std::string& text) {
    static const auto examples = cyal::Library({CYAL_EXAMPLES}).finder();
    const cyal::SourceFile source("test.cyal", text);
    auto result = cyal::compile(source, nullptr, examples);
    for (const auto& d : result.diagnostics)
        if (d.severity == cyal::Severity::error)
            std::cerr << cyal::format(source, d, result.imported);
    CHECK(result.program != nullptr);
    return result.program;
}
// A stereo effect made of one sample body.
inline std::string stereo(const std::string& body, const std::string& declarations = {}) {
    return "module test;\npub effect E {\n    in audio<2> x;\n    out audio<2> y;\n    " +
           declarations + "\n    sample { " + body + " }\n}\n";
}
// By the evaluator. With LLVM, the JIT has to give the same samples.
cyal::Rendering run(const std::string& text, const std::vector<std::vector<float>>& inputs,
                    std::span<const cyal::ParameterEvent> events = {}, std::uint32_t block = 64,
                    std::string_view entry = "E");
// The program gives this error at this text, which appears once or is the last one written.
inline void refused(const std::string& text, cyal::DiagnosticCode code, std::string_view where,
                    const char* file, int line) {
    const cyal::SourceFile source("test.cyal", text);
    const auto result = cyal::compile(source);
    CHECK(result.program == nullptr);
    CHECK(std::any_of(std::begin(cyal::diagnosticCodes), std::end(cyal::diagnosticCodes),
                      [&](const auto& known) { return known.code == code; }));
    for (const auto& d : result.diagnostics)
        if (d.severity == cyal::Severity::error && d.code == code && source.slice(d.span) == where)
            return;
    std::string message = "expected error " + std::to_string(static_cast<int>(code)) + " at '" +
                          std::string(where) + "', got:\n";
    for (const auto& d : result.diagnostics)
        message += cyal::format(source, d);
    fail(file, line, message);
}
} // namespace test
#define REFUSED(text, code, where) test::refused(text, code, where, __FILE__, __LINE__)
