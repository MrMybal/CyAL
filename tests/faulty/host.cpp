// An application that dies while its compiler hangs: host <compiler> <cache folder>
#include "cyal/CyAL.h"
#include <iostream>
#include <string>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
int main(int count, char** values) {
    if (count != 3)
        return 2;
    cyal::Builder builder({values[1], values[2]});
    const cyal::SourceFile source("t", "module t; pub effect E { in audio<1> x;"
                                       " out audio<1> y; sample { y = x; } }");
    builder.request(1, 1, cyal::compile(source).program);
    for (std::string line; std::cin && line != "die";)
        std::getline(std::cin, line);
    TerminateProcess(GetCurrentProcess(), 7); // Nothing is cleaned.
}
