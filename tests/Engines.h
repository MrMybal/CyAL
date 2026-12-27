#pragma once
#include "Programs.h"
// The same program run in every way this build knows. The evaluator comes first.
namespace test {
struct Engine {
    std::string name;
    std::shared_ptr<const cyal::Executable> executable;
    [[nodiscard]] std::unique_ptr<cyal::Instance> instance(std::string_view entry) const {
        auto result = cyal::Instance::create(executable, entry);
        CHECK(result != nullptr);
        return result;
    }
};
std::vector<Engine> engines(const std::shared_ptr<const cyal::Program>&);
inline std::vector<Engine> engines(const std::string& text) {
    return engines(valid(text));
}
// The same samples, the same actions and the same report, to the bit. Any NaN is equal to any other
// one: neither the language nor the processor says which one an operation gives.
bool same(const cyal::Rendering&, const cyal::Rendering&);
bool same(std::span<const cyal::Action>, std::span<const cyal::Action>);
bool same(const cyal::SavedState&, const cyal::SavedState&);
// The samples of the evaluator, which every engine has to give with every size of blocks.
cyal::Rendering everywhere(const std::string& text, const std::vector<std::vector<float>>& inputs,
                           std::uint32_t frames, const cyal::BlockEvents& events = {},
                           cyal::RenderOptions options = {}, std::string_view entry = "E");
cyal::Rendering everywhere(const std::shared_ptr<const cyal::Program>&,
                           const std::vector<std::vector<float>>& inputs, std::uint32_t frames,
                           const cyal::BlockEvents& events = {}, cyal::RenderOptions options = {},
                           std::string_view entry = "E");
} // namespace test
