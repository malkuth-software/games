#include "scene_view.hpp"

#include "help_route.hpp"
#include "portable_mask_cache.hpp"
#include "runtime_paths.hpp"

#include "gui_forms/surface_material.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <span>
#include <sstream>
#include "stable_ids.hpp"

namespace ambient {
namespace {

using Clock = std::chrono::steady_clock;

// Text masks for the help card, from the shared GUI.Forms text service.
struct TextMask {
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> a{};
};
games::PortableMaskCache<TextMask> text_masks{};
constexpr int font_body = 0;   // Libre Baskerville
constexpr int font_title = 4;  // Libre Baskerville Bold

double seconds_since(Clock::time_point start) {
    const double result = std::chrono::duration<double>(Clock::now() - start).count();
    return result;
}

gf::Color backdrop_color(std::uint32_t rgb) {
    const gf::Color result = gf::Color::rgba(static_cast<std::uint8_t>(rgb >> 16U), static_cast<std::uint8_t>(rgb >> 8U),
                                             static_cast<std::uint8_t>(rgb));
    return result;
}

// Lays an opaque ink, by a mask's coverage, over premultiplied BGRA pixels.
void cover_mask(const TextMask& mask, int left, int top, std::uint32_t rgb, std::vector<std::byte>& pixels, int width,
                int height) {
    const double ink[3] = {static_cast<double>(rgb & 255U), static_cast<double>((rgb >> 8U) & 255U),
                           static_cast<double>((rgb >> 16U) & 255U)};
    for (int y = 0; y < mask.h; ++y) {
        const int py = top + y;
        if (py < 0 || py >= height)
            continue;
        for (int x = 0; x < mask.w; ++x) {
            const int px = left + x;
            if (px < 0 || px >= width)
                continue;
            const double m =
                mask.a[static_cast<std::size_t>(y) * static_cast<std::size_t>(mask.w) + static_cast<std::size_t>(x)] / 255.0;
            if (m <= 0)
                continue;
            const std::size_t at = (static_cast<std::size_t>(py) * static_cast<std::size_t>(width) + static_cast<std::size_t>(px)) * 4U;
            for (int c = 0; c < 3; ++c)
                pixels[at + static_cast<std::size_t>(c)] =
                    static_cast<std::byte>(std::lround(ink[c] * m + std::to_integer<int>(pixels[at + static_cast<std::size_t>(c)]) * (1 - m)));
            pixels[at + 3] = static_cast<std::byte>(std::lround(255 * m + std::to_integer<int>(pixels[at + 3]) * (1 - m)));
        }
    }
}

std::vector<std::string> split_words(std::string_view text) {
    std::vector<std::string> words{};
    std::istringstream input{std::string(text)};
    std::string word{};
    while (input >> word)
        words.push_back(word);
    return words;
}

Detail next_detail(Detail detail) {
    if (detail == Detail::light)
        return Detail::balanced;
    if (detail == Detail::balanced)
        return Detail::fine;
    return Detail::light;
}

} // namespace

// The help card: a picture of the card, made by the view, laid over the scene. It
// takes a click to close.
class HelpCard final : public gf::Control {
  public:
    explicit HelpCard(gf::StableId id) : gf::Control(std::move(id)) {
        set_paint_plane(gf::PaintPlane::overlay);
    }
    std::function<void()> close{};
    void show(gf::Window& window, const std::vector<std::byte>& pixels, int width, int height) {
        if (image_.value)
            static_cast<void>(window.remove_image(image_));
        image_ = window.load_bgra32_premultiplied(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                                                  static_cast<std::size_t>(width) * 4U, pixels)
                     .image;
        invalidate(gf::Dirty::paint);
    }
    void on_paint(gf::Painter& painter, gf::Rect) override {
        if (image_.value)
            painter.draw_image(image_, client_rectangle());
    }
    // A primary press closes the card (close may dispose it).
    void on_mouse_down(gf::MouseEventArgs& event) override {
        if (event.button == gf::PointerButton::primary && close) {
            close();
            event.handled = true;
        }
        if (is_alive())
            gf::Control::on_mouse_down(event);
    }
    void on_detaching_from_window(gf::SurfaceRoot& window) noexcept override {
        if (image_.value)
            static_cast<void>(window.remove_image(image_));
        image_ = {};
    }

