// A program edited while it plays: what a host does with a Document, a Player and a Builder.
// No device: the audio thread keeps the pace of a sound card, and looks at its own samples.
//
// LiveEdit <cyalc> <cache folder>
//
// Succeeds when every edit is heard, without any jump.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cyal/CyAL.h>
#include <iomanip>
#include <iostream>
#include <thread>
#include <vector>
using Clock = std::chrono::steady_clock;
constexpr double sampleRate = 48000;
constexpr std::uint32_t blockFrames = 64;
std::string text(const std::string& gain) {
    return "module demo;\npub effect Gain {\n    in audio<1> x;\n    out audio<1> y;\n"
           "    param float level = 1.0 range(0.0, 1.0) id(\"level\");\n"
           "    sample { y = x * level * " +
           gain + "; }\n}\n";
}
int main(int count, char** values) {
    if (count != 3) {
        std::cerr << "usage: LiveEdit <cyalc> <cache folder>\n";
        return 2;
    }
    const auto start = Clock::now();
    const auto now = [&] {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    const auto say = [&](const std::string& what) {
        std::cout << std::setw(6) << std::fixed << std::setprecision(1) << now() << " ms  " << what
                  << '\n';
    };

    cyal::Document document("gain.cyal", text("0.5"));
    cyal::Builder builder({values[1], values[2]});
    const auto player = cyal::Player::create(document.program(), "Gain",
                                             {{sampleRate, blockFrames, 16}}, document.revision());
    if (!player)
        return 1;
    constexpr std::uint64_t thisDocument = 1;
    builder.request(thisDocument, document.revision(), document.program());

    // --- Audio thread: never waits, allocates or compiles ---
    std::atomic<bool> stopping{false};
    std::atomic<float> heard{0}, largestStep{0};
    std::thread audio([&] {
        std::vector<float> input(blockFrames, 1.f), output(blockFrames);
        const float* in = input.data();
        float* out = output.data();
        float previous = 0.5f;
        for (std::uint64_t block = 0; !stopping; ++block) {
            while (now() * sampleRate / 1000 < static_cast<double>(block * blockFrames))
                std::this_thread::yield(); // The pace of the sound card.
            (void)player->process({&in, 1}, {&out, 1}, blockFrames, {});
            for (const auto sample : output) {
                largestStep = std::max(largestStep.load(), std::abs(sample - previous));
                previous = sample;
            }
            heard = previous;
        }
    });

    // --- Control thread ---
    int machineCode = 0;
    const auto waitUntil = [&](const auto& condition) {
        const auto end = Clock::now() + std::chrono::seconds(30);
        while (!condition() && Clock::now() < end) {
            // In a real host, a timer of the interface does this.
            while (const auto build = builder.next()) {
                if (!build->executable) {
                    say("no machine code: " + build->error);
                } else if (player->publish(build->executable, build->revision) ==
                           cyal::PublishStatus::accepted) {
                    ++machineCode;
                    say(std::string("machine code, ") +
                        (build->fromCache ? "from the cache" : "compiled"));
                }
            }
            player->collect();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return condition();
    };
    const auto edit = [&](const std::string& gain, float expected) {
        const auto before = document.program();
        document.setText(document.revision(), text(gain));
        say("the text now says x * level * " + gain);
        if (!document.isValid())
            say("it is wrong, the sound goes on: " +
                cyal::format(document.source(), document.diagnostics().front()));
        else if (document.program() != before &&
                 player->publish(document.program(), document.revision()) ==
                     cyal::PublishStatus::accepted)
            builder.request(thisDocument, document.revision(), document.program());
        const auto wanted = machineCode + (document.program() != before);
        const bool done = waitUntil([&] { return std::abs(heard - expected) < 1e-6f; });
        say(done ? "heard" : "NOT HEARD");
        return waitUntil([&] { return machineCode >= wanted; }) && done;
    };
    bool good = waitUntil([&] { return machineCode == 1; });
    good = edit("0.25", 0.25f) && good;
    good = edit("0.25 *", 0.25f) && good; // Not finished yet.
    good = edit("0.25 * 3.0", 0.75f) && good;
    good = edit("0.25", 0.25f) && good; // As before: already in the cache.
    stopping = true;
    audio.join();
    // From 0.25 to 0.75 over 20 ms.
    std::cout << "largest step between two samples: " << std::setprecision(6) << largestStep
              << '\n';
    return good && largestStep < 0.00053f ? 0 : 1;
}
