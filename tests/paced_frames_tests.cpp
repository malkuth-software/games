// A pacer-driven view (games::PacedFrames) that moves from a title into play on its own,
// with no input, keeps publishing frames: however its first frame is made (with the
// surface, or after the title), whatever it waits on along the way (text or other work
// that completes on another thread and wakes the clock, with the step's lease dropped
// unpublished meanwhile). A window that never reports its frames (hidden) leaves the
// view resting, and the next report resumes it.
//
// The class it hunts: a state change that starts motion, or work that completes, leaves
// the clock unarmed or waiting on a report that never comes, so the view stops with no
// step scheduled (Eggy in play: black under the toolbar, no Eggy code running).
#include "paced_frames.hpp"
#include "stable_ids.hpp"

#include "gui_forms/control.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace gf = gui_forms;

void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct ProbeOptions {
    // True: no title; the first step makes the surface and publishes into it (Eggy with
    // EGGY_SKIP_TITLE). False: a title frame, then play after `title_seconds`.
    bool start_in_play = false;
    double title_seconds = 0.15;
    // Play waits on work done on another thread, at its start and every few frames; the
    // work wakes the clock when it completes.
    bool waits_on_work = false;
};

// A game view in miniature: a title that rests on the view's own slow cadence, then play
// that draws a frame at every step the pacer allows.
class PlayProbe final : public gf::Control {
public:
    PlayProbe(gf::StableId id, ProbeOptions options) : gf::Control(std::move(id)), options_(options) {
        playing_ = options_.start_in_play;
    }
    ~PlayProbe() override {
        if (worker_.joinable())
            worker_.join();
    }

    void on_attached_to_window() override {
        clock_ = std::make_unique<games::PacedFrames>(*this);
        subscription_ = (*clock_).tick().subscribe(*this, gf::Delegate<>::bind<PlayProbe, &PlayProbe::step>(*this));
        (*clock_).set_interval(std::chrono::milliseconds(50));
        (*clock_).start();
        gf::Window* const window = attached_window();
        if (window != nullptr)
            active_subscription_ = (*window).active_changed().subscribe(
                *this, gf::Delegate<bool>::bind<PlayProbe, &PlayProbe::on_window_active>(*this));
    }
    void on_detaching_from_window(gf::SurfaceRoot&) noexcept override {
        if (clock_)
            (*clock_).stop();
        clock_.reset();
    }
    void arrange(gf::Rect bounds) override {
        arrange_self(bounds);
        width_ = std::max(1, static_cast<int>(std::lround(bounds.width)));
        height_ = std::max(1, static_cast<int>(std::lround(bounds.height)));
        if (surface_) {
            gf::LiveSurfaceDescription description;
            description.width = static_cast<std::uint32_t>(width_);
            description.height = static_cast<std::uint32_t>(height_);
            description.opaque = true;
            static_cast<void>((*surface_).reconfigure(description));
        }
    }
    void on_paint(gf::Painter& painter, gf::Rect) override {
        if (surface_)
            painter.draw_live_surface(surface_, client_rectangle());
    }

    [[nodiscard]] bool playing() const noexcept { return playing_; }
    [[nodiscard]] int play_frames() const noexcept { return play_frames_; }
    // The window activity edges the view was told of, in order.
    [[nodiscard]] const std::vector<bool>& activity() const noexcept { return activity_; }

private:
    void on_window_active(bool active) {
        activity_.push_back(active);
        (*clock_).start();
    }
    void step() {
        (*clock_).set_surface(surface_);
        const gf::FrameTime now = (*clock_).display_time();
        if (!started_) {
            started_ = true;
            title_since_ = now;
        }
        if (width_ <= 0)
            return;
        if (!playing_) {
            // The title: one frame, then rest on the view's own cadence until play.
            if (!title_drawn_ && publish(0x203040U))
                title_drawn_ = true;
            if (std::chrono::duration<double>(now - title_since_).count() >= options_.title_seconds) {
                playing_ = true;
                if (options_.waits_on_work)
                    begin_work();
            }
            return;
        }
        if (options_.waits_on_work && play_frames_ == 0 && !work_started_)
            begin_work();
        // Play: the step takes its lease first, as Eggy does, and drops it unpublished
        // while its work is not done.
        if (!surface_)
            make_surface();
        if (!surface_)
            return;
        gf::LiveSurfaceWriteLease lease = (*surface_).try_acquire_write();
        if (!lease)
            return;
        if (options_.waits_on_work && !work_done_.load(std::memory_order_acquire))
            return;
        fill(lease, 0x406020U + static_cast<std::uint32_t>(play_frames_ & 0xFF));
        if (!lease.publish())
            return;
        ++play_frames_;
        // New work every few frames (new text to prepare, say).
        if (options_.waits_on_work && play_frames_ % 7 == 0)
            begin_work();
    }