  private:
    gf::ImageId image_{};
};

// ---------------------------------------------------------------- construction

SceneView::SceneView(gf::StableId id, HostSetup setup, std::unique_ptr<Scenery> scenery, ViewOptions options)
    : gf::Control(std::move(id)), setup_(std::move(setup)), scenery_(std::move(scenery)), options_(options) {
    drag_.callbacks.plan = gf::Delegate<gf::DragPlan&>::bind<SceneView, &SceneView::plan_drag>(*this);
    drag_.callbacks.finished =
        gf::Delegate<const gf::DragTrackerFrame&>::bind<SceneView, &SceneView::finish_drag>(*this);
    front_ = !options_.hosted;
    focusable = true;
    // Every release over the view is a click: a quick second press is another click, not a
    // double click. (The opaque style went in GUI.Forms 0.6, audit A17.)
    set_style(gf::ControlStyles::standard_double_click, false);
    gf::SurfaceMaterial plain;
    plain.fills = {gf::MaterialFillLayer::solid(backdrop_color(setup_.backdrop))};
    set_authored_surface_material(plain);
    accessible_name = setup_.accessible_name;
    trace_.on = std::getenv("GAMES_SCENE_TRACE") != nullptr;
    restore();
    update_limits();
    (*scenery_).set_detail(settings_.detail);
}

SceneView::~SceneView() = default;

// Children join once the view is owned (initialize_tree_after_construction).
void SceneView::initialize_control_tree() {
    card_ = gf::make_control<HelpCard>(games::stable_id(setup_.id + ".help_card"));
    (*card_).visible = false;
    (*card_).close = std::bind_front(&SceneView::set_help, this, false);
    add_child(card_);
}

void SceneView::on_attached_to_window() {
    gf::Window* window = attached_window();
    timer_ = std::make_unique<games::PacedFrames>(*this);
    subscriptions_.push_back(
        (*timer_).tick().subscribe(*this, gf::Delegate<>::bind<SceneView, &SceneView::tick>(*this)));
    subscriptions_.push_back((*window).active_changed().subscribe(
        *this, gf::Delegate<bool>::bind<SceneView, &SceneView::on_window_active>(*this)));
    window_active_ = (*window).active();
    update_limits();
    request_frame();
}

void SceneView::on_detaching_from_window(gf::SurfaceRoot& window) noexcept {
    dragging_ = false;
    drag_.owner_detaching(window);
    try {
        persist();
        report_trace();
    } catch (...) {
    }
    pixels_attached_ = false;  // the surface is kept; a new window is given it again
    subscriptions_.clear();
    if (timer_)
        (*timer_).stop();
    timer_.reset();
    sound_.stop();
}

void SceneView::activate() {
    gf::Window* window = attached_window();
    if (window != nullptr)
        static_cast<void>((*window).request_focus(shared_from_this()));
    request_frame();
}

void SceneView::set_cabinet(bool foreground, bool music, bool sound, bool reduced) {
    front_ = foreground;
    music_ = music;
    sound_on_ = sound;
    reduced_ = reduced;
    sound_.cabinet(foreground, music && !music_muted_, sound && !sound_muted_);
    if (!foreground) {
        // Behind the shelf: no timer, no frames, no sound.
        end_scenery_drag();
        if (timer_)
            (*timer_).stop();
        return;
    }
    request_frame();
}

void SceneView::on_window_active(bool active) {
    window_active_ = active;
    update_limits();
    request_frame();
}

// A full budget while the window is in use; half of it, and half the rates, while
// another window is in front, so a scene left open beside other work stays cheap.
void SceneView::update_limits() {
    CadenceLimits limits = setup_.limits;
    // Fine doubles the budget; Light keeps it: its smaller cost already shows, and a
    // core that rests between short bursts runs them slowly, so at half the budget
    // Light moved less often than Balanced.
    if (settings_.detail == Detail::fine)
        limits.budget *= 2.0;
    if (!window_active_) {
        limits.budget *= 0.5;
        limits.frames_preferred = std::max(limits.frames_lowest * 0.75, limits.frames_preferred * 0.5);
        limits.frames_lowest *= 0.67;
        limits.sway_preferred = std::max(limits.sway_lowest, limits.sway_preferred * 0.5);
    }
    governor_.set_limits(limits);
}

Rates SceneView::rates() const {
    const Rates result = governor_.rates();
    return result;
}

bool SceneView::scene_ready() const {
    const bool result = (*scenery_).ready();
    return result;
}

SceneContext SceneView::context() {
    SceneContext result{governor_, sound_, settings_, scene_time_, reduced_, settings_.paused,
                        sound_on_ && front_ && visible.read(), 0, false};
    result.keys = help_open_ ? nullptr : this;
    return result;
}

void SceneView::finish(const SceneContext& context) {
    if (context.persist)
        persist();
}

// ---------------------------------------------------------------- layout and paint

void SceneView::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    gf::Window* window = attached_window();
    scale_ = window != nullptr ? (*window).scale() : 1.0;
    device_width_ = std::max(1, static_cast<int>(std::lround(bounds.width * scale_)));
    device_height_ = std::max(1, static_cast<int>(std::lround(bounds.height * scale_)));
    wanted_ = (*scenery_).size_for(device_width_, device_height_, scale_, settings_.detail);
    last_arrange_ = Clock::now();
    (*scenery_).resize(wanted_, false);
    update_card();
    if (pixels_.live())
        static_cast<void>(pixels_.configure(device_width_, device_height_));
    request_frame();
}

