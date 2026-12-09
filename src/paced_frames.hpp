#pragma once
// A game view's clock when the view draws into a live surface: its frames are scheduled
// by the surface's own pacer (gui_forms::LiveSurfacePacer), not by a timer. The pacer
// posts the next step to the window's UI thread once the window has shown the last frame,
// by whatever route it reached the screen (gui_forms::LiveSurfacePacer::connect_ready),
// so a moving scene draws one frame per frame shown and nothing more, and a view whose
// surface is not being shown (hidden, occluded) is simply not woken.
//
// The view's tick() handler is its step. A step that publishes a frame is followed by
// the next once that frame is shown: every route a frame takes to the screen reports it.
// A plan that answers pending is asked again at the time it names, the view's own
// schedule. A frame never reported (a hidden window) leaves the view resting until the
// next report or arm. A step that publishes nothing (the view is waiting
// for a board being dealt, an animation's next phase, a pause before leaving) asks for
// its own wake after interval(): that is for a view that animates on purpose slower
// than the display (its own cadence), never for waiting. A view waiting on work of its
// own (a board being dealt, a level or scene being made, text being prepared) rests
// with stop() and is armed when that work completes: the work calls wake() from its
// thread, which posts start() to the window's thread (games::BackgroundResult does it
// for a std::async job). stop() rests the clock; start() arms it again (input, a
// command, a resize, completed work).
//
// Drop-in for the part of gui_forms::Timer the views use: tick(), start(), start_at(),
// stop(), enabled(), interval() and set_interval(). The interval is the view's cadence,
// as a timer's was: frames at least that far apart in display time, on the refresh
// nearest to each due time (gui_forms::LiveSurfacePacer::set_frame_interval), and the
// wait for a step that drew nothing. A view that set 66 ms draws 15 frames a second on
// any display; frames still come only when the pacer allows them.
#include "gui_forms/control.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/timer.hpp"
#include "gui_forms/window.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <utility>

namespace games {
namespace gf = gui_forms;

class PacedFrames final {
public:
    // Made when the view is attached to its window (on_attached_to_window).
    explicit PacedFrames(gf::Control& owner) : core_(std::make_shared<Core>()) {
        gf::Window* const window = owner.attached_window();
        if (window == nullptr)
            return;
        (*core_).dispatcher = (*window).dispatcher();
        (*core_).work = std::make_unique<gf::Timer>(*window, std::chrono::milliseconds(16));
        (*core_).work_subscription = (*(*core_).work).tick().subscribe(gf::Event<>::Callback(WorkStep{core_}));
    }
    ~PacedFrames() {
        if ((*core_).work)
            (*(*core_).work).stop();
    }
    PacedFrames(const PacedFrames&) = delete;
    PacedFrames& operator=(const PacedFrames&) = delete;

    [[nodiscard]] gf::Event<>& tick() noexcept {
        return (*core_).tick;
    }

private:
    struct Core;

public:
    // The view's own work completed: arms the clock on the window's thread. Any thread
    // may call it, after the work's result is visible to the UI thread; calls after the
    // clock or its window are gone do nothing. An empty wake (from a clock not attached
    // to a window) does nothing.
    class Wake final {
    public:
        Wake() = default;
        void operator()() const noexcept {
            if (dispatcher_.state() != gf::WindowDispatcherState::accepting)
                return;
            try {
                static_cast<void>(dispatcher_.begin_invoke(StartStep{core_}));
            } catch (...) {
                // The window is closing: nothing is left to wake.
            }
        }

    private:
        friend class PacedFrames;
        Wake(std::weak_ptr<Core> core, gf::WindowDispatcher dispatcher)
            : core_(std::move(core)), dispatcher_(std::move(dispatcher)) {}
        std::weak_ptr<Core> core_;
        gf::WindowDispatcher dispatcher_;
    };
    [[nodiscard]] Wake wake() const {
        return Wake(core_, (*core_).dispatcher);
    }

