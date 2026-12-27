#pragma once
#include "cyal/Program.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace cyal {
// What a program reads and never writes: a sound, sounds with their zones, waves, or the numbers
// of a model. Immutable, and shared by all the instances that read it. The functions that make one
// allocate and compute: they are for any thread but the audio one. They give null when something
// makes no sense: no sample, channels of different lengths, a loop outside of the sound, an
// infinity or NaN.
class Resource {
  public:
    struct Sound {
        std::vector<std::vector<float>> channels; // 1 to 64 of the same length.
        double sampleRate = 48000;
        double key = 60; // Heard as recorded at this one.
        // The end is the frame after the last one. 0 and 0: no loop. The last loopFade frames of
        // the loop are mixed with those before its start.
        std::uint32_t loopStart = 0, loopEnd = 0, loopFade = 0;
        bool loopUntilRelease = false; // The end of the note leaves the loop.
    };
    // Plays a sound for every note, from its start to its end, until it says otherwise.
    struct Zone : CyalZone {
        Zone() noexcept
            : CyalZone{
                  0, CYAL_ON_PRESS, 0, 127, 0, 1, 0, 0, 60, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
                  0} {}
    };
    // revision: a number from 1 to 2^52 chosen by the host, which a state saved in a file refers
    // to. 0: a new one, for this run only. Two different contents never have the same one.
    [[nodiscard]] static std::shared_ptr<const Resource> sample(Sound, double revision = 0);
    [[nodiscard]] static std::shared_ptr<const Resource>
    impulse(std::vector<std::vector<float>> channels, double sampleRate, double revision = 0);
    // An end of 0 in a zone is the one of its sound.
    [[nodiscard]] static std::shared_ptr<const Resource>
    multisample(std::vector<Sound>, std::vector<Zone>, double revision = 0);
    // The waves follow each other in each channel, `cycle` frames for one.
    [[nodiscard]] static std::shared_ptr<const Resource>
    wavetable(std::vector<std::vector<float>> channels, std::uint32_t cycle, double revision = 0);
    // kind: neural or soundModel. Rows of the same length.
    [[nodiscard]] static std::shared_ptr<const Resource> model(ResourceKind kind,
                                                               std::vector<std::vector<float>> rows,
                                                               std::string format,
                                                               double revision = 0);
    // Without a copy: what the content refers to belongs to the owner, and does not change while
    // it lives. Reads everything once to check it.
    [[nodiscard]] static std::shared_ptr<const Resource> share(const CyalContent&,
                                                               std::shared_ptr<const void> owner);
    [[nodiscard]] const CyalContent& content() const noexcept;
    [[nodiscard]] ResourceKind kind() const noexcept {
        return static_cast<ResourceKind>(content().kind);
    }
    // Whether an entry can read it there: its kind, and its format when one is asked for.
    [[nodiscard]] bool suits(const CyalResource&) const noexcept;
    ~Resource();
    Resource(const Resource&) = delete;
    Resource& operator=(const Resource&) = delete;

  private:
    struct Data;
    explicit Resource(std::unique_ptr<Data>) noexcept;
    static std::shared_ptr<const Resource> make(std::unique_ptr<Data>, ResourceKind,
                                                double revision);
    std::unique_ptr<Data> data_;
};
} // namespace cyal
