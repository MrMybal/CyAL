#include "Engines.h"
#include <bit>
#include <tuple>
#ifdef CYAL_NATIVE
#include "Files.h"
#include "cyal/Native.h"
#endif
using namespace cyal;
namespace test {
namespace {
template <class Bits, class T> bool sameBits(T a, T b) {
    return std::bit_cast<Bits>(a) == std::bit_cast<Bits>(b) || (a != a && b != b);
}
} // namespace
bool same(const Action& a, const Action& b) {
    const auto all = [](const Action& x) {
        return std::tie(x.frame, x.kind, x.port, x.channel, x.cause, x.index, x.handled);
    };
    return all(a) == all(b) && sameBits<std::uint64_t>(a.number, b.number) &&
           sameBits<std::uint64_t>(a.value, b.value);
}
bool same(std::span<const Action> a, std::span<const Action> b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const Action& x, const Action& y) { return same(x, y); });
}
bool same(const Rendering& a, const Rendering& b) {
    return a.result == b.result && same(a.actions, b.actions) &&
           std::equal(a.outputs.begin(), a.outputs.end(), b.outputs.begin(), b.outputs.end(),
                      [](const auto& x, const auto& y) {
                          return std::equal(x.begin(), x.end(), y.begin(), y.end(),
                                            sameBits<std::uint32_t, float>);
                      });
}
bool same(const SavedState& a, const SavedState& b) {
    const auto glide = [](const CyalGlide& x, const CyalGlide& y) {
        return x.from == y.from && x.to == y.to && x.length == y.length && x.elapsed == y.elapsed;
    };
    return std::equal(a.settings.begin(), a.settings.end(), b.settings.begin(), b.settings.end(),
                      [&](const auto& x, const auto& y) {
                          return x.id == y.id && glide(x.setting.base, y.setting.base) &&
                                 glide(x.setting.modulation, y.setting.modulation);
                      }) &&
           std::equal(a.values.begin(), a.values.end(), b.values.begin(), b.values.end(),
                      [](const auto& x, const auto& y) {
                          return x.path == y.path && x.format == y.format &&
                                 std::equal(x.values.begin(), x.values.end(), y.values.begin(),
                                            y.values.end(), sameBits<std::uint64_t, double>);
                      }) &&
           std::equal(a.buffers.begin(), a.buffers.end(), b.buffers.begin(), b.buffers.end(),
                      [](const auto& x, const auto& y) {
                          return x.path == y.path && x.array == y.array && x.type == y.type &&
                                 std::equal(x.values.begin(), x.values.end(), y.values.begin(),
                                            y.values.end(), sameBits<std::uint64_t, double>);
                      });
}
Rendering everywhere(const std::string& text, const std::vector<std::vector<float>>& inputs,
                     std::uint32_t frames, const BlockEvents& events, RenderOptions options,
                     std::string_view entry) {
    return everywhere(valid(text), inputs, frames, events, options, entry);
}
Rendering everywhere(const std::shared_ptr<const Program>& program,
                     const std::vector<std::vector<float>>& inputs, std::uint32_t frames,
                     const BlockEvents& events, RenderOptions options, std::string_view entry) {
    Rendering expected;
    for (const auto& engine : engines(program)) {
        for (const std::uint32_t block : {frames, 1u, 5u, 64u}) {
            const auto instance = engine.instance(entry); // With the initial values.
            if (!instance)
                return expected;
            options.blockFrames = block;
            auto result = renderEvents(*instance, inputs, frames, events, options);
            if (expected.outputs.empty())
                expected = result;
            CHECK_EQUAL(static_cast<int>(result.result.status), 0);
            CHECK(same(result, expected));
        }
    }
    return expected;
}
Rendering run(const std::string& text, const std::vector<std::vector<float>>& inputs,
              std::span<const ParameterEvent> events, std::uint32_t block, std::string_view entry) {
    const auto frames = inputs.empty() ? 1u : static_cast<std::uint32_t>(inputs[0].size());
    const auto with = [&](std::shared_ptr<const Executable> executable) {
        const auto instance = Instance::create(std::move(executable), entry);
        CHECK(instance != nullptr);
        return instance ? render(*instance, inputs, frames, events, block) : Rendering{};
    };
    const auto program = valid(text);
    const auto result = with(program);
    CHECK_EQUAL(static_cast<int>(result.result.status), 0);
#ifdef CYAL_NATIVE
    std::string error;
    const auto code = program ? native::generate(*program, error) : nullptr;
    CHECK(code && same(with(native::load(*code, error)), result));
#endif
    return result;
}
std::vector<Engine> engines(const std::shared_ptr<const Program>& program) {
    std::vector<Engine> all{{"evaluator", program}};
#ifdef CYAL_NATIVE
    if (!program)
        return all;
    std::string error;
    if (const auto code = native::generate(*program, error)) {
        for (const auto& call : code->calls)
            CHECK_EQUAL(call, "nothing left to call");
        all.push_back({"jit", native::load(*code, error)});
        const auto path = newFile(".dll");
        if (native::link(*code, path, error))
            all.push_back({"module", loadModule(path, error)});
    }
    if (!error.empty())
        std::cerr << error << '\n';
    CHECK(all.size() == 3 && all[1].executable && all[2].executable);
    std::erase_if(all, [](const Engine& e) { return !e.executable; });
#endif
    return all;
}
} // namespace test