void SceneView::on_paint(gf::Painter& painter, gf::Rect) {
    const gf::Rect bounds = client_rectangle();
    if (pixels_.live())
        painter.draw_live_surface(pixels_.live(), bounds);
    else
        painter.fill_rect(bounds, backdrop_color(setup_.backdrop));
}

// ---------------------------------------------------------------- the clock

void SceneView::request_frame() {
    render_dirty_ = true;
    if (!timer_ || !visible.read() || !front_)
        return;
    if (!(*timer_).enabled())
        last_tick_ = Clock::now();
    (*timer_).set_interval(std::chrono::milliseconds(16));
    (*timer_).start();
}

bool SceneView::animating() const {
    const bool result = scene_ready() && !settings_.paused && front_ && visible.read();
    return result;
}

void SceneView::tick() {
    // The surface whose pacer schedules the next frame.
    (*timer_).set_surface(pixels_.live());
    // A scene that could not be opened says so on the card.
    if (card_ && !(*card_).visible.read() && !(*scenery_).failure().empty())
        update_card();
    if (!visible.read() || !front_) {
        if (timer_)
            (*timer_).stop();
        return;
    }
    // Motion is stepped to the display time this frame is shown at.
    const Clock::time_point now = (*timer_).display_time();
    const double elapsed = std::clamp(std::chrono::duration<double>(now - last_tick_).count(), 0.0, 0.25);
    last_tick_ = now;
    SceneContext work = context();
    const bool was_ready = scene_ready();
    const bool pending = (*scenery_).poll(work);
    if (scene_ready() != was_ready || work.redraw)
        render_dirty_ = true;
    // Expensive rebuilds wait until a resize has stopped for a moment.
    if (seconds_since(last_arrange_) > 0.15)
        (*scenery_).resize(wanted_, true);
    gf::Window* window = attached_window();
    const bool occluded = window != nullptr && (*window).occluded();
    const bool moving = animating();
    if (moving && !occluded) {
        scene_time_ += elapsed;
        work.time = scene_time_;
        (*scenery_).advance(elapsed, work);
    }
    (*scenery_).sound(moving, work);
    sound_.tick(elapsed);
    // Drawn while occluded too: the frame waits for the window, and the pacer posts the
    // next step when the window shows it again, so the scene rests while covered and
    // resumes on the uncovering with no wake of its own.
    if (render_dirty_ || moving) {
        // The governor is charged for the whole frame: drawing, enlarging and
        // publishing, less what the scenery charged separately (foliage, say).
        render_dirty_ = false;
        const Clock::time_point start = Clock::now();
        if (scene_ready()) {
            int width = 0;
            int height = 0;
            const std::vector<std::uint32_t>& picture = (*scenery_).draw(work, width, height);
            const Clock::time_point drawn = Clock::now();
            publish(&picture, width, height);
            governor_.record_frame(std::max(0.0, seconds_since(start) - work.charged));
            if (trace_.on && moving) {
                const double draw = std::chrono::duration<double>(drawn - start).count();
                const double present = seconds_since(drawn);
                const double interval = 1.0 / std::max(1.0, rates().frames);
                if (trace_.frames > 0) {
                    const double gap = std::chrono::duration<double>(start - trace_.last_frame).count();
                    trace_.gap_sum += gap;
                    trace_.gap_square += gap * gap;
                    trace_.gap_max = std::max(trace_.gap_max, gap);
                    if (gap > interval * 1.5)
                        ++trace_.late_frames;
                }
                trace_.last_frame = start;
                ++trace_.frames;
                trace_.draw_sum += draw;
                trace_.draw_max = std::max(trace_.draw_max, draw);
                trace_.present_sum += present;
                trace_.present_max = std::max(trace_.present_max, present);
            }
        } else {
            // A frame owed while the scenery is still being made (help opened, the game
            // shown again) is answered with the waiting picture, published once more, so
            // nothing waits on a slow first bake.
            pixels_.invalidate_all();
            publish(nullptr, 0, 0);
        }
    }
    finish(work);
    if (!timer_)
        return;
    if (pending && !moving && !render_dirty_ && !sound_.needs_tick() &&
        (*scenery_).wake_when_done((*timer_).wake())) {
        // Only background work is under way (a scene loading, a layer baking): rest until
        // it completes, which arms the clock. Nothing looks for it on a timer.
        (*timer_).stop();
    } else if (pending) {
        (*timer_).set_interval(std::chrono::milliseconds(30));
    } else if (moving) {
        // Frames at the governor's rate (its budget against what a frame costs), on the
        // surface's pacer: none while the window is covered or hidden.
        (*timer_).set_interval(std::chrono::milliseconds(std::lround(1000.0 / std::max(1.0, rates().frames))));
        if (!(*timer_).enabled())
            (*timer_).start();
    } else if (render_dirty_) {
        (*timer_).set_interval(std::chrono::milliseconds(16));
    } else if (sound_.needs_tick()) {
        (*timer_).set_interval(std::chrono::milliseconds(50));
    } else {
        // Paused or settled: nothing runs until input, a command or a resize.
        (*timer_).stop();
    }
}

