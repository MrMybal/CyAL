#pragma once
#include "cyal/Instance.h"
#include <algorithm>
// The part of a host that turns the actions of a program into the events of its MIDI outputs. It
// only needs this header and Module.h; a host that already has a router can apply the same rules.
namespace cyal {
struct NoteRouterOptions {
    std::uint32_t outputs = 1; // CyalEntry::midiOutputs.
    std::uint32_t heldNotes = 256, heldPedals = 64;
    // For each output. The room for everything that has to be released is added to it.
    std::uint32_t eventsPerBlock = 1024;
};
// Remembers what each key really started. Its release reaches the same notes on the same outputs,
// even if the program, the split or the transposition changed meanwhile. The router outlives the
// programs.
//
//  - A note started while a key goes down belongs to that key, and ends when it is lifted. The
//    program may end it earlier. A noteOff for a note that belongs to another key is ignored.
//  - The other notes have no key. The program ends them, or the stop of the song, or the start of
//    another program.
//  - Several keys may reach one note. It is struck again at each attack, and ends with the last
//    one. A key pressed twice without a release is released oldest attack first.
//  - An attack is accepted only with the room that its release will need. A full output drops
//    attacks and other events, counts them, and never leaves a note or a pedal down.
//
// One thread. The constructor allocates, nothing else does. An event costs at most a visit of the
// notes and of the pedals held. Each block: begin, endSource if a keyboard has gone, route once
// the program has run, then output.
class NoteRouter {
  public:
    explicit NoteRouter(const NoteRouterOptions& options = {})
        : options_(options),
          limit_(std::size_t{options.eventsPerBlock} + options.heldNotes + options.heldPedals),
          outputs_(options.outputs), consumed_(options.eventsPerBlock) {
        notes_.reserve(options.heldNotes);
        pedals_.reserve(options.heldPedals);
        for (auto& output : outputs_)
            output.events.reserve(limit_);
    }
    void begin() noexcept {
        for (auto& output : outputs_)
            output.events.clear();
        std::fill(consumed_.begin(), consumed_.end(), std::uint8_t{0});
    }
    // The keyboard was unplugged, or its connection replaced: ends what it holds, and nothing else.
    void endSource(std::uint32_t source) noexcept {
        lift([&](const Note& n) { return n.keyed && n.key.source == source; }, 0, 0);
        liftPedals([&](const Pedal& p) { return p.keyed && p.source == source; }, 0);
    }
    void endAll() noexcept {
        lift([](const Note&) { return true; }, 0, 0);
        liftPedals([](const Pedal&) { return true; }, 0);
    }
    // The events that the program received, and what it asked. lostRelease: as in ProcessResult.
    void route(std::span<const MidiEvent> input, std::span<const Action> actions,
               bool lostRelease = false) noexcept {
        std::uint32_t done = 0;
        const auto finish = [&](std::uint32_t end) {
            for (; done < end && done < input.size(); ++done)
                if (finished(input[done]))
                    consume(done);
        };
        for (const auto& action : actions) {
            const bool caused = action.cause == CYAL_CAUSE_MIDI;
            // What a key releases comes after what the program does with it.
            finish(caused ? action.index : action.handled);
            const auto* event =
                caused && action.index < input.size() ? &input[action.index] : nullptr;
            if (!caused || event)
                apply(action, event);
        }
        finish(static_cast<std::uint32_t>(input.size()));
        if (lostRelease)
            endLoose(lastFrame());
        presses_ += input.size();
    }
    // In frame order. Each note has an identity of its own.
    [[nodiscard]] std::span<const MidiEvent> output(std::uint32_t index) const noexcept {
        return outputs_[index].events;
    }
    // Whether the program took this event, by its place in the block: it consumed it, passed it
    // on, or started a note with it; or this is the release of such a key. The application is
    // free to use the other ones.
    [[nodiscard]] bool consumed(std::uint32_t event) const noexcept {
        return event < consumed_.size() && consumed_[event];
    }
    [[nodiscard]] std::size_t heldNotes() const noexcept {
        return notes_.size();
    }
    [[nodiscard]] std::size_t heldPedals() const noexcept {
        return pedals_.size();
    }
    // Attacks and other events that found no room, since the start.
    [[nodiscard]] std::uint64_t lostAttacks() const noexcept {
        return lostAttacks_;
    }
    [[nodiscard]] std::uint64_t lostEvents() const noexcept {
        return lostEvents_;
    }

