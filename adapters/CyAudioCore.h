#pragma once
// Optional: runs CyAL programs with the services of CyAudioCore, from the version whose modules
// have several ports (cyaudio/core/AudioPort.h). CyAL itself does not need CyAudioCore, and
// CyAudioCore does not know CyAL. Include this file in an application that links both; they must
// use the same CyDSP.
//
//   controller, midiEffect -> ControllerPath, a path of an EventChain
//   effect, processor      -> makeProcessModule, for a ProcessModuleHost; around a Player when it
//                             has delays or arrays, which then go on from one version to the next
//   instrument             -> makeProcessModule around a Player: its voices go on as well
//   processor, by voice    -> makeVoiceModule, for a VoiceModuleHost
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cyal/CyAL.h>
#include <cyaudio/core/AudioPort.h>
#include <cyaudio/modules/EventChain.h>
#include <cyaudio/modules/ProcessModule.h>
#include <cyaudio/synthesis/VoiceModule.h>
#include <optional>
namespace cyal::cyaudiocore {
// --- Events ---
// What a program sees of an event, with the precision of its message. The other ones, such as
// SysEx, are CYAL_OTHER_MIDI: a program can still pass them on. Of the controllers of a single
// note, it knows the pan, the expression, the timbre and the vibrato of MIDI 2.
inline MidiEvent toMidi(const cyaudio::ProcessEvent& e, std::uint32_t port) noexcept {
    using Kind = cyaudio::ProcessEventKind;
    MidiEvent m{e.frame, port, CYAL_OTHER_MIDI, 0, e.source.port, CYAL_NO_NOTE, 0, 0};
    const auto make = [&](std::uint32_t kind, unsigned channel, double number, double value) {
        m.kind = kind;
        m.channel = channel;
        m.number = number;
        m.value = value;
        return m;
    };
    const auto wheel = [](double position, double center, double last) {
        return position < center ? (position - center) / center
                                 : (position - center) / (last - center);
    };
    // A note that has an identity may come without its key, but not start without it.
    const auto known = [&](int key, std::int32_t id) {
        m.note = id >= 0 ? static_cast<std::uint32_t>(id) : CYAL_NO_NOTE;
        return key >= 0 || id >= 0;
    };
    const auto gesture = cyaudio::noteGesture(e);
    if (gesture.action != cyaudio::NoteAction::none) {
        const auto kind = gesture.action == cyaudio::NoteAction::press     ? CYAL_NOTE_ON
                          : gesture.action == cyaudio::NoteAction::release ? CYAL_NOTE_OFF
                                                                           : CYAL_NOTE_STOP;
        const auto& note = gesture.note;
        if (!known(note.key, note.noteId) || (kind == CYAL_NOTE_ON && note.key < 0)) {
            m.note = CYAL_NO_NOTE;
            return m;
        }
        return make(kind, note.channel, std::max<int>(note.key, 0), gesture.velocity);
    }
    if (cyaudio::ControllerChange c; cyaudio::controllerChange(e, c))
        return make(CYAL_CONTROL_CHANGE, c.channel, c.index, c.value);
    if (e.kind == Kind::noteExpression) {
        using Expression = cyaudio::NoteExpression; // In the same units.
        if (!known(e.key, e.noteId))
            return m;
        const double key = std::max<int>(e.key, 0);
        switch (static_cast<Expression>(e.id)) {
        case Expression::volume:
            return make(CYAL_NOTE_VOLUME, e.channel, key, e.value);
        case Expression::pan:
            return make(CYAL_NOTE_PAN, e.channel, key, e.value);
        case Expression::tuning:
            return make(CYAL_NOTE_BEND, e.channel, key, e.value);
        case Expression::vibrato:
            return make(CYAL_NOTE_VIBRATO, e.channel, key, e.value);
        case Expression::expression:
            return make(CYAL_NOTE_EXPRESSION, e.channel, key, e.value);
        case Expression::brightness:
            return make(CYAL_NOTE_TIMBRE, e.channel, key, e.value);
        case Expression::pressure:
            return make(CYAL_NOTE_PRESSURE, e.channel, key, e.value);
        }
        m.note = CYAL_NO_NOTE;
        return m;
    }
    if (e.kind == Kind::ump && e.packet.type() == 4) {
        const auto first = (e.packet.words[0] >> 8) & 127;
        const auto value = e.packet.words[1];
        const auto part = value / 4294967295.0;
        switch (e.packet.status()) {
        case 0x0: // Registered controllers of one note.
            switch (e.packet.words[0] & 255) {
            case 1:
                return make(CYAL_NOTE_VIBRATO, e.packet.channel(), first, part);
            case 10:
                return make(CYAL_NOTE_PAN, e.packet.channel(), first,
                            0.5 + 0.5 * wheel(value, 2147483648.0, 4294967295.0));
            case 11:
                return make(CYAL_NOTE_EXPRESSION, e.packet.channel(), first, part);
            case 74:
                return make(CYAL_NOTE_TIMBRE, e.packet.channel(), first, part);
            default:
                return m;
            }
        case 0x6: // 48 semitones on each side, as the devices do unless they are told otherwise.
            return make(CYAL_NOTE_BEND, e.packet.channel(), first,
                        48 * wheel(value, 2147483648.0, 4294967295.0));
        case 0xA:
            return make(CYAL_NOTE_PRESSURE, e.packet.channel(), first, part);
        case 0xC:
            return make(CYAL_PROGRAM, e.packet.channel(), value >> 24 & 127, 0);
        case 0xD:
            return make(CYAL_PRESSURE, e.packet.channel(), 0, part);
        case 0xE:
            return make(CYAL_PITCH_BEND, e.packet.channel(), 0,
                        wheel(value, 2147483648.0, 4294967295.0));
        default:
            return m;
        }
    }
    unsigned status = 0, first = 0, second = 0;
    if (e.kind == Kind::midi1) {
        status = e.midi.data[0];
        first = e.midi.data[1];
        second = e.midi.data[2];
    } else if (e.kind == Kind::ump && e.packet.type() == 2) {
        status = e.packet.words[0] >> 16 & 255;
        first = e.packet.words[0] >> 8 & 127;
        second = e.packet.words[0] & 127;
    }
    const auto channel = (status & 15) + 1;
    switch (status >> 4) {
    case 0xA:
        return make(CYAL_NOTE_PRESSURE, channel, first, second / 127.0);
    case 0xC:
        return make(CYAL_PROGRAM, channel, first, 0);
    case 0xD:
        return make(CYAL_PRESSURE, channel, 0, first / 127.0);
    case 0xE:
        return make(CYAL_PITCH_BEND, channel, 0, wheel(first + 128.0 * second, 8192, 16383));
    default:
        return m;
    }
}
// An event that the program made, other than a note.
inline cyaudio::ProcessEvent toMessage(const Action& a, cyaudio::EventSource source) noexcept {
    const auto wide = [](double x) {
        return static_cast<std::uint32_t>(std::min(x * 4294967296.0, 4294967295.0));
    };
    const auto number = static_cast<unsigned>(a.number);
    cyaudio::UmpPacket packet;
    if (a.kind == CYAL_CONTROL_CHANGE)
        packet = cyaudio::umpController(0, a.channel, number, wide(a.value));
    else if (a.kind == CYAL_PRESSURE)
        packet = cyaudio::umpPressure(0, a.channel, wide(a.value));
    else if (a.kind == CYAL_PITCH_BEND)
        packet = cyaudio::umpPitch(0, a.channel, wide((a.value + 1) / 2));
    else
        packet = cyaudio::umpProgram(0, a.channel, number);
    return cyaudio::umpEvent(a.frame, source, packet);
}
// The end of a note, after its release: CYAL_NOTE_ENDED.
inline cyaudio::ProcessEvent toNoteEnd(const Action& a) noexcept {
    cyaudio::ProcessEvent e;
    e.frame = a.frame;
    e.kind = cyaudio::ProcessEventKind::noteEnd;
    e.source.port = static_cast<std::uint16_t>(a.source);
    e.channel = static_cast<std::uint8_t>(a.channel);
    e.key = static_cast<std::int16_t>(a.number);
    e.noteId = a.note <= 0x7FFFFFFFu ? static_cast<std::int32_t>(a.note) : -1;
    return e;
}
inline SongPosition toSong(const cyaudio::ProcessSegment& s) noexcept {
    const auto& t = s.transport;
    const bool bars = t.hasSignature && t.numerator && t.denominator;
    return {s.frame,
            (t.playing ? CYAL_PLAYING : 0u) | (s.jump ? CYAL_JUMP : 0u),
            t.beats,
            bars ? t.barStart : 0,
            bars ? t.numerator * 4.0 / t.denominator : 0,
            t.hasTempo ? t.tempo : 0,
            t.hasTempo ? t.tempoIncrement : 0};
}
// Positions of a block. Empty when the project gives no beat: the song is then stopped.
template <class Positions>
std::span<const SongPosition> toSong(std::span<const cyaudio::ProcessSegment> timeline,
                                     Positions& positions) noexcept {
    std::size_t count = 0;
    for (const auto& segment : timeline)
        if (segment.transport.hasBeats && count < positions.size())
            positions[count++] = toSong(segment);
    return {positions.data(), count};
}
struct ControllerOptions {
    static constexpr std::uint32_t none = 0xFFFFFFFF;
    // MIDI input of the program for each EventSource::port, or none.
    std::vector<std::uint32_t> inputs;
    // Destination of the router for each MIDI output of the program.
    std::vector<std::size_t> destinations;
    // Port of the device behind an output that shows values, or none. What a device has just
    // changed is not returned to it. May be shorter than destinations.
    std::vector<std::uint32_t> devices;
    // ControlChange::target of each control of the program, in the numbers of Player.
    std::vector<std::uint32_t> targets;
    // A port of the router that no device uses. It holds the notes started without a key.
    std::uint16_t ownPort = 0;
    std::uint32_t maximumEvents = 1024, heldNotes = 256;
};
// A program as one path of an EventChain, in front of the usual routing of the track. It claims
// the events that it plays, passes on or consumes, and gives the other ones back.
//
// The program receives the whole block at once, before the first event is offered: it also sees
// what an earlier path claims, but what it asks about that is dropped. A note that belongs to a
// key ends with this key, never earlier: the router has no function for it.
//
// Events of kind control (OSC, tablet) go to the application, which then tells the program what
// has changed, whoever did it. The program never sees them.
//
// Same threads as Player. The constructor allocates; process does not.
class ControllerPath {
  public:
    ControllerPath(Player& player, ControllerOptions options)
        : player_(player), options_(std::move(options)), midi_(options_.maximumEvents),
          changes_(options_.maximumEvents), origins_(options_.maximumEvents),
          song_(options_.maximumEvents), room_(options_.maximumEvents),
          done_(options_.maximumEvents) {
        loose_.reserve(options_.heldNotes);
    }
    ControllerPath(const ControllerPath&) = delete;
    ControllerPath& operator=(const ControllerPath&) = delete;
    // For EventChain::prepare.
    [[nodiscard]] cyaudio::EventPath path() noexcept {
        return {this,
                [](void* self, cyaudio::EventContext& context) noexcept {
                    static_cast<ControllerPath*>(self)->begin(context);
                },
                [](void* self, const cyaudio::ProcessEvent& e,
                   cyaudio::EventContext& context) noexcept {
                    return static_cast<ControllerPath*>(self)->event(e, context);
                }};
    }
    // Instead of EventChain::process, with a router in the context. changes: what the application
    // changed, by target, with its origin.
    cyaudio::Status process(cyaudio::EventChain& chain,
                            std::span<const cyaudio::ProcessEvent> events,
                            cyaudio::EventContext& context,
                            std::span<const cyaudio::ControlChange> changes = {},
                            std::span<const ParameterEvent> settings = {}) noexcept {
        events_ = events;
        told_ = changes;
        settings_ = settings;
        actions_.count = 0;
        next_ = 0;
        const auto status = chain.process(events, context);
        apply(static_cast<std::uint32_t>(actions_.count), none, context);
        if (result_.lostRelease)
            endLoose(context.frames - 1, *context.router);
        if (context.commands)
            context.commands->flush();
        events_ = {};
        return status;
    }
    [[nodiscard]] const ProcessResult& result() const noexcept { // Of the last block.
        return result_;
    }