// ---------------------------------------------------------------- drawing

// The scene's raster (or the backdrop until there is one) enlarged into the window's
// live buffers, nearest pixel, in the window's own byte order: only the window pixels
// under the rows and columns that changed since the buffer in hand last showed the
// scene are written again (render::PixelSurface).
void SceneView::publish(const std::vector<std::uint32_t>* picture, int width, int height) {
    if (!pixels_.configure(device_width_, device_height_)) {
        render_dirty_ = true;
        return;
    }
    gf::Window* window = attached_window();
    if (!pixels_attached_ && window != nullptr) {
        static_cast<void>(pixels_.attach(*window, shared_from_this()));
        pixels_attached_ = true;
        invalidate(gf::Dirty::paint);  // the paint now shows the live surface
    }
    const bool drawable = picture != nullptr && width > 0 && height > 0 &&
                          (*picture).size() >= static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const std::uint32_t backdrop = 0xFF000000U | setup_.backdrop;
    const std::uint32_t* source = drawable ? (*picture).data() : &backdrop;
    const int source_width = drawable ? width : 1;
    const int source_height = drawable ? height : 1;
    static const std::vector<render::PixelSurface::Text> no_texts{};
    const std::optional<render::Surface::Frame> frame =
        pixels_.begin(source, source_width, source_height, static_cast<double>(device_width_) / source_width,
                      static_cast<double>(device_height_) / source_height, no_texts);
    if (!frame) {
        // The picture shown is still right, or no buffer was free: what is owed is drawn
        // with the next frame.
        if (pixels_.owes()) {
            render_dirty_ = true;
            ++trace_.lease_misses;
        }
        return;
    }
    pixels_.publish();
    if (!pixels_.direct())
        invalidate(gf::Dirty::paint);
}