  private:
    struct Output {
        std::vector<MidiEvent> events;
        std::size_t owed = 0; // Releases that must still find room here.
    };
    struct Note {
        std::uint32_t output, channel;
        double number;
        std::uint32_t note; // Identity of the attack that sounds.
        bool keyed;
        MidiEvent key;       // The event of the key.
        std::uint64_t press; // The same for all the notes of one press.
        [[nodiscard]] bool sameOutput(const Note& o) const noexcept {
            return output == o.output && channel == o.channel && number == o.number;
        }
        [[nodiscard]] bool isKey(const MidiEvent& e) const noexcept {
            if (!keyed || key.port != e.port || key.source != e.source)
                return false;
            if (key.note != CYAL_NO_NOTE && e.note != CYAL_NO_NOTE)
                return key.note == e.note;
            return key.channel == e.channel && key.number == e.number;
        }
    };
    struct Pedal {
        std::uint32_t output, channel;
        double number;
        bool keyed;
        std::uint32_t source;
        [[nodiscard]] bool sameOutput(const Pedal& o) const noexcept {
            return output == o.output && channel == o.channel && number == o.number;
        }
    };
    static bool isPedal(double number) noexcept {
        return number == 64 || number == 66 || number == 67 || number == 69;
    }
    [[nodiscard]] bool room(const Output& output, std::size_t events,
                            std::size_t owed = 0) const noexcept {
        return output.events.size() + events + output.owed + owed <= limit_;
    }
    [[nodiscard]] std::uint32_t lastFrame() const noexcept {
        std::uint32_t last = 0;
        for (const auto& output : outputs_)
            if (!output.events.empty())
                last = std::max(last, output.events.back().frame);
        return last;
    }
    void apply(const Action& a, const MidiEvent* cause) noexcept {
        if (cause && (a.kind == CYAL_CONSUME || a.kind == CYAL_SEND ||
                      (a.kind == CYAL_NOTE_ON && cause->kind == CYAL_NOTE_ON)))
            consume(a.index);
        if (a.kind == CYAL_CONSUME)
            return;
        if (a.kind == CYAL_END_NOTES)
            return endLoose(a.frame);
        if (a.port >= outputs_.size() || (a.kind >= CYAL_MIDI_KINDS && a.kind != CYAL_SEND))
            return;
        if (a.kind == CYAL_SEND) {
            if (cause)
                send(a, *cause);
            return;
        }
        const MidiEvent e{a.frame,      0,        a.kind, a.channel, cause ? cause->source : 0,
                          CYAL_NO_NOTE, a.number, a.value};
        if (a.kind == CYAL_NOTE_ON)
            attack(a.port, e, cause && cause->kind == CYAL_NOTE_ON ? cause : nullptr, a.index);
        else if (a.kind == CYAL_NOTE_OFF)
            release(a.port, e, cause);
        else
            ordinary(a.port, e, cause != nullptr);
    }
    void send(const Action& a, const MidiEvent& e) noexcept {
        auto sent = e;
        sent.frame = a.frame;
        switch (e.kind) {
        case CYAL_NOTE_ON:
            sent.channel = std::max(e.channel, 1u);
            return attack(a.port, sent, &e, a.index);
        case CYAL_NOTE_OFF:
        case CYAL_NOTE_STOP: {
            const auto press = oldest(e);
            return lift(
                [&](const Note& n) {
                    return n.keyed && n.press == press && n.output == a.port && n.isKey(e);
                },
                a.frame, e.value);
        }
        case CYAL_NOTE_PRESSURE:
        case CYAL_NOTE_BEND:
        case CYAL_NOTE_VOLUME:
        case CYAL_NOTE_PAN:
        case CYAL_NOTE_TIMBRE:
        case CYAL_NOTE_EXPRESSION:
        case CYAL_NOTE_VIBRATO:
            // Reaches the notes that this key started, where they are.
            for (const auto& n : notes_)
                if (n.output == a.port && n.isKey(e)) {
                    sent.channel = n.channel;
                    sent.number = n.number;
                    sent.note = n.note;
                    add(outputs_[a.port], sent);
                }
            return;
        default:
            ordinary(a.port, sent, true);
        }
    }
    void add(Output& output, const MidiEvent& e) noexcept {
        if (room(output, 1))
            output.events.push_back(e);
        else
            ++lostEvents_;
    }
    void attack(std::uint32_t port, MidiEvent e, const MidiEvent* key,
                std::uint32_t index) noexcept {
        auto& output = outputs_[port];
        Note next{port,
                  e.channel,
                  e.number,
                  ++identity_,
                  key != nullptr,
                  key ? *key : MidiEvent{},
                  presses_ + index};
        const auto sounding = std::find_if(notes_.begin(), notes_.end(),
                                           [&](const Note& n) { return n.sameOutput(next); });
        // Started again without a key: still the same note.
        const auto loose = std::find_if(notes_.begin(), notes_.end(), [&](const Note& n) {
            return !key && !n.keyed && n.sameOutput(next);
        });
        const bool again = sounding != notes_.end(), known = loose != notes_.end();
        if ((!known && notes_.size() == options_.heldNotes) ||
            !room(output, again ? 2 : 1, known ? 0 : 1)) {
            ++lostAttacks_;
            return;
        }
        if (again) {
            output.events.push_back(end(*sounding, e.frame, 0));
            for (auto& n : notes_)
                if (n.sameOutput(next))
                    n.note = next.note;
        }
        e.kind = CYAL_NOTE_ON;
        e.port = port;
        e.note = next.note;
        output.events.push_back(e);
        if (!known) {
            notes_.push_back(next);
            ++output.owed;
        }
    }
    // The program ends a note itself.
    void release(std::uint32_t port, const MidiEvent& e, const MidiEvent* cause) noexcept {
        const auto same = [&](const Note& n) {
            return n.output == port && n.channel == e.channel && n.number == e.number;
        };
        const bool about = cause && (cause->kind == CYAL_NOTE_ON || cause->kind == CYAL_NOTE_OFF);
        const auto find = [&](auto accept) {
            return std::find_if(notes_.begin(), notes_.end(),
                                [&](const Note& n) { return same(n) && accept(n); });
        };
        auto found = notes_.end();
        if (about) {
            const auto press = oldest(*cause);
            found = find([&](const Note& n) { return n.isKey(*cause) && n.press == press; });
        }
        if (found == notes_.end())
            found = find([](const Note& n) { return !n.keyed; });
        if (found == notes_.end() && !about)
            found = find([](const Note&) { return true; });
        if (found == notes_.end())
            return;
        const auto* chosen = &*found;
        lift([&](const Note& n) { return &n == chosen; }, e.frame, e.value);
    }
    // The press that this key ends, or 0 when it started nothing.
    [[nodiscard]] std::uint64_t oldest(const MidiEvent& e) const noexcept {
        for (const auto& n : notes_) // In the order of the attacks.
            if (n.isKey(e))
                return n.press;
        return 0;
    }
    void consume(std::uint32_t event) noexcept {
        if (event < consumed_.size())
            consumed_[event] = 1;
    }
    // What an event of a key does by itself, after the program. True when it ends a note.
    bool finished(const MidiEvent& e) noexcept {
        if (e.kind == CYAL_NOTE_OFF || e.kind == CYAL_NOTE_STOP) {
            const auto press = oldest(e);
            lift([&](const Note& n) { return n.isKey(e) && n.press == press; }, e.frame, e.value);
            return press != 0;
        } else if (e.kind == CYAL_CONTROL_CHANGE && (e.number == 120 || e.number >= 123)) {
            lift(
                [&](const Note& n) {
                    return n.keyed && n.key.port == e.port && n.key.source == e.source &&
                           n.key.channel == e.channel;
                },
                e.frame, 0);
        }
        return false;
    }
    void endLoose(std::uint32_t frame) noexcept {
        lift([](const Note& n) { return !n.keyed; }, frame, 0);
        liftPedals([](const Pedal& p) { return !p.keyed; }, frame);
    }
    static MidiEvent end(const Note& n, std::uint32_t frame, double velocity) noexcept {
        return {frame,  n.output, CYAL_NOTE_OFF, n.channel, n.keyed ? n.key.source : 0,
                n.note, n.number, velocity};
    }
    // Forgets notes, and ends those that nothing else holds. Their room is reserved.
    template <class Match> void lift(Match match, std::uint32_t frame, double velocity) noexcept {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < notes_.size(); ++i) {
            const bool leaves = match(notes_[i]);
            const auto n = notes_[i];
            if (!leaves) {
                notes_[kept++] = n;
                continue;
            }
            auto& output = outputs_[n.output];
            --output.owed;
            const auto same = [&](const Note& o) { return o.sameOutput(n); };
            if (std::none_of(notes_.begin(), notes_.begin() + std::ptrdiff_t(kept), same) &&
                std::none_of(notes_.begin() + std::ptrdiff_t(i + 1), notes_.end(), same))
                output.events.push_back(end(n, frame, velocity));
        }
        notes_.erase(notes_.begin() + std::ptrdiff_t(kept), notes_.end());
    }
    template <class Match> void liftPedals(Match match, std::uint32_t frame) noexcept {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < pedals_.size(); ++i) {
            const auto p = pedals_[i];
            if (!match(p)) {
                pedals_[kept++] = p;
                continue;
            }
            auto& output = outputs_[p.output];
            --output.owed;
            const auto same = [&](const Pedal& o) { return o.sameOutput(p); };
            if (std::none_of(pedals_.begin(), pedals_.begin() + std::ptrdiff_t(kept), same) &&
                std::none_of(pedals_.begin() + std::ptrdiff_t(i + 1), pedals_.end(), same))
                output.events.push_back({frame, p.output, CYAL_CONTROL_CHANGE, p.channel, p.source,
                                         CYAL_NO_NOTE, p.number, 0});
        }
        pedals_.erase(pedals_.begin() + std::ptrdiff_t(kept), pedals_.end());
    }
    void ordinary(std::uint32_t port, MidiEvent e, bool keyed) noexcept {
        auto& output = outputs_[port];
        e.port = port;
        if (e.kind != CYAL_CONTROL_CHANGE || !isPedal(e.number))
            return add(output, e);
        const Pedal pedal{port, e.channel, e.number, keyed, keyed ? e.source : 0};
        const auto same = [&](const Pedal& p) { return p.sameOutput(pedal); };
        const auto own = std::find_if(pedals_.begin(), pedals_.end(), [&](const Pedal& p) {
            return same(p) && p.keyed == keyed && p.source == pedal.source;
        });
        if (e.value >= 0.5) {
            if (own != pedals_.end())
                return add(output, e);
            if (pedals_.size() == options_.heldPedals || !room(output, 1, 1)) {
                ++lostEvents_;
                return;
            }
            output.events.push_back(e);
            pedals_.push_back(pedal);
            ++output.owed;
            return;
        }
        if (own == pedals_.end()) {
            if (std::none_of(pedals_.begin(), pedals_.end(), same))
                add(output, e);
            return; // Another source still holds it.
        }
        pedals_.erase(own);
        --output.owed;
        if (std::none_of(pedals_.begin(), pedals_.end(), same))
            output.events.push_back(e);
    }
    NoteRouterOptions options_;
    std::size_t limit_; // Events of one output.
    std::vector<Output> outputs_;
    std::vector<std::uint8_t> consumed_;
    std::vector<Note> notes_; // In the order of the attacks.
    std::vector<Pedal> pedals_;
    std::uint64_t presses_ = 1; // Number of the next event received.
    std::uint32_t identity_ = 0;
    std::uint64_t lostAttacks_ = 0, lostEvents_ = 0;
};
} // namespace cyal