  private:
    static constexpr std::uint32_t none = ControllerOptions::none;
    struct Loose {
        std::uint32_t output, channel, key;
        friend bool operator==(const Loose&, const Loose&) = default;
        [[nodiscard]] std::uint32_t id() const noexcept {
            return output << 12 | (channel - 1) << 7 | key;
        }
    };
    void begin(cyaudio::EventContext& context) noexcept {
        std::size_t midi = 0, changes = 0;
        for (const auto& told : told_) {
            const auto found =
                std::find(options_.targets.begin(), options_.targets.end(), told.target);
            if (found == options_.targets.end() || changes == changes_.size())
                continue;
            // The application has already changed: at the start of the block.
            origins_[changes] = told.origin;
            changes_[changes++] = {0, static_cast<std::uint32_t>(found - options_.targets.begin()),
                                   told.value};
        }
        for (std::uint32_t i = 0; i < events_.size(); ++i) {
            const auto& e = events_[i];
            if (e.kind != cyaudio::ProcessEventKind::control &&
                e.kind != cyaudio::ProcessEventKind::sourceReleased &&
                e.source.port < options_.inputs.size() && options_.inputs[e.source.port] != none &&
                midi < midi_.size()) {
                midi_[midi] = toMidi(e, options_.inputs[e.source.port]);
                midi_[midi++].note = i; // Read back below: a program does not see it.
            }
        }
        actions_ = {room_};
        const BlockEvents all{settings_,
                              {midi_.data(), midi},
                              {changes_.data(), changes},
                              toSong(context.timeline, song_)};
        result_ = player_.process({}, {}, context.frames, all, actions_);
        std::fill_n(done_.begin(), actions_.count, std::uint8_t{0});
    }
    // The event of the block behind an action, or none.
    [[nodiscard]] std::uint32_t eventOf(const Action& a) const noexcept {
        return a.cause == CYAL_CAUSE_MIDI ? midi_[a.index].note : none;
    }
    cyaudio::EventClaim event(const cyaudio::ProcessEvent& e,
                              cyaudio::EventContext& context) noexcept {
        using cyaudio::EventClaim;
        const auto index = static_cast<std::uint32_t>(&e - events_.data());
        if (index >= events_.size() || e.kind == cyaudio::ProcessEventKind::sourceReleased)
            return EventClaim::passed;
        // What precedes this event, then what it causes.
        auto end = next_;
        while (end < actions_.count && room_[end].frame <= e.frame && eventOf(room_[end]) != index)
            ++end;
        if (end == actions_.count || room_[end].frame > e.frame)
            for (end = next_; end < actions_.count && room_[end].frame < e.frame;)
                ++end; // It causes nothing.
        apply(end, index, context);
        const auto action = cyaudio::noteGesture(e).action;
        bool claimed = false, followed = false;
        const auto each = [&](bool loose) {
            for (auto i = next_; i < actions_.count && room_[i].frame <= e.frame; ++i) {
                const auto& a = room_[i];
                if (done_[i] || eventOf(a) != index)
                    continue;
                const bool keyed = a.kind == CYAL_NOTE_ON && action == cyaudio::NoteAction::press;
                if (loose != (a.kind <= CYAL_NOTE_OFF && !keyed))
                    continue;
                done_[i] = 1;
                claimed = claimed || a.kind == CYAL_CONSUME || a.kind == CYAL_SEND || keyed;
                if (keyed)
                    (void)context.router->send(options_.destinations[a.port], e, noteOf(a, e));
                else if (a.kind == CYAL_SEND)
                    send(a, e, action, followed, *context.router);
                else
                    ask(a, e.source.port, &e, context);
            }
        };
        // Admitting an event of our own in between would separate the notes of one press.
        each(false);
        each(true);
        if (action == cyaudio::NoteAction::release || action == cyaudio::NoteAction::choke)
            (void)context.router->release(e);
        return claimed ? EventClaim::claimed : EventClaim::passed;
    }
    static cyaudio::ProcessEvent noteOf(const Action& a,
                                        const cyaudio::ProcessEvent& key) noexcept {
        cyaudio::ProcessEvent e;
        e.frame = a.frame;
        e.source = key.source;
        e.kind = cyaudio::ProcessEventKind::noteOn;
        e.channel = static_cast<std::uint8_t>(a.channel);
        e.key = static_cast<std::int16_t>(a.number);
        e.value = a.value;
        return e;
    }
    void send(const Action& a, const cyaudio::ProcessEvent& e, cyaudio::NoteAction action,
              bool& followed, cyaudio::EventRouter& router) noexcept {
        cyaudio::NoteAddress note;
        if (action == cyaudio::NoteAction::release || action == cyaudio::NoteAction::choke)
            return; // Released once, after the program.
        if (action == cyaudio::NoteAction::none && cyaudio::noteAddress(e, note)) {
            if (!followed) // At once for every destination that the key reached.
                (void)router.follow(e);
            followed = true;
            return;
        }
        (void)router.send(options_.destinations[a.port], e);
    }
    // Actions before end that no event causes, or that an event nobody offered us caused.
    void apply(std::uint32_t end, std::uint32_t current, cyaudio::EventContext& context) noexcept {
        for (auto i = next_; i < end; ++i) {
            const auto cause = eventOf(room_[i]);
            if (done_[i] || (cause != none && cause == current))
                continue;
            if (cause == none) {
                const auto origin = room_[i].cause == CYAL_CAUSE_CHANGE ? origins_[room_[i].index]
                                                                        : cyaudio::hostOrigin;
                done_[i] = 1;
                ask(room_[i], origin, nullptr, context);
            }
        }
        while (next_ < end && done_[next_])
            ++next_;
    }
    // Everything but the notes of a key and the events passed on.
    void ask(const Action& a, std::uint32_t origin, const cyaudio::ProcessEvent* cause,
             cyaudio::EventContext& context) noexcept {
        auto& router = *context.router;
        if (a.kind == CYAL_END_NOTES)
            return endLoose(a.frame, router);
        if (a.kind == CYAL_SET || a.kind == CYAL_PRESS || a.kind == CYAL_RELEASE) {
            if (!context.commands || a.port >= options_.targets.size())
                return;
            const auto gesture = a.kind == CYAL_SET     ? cyaudio::ControlGesture::value
                                 : a.kind == CYAL_PRESS ? cyaudio::ControlGesture::press
                                                        : cyaudio::ControlGesture::release;
            (void)context.commands->post({options_.targets[a.port], origin, gesture,
                                          a.kind == CYAL_PRESS ? 1 : a.value,
                                          context.renderFrame + a.frame});
            return;
        }
        if (a.kind >= CYAL_MIDI_KINDS)
            return;
        if (a.kind == CYAL_NOTE_ON || a.kind == CYAL_NOTE_OFF) {
            const Loose note{a.port, a.channel, static_cast<std::uint32_t>(a.number)};
            const auto found = std::find(loose_.begin(), loose_.end(), note);
            if (found != loose_.end()) {
                lift(note, a.frame, router);
                loose_.erase(found);
            }
            if (a.kind == CYAL_NOTE_ON && loose_.size() < loose_.capacity()) {
                const auto press = own(note, a.frame, cyaudio::ControlGesture::press);
                if (router.admit(press) && router.send(options_.destinations[a.port], press,
                                                       noteOf(a, press)) == cyaudio::Status::ok)
                    loose_.push_back(note);
            }
            return;
        }
        if (a.cause == CYAL_CAUSE_CHANGE && a.port < options_.devices.size() &&
            options_.devices[a.port] != none && options_.devices[a.port] == origin)
            return; // The device that made the change already shows it.
        if (cause) {
            (void)router.send(options_.destinations[a.port], *cause, toMessage(a, cause->source));
        } else {
            const auto message = toMessage(a, {options_.ownPort, 0});
            if (router.admit(message))
                (void)router.send(options_.destinations[a.port], message);
        }
    }
    // The router ends a note with the control that started it.
    [[nodiscard]] cyaudio::ProcessEvent own(const Loose& note, std::uint32_t frame,
                                            cyaudio::ControlGesture gesture) const noexcept {
        return cyaudio::controlEvent(frame, {options_.ownPort, 0}, note.id(),
                                     gesture == cyaudio::ControlGesture::press ? 1 : 0, gesture);
    }
    void lift(const Loose& note, std::uint32_t frame, cyaudio::EventRouter& router) noexcept {
        const auto release = own(note, frame, cyaudio::ControlGesture::release);
        if (router.admit(release))
            (void)router.release(release);
    }
    void endLoose(std::uint32_t frame, cyaudio::EventRouter& router) noexcept {
        for (const auto& note : loose_)
            lift(note, frame, router);
        loose_.clear();
    }
    Player& player_;
    ControllerOptions options_;
    std::vector<MidiEvent> midi_;
    std::vector<ControlChange> changes_;
    std::vector<std::uint32_t> origins_; // Of the changes.
    std::vector<SongPosition> song_;
    std::vector<Action> room_;
    std::vector<std::uint8_t> done_; // By action.
    std::vector<Loose> loose_;
    // During a block.
    std::span<const cyaudio::ProcessEvent> events_;
    std::span<const cyaudio::ControlChange> told_;
    std::span<const ParameterEvent> settings_;
    ActionList actions_;
    std::uint32_t next_ = 0;
    ProcessResult result_;
};
// --- Sound ---
// Two versions whose memory has the same names and formats, and which have the same parameters,
// continue each other. The path of the processor itself may change. 0 for a program with delays or
// arrays, voices or resources: the bytes that CyAudioCore copies are too few for them. A Player
// moves them instead.
inline std::uint64_t stateKind(const CyalEntry& entry) noexcept {
    std::uint64_t hash = 14695981039346656037u;
    const auto add = [&](const char* text) {
        do
            hash = (hash ^ static_cast<unsigned char>(*text)) * 1099511628211u;
        while (*text++);
    };
    for (std::uint32_t i = 0; i < entry.fieldCount; ++i) {
        add(entry.fields[i]->path + std::strlen(entry.path));
        add(entry.fields[i]->format);
    }
    for (std::uint32_t i = 0; i < entry.parameterCount; ++i)
        add(entry.parameters[i]->id);
    return entry.bufferCount || entry.voicesCount || entry.resourceCount ? 0 : hash ? hash : 1;
}
// The number that names a port in CyAudioCore, from its identifier in the program: it stays when
// the ports change places.
constexpr std::uint32_t portNumber(std::string_view id) noexcept {
    std::uint32_t hash = 2166136261u;
    for (const char c : id)
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    return hash;
}
// What becomes of the control outputs of a program.
enum class ControlOutputs : std::uint8_t {
    leftOut,
    ports // Discrete ports of one channel, one value for each frame. Never to mix with the sound.
};
struct ModuleOptions {
    ControlOutputs controls = ControlOutputs::leftOut;
    // Called in process with the real end of each note, which a module of CyAudioCore has no port
    // to tell. It neither allocates nor waits. With room for `ends` of them in one block; when
    // some find none, Player::sounding still says which notes are left.
    void* listener = nullptr;
    void (*ended)(void* listener, const cyaudio::ProcessEvent&) noexcept = nullptr;
    std::uint32_t ends = 256;
};
namespace detail {
// The signals of a block, port by port.
class Wires {
  public:
    std::vector<cyaudio::AudioPort> inputPorts, outputPorts; // Those that CyAudioCore knows.
    Wires(const CyalEntry& entry, std::uint32_t maximumFrames, ControlOutputs controls)
        : maximumFrames_(maximumFrames) {
        std::size_t unheard = 0;
        for (std::uint32_t i = 0; i < entry.portCount; ++i) {
            const auto& port = *entry.ports[i];
            if (port.kind != CYAL_AUDIO && port.kind != CYAL_CONTROL)
                continue;
            auto format = cyaudio::ChannelFormat::discrete;
            if (port.format) // The names are the same.
                (void)cyaudio::parseChannelFormat(port.format, format);
            const bool shown = port.kind == CYAL_AUDIO || controls == ControlOutputs::ports;
            if (port.isOutput) {
                outputs_.push_back({port.channels, shown});
                unheard += shown ? 0 : port.channels;
            } else if (!(port.flags & CYAL_OPTIONAL)) {
                needsInput_ = true;
            }
            if (shown)
                (port.isOutput ? outputPorts : inputPorts)
                    .push_back({portNumber(port.id), port.channels, format});
        }
        from_.resize(entry.inputChannels);
        to_.resize(entry.outputChannels);
        inputStates_.resize(inputPorts.size());
        outputStates_.resize(outputs_.size());
        unheard_.resize(unheard * maximumFrames);
        soundChannels_ = entry.outputChannels - unheard;
    }
    [[nodiscard]] bool needsInput() const noexcept {
        return needsInput_;
    }
    [[nodiscard]] std::size_t soundChannels() const noexcept {
        return soundChannels_;
    }
    bool connect(const cyaudio::ProcessView<float>& view) noexcept {
        if (view.inputs.size() != inputPorts.size() || view.outputs.size() != outputPorts.size() ||
            view.frames > maximumFrames_)
            return false;
        std::size_t place = 0;
        for (std::size_t p = 0; p < inputPorts.size(); ++p) {
            const auto& input = view.inputs[p];
            if (input.connected && input.audio.channels() != inputPorts[p].channels)
                return false;
            inputStates_[p] = !input.connected ? CYAL_UNCONNECTED : input.silent ? CYAL_SILENT : 0;
            for (std::size_t c = 0; c < inputPorts[p].channels; ++c)
                from_[place++] = input.connected ? input.audio.channel(c).data() : nullptr;
        }
        for (std::size_t p = 0; p < outputPorts.size(); ++p)
            if (view.outputs[p].audio.channels() != outputPorts[p].channels)
                return false;
        std::size_t port = 0, channel = 0;
        connectOutputs([&] {
            if (channel == outputPorts[port].channels) {
                ++port;
                channel = 0;
            }
            return view.outputs[port].audio.channel(channel++).data();
        });
        return true;
    }
    // For a voice, which has no input: the channels one after the other.
    bool connect(cyaudio::AudioBlock<float> output) noexcept {
        if (output.channels() != soundChannels_ || output.frames() > maximumFrames_)
            return false;
        std::ranges::fill(inputStates_, CYAL_UNCONNECTED);
        std::size_t channel = 0;
        connectOutputs([&] { return output.channel(channel++).data(); });
        return true;
    }
    // Once the block is computed.
    void tellSilence(const cyaudio::ProcessView<float>& view) const noexcept {
        std::size_t place = 0;
        for (std::size_t i = 0; i < outputs_.size(); ++i)
            if (outputs_[i].shown)
                view.outputs[place++].silent = (outputStates_[i] & CYAL_SILENT) != 0;
    }
    [[nodiscard]] std::span<const float* const> inputs() const noexcept {
        return from_;
    }
    [[nodiscard]] std::span<float* const> outputs() const noexcept {
        return to_;
    }
    [[nodiscard]] PortStates states() noexcept {
        return {inputStates_, outputStates_};
    }

