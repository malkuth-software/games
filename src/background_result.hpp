#pragma once
// The result of a view's work on another thread (a board dealt, a level or scene
// made), able to arm the view's clock when it completes. The work runs under
// std::async. A view that has nothing to do but wait for it calls wake_when_ready()
// with its clock's wake (games::PacedFrames::wake) and rests (PacedFrames::stop): once
// the result is set the wake posts start() to the window's thread, at once if it is
// already set, and the view's next step finds ready() true. No step looks again on a
// timer.
//
// Like the std::future of std::async it replaces, it waits for the work when it is
// destroyed or assigned over.
#include "paced_frames.hpp"

#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <tuple>
#include <type_traits>
#include <utility>

namespace games {

// Work on another thread tells the view's clock it completed: the thread calls complete()
// once its result is visible; the UI thread calls wake_when_done() when it has nothing to
// do but wait. Whichever comes second calls the wake (posted to the window's thread).
// Held by shared_ptr by both threads.
class CompletionWake final {
public:
    void wake_when_done(PacedFrames::Wake wake) {
        bool done = false;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            done = done_;
            if (!done)
                wake_ = std::move(wake);
        }
        if (done)
            wake();
    }
    void complete() noexcept {
        PacedFrames::Wake wake;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            done_ = true;
            wake = std::move(wake_);
        }
        wake();
    }
    // A fresh start for the next piece of work.
    void reset() noexcept {
        const std::lock_guard<std::mutex> lock(mutex_);
        done_ = false;
        wake_ = PacedFrames::Wake{};
    }

private:
    std::mutex mutex_;
    PacedFrames::Wake wake_;
    bool done_ = false;
};

template <typename Result>
class BackgroundResult final {
public:
    BackgroundResult() = default;
    // Runs work(arguments...) on its own thread.
    template <typename Work, typename... Arguments>
    explicit BackgroundResult(Work work, Arguments... arguments) : slot_(std::make_shared<CompletionWake>()) {
        std::promise<Result> promise;
        result_ = promise.get_future();
        worker_ = std::async(std::launch::async,
                             Runner<Work, Arguments...>{std::move(promise), slot_, std::move(work),
                                                        std::tuple<Arguments...>(std::move(arguments)...)});
    }
    BackgroundResult(BackgroundResult&&) noexcept = default;
    BackgroundResult& operator=(BackgroundResult&&) noexcept = default;
    BackgroundResult(const BackgroundResult&) = delete;
    BackgroundResult& operator=(const BackgroundResult&) = delete;
    ~BackgroundResult() = default;

    [[nodiscard]] bool valid() const noexcept {
        return result_.valid();
    }
    [[nodiscard]] bool ready() const {
        return result_.valid() && result_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    void wait() const {
        if (result_.valid())
            result_.wait();
    }
    // Takes the result (valid() is false after); rethrows the work's exception.
    [[nodiscard]] Result get() {
        return result_.get();
    }
    // Calls `wake` once the result is set: now (posted) if it already is, else from the
    // work's thread when it is. Replaces an earlier wake. Nothing for an empty result.
    void wake_when_ready(PacedFrames::Wake wake) {
        if (slot_)
            (*slot_).wake_when_done(std::move(wake));
    }

private:
    template <typename Work, typename... Arguments>
    struct Runner {
        std::promise<Result> promise;
        std::shared_ptr<CompletionWake> slot;
        Work work;
        std::tuple<Arguments...> arguments;
        void operator()() {
            try {
                if constexpr (std::is_void_v<Result>) {
                    std::apply(work, std::move(arguments));
                    promise.set_value();
                } else {
                    promise.set_value(std::apply(work, std::move(arguments)));
                }
            } catch (...) {
                promise.set_exception(std::current_exception());
            }
            (*slot).complete();
        }
    };

    std::shared_ptr<CompletionWake> slot_;
    // result_ before worker_: the worker is joined (destroyed first) before the result goes.
    std::future<Result> result_;
    std::future<void> worker_;
};

}  // namespace games