    // The surface the view publishes into; call it whenever the view may have made or
    // replaced it (at the start of its step is enough). Frames are paced from then on.
    void set_surface(const std::shared_ptr<gf::LiveSurface>& surface) {
        Core& core = *core_;
        if (core.surface == surface)
            return;
        core.surface = surface;
        // Frames already in it were not drawn by this step.
        core.seen = published(core);
        core.pacer.reset();
        if (!surface)
            return;
        core.pacer = std::make_unique<gf::LiveSurfacePacer>(surface);
        (*core.pacer).set_frame_interval(core.wait);
        (*core.pacer).connect_ready(core.dispatcher, FrameStep{core_});
        if (!core.armed)
            (*core.pacer).idle();
    }

    // Arms the clock: the next step runs at the window's next turn, or once the frame
    // waiting for the window is shown.
    void start() {
        arm(core_);
    }
    // Arms the clock with its first step no sooner than `first`.
    void start_at(gf::FrameTime first) {
        Core& core = *core_;
        core.armed = true;
        core.awaiting = false;
        if (core.pacer)
            (*core.pacer).idle();
        if (!core.work) {
            post(core_);
            return;
        }
        const gf::FrameInterval left = first - gf::FrameClock::now();
        const long long milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(left).count();
        (*core.work).set_interval(std::chrono::milliseconds(milliseconds > 1 ? milliseconds : 1));
        (*core.work).start();
    }
    void stop() noexcept {
        Core& core = *core_;
        core.armed = false;
        core.awaiting = false;
        if (core.pacer)
            (*core.pacer).idle();
        if (core.work && (*core.work).enabled()) {
            try {
                (*core.work).stop();
            } catch (...) {
            }
        }
    }
    [[nodiscard]] bool enabled() const noexcept {
        return (*core_).armed;
    }
    // The view's cadence: the least time between its frames, and how long a step that
    // drew nothing waits before the next.
    [[nodiscard]] std::chrono::milliseconds interval() const noexcept {
        return (*core_).wait;
    }
    void set_interval(std::chrono::milliseconds wait) {
        Core& core = *core_;
        core.wait = wait;
        if (core.pacer)
            (*core.pacer).set_frame_interval(wait);
    }
    // The display time the current step's frame is shown at (the pacer's frame time).
    [[nodiscard]] gf::FrameTime display_time() const noexcept {
        return (*core_).display_time;
    }

private:
    struct Core {
        gf::Event<> tick;
        gf::WindowDispatcher dispatcher;
        std::shared_ptr<gf::LiveSurface> surface;
        std::unique_ptr<gf::LiveSurfacePacer> pacer;
        std::unique_ptr<gf::Timer> work;
        gf::SubscriptionToken work_subscription;
        std::chrono::milliseconds wait{16};
        gf::FrameTime display_time{};
        bool armed = false;
        bool posted = false;
        // The work timer is set to ask the pacer again at a pending plan's wake time,
        // not to run a step.
        bool awaiting = false;
        // The paced surface's published generation the clock has accounted for: at the
        // step's start, or when the surface was adopted.
        std::uint64_t seen = 0;
    };

private:
    static void arm(const std::shared_ptr<Core>& held) {
        Core& core = *held;
        const bool was_armed = core.armed;
        core.armed = true;
        core.awaiting = false;
        if (core.work && (*core.work).enabled())
            (*core.work).stop();
        if (core.pacer) {
            (*core.pacer).arm();
            return;
        }
        // No surface yet: the view's first step makes it.
        if (!was_armed || !core.posted)
            post(held);
    }
    // A wake's post, on the window's thread.
    struct StartStep {
        std::weak_ptr<Core> core;
        void operator()() const {
            const std::shared_ptr<Core> held = core.lock();
            if (held)
                arm(held);
        }
    };

