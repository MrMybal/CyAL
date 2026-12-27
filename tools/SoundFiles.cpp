#include "SoundFiles.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
namespace cyal::files {
namespace {
std::optional<std::string> read(const std::filesystem::path& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(file), {}};
    if (file)
        return bytes;
    const auto name = path.u8string();
    error = "cannot read '" + std::string(name.begin(), name.end()) + "'";
    return std::nullopt;
}
// Little endian, wherever it runs. Zeros after the end.
template <class T> T number(std::string_view bytes, std::size_t at) {
    std::uint64_t bits = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        if (at + i < bytes.size())
            bits |= std::uint64_t{static_cast<unsigned char>(bytes[at + i])} << (8 * i);
    if constexpr (sizeof(T) == 8)
        return std::bit_cast<T>(bits);
    else if constexpr (sizeof(T) == 4)
        return std::bit_cast<T>(static_cast<std::uint32_t>(bits));
    else
        return static_cast<T>(bits);
}
std::string_view trimmed(std::string_view text) {
    constexpr std::string_view blank = " \t\r\n";
    const auto first = text.find_first_not_of(blank);
    return first == std::string_view::npos
               ? std::string_view{}
               : text.substr(first, text.find_last_not_of(blank) - first + 1);
}
std::optional<double> parse(std::string_view text) {
    text = trimmed(text);
    if (text.starts_with('+'))
        text.remove_prefix(1);
    double value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
                   std::isfinite(value)
               ? std::optional(value)
               : std::nullopt;
}
} // namespace
std::optional<Resource::Sound> readWave(std::string_view bytes, std::string& error) {
    const auto fail = [&error](const char* cause) {
        error = cause;
        return std::nullopt;
    };
    if (bytes.size() < 12 || bytes.substr(0, 4) != "RIFF" || bytes.substr(8, 4) != "WAVE")
        return fail("this is not a WAV file");
    std::string_view format, data, sampler;
    for (std::size_t at = 12; at + 8 <= bytes.size();) {
        const auto name = bytes.substr(at, 4);
        const auto size = number<std::uint32_t>(bytes, at + 4);
        const auto chunk = bytes.substr(at + 8, size); // Shorter in a cut file.
        if (name == "fmt ")
            format = chunk;
        else if (name == "data" && data.empty())
            data = chunk;
        else if (name == "smpl")
            sampler = chunk;
        at += 8 + std::size_t{size} + size % 2;
    }
    if (format.size() < 16)
        return fail("this WAV file does not say its format");
    auto tag = number<std::uint16_t>(format, 0);
    if (tag == 0xFFFE && format.size() >= 26)
        tag = number<std::uint16_t>(format, 24);
    const std::size_t channels = number<std::uint16_t>(format, 2),
                      bits = number<std::uint16_t>(format, 14), width = bits / 8;
    const bool whole = tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32),
               real = tag == 3 && (bits == 32 || bits == 64);
    if (!whole && !real)
        return fail("this WAV file is compressed; only whole numbers and floats are read");
    if (channels < 1 || channels > 64)
        return fail("a sound has 1 to 64 channels");
    const auto frames = data.size() / (channels * width);
    if (!frames)
        return fail("this WAV file has no sound");
    Resource::Sound sound;
    sound.sampleRate = number<std::uint32_t>(format, 4);
    sound.channels.assign(channels, std::vector<float>(frames));
    for (std::size_t i = 0; i < frames; ++i)
        for (std::size_t c = 0; c < channels; ++c) {
            const auto at = (i * channels + c) * width;
            double value = 0;
            if (real)
                value = bits == 32 ? static_cast<double>(number<float>(data, at))
                                   : number<double>(data, at);
            else if (bits == 8) // The only one without a sign.
                value = (static_cast<unsigned char>(data[at]) - 128) / 128.0;
            else // Its last byte is the first one of 32 bits.
                value = static_cast<std::int32_t>(number<std::uint32_t>(data.substr(at, width), 0)
                                                  << (32 - bits)) /
                        2147483648.0;
            sound.channels[c][i] = std::isfinite(value) ? static_cast<float>(value) : 0.f;
        }
    if (sampler.size() >= 36) {
        const auto key = number<std::uint32_t>(sampler, 12);
        if (key < 128)
            sound.key = key + number<std::uint32_t>(sampler, 16) / 4294967296.0;
        if (number<std::uint32_t>(sampler, 28) > 0 && sampler.size() >= 52) {
            const std::uint64_t start = number<std::uint32_t>(sampler, 44),
                                end = std::uint64_t{number<std::uint32_t>(sampler, 48)} + 1;
            if (start < end && end <= frames) {
                sound.loopStart = static_cast<std::uint32_t>(start);
                sound.loopEnd = static_cast<std::uint32_t>(end);
            }
        }
    }
    return sound;
}
namespace {
using Opcodes = std::map<std::string, std::string, std::less<>>;
// "60", or a name: "c4" is the same key, "f#3", "db-1".
std::optional<double> keyOf(std::string_view text) {
    text = trimmed(text);
    if (const auto value = parse(text))
        return value;
    constexpr std::string_view names = "c d ef g a b";
    if (text.empty())
        return std::nullopt;
    const auto step = names.find(static_cast<char>(text[0] | 0x20));
    if (step == std::string_view::npos || names[step] == ' ')
        return std::nullopt;
    text.remove_prefix(1);
    double key = static_cast<double>(step);
    if (text.starts_with('#') || text.starts_with('b')) {
        key += text[0] == '#' ? 1 : -1;
        text.remove_prefix(1);
    }
    const auto octave = parse(text);
    return octave ? std::optional(key + 12 * (*octave + 1)) : std::nullopt;
}
// The words before a '=' on a line, each with everything until the next one.
void readLine(std::string_view line, Opcodes& into) {
    const auto word = [&](std::size_t equal) { // Its start.
        auto at = equal;
        while (at > 0 &&
               (std::isalnum(static_cast<unsigned char>(line[at - 1])) || line[at - 1] == '_'))
            --at;
        return at;
    };
    for (auto equal = line.find('='); equal != std::string_view::npos;) {
        auto next = line.find('=', equal + 1);
        while (next != std::string_view::npos && word(next) == next) // Of a value: "a==b".
            next = line.find('=', next + 1);
        const auto end = next == std::string_view::npos ? line.size() : word(next);
        if (const auto start = word(equal); start < equal)
            into.insert_or_assign(std::string(line.substr(start, equal - start)),
                                  std::string(trimmed(line.substr(equal + 1, end - equal - 1))));
        equal = next;
    }
}
struct Region {
    const Opcodes& all;
    std::set<std::string>& used;
    std::string& error;
    std::string text(const char* name, const char* otherwise = "") const {
        used.insert(name);
        const auto found = all.find(name);
        return found == all.end() ? otherwise : found->second;
    }
    template <class F> double value(const char* name, double otherwise, F read) const {
        used.insert(name);
        const auto found = all.find(name);
        if (found == all.end())
            return otherwise;
        const auto result = read(found->second);
        if (!result && error.empty())
            error = std::string(name) + "=" + found->second + " is not a number";
        return result.value_or(otherwise);
    }
    double real(const char* name, double otherwise) const {
        return value(name, otherwise, parse);
    }
    double key(const char* name, double otherwise) const {
        return value(name, otherwise, keyOf);
    }
    std::uint32_t whole(const char* name, double otherwise) const {
        return static_cast<std::uint32_t>(std::clamp(real(name, otherwise), 0.0, 4294967295.0));
    }
};
// What does not matter here, or only to somebody who reads the file.
bool harmless(std::string_view name) {
    return name.starts_with("label_") || name.ends_with("_label") || name.starts_with("set_cc") ||
           name.starts_with("ampeg_") || name == "default_path";
}
} // namespace
std::optional<Instrument> readSfz(std::string_view text, const std::filesystem::path& folder,
                                  std::string& error) {
    // By level: what a header gives to those that follow, until another one as high.
    static constexpr std::string_view levels[] = {"control", "global", "master", "group", "region"};
    Opcodes heads[std::size(levels)];
    std::vector<Opcodes> regions;
    std::size_t level = std::size(levels); // None yet.
    const auto finish = [&] {
        if (level != 4)
            return;
        Opcodes all;
        for (std::size_t i = std::size(levels); i-- > 0;)
            all.insert(heads[i].begin(), heads[i].end()); // The nearest one wins.
        regions.push_back(std::move(all));
    };
    Opcodes ignoredHeader;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        auto line = text.substr(at, end - at);
        at = end + 1;
        line = line.substr(0, line.find("//"));
        while (!trimmed(line).empty()) {
            const auto open = line.find('<');
            readLine(line.substr(0, open),
                     level < std::size(levels) ? heads[level] : ignoredHeader);
            if (open == std::string_view::npos)
                break;
            const auto close = line.find('>', open);
            if (close == std::string_view::npos) {
                error = "a header has no '>'";
                return std::nullopt;
            }
            finish();
            const auto name = line.substr(open + 1, close - open - 1);
            level = static_cast<std::size_t>(std::find(std::begin(levels), std::end(levels), name) -
                                             std::begin(levels));
            for (auto i = level; i < std::size(levels); ++i)
                heads[i].clear();
            line.remove_prefix(close + 1);
        }
    }
    finish();
    Instrument result;
    std::set<std::string> used, skipped;
    std::map<std::string, std::uint32_t> known; // Files already read.
    for (const auto& opcodes : regions) {
        const Region region{opcodes, used, error};
        const auto trigger = region.text("trigger", "attack");
        const auto file = region.text("sample");
        if (file.empty() || region.real("end", 0) < 0)
            continue;
        if (trigger != "attack" && trigger != "release") {
            skipped.insert("trigger=" + trigger);
            continue;
        }
        auto path = region.text("default_path") + file;
        std::replace(path.begin(), path.end(), '\\', '/');
        const auto [found, added] =
            known.try_emplace(path, static_cast<std::uint32_t>(known.size()));
        if (added) {
            const auto bytes = read(
                folder / std::filesystem::path(std::u8string(path.begin(), path.end())), error);
            auto sound = bytes ? readWave(*bytes, error) : std::nullopt;
            if (!sound) {
                if (bytes)
                    error = "'" + path + "': " + error;
                return std::nullopt;
            }
            result.sounds.push_back(std::move(*sound));
        }
        const auto& sound = result.sounds[found->second];
        const auto frames = static_cast<std::uint32_t>(sound.channels[0].size());
        Resource::Zone z;
        z.sound = found->second;
        z.trigger = trigger == "release" ? CYAL_ON_RELEASE : CYAL_ON_PRESS;
        const double key = region.key("key", -1), known60 = key >= 0 ? key : 60;
        const auto edge = [&](const char* name, double otherwise) {
            return static_cast<std::uint32_t>(
                std::clamp(region.key(name, key >= 0 ? key : otherwise), 0.0, 127.0));
        };
        z.lowKey = edge("lokey", 0);
        z.highKey = edge("hikey", 127);
        // sample: the one that the file itself says.
        const auto center = region.text("pitch_keycenter") == "sample"
                                ? sound.key
                                : region.key("pitch_keycenter", known60);
        z.key = center - region.real("tune", 0) / 100 - region.real("transpose", 0);
        // Between two velocities of MIDI, so that each one is in a single zone.
        const auto low = region.real("lovel", 0), high = region.real("hivel", 127);
        z.lowVelocity = std::clamp((low - 0.5) / 127, 0.0, 1.0);
        z.highVelocity = high >= 127 ? 1 : std::clamp((high + 0.5) / 127, 0.0, 1.0);
        if (opcodes.contains("xfin_hivel")) {
            const auto from = region.real("xfin_lovel", 0) / 127;
            z.lowVelocity = std::max(z.lowVelocity, std::clamp(from, 0.0, 1.0));
            z.velocityFadeIn = std::max(0.0, region.real("xfin_hivel", 0) / 127 - z.lowVelocity);
        }
        if (opcodes.contains("xfout_lovel")) {
            const auto to = region.real("xfout_hivel", 127) / 127;
            z.highVelocity = std::min(z.highVelocity, std::clamp(to, 0.0, 1.0));
            z.velocityFadeOut = std::max(0.0, z.highVelocity - region.real("xfout_lovel", 0) / 127);
        }
        z.gain = std::pow(10, std::clamp(region.real("volume", 0), -144.0, 48.0) / 20) *
                 std::max(0.0, region.real("amplitude", 100)) / 100;
        z.pan = std::clamp(region.real("pan", 0) / 100, -1.0, 1.0);
        z.releaseDecay = std::max(0.0, region.real("rt_decay", 0));
        z.start = region.whole("offset", 0);
        // The last frame that plays, in the file.
        const auto last = [&](const char* name) {
            return std::min(region.whole(name, 0), frames - 1) + 1;
        };
        z.end = opcodes.contains("end") ? last("end") : frames;
        const auto mode = region.text("loop_mode", sound.loopEnd ? "loop_continuous" : "no_loop");
        const auto loopStart = region.whole("loop_start", sound.loopStart);
        const auto loopEnd = opcodes.contains("loop_end") ? last("loop_end")
                             : sound.loopEnd              ? sound.loopEnd
                                                          : z.end;
        const auto fade = region.real("loop_crossfade", 0) * sound.sampleRate;
        if (mode.starts_with("loop") && loopStart < loopEnd) {
            z.loopStart = loopStart;
            z.loopEnd = loopEnd;
            z.flags = mode == "loop_sustain" ? CYAL_LOOP_UNTIL_RELEASE : 0;
            z.loopFade = std::min({static_cast<std::uint32_t>(std::clamp(fade, 0.0, 1e9)),
                                   loopStart, loopEnd - loopStart});
        }
        if (mode == "one_shot")
            skipped.insert("loop_mode=one_shot");
        z.turns = std::max(1u, region.whole("seq_length", 1));
        z.turn = std::max(1u, region.whole("seq_position", 1)) - 1;
        z.group = region.whole("group", 0);
        z.mutedBy = region.whole("off_by", 0);
        if (z.lowKey <= z.highKey && z.lowVelocity <= z.highVelocity && z.turn < z.turns &&
            z.start < z.end)
            result.zones.push_back(z); // Another one never plays.
        for (const auto& [name, unused] : opcodes)
            if (!used.contains(name) && !harmless(name))
                skipped.insert(name);
        if (!error.empty())
            return std::nullopt;
    }
    if (result.zones.empty()) {
        error = "this SFZ file has no region to play";
        return std::nullopt;
    }
    result.ignored.assign(skipped.begin(), skipped.end());
    return result;
}
std::shared_ptr<const Resource> load(const CyalResource& wanted, const std::filesystem::path& path,
                                     std::string& error, std::string& warning) {
    const auto bytes = read(path, error);
    if (!bytes)
        return nullptr;
    const auto kind = static_cast<ResourceKind>(wanted.kind);
    std::shared_ptr<const Resource> result;
    if (kind == ResourceKind::neural || kind == ResourceKind::soundModel) {
        std::vector<std::vector<float>> rows;
        for (std::size_t at = 0; at < bytes->size();) {
            const auto end = std::min(bytes->find('\n', at), bytes->size());
            const auto line = trimmed(std::string_view(*bytes).substr(at, end - at));
            at = end + 1;
            if (line.empty())
                continue;
            auto& row = rows.emplace_back();
            for (std::size_t i = 0; i <= line.size();) {
                const auto stop = std::min(line.find(',', i), line.size());
                const auto value = parse(line.substr(i, stop - i));
                if (!value) {
                    error = "a model is made of lines of numbers, separated by commas";
                    return nullptr;
                }
                row.push_back(static_cast<float>(*value));
                i = stop + 1;
            }
        }
        result = Resource::model(kind, std::move(rows), wanted.format);
    } else if (kind == ResourceKind::multisample && path.extension() != ".wav" &&
               path.extension() != ".WAV") {
        auto instrument = readSfz(*bytes, path.parent_path(), error);
        if (!instrument)
            return nullptr;
        for (const auto& name : instrument->ignored)
            warning += (warning.empty() ? "ignored in this SFZ file: " : ", ") + name;
        result = Resource::multisample(std::move(instrument->sounds), std::move(instrument->zones));
    } else {
        auto sound = readWave(*bytes, error);
        if (!sound)
            return nullptr;
        const auto frames = static_cast<std::uint32_t>(sound->channels[0].size());
        if (kind == ResourceKind::wavetable) {
            result = Resource::wavetable(std::move(sound->channels),
                                         frames % 2048 ? frames : std::uint32_t{2048});
        } else if (kind == ResourceKind::impulse) {
            result = Resource::impulse(std::move(sound->channels), sound->sampleRate);
        } else if (kind == ResourceKind::multisample) {
            Resource::Zone zone;
            zone.key = sound->key;
            zone.loopStart = sound->loopStart;
            zone.loopEnd = sound->loopEnd;
            std::vector<Resource::Sound> one;
            one.push_back(std::move(*sound));
            result = Resource::multisample(std::move(one), {zone});
        } else {
            result = Resource::sample(std::move(*sound));
        }
    }
    if (!result)
        error = "the numbers of this file make no sense for this kind of resource";
    return result;
}
} // namespace cyal::files
