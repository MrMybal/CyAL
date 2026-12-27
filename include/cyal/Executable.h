#pragma once
#include "cyal/Module.h"
#include <filesystem>
#include <memory>
#include <string>
namespace cyal {
// Something an instance can run: a Program, by the evaluator, or a module of machine code. It
// stays loaded as long as an instance uses it.
class Executable {
  public:
    virtual ~Executable() = default;
    [[nodiscard]] virtual const CyalModule& table() const noexcept = 0;
};
// Loads a module file for good: compiled for this system, with the ABI number of this version.
// Null with a reason otherwise. The file runs with the rights of the application.
[[nodiscard]] std::shared_ptr<const Executable> loadModule(const std::filesystem::path&,
                                                           std::string& error);
} // namespace cyal