    void begin_work() {
        if (worker_.joinable())
            worker_.join();
        work_started_ = true;
        work_done_.store(false, std::memory_order_release);
        games::PacedFrames::Wake wake = (*clock_).wake();
        worker_ = std::thread(prepare_work, &work_done_, wake);
    }

    // The worker begin_work starts: it prepares for 20 ms, then marks its work done and
    // wakes the clock.
    static void prepare_work(std::atomic<bool>* done, const games::PacedFrames::Wake wake) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        (*done).store(true, std::memory_order_release);
        wake();
    }

    void make_surface() {
        gf::LiveSurfaceDescription description;
        description.width = static_cast<std::uint32_t>(width_);
        description.height = static_cast<std::uint32_t>(height_);
        description.opaque = true;
        surface_ = gf::LiveSurface::create(description);
        gf::Window* const window = attached_window();
        if (surface_ && window != nullptr)
            static_cast<void>((*window).queue_live_surface_presentation(shared_from_this(), surface_));
    }

    bool publish(std::uint32_t colour) {
        if (!surface_)
            make_surface();
        if (!surface_)
            return false;
        gf::LiveSurfaceWriteLease lease = (*surface_).try_acquire_write();
        if (!lease)
            return false;
        fill(lease, colour);
        const bool published = lease.publish();
        return published;
    }

    static void fill(gf::LiveSurfaceWriteLease& lease, std::uint32_t colour) {
        const std::span<std::byte> pixels = lease.pixels();
        const std::uint32_t pixel = 0xFF000000U | colour;
        for (std::uint32_t y = 0; y < lease.height(); ++y) {
            std::byte* const row = pixels.data() + static_cast<std::size_t>(y) * lease.row_bytes();
            for (std::uint32_t x = 0; x < lease.width(); ++x)
                std::memcpy(row + static_cast<std::size_t>(x) * 4, &pixel, 4);
        }
    }

    ProbeOptions options_;
    std::unique_ptr<games::PacedFrames> clock_;
    gf::SubscriptionToken subscription_;
    gf::SubscriptionToken active_subscription_;
    std::vector<bool> activity_;
    std::shared_ptr<gf::LiveSurface> surface_;
    std::thread worker_;
    std::atomic<bool> work_done_{false};
    gf::FrameTime title_since_{};
    int width_ = 0;
    int height_ = 0;
    int play_frames_ = 0;
    bool started_ = false;
    bool playing_ = false;
    bool title_drawn_ = false;
    bool work_started_ = false;
};

enum class Presenter {
    // Takes each surface's newest frame and reports it shown, as a host's present does.
    reports,
    // Never takes, presents or reports a frame: a window that is not showing the surface.
    // Its frames stay waiting for the window, and the first present after it reports them.
    silent,
};

// One turn of the window: posted work, timers, then the present.
void pump(gf::Window& window, Presenter presenter) {
    static_cast<void>(window.drain_posted_work());
    static_cast<void>(window.poll_frame_schedule(gf::FrameClock::now()));
    if (presenter == Presenter::silent)
        return;
    const std::vector<gf::LiveSurfacePresentation> presentations = window.take_live_surface_presentations();
    for (const gf::LiveSurfacePresentation& presentation : presentations) {
        if (!presentation.surface)
            continue;
        const gf::LiveSurfaceFrame frame = (*presentation.surface).acquire_for_presentation(&window);
        if (frame)
            window.report_live_surface_shown(*presentation.surface, frame.generation());
    }
}

