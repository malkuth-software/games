#include "help_route.hpp"
#include "specimencabinet_view.hpp"

#include "cards/table_art.hpp"
#include "platform/audio.hpp"
#include "platform/text.hpp"
#include "save.hpp"

#include "gui_forms/surface_material.hpp"
#include "gui_forms/threading.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace sc {
namespace {

constexpr double turn_time = .36;   // the drum turns before a stone spills
constexpr double fall_time = .3;    // and the stone falls to the pile
constexpr double turn_speed = 4.5;  // radians a second while it turns

std::uint64_t seed_from_clock() {
    const std::chrono::system_clock::duration since = std::chrono::system_clock::now().time_since_epoch();
    const std::uint64_t ticks =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(since).count());
    return ticks ^ 0x5bec1e5ULL;
}

// The heavy jobs (the stones' pictures, the table's bands) on every core: the card
// tables' crew (shared/cards/table_art.hpp).
void crew_run(void*, int count, void (*job)(void*, int) noexcept, void* context) {
    games::run_on_every_core(count, job, context);
}

int size_index(int n) {
    for (std::size_t k = 0; k < sizes.size(); ++k)
        if (sizes[k] == n)
            return static_cast<int>(k);
    return 1;
}

}  // namespace

SpecimenCabinetView::SpecimenCabinetView(gf::StableId id, Options options) : gf::Control(std::move(id)), options_(options) {
    drag_.callbacks.plan = gf::Delegate<gf::DragPlan&>::bind<SpecimenCabinetView, &SpecimenCabinetView::plan_drag>(*this);
    drag_.callbacks.preview =
        gf::Delegate<const gf::DragTrackerFrame&>::bind<SpecimenCabinetView, &SpecimenCabinetView::preview_drag>(*this);
    drag_.callbacks.finished =
        gf::Delegate<const gf::DragTrackerFrame&>::bind<SpecimenCabinetView, &SpecimenCabinetView::finish_drag>(*this);
    front_ = !options_.hosted;
    focusable = true;
    // Every release over the view is a click: a quick second press is another click, not a
    // double click. (The opaque style went in GUI.Forms 0.6, audit A17.)
    set_style(gf::ControlStyles::standard_double_click, false);
    gf::SurfaceMaterial plain;
    plain.fills = {gf::MaterialFillLayer::solid(gf::Color::rgba(36, 23, 14))};
    set_authored_surface_material(plain);
    accessible_name = "Specimen Cabinet. Set every stone in the cabinet so that no row and no column holds two stones of one "
        "shape or of one material.";
    scene_.set_runner(Runner{crew_run, nullptr});
    if (!restore()) {
        session_ = Session{};
        new_game(session_, seed_from_clock(), 5);
        session_.playing = false;
    }
    choosing_ = size_index(session_.next_n);
    if (!session_.playing)
        panel_ = Panel::choose;
    else if (session_.won)
        panel_ = Panel::won;
}

SpecimenCabinetView::~SpecimenCabinetView() {
    stop_studio();
}

void SpecimenCabinetView::run_studio(const gf::CancellationFlag&, void* context) {
    SpecimenCabinetView& view = *static_cast<SpecimenCabinetView*>(context);
    view.scene_.run_batch();
    view.studio_done_.store(true);
}

void SpecimenCabinetView::stop_studio() noexcept {
    if (studio_) {
        (*studio_).join();
        studio_.reset();
        scene_.end_batch();
    }
}

// Collects what the frame lacks and sets it making on the workshop's worker while play
// goes on.
void SpecimenCabinetView::keep_studio_busy() {
    if (studio_ && studio_done_.load()) {
        (*studio_).join();
        studio_.reset();
        scene_.end_batch();
        render_dirty_ = true;
    }
    if (!laid_out_)
        return;
    scene_.want(frame());
    if (studio_ || !scene_.begin_batch())
        return;
    studio_done_.store(false);
    try {
        studio_ = std::make_unique<gf::Worker>(run_studio, this);
    } catch (...) {
        scene_.run_batch();
        scene_.end_batch();
        render_dirty_ = true;
    }
}