  private:
    struct Output {
        std::uint32_t channels;
        bool shown;
    };
    template <class F> void connectOutputs(F next) noexcept {
        auto* unheard = unheard_.data();
        std::size_t place = 0;
        for (const auto& output : outputs_)
            for (std::uint32_t c = 0; c < output.channels; ++c) {
                to_[place++] = output.shown ? next() : unheard;
                unheard += output.shown ? 0 : maximumFrames_;
            }
    }
    std::vector<Output> outputs_;
    std::vector<const float*> from_;
    std::vector<float*> to_;
    std::vector<std::uint32_t> inputStates_, outputStates_;
    std::vector<float> unheard_;
    std::size_t soundChannels_ = 0;
    std::uint32_t maximumFrames_;
    bool needsInput_ = false;
};
// The settings, then the values, in the bytes of CyAudioCore, which may not be aligned for them.
struct Memory {
    std::vector<CyalSetting> settings;
    std::vector<double> values;
    explicit Memory(const CyalEntry& entry)
        : settings(entry.parameterCount), values(entry.valueCount) {}
    [[nodiscard]] std::size_t bytes() const noexcept {
        return settings.size() * sizeof(CyalSetting) + values.size() * sizeof(double);
    }
    bool save(const Instance& instance, std::span<std::byte> to) noexcept {
        if (to.size() != bytes())
            return false;
        instance.save(settings, values);
        const auto first = std::as_bytes(std::span(settings)),
                   next = std::as_bytes(std::span(values));
        std::copy(next.begin(), next.end(), std::copy(first.begin(), first.end(), to.begin()));
        return true;
    }
    bool load(Instance& instance, std::span<const std::byte> from) noexcept {
        if (from.size() != bytes())
            return false;
        const auto first = std::as_writable_bytes(std::span(settings));
        const auto next = std::as_writable_bytes(std::span(values));
        std::copy_n(from.begin(), first.size(), first.begin());
        std::copy_n(from.begin() + static_cast<std::ptrdiff_t>(first.size()), next.size(),
                    next.begin());
        return instance.restore(settings, values);
    }
};
struct Processor {
    // One or the other.
    std::unique_ptr<Instance> instance;
    Player* player = nullptr;
    Wires wires;
    Memory memory;
    bool hasMidi = false;
    std::uint32_t parameters = 0;
    std::vector<std::uint32_t> flags; // By parameter, for an instance.
    ModuleOptions options;
    std::vector<Action> room; // For the ends of the notes.
    std::vector<SongPosition> song = std::vector<SongPosition>(64);
    std::vector<MidiEvent> midi;
    std::vector<ParameterEvent> settings;
    Processor(const CyalEntry& entry, const PrepareInfo& info, const ModuleOptions& asked)
        : wires(entry, info.maximumFrames, asked.controls), memory(entry),
          hasMidi(entry.midiInputs != 0), parameters(entry.parameterCount), options(asked),
          room(asked.ended ? asked.ends : 0), midi(hasMidi ? info.maximumEvents : 0),
          settings(info.maximumEvents) {
        for (std::uint32_t i = 0; i < entry.parameterCount; ++i)
            flags.push_back(entry.parameters[i]->flags);
    }
    // One event that a program does not know must not silence the whole block.
    [[nodiscard]] bool takes(const cyaudio::ProcessEvent& e, bool base) const noexcept {
        if (!std::isfinite(e.value) || (base && e.noteId >= 0))
            return false;
        const std::uint32_t needed = base            ? 0u
                                     : e.noteId >= 0 ? CYAL_MODULATABLE_PER_NOTE
                                                     : CYAL_MODULATABLE;
        return player || (e.id < parameters && (flags[e.id] & needed) == needed);
    }
    cyaudio::Status process(const cyaudio::ProcessView<float>& view) noexcept {
        using Kind = cyaudio::ProcessEventKind;
        if (!wires.connect(view))
            return cyaudio::Status::channel_mismatch;
        std::size_t notes = 0, changes = 0;
        for (const auto& e : view.events) {
            if (e.kind == Kind::parameterValue || e.kind == Kind::parameterModulation) {
                const bool base = e.kind == Kind::parameterValue;
                if (changes < settings.size() && takes(e, base))
                    settings[changes++] = {e.frame,
                                           e.id,
                                           e.value,
                                           e.ramp,
                                           base ? EventKind::base : EventKind::modulation,
                                           e.noteId >= 0 ? static_cast<std::uint32_t>(e.noteId)
                                                         : CYAL_NO_NOTE};
            } else if (notes < midi.size() && e.kind != Kind::control &&
                       e.kind != Kind::sourceReleased) {
                midi[notes++] = toMidi(e, 0);
            }
        }
        const BlockEvents all{
            {settings.data(), changes}, {midi.data(), notes}, {}, toSong(view.timeline, song)};
        ActionList actions{room};
        const auto result = player ? player->process(wires.inputs(), wires.outputs(), view.frames,
                                                     all, actions, Player::noMark, wires.states())
                                   : instance->process(wires.inputs(), wires.outputs(), view.frames,
                                                       all, actions, wires.states());
        for (const auto& action : actions.all())
            if (action.kind == CYAL_NOTE_ENDED)
                options.ended(options.listener, toNoteEnd(action));
        if (result.status != ProcessStatus::ok)
            return cyaudio::Status::invalid_argument;
        wires.tellSilence(view);
        return cyaudio::Status::ok;
    }
};
inline cyaudio::ProcessModule<float> moduleOf(std::unique_ptr<Processor> p, std::uint32_t latency,
                                              std::optional<std::uint32_t> tail) {
    cyaudio::ProcessModule<float> module;
    module.inputs = p->wires.inputPorts;
    module.outputs = p->wires.outputPorts;
    module.timing = {latency, tail ? *tail : cyaudio::endlessTail};
    module.process = [](void* self, const cyaudio::ProcessView<float>& view) noexcept {
        return static_cast<Processor*>(self)->process(view);
    };
    module.destroy = [](void* self) noexcept { delete static_cast<Processor*>(self); };
    module.context = p.release();
    return module;
}
struct Voices {
    std::vector<std::unique_ptr<Instance>> instances; // By voice.
    std::vector<std::uint8_t> open;                   // Whether the gate is, by voice.
    Wires wires;
    Memory memory;
    std::optional<std::uint32_t> frequency, gate, velocity;
};
} // namespace detail
// An effect or an instrument that needs no route. Its MIDI input receives the events of the
// block, its transport the timeline, its parameters the parameter events: ProcessEvent::id is the
// number given by Instance::findParameter, and a modulation with a noteId is for this note. Empty
// context when the program cannot be prepared. The host is prepared with module.inputs and
// module.outputs, and a latency that is at least the one of module.timing: it then keeps two
// versions aligned. A program with resources gets them from giveResource, before it is published.
inline cyaudio::ProcessModule<float> makeProcessModule(std::shared_ptr<const Executable> executable,
                                                       std::string_view entry,
                                                       const PrepareInfo& info,
                                                       const ModuleOptions& options = {}) {
    auto instance = Instance::create(std::move(executable), entry);
    if (!instance || !instance->prepare(info))
        return {};
    const auto& shown = instance->entry();
    auto p = std::make_unique<detail::Processor>(shown, info, options);
    p->instance = std::move(instance);
    const auto bytes = static_cast<std::uint32_t>(p->memory.bytes());
    const auto& prepared = *p->instance;
    auto module = detail::moduleOf(std::move(p), prepared.latency(), prepared.tail());
    if (!bytes || !stateKind(shown))
        return module;
    module.state.kind = stateKind(shown);
    module.state.bytes = bytes; // At most maximumStateBytes of the host.
    module.state.save = [](void* self, std::size_t, std::span<std::byte> to) noexcept {
        auto& p = *static_cast<detail::Processor*>(self);
        return p.memory.save(*p.instance, to);
    };
    module.state.load = [](void* self, std::size_t, std::span<const std::byte> from) noexcept {
        auto& p = *static_cast<detail::Processor*>(self);
        return p.memory.load(*p.instance, from);
    };
    return module;
}
// The same around a player, which replaces the versions itself: publish the module once, then
// each version to the player. Its delays are filled before a version starts, and its parameters
// are found by Player::findParameter. Its voices go on, and Player::give replaces its resources at
// any time. The player outlives the module. The latency and the tail are those of the present
// version: publish another module when Player::latency changes.
inline cyaudio::ProcessModule<float> makeProcessModule(Player& player, const PrepareInfo& info,
                                                       const ModuleOptions& options = {}) {
    auto p = std::make_unique<detail::Processor>(player.entry(), info, options);
    p->player = &player;
    return detail::moduleOf(std::move(p), player.latency(), player.tail());
}
// The instance of a module made here from a program, for the numbers of its parameters. Null for a
// module made around a player, which gives them itself.
inline const Instance* instanceOf(const cyaudio::ProcessModule<float>& module) noexcept {
    return module.context ? static_cast<const detail::Processor*>(module.context)->instance.get()
                          : nullptr;
}
// The content of a resource of a module made here from a program, before the module is published:
// afterwards, the audio thread owns it. Not for a module made around a player: see Player::give.
inline ResourceStatus giveResource(const cyaudio::ProcessModule<float>& module, std::string_view id,
                                   std::shared_ptr<const Resource> content) {
    auto* instance =
        module.context ? static_cast<detail::Processor*>(module.context)->instance.get() : nullptr;
    const auto index = instance ? instance->findResource(id) : std::nullopt;
    return index ? instance->give(*index, std::move(content)) : ResourceStatus::unknown;
}
// One instance for each voice. The parameters called frequency, gate and velocity follow the
// note; the synthesizer applies its own envelope, velocity, gain and pan afterwards.
// For a program that has no voices of its own: an instrument needs makeProcessModule.
inline cyaudio::VoiceModule<float> makeVoiceModule(std::shared_ptr<const Executable> executable,
                                                   std::string_view entry, const PrepareInfo& info,
                                                   std::size_t voices) {
    cyaudio::VoiceModule<float> module;
    std::vector<std::unique_ptr<Instance>> instances;
    for (std::size_t i = 0; i < voices; ++i) {
        instances.push_back(Instance::create(executable, entry));
        if (!instances.back() || !instances.back()->prepare(info))
            return module;
    }
    if (!voices)
        return module;
    const auto& shown = instances[0]->entry();
    auto p = std::make_unique<detail::Voices>(
        detail::Voices{std::move(instances),
                       std::vector<std::uint8_t>(voices),
                       detail::Wires(shown, info.maximumFrames, ControlOutputs::leftOut),
                       detail::Memory(shown),
                       {},
                       {},
                       {}});
    const auto channels = p->wires.soundChannels();
    if (channels < 1 || channels > 2 || p->wires.needsInput())
        return module;
    p->frequency = p->instances[0]->findParameter("frequency");
    p->gate = p->instances[0]->findParameter("gate");
    p->velocity = p->instances[0]->findParameter("velocity");
    module.channels = channels;
    module.voices = voices;
    module.start = [](void* self, const cyaudio::SynthVoiceInfo& v) noexcept {
        auto& p = *static_cast<detail::Voices*>(self);
        p.instances[v.index]->reset();
        p.open[v.index] = 0;
    };
    module.stop = [](void* self, const cyaudio::SynthVoiceInfo& v) noexcept {
        static_cast<detail::Voices*>(self)->instances[v.index]->reset();
    };
    module.render = [](void* self, const cyaudio::SynthVoiceInfo& v,
                       cyaudio::AudioBlock<float> out) noexcept {
        auto& p = *static_cast<detail::Voices*>(self);
        ParameterEvent events[3];
        std::size_t count = 0;
        const auto set = [&](const std::optional<std::uint32_t>& parameter, double value) {
            if (parameter)
                events[count++] = {0, *parameter, value};
        };
        set(p.frequency, v.frequency);
        const std::uint8_t open = !v.releasing;
        if (open != p.open[v.index]) {
            set(p.velocity, v.velocity);
            set(p.gate, open);
            p.open[v.index] = open;
        }
        if (!p.wires.connect(out))
            return cyaudio::Status::channel_mismatch;
        ActionList none;
        const auto result = p.instances[v.index]->process(
            p.wires.inputs(), p.wires.outputs(), static_cast<std::uint32_t>(out.frames()),
            {{events, count}, {}, {}, {}}, none, p.wires.states());
        return result.status == ProcessStatus::ok ? cyaudio::Status::ok
                                                  : cyaudio::Status::invalid_argument;
    };
    if (const auto kind = stateKind(shown)) {
        module.state.kind = kind;
        module.state.bytes = static_cast<std::uint32_t>(p->memory.bytes() + 1);
        module.state.save = [](void* self, std::size_t voice, std::span<std::byte> to) noexcept {
            auto& p = *static_cast<detail::Voices*>(self);
            to[0] = std::byte{p.open[voice]};
            return p.memory.save(*p.instances[voice], to.subspan(1));
        };
        module.state.load = [](void* self, std::size_t voice,
                               std::span<const std::byte> from) noexcept {
            auto& p = *static_cast<detail::Voices*>(self);
            if (!p.memory.load(*p.instances[voice], from.subspan(1)))
                return false;
            p.open[voice] = from[0] != std::byte{0};
            return true;
        };
    }
    module.destroy = [](void* self) noexcept { delete static_cast<detail::Voices*>(self); };
    module.context = p.release();
    return module;
}
} // namespace cyal::cyaudiocore
