// The smallest host: a text, its errors, then sound. No interface, no file, no device.
#include <cyal/CyAL.h>
#include <iostream>
int main() {
    const cyal::SourceFile source("gain.cyal", "module demo;\n"
                                               "pub effect Gain {\n"
                                               "    in audio<1> x;\n"
                                               "    out audio<1> y;\n"
                                               "    param float gain = 0.5 id(\"gain\");\n"
                                               "    sample { y = x * gain; }\n"
                                               "}\n");
    const auto result = cyal::compile(source);
    for (const auto& diagnostic : result.diagnostics)
        std::cerr << cyal::format(source, diagnostic);
    const auto instance = cyal::Instance::create(result.program, "Gain");
    if (!instance || !instance->prepare({48000, 4, 1}))
        return 1;
    float samples[] = {1.f, 1.f, 1.f, 1.f};
    const float* inputs[] = {samples};
    float* outputs[] = {samples};
    const cyal::ParameterEvent events[] = {{2, 0, 1.0}};
    if (instance->process(inputs, outputs, 4, events).status != cyal::ProcessStatus::ok)
        return 1;
    for (const float sample : samples)
        std::cout << sample << ' ';
    std::cout << '\n';
    return samples[0] == 0.5f && samples[1] == 0.5f && samples[2] == 1.f && samples[3] == 1.f ? 0
                                                                                              : 1;
}