void SpecimenCabinetView::on_attached_to_window() {
    gf::Window& window = *attached_window();
    timer_ = std::make_unique<games::PacedFrames>(*this);
    subscriptions_.push_back(
        (*timer_).tick().subscribe(*this, gf::Delegate<>::bind<SpecimenCabinetView, &SpecimenCabinetView::tick>(*this)));
    subscriptions_.push_back(window.active_changed().subscribe(
        *this, gf::Delegate<bool>::bind<SpecimenCabinetView, &SpecimenCabinetView::window_activation>(*this)));
    request_frame();
}

void SpecimenCabinetView::on_detaching_from_window(gf::SurfaceRoot& window) noexcept {
    drag_.owner_detaching(window);
    try {
        persist();
    } catch (...) {
    }
    if (timer_)
        (*timer_).stop();
    timer_.reset();
    subscriptions_.clear();
    stop_studio();
    surface_.detach();
    surface_attached_ = false;
    audio_stop();
}

void SpecimenCabinetView::window_activation(bool active) {
    if (!active)
        cancel_press();
}

void SpecimenCabinetView::activate() {
    gf::Window* window = attached_window();
    if (window != nullptr)
        static_cast<void>((*window).request_focus(shared_from_this()));
    request_frame();
}

void SpecimenCabinetView::set_cabinet(bool foreground, bool music, bool sound, bool reduced) {
    front_ = foreground;
    music_ = music;
    sound_ = sound;
    reduced_ = reduced;
    audio_cabinet(foreground, music, sound);
    if (!foreground) {
        cancel_press();
        if (timer_)
            (*timer_).stop();
        persist();
        return;
    }
    sync_music();
    request_frame();
}

void SpecimenCabinetView::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    gf::Window* window = attached_window();
    scale_ = window != nullptr ? (*window).scale() : 1.0;
    width_ = bounds.width;
    height_ = bounds.height;
    const Layout next = compute_layout(bounds.width, bounds.height, session_.puzzle.n);
    const int width = std::max(1, static_cast<int>(std::lround(bounds.width * scale_)));
    const int height = std::max(1, static_cast<int>(std::lround(bounds.height * scale_)));
    const bool changed = !laid_out_ || width != device_width_ || height != device_height_ || next.cell != layout_.cell ||
                         next.cabinet.x != layout_.cabinet.x || next.cabinet.y != layout_.cabinet.y;
    layout_ = next;
    device_width_ = width;
    device_height_ = height;
    if (changed) {
        laid_out_ = false;
        static_cast<void>(surface_.configure(device_width_, device_height_));
    }
    request_frame();
}

void SpecimenCabinetView::on_paint(gf::Painter& painter, gf::Rect) {
    const gf::Rect bounds = client_rectangle();
    if (surface_.live() && surface_attached_)
        painter.draw_live_surface(surface_.live(), bounds);
    else
        painter.fill_rect(bounds, gf::Color::rgba(36, 23, 14));
}

void SpecimenCabinetView::request_frame() {
    render_dirty_ = true;
    if (!timer_ || !visible.read() || !front_)
        return;
    if (!(*timer_).enabled())
        last_tick_ = std::chrono::steady_clock::now();
    (*timer_).set_interval(std::chrono::milliseconds(16));
    (*timer_).start();
}

bool SpecimenCabinetView::clock_running() const {
    return session_.playing && !session_.won && panel_ == Panel::none && !help_ && front_ && visible.read();
}

bool SpecimenCabinetView::dropping() const {
    return !waiting_.empty();
}

// The tumbler turns, a stone spills over the lip and falls onto the pile; then the next.
void SpecimenCabinetView::step_drops(double seconds) {
    if (waiting_.empty())
        return;
    if (drop_wait_ >= 0) {
        // A new cabinet's stones are shaped and drawn in the background: the drops wait
        // for them (a few seconds at most), or the stones would fall unseen.
        drop_wait_ += seconds;
        if (scene_.pictures_ready(session_) || drop_wait_ > 4)
            drop_wait_ = -1;
        else
            return;
    }
    if (drop_time_ == 0)
        play("sc_tumble", .3F, 1.15F);
    drop_time_ += seconds;
    turn_ += seconds * turn_speed * (drop_time_ < turn_time ? 1.0 : .4);
    if (drop_time_ >= turn_time + fall_time) {
        const int stone = waiting_.front();
        waiting_.erase(waiting_.begin());
        drop_time_ = 0;
        play("sc_land", .4F, static_cast<float>(.9 + .05 * (stone % 5)));
    }
    render_dirty_ = true;
}

