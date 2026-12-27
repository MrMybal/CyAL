#include "cyal/Instance.h"
#include "runtime/Runtime.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
namespace cyal {
void Instance::Free::operator()(std::byte* memory) const noexcept {
    ::operator delete(memory, alignment);
}
std::unique_ptr<Instance> Instance::create(std::shared_ptr<const Executable> executable,
                                           std::string_view entry) {
    if (!executable)
        return nullptr;
    const auto& table = executable->table();
    for (std::uint32_t i = 0; i < table.entryCount; ++i)
        if (entry == table.entries[i]->name)
            return std::unique_ptr<Instance>(
                new Instance(std::move(executable), *table.entries[i]));
    return nullptr;
}
Instance::Instance(std::shared_ptr<const Executable> executable, const CyalEntry& entry)
    : executable_(std::move(executable)), entry_(&entry), settings_(entry.parameterCount),
      values_(entry.valueCount), contents_(entry.resourceCount) {
    const std::align_val_t alignment{static_cast<std::size_t>(entry.memoryAlignment)};
    memory_ = {static_cast<std::byte*>(
                   ::operator new(static_cast<std::size_t>(entry.memorySize), alignment)),
               Free{alignment}};
    entry_->initialize(entry_, memory_.get());
}
std::optional<std::uint32_t> Instance::findParameter(std::string_view id) const noexcept {
    for (std::uint32_t i = 0; i < entry_->parameterCount; ++i)
        if (id == entry_->parameters[i]->id)
            return i;
    return std::nullopt;
}
std::optional<std::uint32_t> Instance::findControl(std::string_view id) const noexcept {
    for (std::uint32_t i = 0; i < entry_->controlCount; ++i)
        if (id == entry_->controls[i]->id)
            return i;
    return std::nullopt;
}
std::optional<std::uint32_t> Instance::findMidi(std::string_view id) const noexcept {
    std::uint32_t before[2] = {0, 0};
    for (std::uint32_t i = 0; i < entry_->portCount; ++i) {
        const auto& port = *entry_->ports[i];
        if (port.kind != CYAL_MIDI)
            continue;
        if (id == port.id)
            return before[port.isOutput];
        ++before[port.isOutput];
    }
    return std::nullopt;
}
std::optional<std::uint32_t> Instance::findResource(std::string_view id) const noexcept {
    for (std::uint32_t i = 0; i < entry_->resourceCount; ++i)
        if (id == entry_->resources[i]->id)
            return i;
    return std::nullopt;
}
ResourceStatus Instance::lend(std::uint32_t resource, const CyalContent* content) noexcept {
    return static_cast<ResourceStatus>(entry_->give(entry_, memory_.get(), resource, content));
}
ResourceStatus Instance::takeBack(std::uint32_t resource, const CyalContent& content) noexcept {
    return static_cast<ResourceStatus>(entry_->takeBack(entry_, memory_.get(), resource, &content));
}
ResourceStatus Instance::give(std::uint32_t resource,
                              std::shared_ptr<const Resource> content) noexcept {
    static_assert(std::tuple_size_v<decltype(Contents::all)> == runtime::maximumContents);
    if (resource >= contents_.size())
        return ResourceStatus::unknown;
    collectResources();
    auto& own = contents_[resource];
    auto place = std::find(own.all.begin(), own.all.end(), content); // Null: a free one.
    // With no free place, the instance refuses it as well.
    const auto status = lend(resource, content ? &content->content() : nullptr);
    if (status != ResourceStatus::ok)
        return status;
    if (content && place == own.all.end())
        place = std::find(own.all.begin(), own.all.end(), nullptr);
    if (content)
        *place = content;
    own.present = std::move(content);
    return status;
}
std::size_t Instance::collectResources() noexcept {
    std::size_t kept = 0;
    for (std::uint32_t i = 0; i < contents_.size(); ++i)
        for (auto& content : contents_[i].all)
            if (content && content != contents_[i].present) {
                if (takeBack(i, content->content()) == ResourceStatus::ok)
                    content.reset();
                else
                    ++kept;
            }
    return kept;
}
std::shared_ptr<const Resource> Instance::resource(std::uint32_t index) const noexcept {
    return index < contents_.size() ? contents_[index].present : nullptr;
}
double Instance::parameter(std::uint32_t index) const noexcept {
    if (index >= entry_->parameterCount)
        return 0;
    entry_->save(entry_, memory_.get(), settings_.data(), values_.data());
    return settings_[index].base.to;
}
bool Instance::prepare(const PrepareInfo& info) noexcept {
    info_ = info;
    CyalPreparation asked{};
    asked.size = sizeof asked;
    asked.maximumFrames = info.maximumFrames;
    asked.sampleRate = info.sampleRate;
    asked.quality = static_cast<std::uint32_t>(info.quality);
    asked.voices = info.voices;
    asked.flags = info.flushesDenormals ? CYAL_FLUSHES_DENORMALS : 0;
    prepared_ = {};
    prepared_.size = sizeof prepared_;
    if (entry_->prepare(entry_, memory_.get(), &asked, &prepared_) != CYAL_OK ||
        prepared_.storageSize >
            static_cast<std::uint64_t>(std::numeric_limits<std::ptrdiff_t>::max()))
        return false;
    storage_.reset(); // First: two long delays may not fit together.
    constexpr std::align_val_t alignment{CYAL_STORAGE_ALIGNMENT};
    if (const auto size = static_cast<std::size_t>(prepared_.storageSize)) {
        storage_ = {static_cast<std::byte*>(::operator new(size, alignment, std::nothrow)),
                    Free{alignment}};
        if (!storage_)
            return false;
    }
    return entry_->start(entry_, memory_.get(), storage_.get()) == CYAL_OK;
}
void Instance::reset() noexcept {
    entry_->reset(entry_, memory_.get());
}
ProcessResult Instance::process(std::span<const float* const> inputs,
                                std::span<float* const> outputs, std::uint32_t frames,
                                std::span<const ParameterEvent> events) noexcept {
    ActionList none;
    return process(inputs, outputs, frames, {events}, none);
}
ProcessResult Instance::process(std::span<const float* const> inputs,
                                std::span<float* const> outputs, std::uint32_t frames,
                                const BlockEvents& events, ActionList& actions,
                                const PortStates& states) noexcept {
    actions.count = 0;
    if ((!states.inputs.empty() && states.inputs.size() != entry_->inputPorts) ||
        (!states.outputs.empty() && states.outputs.size() != entry_->outputPorts))
        return {ProcessStatus::wrongChannels};
    // Not std::max on a list: MSVC makes a slow call of it, seen on short blocks.
    const std::size_t most = info_.maximumEvents;
    if ((events.parameters.size() > most || events.midi.size() > most ||
         events.controls.size() > most || events.song.size() > most) &&
        info_.maximumFrames)
        return {ProcessStatus::tooManyEvents};
    const auto count = [](const auto& items) { return static_cast<std::uint32_t>(items.size()); };
    const CyalBlock block{sizeof(CyalBlock),
                          frames,
                          inputs.data(),
                          outputs.data(),
                          states.inputs.empty() ? nullptr : states.inputs.data(),
                          states.outputs.empty() ? nullptr : states.outputs.data(),
                          events.parameters.data(),
                          events.midi.data(),
                          events.controls.data(),
                          events.song.data(),
                          actions.room.data(),
                          &actions.count,
                          count(inputs),
                          count(outputs),
                          count(events.parameters),
                          count(events.midi),
                          count(events.controls),
                          count(events.song),
                          count(actions.room),
                          0};
    const auto result = entry_->process(entry_, memory_.get(), &block);
    return {static_cast<ProcessStatus>(result & CYAL_STATUS_MASK),
            (result & CYAL_NON_FINITE_INPUT) != 0, (result & CYAL_NON_FINITE_OUTPUT) != 0,
            (result & CYAL_LOST_ACTIONS) != 0, (result & CYAL_LOST_RELEASE) != 0};
}
void Instance::save(std::span<CyalSetting> settings, std::span<double> values) const noexcept {
    if (settings.size() == entry_->parameterCount && values.size() == entry_->valueCount)
        entry_->save(entry_, memory_.get(), settings.data(), values.data());
}
bool Instance::restore(std::span<const CyalSetting> settings,
                       std::span<const double> values) noexcept {
    return settings.size() == entry_->parameterCount && values.size() == entry_->valueCount &&
           entry_->restore(entry_, memory_.get(), settings.data(), values.data()) == CYAL_OK;
}
CyalView Instance::view(std::uint32_t buffer, std::uint32_t copy) const noexcept {
    CyalView result{};
    result.size = sizeof result;
    if (buffer < entry_->bufferCount && copy < entry_->buffers[buffer]->copies && storage_)
        entry_->view(entry_, memory_.get(), buffer, copy, &result);
    return result;
}
bool Instance::place(std::uint32_t buffer, std::uint32_t now, std::uint32_t filled,
                     std::uint32_t copy) noexcept {
    return buffer < entry_->bufferCount &&
           entry_->place(entry_, memory_.get(), buffer, copy, now, filled) == CYAL_OK;
}
std::uint32_t Instance::sounding(std::span<CyalNote> notes) const noexcept {
    return entry_->sounding(entry_, memory_.get(), notes.data(),
                            static_cast<std::uint32_t>(notes.size()));
}
namespace {
// Calls work(buffer, copy) for each delay and each array.
template <class F> void eachCopy(const CyalEntry& entry, F work) {
    for (std::uint32_t i = 0; i < entry.bufferCount; ++i)
        for (std::uint32_t c = 0; c < entry.buffers[i]->copies; ++c)
            work(i, c);
}
} // namespace
bool Instance::exchangeBuffers(Instance& other) noexcept {
    if (entry_->bufferCount != other.entry_->bufferCount ||
        prepared_.storageSize != other.prepared_.storageSize ||
        info_.maximumFrames != other.info_.maximumFrames)
        return false;
    const auto offset = [](const Instance& i, const CyalView& v) {
        return static_cast<const std::byte*>(v.data) - i.storage_.get();
    };
    for (std::uint32_t i = 0; i < entry_->bufferCount; ++i)
        if (entry_->buffers[i]->copies != other.entry_->buffers[i]->copies)
            return false;
    bool fits = true;
    eachCopy(*entry_, [&](std::uint32_t i, std::uint32_t c) {
        const auto &a = *entry_->buffers[i], &b = *other.entry_->buffers[i];
        const auto mine = view(i, c), its = other.view(i, c);
        fits = fits && a.kind == b.kind && a.type == b.type && mine.length == its.length &&
               mine.data && its.data && offset(*this, mine) == offset(other, its);
    });
    if (!fits)
        return false;
    // The places in the delays go with them.
    eachCopy(*entry_, [&](std::uint32_t i, std::uint32_t c) {
        const auto mine = view(i, c), its = other.view(i, c);
        if (entry_->buffers[i]->kind == CYAL_HISTORY) {
            (void)place(i, its.now, its.filled, c);
            (void)other.place(i, mine.now, mine.filled, c);
        }
    });
    std::swap(storage_, other.storage_);
    (void)entry_->exchange(entry_, memory_.get(), storage_.get());
    (void)entry_->exchange(entry_, other.memory_.get(), other.storage_.get());
    return true;
}
namespace {
// Calls work(value) with a reference to a value of a buffer.
template <class F>
void withValue(const CyalView& view, std::uint32_t type, std::size_t index, F work) {
    if (type == CYAL_FLOAT)
        work(static_cast<float*>(view.data)[index]);
    else if (type == CYAL_DOUBLE)
        work(static_cast<double*>(view.data)[index]);
    else if (type == CYAL_INT)
        work(static_cast<std::int32_t*>(view.data)[index]);
    else
        work(static_cast<std::uint8_t*>(view.data)[index]);
}
} // namespace
SavedState Instance::saveState() const {
    save(settings_, values_);
    SavedState state;
    for (std::size_t i = 0; i < settings_.size(); ++i)
        state.settings.push_back({entry_->parameters[i]->id, settings_[i]});
    const auto* next = values_.data();
    for (std::uint32_t i = 0; i < entry_->fieldCount; next += entry_->fields[i++]->copies)
        state.values.push_back({entry_->fields[i]->path,
                                entry_->fields[i]->format,
                                {next, next + entry_->fields[i]->copies}});
    eachCopy(*entry_, [&](std::uint32_t i, std::uint32_t c) {
        const auto& description = *entry_->buffers[i];
        const auto from = view(i, c);
        auto& saved = state.buffers.emplace_back();
        saved.path = description.path;
        saved.array = description.kind == CYAL_ARRAY;
        saved.type = static_cast<NumberType>(description.type);
        const std::size_t first = saved.array ? 0 : from.now + from.length - from.filled;
        for (std::size_t k = 0; k < from.filled; ++k)
            withValue(from, description.type, (first + k) % from.length,
                      [&](auto& value) { saved.values.push_back(static_cast<double>(value)); });
    });
    for (std::uint32_t i = 0; i < entry_->resourceCount; ++i) {
        auto& saved = state.resources.emplace_back();
        saved.id = entry_->resources[i]->id;
        for (const auto& content : contents_[i].all)
            if (content && content != contents_[i].present)
                saved.all.push_back(content);
        saved.all.push_back(contents_[i].present);
    }
    return state;
}
bool Instance::restoreState(const SavedState& state) {
    std::size_t buffers = 0;
    eachCopy(*entry_, [&](std::uint32_t, std::uint32_t) { ++buffers; });
    if (state.settings.size() != settings_.size() || state.values.size() != entry_->fieldCount ||
        state.buffers.size() != buffers || state.resources.size() != entry_->resourceCount)
        return false;
    for (std::uint32_t i = 0; i < entry_->resourceCount; ++i) {
        const auto& saved = state.resources[i];
        if (saved.id != entry_->resources[i]->id || saved.all.empty() ||
            saved.all.size() > runtime::maximumContents + !saved.all.back())
            return false;
        for (const auto& content : saved.all)
            if (content ? !content->suits(*entry_->resources[i]) : &content != &saved.all.back())
                return false;
    }
    std::vector<CyalSetting> settings;
    std::vector<double> values;
    for (std::size_t i = 0; i < settings_.size(); ++i) {
        if (state.settings[i].id != entry_->parameters[i]->id)
            return false;
        settings.push_back(state.settings[i].setting);
    }
    for (std::uint32_t i = 0; i < entry_->fieldCount; ++i) {
        const auto& saved = state.values[i];
        const auto& field = *entry_->fields[i];
        if (saved.path != field.path || saved.format != field.format ||
            saved.values.size() != field.copies)
            return false;
        values.insert(values.end(), saved.values.begin(), saved.values.end());
    }
    bool fits = true;
    std::size_t next = 0;
    eachCopy(*entry_, [&](std::uint32_t i, std::uint32_t c) {
        const auto& description = *entry_->buffers[i];
        const auto& saved = state.buffers[next++];
        fits = fits && saved.path == description.path &&
               saved.array == (description.kind == CYAL_ARRAY) &&
               static_cast<std::uint32_t>(saved.type) == description.type &&
               (!saved.array || saved.values.size() == view(i, c).length);
    });
    if (!fits || !restore(settings, values))
        return false;
    if (entry_->resourceCount) { // From silence, the contents change at once.
        entry_->reset(entry_, memory_.get());
        for (std::uint32_t i = 0; i < entry_->resourceCount; ++i)
            (void)give(i, nullptr);
        collectResources();
        // From here on, nothing is forgotten before the values that refer to it are there.
        for (std::uint32_t i = 0; i < entry_->resourceCount; ++i) {
            auto& own = contents_[i];
            for (std::size_t k = 0; k < state.resources[i].all.size(); ++k) {
                const auto& content = state.resources[i].all[k];
                (void)lend(i, content ? &content->content() : nullptr);
                if (content)
                    own.all[k] = content;
                own.present = content;
            }
        }
        (void)restore(settings, values);
    }
    next = 0;
    eachCopy(*entry_, [&](std::uint32_t i, std::uint32_t c) {
        const auto& saved = state.buffers[next++];
        const auto to = view(i, c);
        const auto count = std::min<std::size_t>(saved.values.size(), to.length);
        const auto first = saved.values.size() - count;
        for (std::size_t k = 0; k < count; ++k)
            withValue(to, entry_->buffers[i]->type, k, [&](auto& value) {
                value =
                    static_cast<std::remove_reference_t<decltype(value)>>(saved.values[first + k]);
            });
        const auto filled = static_cast<std::uint32_t>(count);
        if (!saved.array)
            (void)place(i, filled % to.length, filled, c);
    });
    return true;
}
// Everything about one instance, to compute a block again: for the same instance only.
class Snapshot {
  public:
    explicit Snapshot(Instance& instance)
        : instance_(instance), memory_(static_cast<std::size_t>(instance.entry_->memorySize)),
          storage_(static_cast<std::size_t>(instance.prepared_.storageSize)) {}
    void take() {
        copy(memory_.data(), instance_.memory_.get(), memory_.size());
        copy(storage_.data(), instance_.storage_.get(), storage_.size());
    }
    void giveBack() {
        copy(instance_.memory_.get(), memory_.data(), memory_.size());
        copy(instance_.storage_.get(), storage_.data(), storage_.size());
    }

