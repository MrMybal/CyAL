#include "Test.h"
#include <cstring>
#include <exception>
namespace test {
namespace {
int failures = 0;
}
std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
void fail(const char* file, int line, const std::string& message) {
    ++failures;
    if (file)
        std::cerr << file << ':' << line << ": " << message << '\n';
}
} // namespace test
// CyALTests [suite [test]]
int main(int count, char** values) {
    int ran = 0;
    for (const auto& item : test::cases()) {
        if ((count > 1 && std::strcmp(values[1], item.suite) != 0) ||
            (count > 2 && std::strcmp(values[2], item.name) != 0))
            continue;
        ++ran;
        const auto before = test::failures;
        try {
            item.run();
        } catch (const std::exception& error) {
            test::fail(__FILE__, __LINE__, error.what());
        }
        if (test::failures != before)
            std::cerr << "FAILED " << item.suite << '.' << item.name << '\n';
    }
    std::cout << ran << " tests, " << test::failures << " failed checks\n";
    return ran == 0 || test::failures != 0; // A misspelled suite is a failure.
}