void SpecimenCabinetView::tick() {
    // The surface whose pacer schedules the next frame.
    (*timer_).set_surface(surface_.live());
    if (!visible.read() || !front_) {
        if (timer_)
            (*timer_).stop();
        return;
    }
    const std::chrono::steady_clock::time_point now = (*timer_).display_time();
    const double elapsed = std::chrono::duration<double>(now - last_tick_).count();
    const double seconds = std::clamp(elapsed, 0.0, .1);
    last_tick_ = now;
    if (clock_running()) {
        session_.seconds += std::max(0.0, std::min(elapsed, 1.5));
        if (static_cast<int>(session_.seconds) != shown_second_)
            render_dirty_ = true;
    }
    step_drops(seconds);
    keep_studio_busy();
    audio_tick(seconds);
    if (render_dirty_)
        publish();
    if (render_dirty_ || dropping() || !timer_)
        return;
    if (studio_) {
        // The workshop is still making pictures: look in again shortly.
        (*timer_).set_interval(std::chrono::milliseconds(30));
        return;
    }
    if (audio_needs_tick()) {
        (*timer_).set_interval(std::chrono::milliseconds(50));
    } else if (clock_running()) {
        // Wake for the clock's next second.
        const double into = session_.seconds - std::floor(session_.seconds);
        (*timer_).set_interval(std::chrono::milliseconds(static_cast<int>((1 - into) * 1000) + 5));
    } else {
        (*timer_).stop();
    }
}

Frame SpecimenCabinetView::frame() const {
    Frame f;
    f.session = &session_;
    f.stones = session_.playing;
    f.waiting = &waiting_;
    if (!waiting_.empty() && drop_wait_ < 0 && drop_time_ >= turn_time) {
        f.falling = waiting_.front();
        f.fall = (drop_time_ - turn_time) / fall_time;
    }
    f.turn = turn_;
    f.cursor = keyboard_ && panel_ == Panel::none ? cursor_ : -1;
    if (held_ >= 0) {
        f.held = held_;
        f.held_x = held_x_;
        f.held_y = held_y_;
        f.target = target_;
        if (target_ >= 0) {
            const int there = stone_in(session_, target_);
            f.target_ok = there < 0 || !session_.puzzle.clue[static_cast<std::size_t>(target_)];
        }
    }
    f.clashes = session_.playing && !session_.won && cabinet_full(session_);
    f.panel = panel_;
    f.choosing = choosing_;
    f.can_cancel = session_.playing && !session_.won;
    f.new_best = new_best_;
    f.pressed = pressed_button_;
    f.help = help_;
    return f;
}

void SpecimenCabinetView::publish() {
    render_dirty_ = false;
    if (!surface_.configure(device_width_, device_height_)) {
        render_dirty_ = true;
        return;
    }
    gf::Window* window = attached_window();
    if (!surface_attached_ && window != nullptr) {
        static_cast<void>(surface_.attach(*window, shared_from_this()));
        surface_attached_ = true;
        invalidate(gf::Dirty::paint);
    }
    if (!felt_given_) {
        // The card tables' felt, made once for the suite.
        felt_given_ = true;
        scene_.set_felt(games::felt_tile(), games::felt_tile_side);
    }
    if (!laid_out_) {
        scene_.resize(layout_, scale_, surface_.order());
        laid_out_ = true;
        keep_studio_busy();
    }
    const std::optional<render::Surface::Frame> drawn = surface_.begin(render::Rect{0, 0, device_width_, device_height_});
    if (!drawn) {
        render_dirty_ = true;
        return;
    }
    scene_.draw((*drawn).target, frame());
    text_cache_trim();
    shown_second_ = static_cast<int>(session_.seconds);
    surface_.publish();
    if (!surface_.direct())
        invalidate(gf::Dirty::paint);
}

void SpecimenCabinetView::play(const std::string& name, float gain, float rate) {
    audio_sfx(name, gain, rate, sound_ && front_ && visible.read());
}

void SpecimenCabinetView::sync_music() {
    audio_music("sc_music", music_ && front_);
}

// ---------------------------------------------------------------- the stone in hand

void SpecimenCabinetView::take(int stone, double x, double y) {
    if (stone < 0 || !movable(session_, stone) || session_.won || !session_.playing)
        return;
    held_ = stone;
    double sx = 0;
    double sy = 0;
    stone_point(layout_, session_, stone, sx, sy);
    grip_x_ = x - sx;
    grip_y_ = y - sy;
    held_x_ = sx;
    held_y_ = sy;
    target_ = pick_cell(layout_, held_x_, held_y_);
    play("sc_lift", .35F, static_cast<float>(.95 + .02 * (stone % 6)));
    keep_studio_busy();
    request_frame();
}

