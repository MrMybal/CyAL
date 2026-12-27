#include "cyal/Builder.h"
#include "Files.h"
#include "live/Cache.h"
#include "live/Process.h"
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
namespace cyal {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
namespace {
struct Job {
    std::uint64_t document = 0, revision = 0;
    std::shared_ptr<const Program> program;
    Clock::time_point asked, due;
    // While it runs.
    StopSignal* stop = nullptr;
    bool wanted = true;
};
std::string source(const Job& job) {
    return job.program->table().source;
}
} // namespace
struct Builder::State {
    explicit State(BuilderOptions o)
        : options(std::move(o)), cache(options.cache, options.cacheBytes) {}
    BuilderOptions options;
    Cache cache;
    mutable std::mutex mutex; // For everything below, but the identity of the compiler.
    std::condition_variable wake, ready;
    std::map<std::uint64_t, Job> waiting;  // By document: only the latest one counts.
    std::map<std::uint64_t, Job*> running; // The same.
    std::deque<Build> done;
    Counters counters;
    bool ending = false;
    std::vector<std::thread> threads;

    std::mutex compilerMutex;
    fs::file_time_type compilerTime;
    std::uintmax_t compilerSize = 0;
    std::optional<Fingerprint> compilerIdentity;

    // Everything that decides the machine code but the program: the versions of the generator, of
    // LLVM and of the primitives are inside this file. It may be replaced at any time.
    std::optional<Fingerprint> identity() {
        const std::lock_guard lock(compilerMutex);
        std::error_code failure;
        const auto size = fs::file_size(options.compiler, failure);
        const auto time = failure ? compilerTime : fs::last_write_time(options.compiler, failure);
        if (failure)
            return std::nullopt;
        if (!compilerIdentity || time != compilerTime || size != compilerSize) {
            const auto bytes = readFile(options.compiler);
            compilerIdentity = bytes ? std::optional(fingerprint(*bytes)) : std::nullopt;
            compilerTime = time;
            compilerSize = size;
        }
        return compilerIdentity;
    }
    // False when it was interrupted.
    bool make(const Job& job, const StopSignal& stop, Build& build) {
        const auto wanted = source(job);
        const auto compiler = identity();
        build.executable = cache.find(wanted, compiler ? &*compiler : nullptr);
        build.fromCache = build.executable != nullptr;
        if (build.executable)
            return true;
        if (!compiler) {
            build.error = "the compiler is missing, and this program is not in the cache";
            return true;
        }
        const WorkFolder folder(cache.newFolder());
        const auto output = folder.path / "output.txt";
        const auto write = [&](const char* name, const std::string& code) {
            std::ofstream text(folder.path / name, std::ios::binary);
            text << code;
            text.close();
            return !text.fail();
        };
        // The compiler finds the imported modules by themselves, whatever the names of the files.
        bool written = !folder.failure && write("program.cyal", job.program->code());
        const auto& imported = job.program->importedCode();
        for (std::size_t i = 0; written && i < imported.size(); ++i)
            written = write(("import" + std::to_string(i) + ".cyal").c_str(), imported[i]);
        if (!written) {
            build.error = "the folder of the cache cannot be written";
            return true;
        }
        std::uint32_t code = 0;
        switch (run({options.compiler, L"build program.cyal --output program.dll", folder.path,
                     output, options.timeout, options.compilerBytes},
                    stop, code)) {
        case ProcessEnd::stopped:
            return false;
        case ProcessEnd::notStarted:
            build.error = "the compiler cannot be started";
            return true;
        case ProcessEnd::timeout:
            build.error = "the compiler gave no answer in " +
                          std::to_string(options.timeout.count()) + " ms and was stopped";
            return true;
        case ProcessEnd::exited:
            break;
        }
        if (code != 0) {
            char number[16];
            std::snprintf(number, sizeof number, "0x%08X", code);
            build.error = readFile(output).value_or("").substr(0, 4096);
            if (build.error.empty())
                build.error = "the compiler stopped suddenly";
            build.error +=
                std::string(build.error.ends_with('\n') ? "" : " ") + "(code " + number + ")";
            return true;
        }
        build.executable = cache.add(folder.path / "program.dll", wanted, *compiler, build.error);
        return true;
    }
    // The next job in time. Not two for the same program: the second one will find it in the cache.
    std::map<std::uint64_t, Job>::iterator choose() {
        auto best = waiting.end();
        for (auto i = waiting.begin(); i != waiting.end(); ++i) {
            const bool busy = std::any_of(running.begin(), running.end(), [&](const auto& r) {
                return r.first == i->first || source(*r.second) == source(i->second);
            });
            if (!busy && (best == waiting.end() || i->second.due < best->second.due))
                best = i;
        }
        return best;
    }
    void work() {
        std::unique_lock lock(mutex);
        while (!ending) {
            const auto next = choose();
            if (next == waiting.end()) {
                wake.wait(lock);
                continue;
            }
            if (const auto due = next->second.due; due > Clock::now()) {
                wake.wait_until(lock, due);
                continue;
            }
            auto job = std::move(next->second);
            waiting.erase(next);
            StopSignal stop;
            job.stop = &stop;
            running[job.document] = &job;
            lock.unlock();
            Build build;
            bool finished = true;
            try {
                finished = make(job, stop, build);
            } catch (const std::exception& error) {
                build.executable = nullptr;
                build.error = error.what();
            }
            lock.lock();
            running.erase(job.document);
            wake.notify_all(); // Another document may wait for the same program.
            counters.refused = cache.refused();
            ++(!finished           ? counters.stopped
               : !build.executable ? counters.failed
               : build.fromCache   ? counters.fromCache
                                   : counters.compiled);
            if (!finished || !job.wanted)
                continue;
            build.document = job.document;
            build.revision = job.revision;
            build.time =
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - job.asked);
            done.push_back(std::move(build));
            ready.notify_all();
        }
    }
    // What was asked or answered before for this document no longer counts.
    void drop(std::uint64_t document) {
        waiting.erase(document);
        std::erase_if(done, [&](const Build& build) { return build.document == document; });
        if (const auto found = running.find(document); found != running.end()) {
            found->second->wanted = false;
            found->second->stop->set();
        }
    }
};
Builder::Builder(BuilderOptions options) {
    std::error_code ignored;
    for (auto* path : {&options.compiler, &options.cache})
        if (!path->empty())
            *path = fs::absolute(*path, ignored); // The compiler works in another folder.
    state_ = std::make_unique<State>(std::move(options));
    const auto count = std::clamp(state_->options.workers, 1u, 16u);
    for (unsigned i = 0; i < count; ++i)
        state_->threads.emplace_back([s = state_.get()] { s->work(); });
}
Builder::~Builder() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->ending = true;
        for (const auto& [document, job] : state_->running)
            job->stop->set();
    }
    state_->wake.notify_all();
    for (auto& thread : state_->threads)
        thread.join();
}
void Builder::request(std::uint64_t document, std::uint64_t revision,
                      std::shared_ptr<const Program> program) {
    if (!program)
        return;
    const auto now = Clock::now();
    Job job{document, revision, std::move(program), now, now + state_->options.quiet};
    {
        const std::lock_guard lock(state_->mutex);
        const auto found = state_->running.find(document);
        if (found != state_->running.end() && found->second->wanted &&
            source(*found->second) == source(job)) {
            // Exactly what is being made.
            state_->waiting.erase(document);
            found->second->revision = revision;
            return;
        }
        state_->drop(document);
        state_->waiting.insert_or_assign(document, std::move(job));
    }
    state_->wake.notify_all();
}
void Builder::forget(std::uint64_t document) {
    const std::lock_guard lock(state_->mutex);
    state_->drop(document);
}
std::optional<Build> Builder::next(std::chrono::milliseconds wait) {
    std::unique_lock lock(state_->mutex);
    if (!state_->ready.wait_for(lock, wait, [&] { return !state_->done.empty(); }))
        return std::nullopt;
    auto build = std::move(state_->done.front());
    state_->done.pop_front();
    return build;
}
Builder::Counters Builder::counters() const {
    const std::lock_guard lock(state_->mutex);
    return state_->counters;
}
} // namespace cyal
