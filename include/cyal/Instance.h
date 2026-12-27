#pragma once
#include "cyal/Program.h"
#include "cyal/Resource.h"
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <vector>
namespace cyal {
// The program may read it, to choose between speed and accuracy.
enum class Quality : std::uint8_t {
    economy = CYAL_ECONOMY,
    direct = CYAL_DIRECT,
    offline = CYAL_OFFLINE
};
struct PrepareInfo {
    double sampleRate = 48000;
    std::uint32_t maximumFrames = 0, maximumEvents = 0; // Of one block, for each list.
    Quality quality = Quality::direct;
    std::uint32_t voices = 0;      // Heard at once, at most; 0: as many as the program wants.
    bool flushesDenormals = false; // The host does it around process.
};
enum class EventKind : std::uint8_t { base = CYAL_BASE, modulation = CYAL_MODULATION };
// Sends a parameter to a value: at once, or on a straight line of `ramp` frames that starts at
// this frame. Events come in frame order; at the same frame they apply one after the other, and
// the last value wins. One dated at the block length belongs to the next block. A base is limited
// to the range of the parameter; a modulation is added to it, and the sum is limited.
struct ParameterEvent : CyalEvent {
    ParameterEvent() noexcept : CyalEvent{0, 0, CYAL_BASE, 0, CYAL_NO_NOTE, 0, 0} {}
    ParameterEvent(std::uint32_t at, std::uint32_t index, double to, std::uint32_t frames = 0,
                   EventKind what = EventKind::base, std::uint32_t identity = CYAL_NO_NOTE) noexcept
        : CyalEvent{at, index, static_cast<std::uint32_t>(what), frames, identity, 0, to} {}
};
struct MidiEvent : CyalMidi {
    MidiEvent() noexcept : CyalMidi{0, 0, 0, 0, 0, CYAL_NO_NOTE, 0, 0, 0, 0} {}
    MidiEvent(std::uint32_t at, std::uint32_t input, std::uint32_t what, std::uint32_t onChannel,
              std::uint32_t from, std::uint32_t identity, double first, double second,
              std::uint32_t frames = 0) noexcept
        : CyalMidi{at, input, what, onChannel, from, identity, frames, 0, first, second} {}
};
// A module reads lists of the C structures.
static_assert(sizeof(ParameterEvent) == sizeof(CyalEvent) && sizeof(MidiEvent) == sizeof(CyalMidi));
using ControlChange = CyalChange;
using SongPosition = CyalTransport;
using Action = CyalAction; // See Module.h for all of them.
// Everything that reaches a block. Each list is in frame order. At the same frame, the song comes
// first, then the parameters, the controls, the MIDI events and the modulations of a single note;
// then the frame is computed.
struct BlockEvents {
    std::span<const ParameterEvent> parameters{};
    std::span<const MidiEvent> midi{};
    std::span<const ControlChange> controls{};
    std::span<const SongPosition> song{};
};
// Of each audio port, in the order of the description. An empty list means that every input has a
// signal, or that nobody asks about the outputs.
struct PortStates {
    std::span<const std::uint32_t> inputs{}; // CYAL_UNCONNECTED, CYAL_SILENT or 0. The samples are
                                             // not read unless it is 0.
    std::span<std::uint32_t> outputs{};      // Control outputs as well: CYAL_SILENT or 0.
};
// Room that the host gives for what the program asks during a block.
struct ActionList {
    std::span<Action> room{};
    std::uint32_t count = 0;
    [[nodiscard]] std::span<const Action> all() const noexcept {
        return room.first(count);
    }
};
enum class ProcessStatus : std::uint8_t {
    ok = CYAL_OK,
    notPrepared = CYAL_NOT_PREPARED,
    blockTooLarge = CYAL_BLOCK_TOO_LARGE,
    tooManyEvents = CYAL_TOO_MANY_EVENTS,
    wrongChannels = CYAL_WRONG_CHANNELS,
    unsortedEvents = CYAL_UNSORTED_EVENTS,
    eventOutsideBlock = CYAL_EVENT_OUTSIDE_BLOCK,
    unknownParameter = CYAL_UNKNOWN_PARAMETER,
    nonFiniteValue = CYAL_NON_FINITE_VALUE,
    unknownPort = CYAL_UNKNOWN_PORT, // Or an unknown control or kind of event.
    notModulatable = CYAL_NOT_MODULATABLE,
    unknownNote = CYAL_UNKNOWN_NOTE
};
struct ProcessResult {
    ProcessStatus status = ProcessStatus::ok;
    // Infinities and NaN are reported, never hidden: the samples stay as computed.
    bool nonFiniteInput = false, nonFiniteOutput = false;
    // Some actions found no room. When a release was among them, the host ends every note that
    // the program started without a key.
    bool lostActions = false, lostRelease = false;
    friend bool operator==(const ProcessResult&, const ProcessResult&) = default;
};
enum class ResourceStatus : std::uint8_t {
    ok = CYAL_OK,
    unknown = CYAL_UNKNOWN_PORT,       // No resource has this index.
    wrongContent = CYAL_WRONG_CONTENT, // Another kind, another format, or a revision already used.
    notYet = CYAL_NOT_YET              // Ask again after a later block.
};
// What an instance needs to continue its signal elsewhere: named values, never raw memory. This
// is not a preset, which only keeps parameter() for each parameter.
struct SavedState {
    struct Setting {
        std::string id;
        CyalSetting setting; // With the ramps in progress.
    };
    struct Value {
        std::string path, format;
        std::vector<double> values; // One, or those of each voice in turn.
        friend bool operator==(const Value&, const Value&) = default;
    };
    // A delay, with its oldest value first, or an array. Those of a voice follow each other.
    struct Buffer {
        std::string path;
        bool array = false;
        NumberType type = NumberType::float32;
        std::vector<double> values;
        friend bool operator==(const Buffer&, const Buffer&) = default;
    };
    // What a resource had from give: what still plays, then what the program reads now, which may
    // be nothing.
    struct Contents {
        std::string id;
        std::vector<std::shared_ptr<const Resource>> all;
        friend bool operator==(const Contents&, const Contents&) = default;
    };
    std::vector<Setting> settings;
    std::vector<Value> values;
    std::vector<Buffer> buffers;
    std::vector<Contents> resources;
};
// Runs one entry of a program or module and keeps it loaded. One thread at a time.
class Instance {
  public:
    // Null when there is no such entry.
    [[nodiscard]] static std::unique_ptr<Instance> create(std::shared_ptr<const Executable>,
                                                          std::string_view entry);
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    [[nodiscard]] const CyalEntry& entry() const noexcept {
        return *entry_;
    }
    // Channels of the audio ports, one after the other in the order of the description.
    [[nodiscard]] std::uint32_t inputChannels() const noexcept {
        return entry_->inputChannels;
    }
    [[nodiscard]] std::uint32_t outputChannels() const noexcept {
        return entry_->outputChannels;
    }
    // Position in the list of parameters, for the events.
    [[nodiscard]] std::optional<std::uint32_t> findParameter(std::string_view id) const noexcept;
    // The same for a control, in the changes and the actions.
    [[nodiscard]] std::optional<std::uint32_t> findControl(std::string_view id) const noexcept;
    // Among the MIDI inputs, or the MIDI outputs, for the events and the actions.
    [[nodiscard]] std::optional<std::uint32_t> findMidi(std::string_view id) const noexcept;
    // The same for a resource.
    [[nodiscard]] std::optional<std::uint32_t> findResource(std::string_view id) const noexcept;
    // Between two blocks, null for no content. The next frames read it. What the program reads
    // directly goes from one content to the other in 10 ms, and each note of a player ends with
    // the content that it started with. The instance keeps the content while something reads it,
    // and forgets the older ones here and in collectResources: for the audio thread, somebody else
    // keeps them too, or their memory is freed there. Kept by prepare and reset.
    ResourceStatus give(std::uint32_t resource, std::shared_ptr<const Resource>) noexcept;
    // Number of the contents that are not the present ones, and that something still plays.
    std::size_t collectResources() noexcept;
    // The present one, from give.
    [[nodiscard]] std::shared_ptr<const Resource> resource(std::uint32_t index) const noexcept;
    // The same without an owner, for any thread: the caller keeps the content, checked by a
    // Resource or by entry().examine, until takeBack answers ok. Not mixed with give.
    ResourceStatus lend(std::uint32_t resource, const CyalContent*) noexcept;
    ResourceStatus takeBack(std::uint32_t resource, const CyalContent&) noexcept;
    // Computes the constants, allocates the delays and starts from silence; the parameters keep
    // their values. False when the sample rate or the block size makes no sense, when the program
    // refuses the rate, or without enough memory. Not for the audio thread.
    [[nodiscard]] bool prepare(const PrepareInfo&) noexcept;
    // Both in frames, known once prepared. Every output is late by the latency. It may last as
    // long as the tail after the last sound or note received; empty when it may last forever.
    [[nodiscard]] std::uint32_t latency() const noexcept {
        return prepared_.latency;
    }
    [[nodiscard]] std::optional<std::uint32_t> tail() const noexcept {
        return prepared_.tail == CYAL_ENDLESS ? std::nullopt : std::optional(prepared_.tail);
    }
    // Back to silence, between two blocks. The parameters keep their values. As after prepare, the
    // song is stopped at its start until the host gives its position again.
    void reset() noexcept;
    // Neither allocates nor waits. A refused block changes nothing, outputs included. An output
    // may share the memory of an input.
    [[nodiscard]] ProcessResult process(std::span<const float* const> inputs,
                                        std::span<float* const> outputs, std::uint32_t frames,
                                        std::span<const ParameterEvent> events) noexcept;
    // The actions of the block replace those of the list, even when it is refused.
    [[nodiscard]] ProcessResult process(std::span<const float* const> inputs,
                                        std::span<float* const> outputs, std::uint32_t frames,
                                        const BlockEvents& events, ActionList& actions,
                                        const PortStates& states = {}) noexcept;
    // The value to save in a preset: the base, without the modulation, and the end of the ramp
    // when there is one. 0 for a wrong index.
    [[nodiscard]] double parameter(std::uint32_t index) const noexcept;
    // Between two blocks, outside the audio thread. The state of another program is accepted
    // when it has the same parameters, resources, values and buffers, in the same formats; a
    // shorter delay keeps its last values. False otherwise, without any change.
    [[nodiscard]] SavedState saveState() const;
    [[nodiscard]] bool restoreState(const SavedState&);
    // The same for any thread, without the buffers: one setting for each parameter, and the
    // valueCount numbers of entry().fields, in order. The contents of the resources come first.
    void save(std::span<CyalSetting>, std::span<double>) const noexcept;
    [[nodiscard]] bool restore(std::span<const CyalSetting>, std::span<const double>) noexcept;
    // A delay or an array, by its place in entry().buffers. Lives until the next preparation.
    [[nodiscard]] CyalView view(std::uint32_t buffer, std::uint32_t copy = 0) const noexcept;
    // After the values of a delay were written in its view.
    [[nodiscard]] bool place(std::uint32_t buffer, std::uint32_t now, std::uint32_t filled,
                             std::uint32_t copy = 0) noexcept;
    // The notes that sound between two blocks: writes those that have room, and gives their
    // number. Any thread that owns the instance.
    std::uint32_t sounding(std::span<CyalNote>) const noexcept;
    // Takes the buffers of an instance of the same program, compiled in any way, prepared with the
    // same values, and gives it those of this one, whatever their size: no sound is copied. False
    // without any change when they do not fit.
    [[nodiscard]] bool exchangeBuffers(Instance&) noexcept;