// Where a stone in hand goes when it is let go at the point (x, y): a socket, the felt, or
// back where it came from.
void SpecimenCabinetView::let_go(double x, double y) {
    if (held_ < 0)
        return;
    const double cx = x - grip_x_;
    const double cy = y - grip_y_;
    const int cell = pick_cell(layout_, cx, cy);
    if (cell >= 0)
        set_held_in(cell);
    else if (inside(layout_.felt, cx, cy))
        lay_held_on_felt(cx, cy);
    else
        put_back();
}

void SpecimenCabinetView::put_back() {
    if (held_ < 0)
        return;
    held_ = -1;
    carrying_ = false;
    target_ = -1;
    play("sc_set", .2F, .9F);
    request_frame();
}

void SpecimenCabinetView::set_held_in(int cell) {
    const int stone = held_;
    if (stone < 0)
        return;
    const Outcome outcome = set_in_cabinet(session_, stone, cell);
    if (!outcome.accepted) {
        // A pinned stone's socket, or the socket it came from: it goes back.
        if (stone_in(session_, cell) != stone)
            play("sc_deny", .4F, 1);
        put_back();
        return;
    }
    held_ = -1;
    carrying_ = false;
    target_ = -1;
    play("sc_set", .45F, static_cast<float>(.92 + .16 * (cell % layout_.n) / layout_.n));
    show_outcome(outcome);
}

void SpecimenCabinetView::lay_held_on_felt(double x, double y) {
    const int stone = held_;
    if (stone < 0)
        return;
    double fx = 0;
    double fy = 0;
    felt_fraction(layout_, x, y, fx, fy);
    const Outcome outcome = set_on_felt(session_, stone, fx, fy);
    held_ = -1;
    carrying_ = false;
    target_ = -1;
    play("sc_set", .3F, 1.05F);
    show_outcome(outcome);
}

void SpecimenCabinetView::show_outcome(const Outcome& outcome) {
    if (reduced_) {
        if (!outcome.dropped.empty())
            play("sc_land", .35F, 1);
    } else {
        waiting_.insert(waiting_.end(), outcome.dropped.begin(), outcome.dropped.end());
    }
    if (outcome.won) {
        new_best_ = outcome.new_best;
        panel_ = Panel::won;
        play("sc_win", .7F, 1);
    }
    persist();
    request_frame();
}

void SpecimenCabinetView::take_from_pile() {
    // The next stone on the pile after the one in hand, round and round.
    std::vector<int> choices;
    for (int stone : session_.pile)
        if (std::find(waiting_.begin(), waiting_.end(), stone) == waiting_.end())
            choices.push_back(stone);
    if (choices.empty())
        return;
    std::size_t next = 0;
    if (held_ >= 0) {
        std::vector<int>::iterator found = std::find(choices.begin(), choices.end(), held_);
        if (found != choices.end())
            next = (static_cast<std::size_t>(found - choices.begin()) + 1) % choices.size();
    }
    held_ = -1;
    take(choices[next], 0, 0);
    grip_x_ = 0;
    grip_y_ = 0;
    carrying_ = true;
    aim_at_cursor();
}

// A stone carried by the keys lies over the cursor's socket.
void SpecimenCabinetView::aim_at_cursor() {
    if (cursor_ < 0)
        cursor_ = (layout_.n / 2) * layout_.n + layout_.n / 2;
    if (held_ < 0)
        return;
    const Box b = cell_box(layout_, cursor_);
    held_x_ = b.x + b.w * .5;
    held_y_ = b.y + b.h * .5;
    target_ = cursor_;
    render_dirty_ = true;
}

void SpecimenCabinetView::move_cursor(int rows, int columns) {
    keyboard_ = true;
    const int n = layout_.n;
    if (cursor_ < 0 || cursor_ >= n * n) {
        cursor_ = (n / 2) * n + n / 2;
    } else {
        const int row = std::clamp(cursor_ / n + rows, 0, n - 1);
        const int column = std::clamp(cursor_ % n + columns, 0, n - 1);
        cursor_ = row * n + column;
    }
    aim_at_cursor();
    request_frame();
}

