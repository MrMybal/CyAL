#pragma once
#include "cyal/Program.h"
#include "semantics/Analyzer.h"
#include "syntax/Parser.h"
#include <deque>
#include <string>
#include <vector>
namespace cyal {
// The files of a program: the text compiled, then those that it imports.
struct LoadedFiles {
    std::vector<std::shared_ptr<const SourceFile>> imported;
    std::vector<std::string> modules; // The same ones, as they are asked for.
    std::deque<syntax::File> files;   // The first one is the text compiled.
    std::vector<Unit> units;          // Each one after those that it imports.
};
// Reads everything, or reports what is wrong: a file missing, a circle, a text that is not one.
void load(const SourceFile&, const Finder&, LoadedFiles&, std::vector<Diagnostic>&);
// Tells the files that import a wrong one, at the import.
void blameImports(const LoadedFiles&, std::vector<Diagnostic>&);
} // namespace cyal