    // The pacer's post: a frame is due when the pacer says so.
    struct FrameStep {
        std::weak_ptr<Core> core;
        void operator()() const {
            const std::shared_ptr<Core> held = core.lock();
            if (!held)
                return;
            (*held).posted = false;
            frame(held);
        }
    };
    // The work timer: the view's own wake after a step that drew nothing, or the time to
    // ask the pacer again.
    struct WorkStep {
        std::weak_ptr<Core> core;
        void operator()() const {
            const std::shared_ptr<Core> held = core.lock();
            if (!held)
                return;
            if ((*held).awaiting) {
                frame(held);
                return;
            }
            (*(*held).work).stop();
            if (!(*held).armed)
                return;
            const gf::FrameTime now = gf::FrameClock::now();
            run(held, (*held).pacer ? (*(*held).pacer).display_time(now) : now);
        }
    };

    // Asks the pacer whether a frame is due, and steps the view if so. Pending: asks
    // again at the time the plan names; idle (no wake time) waits for arm().
    static void frame(const std::shared_ptr<Core>& held) {
        Core& core = *held;
        if (core.awaiting) {
            core.awaiting = false;
            if ((*core.work).enabled())
                (*core.work).stop();
        }
        if (!core.armed)
            return;
        gf::FrameTime shown = gf::FrameClock::now();
        if (core.pacer) {
            const gf::LivePacingResult decision = (*core.pacer).plan(shown);
            if (decision.outcome != gf::LivePacingOutcome::frame &&
                decision.outcome != gf::LivePacingOutcome::deadline) {
                if (decision.wake_at != gf::FrameTime::max())
                    ask_again_at(core, decision.wake_at);
                return;
            }
            shown = decision.frame_time;
        }
        run(held, shown);
    }

    // Sets the work timer to ask the pacer again at `when`.
    static void ask_again_at(Core& core, gf::FrameTime when) {
        if (!core.work)
            return;
        const gf::FrameInterval left = when - gf::FrameClock::now();
        const long long milliseconds = std::chrono::ceil<std::chrono::milliseconds>(left).count();
        core.awaiting = true;
        (*core.work).set_interval(std::chrono::milliseconds(milliseconds > 1 ? milliseconds : 1));
        (*core.work).start();
    }

    static void post(const std::shared_ptr<Core>& core) {
        Core& state = *core;
        if (state.posted || state.dispatcher.state() != gf::WindowDispatcherState::accepting)
            return;
        state.posted = true;
        static_cast<void>(state.dispatcher.begin_invoke(FrameStep{core}));
    }

    [[nodiscard]] static std::uint64_t published(const Core& core) {
        if (!core.surface)
            return 0;
        return (*core.surface).snapshot().published_generation;
    }

    // One step of the view; `held` keeps the clock alive across the view's handler.
    static void run(const std::shared_ptr<Core>& held, gf::FrameTime shown) {
        Core& core = *held;
        core.display_time = shown;
        core.seen = published(core);
        core.tick.emit();
        if (!core.armed)
            return;
        // Drew: a frame was published into the paced surface during the step. Adopting a
        // surface (set_surface) is not drawing: a step that only adopted it waits on its
        // own wake, not on a report for a frame shown before its pacer existed.
        const bool drew = core.surface && published(core) != core.seen;
        if (drew) {
            // The pacer posts the next step once this frame is shown (armed again after
            // a wait); a view with no surface yet is stepped again at the next turn.
            if (!core.pacer)
                post(held);
            else if ((*core.pacer).is_idle())
                (*core.pacer).arm();
            return;
        }
        // Nothing drawn: the view waits on its own work, and wakes after its interval.
        if (core.pacer)
            (*core.pacer).idle();
        core.awaiting = false;
        if (!core.work)
            return;
        (*core.work).set_interval(core.wait);
        (*core.work).start();
    }

    std::shared_ptr<Core> core_;
};

}  // namespace games
