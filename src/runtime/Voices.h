#pragma once
#include "runtime/Runtime.h"
#include <type_traits>
// Notes, and the voices that play them. Several copies of a node share its code; each one has a
// memory of its own. Only the modules that have voices contain this.
namespace cyal::runtime {
// Kinds of requests that only a voice makes, beside those of the actions.
inline constexpr std::uint32_t voiceEnd = 0x40, voiceGroup = 0x41, voiceMute = 0x42;
// State of a place, as in CyalNote. A leaving voice fades out: another note took its turn.
inline constexpr std::uint32_t vacant = 0, held = CYAL_HELD, sustained = CYAL_SUSTAINED,
                               released = CYAL_RELEASED, leaving = CYAL_LEAVING;
inline constexpr double fadeSeconds = 0.005;
// What the events of a note move: its bend, its pressure, its volume, its pan, its timbre, its
// expression and its vibrato, in the order of NoteValue.
inline constexpr std::uint32_t noteGlides = 7;
struct Limits {
    double minimum, maximum, initial;
};
inline constexpr Limits noteLimits[noteGlides] = {{-120, 120, 0}, {0, 1, 0}, {0, 4, 1}, {0, 1, 0.5},
                                                  {0, 1, 0.5},    {0, 1, 1}, {0, 1, 0}};
// Start of the memory of a voice. The program reads the first values.
struct Voice {
    double numbers[noteChannel]; // By NoteValue, as the next ones.
    std::int32_t wholes[noteHeld - noteChannel];
    std::uint8_t held;
    std::uint32_t ended; // The program asked for it: once this frame is computed.
    std::uint32_t state;
    std::uint32_t left; // Frames of a voice that fades out.
    std::uint32_t source, note, group;
    std::uint32_t moving;    // One of the glides below is on its way.
    std::uint32_t modulated; // One of the settings is not the same as for the other voices.
    double press;            // Number of the note that it plays.
    double lift;             // Velocity of the release, while the pedal holds the note.
    CyalGlide position;      // The key, on its way from the last one.
    CyalGlide glides[noteGlides];
};
// What a voice reads before its first note.
inline constexpr double firstNote[noteValues] = {60, 1, 60, 0, 0, 1, 0.5, 0.5, 1, 0, 0, 0, 1, 0, 0};
inline constexpr const char *voiceFormat = "cyal.voice.float64.1",
                            *glideFormat = "cyal.glide.float64.1",
                            *groupStateFormat = "cyal.keys.float64.1";
// After it, one for each parameter of the group: the modulation of this note alone.
struct Modulation {
    CyalGlide glide;
    std::uint32_t changed, reserved;
};
// A key that is down, for the voices that play one note at a time.
struct Press {
    double press, key, velocity, lift;
    std::uint32_t source, channel, note, state;
};
// What the notes of one channel of one keyboard share.
struct Channel {
    double bend, pressure; // -1 to 1, 0 to 1.
    std::uint32_t source, channel, used, pedal;
};
inline constexpr std::uint32_t maximumStack = 16, maximumChannels = 32, keyCount = 128;
// What a group knows of the notes.
struct Keys {
    double last, lastPress; // Key and number of the last note. 0: none yet.
    std::uint32_t limit;    // Voices heard at once.
    std::uint32_t active;   // Places that are not vacant.
    std::uint32_t moving, stacked;
    Press stack[maximumStack]; // The last one is heard.
    Channel channels[maximumChannels];
    std::uint32_t turns[keyCount]; // Notes already started, by key.
};
inline void copyBytes(void* to, const void* from, std::uint32_t begin, std::uint32_t end) noexcept {
    for (auto i = begin; i < end; ++i)
        *at<unsigned char>(to, i) = *at<unsigned char>(from, i);
}
inline std::uint32_t channelOf(const Voice& v) noexcept {
    return static_cast<std::uint32_t>(v.wholes[0]);
}
// One group at work.
class Choir {
  public:
    Choir(const Entry& entry, void* memory, std::uint32_t index) noexcept
        : entry_(entry), memory_(memory), index_(index), group_(entry.groups[index]),
          keys_(*at<Keys>(memory, group_.keys)), header_(*at<Header>(memory, 0)),
          bodies_(voiceBodiesOf(entry.shown.parameterCount)),
          first_(bodiesOf(entry).count + index * bodies_.count) {}
    Voice& voice(std::uint32_t place) const noexcept {
        return *at<Voice>(memory_, group_.place + std::uint64_t{place} * group_.stride);
    }
    [[nodiscard]] const Group& group() const noexcept {
        return group_;
    }
    [[nodiscard]] const Keys& keys() const noexcept {
        return keys_;
    }
    // --- Life of the instance ---
    void initialize() const noexcept {
        keys_ = {};
        for (std::uint32_t i = 0; i <= group_.places; ++i) {
            auto& v = voice(i);
            v = {};
            alone(v);
            neutral(v);
            for (std::uint32_t k = 0; k < noteChannel; ++k)
                v.numbers[k] = firstNote[k];
            for (std::uint32_t k = noteChannel; k < noteHeld; ++k)
                v.wholes[k - noteChannel] = static_cast<std::int32_t>(firstNote[k]);
        }
    }
    void limit(std::uint32_t voices) const noexcept {
        keys_.limit = voices && voices < group_.count ? voices : group_.count;
    }
    void reset() const noexcept {
        const auto most = keys_.limit;
        initialize();
        keys_.limit = most;
        auto& ready = model();
        for (std::uint32_t i = 0; i < group_.stateCount; ++i)
            write(&ready, group_.states[i], group_.states[i].initial);
        for (std::uint32_t i = 0; i < group_.objectCount; ++i)
            group_.objects[i].type->reset(at<void*>(&ready, group_.objects[i].offset));
        settle();
        // Every place holds values that make sense, even before its first note.
        for (std::uint32_t i = 0; i < group_.places; ++i)
            inherit(voice(i));
    }
    // The voice ready to start, with the present settings.
    void settle() const noexcept {
        auto& ready = model();
        for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
            (void)assign(ready, j);
        run(ready, bodies_.allSettings);
        run(ready, bodies_.allOwn);
    }
    // --- Settings ---
    // asked: by an event, which counts even when the value is the same.
    void take(std::uint32_t parameter, bool asked) const noexcept {
        const auto j = find(parameter);
        if (j == group_.parameterCount)
            return;
        (void)assign(model(), j);
        each([&](Voice& v) {
            if (v.modulated)
                modulation(v, j).changed = assign(v, j) || asked;
        });
    }
    // changed: for the voices without a modulation of their own.
    void follow(std::uint32_t parameter, bool changed) const noexcept {
        if (const auto j = find(parameter); j != group_.parameterCount) {
            if (changed)
                run(model(), bodies_.settings + parameter);
            each([&](Voice& v) {
                if (v.modulated)
                    return obey(v, j);
                if (!changed)
                    return;
                share(v);
                run(v, parameter);
            });
        }
        if (changed && group_.bend.offset &&
            group_.bend.offset == entry_.parameters[parameter].offset)
            each([&](Voice& v) { refresh(v); });
    }
    void transport(std::uint32_t kind) const noexcept {
        each([&](Voice& v) { run(v, bodies_.transport + kind); });
    }
    // Of the notes that have this identity. They may not have started: nothing happens then.
    void modulate(const CyalEvent& event) const noexcept {
        const auto j = find(event.parameter);
        if (j == group_.parameterCount)
            return;
        each([&](Voice& v) {
            if (v.note != event.note || v.state == leaving)
                return;
            auto& glide = modulation(v, j).glide;
            const auto from = valueOf(glide);
            const auto length =
                lengthOf(header_, *entry_.shown.parameters[event.parameter], event.ramp);
            v.modulated = 1; // Its settings are its own from now on.
            if (from != event.value && length) {
                glide = {from, event.value, length, 0};
                move(v);
                return;
            }
            glide = {event.value, event.value, 0, 0};
            modulation(v, j).changed = assign(v, j) || !event.ramp;
            obey(v, j);
        });
    }
    // --- Notes ---
    void play(const CyalMidi& e) const noexcept {
        switch (e.kind) {
        case CYAL_NOTE_ON:
            return press({header_.notes, e.number, e.value, 0, e.source, e.channel, e.note, held});
        case CYAL_NOTE_OFF:
        case CYAL_NOTE_STOP:
            return lift(e);
        case CYAL_CONTROL_CHANGE:
            return control(e);
        case CYAL_PRESSURE:
            changeChannel(e, [&](Channel& c) { c.pressure = runtime::limit(e.value, 0, 1); });
            return;
        case CYAL_PITCH_BEND:
            changeChannel(e, [&](Channel& c) { c.bend = runtime::limit(e.value, -1, 1); });
            return;
        case CYAL_NOTE_BEND:
            return express(e, 0);
        case CYAL_NOTE_PRESSURE:
            return express(e, 1);
        default:
            if (e.kind >= CYAL_NOTE_VOLUME && e.kind <= CYAL_NOTE_VIBRATO)
                express(e, e.kind - CYAL_NOTE_VOLUME + 2);
        }
    }
    // Whether something of this note is still to be heard.
    [[nodiscard]] bool carries(double press) const noexcept {
        for (std::uint32_t i = 0; i < keys_.stacked; ++i)
            if (keys_.stack[i].press == press)
                return true;
        bool found = false;
        each([&](const Voice& v) { found = found || v.press == press; });
        return found;
    }
    void mute(const Voice& by, std::uint32_t group) const noexcept {
        each([&](Voice& v) {
            if (v.group == group && v.press != by.press)
                leave(v);
        });
    }
    // --- Frames ---
    void move() const noexcept {
        if (!keys_.moving)
            return;
        keys_.moving = 0;
        each([&](Voice& v) {
            if (v.moving)
                advance(v);
            keys_.moving |= v.moving;
        });
    }
    void render(std::uint32_t begin, std::uint32_t end) const noexcept {
        auto* const* signals = at<float*>(memory_, entry_.signals);
        for (std::uint32_t c = 0; c < group_.outputCount; ++c)
            for (auto i = begin; i < end; ++i)
                signals[group_.sums[c]][i] = 0;
        each([&](Voice& v) { render(v, signals, begin, end); });
    }
    [[nodiscard]] bool reads(double revision) const noexcept {
        bool found = false;
        for (std::uint32_t k = 0; k < group_.objectCount; ++k)
            if (const auto& object = group_.objects[k]; object.type->reads)
                each([&](Voice& v) {
                    found = found || object.type->reads(at<void*>(&v, object.offset), revision);
                });
        return found;
    }
    // --- State ---
    double* save(double* to) const noexcept {
        for (std::uint32_t i = 0; i < group_.places; ++i)
            numbers(voice(i), [&](auto& x) { *to++ = static_cast<double>(x); });
        for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
            for (std::uint32_t i = 0; i < group_.places; ++i)
                numbers(modulation(voice(i), j).glide,
                        [&](auto& x) { *to++ = static_cast<double>(x); });
        numbers(keys_, [&](auto& x) { *to++ = static_cast<double>(x); });
        for (std::uint32_t k = 0; k < group_.stateCount; ++k)
            for (std::uint32_t i = 0; i < group_.places; ++i)
                *to++ = read(&voice(i), group_.states[k]);
        for (std::uint32_t k = 0; k < group_.objectCount; ++k) {
            const auto& object = group_.objects[k];
            for (std::uint32_t i = 0; i < group_.places; ++i) {
                double fields[maximumFields];
                object.type->save(at<void*>(&voice(i), object.offset), fields);
                for (std::uint32_t f = 0; f < object.type->fieldCount; ++f)
                    to[f * group_.places + i] = fields[f];
            }
            to += std::uint64_t{object.type->fieldCount} * group_.places;
        }
        return to;
    }
    // checks: changes nothing. Null when a value makes no sense.
    const double* restore(const double* from, bool checks) const noexcept {
        bool accepted = true;
        const auto take = [&](auto& x) {
            using T = std::remove_reference_t<decltype(x)>;
            const double value = *from++;
            if constexpr (sizeof(T) == sizeof(double)) {
                accepted = accepted && isFinite(value);
                x = value;
            } else {
                constexpr double most = static_cast<T>(-1) < T{0} ? 2147483647.0
                                        : sizeof(T) == 1          ? 1.0
                                                                  : 4294967295.0;
                constexpr double least = static_cast<T>(-1) < T{0} ? -2147483648.0 : 0.0;
                accepted = accepted && value >= least && value <= most && whole(value) == value;
                x = accepted ? static_cast<T>(value) : T{0};
            }
        };
        for (std::uint32_t i = 0; i < group_.places; ++i) {
            Voice v{};
            numbers(v, take);
            accepted = accepted && v.state <= leaving && accepts(v.position) &&
                       (v.state != leaving || v.left);
            for (const auto& glide : v.glides)
                accepted = accepted && accepts(glide);
            if (!checks)
                voice(i) = v;
        }
        for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
            for (std::uint32_t i = 0; i < group_.places; ++i) {
                Modulation m{};
                numbers(m.glide, take);
                accepted = accepted && accepts(m.glide);
                if (!checks)
                    modulation(voice(i), j) = m;
            }
        Keys next{};
        numbers(next, take);
        accepted = accepted && next.stacked <= maximumStack;
        if (!checks) {
            next.limit = keys_.limit;
            keys_ = next;
        }
        for (std::uint32_t k = 0; k < group_.stateCount; ++k)
            for (std::uint32_t i = 0; i < group_.places; ++i, ++from) {
                accepted = accepted && accepts(group_.states[k], *from);
                if (!checks)
                    write(&voice(i), group_.states[k], *from);
            }
        for (std::uint32_t k = 0; k < group_.objectCount; ++k) {
            const auto& object = group_.objects[k];
            for (std::uint32_t i = 0; i < group_.places; ++i) {
                double fields[maximumFields];
                for (std::uint32_t f = 0; f < object.type->fieldCount; ++f)
                    fields[f] = from[f * group_.places + i];
                accepted = object.type->restore(
                               checks ? nullptr : at<void*>(&voice(i), object.offset), fields) &&
                           accepted;
            }
            from += std::uint64_t{object.type->fieldCount} * group_.places;
        }
        if (!checks)
            resume();
        return accepted ? from : nullptr;
    }
    // Calls work(key, voice): one for each note, the oldest first. No voice for a key that waits:
    // only then does the key count.
    template <class F> void eachNote(F work) const noexcept {
        for (double last = 0;;) {
            const Press* key = nullptr;
            const Voice* played = nullptr;
            double next = largest;
            for (std::uint32_t i = 0; i < keys_.stacked; ++i)
                if (const auto& p = keys_.stack[i]; p.press > last && p.press < next) {
                    key = &p;
                    next = p.press;
                }
            each([&](const Voice& v) {
                if (v.press > last && v.press <= next &&
                    (v.press < next || !played || played->state == leaving)) {
                    played = &v;
                    next = v.press;
                }
            });
            if (next == largest)
                return;
            work(key, played);
            last = next;
        }
    }