void SceneView::report_trace() const {
    if (!trace_.on || trace_.frames < 2)
        return;
    const double gaps = static_cast<double>(trace_.frames - 1);
    const double mean = trace_.gap_sum / gaps;
    const double spread = std::sqrt(std::max(0.0, trace_.gap_square / gaps - mean * mean));
    const double frames = static_cast<double>(trace_.frames);
    std::fprintf(stderr,
                 "SCENE_TRACE %s frames %llu interval %.2f ms (sd %.2f, max %.1f, late %llu) draw %.2f ms (max %.1f) "
                 "present %.2f ms (max %.1f) lease misses %llu; scene %d x %d, window %d x %d, rates %.1f frames %.1f sway\n",
                 setup_.id.c_str(), static_cast<unsigned long long>(trace_.frames), mean * 1e3, spread * 1e3,
                 trace_.gap_max * 1e3, static_cast<unsigned long long>(trace_.late_frames),
                 trace_.draw_sum / frames * 1e3, trace_.draw_max * 1e3, trace_.present_sum / frames * 1e3,
                 trace_.present_max * 1e3, static_cast<unsigned long long>(trace_.lease_misses), wanted_.width,
                 wanted_.height, device_width_, device_height_, rates().frames, rates().sway);
}

// The help card, drawn by the view itself when no shell shows help (and to report a
// scene that could not be opened). Lines are wrapped here from words, so only short
// runs of text are rasterized.
std::vector<std::byte> SceneView::render_card(int& width, int& height, int& left_out, int& top_out) {
    const double s = scale_;
    const int margin = static_cast<int>(std::lround(18 * s));
    const int card_width = std::min(device_width_ - margin * 2, static_cast<int>(std::lround(520 * s)));
    if (card_width < 80)
        return {};
    const int inner = card_width - margin * 2;
    const double body_size = 14 * s;
    const double title_size = 20 * s;
    const std::string failure = (*scenery_).failure();
    std::vector<std::string> paragraphs = setup_.help_paragraphs;
    std::string title = setup_.help_title;
    if (!failure.empty()) {
        title = "The scene could not be opened";
        paragraphs = {failure + ".", "Reinstalling PlaySuite restores its scene files."};
    } else {
        paragraphs.push_back("Esc or a click closes this card.");
    }
    struct Line {
        const TextMask* mask{};
        int gap{};
    };
    std::vector<Line> lines{};
    const TextMask& heading = text_masks.get(title, font_title, title_size, 0);
    lines.push_back({&heading, 0});
    for (const std::string& paragraph : paragraphs) {
        const std::vector<std::string> words = split_words(paragraph);
        std::string current{};
        int gap = static_cast<int>(std::lround(10 * s));
        for (std::size_t index = 0; index < words.size(); ++index) {
            const std::string candidate = current.empty() ? words[index] : current + " " + words[index];
            const TextMask& trial = text_masks.get(candidate, font_body, body_size, 0);
            if (trial.w > inner && !current.empty()) {
                const TextMask& line = text_masks.get(current, font_body, body_size, 0);
                lines.push_back({&line, gap});
                gap = 0;
                current = words[index];
            } else {
                current = candidate;
            }
        }
        if (!current.empty()) {
            const TextMask& line = text_masks.get(current, font_body, body_size, 0);
            lines.push_back({&line, gap});
        }
    }
    int text_height = 0;
    for (const Line& line : lines)
        text_height += (*line.mask).h + line.gap;
    const int card_height = std::min(device_height_ - margin * 2, text_height + margin * 2);
    left_out = (device_width_ - card_width) / 2;
    top_out = std::max(margin, (device_height_ - card_height) / 2);
    width = card_width;
    height = card_height;
    // The card's ground: deep green at 86 percent, premultiplied, as the window takes it.
    std::vector<std::byte> pixels(static_cast<std::size_t>(card_width) * static_cast<std::size_t>(card_height) * 4U);
    for (std::size_t at = 0; at < pixels.size(); at += 4) {
        pixels[at] = static_cast<std::byte>(std::lround(0x0F * .86));
        pixels[at + 1] = static_cast<std::byte>(std::lround(0x13 * .86));
        pixels[at + 2] = static_cast<std::byte>(std::lround(0x07 * .86));
        pixels[at + 3] = static_cast<std::byte>(std::lround(255 * .86));
    }
    const int top = 0;
    int y = top + margin;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const Line& line = lines[index];
        y += line.gap;
        if (y + (*line.mask).h > top + card_height)
            break;
        const std::uint32_t ink = index == 0 ? 0xE9F3DCU : 0xC9D8C4U;
        cover_mask(*line.mask, margin, y, ink, pixels, card_width, card_height);
        y += (*line.mask).h;
    }
    text_masks.trim();
    return pixels;
}

