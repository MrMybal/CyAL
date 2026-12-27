#include "cyal/Player.h"
#include "runtime/Runtime.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>
namespace cyal {
namespace {
constexpr std::uint32_t none = 0xFFFFFFFF;
// Numbers given to identifiers, the same for all the versions. The control thread adds some; the
// audio thread only needs to know how many there are.
struct Numbers {
    std::map<std::string, std::uint32_t, std::less<>> all;
    std::atomic<std::uint32_t> count{0};
    template <class T>
    [[nodiscard]] std::size_t missing(const T* const* items, std::uint32_t size) const {
        return static_cast<std::size_t>(std::count_if(items, items + size, [&](const T* item) {
            return !all.contains(std::string_view(item->id));
        }));
    }
    [[nodiscard]] std::optional<std::uint32_t> find(std::string_view id) const {
        const auto found = all.find(id);
        return found == all.end() ? std::nullopt : std::optional(found->second);
    }
};
// The parameters or the controls of a version.
struct Places {
    std::vector<std::uint32_t> numbers; // Of each one.
    std::vector<std::uint32_t> indices; // Of each number, or none.
    template <class T> void fill(const T* const* items, std::uint32_t size, Numbers& known) {
        for (std::uint32_t i = 0; i < size; ++i)
            numbers.push_back(
                known.all.try_emplace(items[i]->id, static_cast<std::uint32_t>(known.all.size()))
                    .first->second);
        indices.assign(known.all.size(), none);
        for (std::uint32_t i = 0; i < size; ++i)
            indices[numbers[i]] = i;
        known.count.store(static_cast<std::uint32_t>(known.all.size()), std::memory_order_release);
    }
    [[nodiscard]] std::uint32_t index(std::uint32_t number) const noexcept {
        return number < indices.size() ? indices[number] : none;
    }
};
// Given by the host. The control thread makes it and frees it once nobody uses it: each version
// that may read it counts for one, and so does the audio thread when it is the last one given.
struct Content {
    std::shared_ptr<const Resource> resource;
    std::atomic<std::uint32_t> users{0};
    void leave() noexcept {
        users.fetch_sub(1, std::memory_order_release);
    }
};
// What a version has of one resource.
struct Held {
    std::array<Content*, runtime::maximumContents> all{};
    Content *present = nullptr, *refused = nullptr; // refused: not for this version.
};
// A delay of a new version, filled little by little with the one of the version that plays.
struct Filling {
    std::uint32_t to = 0, from = 0; // Buffers of the two versions,
    std::uint32_t copy = 0;         // of the same voice.
    bool array = false;             // Copied as a whole instead, when the version starts.
    bool lost = false;              // Infinities or NaN: it starts empty.
    std::uint64_t copied = 0;       // Frames before this one, on the clock of Version::elapsed.
};
// One version of the program. The control thread makes it and destroys it. In between, it belongs
// to the audio thread from the moment it is taken until released is set.
struct Version {
    std::shared_ptr<const Executable> executable;
    std::unique_ptr<Instance> instance;
    std::uint64_t revision = 0;
    Places parameters, controls, resources;
    std::vector<Held> contents; // By resource.
    // What it takes over, and from which version.
    Version* before = nullptr;
    bool continues = false;          // The same program: everything, exactly.
    std::vector<std::uint32_t> from; // For each value, its place in the previous version, or none.
    std::vector<std::uint8_t> song;  // Whether a value is about the position of the song.
    std::vector<Filling> fillings;
    std::uint64_t elapsed = 0; // Frames played by the previous version since the filling began,
    bool filling = false;      // counted from its longest delay.
    std::vector<CyalSetting> initialSettings, settings, savedSettings;
    std::vector<double> initial, values, saved;
    std::vector<CyalNote> heard, kept; // Notes of the previous version, and of this one.
    // Where goBack returns: the last different program.
    std::shared_ptr<const Executable> earlier;
    std::uint64_t earlierRevision = 0;
    // The audio thread may have taken a version that waits. Whoever changes the stage first
    // decides: it starts, or it never will.
    enum class Stage : std::uint8_t { waiting, started, withdrawn };
    std::atomic<Stage> stage{Stage::waiting};
    std::atomic<bool> atMark{false}, released{false};
    bool leaves(Stage to) noexcept {
        auto present = Stage::waiting;
        return stage.compare_exchange_strong(present, to, std::memory_order_acq_rel);
    }
    Version() = default;
    Version(const Version&) = delete;
    Version& operator=(const Version&) = delete;
    ~Version() {
        for (auto& held : contents)
            for (auto* content : held.all)
                if (content)
                    content->leave();
    }
    // --- Whichever thread has the version ---
    // Lets go of what nothing reads any more.
    void forget(std::uint32_t index) noexcept {
        auto& held = contents[index];
        for (auto*& content : held.all)
            if (content && content != held.present &&
                instance->takeBack(index, content->resource->content()) == ResourceStatus::ok) {
                content->leave();
                content = nullptr;
            }
    }
    // Asked again at each block until the instance can: a change may be in progress.
    void read(std::uint32_t index, Content* content) noexcept {
        auto& held = contents[index];
        if (content == held.present || (content && content == held.refused))
            return;
        const auto status =
            instance->lend(index, content ? &content->resource->content() : nullptr);
        if (status == ResourceStatus::wrongContent)
            held.refused = content;
        if (status != ResourceStatus::ok)
            return;
        if (content && std::find(held.all.begin(), held.all.end(), content) == held.all.end()) {
            *std::find(held.all.begin(), held.all.end(), nullptr) = content;
            content->users.fetch_add(1, std::memory_order_relaxed);
        }
        held.present = content;
        held.refused = nullptr;
    }
    // Before it starts: the notes that it takes over play the contents of the other version.
    void inherit(std::uint32_t index, const Held& other) noexcept {
        auto* own = contents[index].present;
        read(index, nullptr);
        forget(index);
        for (auto* content : other.all)
            if (content && content != other.present)
                read(index, content);
        read(index, other.present);
        if (contents[index].present != other.present) // Of another kind there.
            read(index, own);
    }
};
bool samePorts(const CyalEntry& a, const CyalEntry& b) noexcept {
    return std::equal(a.ports, a.ports + a.portCount, b.ports, b.ports + b.portCount,
                      [](const CyalPort* x, const CyalPort* y) {
                          return !std::strcmp(x->id, y->id) && x->isOutput == y->isOutput &&
                                 x->kind == y->kind && x->channels == y->channels &&
                                 x->flags == y->flags &&
                                 (!x->format || !std::strcmp(x->format, y->format));
                      });
}
bool sameProgram(const Executable& a, const Executable& b) noexcept {
    return !std::strcmp(a.table().source, b.table().source);
}
} // namespace
struct Player::State {
    // --- Control thread ---
    PlayerOptions options;
    std::string name, path;
    std::vector<std::unique_ptr<Content>> contents; // First: the versions use them to the end.
    std::vector<Content*> given;                    // The last one, by number of the resource.
    std::vector<std::unique_ptr<Version>> versions;
    Version* last = nullptr;  // Plays, or will play when the audio thread takes it.
    std::uint64_t oldest = 0; // Accepted.
    Numbers parameters, controls, resources;
    // --- Between the threads ---
    // A content that the audio thread has not seen yet, by number. An empty one says that there is
    // none any more.
    std::vector<std::atomic<Content*>> letters;
    std::atomic<Version*> next{nullptr};
    std::atomic<std::uint64_t> playing{0};
    // --- Audio thread ---
    Version *current = nullptr, *leaving = nullptr, *coming = nullptr;
    std::vector<Content*> wanted; // As given, once seen.
    std::uint32_t fadeFrames = 0, faded = 0;
    // By number: the last values of the host, and whether it gave a base.
    struct Sent {
        double base = 0, modulation = 0;
        bool given = false;
    };
    std::vector<Sent> sent;
    // The events of one part of a block, in the numbers of a version.
    std::vector<ParameterEvent> events;
    std::vector<MidiEvent> midi;
    std::vector<ControlChange> changes;
    std::vector<std::uint32_t> changed; // Places of these changes in the block.
    std::vector<SongPosition> song;
    std::vector<const float*> inputs;
    std::vector<float*> outputs, mixed;
    std::vector<float> mixMemory;
    std::vector<std::uint32_t> silent, silentToo; // States of the outputs of one part.

