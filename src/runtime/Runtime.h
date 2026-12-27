#pragma once
#include "cyal/Module.h"
#include <bit>
#include <cstdint>
#include <initializer_list>
// Life of an instance, the same for the evaluator and for compiled code: this file is built by
// the C++ compiler of the host and, as bitcode, into every module. It calls no library.
namespace cyal::runtime {
// Memory of a primitive that the program keeps by name, such as a filter.
struct ObjectType {
    std::uint32_t size = 0, alignment = 1, fieldCount = 0, reserved = 0;
    void (*reset)(void*) = nullptr;
    void (*save)(const void*, double* fields) = nullptr;
    // 0 when refused, without any change. A null object only checks the fields.
    std::int32_t (*restore)(void*, const double* fields) = nullptr;
    // Whether it still plays the content that has this revision. Null when it plays none.
    std::int32_t (*reads)(const void*, double revision) = nullptr;
};
// What an instance knows of a resource. A change takes some frames.
inline constexpr std::uint32_t maximumContents = 4; // The present one, and those still read.
struct Resource {
    const CyalContent* contents[maximumContents]; // Null: free.
    double rate;                                  // Of the instance.
    std::uint32_t channels;
    std::uint32_t present, before; // Places in the list, from 1. 0: silence.
    std::uint32_t elapsed, length; // Of the change. length is 0 once it is over.
    std::uint32_t reserved;
};
inline constexpr double changeSeconds = 0.01;
// Of the saved values: revision of `before`, elapsed and length.
inline constexpr const char* resourceFormat = "cyal.resource.float64.1";
inline constexpr std::uint32_t resourceValues = 3;
struct Value {
    std::uint32_t offset = 0, type = 0;
    double initial = 0;
};
struct Object {
    const ObjectType* type = nullptr;
    std::uint64_t offset = 0;
};
// Description of a delay or an array.
struct Room {
    std::uint32_t offset = 0; // Of its Buffer in the memory of the instance, or of the voice.
    std::uint32_t type = 0, isArray = 0;
    std::uint32_t length = 0;  // Of an array.
    std::uint32_t longest = 0; // Of a delay: place of the longest one in the memory, a double.
    std::uint32_t group = 0;   // Of the voices that have one each, from 1. 0: of the instance.
    double initial = 0;        // Of an array.
};
// In the memory of an instance. The values are in the storage.
struct Buffer {
    void* data;
    std::uint64_t offset; // In the storage.
    std::uint32_t length;
    std::uint32_t now, filled; // Of a delay: place of the next value, and how many are known.
    std::uint32_t reserved;
};
inline constexpr double maximumFrames = 1 << 28; // Of a delay, a latency or a block.
// Start of the memory of an instance.
inline constexpr std::uint32_t maximumArguments = 3;
struct Entry;
enum Stage : std::uint32_t { fresh, prepared, started };
struct Header {
    std::uint32_t stage, maximumFrames;
    double sampleRate, quality;
    double arguments[maximumArguments]; // Of the event being handled.
    void* storage;
    std::uint64_t storageSize;
    std::uint32_t running;  // A frame was computed since the last silence.
    std::uint32_t moving;   // Parameters on their way to another value.
    std::uint32_t changing; // Resources that go from one content to another one.
    std::uint32_t reserved;
    double notes; // Received so far by the voices: each one has its number.
    // The rest only lives during a block: where the actions go, and what causes them.
    CyalAction* actions;
    std::uint32_t capacity, count, frame, cause, index, handled, channel, lost;
    std::uint32_t group; // Of the voice being handled.
    const Entry* entry;
};
// Position of the song, kept as numbers of the instance. The position given by the host is the
// one of the frame where elapsed was 0; moving is 1 while the song plays, and 0 otherwise.
enum ClockField : std::uint8_t {
    clockBeat,
    clockTempo,
    clockIncrement,
    clockBarStart,
    clockBeatsPerBar,
    clockElapsed,
    clockMoving,
    clockFields
};
// Of the saved values above. Another meaning needs another format.
inline constexpr const char* songFormat = "cyal.song.float64.1";
// Computes the frames from begin to end, in this order, and returns the one after the last. The
// signals are the audio inputs, then those that one piece of the program leaves to another one.
using Render = std::uint32_t (*)(const Entry*, void* memory, void* voice, std::uint32_t piece,
                                 float* const* signals, float* const* outputs, std::uint32_t begin,
                                 std::uint32_t end);
// Voices that share the notes of a MIDI input. See Voices.h.
struct VoiceParameter {
    std::uint32_t parameter = 0, offset = 0; // Of the entry; its value in the memory of a voice.
};
enum Mode : std::uint32_t { poly, mono, legato };
struct Group {
    std::uint32_t count, places, mode, steals, midiInput;
    std::uint32_t parameterCount, stateCount, objectCount, outputCount;
    // In the memory of the instance: what is known of the notes, then the places, one after the
    // other. The last one is not played: it is a voice ready to start.
    std::uint32_t keys, place, stride;
    // In the memory of a voice, what a new one copies: its states, then the settings.
    std::uint32_t own, ownEnd, settings, settingsEnd;
    Value glide, bend, unison; // `initial` when the offset is 0.
    const VoiceParameter* parameters;
    const Value* states;
    const Object* objects;
    const std::uint32_t* sums; // For each output, the signal that receives the sum of the voices.
    Render renderCode;
};
// What an entry with voices adds to the life of an instance. A module without voices has none.
struct VoiceWork {
    void (*initialize)(const Entry&, void* memory);
    void (*limit)(const Entry&, void* memory, std::uint32_t voices);
    void (*reset)(const Entry&, void* memory);
    void (*move)(const Entry&, void* memory); // One frame further.
    // Gives the voices the value of a parameter, then runs what depends on it. asked: by an event,
    // which counts even when the value is the same.
    void (*take)(const Entry&, void* memory, std::uint32_t parameter, bool asked);
    void (*follow)(const Entry&, void* memory, std::uint32_t parameter, bool changed);
    void (*transport)(const Entry&, void* memory, std::uint32_t kind);
    void (*play)(const Entry&, void* memory, const CyalMidi&);
    void (*modulate)(const Entry&, void* memory, const CyalEvent&); // A single note.
    void (*render)(const Entry&, void* memory, std::uint32_t group, std::uint32_t begin,
                   std::uint32_t end);
    double* (*save)(const Entry&, const void* memory, double* values);
    // Null when refused. checks: changes nothing.
    const double* (*restore)(const Entry&, void* memory, const double* values, bool checks);
    std::uint32_t (*sounding)(const Entry&, const void* memory, CyalNote*, std::uint32_t capacity);
    bool (*reads)(const Entry&, const void* memory, double revision); // As ObjectType.
};
struct Entry {
    CyalEntry shown; // First: the host holds its address.
    std::uint32_t stateCount, objectCount;
    const Value* parameters; // As many as shown.parameterCount.
    const Value* states;
    const Object* objects;
    const Value* clock;             // As many as clockFields, or null.
    const Room* rooms;              // As many as shown.bufferCount.
    const std::uint32_t* resources; // As many as shown.resourceCount: places in the memory.
    // As many as shown.inputPorts: place of the bool that tells whether it has a cable, or 0.
    const std::uint32_t* connections;
    const Group* groups;
    const VoiceWork* voices; // Null without a group.
    // Written for each program: one more than the groups, null when there is nothing to do.
    const Render* stages;
    // Written for each program. 0 when a constant is refused.
    std::int32_t (*prepareCode)(const Entry*, void* memory);
    // voice: null for a body of the instance.
    void (*eventCode)(const Entry*, void* memory, void* voice, std::uint32_t body);
    // Places in the memory: the settings, the list of the moving ones, the addresses of the
    // signals, and two doubles computed by prepareCode.
    std::uint32_t settings, moving, signals, latency, tail;
    // Signals after the audio inputs: the sums and what the stages leave, then the outputs of the
    // voice being computed.
    std::uint32_t sums, voiceOutputs, groupCount;
};
// Bodies of events come in this order: one for each parameter, one for each kind of event of each
// MIDI input, one for each control, the start, the stop and the jump of the song, then every value
// derived from the parameters. The body of a parameter first computes those that read it.
struct Bodies {
    std::uint32_t midi, changes, transport, derived, count;
};
inline Bodies bodiesOf(std::uint32_t parameters, std::uint32_t midiInputs,
                       std::uint32_t controls) noexcept {
    const auto changes = parameters + midiInputs * CYAL_MIDI_KINDS;
    const auto transport = changes + controls;
    return {parameters, changes, transport, transport + 3, transport + 4};
}
inline Bodies bodiesOf(const Entry& entry) noexcept {
    const auto& e = entry.shown;
    return bodiesOf(e.parameterCount, e.midiInputs, e.controlCount);
}
// The bodies of each group of voices come after them, in this order: what each parameter changes
// in a voice, what it changes in the settings that voices share, the start, the stop and the jump
// of the song, the start and the release of the note, what each value of a note changes, then
// every derived value: the settings, and those that depend on the note.
struct VoiceBodies {
    std::uint32_t settings, transport, on, off, values, allSettings, allOwn, count;
};
enum NoteValue : std::uint8_t {
    noteKey, // Doubles.
    noteVelocity,
    notePitch,
    noteBend,
    notePressure,
    noteVolume,
    notePan,
    noteTimbre,
    noteExpression,
    noteVibrato,
    noteChannel, // Integers.
    notePart,
    noteParts,
    noteTurn,
    noteHeld, // A bool.
    noteValues
};
inline VoiceBodies voiceBodiesOf(std::uint32_t parameters) noexcept {
    const auto transport = 2 * parameters, values = transport + 5;
    return {parameters, transport,           transport + 3,           transport + 4,
            values,     values + noteValues, values + noteValues + 1, values + noteValues + 2};
}
inline const Entry& entryOf(const CyalEntry* shown) noexcept {
    return *reinterpret_cast<const Entry*>(shown);
}
template <class T> T* at(void* memory, std::uint64_t offset) noexcept {
    return reinterpret_cast<T*>(static_cast<unsigned char*>(memory) + offset);
}
template <class T> const T* at(const void* memory, std::uint64_t offset) noexcept {
    return reinterpret_cast<const T*>(static_cast<const unsigned char*>(memory) + offset);
}
// Towards zero, at most the limits of the type. 0 for NaN.
inline std::int32_t integer(double x) noexcept {
    return x != x ? 0
                  : static_cast<std::int32_t>(x < -2147483648.0  ? -2147483648.0
                                              : x > 2147483647.0 ? 2147483647.0
                                                                 : x);
}
// Towards zero. 0 when dividing by zero; the only result that is too large turns around.
inline std::int32_t quotient(std::int32_t a, std::int32_t b) noexcept {
    return b == 0    ? 0
           : b == -1 ? static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(a))
                     : a / b;
}
inline std::int32_t remainder(std::int32_t a, std::int32_t b) noexcept {
    return b == 0 || b == -1 ? 0 : a % b;
}
inline void write(void* memory, const Value& value, double number) noexcept {
    if (value.type == CYAL_FLOAT)
        *at<float>(memory, value.offset) = static_cast<float>(number);
    else if (value.type == CYAL_DOUBLE)
        *at<double>(memory, value.offset) = number;
    else if (value.type == CYAL_INT)
        *at<std::int32_t>(memory, value.offset) = integer(number);
    else
        *at<std::uint8_t>(memory, value.offset) = number != 0;
}
inline double read(const void* memory, const Value& value) noexcept {
    return value.type == CYAL_FLOAT    ? static_cast<double>(*at<float>(memory, value.offset))
           : value.type == CYAL_DOUBLE ? *at<double>(memory, value.offset)
           : value.type == CYAL_INT    ? *at<std::int32_t>(memory, value.offset)
                                       : *at<std::uint8_t>(memory, value.offset);
}
inline constexpr double largest = 1.7976931348623157e308, largestFloat = 3.4028234663852886e38;
inline bool isFinite(double value) noexcept {
    return value >= -largest && value <= largest; // False for NaN.
}
inline double limit(double value, double minimum, double maximum) noexcept {
    return value < minimum ? minimum : value > maximum ? maximum : value;
}
inline constexpr std::uint32_t nonFinite = 1, notZero = 2; // Of look below.
// The largest whole number that is not above x.
inline double whole(double x) noexcept {
    if (!(x > -4503599627370496.0 && x < 4503599627370496.0))
        return x; // Already whole, or not a number.
    const auto result = static_cast<double>(static_cast<std::int64_t>(x));
    return result > x ? result - 1 : result;
}
// What a parameter keeps of a value sent by the host. Doing it twice changes nothing.
inline double admitted(const CyalParameter& p, double value) noexcept {
    if (p.flags & CYAL_HAS_RANGE)
        value = limit(value, p.minimum, p.maximum);
    if (p.step > 0) {
        value = p.minimum + p.step * whole((value - p.minimum) / p.step + 0.5);
        if (value > p.maximum) // The last step is there in spite of the rounding.
            value = value - p.maximum < p.step * 1e-6 ? p.maximum : value - p.step;
    }
    if (p.type == CYAL_INT)
        return integer(whole(value + 0.5));
    // Limited first: converting a double beyond the largest float is undefined.
    const double most = p.type == CYAL_FLOAT ? largestFloat : largest;
    return limit(value, -most, most);
}
// What a signal contains: nonFinite, notZero. Works on the bits, so that long blocks are read
// several samples at a time.
inline std::uint32_t look(const float* samples, std::uint32_t count) noexcept {
    std::uint32_t infinite = 0, any = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto bits = std::bit_cast<std::uint32_t>(samples[i]);
        infinite |= (bits & 0x7F800000u) == 0x7F800000u;
        any |= bits & 0x7FFFFFFFu;
    }
    return (infinite ? nonFinite : 0) | (any ? notZero : 0);
}
// --- Delays and arrays ---
// Place of a value in an array: the whole part, inside the array. The first one for NaN.
inline std::uint32_t placeOf(double x, std::uint32_t length) noexcept {
    return !(x > 0) ? 0 : x >= length ? length - 1 : static_cast<std::uint32_t>(x);
}
inline double element(const void* values, std::uint32_t type, std::uint32_t length,
                      double place) noexcept {
    const auto i = placeOf(place, length);
    return type == CYAL_FLOAT    ? static_cast<double>(static_cast<const float*>(values)[i])
           : type == CYAL_DOUBLE ? static_cast<const double*>(values)[i]
           : type == CYAL_INT    ? static_cast<const std::int32_t*>(values)[i]
                                 : static_cast<const std::uint8_t*>(values)[i];
}
inline void setElement(void* values, std::uint32_t type, std::uint32_t length, double place,
                       double value) noexcept {
    const auto i = placeOf(place, length);
    if (type == CYAL_FLOAT)
        static_cast<float*>(values)[i] = static_cast<float>(value);
    else if (type == CYAL_DOUBLE)
        static_cast<double*>(values)[i] = value;
    else if (type == CYAL_INT)
        static_cast<std::int32_t*>(values)[i] = integer(value);
    else
        static_cast<std::uint8_t*>(values)[i] = value != 0;
}
inline void record(Buffer& b, float value) noexcept {
    static_cast<float*>(b.data)[b.now] = value;
    b.now = b.now + 1 == b.length ? 0 : b.now + 1;
    b.filled += b.filled < b.length;
}
// The value written `age` frames ago, on a straight line between two frames, and 0 before the
// first one. before: the one of the present frame is not there yet, the last one has an age of 1.
inline float recall(const Buffer& b, double age, bool before) noexcept {
    const double least = before, most = b.length - 2;
    if (!(age > least)) // The least for NaN as well.
        age = least;
    if (age > most)
        age = most;
    const auto frames = static_cast<std::uint32_t>(age);
    const auto part = static_cast<float>(age - frames);
    const auto ago = [&](std::uint32_t distance) { // From the next place, 1 to length.
        const auto place = b.now >= distance ? b.now - distance : b.now + b.length - distance;
        return distance <= b.filled ? static_cast<const float*>(b.data)[place] : 0.0f;
    };
    const auto distance = frames + (before ? 0u : 1u);
    const auto value = ago(distance);
    return part > 0 ? value + (ago(distance + 1) - value) * part : value;
}
// --- Parameters ---
inline double valueOf(const CyalGlide& glide) noexcept {
    if (glide.elapsed >= glide.length)
        return glide.to;
    const double part = static_cast<double>(glide.elapsed) / glide.length;
    return glide.from * (1 - part) + glide.to * part; // Never beyond the largest double.
}
// Gives the program the value of a parameter. True when it is another one.
inline bool update(const Entry& entry, void* memory, std::uint32_t parameter) noexcept {
    const auto& setting = at<CyalSetting>(memory, entry.settings)[parameter];
    const auto before = read(memory, entry.parameters[parameter]);
    write(memory, entry.parameters[parameter],
          admitted(*entry.shown.parameters[parameter],
                   valueOf(setting.base) + valueOf(setting.modulation)));
    return read(memory, entry.parameters[parameter]) != before;
}
inline bool isMoving(const CyalGlide& g) noexcept {
    return g.elapsed < g.length;
}
inline bool isMoving(const CyalSetting& s) noexcept {
    return isMoving(s.base) || isMoving(s.modulation);
}
// Runs what the value of a parameter changes. A voice may have another one.
inline void obey(const Entry& entry, void* memory, std::uint32_t parameter, bool changed) noexcept {
    if (changed)
        entry.eventCode(&entry, memory, nullptr, parameter);
    if (entry.voices)
        entry.voices->follow(entry, memory, parameter, changed);
}
// The list of the moving parameters stays in their order: nothing depends on the past.
inline void follow(const Entry& entry, void* memory, std::uint32_t parameter) noexcept {
    auto& count = at<Header>(memory, 0)->moving;
    auto* list = at<std::uint32_t>(memory, entry.moving);
    auto i = count;
    while (i && list[i - 1] > parameter)
        --i;
    if (i && list[i - 1] == parameter)
        return;
    for (auto j = count++; j > i; --j)
        list[j] = list[j - 1];
    list[i] = parameter;
}
inline void step(CyalGlide& g) noexcept {
    if (g.elapsed < g.length && ++g.elapsed == g.length)
        g = {g.to, g.to, 0, 0};
}
// One frame further. Every value moves before the first body that may read them.
inline void move(const Entry& entry, void* memory) noexcept {
    constexpr std::uint32_t changed = 0x80000000u;
    auto& header = *at<Header>(memory, 0);
    auto* list = at<std::uint32_t>(memory, entry.moving);
    const auto count = header.moving;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& setting = at<CyalSetting>(memory, entry.settings)[list[i]];
        step(setting.base);
        step(setting.modulation);
        const bool another = update(entry, memory, list[i]);
        if (entry.voices)
            entry.voices->take(entry, memory, list[i], false);
        list[i] |= another ? changed : 0;
    }
    std::uint32_t kept = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto parameter = list[i] & ~changed;
        obey(entry, memory, parameter, (list[i] & changed) != 0);
        if (isMoving(at<CyalSetting>(memory, entry.settings)[parameter]))
            list[kept++] = parameter;
    }
    header.moving = kept;
}
// Frames that an event takes to reach its value. The first values are there at once: nothing was
// heard with the other ones.
inline std::uint32_t lengthOf(const Header& header, const CyalParameter& p,
                              std::uint32_t ramp) noexcept {
    return ramp || !header.running
               ? ramp
               : static_cast<std::uint32_t>(
                     limit(whole(p.smoothing * header.sampleRate + 0.5), 0, maximumFrames));
}
inline void change(const Entry& entry, void* memory, const CyalEvent& event) noexcept {
    const auto& p = *entry.shown.parameters[event.parameter];
    auto& setting = at<CyalSetting>(memory, entry.settings)[event.parameter];
    auto& glide = event.kind == CYAL_BASE ? setting.base : setting.modulation;
    const double to = event.kind == CYAL_BASE ? admitted(p, event.value) : event.value;
    const double from = valueOf(glide);
    const auto length = lengthOf(*at<Header>(memory, 0), p, event.ramp);
    if (from == to || !length) {
        glide = {to, to, 0, 0};
        update(entry, memory, event.parameter);
        if (event.ramp) // On a ramp, the body only runs when the value changes.
            return;
        if (entry.voices)
            entry.voices->take(entry, memory, event.parameter, true);
        obey(entry, memory, event.parameter, true);
    } else {
        glide = {from, to, length, 0};
        follow(entry, memory, event.parameter);
    }
}
// --- Resources ---
inline Resource& resourceOf(const Entry& entry, void* memory, std::uint32_t index) noexcept {
    return *at<Resource>(memory, entry.resources[index]);
}
inline const CyalSound& soundOf(const CyalContent& content, std::uint32_t index) noexcept {
    return *at<CyalSound>(static_cast<const void*>(content.sounds),
                          std::uint64_t{index} * content.soundSize);
}
inline const CyalZone& zoneOf(const CyalContent& content, std::uint32_t index) noexcept {
    return *at<CyalZone>(static_cast<const void*>(content.zones),
                         std::uint64_t{index} * content.zoneSize);
}
// Place of the content that has this name, from 1. 0 when it is not there.
inline std::uint32_t placeOf(const Resource& r, double revision) noexcept {
    for (std::uint32_t i = 0; i < maximumContents; ++i)
        if (r.contents[i] && r.contents[i]->revision == revision)
            return i + 1;
    return 0;
}
inline bool isModel(std::uint32_t kind) noexcept {
    return kind == CYAL_NEURAL || kind == CYAL_SOUND_MODEL;
}
// What can be seen at once.
inline bool isWellFormed(const CyalContent& c) noexcept {
    if (c.size < sizeof(CyalContent) || c.kind >= CYAL_RESOURCE_KINDS || !c.sounds ||
        !c.soundCount || c.soundSize < sizeof(CyalSound) ||
        !(c.revision >= 1 && c.revision <= 9007199254740992.0) || whole(c.revision) != c.revision)
        return false;
    return c.kind == CYAL_MULTISAMPLE ? !c.zoneCount || (c.zones && c.zoneSize >= sizeof(CyalZone))
                                      : !c.zoneCount && c.soundCount == 1;
}
inline bool suits(const CyalResource& wanted, const CyalContent& c) noexcept {
    if (!isWellFormed(c) || c.kind != wanted.kind)
        return false;
    if (!isModel(c.kind) || !*wanted.format)
        return true;
    const auto* format = c.format;
    for (const auto* p = wanted.format; format && *p == *format; ++p, ++format)
        if (!*p)
            return true;
    return false;
}
inline bool loops(std::uint32_t start, std::uint32_t end, std::uint32_t fade,
                  std::uint32_t frames) noexcept {
    return !end ? !start && !fade
                : start < end && end <= frames && fade <= start && fade <= end - start;
}
inline bool makesSense(const CyalSound& s, std::uint32_t kind) noexcept {
    const bool model = isModel(kind), table = kind == CYAL_WAVETABLE;
    if (!s.samples || !s.channels || s.channels > (model ? 65536u : 64u) || !s.frames ||
        s.frames > maximumFrames || !s.levels || s.levels > 24 || (model && s.levels != 1) ||
        !loops(s.loopStart, s.loopEnd, s.loopFade, s.frames) || !isFinite(s.key) ||
        (table ? s.cycle < 2 || s.frames % s.cycle : s.cycle != 0) ||
        (!model && !(s.sampleRate > 0 && isFinite(s.sampleRate))))
        return false;
    for (std::uint32_t level = 0; level < s.levels; ++level)
        for (std::uint32_t c = 0; c < s.channels; ++c) {
            const auto* samples = s.samples[level * s.channels + c];
            const auto frames = table ? s.frames
                                      : static_cast<std::uint32_t>(
                                            (s.frames + (std::uint64_t{1} << level) - 1) >> level);
            if (!samples || (look(samples, frames) & nonFinite) != 0)
                return false;
        }
    return true;
}
inline bool makesSense(const CyalZone& z, const CyalContent& c) noexcept {
    if (z.sound >= c.soundCount)
        return false;
    const auto frames = soundOf(c, z.sound).frames;
    for (const double x : {z.velocityFadeIn, z.velocityFadeOut, z.gain, z.releaseDecay})
        if (!(x >= 0 && isFinite(x)))
            return false;
    return z.trigger <= CYAL_ON_RELEASE && z.lowKey <= z.highKey && z.lowVelocity >= 0 &&
           z.lowVelocity <= z.highVelocity && z.highVelocity <= 1 && isFinite(z.key) &&
           z.pan >= -1 && z.pan <= 1 && z.start < z.end && z.end <= frames &&
           z.endFade <= z.end - z.start && loops(z.loopStart, z.loopEnd, z.loopFade, frames) &&
           z.turns && z.turn < z.turns;
}
// Reads every sample.
inline bool makesSense(const CyalContent& content) noexcept {
    bool result = isWellFormed(content);
    for (std::uint32_t i = 0; result && i < content.soundCount; ++i)
        result = makesSense(soundOf(content, i), content.kind);
    for (std::uint32_t i = 0; result && i < content.zoneCount; ++i)
        result = makesSense(zoneOf(content, i), content);
    return result;
}
inline std::uint32_t examine(const CyalEntry* shown, std::uint32_t index,
                             const CyalContent* content) noexcept {
    if (index >= shown->resourceCount)
        return CYAL_UNKNOWN_PORT;
    return content && suits(*shown->resources[index], *content) && makesSense(*content)
               ? CYAL_OK
               : CYAL_WRONG_CONTENT;
}
inline void arrive(Resource& r) noexcept {
    r.before = r.elapsed = r.length = 0;
}
// One frame further. The new content is alone once the last frame of the change is there.
inline void changeOn(const Entry& entry, void* memory) noexcept {
    auto& header = *at<Header>(memory, 0);
    for (std::uint32_t i = 0; i < entry.shown.resourceCount; ++i)
        if (auto& r = resourceOf(entry, memory, i); r.length && ++r.elapsed >= r.length) {
            arrive(r);
            --header.changing;
        }
}
inline std::uint32_t give(const CyalEntry* shown, void* memory, std::uint32_t index,
                          const CyalContent* content) noexcept {
    if (index >= shown->resourceCount)
        return CYAL_UNKNOWN_PORT;
    if (content && !suits(*shown->resources[index], *content))
        return CYAL_WRONG_CONTENT;
    auto& header = *at<Header>(memory, 0);
    auto& r = resourceOf(entryOf(shown), memory, index);
    std::uint32_t place = 0, vacancy = 0;
    for (std::uint32_t i = 0; content && i < maximumContents; ++i) {
        if (r.contents[i] == content)
            place = i + 1;
        else if (r.contents[i] && r.contents[i]->revision == content->revision)
            return CYAL_WRONG_CONTENT; // Two contents of the same name.
        if (!r.contents[i] && !vacancy)
            vacancy = i + 1;
    }
    if (place == r.present && (place || !content))
        return CYAL_OK;
    if (r.length || (content && !place && !vacancy))
        return CYAL_NOT_YET;
    if (content && !place) {
        place = vacancy;
        r.contents[place - 1] = content;
    }
    if (header.running) { // Something is heard: no jump.
        r.before = r.present;
        r.elapsed = 0;
        r.length = static_cast<std::uint32_t>(
            limit(whole(changeSeconds * header.sampleRate + 0.5), 1, maximumFrames));
        ++header.changing;
    }
    r.present = place;
    return CYAL_OK;
}
inline std::uint32_t takeBack(const CyalEntry* shown, void* memory, std::uint32_t index,
                              const CyalContent* content) noexcept {
    if (index >= shown->resourceCount)
        return CYAL_UNKNOWN_PORT;
    const auto& entry = entryOf(shown);
    auto& r = resourceOf(entry, memory, index);
    for (std::uint32_t i = 0; i < maximumContents; ++i) {
        if (!content || r.contents[i] != content)
            continue;
        if (r.present == i + 1 || r.before == i + 1)
            return CYAL_NOT_YET;
        for (std::uint32_t k = 0; k < entry.objectCount; ++k)
            if (const auto& object = entry.objects[k];
                object.type->reads &&
                object.type->reads(at<void*>(memory, object.offset), content->revision))
                return CYAL_NOT_YET;
        if (entry.voices && entry.voices->reads(entry, memory, content->revision))
            return CYAL_NOT_YET;
        r.contents[i] = nullptr;
    }
    return CYAL_OK;
}
// --- Life of an instance ---
// A voice has a copy of its own.
inline Buffer& bufferOf(const Entry& entry, void* memory, std::uint32_t index,
                        std::uint32_t copy) noexcept {
    const auto& room = entry.rooms[index];
    if (room.group) {
        const auto& group = entry.groups[room.group - 1];
        memory = at<void*>(memory, group.place + std::uint64_t{copy} * group.stride);
    }
    return *at<Buffer>(memory, room.offset);
}
template <class F> void eachBuffer(const Entry& entry, void* memory, F work) noexcept {
    for (std::uint32_t i = 0; i < entry.shown.bufferCount; ++i)
        for (std::uint32_t c = 0; c < entry.shown.buffers[i]->copies; ++c)
            work(entry.rooms[i], bufferOf(entry, memory, i, c));
}
inline void empty(const Room& room, Buffer& buffer) noexcept {
    buffer.now = buffer.filled = 0;
    if (room.isArray)
        for (std::uint32_t k = 0; k < buffer.length; ++k)
            setElement(buffer.data, room.type, buffer.length, k, room.initial);
}
inline void derive(const Entry& entry, void* memory) noexcept {
    entry.eventCode(&entry, memory, nullptr, bodiesOf(entry).derived);
}
inline void reset(const CyalEntry* shown, void* memory) noexcept {
    const auto& entry = entryOf(shown);
    auto& header = *at<Header>(memory, 0);
    for (std::uint32_t i = 0; i < shown->parameterCount; ++i) {
        auto& s = at<CyalSetting>(memory, entry.settings)[i];
        s = {{s.base.to, s.base.to, 0, 0}, {s.modulation.to, s.modulation.to, 0, 0}};
        update(entry, memory, i);
    }
    header.running = header.moving = header.changing = 0;
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i)
        arrive(resourceOf(entry, memory, i));
    for (std::uint32_t i = 0; i < entry.stateCount; ++i)
        write(memory, entry.states[i], entry.states[i].initial);
    for (std::uint32_t i = 0; i < entry.objectCount; ++i)
        entry.objects[i].type->reset(at<void*>(memory, entry.objects[i].offset));
    if (header.stage != started)
        return;
    derive(entry, memory);
    eachBuffer(entry, memory, empty);
    if (entry.voices)
        entry.voices->reset(entry, memory);
}
inline void initialize(const CyalEntry* shown, void* memory) noexcept {
    const auto& entry = entryOf(shown);
    *at<Header>(memory, 0) = {};
    for (std::uint32_t i = 0; i < shown->parameterCount; ++i) {
        const double initial = admitted(*shown->parameters[i], shown->parameters[i]->initial);
        at<CyalSetting>(memory, entry.settings)[i] = {{initial, initial, 0, 0}, {0, 0, 0, 0}};
        update(entry, memory, i);
    }
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i) {
        auto& r = resourceOf(entry, memory, i);
        r = {};
        r.channels = shown->resources[i]->channels;
    }
    if (entry.voices)
        entry.voices->initialize(entry, memory);
    eachBuffer(entry, memory, [](const Room&, Buffer& buffer) { buffer = {}; });
}
// Of a block, at the start of the storage. The first one is silent.
inline std::uint32_t signalArrays(const Entry& entry) noexcept {
    return (entry.shown.inputChannels != 0) + entry.sums + entry.voiceOutputs;
}
inline std::uint32_t prepare(const CyalEntry* shown, void* memory, const CyalPreparation* asked,
                             CyalPrepared* answer) noexcept {
    const auto& entry = entryOf(shown);
    auto& header = *at<Header>(memory, 0);
    if (asked->size < sizeof(CyalPreparation) || answer->size < sizeof(CyalPrepared))
        return CYAL_WRONG_STRUCTURE;
    header.stage = fresh;
    if (!(isFinite(asked->sampleRate) && asked->sampleRate > 0) || !asked->maximumFrames ||
        asked->maximumFrames > maximumFrames || asked->quality > CYAL_OFFLINE)
        return CYAL_PREPARATION_REFUSED;
    header.sampleRate = asked->sampleRate;
    header.quality = asked->quality;
    header.maximumFrames = asked->maximumFrames;
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i)
        resourceOf(entry, memory, i).rate = asked->sampleRate;
    if (!entry.prepareCode(&entry, memory))
        return CYAL_PREPARATION_REFUSED;
    if (entry.voices)
        entry.voices->limit(entry, memory, asked->voices);
    // The storage: silence for the inputs without a signal, the signals that the pieces of the
    // program leave to each other, then every buffer.
    std::uint64_t size = 0;
    const auto reserve = [&](std::uint64_t bytes) {
        const auto place = size;
        size +=
            (bytes + CYAL_STORAGE_ALIGNMENT - 1) / CYAL_STORAGE_ALIGNMENT * CYAL_STORAGE_ALIGNMENT;
        return place;
    };
    for (std::uint32_t i = 0; i < signalArrays(entry); ++i)
        reserve(std::uint64_t{header.maximumFrames} * sizeof(float));
    bool refused = false;
    eachBuffer(entry, memory, [&](const Room& room, Buffer& buffer) {
        buffer.length = room.length;
        if (!room.isArray) {
            const double longest = *at<double>(memory, room.longest);
            if (!(longest >= 0 && longest <= maximumFrames)) {
                refused = true;
                return;
            }
            // Two more: the value of the present frame, and the one after the longest delay.
            buffer.length = static_cast<std::uint32_t>(-whole(-(longest < 1 ? 1 : longest))) + 2;
        }
        const std::uint64_t bytes = room.type == CYAL_DOUBLE ? sizeof(double)
                                    : room.type == CYAL_BOOL ? 1
                                                             : sizeof(float);
        buffer.offset = reserve(buffer.length * bytes);
    });
    if (refused)
        return CYAL_PREPARATION_REFUSED;
    const double latency = *at<double>(memory, entry.latency),
                 tail = *at<double>(memory, entry.tail);
    if (!(latency <= maximumFrames))
        return CYAL_PREPARATION_REFUSED;
    answer->latency = static_cast<std::uint32_t>(latency);
    answer->tail = tail < CYAL_ENDLESS ? static_cast<std::uint32_t>(-whole(-tail)) : CYAL_ENDLESS;
    answer->reserved = 0;
    answer->storageSize = header.storageSize = size;
    header.stage = prepared;
    return CYAL_OK;
}
inline void* exchange(const CyalEntry* shown, void* memory, void* storage) noexcept {
    const auto& entry = entryOf(shown);
    auto& header = *at<Header>(memory, 0);
    auto* before = header.storage;
    header.storage = storage;
    const auto silent = shown->inputChannels != 0;
    const auto stride = (header.maximumFrames * sizeof(float) + CYAL_STORAGE_ALIGNMENT - 1) /
                        CYAL_STORAGE_ALIGNMENT * CYAL_STORAGE_ALIGNMENT;
    for (std::uint32_t i = 0; i < entry.sums + entry.voiceOutputs; ++i)
        at<float*>(memory, entry.signals)[shown->inputChannels + i] =
            at<float>(storage, (silent + i) * stride);
    eachBuffer(entry, memory, [&](const Room&, Buffer& buffer) {
        buffer.data = at<void*>(storage, buffer.offset);
    });
    return before;
}
inline std::uint32_t start(const CyalEntry* shown, void* memory, void* storage) noexcept {
    auto& header = *at<Header>(memory, 0);
    if (header.stage == fresh || (header.storageSize && !storage))
        return CYAL_NOT_PREPARED;
    exchange(shown, memory, storage);
    if (shown->inputChannels)
        for (std::uint32_t i = 0; i < header.maximumFrames; ++i)
            static_cast<float*>(storage)[i] = 0;
    header.stage = started;
    reset(shown, memory);
    return CYAL_OK;
}
inline void view(const CyalEntry* shown, const void* memory, std::uint32_t index,
                 std::uint32_t copy, CyalView* result) noexcept {
    const auto& entry = entryOf(shown);
    const auto& buffer = bufferOf(entry, const_cast<void*>(memory), index, copy);
    const bool isArray = entry.rooms[index].isArray != 0;
    result->data = buffer.data;
    result->length = buffer.length;
    result->now = buffer.now;
    result->filled = isArray ? buffer.length : buffer.filled;
    result->reserved = result->reserved2 = 0;
}
inline std::uint32_t place(const CyalEntry* shown, void* memory, std::uint32_t index,
                           std::uint32_t copy, std::uint32_t now, std::uint32_t filled) noexcept {
    const auto& entry = entryOf(shown);
    if (at<Header>(memory, 0)->stage != started)
        return CYAL_NOT_PREPARED;
    if (copy >= shown->buffers[index]->copies)
        return CYAL_WRONG_STATE;
    auto& buffer = bufferOf(entry, memory, index, copy);
    if (now >= buffer.length || filled > buffer.length)
        return CYAL_WRONG_STATE;
    if (!entry.rooms[index].isArray) {
        buffer.now = now;
        buffer.filled = filled;
    }
    return CYAL_OK;
}
// --- Actions ---
inline constexpr std::uint32_t channelGiven = 0x100; // Added to a kind.
// The whole number nearest to x. False outside of the limits, and for NaN.
inline bool nearest(double& x, int minimum, int maximum) noexcept {
    if (!(x >= minimum - 0.5 && x < maximum + 0.5))
        return false;
    x = static_cast<int>(x - minimum + 0.5) + minimum;
    return true;
}
// In frame order, after those of the same frame: a stage of the program may come after others that
// went further. The earliest ones stay when the list is full.
inline void push(Header& h, const CyalAction& action) noexcept {
    if (h.count == h.capacity) {
        const auto* last = h.count ? h.actions + h.count - 1 : &action;
        const auto lost = last->frame > action.frame ? last->kind : action.kind;
        h.lost |= CYAL_LOST_ACTIONS;
        if (lost == CYAL_NOTE_OFF || lost == CYAL_END_NOTES)
            h.lost |= CYAL_LOST_RELEASE;
        if (last->frame <= action.frame)
            return;
        --h.count;
    }
    auto place = h.count++;
    for (; place && h.actions[place - 1].frame > action.frame; --place)
        h.actions[place] = h.actions[place - 1];
    h.actions[place] = action;
}
// Called by the program. What has no meaning in MIDI, such as a key above 127, is left out.
inline void emit(void* memory, std::uint32_t kind, std::uint32_t port, double number, double value,
                 double channel) noexcept {
    auto& h = *at<Header>(memory, 0);
    if (kind & channelGiven) {
        kind &= ~channelGiven;
        if (!nearest(channel, 1, 16))
            return;
    } else {
        channel = h.channel ? h.channel : 1;
    }
    if (value != value) {
        if (kind != CYAL_NOTE_OFF)
            return;
        value = 0; // A note ends whatever the velocity.
    }
    if (kind < CYAL_MIDI_KINDS) {
        if (!nearest(number, 0, 127))
            return;
        value = limit(value, kind == CYAL_PITCH_BEND ? -1 : 0, 1);
    } else if (!isFinite(value)) {
        return;
    }
    push(h, {h.frame, kind, port, static_cast<std::uint32_t>(channel), h.cause, h.index, h.handled,
             CYAL_NO_NOTE, 0, 0, number, value});
}
// --- The song ---
inline double clockValue(const Entry& entry, const void* memory, ClockField field) noexcept {
    return *at<double>(memory, entry.clock[field].offset);
}
inline double absolute(double x) noexcept {
    return x < 0 ? -x : x;
}
// Whether the position given is the one already known, to the rounding of the host. The program
// then goes on counting from the same frame: the size of the blocks changes nothing.
inline bool expected(const Entry& entry, const void* memory, const CyalTransport& t) noexcept {
    const auto known = [&](ClockField field) { return clockValue(entry, memory, field); };
    const double n = known(clockElapsed), increment = known(clockIncrement);
    const double beats = (known(clockTempo) * n + increment * n * (n - 1) / 2) /
                         (60 * at<Header>(memory, 0)->sampleRate);
    constexpr double tolerance = 1e-6;
    // Later bars start a whole number of bars after the one known.
    const double bar = known(clockBeatsPerBar);
    double shift = t.barStart - known(clockBarStart);
    if (bar > 0)
        shift -= bar * whole(shift / bar + 0.5);
    return !(t.flags & CYAL_JUMP) && ((t.flags & CYAL_PLAYING) != 0) == (known(clockMoving) != 0) &&
           absolute(t.beat - known(clockBeat) - beats) < tolerance &&
           absolute(t.tempo - known(clockTempo) - increment * n) < tolerance &&
           absolute(shift) < tolerance && t.tempoIncrement == increment && t.beatsPerBar == bar;
}
inline void follow(const Entry& entry, void* memory, const CyalTransport& t) noexcept {
    if (expected(entry, memory, t))
        return;
    const bool playing = (t.flags & CYAL_PLAYING) != 0;
    const bool before = clockValue(entry, memory, clockMoving) != 0;
    const double values[clockFields] = {t.beat,        t.tempo, t.tempoIncrement,   t.barStart,
                                        t.beatsPerBar, 0,       playing ? 1.0 : 0.0};
    for (std::uint32_t i = 0; i < clockFields; ++i)
        *at<double>(memory, entry.clock[i].offset) = values[i];
    if (!before && !playing)
        return;
    if (before && playing && !(t.flags & CYAL_JUMP))
        return;
    if (before && entry.shown.midiOutputs)
        emit(memory, CYAL_END_NOTES, 0, 0, 0, 0);
    const auto kind = !before ? 0u : !playing ? 1u : 2u;
    entry.eventCode(&entry, memory, nullptr, bodiesOf(entry).transport + kind);
    if (entry.voices)
        entry.voices->transport(entry, memory, kind);
}
// --- Blocks ---
// The frames of a list: in order, and inside the block.
template <class T>
std::uint32_t checkFrames(const T* items, std::uint32_t count, std::uint32_t frames) noexcept {
    std::uint32_t last = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (items[i].frame >= frames)
            return CYAL_EVENT_OUTSIDE_BLOCK;
        if (items[i].frame < last)
            return CYAL_UNSORTED_EVENTS;
        last = items[i].frame;
    }
    return CYAL_OK;
}
inline std::uint32_t checkSong(const CyalTransport& t) noexcept {
    for (const double value : {t.beat, t.barStart, t.beatsPerBar, t.tempo, t.tempoIncrement})
        if (!isFinite(value))
            return CYAL_NON_FINITE_VALUE;
    return CYAL_OK;
}
// Calls work(port, first channel, channels, place among these ports) for the audio inputs, or for
// the outputs that give a signal.
template <class F> void eachPort(const CyalEntry& shown, bool output, F work) noexcept {
    std::uint32_t channel = 0, place = 0;
    for (std::uint32_t i = 0; i < shown.portCount; ++i) {
        const auto& port = *shown.ports[i];
        if ((port.isOutput != 0) != output ||
            (port.kind != CYAL_AUDIO && !(output && port.kind == CYAL_CONTROL)))
            continue;
        work(channel, port.channels, place++);
        channel += port.channels;
    }
}
// Of an audio input, without what a later version of the interface may add.
inline std::uint32_t stateOf(const CyalBlock& block, std::uint32_t port) noexcept {
    return block.inputStates ? block.inputStates[port] & (CYAL_UNCONNECTED | CYAL_SILENT) : 0;
}
// everyVersion: the parameters are those of several versions, known by their numbers only.
inline std::uint32_t check(const CyalEntry* shown, std::uint32_t mostFrames, const CyalBlock& block,
                           bool everyVersion = false) noexcept {
    if (block.inputChannels != shown->inputChannels ||
        block.outputChannels != shown->outputChannels)
        return CYAL_WRONG_CHANNELS;
    if (block.frames > mostFrames)
        return CYAL_BLOCK_TOO_LARGE;
    if (block.frames) {
        std::uint32_t missing = 0;
        eachPort(*shown, false, [&](std::uint32_t first, std::uint32_t count, std::uint32_t port) {
            if (!stateOf(block, port))
                for (auto c = first; c < first + count; ++c)
                    missing |= !block.inputs[c];
        });
        for (std::uint32_t c = 0; c < block.outputChannels; ++c)
            missing |= !block.outputs[c];
        if (missing)
            return CYAL_WRONG_CHANNELS;
    }
    for (const auto status : {checkFrames(block.events, block.eventCount, block.frames),
                              checkFrames(block.midi, block.midiCount, block.frames),
                              checkFrames(block.changes, block.changeCount, block.frames),
                              checkFrames(block.transport, block.transportCount, block.frames)})
        if (status)
            return status;
    for (std::uint32_t i = 0; i < block.eventCount; ++i) {
        const auto& event = block.events[i];
        if (event.parameter >= shown->parameterCount)
            return CYAL_UNKNOWN_PARAMETER;
        if (event.kind > CYAL_MODULATION)
            return CYAL_UNKNOWN_PORT;
        if (event.kind == CYAL_MODULATION && !everyVersion &&
            !(shown->parameters[event.parameter]->flags & CYAL_MODULATABLE))
            return CYAL_NOT_MODULATABLE;
        if (event.note != CYAL_NO_NOTE &&
            (event.kind == CYAL_BASE ||
             (!everyVersion &&
              !(shown->parameters[event.parameter]->flags & CYAL_MODULATABLE_PER_NOTE))))
            return CYAL_UNKNOWN_NOTE;
        if (!isFinite(event.value))
            return CYAL_NON_FINITE_VALUE;
    }
    for (std::uint32_t i = 0; i < block.midiCount; ++i) {
        const auto& event = block.midi[i];
        if (event.port >= shown->midiInputs || event.kind >= CYAL_MIDI_KINDS || event.channel > 16)
            return CYAL_UNKNOWN_PORT;
        if (!isFinite(event.number) || !isFinite(event.value))
            return CYAL_NON_FINITE_VALUE;
    }
    for (std::uint32_t i = 0; i < block.changeCount; ++i) {
        if (block.changes[i].control >= shown->controlCount)
            return CYAL_UNKNOWN_PORT;
        if (!isFinite(block.changes[i].value))
            return CYAL_NON_FINITE_VALUE;
    }
    for (std::uint32_t i = 0; i < block.transportCount; ++i)
        if (const auto status = checkSong(block.transport[i]))
            return status;
    return CYAL_OK;
}
// Every stage of the program, and the voices between them. Each one follows the song by itself.
inline void render(const Entry& entry, void* memory, float* const* outputs, std::uint32_t begin,
                   std::uint32_t end) noexcept {
    auto* const* signals = at<float*>(memory, entry.signals);
    if (!entry.groupCount) {
        entry.stages[0](&entry, memory, nullptr, 0, signals, outputs, begin, end);
        return;
    }
    auto* elapsed = entry.clock ? at<double>(memory, entry.clock[clockElapsed].offset) : nullptr;
    const double start = elapsed ? *elapsed : 0;
    for (std::uint32_t i = 0; i <= entry.groupCount; ++i) {
        if (elapsed)
            *elapsed = start;
        if (entry.stages[i])
            entry.stages[i](&entry, memory, nullptr, i, signals, outputs, begin, end);
        if (elapsed)
            *elapsed = start;
        if (i < entry.groupCount)
            entry.voices->render(entry, memory, i, begin, end);
    }
    if (elapsed)
        *elapsed = start + clockValue(entry, memory, clockMoving) * (end - begin);
}
inline std::uint32_t process(const CyalEntry* shown, void* memory,
                             const CyalBlock* block) noexcept {
    const auto& entry = entryOf(shown);
    auto& header = *at<Header>(memory, 0);
    if (block->size < sizeof(CyalBlock))
        return CYAL_WRONG_STRUCTURE;
    if (block->actionCount)
        *block->actionCount = 0;
    if (header.stage != started)
        return CYAL_NOT_PREPARED;
    if (const auto status = check(shown, header.maximumFrames, *block))
        return status;
    header.entry = &entry;
    header.actions = block->actions;
    header.capacity = block->actions && block->actionCount ? block->actionCapacity : 0;
    header.count = header.frame = header.cause = header.index = header.handled = header.channel =
        header.lost = 0;
    std::uint32_t result = CYAL_OK;
    // Before the first output, which may share this memory.
    auto* inputs = at<const float*>(memory, entry.signals);
    eachPort(*shown, false, [&](std::uint32_t first, std::uint32_t count, std::uint32_t port) {
        const auto state = stateOf(*block, port);
        if (entry.connections[port])
            *at<std::uint8_t>(memory, entry.connections[port]) = !(state & CYAL_UNCONNECTED);
        for (auto c = first; c < first + count; ++c) {
            inputs[c] = state ? static_cast<const float*>(header.storage) : block->inputs[c];
            if (!state && look(inputs[c], block->frames) & nonFinite)
                result |= CYAL_NON_FINITE_INPUT;
        }
    });
    const auto bodies = bodiesOf(entry);
    std::uint32_t event = 0, midi = 0, change = 0, position = 0;
    // Everything dated at one frame, then the frames up to the next date.
    for (std::uint32_t frame = 0; frame < block->frames;) {
        header.frame = frame;
        if (header.changing)
            changeOn(entry, memory);
        if (header.moving)
            move(entry, memory);
        if (entry.voices)
            entry.voices->move(entry, memory);
        for (; position < block->transportCount && block->transport[position].frame == frame;
             ++position)
            if (entry.clock)
                follow(entry, memory, block->transport[position]);
        const auto first = event;
        for (; event < block->eventCount && block->events[event].frame == frame; ++event)
            if (block->events[event].note == CYAL_NO_NOTE)
                runtime::change(entry, memory, block->events[event]);
        for (; change < block->changeCount && block->changes[change].frame == frame; ++change) {
            const auto& e = block->changes[change];
            header.arguments[0] = e.value;
            header.cause = CYAL_CAUSE_CHANGE;
            header.index = change;
            entry.eventCode(&entry, memory, nullptr, bodies.changes + e.control);
        }
        for (; midi < block->midiCount && block->midi[midi].frame == frame; ++midi) {
            const auto& e = block->midi[midi];
            header.arguments[0] = e.number;
            header.arguments[1] = e.value;
            header.arguments[2] = header.channel = e.channel;
            header.cause = CYAL_CAUSE_MIDI;
            header.index = midi;
            header.handled = midi + 1;
            entry.eventCode(&entry, memory, nullptr,
                            bodies.midi + e.port * CYAL_MIDI_KINDS + e.kind);
            if (entry.voices)
                entry.voices->play(entry, memory, e);
        }
        header.cause = CYAL_NO_CAUSE;
        header.index = header.channel = 0;
        if (entry.voices)
            for (auto i = first; i < event; ++i)
                if (block->events[i].note != CYAL_NO_NOTE)
                    entry.voices->modulate(entry, memory, block->events[i]);
        auto next = header.moving || header.changing ? frame + 1 : block->frames;
        const auto earlier = [&](const auto* items, std::uint32_t index, std::uint32_t count) {
            if (index < count && items[index].frame < next)
                next = items[index].frame;
        };
        earlier(block->transport, position, block->transportCount);
        earlier(block->events, event, block->eventCount);
        earlier(block->changes, change, block->changeCount);
        earlier(block->midi, midi, block->midiCount);
        header.running = 1;
        render(entry, memory, block->outputs, frame, next);
        frame = next;
    }
    header.entry = nullptr;
    header.actions = nullptr; // It belongs to the caller.
    if (block->actionCount)
        *block->actionCount = header.count;
    result |= header.lost;
    eachPort(*shown, true, [&](std::uint32_t first, std::uint32_t count, std::uint32_t port) {
        std::uint32_t found = 0;
        for (auto c = first; c < first + count; ++c)
            found |= look(block->outputs[c], block->frames);
        if (found & nonFinite)
            result |= CYAL_NON_FINITE_OUTPUT;
        if (block->outputStates)
            block->outputStates[port] = found & notZero ? 0 : CYAL_SILENT;
    });
    return result;
}
inline void save(const CyalEntry* shown, const void* memory, CyalSetting* settings,
                 double* values) noexcept {
    const auto& entry = entryOf(shown);
    for (std::uint32_t i = 0; i < shown->parameterCount; ++i)
        settings[i] = at<CyalSetting>(memory, entry.settings)[i];
    for (std::uint32_t i = 0; i < entry.stateCount; ++i)
        *values++ = read(memory, entry.states[i]);
    for (std::uint32_t i = 0; i < entry.objectCount; ++i) {
        entry.objects[i].type->save(at<void*>(memory, entry.objects[i].offset), values);
        values += entry.objects[i].type->fieldCount;
    }
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i) {
        const auto& r = *at<Resource>(memory, entry.resources[i]);
        *values++ = r.before ? r.contents[r.before - 1]->revision : 0;
        *values++ = r.elapsed;
        *values++ = r.length;
    }
    if (entry.voices)
        entry.voices->save(entry, memory, values);
}
inline std::uint32_t sounding(const CyalEntry* shown, const void* memory, CyalNote* notes,
                              std::uint32_t capacity) noexcept {
    const auto& entry = entryOf(shown);
    return entry.voices ? entry.voices->sounding(entry, memory, notes, capacity) : 0;
}
// The memory of the signal may hold infinities or NaN; a parameter never does.
inline bool accepts(const Value& value, double number) noexcept {
    if (value.type == CYAL_BOOL)
        return number == 0 || number == 1;
    if (value.type == CYAL_INT)
        return integer(number) == number;
    return value.type == CYAL_DOUBLE || number != number || !isFinite(number) ||
           (number >= -largestFloat && number <= largestFloat &&
            static_cast<double>(static_cast<float>(number)) == number);
}
inline bool accepts(const CyalGlide& g) noexcept {
    return isFinite(g.from) && isFinite(g.to) && g.elapsed <= g.length;
}
inline std::uint32_t restore(const CyalEntry* shown, void* memory, const CyalSetting* settings,
                             const double* values) noexcept {
    const auto& entry = entryOf(shown);
    auto& header = *at<Header>(memory, 0);
    if (header.stage != started)
        return CYAL_NOT_PREPARED;
    // Everything is checked before the first change.
    for (std::uint32_t i = 0; i < shown->parameterCount; ++i) {
        const auto& p = *shown->parameters[i];
        const auto& s = settings[i];
        if (!accepts(s.base) || !accepts(s.modulation) || admitted(p, s.base.to) != s.base.to ||
            (!(p.flags & CYAL_MODULATABLE) &&
             (s.modulation.from != 0 || s.modulation.to != 0 || s.modulation.length)))
            return CYAL_WRONG_STATE;
    }
    const auto* next = values;
    for (std::uint32_t i = 0; i < entry.stateCount; ++i, ++next)
        if (!accepts(entry.states[i], *next))
            return CYAL_WRONG_STATE;
    for (std::uint32_t i = 0; i < entry.objectCount; ++i) {
        if (!entry.objects[i].type->restore(nullptr, next))
            return CYAL_WRONG_STATE;
        next += entry.objects[i].type->fieldCount;
    }
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i, next += resourceValues) {
        for (std::uint32_t k = 0; k < resourceValues; ++k)
            if (!(next[k] >= 0 && next[k] <= (k ? maximumFrames : 9007199254740992.0)) ||
                whole(next[k]) != next[k])
                return CYAL_WRONG_STATE;
        if (next[2] != 0 && next[1] >= next[2])
            return CYAL_WRONG_STATE;
    }
    if (entry.voices && !entry.voices->restore(entry, memory, next, true))
        return CYAL_WRONG_STATE;
    header.running = 1;
    header.moving = header.changing = 0;
    for (std::uint32_t i = 0; i < shown->parameterCount; ++i) {
        at<CyalSetting>(memory, entry.settings)[i] = settings[i];
        update(entry, memory, i);
        if (isMoving(settings[i]))
            at<std::uint32_t>(memory, entry.moving)[header.moving++] = i;
    }
    derive(entry, memory);
    next = values;
    for (std::uint32_t i = 0; i < entry.stateCount; ++i)
        write(memory, entry.states[i], *next++);
    for (std::uint32_t i = 0; i < entry.objectCount; ++i) {
        entry.objects[i].type->restore(at<void*>(memory, entry.objects[i].offset), next);
        next += entry.objects[i].type->fieldCount;
    }
    // The host gave the contents before the state. A change from one that is not there is over.
    for (std::uint32_t i = 0; i < shown->resourceCount; ++i, next += resourceValues) {
        auto& r = resourceOf(entry, memory, i);
        arrive(r);
        const auto before = placeOf(r, next[0]);
        if (next[2] == 0 || (next[0] != 0 && !before) || before == r.present)
            continue;
        r.before = before;
        r.elapsed = static_cast<std::uint32_t>(next[1]);
        r.length = static_cast<std::uint32_t>(next[2]);
        ++header.changing;
    }
    if (entry.voices)
        entry.voices->restore(entry, memory, next, false);
    return CYAL_OK;
}
} // namespace cyal::runtime