// The card shows while help is open, or the scene could not be opened; its picture is
// made again only when its words, size or scale change.
void SceneView::update_card() {
    const std::string failure = (*scenery_).failure();
    const bool shown = help_open_ || !failure.empty();
    gf::Window* window = attached_window();
    if (!card_)
        return;
    if (!shown || window == nullptr) {
        (*card_).visible = false;
        card_key_.clear();
        return;
    }
    const std::string key = failure + "|" + std::to_string(device_width_) + "x" + std::to_string(device_height_) + "@" +
                            std::to_string(scale_);
    if (key != card_key_) {
        int width = 0, height = 0, left = 0, top = 0;
        const std::vector<std::byte> pixels = render_card(width, height, left, top);
        if (pixels.empty()) {
            (*card_).visible = false;
            return;
        }
        (*card_).show(*window, pixels, width, height);
        set_child_layout(card_, {left / scale_, top / scale_, width / scale_, height / scale_});
        card_key_ = key;
    }
    (*card_).visible = true;
}



// ---------------------------------------------------------------- actions

void SceneView::set_paused(bool paused) {
    settings_.paused = paused;
    end_scenery_drag();
    persist();
    last_tick_ = Clock::now();
    request_frame();
}

void SceneView::set_detail(Detail detail) {
    settings_.detail = detail;
    persist();
    update_limits();
    (*scenery_).set_detail(detail);
    wanted_ = (*scenery_).size_for(device_width_, device_height_, scale_, settings_.detail);
    (*scenery_).resize(wanted_, true);
    request_frame();
}

void SceneView::set_help(bool open) {
    if (open && games::route_help(*this))
        return;
    if (open)
        end_scenery_drag();
    help_open_ = open;
    update_card();
    render_dirty_ = true;
    request_frame();
}

// The pointer, in GUI.Forms' raisers: a primary press grabs the scenery (or
// closes the help card), the moves drag it and the release lets it go; there
// is no click. The cursor shows what can be grabbed.
bool SceneView::pointer_fraction(gf::Point local, double& x, double& y) const {
    const gf::Rect bounds = client_rectangle();
    if (bounds.width <= 0 || bounds.height <= 0)
        return false;
    x = std::clamp(local.x / bounds.width, 0.0, 1.0);
    y = std::clamp(local.y / bounds.height, 0.0, 1.0);
    return true;
}

void SceneView::on_mouse_move(gf::MouseEventArgs& event) {
    double x = 0;
    double y = 0;
    if (pointer_fraction(event.location, x, y)) {
        const bool live = scene_ready() && !settings_.paused && !help_open_;
        SceneContext work = context();
        if (dragging_ && live) {
            (*scenery_).drag(x, y, work);
            request_frame();
            event.handled = true;
        } else if (!dragging_) {
            const gf::CursorKind pointer_shape = live && (*scenery_).grabbable(x, y) ? gf::CursorKind::hand : gf::CursorKind::arrow;
            cursor = stxlib::Optional<gf::CursorKind>::of(pointer_shape);
        }
        finish(work);
    }
    if (drag_.running()) {
        const gf::PointerEvent moved = gf::pointer_event_of(event);
        if (drag_.pointer(moved))
            event.handled = true;
    }
    gf::Control::on_mouse_move(event);
}

// A free placement with no targets: the scenery decides what its drag does.
void SceneView::plan_drag(gf::DragPlan& plan) {
    if (!dragging_) {
        plan.refused = true;
        return;
    }
    plan.kind = gf::DragKind::placement;
    plan.placement.grid_by_default = false;
    plan.placement.free_drop = true;
    plan.container = this;
}

// The session's one end: the scenery lets go at the last point, for every end (it has no
// cancel), while the scene is live.
void SceneView::finish_drag(const gf::DragTrackerFrame& frame) {
    if (!dragging_)
        return;
    dragging_ = false;
    double x = 0;
    double y = 0;
    const gf::Point local = point_from_window(frame.pointer);
    if (pointer_fraction(local, x, y)) {
        const bool live = scene_ready() && !settings_.paused && !help_open_;
        SceneContext work = context();
        if (live)
            (*scenery_).release(x, y, work);
        request_frame();
        finish(work);
    }
}