  private:
    friend class Snapshot;
    struct Free {
        std::align_val_t alignment{1};
        void operator()(std::byte*) const noexcept;
    };
    Instance(std::shared_ptr<const Executable>, const CyalEntry&);
    std::shared_ptr<const Executable> executable_;
    const CyalEntry* entry_;
    std::unique_ptr<std::byte, Free> memory_, storage_;
    mutable std::vector<CyalSetting> settings_; // Saved here to read a parameter,
    mutable std::vector<double> values_;        // with these.
    // From give, as many as an instance can read.
    struct Contents {
        std::array<std::shared_ptr<const Resource>, 4> all;
        std::shared_ptr<const Resource> present;
    };
    std::vector<Contents> contents_;
    PrepareInfo info_;
    CyalPrepared prepared_{};
};
// Offline rendering in memory, by blocks. Event frames count from the first sample. Starts from
// silence. The result does not depend on the block size.
struct Rendering {
    ProcessResult result;
    std::vector<std::vector<float>> outputs; // By channel; empty when the call was refused.
    std::vector<Action> actions; // Their frames and places count from the start as well.
};
struct RenderOptions {
    std::uint32_t blockFrames = 512;
    double sampleRate = 48000;
    Quality quality = Quality::direct;
    std::vector<std::uint32_t> inputStates{}; // See PortStates.
    std::uint32_t voices = 0;                 // As in PrepareInfo.
};
[[nodiscard]] Rendering render(Instance&, const std::vector<std::vector<float>>& inputs,
                               std::uint32_t frames, std::span<const ParameterEvent> events,
                               std::uint32_t blockFrames, double sampleRate = 48000);
// The same with every kind of event. A port without a signal needs no samples in its channels.
[[nodiscard]] Rendering renderEvents(Instance&, const std::vector<std::vector<float>>& inputs,
                                     std::uint32_t frames, const BlockEvents& events,
                                     const RenderOptions&);
[[nodiscard]] Rendering renderEvents(Instance&, const std::vector<std::vector<float>>& inputs,
                                     std::uint32_t frames, const BlockEvents& events,
                                     std::uint32_t blockFrames, double sampleRate = 48000);
} // namespace cyal