void SpecimenCabinetView::open_chooser() {
    put_back();
    cancel_press();
    choosing_ = size_index(session_.next_n);
    panel_ = Panel::choose;
    play("sc_button", .3F, 1);
    request_frame();
}

void SpecimenCabinetView::set_help(bool open) {
    // Inside PlaySuite the shell's help document opens instead.
    if (open && games::route_help(*this))
        return;
    help_ = open;
    request_frame();
}

void SpecimenCabinetView::begin_game(int n) {
    new_game(session_, seed_from_clock(), n);
    panel_ = Panel::none;
    new_best_ = false;
    held_ = -1;
    carrying_ = false;
    target_ = -1;
    cursor_ = -1;
    // The tumbler fills the pile, a stone at a time, once the stones are drawn.
    waiting_ = reduced_ ? std::vector<int>{} : session_.pile;
    drop_time_ = 0;
    drop_wait_ = reduced_ ? -1.0 : 0.0;
    play("sc_button", .35F, 1.1F);
    persist();
    layout_ = compute_layout(width_, height_, session_.puzzle.n);
    laid_out_ = false;
    request_frame();
}

// ---------------------------------------------------------------- the panels

int SpecimenCabinetView::panel_button(double x, double y) const {
    if (panel_ == Panel::choose) {
        for (std::size_t k = 0; k < layout_.choose.size(); ++k)
            if (inside(layout_.choose[k], x, y))
                return static_cast<int>(k);
        if (session_.playing && !session_.won && inside(layout_.cancel, x, y))
            return 3;
    } else if (panel_ == Panel::won) {
        if (inside(layout_.again, x, y))
            return 4;
    }
    return -1;
}

void SpecimenCabinetView::press_panel_button(int button) {
    if (panel_ == Panel::choose) {
        if (button >= 0 && button < static_cast<int>(sizes.size())) {
            choosing_ = button;
            begin_game(sizes[static_cast<std::size_t>(button)]);
        } else if (button == 3) {
            panel_ = Panel::none;
            play("sc_button", .25F, .9F);
        }
    } else if (panel_ == Panel::won && button == 4) {
        open_chooser();
    }
    request_frame();
}

void SpecimenCabinetView::cancel_press() {
    // A running drag session ends at once; finish_drag puts its stone back.
    if (drag_.running())
        drag_.cancel(gf::DragEnd::model_changed);
    if (pressing_ || dragging_ || pressed_button_ >= 0)
        set_pointer_capture(false);
    if (dragging_ || pressing_) {
        // A stone dragged when the window loses the pointer goes back.
        held_ = -1;
        carrying_ = false;
        target_ = -1;
    }
    pressing_ = false;
    dragging_ = false;
    pressed_button_ = -1;
}

// ---------------------------------------------------------------- input

// The pointer, in GUI.Forms' raisers. Under a panel, its buttons fire on the
// derived click after a press on the same button. Under help, a press closes
// it. On the board a primary press lifts a movable stone and arms GUI.Forms'
// DragTracker; past 0.12 of a stone the moves drag it and the release lets it go there (and
// suppresses the click); a press that did not drag is a click, and the stone
// is carried until the next press sets it down. A secondary press puts the
// stone in hand back. A capture lost mid-press, or a release whose click was
// dropped (a modal, the pointer off the view), puts the stone back.
void SpecimenCabinetView::on_mouse_move(gf::MouseEventArgs& event) {
    const double x = event.location.x;
    const double y = event.location.y;
    if (panel_ != Panel::none) {
        const int button = panel_button(x, y);
        const gf::CursorKind pointer_shape = button >= 0 ? gf::CursorKind::hand : gf::CursorKind::arrow;
        cursor = stxlib::Optional<gf::CursorKind>::of(pointer_shape);
    } else if (!help_) {
        // The tracker starts the drag past its threshold and moves the stone (preview_drag).
        if (drag_.running()) {
            const gf::PointerEvent moved = gf::pointer_event_of(event);
            if (drag_.pointer(moved))
                event.handled = true;
        }
        if (dragging_) {
            cursor = stxlib::Optional<gf::CursorKind>::of(gf::CursorKind::hand);
        } else if (held_ >= 0 && carrying_) {
            held_x_ = x - grip_x_;
            held_y_ = y - grip_y_;
            target_ = pick_cell(layout_, held_x_, held_y_);
            keyboard_ = false;
            render_dirty_ = true;
            cursor = stxlib::Optional<gf::CursorKind>::of(gf::CursorKind::hand);
        } else {
            const int under = stone_under(layout_, session_, x, y, waiting_);
            const gf::CursorKind pointer_shape = under >= 0 ? gf::CursorKind::hand : gf::CursorKind::arrow;
            cursor = stxlib::Optional<gf::CursorKind>::of(pointer_shape);
        }
        if (render_dirty_)
            request_frame();
    }
    gf::Control::on_mouse_move(event);
}