// Ends the drag without the scenery's release (pausing, going behind the shelf).
void SceneView::end_scenery_drag() {
    dragging_ = false;
    if (drag_.running())
        drag_.cancel(gf::DragEnd::model_changed);
}

void SceneView::on_mouse_leave() {
    if (!dragging_)
        cursor = stxlib::Optional<gf::CursorKind>::of(gf::CursorKind::arrow);
    gf::Control::on_mouse_leave();
}

void SceneView::on_mouse_down(gf::MouseEventArgs& event) {
    double x = 0;
    double y = 0;
    if (event.button == gf::PointerButton::primary && pointer_fraction(event.location, x, y)) {
        const bool live = scene_ready() && !settings_.paused && !help_open_;
        SceneContext work = context();
        activate();
        if (help_open_) {
            set_help(false);
        } else if (live) {
            dragging_ = true;
            (*scenery_).press(x, y, work);
            request_frame();
            // The session starts at once (no threshold) and takes the capture; the whole view
            // is its source.
            gf::DragStart start{};
            const gf::Rect bounds = client_rectangle();
            const gf::Point corner = point_to_window(gf::Point{bounds.x, bounds.y});
            start.source.set(gf::Rect{corner.x, corner.y, bounds.width, bounds.height});
            start.threshold = 0;
            const gf::PointerEvent press = gf::pointer_event_of(event);
            static_cast<void>(drag_.press(press, start));
        }
        event.handled = true;
        finish(work);
    }
    if (is_alive()) gf::Control::on_mouse_down(event);
}

void SceneView::on_mouse_up(gf::MouseEventArgs& event) {
    double x = 0;
    double y = 0;
    // The release ends the session; finish_drag hands the scenery its release. A press that
    // could not start one (busy, detached) is released here as before.
    if (drag_.running() && event.button == gf::PointerButton::primary) {
        const gf::PointerEvent released = gf::pointer_event_of(event);
        if (drag_.pointer(released))
            event.handled = true;
    }
    if (dragging_ && pointer_fraction(event.location, x, y)) {
        const bool live = scene_ready() && !settings_.paused && !help_open_;
        SceneContext work = context();
        dragging_ = false;
        if (live)
            (*scenery_).release(x, y, work);
        request_frame();
        event.handled = true;
        finish(work);
    }
    gf::Control::on_mouse_up(event);
}

// The keys: the view's own handling runs after the base raised the event, on
// a key its subscribers left unhandled; keys bubbling from a focused child
// take the same handling. A scene's steering keys are marked handled both
// ways (the scene reads their state); a key up the window raises because it
// lost activation is skipped.
void SceneView::on_key_down(gf::KeyEventArgs& event) {
    gf::Control::on_key_down(event);
    key_input(event, true);
}

void SceneView::on_key_up(gf::KeyEventArgs& event) {
    gf::Control::on_key_up(event);
    if (!event.released_by_deactivation)
        key_input(event, false);
}

void SceneView::on_key_bubble(gf::KeyEvent& event) {
    gf::KeyEventArgs arguments = gf::key_event_arguments(event);
    key_input(arguments, event.action == gf::KeyAction::down);
    event.handled = arguments.handled;
}

void SceneView::key_input(gf::KeyEventArgs& event, bool down) {
    if (event.handled)
        return;
    using Key = gf::PhysicalKey;
    const std::uint32_t key = event.physical_key;
    if (!help_open_ && (*scenery_).steers_with(key)) {
        // the scene reads the key's state as it advances (key_held); a frame shows it
        event.handled = true;
        request_frame();
        return;
    }
    if (!down)
        return;
    event.handled = true;
    if (event.repeat)
        return;
    if (help_open_ && (key == Key::escape || key == Key::f1 || key == Key::enter || key == Key::space)) {
        set_help(false);
    } else if (key == Key::f1 || key == Key::h) {
        set_help(true);
    } else if (key == Key::space || key == Key::p) {
        set_paused(!settings_.paused);
    } else if (key == Key::q) {
        set_detail(next_detail(settings_.detail));
    } else if (key == Key::m) {
        run_command("music");
    } else {
        const std::string command = (*scenery_).key_command(key);
        if (command.empty())
            event.handled = false;
        else
            run_command(command);
    }
}