void pump_for(gf::Window& window, Presenter presenter, std::chrono::milliseconds span) {
    const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + span;
    while (std::chrono::steady_clock::now() < until) {
        pump(window, presenter);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Pumps until the view has published `wanted` play frames or four seconds pass.
void pump_until_frames(gf::Window& window, const PlayProbe& view, Presenter presenter, int wanted) {
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < deadline && view.play_frames() < wanted) {
        pump(window, presenter);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

[[nodiscard]] std::shared_ptr<PlayProbe> make_probe(const std::string& name, ProbeOptions options) {
    return gf::make_control<PlayProbe>(games::stable_id("paced-frames." + name), options);
}

// Reported frames: the view enters play on its own and keeps publishing, with no input.
void enters_play_and_keeps_publishing(const std::string& name, ProbeOptions options) {
    const std::shared_ptr<PlayProbe> view = make_probe(name + "-reported", options);
    gf::Window window(view, {320, 200});
    window.set_active(true);
    window.perform_layout();
    constexpr int wanted = 20;
    pump_until_frames(window, *view, Presenter::reports, wanted);
    require((*view).playing(), name + ": the view entered play without input");
    require((*view).play_frames() >= wanted, name + ": play published " + std::to_string((*view).play_frames()) +
                                                 " frames in 4 s without input; wanted " + std::to_string(wanted));
}

// Unreported frames: the view enters play, publishes, then rests with nothing scheduled
// that publishes again (no timer stands in for a report); the next report resumes it.
void rests_unreported_and_resumes_on_report(const std::string& name, ProbeOptions options) {
    const std::shared_ptr<PlayProbe> view = make_probe(name + "-unreported", options);
    gf::Window window(view, {320, 200});
    window.set_active(true);
    window.perform_layout();
    pump_until_frames(window, *view, Presenter::silent, 1);
    require((*view).playing() && (*view).play_frames() >= 1, name + ": the view entered play and published");
    // Past any deadline frame a pending plan allows, then nothing more.
    pump_for(window, Presenter::silent, std::chrono::milliseconds(200));
    const int resting = (*view).play_frames();
    pump_for(window, Presenter::silent, std::chrono::milliseconds(300));
    require((*view).play_frames() == resting,
            name + ": with no report the view rests; it published " +
                std::to_string((*view).play_frames() - resting) + " frames unreported");
    const int wanted = resting + 20;
    pump_until_frames(window, *view, Presenter::reports, wanted);
    require((*view).play_frames() >= wanted, name + ": the next report resumes the view; it published " +
                                                 std::to_string((*view).play_frames() - resting) +
                                                 " frames in 4 s; wanted 20");
}

// Deactivated and covered, then reactivated and uncovered, with no input: the view is
// told of both activity edges, rests while the window cannot show its frames, and
// resumes at full rate once the window shows them again (the owner's alt-tab away and
// back without a click).
void resumes_after_reactivation_without_input() {
    const std::shared_ptr<PlayProbe> view =
        make_probe("reactivated", ProbeOptions{.start_in_play = true, .waits_on_work = false});
    gf::Window window(view, {320, 200});
    window.set_active(true);
    window.perform_layout();
    pump_until_frames(window, *view, Presenter::reports, 10);
    require((*view).play_frames() >= 10, "reactivation: the view plays before the switch");
    window.set_active(false);
    window.set_occluded(true, gf::FrameClock::now());
    pump_for(window, Presenter::reports, std::chrono::milliseconds(200));
    const int covered = (*view).play_frames();
    pump_for(window, Presenter::reports, std::chrono::milliseconds(300));
    require((*view).play_frames() == covered,
            "reactivation: a covered window's view rests; it published " +
                std::to_string((*view).play_frames() - covered) + " frames");
    window.set_occluded(false, gf::FrameClock::now());
    window.set_active(true);
    const int wanted = covered + 20;
    pump_until_frames(window, *view, Presenter::reports, wanted);
    require((*view).play_frames() >= wanted, "reactivation: uncovered without input, the view published " +
                                                 std::to_string((*view).play_frames() - covered) +
                                                 " frames in 4 s; wanted 20");
    const std::vector<bool> edges = (*view).activity();
    require(edges.size() >= 2 && !edges[edges.size() - 2] && edges.back(),
            "reactivation: the view was told the window went inactive and active again");
}

}  // namespace

int main() {
    try {
        struct Case {
            const char* name;
            ProbeOptions options;
        };
        const Case cases[] = {
            {"title-to-play", ProbeOptions{.start_in_play = false, .waits_on_work = false}},
            {"title-to-play-waiting-on-work", ProbeOptions{.start_in_play = false, .waits_on_work = true}},
            {"straight-into-play", ProbeOptions{.start_in_play = true, .waits_on_work = false}},
            {"straight-into-play-waiting-on-work", ProbeOptions{.start_in_play = true, .waits_on_work = true}},
        };
        for (const Case& item : cases) {
            enters_play_and_keeps_publishing(item.name, item.options);
            rests_unreported_and_resumes_on_report(item.name, item.options);
        }
        resumes_after_reactivation_without_input();
        std::cout << "paced frames: every view entered play without input, kept publishing on reports, "
                     "rested without them and resumed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "paced frames: " << error.what() << '\n';
        return 1;
    }
}