  private:
    static void copy(std::byte* to, const std::byte* from, std::size_t size) {
        if (size)
            std::memcpy(to, from, size);
    }
    Instance& instance_;
    std::vector<std::byte> memory_, storage_;
};
namespace {
bool sorted(const auto& events) {
    return std::is_sorted(events.begin(), events.end(),
                          [](const auto& a, const auto& b) { return a.frame < b.frame; });
}
// The events of a list that fall in one block after the other.
template <class T> class Cursor {
  public:
    explicit Cursor(std::span<const T> all) : all_(all) {}
    std::span<const T> take(std::uint32_t start, std::uint32_t count) {
        first_ += static_cast<std::uint32_t>(block_.size());
        block_.clear();
        for (auto i = first_; i < all_.size() && all_[i].frame - start < count; ++i) {
            block_.push_back(all_[i]);
            block_.back().frame -= start;
        }
        return block_;
    }
    [[nodiscard]] std::uint32_t first() const noexcept { // Of the block, in the whole list.
        return first_;
    }

  private:
    std::span<const T> all_;
    std::vector<T> block_;
    std::uint32_t first_ = 0;
};
} // namespace
Rendering render(Instance& instance, const std::vector<std::vector<float>>& inputs,
                 std::uint32_t frames, std::span<const ParameterEvent> events,
                 std::uint32_t blockFrames, double sampleRate) {
    return renderEvents(instance, inputs, frames, {events}, blockFrames, sampleRate);
}
Rendering renderEvents(Instance& instance, const std::vector<std::vector<float>>& inputs,
                       std::uint32_t frames, const BlockEvents& events, std::uint32_t blockFrames,
                       double sampleRate) {
    RenderOptions options;
    options.blockFrames = blockFrames;
    options.sampleRate = sampleRate;
    return renderEvents(instance, inputs, frames, events, options);
}
Rendering renderEvents(Instance& instance, const std::vector<std::vector<float>>& inputs,
                       std::uint32_t frames, const BlockEvents& events,
                       const RenderOptions& options) {
    Rendering rendering;
    const auto refuse = [&](ProcessStatus status) {
        rendering.result = {status};
        rendering.outputs.clear();
        rendering.actions.clear();
        return rendering;
    };
    const auto most = std::max(
        {events.parameters.size(), events.midi.size(), events.controls.size(), events.song.size()});
    if (!instance.prepare({options.sampleRate, options.blockFrames,
                           static_cast<std::uint32_t>(most), options.quality, options.voices}))
        return refuse(ProcessStatus::notPrepared);
    // Channels without a signal may be shorter.
    const auto& entry = instance.entry();
    const auto& states = options.inputStates;
    if (inputs.size() != entry.inputChannels ||
        (!states.empty() && states.size() != entry.inputPorts))
        return refuse(ProcessStatus::wrongChannels);
    std::vector<bool> live;
    std::size_t port = 0;
    for (std::uint32_t i = 0; i < entry.portCount; ++i)
        if (const auto& p = *entry.ports[i]; p.kind == CYAL_AUDIO && !p.isOutput)
            live.insert(live.end(), p.channels, states.empty() || !states[port++]);
    for (std::size_t c = 0; c < inputs.size(); ++c)
        if (live[c] && inputs[c].size() < frames)
            return refuse(ProcessStatus::wrongChannels);
    if (!sorted(events.parameters) || !sorted(events.midi) || !sorted(events.controls) ||
        !sorted(events.song))
        return refuse(ProcessStatus::unsortedEvents);
    const auto late = [&](const auto& list) {
        return !list.empty() && list.back().frame >= frames;
    };
    if (late(events.parameters) || late(events.midi) || late(events.controls) || late(events.song))
        return refuse(ProcessStatus::eventOutsideBlock);
    rendering.outputs.assign(instance.outputChannels(), std::vector<float>(frames));
    std::vector<const float*> in(inputs.size());
    std::vector<float*> out(rendering.outputs.size());
    Cursor parameters(events.parameters);
    Cursor midi(events.midi);
    Cursor controls(events.controls);
    Cursor song(events.song);
    // Nothing limits the memory here: a block that asks for more is processed again.
    std::vector<Action> room(256);
    const bool asks = entry.midiInputs || entry.midiOutputs || entry.controlCount;
    Snapshot before(instance);
    for (std::uint32_t start = 0; start < frames;) {
        const auto count = std::min(options.blockFrames, frames - start);
        for (std::size_t c = 0; c < in.size(); ++c)
            in[c] = live[c] ? inputs[c].data() + start : nullptr;
        for (std::size_t c = 0; c < out.size(); ++c)
            out[c] = rendering.outputs[c].data() + start;
        const BlockEvents block{parameters.take(start, count), midi.take(start, count),
                                controls.take(start, count), song.take(start, count)};
        if (asks)
            before.take();
        ActionList actions{room};
        auto result = instance.process(in, out, count, block, actions, {states});
        while (asks && result.lostActions && room.size() < std::size_t{1} << 24) {
            before.giveBack();
            room.resize(4 * room.size());
            actions = {room};
            result = instance.process(in, out, count, block, actions, {states});
        }
        if (result.status != ProcessStatus::ok)
            return refuse(result.status);
        for (auto action : actions.all()) {
            action.frame += start;
            action.handled += midi.first();
            if (action.cause != CYAL_NO_CAUSE)
                action.index += action.cause == CYAL_CAUSE_MIDI ? midi.first() : controls.first();
            rendering.actions.push_back(action);
        }
        rendering.result.lostActions |= result.lostActions;
        rendering.result.lostRelease |= result.lostRelease;
        rendering.result.nonFiniteInput |= result.nonFiniteInput;
        rendering.result.nonFiniteOutput |= result.nonFiniteOutput;
        start += count;
    }
    return rendering;
}
} // namespace cyal