std::vector<games::GameCommand> SceneView::commands() const {
    std::vector<games::GameCommand> list{};
    list.push_back({"pause", settings_.paused ? "Resume" : "Pause", true, settings_.paused, true, true});
    (*scenery_).add_commands(list, settings_);
    list.push_back({"help", "Help", true, help_open_, false});
    return list;
}

std::vector<games::GameSetting> SceneView::settings() const {
    std::vector<games::GameSetting> list{};
    list.push_back({"detail", "Detail", games::GameSetting::Kind::choice,
                    static_cast<double>(static_cast<int>(settings_.detail)), {"Light", "Balanced", "Fine"},
                    0, 2, 1, "Light is gentlest on an older or busy computer. Q changes it too."});
    (*scenery_).add_settings(list, settings_);
    return list;
}

void SceneView::change_setting(std::string_view id, double value) {
    const int choice = static_cast<int>(std::lround(value));
    if (id == "detail") {
        set_detail(choice <= 0 ? Detail::light : (choice == 1 ? Detail::balanced : Detail::fine));
        return;
    }
    SceneContext work = context();
    if ((*scenery_).change_setting(id, value, work))
        request_frame();
    finish(work);
}

// The view's keys that are commands, for the shell to run while the view does not
// have the keyboard: Q for the detail, and the scenery's own (S, T).
std::string SceneView::key_command(std::uint32_t key) const {
    if (key == gf::PhysicalKey::q)
        return "detail";
    std::string result = (*scenery_).key_command(key);
    return result;
}

void SceneView::run_command(std::string_view id) {
    if (id == "pause") {
        set_paused(!settings_.paused);
    } else if (id == "detail") {
        set_detail(next_detail(settings_.detail));
    } else if (id == "help") {
        set_help(!help_open_);
    } else if ((id == "sound" || id == "music") && !options_.hosted) {
        // Standalone only: without the PlaySuite shell the scene keeps its own switches.
        // Hosted, the shell's masters are the only ones (the capsule, M and Settings).
        if (id == "sound")
            sound_muted_ = !sound_muted_;
        else
            music_muted_ = !music_muted_;
        sound_.cabinet(front_, music_ && !music_muted_, sound_on_ && !sound_muted_);
    } else {
        SceneContext work = context();
        if ((*scenery_).run_command(id, work))
            request_frame();
        finish(work);
    }
}

bool SceneView::scripted_action(std::string_view action) {
    if (!options_.dev || !front_ || !visible.read())
        return false;
    std::istringstream input{std::string(action)};
    std::string verb{};
    input >> verb;
    if (verb == "pause" || verb == "resume") {
        set_paused(verb == "pause");
        return true;
    }
    if (verb == "detail") {
        std::string value{};
        input >> value;
        if (value == "light")
            set_detail(Detail::light);
        else if (value == "balanced")
            set_detail(Detail::balanced);
        else if (value == "fine")
            set_detail(Detail::fine);
        else
            return false;
        return true;
    }
    SceneContext work = context();
    const bool accepted = (*scenery_).scripted_action(action, work);
    finish(work);
    if (accepted)
        request_frame();
    return accepted;
}

// ---------------------------------------------------------------- settings

std::filesystem::path SceneView::settings_path() const {
    // A development run keeps separate settings: my_scene-v1.txt becomes my_scene-v1-dev.txt.
    std::filesystem::path name = setup_.settings_file.empty() ? setup_.id + "-v1.txt" : setup_.settings_file;
    if (options_.dev)
        name = name.stem().string() + "-dev" + name.extension().string();
    const std::filesystem::path path = games::state_directory() / name;
    return path;
}

void SceneView::persist() const {
    const std::filesystem::path path = settings_path();
    std::error_code error{};
    std::filesystem::create_directories(path.parent_path(), error);
    const std::filesystem::path temporary = path.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            return;
        output << encode_settings(settings_);
        if (!output)
            return;
    }
    std::filesystem::rename(temporary, path, error);
}

void SceneView::restore() {
    std::ifstream input(settings_path(), std::ios::binary);
    if (!input)
        return;
    std::string text(4096, '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(input.gcount(), 0)));
    static_cast<void>(decode_settings(text, settings_));
}

} // namespace ambient