void SpecimenCabinetView::on_mouse_down(gf::MouseEventArgs& event) {
    const double x = event.location.x;
    const double y = event.location.y;
    if (panel_ != Panel::none) {
        if (event.button == gf::PointerButton::primary) {
            activate();
            pressed_button_ = panel_button(x, y);
            if (pressed_button_ >= 0)
                set_pointer_capture(true);
            request_frame();
            event.handled = true;
        }
    } else if (help_) {
        set_help(false);
        event.handled = true;
    } else {
        activate();
        event.handled = true;
        if (session_.playing && !session_.won) {
            if (event.button == gf::PointerButton::secondary) {
                put_back();
            } else if (event.button == gf::PointerButton::primary) {
                keyboard_ = false;
                if (held_ >= 0 && carrying_) {
                    // The second click of a carry sets the stone down here.
                    let_go(x, y);
                } else {
                    const int stone = stone_under(layout_, session_, x, y, waiting_);
                    if (stone >= 0) {
                        take(stone, x, y);
                        pressing_ = true;
                        dragging_ = false;
                        press_x_ = x;
                        press_y_ = y;
                        // The tracker takes the capture; the stone, as taken, is the source.
                        gf::DragStart start{};
                        start.key = static_cast<std::uint64_t>(stone);
                        const double half = layout_.stone * .5;
                        const gf::Point corner = point_to_window(gf::Point{held_x_ - half, held_y_ - half});
                        start.source.set(gf::Rect{corner.x, corner.y, layout_.stone, layout_.stone});
                        start.threshold = layout_.stone * .12;
                        const gf::PointerEvent press = gf::pointer_event_of(event);
                        const gf::DragStartResult armed = drag_.press(press, start);
                        if (armed != gf::DragStartResult::armed && armed != gf::DragStartResult::started)
                            set_pointer_capture(true);
                    }
                }
            }
        }
    }
    if (is_alive()) gf::Control::on_mouse_down(event);
}

void SpecimenCabinetView::on_mouse_up(gf::MouseEventArgs& event) {
    if (event.button == gf::PointerButton::primary) {
        if (panel_ != Panel::none) {
            released_button_ = pressed_button_;
            cancel_press();
            request_frame();
            event.handled = true;
        } else if (!help_) {
            event.handled = true;
            if (pressing_) {
                const bool dragged = dragging_;
                // Cleared before the tracker ends its session, so the capture it frees
                // does not read as a press lost (on_mouse_capture_changed).
                pressing_ = false;
                dragging_ = false;
                bool taken = false;
                if (drag_.running()) {
                    // Dragging, the tracker ends the session and finish_drag lets the stone
                    // go; only armed, it returns false and the release is the press's click.
                    const gf::PointerEvent released = gf::pointer_event_of(event);
                    taken = drag_.pointer(released);
                } else {
                    set_pointer_capture(false);
                }
                if (dragged || taken) {
                    // a drop is not a click
                    event.suppress_click = true;
                } else if (held_ >= 0) {
                    carry_pending_ = true;
                }
            }
        }
    }
    gf::Control::on_mouse_up(event);
}

// Past the threshold: a free placement with no targets (the cabinet's sockets and felt are
// picked by let_go from the release point). Refused when the stone is no longer in hand.
void SpecimenCabinetView::plan_drag(gf::DragPlan& plan) {
    if (held_ < 0 || !session_.playing || session_.won) {
        plan.refused = true;
        return;
    }
    plan.kind = gf::DragKind::placement;
    plan.placement.grid_by_default = false;
    plan.placement.free_drop = true;
    plan.container = this;
    dragging_ = true;
}

