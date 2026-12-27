#pragma once
#include "cyal/Instance.h"
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
namespace cyal {
struct PlayerOptions {
    PrepareInfo format;
    double fadeSeconds = 0.02; // From one program to a different one.
    // Of all the versions together; as many controls.
    std::uint32_t maximumParameters = 1024;
    std::uint32_t maximumResources = 64; // The same.
};
enum class PublishStatus : std::uint8_t {
    accepted,
    older,       // A newer revision was published, or this one was taken back.
    noEntry,     // The program no longer has this processor.
    otherPorts,  // Its ports differ: the host has to make another player and new connections.
    refusedRate, // A constant is impossible at this sample rate.
    tooManyParameters
};
enum class Start : std::uint8_t {
    nextBlock,
    nextMark // At the next frame that the audio thread marks: a beat, a bar or a loop.
};
// Plays one processor of a program that is edited meanwhile. A new version is prepared aside,
// then takes over between two frames:
//  - the same program, compiled another way, continues the signal exactly;
//  - another program takes over the memory that has the same path and the same format, starts
//    from silence for the rest, and is mixed with the version it replaces for a short time. Its
//    delays are filled first, a few values for each frame played: a long one takes some blocks,
//    during which the previous version goes on alone.
// Parameters set by the host keep their value, their modulation and their ramp; the others take
// the initial value of the new program. The song goes on. Whatever is refused leaves the present
// version alone. A resource keeps the content given by the host, by its identifier.
//
// Both versions receive the events during a fade, but only the new one asks for anything. Another
// program first ends the notes that the previous one started without a key; the notes of a key
// last until it is lifted, as the host remembers them. The voices of a node go on when their path
// and their formats are the same; the end of the other notes is told at once.
//
// Control thread: everything but process, reset and sounding, one call at a time. Audio thread:
// these three. They never wait for each other. Destroy the player once the audio has stopped.
class Player {
  public:
    static constexpr std::uint32_t noMark = 0xFFFFFFFF;
    // Null for the same reasons as publish, given in the status.
    [[nodiscard]] static std::unique_ptr<Player>
    create(std::shared_ptr<const Executable>, std::string_view entry, const PlayerOptions&,
           std::uint64_t revision = 0, PublishStatus* = nullptr);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // The same revision may come again, compiled another way. A version that has not started yet
    // is replaced.
    PublishStatus publish(std::shared_ptr<const Executable>, std::uint64_t revision,
                          Start = Start::nextBlock);
    // The version that waits for a mark starts at the next block. False when none does.
    bool startNow();
    // Returns to the program played before, or gives up the one that has not started. What still
    // comes for the revision taken back is refused. False when there is nothing to return to.
    bool goBack();
    // What the program reads from the next block on, as Instance::give; null for no content. Kept
    // for the versions to come, also before one that has this resource: publish it afterwards and
    // it starts with its content. A version whose resource has another kind or another format
    // does not read it. False without room for one more identifier.
    bool give(std::string_view resource, std::shared_ptr<const Resource>);
    // The last one given.
    [[nodiscard]] std::shared_ptr<const Resource> resource(std::string_view id) const;
    // Frees the versions that no longer play and the contents that nothing reads any more, and
    // gives the number of versions still in memory. To call now and then: publish and give do it
    // as well.
    std::size_t collect();
    // Contents still in memory: those given last, and those that a version still reads.
    [[nodiscard]] std::size_t contents() const noexcept;
    // Number of a parameter in the events, the same for all the versions, present in the latest
    // one or not. Empty when no version ever had this identifier.
    [[nodiscard]] std::optional<std::uint32_t> findParameter(std::string_view id) const;
    [[nodiscard]] std::optional<std::uint32_t> findControl(std::string_view id) const; // The same.
    [[nodiscard]] std::optional<std::uint32_t> findMidi(std::string_view id) const;
    // Description of the latest version, until the next one: every version has the same ports.
    [[nodiscard]] const CyalEntry& entry() const noexcept;
    // Of the latest version, in frames: see Instance.
    [[nodiscard]] std::uint32_t latency() const noexcept;
    [[nodiscard]] std::optional<std::uint32_t> tail() const noexcept;
    // Revision heard since the last block. Any thread.
    [[nodiscard]] std::uint64_t playingRevision() const noexcept;

    // As Instance::process, with the numbers given by findParameter. An event for a parameter
    // that the present version does not have is kept for a later one, as a modulation that it does
    // not accept. A marked frame is where a version published with Start::nextMark may begin;
    // during a fade, or before its delays are filled, it waits for the next one.
    [[nodiscard]] ProcessResult process(std::span<const float* const> inputs,
                                        std::span<float* const> outputs, std::uint32_t frames,
                                        std::span<const ParameterEvent> events,
                                        std::uint32_t mark = noMark) noexcept;
    [[nodiscard]] ProcessResult process(std::span<const float* const> inputs,
                                        std::span<float* const> outputs, std::uint32_t frames,
                                        const BlockEvents& events, ActionList& actions,
                                        std::uint32_t mark = noMark,
                                        const PortStates& states = {}) noexcept;
    // As Instance::reset, between two blocks. Ends a fade. The host ends the notes.
    void reset() noexcept;
    // As Instance::sounding, for the present version.
    std::uint32_t sounding(std::span<CyalNote>) const noexcept;

  private:
    struct State;
    explicit Player(std::unique_ptr<State>) noexcept;
    std::unique_ptr<State> state_;
};
} // namespace cyal