  private:
    static constexpr std::uint32_t maximumFields = 64; // Of an object.
    Voice& model() const noexcept {
        return voice(group_.places);
    }
    static Modulation& modulation(Voice& v, std::uint32_t j) noexcept {
        return at<Modulation>(&v, sizeof(Voice))[j];
    }
    template <class F> void each(F work) const noexcept {
        for (std::uint32_t i = 0, left = keys_.active; left && i < group_.places; ++i)
            if (auto& v = voice(i); v.state != vacant) {
                --left;
                work(v);
            }
    }
    void run(Voice& v, std::uint32_t body) const noexcept {
        header_.group = index_; // For mute.
        entry_.eventCode(&entry_, memory_, &v, first_ + body);
    }
    // --- Settings ---
    // Place of a parameter among those that the voices read, or their number.
    [[nodiscard]] std::uint32_t find(std::uint32_t parameter) const noexcept {
        std::uint32_t j = 0;
        while (j < group_.parameterCount && group_.parameters[j].parameter != parameter)
            ++j;
        return j;
    }
    // Gives a voice the value of a parameter. True when it is another one.
    bool assign(Voice& v, std::uint32_t j) const noexcept {
        const auto& link = group_.parameters[j];
        const auto& setting = at<CyalSetting>(memory_, entry_.settings)[link.parameter];
        const Value place{link.offset, entry_.parameters[link.parameter].type, 0};
        const auto before = read(&v, place);
        write(&v, place,
              admitted(*entry_.shown.parameters[link.parameter],
                       valueOf(setting.base) + valueOf(setting.modulation) +
                           valueOf(modulation(v, j).glide)));
        return read(&v, place) != before;
    }
    // Runs what a setting of this voice alone changes.
    void obey(Voice& v, std::uint32_t j) const noexcept {
        auto& changed = modulation(v, j).changed;
        if (!changed)
            return;
        changed = 0;
        run(v, bodies_.settings + group_.parameters[j].parameter);
        run(v, group_.parameters[j].parameter);
    }
    // Without a modulation of its own.
    void alone(Voice& v) const noexcept {
        for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
            modulation(v, j) = {};
        v.modulated = 0;
    }
    // The settings of all the voices, with what is derived from them.
    void share(Voice& v) const noexcept {
        copyBytes(&v, &model(), group_.settings, group_.settingsEnd);
    }
    void inherit(Voice& v) const noexcept {
        copyBytes(&v, &model(), group_.own, group_.ownEnd);
        share(v);
    }
    [[nodiscard]] double rule(const Value& value) const noexcept {
        return value.offset ? read(memory_, value) : value.initial;
    }
    // --- Values of a note ---
    static void neutral(Voice& v) noexcept {
        for (std::uint32_t k = 0; k < noteGlides; ++k) {
            const auto initial = noteLimits[k].initial;
            v.glides[k] = {initial, initial, 0, 0};
            v.numbers[noteBend + k] = initial;
        }
    }
    void move(Voice& v) const noexcept {
        v.moving = keys_.moving = 1;
    }
    // Where the glides and the channel are now. Returns one bit for each value that changed.
    std::uint32_t place(Voice& v) const noexcept {
        const auto channel = channelOf(v.source, runtime::channelOf(v));
        double next[noteChannel];
        next[noteKey] = v.numbers[noteKey];
        next[noteVelocity] = v.numbers[noteVelocity];
        for (std::uint32_t k = 0; k < noteGlides; ++k)
            next[noteBend + k] = valueOf(v.glides[k]);
        next[noteBend] += channel.bend * rule(group_.bend);
        if (channel.pressure > next[notePressure])
            next[notePressure] = channel.pressure;
        next[notePitch] = valueOf(v.position) + next[noteBend];
        std::uint32_t changed = 0;
        for (std::uint32_t i = 0; i < noteChannel; ++i) {
            changed |= (v.numbers[i] != next[i] ? 1u : 0u) << i;
            v.numbers[i] = next[i];
        }
        return changed;
    }
    void refresh(Voice& v) const noexcept {
        const auto changed = place(v);
        for (std::uint32_t i = 0; i < noteChannel; ++i)
            if (changed >> i & 1)
                run(v, bodies_.values + i);
    }
    // One frame further. Every value moves before the first body that may read them.
    void advance(Voice& v) const noexcept {
        step(v.position);
        std::uint32_t moving = isMoving(v.position);
        for (auto& glide : v.glides) {
            step(glide);
            moving |= isMoving(glide) ? 1u : 0u;
        }
        const auto changed = place(v);
        if (v.modulated)
            for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
                if (auto& m = modulation(v, j); isMoving(m.glide)) {
                    step(m.glide);
                    m.changed = assign(v, j);
                    moving |= isMoving(m.glide) ? 1u : 0u;
                }
        for (std::uint32_t i = 0; i < noteChannel; ++i)
            if (changed >> i & 1)
                run(v, bodies_.values + i);
        if (v.modulated)
            for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
                obey(v, j);
        v.moving = moving;
    }
    template <class T>
    static bool concerns(const CyalMidi& e, const T& note, double key,
                         std::uint32_t channel) noexcept {
        if (e.note != CYAL_NO_NOTE)
            return note.note == e.note;
        return note.source == e.source && (!e.channel || channel == e.channel) && key == e.number;
    }
    static bool concerns(const CyalMidi& e, const Voice& v) noexcept {
        return concerns(e, v, v.numbers[noteKey], runtime::channelOf(v));
    }
    static bool concerns(const CyalMidi& e, const Press& p) noexcept {
        return concerns(e, p, p.key, p.channel);
    }
    void express(const CyalMidi& e, std::uint32_t k) const noexcept {
        const auto& limits = noteLimits[k];
        const auto to = runtime::limit(e.value, limits.minimum, limits.maximum);
        each([&](Voice& v) {
            if (!concerns(e, v))
                return;
            const auto from = valueOf(v.glides[k]);
            if (e.ramp && from != to) {
                v.glides[k] = {from, to, e.ramp, 0};
                move(v);
            } else {
                v.glides[k] = {to, to, 0, 0};
                refresh(v);
            }
        });
    }
    // --- Channels ---
    // The one of the keyboard without a channel stands for those that have said nothing.
    [[nodiscard]] Channel channelOf(std::uint32_t source, std::uint32_t number) const noexcept {
        Channel result{};
        for (const auto& c : keys_.channels)
            if (c.used && c.source == source) {
                if (c.channel == number)
                    return c;
                if (!c.channel)
                    result = c;
            }
        return result;
    }
    // Changes what the notes of a channel share, or of the whole keyboard without a channel.
    template <class F> void changeChannel(const CyalMidi& e, F work) const noexcept {
        Channel* found = nullptr;
        for (auto& c : keys_.channels)
            if (c.used && c.source == e.source && (c.channel == e.channel || !e.channel)) {
                if (c.channel == e.channel)
                    found = &c;
                work(c);
            }
        if (!found) {
            auto& c = spareChannel();
            c = channelOf(e.source, 0);
            c.source = e.source;
            c.channel = e.channel;
            c.used = 1;
            work(c);
        }
        each([&](Voice& v) {
            if (v.source == e.source && (!e.channel || runtime::channelOf(v) == e.channel))
                refresh(v);
        });
    }
    // One that no note uses when there is one.
    [[nodiscard]] Channel& spareChannel() const noexcept {
        for (auto& c : keys_.channels)
            if (!c.used)
                return c;
        for (auto& c : keys_.channels) {
            bool busy = false;
            each([&](const Voice& v) {
                busy = busy || (v.source == c.source && runtime::channelOf(v) == c.channel);
            });
            if (!busy)
                return c;
        }
        return keys_.channels[0];
    }
    void control(const CyalMidi& e) const noexcept {
        const auto of = [&](std::uint32_t source, std::uint32_t channel) {
            return source == e.source && (!e.channel || channel == e.channel);
        };
        const auto any = [&](const Voice& v) { return of(v.source, runtime::channelOf(v)); };
        if (e.number == 64) {
            changeChannel(e, [&](Channel& c) { c.pedal = e.value >= 0.5; });
            if (e.value < 0.5)
                lower(of, any);
        } else if (e.number == 121) {
            changeChannel(e, [&](Channel& c) { c.bend = c.pressure = c.pedal = 0; });
            lower(of, any);
        } else if (e.number == 120 || e.number == 123) {
            const bool now = e.number == 120;
            for (std::uint32_t i = keys_.stacked; i--;) // The keys that wait first go unheard.
                if (const auto& p = keys_.stack[i];
                    i + 1 < keys_.stacked && of(p.source, p.channel))
                    forget(i);
            if (keys_.stacked) {
                if (const auto& p = keys_.stack[keys_.stacked - 1]; of(p.source, p.channel))
                    drop(keys_.stacked - 1, now, 0);
            }
            each([&](Voice& v) {
                if (!any(v))
                    return;
                if (now)
                    leave(v);
                else if (v.state == held && group_.mode == poly)
                    free(v, 0);
            });
        }
    }
    // The pedal goes up.
    template <class Of, class Any> void lower(Of of, Any any) const noexcept {
        if (keys_.stacked)
            if (const auto p = keys_.stack[keys_.stacked - 1];
                p.state == sustained && of(p.source, p.channel))
                raise(keys_.stacked - 1, false, p.lift);
        each([&](Voice& v) {
            if (v.state == sustained && any(v))
                release(v, v.lift);
        });
    }
    // --- Voices ---
    [[nodiscard]] std::uint32_t heard() const noexcept {
        std::uint32_t count = 0;
        each([&](const Voice& v) { count += v.state != leaving; });
        return count;
    }
    // Fades out in a few milliseconds.
    void leave(Voice& v) const noexcept {
        if (v.state == leaving)
            return;
        v.state = leaving;
        v.left = fade();
    }
    [[nodiscard]] std::uint32_t fade() const noexcept {
        const auto frames = whole(fadeSeconds * header_.sampleRate + 0.5);
        return static_cast<std::uint32_t>(runtime::limit(frames, 1, maximumFrames));
    }
    void stop(Voice& v) const noexcept {
        v.state = vacant;
        --keys_.active;
        over({v.press, v.numbers[noteKey], 0, 0, v.source, runtime::channelOf(v), v.note, 0});
    }
    // Tells the end of a note that no group plays any more.
    void over(const Press& p) const noexcept {
        for (std::uint32_t i = 0; i < entry_.groupCount; ++i)
            if (const Choir other(entry_, memory_, i);
                other.group_.midiInput == group_.midiInput && other.carries(p.press))
                return;
        push(header_, {header_.frame, CYAL_NOTE_ENDED, group_.midiInput, p.channel, header_.cause,
                       header_.index, header_.handled, p.note, 0, p.source, p.key, 0});
    }
    void release(Voice& v, double velocity) const noexcept {
        v.state = released;
        v.held = 0;
        header_.arguments[0] = velocity;
        run(v, bodies_.off);
    }
    // The key of a voice goes up: the pedal may hold it.
    void free(Voice& v, double velocity) const noexcept {
        if (channelOf(v.source, runtime::channelOf(v)).pedal) {
            v.state = sustained;
            v.lift = velocity;
        } else {
            release(v, velocity);
        }
    }
    // The next voice to go, when another one needs its turn: released first, then held by the
    // pedal, then held; the oldest one.
    [[nodiscard]] const Voice* oldest() const noexcept {
        const Voice* result = nullptr;
        each([&](const Voice& v) {
            if (v.state != leaving && (!result || v.state > result->state ||
                                       (v.state == result->state && v.press < result->press)))
                result = &v;
        });
        return result;
    }
    [[nodiscard]] Voice& emptyPlace() const noexcept {
        Voice* last = nullptr;
        for (std::uint32_t i = 0; i < group_.places; ++i) {
            auto& v = voice(i);
            if (v.state == vacant)
                return v;
            if (v.state == leaving && (!last || v.left < last->left))
                last = &v;
        }
        stop(*last); // There are more places than voices heard at once.
        return *last;
    }
    // Where the glide of the next note starts.
    [[nodiscard]] double lastPitch() const noexcept {
        double result = keys_.last;
        each([&](const Voice& v) {
            if (v.press == keys_.lastPress)
                result = valueOf(v.position);
        });
        return result;
    }
    [[nodiscard]] CyalGlide glideTo(double key, double from) const noexcept {
        const auto length =
            keys_.lastPress && from != key
                ? whole(runtime::limit(rule(group_.glide), 0, 60) * header_.sampleRate + 0.5)
                : 0;
        if (!(length > 0))
            return {key, key, 0, 0};
        return {from, key, static_cast<std::uint32_t>(runtime::limit(length, 1, maximumFrames)), 0};
    }
    void remember(const Press& p) const noexcept {
        keys_.last = p.key;
        keys_.lastPress = p.press;
    }
    void start(const Press& p, std::int32_t turn) const noexcept {
        const auto parts = static_cast<std::uint32_t>(
            runtime::limit(whole(rule(group_.unison) + 0.5), 1, keys_.limit));
        if (heard() + parts > keys_.limit && !group_.steals)
            return;
        while (heard() + parts > keys_.limit) {
            const auto turnedOut = oldest()->press;
            each([&](Voice& v) {
                if (v.press == turnedOut)
                    leave(v);
            });
        }
        // Only the notes that are joined glide in legato, and this one starts a phrase.
        const auto position = glideTo(p.key, group_.mode == legato ? p.key : lastPitch());
        for (std::uint32_t part = 0; part < parts; ++part) {
            auto& v = emptyPlace();
            v = {};
            alone(v);
            inherit(v);
            for (std::uint32_t i = 0; i < entry_.shown.bufferCount; ++i)
                if (const auto& room = entry_.rooms[i]; room.group == index_ + 1)
                    empty(room, *at<Buffer>(&v, room.offset));
            ++keys_.active;
            v.numbers[noteVelocity] = runtime::limit(p.velocity, 0, 1);
            v.wholes[notePart - noteChannel] = static_cast<std::int32_t>(part);
            v.wholes[noteParts - noteChannel] = static_cast<std::int32_t>(parts);
            belong(v, p, turn, position);
            run(v, bodies_.on);
        }
        remember(p);
    }
    // The note that a voice plays from now on.
    void belong(Voice& v, const Press& p, std::int32_t turn,
                const CyalGlide& position) const noexcept {
        v.state = p.state;
        v.held = 1;
        v.press = p.press;
        v.source = p.source;
        v.note = p.note;
        v.lift = p.lift;
        v.numbers[noteKey] = p.key;
        v.wholes[0] = static_cast<std::int32_t>(p.channel);
        v.wholes[noteTurn - noteChannel] = turn;
        neutral(v);
        v.position = position;
        v.moving = 0;
        if (isMoving(position))
            move(v);
        (void)place(v);
        run(v, bodies_.allOwn);
    }
    // next: a new note, otherwise the last one of this key.
    [[nodiscard]] std::int32_t turnOf(double key, bool next) const noexcept {
        auto& turns = keys_.turns[placeOf(key + 0.5, keyCount)];
        const auto result = turns - (!next && turns);
        turns += next;
        return static_cast<std::int32_t>(result & 0x7FFFFFFFu);
    }
    void press(const Press& p) const noexcept {
        const auto turn = turnOf(p.key, true);
        if (group_.mode == poly)
            return start(p, turn);
        // A note that only the pedal holds gives way for good.
        Press gone{};
        if (keys_.stacked && (keys_.stack[keys_.stacked - 1].state == sustained))
            gone = keys_.stack[--keys_.stacked];
        else if (keys_.stacked == maximumStack)
            gone = remove(0);
        keys_.stack[keys_.stacked++] = p;
        hear(p, turn);
        if (gone.press)
            over(gone);
    }
    // One note at a time: this one, from now on.
    void hear(const Press& p, std::int32_t turn) const noexcept {
        bool continues = false;
        if (group_.mode == legato)
            each([&](const Voice& v) {
                continues = continues || v.state == held || v.state == sustained;
            });
        const auto position = glideTo(p.key, lastPitch());
        each([&](Voice& v) {
            if (!continues || (v.state != held && v.state != sustained))
                return leave(v);
            alone(v);
            share(v);
            belong(v, p, turn, position);
        });
        if (continues)
            remember(p);
        else
            start(p, turn);
    }
    Press remove(std::uint32_t index) const noexcept {
        const auto result = keys_.stack[index];
        --keys_.stacked;
        for (auto i = index; i < keys_.stacked; ++i)
            keys_.stack[i] = keys_.stack[i + 1];
        return result;
    }
    void forget(std::uint32_t index) const noexcept {
        over(remove(index));
    }
    // A key of the stack goes up, or its note stops at once. The one below is heard again.
    void raise(std::uint32_t index, bool now, double velocity) const noexcept {
        const bool wasHeard = index + 1 == keys_.stacked;
        const auto gone = remove(index);
        if (wasHeard && keys_.stacked) {
            const auto& below = keys_.stack[keys_.stacked - 1];
            hear(below, turnOf(below.key, false));
        } else if (wasHeard) {
            each([&](Voice& v) {
                if (now)
                    leave(v);
                else if (v.state == held || v.state == sustained)
                    release(v, velocity);
            });
        }
        over(gone);
    }
    void lift(const CyalMidi& e) const noexcept {
        const bool now = e.kind == CYAL_NOTE_STOP;
        const auto velocity = runtime::limit(e.value, 0, 1);
        if (group_.mode != poly) {
            for (std::uint32_t i = 0; i < keys_.stacked; ++i) {
                const auto& p = keys_.stack[i];
                if (concerns(e, p) && (p.state == held || now))
                    return drop(i, now, velocity);
            }
            if (!now)
                return;
        }
        if (now) {
            each([&](Voice& v) {
                if (concerns(e, v))
                    leave(v);
            });
            return;
        }
        double first = largest; // A single attack on each release: the oldest one.
        each([&](const Voice& v) {
            if (v.state == held && concerns(e, v) && v.press < first)
                first = v.press;
        });
        each([&](Voice& v) {
            if (v.state == held && v.press == first)
                free(v, velocity);
        });
    }
    // A key of the stack goes up: the pedal may hold the note that is heard.
    void drop(std::uint32_t index, bool now, double velocity) const noexcept {
        auto& p = keys_.stack[index];
        if (now || index + 1 < keys_.stacked || !channelOf(p.source, p.channel).pedal)
            return raise(index, now, velocity);
        if (p.state == sustained)
            return;
        p.state = sustained;
        p.lift = velocity;
        each([&](Voice& v) {
            if (v.press == p.press && v.state == held)
                free(v, velocity);
        });
    }
    // --- Frames ---
    void render(Voice& v, float* const* signals, std::uint32_t begin,
                std::uint32_t end) const noexcept {
        auto* elapsed =
            entry_.clock ? at<double>(memory_, entry_.clock[clockElapsed].offset) : nullptr;
        const double start = elapsed ? *elapsed : 0;
        const double playing = elapsed ? clockValue(entry_, memory_, clockMoving) : 0;
        auto* const* outputs = signals + entry_.shown.inputChannels + entry_.sums;
        for (auto from = begin; from < end;) {
            if (elapsed)
                *elapsed = start + playing * (from - begin);
            if (v.moving && from > begin)
                advance(v);
            auto to = v.moving ? from + 1 : end;
            const bool fades = v.state == leaving;
            if (fades && v.left < to - from)
                to = from + v.left;
            to = group_.renderCode(&entry_, memory_, &v, entry_.groupCount + 1 + index_, signals,
                                   outputs, from, to);
            for (std::uint32_t c = 0; c < group_.outputCount; ++c)
                add(signals[group_.sums[c]], outputs[c], from, to, fades ? v.left : 0);
            if (fades)
                v.left -= to - from;
            from = to;
            if (v.ended || (fades && !v.left)) {
                header_.frame = to - 1;
                stop(v);
                break;
            }
        }
        if (elapsed)
            *elapsed = start;
    }
    // left: frames before the silence, or 0 for a voice that does not fade out.
    void add(float* sum, const float* voice, std::uint32_t begin, std::uint32_t end,
             std::uint32_t left) const noexcept {
        if (!left) {
            for (auto i = begin; i < end; ++i)
                sum[i] += voice[i];
            return;
        }
        const auto slope = 1 / static_cast<float>(fade());
        for (auto i = begin; i < end; ++i)
            sum[i] += voice[i] * (static_cast<float>(left - (i - begin)) * slope);
    }
    // --- State ---
    template <class F> static void numbers(CyalGlide& g, F work) noexcept {
        work(g.from);
        work(g.to);
        work(g.length);
        work(g.elapsed);
    }
    template <class F> static void numbers(Voice& v, F work) noexcept {
        for (auto& x : v.numbers)
            work(x);
        for (auto& x : v.wholes)
            work(x);
        work(v.held);
        work(v.state);
        work(v.left);
        work(v.source);
        work(v.note);
        work(v.group);
        work(v.press);
        work(v.lift);
        numbers(v.position, work);
        for (auto& glide : v.glides)
            numbers(glide, work);
    }
    template <class F> static void numbers(Keys& k, F work) noexcept {
        work(k.last);
        work(k.lastPress);
        work(k.stacked);
        for (auto& p : k.stack) {
            for (auto* x : {&p.press, &p.key, &p.velocity, &p.lift})
                work(*x);
            for (auto* x : {&p.source, &p.channel, &p.note, &p.state})
                work(*x);
        }
        for (auto& c : k.channels) {
            work(c.bend);
            work(c.pressure);
            for (auto* x : {&c.source, &c.channel, &c.used, &c.pedal})
                work(*x);
        }
        for (auto& x : k.turns)
            work(x);
    }