// The stone follows the pointer, over the socket under it.
void SpecimenCabinetView::preview_drag(const gf::DragTrackerFrame& frame) {
    if (held_ < 0)
        return;
    const gf::Point local = point_from_window(frame.pointer);
    held_x_ = local.x - grip_x_;
    held_y_ = local.y - grip_y_;
    target_ = pick_cell(layout_, held_x_, held_y_);
    keyboard_ = false;
    render_dirty_ = true;
    request_frame();
}

// The session's one end: a committing release lets the stone go where it was released
// (a socket, the felt, or back); Escape, a lost capture or a cancel put it back.
void SpecimenCabinetView::finish_drag(const gf::DragTrackerFrame& frame) {
    const bool commits = gf::drag_end_commits(frame.end);
    pressing_ = false;
    dragging_ = false;
    if (held_ >= 0 && commits) {
        const gf::Point local = point_from_window(frame.pointer);
        let_go(local.x, local.y);
    } else if (held_ >= 0) {
        put_back();
    }
    render_dirty_ = true;
    request_frame();
}

void SpecimenCabinetView::on_mouse_click(gf::MouseEventArgs& event) {
    const double x = event.location.x;
    const double y = event.location.y;
    const int released = released_button_;
    const bool carry = carry_pending_;
    released_button_ = -1;
    carry_pending_ = false;
    if (event.button == gf::PointerButton::primary) {
        if (panel_ != Panel::none) {
            if (released >= 0 && released == panel_button(x, y))
                press_panel_button(released);
            request_frame();
        } else if (carry && held_ >= 0) {
            // A click: the stone is carried until the next.
            carrying_ = true;
            held_x_ = x - grip_x_;
            held_y_ = y - grip_y_;
            request_frame();
        }
    }
    if (is_alive()) gf::Control::on_mouse_click(event);
}

// The capture ends after the release's click, or before the release when it is
// lost. A press still down, or a lifted stone whose click never came, goes back.
void SpecimenCabinetView::on_mouse_capture_changed() {
    // A running drag session handles its own capture loss (finish_drag puts the stone back).
    if (drag_.running()) {
    } else if (pressing_ || dragging_) {
        cancel_press();
        request_frame();
    } else if (carry_pending_) {
        carry_pending_ = false;
        put_back();
    }
    gf::Control::on_mouse_capture_changed();
}

// The keys: the view's own handling runs after the base raised the event, on
// a key its subscribers left unhandled; keys bubbling from a focused child
// take the same handling.
void SpecimenCabinetView::on_key_down(gf::KeyEventArgs& event) {
    gf::Control::on_key_down(event);
    key_down(event);
}

void SpecimenCabinetView::on_key_bubble(gf::KeyEvent& event) {
    if (event.action != gf::KeyAction::down) return;
    gf::KeyEventArgs arguments = gf::key_event_arguments(event);
    key_down(arguments);
    event.handled = arguments.handled;
}

void SpecimenCabinetView::key_down(gf::KeyEventArgs& event) {
    if (event.handled)
        return;
    using Key = gf::PhysicalKey;
    const std::uint32_t key = event.physical_key;
    const bool enter = key == Key::enter;
    event.handled = true;
    if (help_) {
        if (key == Key::escape || key == Key::f1 || key == Key::h || enter || key == Key::space)
            set_help(false);
        return;
    }
    if (key == Key::f1 || key == Key::h) {
        set_help(true);
        return;
    }
    if (panel_ == Panel::choose) {
        if (key == Key::left || key == Key::up) {
            choosing_ = std::max(0, choosing_ - 1);
            play("sc_turn", .3F, .9F);
            request_frame();
        } else if (key == Key::right || key == Key::down) {
            choosing_ = std::min(static_cast<int>(sizes.size()) - 1, choosing_ + 1);
            play("sc_turn", .3F, 1.1F);
            request_frame();
        } else if ((enter || key == Key::space) && !event.repeat) {
            press_panel_button(choosing_);
        } else if (key == Key::escape && session_.playing && !session_.won) {
            press_panel_button(3);
        } else {
            event.handled = false;
        }
        return;
    }
    if (panel_ == Panel::won) {
        if ((enter || key == Key::space || key == Key::n) && !event.repeat)
            press_panel_button(4);
        else
            event.handled = false;
        return;
    }
    if (key == Key::up) {
        move_cursor(-1, 0);
    } else if (key == Key::down) {
        move_cursor(1, 0);
    } else if (key == Key::left) {
        move_cursor(0, -1);
    } else if (key == Key::right) {
        move_cursor(0, 1);
    } else if (event.repeat) {
        event.handled = true;
    } else if (key == Key::space) {
        keyboard_ = true;
        take_from_pile();
    } else if (enter) {
        keyboard_ = true;
        if (cursor_ < 0) {
            move_cursor(0, 0);
        } else if (held_ >= 0) {
            set_held_in(cursor_);
        } else {
            const int stone = stone_in(session_, cursor_);
            if (stone >= 0 && movable(session_, stone)) {
                take(stone, 0, 0);
                grip_x_ = 0;
                grip_y_ = 0;
                carrying_ = true;
                aim_at_cursor();
            } else if (stone >= 0) {
                play("sc_deny", .3F, 1);
            }
        }
    } else if (key == Key::escape) {
        if (held_ >= 0)
            put_back();
        else
            event.handled = false;
    } else if (key == Key::n) {
        open_chooser();
    } else {
        event.handled = false;
    }
}