    const CyalEntry* find(const Executable& executable) const noexcept {
        const auto& table = executable.table();
        // Its identity first, then its name when the module was renamed.
        for (const auto* text : {&path, &name})
            for (std::uint32_t i = 0; i < table.entryCount; ++i)
                if (*text == (text == &path ? table.entries[i]->path : table.entries[i]->name))
                    return table.entries[i];
        return nullptr;
    }
    // Prepared, and not linked to a previous version yet.
    std::unique_ptr<Version> make(std::shared_ptr<const Executable> executable,
                                  std::uint64_t revision, PublishStatus& status) {
        const auto refuse = [&](PublishStatus reason) {
            status = reason;
            return nullptr;
        };
        const auto* entry = executable ? find(*executable) : nullptr;
        if (!entry)
            return refuse(PublishStatus::noEntry);
        if (last && !samePorts(*entry, last->instance->entry()))
            return refuse(PublishStatus::otherPorts);
        auto version = std::make_unique<Version>();
        version->instance = Instance::create(executable, entry->name);
        version->executable = std::move(executable);
        version->revision = revision;
        if (!version->instance->prepare(options.format))
            return refuse(PublishStatus::refusedRate);
        const auto tooMany = [&](const auto* items, std::uint32_t count, const Numbers& known) {
            return known.all.size() + known.missing(items, count) > options.maximumParameters;
        };
        if (tooMany(entry->parameters, entry->parameterCount, parameters) ||
            tooMany(entry->controls, entry->controlCount, controls) ||
            resources.all.size() + resources.missing(entry->resources, entry->resourceCount) >
                options.maximumResources)
            return refuse(PublishStatus::tooManyParameters);
        version->parameters.fill(entry->parameters, entry->parameterCount, parameters);
        version->controls.fill(entry->controls, entry->controlCount, controls);
        version->resources.fill(entry->resources, entry->resourceCount, resources);
        version->contents.resize(entry->resourceCount);
        for (std::uint32_t i = 0; i < entry->resourceCount; ++i)
            if (auto* content = given[version->resources.numbers[i]]; content && content->resource)
                version->read(i, content);
        version->initial.resize(entry->valueCount);
        version->values.resize(entry->valueCount);
        version->initialSettings.resize(entry->parameterCount);
        version->settings.resize(entry->parameterCount);
        version->instance->save(version->initialSettings, version->initial);
        status = PublishStatus::accepted;
        return version;
    }
    // Gives up the version that has not started. False when there is none.
    bool withdraw() {
        auto* waiting = last;
        if (!waiting->before || !waiting->leaves(Version::Stage::withdrawn))
            return false;
        last = waiting->before;
        // The audio thread gives it back when it has it already.
        if (next.exchange(nullptr, std::memory_order_acquire))
            std::erase_if(versions, [&](const auto& v) { return v.get() == waiting; });
        return true;
    }
    // Decides what the version takes over from the last one, then gives it to the audio thread.
    void give(std::unique_ptr<Version> version, Start start) {
        const auto &old = last->instance->entry(), &entry = version->instance->entry();
        version->before = last;
        // Paths are compared inside the processor: it may have another name now.
        using Key = std::pair<std::string_view, std::string_view>;
        const auto key = [](const CyalEntry& e, std::uint32_t i) {
            return Key{std::string_view(e.fields[i]->path).substr(std::strlen(e.path)),
                       e.fields[i]->format};
        };
        // First value of each field, and how many there are. With fewer voices, the first ones.
        std::map<Key, std::pair<std::uint32_t, std::uint32_t>> places;
        std::uint32_t value = 0;
        for (std::uint32_t i = 0; i < old.fieldCount; value += old.fields[i++]->copies)
            places.emplace(key(old, i), std::pair(value, old.fields[i]->copies));
        for (std::uint32_t i = 0; i < entry.fieldCount; ++i) {
            const auto found = places.find(key(entry, i));
            const auto [first, count] = found == places.end() ? std::pair(0u, 0u) : found->second;
            for (std::uint32_t c = 0; c < entry.fields[i]->copies; ++c) {
                version->from.push_back(c < count ? first + c : none);
                version->song.push_back(!std::strcmp(entry.fields[i]->format, runtime::songFormat));
            }
        }
        version->saved.resize(old.valueCount);
        const auto most = [](const CyalEntry& e) {
            std::size_t count = 0; // With those that wait or fade out.
            for (std::uint32_t i = 0; i < e.voicesCount; ++i)
                count += e.voices[i]->most + 32;
            return count;
        };
        version->heard.resize(most(old));
        version->kept.resize(most(entry));
        version->savedSettings.resize(old.parameterCount);
        std::map<std::string_view, std::uint32_t> buffers;
        const auto inside = [](const CyalEntry& e, std::uint32_t i) {
            return std::string_view(e.buffers[i]->path).substr(std::strlen(e.path));
        };
        for (std::uint32_t i = 0; i < old.bufferCount; ++i)
            buffers.emplace(inside(old, i), i);
        for (std::uint32_t i = 0; i < entry.bufferCount; ++i) {
            const auto found = buffers.find(inside(entry, i));
            if (found == buffers.end())
                continue;
            const auto &a = *old.buffers[found->second], &b = *entry.buffers[i];
            for (std::uint32_t c = 0;
                 a.kind == b.kind && a.type == b.type && c < std::min(a.copies, b.copies); ++c)
                version->fillings.push_back({i, found->second, c, b.kind == CYAL_ARRAY});
        }
        const bool same = sameProgram(*version->executable, *last->executable);
        version->continues =
            same && old.valueCount == entry.valueCount && !std::strcmp(old.path, entry.path) &&
            std::find(version->from.begin(), version->from.end(), none) == version->from.end();
        if (same) {
            version->earlier = last->earlier;
            version->earlierRevision = last->earlierRevision;
        } else {
            version->earlier = last->executable;
            version->earlierRevision = last->revision;
        }
        version->atMark = start == Start::nextMark;
        versions.push_back(std::move(version));
        last = versions.back().get();
        next.store(last, std::memory_order_release);
    }
    // --- Audio thread ---
    static void release(Version*& version) noexcept {
        if (version)
            version->released.store(true, std::memory_order_release);
        version = nullptr; // Not ours any more.
    }
    // The version that waits, if any. A withdrawn one goes back to the control thread.
    void meet() noexcept {
        if (coming && coming->stage.load(std::memory_order_acquire) == Version::Stage::withdrawn)
            release(coming);
        if (!coming)
            coming = next.exchange(nullptr, std::memory_order_acquire);
        // Afterwards: a version made with a new content comes with its letter.
        for (std::size_t i = 0; i < letters.size(); ++i)
            if (letters[i].load(std::memory_order_relaxed))
                if (auto* letter = letters[i].exchange(nullptr, std::memory_order_acquire)) {
                    if (wanted[i])
                        wanted[i]->leave();
                    wanted[i] = letter;
                }
        for (auto* version : {current, coming})
            for (std::uint32_t i = 0; version && i < version->contents.size(); ++i) {
                version->forget(i);
                auto* content = wanted[version->resources.numbers[i]];
                version->read(i, content && content->resource ? content : nullptr);
            }
    }
    // Copies at most this number of values from the delays that play to those of the version that
    // waits. True when nothing is missing. A value keeps its date: the place of the frame t is
    // t modulo the length, and the delays that play move on between two calls.
    bool fill(Version& v, std::uint64_t most) noexcept {
        if (v.continues)
            return true;
        const auto& old = *current->instance;
        if (!v.filling) {
            v.filling = true;
            v.elapsed = 0;
            for (const auto& f : v.fillings)
                if (!f.array)
                    v.elapsed = std::max<std::uint64_t>(v.elapsed, old.view(f.from, f.copy).length);
        }
        for (auto& f : v.fillings) {
            if (f.array || f.lost)
                continue;
            const auto from = old.view(f.from, f.copy), to = v.instance->view(f.to, f.copy);
            // What was forgotten meanwhile, or is too old for the new delay, is left out.
            f.copied = std::max(f.copied, v.elapsed - std::min(from.filled, to.length));
            while (f.copied < v.elapsed && most) {
                const auto age = static_cast<std::uint32_t>(v.elapsed - f.copied);
                const auto source = from.now >= age ? from.now - age : from.now + from.length - age;
                const auto target = static_cast<std::uint32_t>(f.copied % to.length);
                const auto count = static_cast<std::uint32_t>(
                    std::min<std::uint64_t>({age, from.length - source, to.length - target, most}));
                const auto* values = static_cast<const float*>(from.data) + source;
                f.lost = (runtime::look(values, count) & runtime::nonFinite) != 0;
                if (f.lost)
                    break;
                std::memcpy(static_cast<float*>(to.data) + target, values, count * sizeof(float));
                f.copied += count;
                most -= count;
            }
            if (!f.lost && f.copied < v.elapsed)
                return false;
        }
        return true;
    }
    // Once the delays are filled, before the first frame.
    static void finishBuffers(Version& v, const Instance& old) noexcept {
        for (const auto& f : v.fillings) {
            const auto from = old.view(f.from, f.copy), to = v.instance->view(f.to, f.copy);
            if (!f.array) {
                if (!f.lost)
                    (void)v.instance->place(f.to, static_cast<std::uint32_t>(v.elapsed % to.length),
                                            std::min(from.filled, to.length), f.copy);
                continue;
            }
            const auto type = v.instance->entry().buffers[f.to]->type;
            if (from.length != to.length)
                continue;
            bool finite = true;
            if (type == CYAL_FLOAT)
                finite = !(runtime::look(static_cast<const float*>(from.data), from.length) &
                           runtime::nonFinite);
            for (std::uint32_t i = 0; type == CYAL_DOUBLE && i < from.length; ++i)
                finite = finite && runtime::isFinite(static_cast<const double*>(from.data)[i]);
            const std::size_t size = type == CYAL_DOUBLE ? 8 : type == CYAL_BOOL ? 1 : 4;
            if (finite)
                std::memcpy(to.data, from.data, from.length * size);
        }
    }
    // The values of the host go on, with their ramps, in the limits of the new program.
    void takeParameters(Version& v) noexcept {
        const auto& entry = v.instance->entry();
        for (std::uint32_t i = 0; i < entry.parameterCount; ++i) {
            const auto& p = *entry.parameters[i];
            const auto number = v.parameters.numbers[i];
            const auto& host = sent[number];
            const auto place = current->parameters.index(number);
            const auto* heard = place == none ? nullptr : &v.savedSettings[place];
            auto& s = v.settings[i] = v.initialSettings[i];
            if (host.given) {
                const double to = runtime::admitted(p, host.base);
                s.base = heard ? heard->base : CyalGlide{to, to, 0, 0};
                s.base.to = to;
                if (s.base.length == 0)
                    s.base.from = to;
            }
            if (p.flags & CYAL_MODULATABLE)
                s.modulation =
                    heard ? heard->modulation : CyalGlide{host.modulation, host.modulation, 0, 0};
        }
    }
    // Calls tell(note, MIDI input) for the notes that another program no longer plays. Two notes
    // may be alike: they are counted. Two layers may play the same one: it is told once.
    template <class F> void findLostNotes(Version& v, F tell) const noexcept {
        const auto& before = current->instance->entry();
        const auto& after = v.instance->entry();
        const auto list = [](const Instance& from, std::vector<CyalNote>& to) {
            return std::span(to).first(std::min<std::size_t>(from.sounding(to), to.size()));
        };
        const auto heard = list(*current->instance, v.heard), kept = list(*v.instance, v.kept);
        const auto count = [](std::span<const CyalNote> all, const CyalEntry& entry,
                              std::uint32_t voices, const CyalNote& n, std::uint32_t input) {
            return std::count_if(all.begin(), all.end(), [&](const CyalNote& o) {
                return o.voices == voices && entry.voices[voices]->midiInput == input &&
                       o.source == n.source && o.channel == n.channel && o.note == n.note &&
                       o.key == n.key;
            });
        };
        for (std::size_t i = 0; i < heard.size(); ++i) {
            const auto& n = heard[i];
            const auto input = before.voices[n.voices]->midiInput;
            const auto alike = count(heard.first(i), before, n.voices, n, input);
            bool known = false;
            for (std::uint32_t g = 0; g < n.voices; ++g)
                known = known || count(heard, before, g, n, input) > alike;
            for (std::uint32_t g = 0; g < after.voicesCount; ++g)
                known = known || count(kept, after, g, n, input) > alike;
            if (!known)
                tell(n, input);
        }
    }
    // Starts the version that waits, when it can. most: values to copy at once. True when it is
    // another program: the notes that it does not play are told as above.
    template <class F> bool take(bool isMark, std::uint64_t most, F tell) noexcept {
        meet();
        if (!coming)
            return false;
        auto& v = *coming;
        const bool ready = fill(v, most);
        // Two versions at once are enough.
        if (!ready || leaving || v.atMark.load(std::memory_order_acquire) != isMark)
            return false;
        if (!v.leaves(Version::Stage::started)) {
            release(coming);
            return false;
        }
        coming = nullptr;
        const auto& entry = v.instance->entry();
        for (std::uint32_t i = 0; i < v.contents.size(); ++i)
            if (const auto place = current->resources.index(v.resources.numbers[i]); place != none)
                v.inherit(i, current->contents[place]);
        current->instance->save(v.savedSettings, v.saved);
        if (v.continues) {
            v.settings = v.savedSettings; // The same number of them: nothing is allocated.
            (void)v.instance->exchangeBuffers(*current->instance);
        } else {
            takeParameters(v);
            finishBuffers(v, *current->instance);
        }
        const auto start = [&](bool withMemory) {
            for (std::uint32_t i = 0; i < entry.valueCount; ++i) {
                double value = v.initial[i];
                if (v.continues) {
                    value = v.saved[v.from[i]];
                } else if ((withMemory || v.song[i]) && v.from[i] != none &&
                           runtime::isFinite(v.saved[v.from[i]])) {
                    // A signal lost in infinities or NaN is not worth continuing.
                    value = v.saved[v.from[i]];
                }
                v.values[i] = value;
            }
            return v.instance->restore(v.settings, v.values);
        };
        if (!start(true))
            (void)start(false);
        if (!v.continues)
            findLostNotes(v, tell);
        if (v.continues || !fadeFrames) {
            release(current);
        } else {
            leaving = current;
            faded = 0;
        }
        const bool other = !v.continues;
        current = &v;
        playing.store(v.revision, std::memory_order_relaxed);
        return other;
    }
    // The events of a list dated in [begin, end[, counted from begin.
    template <class T>
    static std::span<const T> part(std::span<const T> all, std::vector<T>& copies,
                                   std::uint32_t begin, std::uint32_t end,
                                   std::uint32_t& first) noexcept {
        first = 0;
        while (first < all.size() && all[first].frame < begin)
            ++first;
        std::size_t count = 0;
        for (auto i = first; i < all.size() && all[i].frame < end; ++i, ++count) {
            copies[count] = all[i];
            copies[count].frame -= begin;
        }
        return {copies.data(), count};
    }
    ProcessResult run(Version& version, std::span<float* const> out, std::uint32_t begin,
                      std::uint32_t end, const BlockEvents& all, ActionList& actions,
                      const PortStates& states) noexcept {
        BlockEvents own;
        std::uint32_t first = 0, ignored = 0;
        own.midi = part(all.midi, midi, begin, end, first);
        own.song = part(all.song, song, begin, end, ignored);
        std::size_t count = 0;
        const auto& entry = version.instance->entry();
        for (const auto& event : all.parameters) {
            if (event.frame < begin || event.frame >= end)
                continue;
            const auto index = version.parameters.index(event.parameter);
            // A modulation says nothing to a version that accepts none.
            const auto accepted =
                event.note == CYAL_NO_NOTE ? CYAL_MODULATABLE : CYAL_MODULATABLE_PER_NOTE;
            if (index == none ||
                (event.kind == CYAL_MODULATION && !(entry.parameters[index]->flags & accepted)))
                continue;
            events[count] = event;
            events[count].frame -= begin;
            events[count++].parameter = index;
        }
        own.parameters = {events.data(), count};
        count = 0;
        for (std::uint32_t i = 0; i < all.controls.size(); ++i) {
            const auto& change = all.controls[i];
            if (change.frame < begin || change.frame >= end)
                continue;
            if (const auto index = version.controls.index(change.control); index != none) {
                changed[count] = i;
                changes[count++] = {change.frame - begin, index, change.value};
            }
        }
        own.controls = {changes.data(), count};
        ActionList part{actions.room.subspan(actions.count)};
        const auto result = version.instance->process(inputs, out, end - begin, own, part, states);
        // In the numbers of the host, and counted from the start of its block.
        for (auto& action : part.room.first(part.count)) {
            action.frame += begin;
            action.handled += first;
            if (action.cause == CYAL_CAUSE_MIDI)
                action.index += first;
            else if (action.cause == CYAL_CAUSE_CHANGE)
                action.index = changed[action.index];
            if (action.kind == CYAL_SET || action.kind == CYAL_PRESS || action.kind == CYAL_RELEASE)
                action.port = version.controls.numbers[action.port];
        }
        actions.count += part.count;
        return result;
    }
    // Frames without any change of version, but the end of a fade.
    ProcessResult play(std::span<const float* const> in, std::span<float* const> out,
                       std::uint32_t begin, std::uint32_t end, const BlockEvents& all,
                       ActionList& actions, std::span<const std::uint32_t> inputStates) noexcept {
        for (std::size_t c = 0; c < in.size(); ++c)
            inputs[c] = in[c] ? in[c] + begin : nullptr;
        for (std::size_t c = 0; c < out.size(); ++c)
            outputs[c] = out[c] + begin;
        const PortStates states{inputStates, silent};
        if (coming && coming->filling)
            coming->elapsed += end - begin;
        if (!leaving)
            return run(*current, outputs, begin, end, all, actions, states);
        // The new version first: the outputs may share the memory of the inputs.
        const auto result = run(*current, mixed, begin, end, all, actions, states);
        ActionList ignored; // One version at a time gives orders.
        const auto old = run(*leaving, outputs, begin, end, all, ignored, {inputStates, silentToo});
        for (std::size_t i = 0; i < silent.size(); ++i)
            silent[i] &= silentToo[i];
        // Infinities and NaN cannot be mixed: the new version takes the place at once.
        const bool cut = old.nonFiniteOutput && !result.nonFiniteOutput;
        const auto step = 1.f / static_cast<float>(fadeFrames);
        for (std::size_t c = 0; c < out.size(); ++c)
            for (std::uint32_t i = 0; i < end - begin; ++i) {
                const auto done = faded + i + 1;
                outputs[c][i] = cut || done >= fadeFrames
                                    ? mixed[c][i]
                                    : outputs[c][i] + (mixed[c][i] - outputs[c][i]) *
                                                          (static_cast<float>(done) * step);
            }
        faded += std::min(end - begin, fadeFrames - faded);
        if (cut || faded == fadeFrames)
            release(leaving);
        return result;
    }
    // As an instance does, with the parameters and the controls of all the versions.
    ProcessStatus check(std::span<const float* const> in, std::span<float* const> out,
                        std::uint32_t frames, const BlockEvents& all,
                        const PortStates& states) const noexcept {
        const std::size_t most = options.format.maximumEvents;
        if (all.parameters.size() > most || all.midi.size() > most || all.controls.size() > most ||
            all.song.size() > most)
            return ProcessStatus::tooManyEvents;
        auto entry = current->instance->entry();
        if ((!states.inputs.empty() && states.inputs.size() != entry.inputPorts) ||
            (!states.outputs.empty() && states.outputs.size() != entry.outputPorts))
            return ProcessStatus::wrongChannels;
        entry.parameterCount = parameters.count.load(std::memory_order_acquire);
        entry.controlCount = controls.count.load(std::memory_order_acquire);
        const auto count = [](const auto& items) {
            return static_cast<std::uint32_t>(items.size());
        };
        const CyalBlock block{sizeof(CyalBlock),
                              frames,
                              in.data(),
                              out.data(),
                              states.inputs.empty() ? nullptr : states.inputs.data(),
                              nullptr,
                              all.parameters.data(),
                              all.midi.data(),
                              all.controls.data(),
                              all.song.data(),
                              nullptr,
                              nullptr,
                              count(in),
                              count(out),
                              count(all.parameters),
                              count(all.midi),
                              count(all.controls),
                              count(all.song),
                              0,
                              0};
        return static_cast<ProcessStatus>(
            runtime::check(&entry, options.format.maximumFrames, block, true));
    }
    void remember(std::span<const ParameterEvent> all, std::uint32_t begin,
                  std::uint32_t end) noexcept {
        for (const auto& event : all)
            if (event.frame >= begin && event.frame < end && event.note == CYAL_NO_NOTE) {
                auto& host = sent[event.parameter];
                (event.kind == CYAL_BASE ? host.base : host.modulation) = event.value;
                host.given = host.given || event.kind == CYAL_BASE;
            }
    }
};
Player::Player(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}
Player::~Player() = default;
std::unique_ptr<Player> Player::create(std::shared_ptr<const Executable> executable,
                                       std::string_view entry, const PlayerOptions& options,
                                       std::uint64_t revision, PublishStatus* answer) {
    auto status = PublishStatus::accepted;
    auto state = std::make_unique<State>();
    auto& s = *state;
    s.options = options;
    s.name = entry;
    s.given.resize(options.maximumResources);
    s.wanted.resize(options.maximumResources);
    s.letters = std::vector<std::atomic<Content*>>(options.maximumResources);
    auto version = s.make(std::move(executable), revision, status);
    if (answer)
        *answer = status;
    if (!version)
        return nullptr;
    const auto& shown = version->instance->entry();
    const std::size_t frames = options.format.maximumFrames;
    s.path = shown.path;
    s.oldest = revision;
    s.playing = revision;
    version->stage = Version::Stage::started;
    s.last = s.current = version.get();
    s.versions.push_back(std::move(version));
    const auto fade = options.fadeSeconds * options.format.sampleRate;
    s.fadeFrames = fade >= 1 ? static_cast<std::uint32_t>(std::min(fade, 1e9)) : 0;
    s.sent.resize(options.maximumParameters);
    s.events.resize(options.format.maximumEvents);
    s.midi.resize(options.format.maximumEvents);
    s.changes.resize(options.format.maximumEvents);
    s.changed.resize(options.format.maximumEvents);
    s.song.resize(options.format.maximumEvents);
    s.inputs.resize(shown.inputChannels);
    s.outputs.resize(shown.outputChannels);
    s.silent.resize(shown.outputPorts);
    s.silentToo.resize(shown.outputPorts);
    s.mixMemory.resize(shown.outputChannels * frames);
    for (std::size_t c = 0; c < shown.outputChannels; ++c)
        s.mixed.push_back(s.mixMemory.data() + c * frames);
    return std::unique_ptr<Player>(new Player(std::move(state)));
}
PublishStatus Player::publish(std::shared_ptr<const Executable> executable, std::uint64_t revision,
                              Start start) {
    auto& s = *state_;
    collect();
    if (revision < s.oldest)
        return PublishStatus::older;
    auto status = PublishStatus::accepted;
    auto version = s.make(std::move(executable), revision, status);
    if (!version)
        return status;
    s.withdraw();
    s.oldest = revision;
    s.give(std::move(version), start);
    return status;
}
bool Player::startNow() {
    auto& waiting = *state_->last;
    return waiting.stage.load(std::memory_order_acquire) == Version::Stage::waiting &&
           waiting.atMark.exchange(false, std::memory_order_release);
}
bool Player::goBack() {
    auto& s = *state_;
    collect();
    // Giving up the same program compiled another way would change nothing to hear.
    const auto latest = s.last->executable;
    if (!s.withdraw() || sameProgram(*latest, *s.last->executable)) {
        auto status = PublishStatus::accepted;
        auto version =
            s.last->earlier ? s.make(s.last->earlier, s.last->earlierRevision, status) : nullptr;
        if (!version)
            return false;
        s.give(std::move(version), Start::nextBlock);
    }
    ++s.oldest;
    return true;
}
bool Player::give(std::string_view resource, std::shared_ptr<const Resource> content) {
    auto& s = *state_;
    collect();
    auto number = s.resources.find(resource);
    if (!number) {
        if (s.resources.all.size() >= s.options.maximumResources)
            return false;
        number = static_cast<std::uint32_t>(s.resources.all.size());
        s.resources.all.emplace(resource, *number);
    }
    auto& present = s.given[*number];
    if (present ? present->resource == content : !content)
        return true;
    // The same one may come again while it is still read.
    const auto known = std::find_if(s.contents.begin(), s.contents.end(), [&](const auto& c) {
        return content && c->resource == content;
    });
    if (known == s.contents.end()) {
        s.contents.push_back(std::make_unique<Content>());
        s.contents.back()->resource = std::move(content);
        present = s.contents.back().get();
    } else {
        present = known->get();
    }
    present->users.fetch_add(1, std::memory_order_relaxed);
    // A letter that nobody opened comes back.
    if (auto* before = s.letters[*number].exchange(present, std::memory_order_acq_rel))
        before->leave();
    return true;
}
std::shared_ptr<const Resource> Player::resource(std::string_view id) const {
    const auto number = state_->resources.find(id);
    return number && state_->given[*number] ? state_->given[*number]->resource : nullptr;
}
std::size_t Player::contents() const noexcept {
    return static_cast<std::size_t>(std::count_if(state_->contents.begin(), state_->contents.end(),
                                                  [](const auto& c) { return c->resource; }));
}
std::size_t Player::collect() {
    auto& all = state_->versions;
    std::erase_if(all, [](const auto& v) { return v->released.load(std::memory_order_acquire); });
    std::erase_if(state_->contents,
                  [](const auto& c) { return !c->users.load(std::memory_order_acquire); });
    return all.size();
}
std::optional<std::uint32_t> Player::findParameter(std::string_view id) const {
    return state_->parameters.find(id);
}
std::optional<std::uint32_t> Player::findControl(std::string_view id) const {
    return state_->controls.find(id);
}
std::optional<std::uint32_t> Player::findMidi(std::string_view id) const {
    return state_->last->instance->findMidi(id);
}
const CyalEntry& Player::entry() const noexcept {
    return state_->last->instance->entry();
}
std::uint32_t Player::latency() const noexcept {
    return state_->last->instance->latency();
}
std::optional<std::uint32_t> Player::tail() const noexcept {
    return state_->last->instance->tail();
}
std::uint32_t Player::sounding(std::span<CyalNote> notes) const noexcept {
    return state_->current->instance->sounding(notes);
}
std::uint64_t Player::playingRevision() const noexcept {
    return state_->playing.load(std::memory_order_relaxed);
}
ProcessResult Player::process(std::span<const float* const> inputs, std::span<float* const> outputs,
                              std::uint32_t frames, std::span<const ParameterEvent> events,
                              std::uint32_t mark) noexcept {
    ActionList ignored;
    return process(inputs, outputs, frames, {events}, ignored, mark);
}
ProcessResult Player::process(std::span<const float* const> inputs, std::span<float* const> outputs,
                              std::uint32_t frames, const BlockEvents& events, ActionList& actions,
                              std::uint32_t mark, const PortStates& states) noexcept {
    auto& s = *state_;
    actions.count = 0;
    if (const auto status = s.check(inputs, outputs, frames, events, states);
        status != ProcessStatus::ok)
        return {status};
    ProcessResult result;
    std::fill(states.outputs.begin(), states.outputs.end(), std::uint32_t{CYAL_SILENT});
    const auto play = [&](std::uint32_t begin, std::uint32_t end) {
        if (begin == end)
            return;
        const auto part = s.play(inputs, outputs, begin, end, events, actions, states.inputs);
        for (std::size_t i = 0; i < states.outputs.size(); ++i)
            states.outputs[i] &= s.silent[i];
        s.remember(events.parameters, begin, end);
        result.nonFiniteInput |= part.nonFiniteInput;
        result.nonFiniteOutput |= part.nonFiniteOutput;
        result.lostActions |= part.lostActions;
        result.lostRelease |= part.lostRelease;
    };
    // Copying a value takes a fraction of a nanosecond, and a frame lasts microseconds.
    const auto most = [&] {
        return std::uint64_t{frames} * (256 + (s.coming ? 2 * s.coming->fillings.size() : 0));
    };
    const auto take = [&](bool isMark, std::uint32_t frame) {
        const auto ask = [&](std::uint32_t kind, const CyalNote& n, std::uint32_t port) {
            if (actions.count == actions.room.size()) {
                result.lostActions = true;
                result.lostRelease = result.lostRelease || kind == CYAL_END_NOTES;
                return;
            }
            std::uint32_t handled = 0;
            while (handled < events.midi.size() && events.midi[handled].frame < frame)
                ++handled;
            actions.room[actions.count++] = {frame,   kind,   port, n.channel, CYAL_NO_CAUSE, 0,
                                             handled, n.note, 0,    n.source,  n.key,         0};
        };
        const bool other = s.take(isMark, most(), [&](const CyalNote& n, std::uint32_t input) {
            ask(CYAL_NOTE_ENDED, n, input);
        });
        if (other && s.current->instance->entry().midiOutputs)
            ask(CYAL_END_NOTES, {0, 0, 1, CYAL_NO_NOTE, 0, 0, 0, 0, 0}, 0);
    };
    take(false, 0);
    const auto cut = std::min(mark, frames);
    play(0, cut);
    if (mark < frames)
        take(true, mark);
    play(cut, frames);
    return result;
}
void Player::reset() noexcept {
    auto& s = *state_;
    State::release(s.leaving);
    s.current->instance->reset();
}
} // namespace cyal