  public:
    // Numbers saved for each voice, and for the keys.
    static constexpr std::uint32_t voiceNumbers = noteChannel + (noteHeld - noteChannel) + 8 +
                                                  4 * (1 + noteGlides),
                                   keyNumbers =
                                       3 + 8 * maximumStack + 6 * maximumChannels + keyCount;

  private:
    // One note at a time: the last one, over the others whose key is down.
    void gather() const noexcept {
        for (double last = 0;;) {
            const Voice* next = nullptr;
            each([&](const Voice& v) {
                if ((v.state == held || v.state == sustained) && v.press > last &&
                    (!next || v.press < next->press))
                    next = &v;
            });
            if (!next)
                break;
            last = next->press;
            if (keys_.stacked && keys_.stack[keys_.stacked - 1].state == sustained)
                --keys_.stacked;
            else if (keys_.stacked == maximumStack)
                (void)remove(0);
            keys_.stack[keys_.stacked++] = {last,
                                            next->numbers[noteKey],
                                            next->numbers[noteVelocity],
                                            next->lift,
                                            next->source,
                                            runtime::channelOf(*next),
                                            next->note,
                                            next->state};
        }
        each([&](Voice& v) {
            if (keys_.stacked && v.press != keys_.stack[keys_.stacked - 1].press)
                leave(v);
        });
    }
    // What the saved values do not say.
    void resume() const noexcept {
        for (std::uint32_t i = 0; i < group_.places; ++i) {
            auto& v = voice(i);
            if (v.state == vacant)
                continue;
            ++keys_.active;
            if (v.press > header_.notes)
                header_.notes = v.press;
            if (v.left > fade()) // Saved at another rate: never louder than the voice.
                v.left = fade();
            v.moving = isMoving(v.position);
            for (const auto& glide : v.glides)
                v.moving |= isMoving(glide) ? 1u : 0u;
            for (std::uint32_t j = 0; j < group_.parameterCount; ++j) {
                const auto& glide = modulation(v, j).glide;
                v.modulated |= isMoving(glide) || glide.to != 0 ? 1u : 0u;
                v.moving |= isMoving(glide) ? 1u : 0u;
            }
            keys_.moving |= v.moving;
        }
        if (keys_.lastPress > header_.notes)
            header_.notes = keys_.lastPress;
        for (std::uint32_t i = 0; i < keys_.stacked; ++i)
            if (keys_.stack[i].press > header_.notes)
                header_.notes = keys_.stack[i].press;
        settle();
        // Another program may have played these notes in another mode.
        if (group_.mode == poly)
            keys_.stacked = 0;
        else if (!keys_.stacked)
            gather();
        each([&](Voice& v) {
            share(v);
            if (v.modulated) {
                for (std::uint32_t j = 0; j < group_.parameterCount; ++j)
                    (void)assign(v, j);
                run(v, bodies_.allSettings);
            }
            run(v, bodies_.allOwn);
        });
    }
    const Entry& entry_;
    void* memory_;
    std::uint32_t index_;
    const Group& group_;
    Keys& keys_;
    Header& header_;
    VoiceBodies bodies_;
    std::uint32_t first_; // Of the bodies of the group.
};
// --- What the runtime calls ---
namespace voices {
template <class F> void eachGroup(const Entry& entry, void* memory, F work) noexcept {
    for (std::uint32_t i = 0; i < entry.groupCount; ++i)
        work(Choir(entry, memory, i));
}
inline void initialize(const Entry& entry, void* memory) noexcept {
    eachGroup(entry, memory, [](const Choir& c) { c.initialize(); });
}
inline void limit(const Entry& entry, void* memory, std::uint32_t voices) noexcept {
    eachGroup(entry, memory, [&](const Choir& c) { c.limit(voices); });
}
inline void reset(const Entry& entry, void* memory) noexcept {
    at<Header>(memory, 0)->notes = 0;
    eachGroup(entry, memory, [](const Choir& c) { c.reset(); });
}
inline void move(const Entry& entry, void* memory) noexcept {
    eachGroup(entry, memory, [](const Choir& c) { c.move(); });
}
inline void take(const Entry& entry, void* memory, std::uint32_t parameter, bool asked) noexcept {
    eachGroup(entry, memory, [&](const Choir& c) { c.take(parameter, asked); });
}
inline void follow(const Entry& entry, void* memory, std::uint32_t parameter,
                   bool changed) noexcept {
    eachGroup(entry, memory, [&](const Choir& c) { c.follow(parameter, changed); });
}
inline void transport(const Entry& entry, void* memory, std::uint32_t kind) noexcept {
    eachGroup(entry, memory, [&](const Choir& c) { c.transport(kind); });
}
inline void play(const Entry& entry, void* memory, const CyalMidi& e) noexcept {
    auto& header = *at<Header>(memory, 0);
    bool heard = false, carried = false;
    header.notes += e.kind == CYAL_NOTE_ON;
    eachGroup(entry, memory, [&](const Choir& c) {
        if (c.group().midiInput != e.port)
            return;
        c.play(e);
        heard = true;
    });
    if (!heard || e.kind != CYAL_NOTE_ON)
        return;
    // A note that nobody plays ends at once.
    eachGroup(entry, memory, [&](const Choir& c) {
        carried = carried || (c.group().midiInput == e.port && c.carries(header.notes));
    });
    if (!carried)
        push(header, {header.frame, CYAL_NOTE_ENDED, e.port, e.channel, header.cause, header.index,
                      header.handled, e.note, 0, e.source, e.number, 0});
}
inline void modulate(const Entry& entry, void* memory, const CyalEvent& e) noexcept {
    eachGroup(entry, memory, [&](const Choir& c) { c.modulate(e); });
}
inline void render(const Entry& entry, void* memory, std::uint32_t group, std::uint32_t begin,
                   std::uint32_t end) noexcept {
    Choir(entry, memory, group).render(begin, end);
}
inline double* save(const Entry& entry, const void* memory, double* values) noexcept {
    eachGroup(entry, const_cast<void*>(memory), [&](const Choir& c) { values = c.save(values); });
    return values;
}
inline const double* restore(const Entry& entry, void* memory, const double* values,
                             bool checks) noexcept {
    if (!checks)
        at<Header>(memory, 0)->notes = 0;
    eachGroup(entry, memory,
              [&](const Choir& c) { values = values ? c.restore(values, checks) : nullptr; });
    return values;
}
inline std::uint32_t sounding(const Entry& entry, const void* memory, CyalNote* notes,
                              std::uint32_t capacity) noexcept {
    std::uint32_t count = 0;
    for (std::uint32_t i = 0; i < entry.groupCount; ++i)
        Choir(entry, const_cast<void*>(memory), i).eachNote([&](const Press* p, const Voice* v) {
            if (count < capacity)
                notes[count] = v ? CyalNote{i,
                                            v->source,
                                            static_cast<std::uint32_t>(v->wholes[0]),
                                            v->note,
                                            v->state,
                                            0,
                                            v->numbers[noteKey],
                                            v->numbers[noteVelocity],
                                            v->numbers[notePitch]}
                                 : CyalNote{i, p->source, p->channel,  p->note, p->state,
                                            0, p->key,    p->velocity, p->key};
            ++count;
        });
    return count;
}
inline bool reads(const Entry& entry, const void* memory, double revision) noexcept {
    bool found = false;
    eachGroup(entry, const_cast<void*>(memory),
              [&](const Choir& c) { found = found || c.reads(revision); });
    return found;
}
} // namespace voices
inline constexpr VoiceWork voiceWork = {
    voices::initialize, voices::limit,     voices::reset,    voices::move,     voices::take,
    voices::follow,     voices::transport, voices::play,     voices::modulate, voices::render,
    voices::save,       voices::restore,   voices::sounding, voices::reads};
// Asked by the code of a voice.
inline void ask(void* memory, void* voice, std::uint32_t kind, double number) noexcept {
    const auto& header = *at<Header>(memory, 0);
    auto& v = *static_cast<Voice*>(voice);
    if (kind == voiceEnd)
        v.ended = 1;
    else if (kind == voiceGroup)
        v.group = static_cast<std::uint32_t>(limit(number, 0, 65535));
    else if (number > 0) // 0: no group.
        Choir(*header.entry, memory, header.group)
            .mute(v, static_cast<std::uint32_t>(limit(number, 0, 65535)));
}
} // namespace cyal::runtime