// ---------------------------------------------------------------- the capsule

std::vector<games::GameCommand> SpecimenCabinetView::commands() const {
    std::vector<games::GameCommand> list;
    list.push_back({"new", "New cabinet", true, panel_ == Panel::choose, true});
    list.push_back({"help", "Help", true, help_, false});
    return list;
}

void SpecimenCabinetView::run_command(std::string_view id) {
    if (id == "new") {
        if (panel_ == Panel::choose && session_.playing && !session_.won)
            press_panel_button(3);
        else
            open_chooser();
    } else if (id == "help") {
        set_help(!help_);
    }
}

std::vector<games::GameSetting> SpecimenCabinetView::settings() const {
    return {};
}

void SpecimenCabinetView::change_setting(std::string_view, double) {}

bool SpecimenCabinetView::scripted_action(std::string_view action) {
    if (!options_.dev)
        return false;
    const std::string text(action);
    if (text == "take") {
        take_from_pile();
    } else if (text.rfind("set ", 0) == 0) {
        const int cell = std::atoi(text.c_str() + 4);
        if (cell < 0 || cell >= session_.puzzle.n * session_.puzzle.n)
            return false;
        if (held_ < 0)
            take_from_pile();
        set_held_in(cell);
    } else if (text.rfind("felt ", 0) == 0) {
        char* end = nullptr;
        const double fx = std::strtod(text.c_str() + 5, &end);
        const double fy = std::strtod(end, nullptr);
        if (held_ < 0)
            take_from_pile();
        double x = 0;
        double y = 0;
        felt_point(layout_, fx, fy, x, y);
        lay_held_on_felt(x, y);
    } else if (text.rfind("solve", 0) == 0) {
        // Sets stones where the answer has them, any stone out of place, as the tumbler
        // gives them up.
        int count = text.size() > 6 ? std::atoi(text.c_str() + 6) : 0;
        if (count <= 0)
            count = most_stones;
        waiting_.clear();
        held_ = -1;
        carrying_ = false;
        target_ = -1;
        const int cells = session_.puzzle.n * session_.puzzle.n;
        for (int step = 0; step < cells * 4 && count > 0 && !session_.won; ++step) {
            int cell = 0;
            while (cell < cells && !(stone_in(session_, cell) != solution_stone(session_.puzzle, cell) &&
                                     movable(session_, solution_stone(session_.puzzle, cell))))
                ++cell;
            if (cell == cells)
                break;
            const Outcome outcome = set_in_cabinet(session_, solution_stone(session_.puzzle, cell), cell);
            if (outcome.won)
                new_best_ = outcome.new_best;
            --count;
        }
        if (session_.won)
            panel_ = Panel::won;
        persist();
    } else if (text.rfind("size ", 0) == 0) {
        const int n = std::atoi(text.c_str() + 5);
        if (std::find(sizes.begin(), sizes.end(), n) == sizes.end())
            return false;
        begin_game(n);
    } else {
        return false;
    }
    request_frame();
    return true;
}

// ---------------------------------------------------------------- the save

std::string_view SpecimenCabinetView::save_name() const {
    return options_.dev ? "specimen_cabinet-dev-v1.txt" : "specimen_cabinet-v1.txt";
}

void SpecimenCabinetView::persist() {
    static_cast<void>(write_save(save_name(), encode_session(session_)));
}

bool SpecimenCabinetView::restore() {
    std::string body;
    if (!read_save(save_name(), body))
        return false;
    return decode_session(body, session_);
}

}  // namespace sc
