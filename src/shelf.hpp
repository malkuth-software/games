#pragma once
#include "gui_forms/live_surface.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/timer.hpp"
#include "paced_frames.hpp"
#include "shelf_arrow_control.hpp"  // generated from controls/shelf-arrow.control
#include "shelf_scene.hpp"
#include "suite.hpp"
#include "suite_model.hpp"
#include "text_sprites.hpp"
#include "wood.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
namespace games {

// One boxed game on the shelf. It lifts toward the viewer when hovered or chosen.
class ShelfBox final : public gf::Button {
  public:
    ShelfBox(gf::StableId id, Entry entry, TextSprites& sprites);
    [[nodiscard]] Entry entry() const {
        return entry_;
    }
    [[nodiscard]] bool hot() const {
        return hovered_visual() || pressed_visual();
    }
    // Returns true while still moving.
    bool step(double dt, bool reduced);
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    // What the box shows: how far it has lifted, whether it is chosen, whether it
    // shows the keyboard's cue, and how far past its bounds it may paint (the button's
    // visual outsets, where the window clips it). The scene draws it again on a change.
    struct Look {
        double lift = 0;
        bool selected = false, focus = false;
        gf::Insets outsets{};
        [[nodiscard]] bool same(const Look& other) const {
            return lift == other.lift && selected == other.selected && focus == other.focus &&
                   outsets == other.outsets;
        }
    };
    [[nodiscard]] Look look() const;
    // The box as it stands, its top-left at the painter's origin, for a box of `size`.
    void paint_box(gf::Painter& painter, gf::Size size) const;
    // True while the shelf's scene draws the box: the control paints nothing and is
    // the box's hit target, focus and accessible name.
    bool drawn_by_scene = false;
    void on_focus_changed(bool focused) override;
    // The box paints its shadow and its glow when chosen past its bounds: the window
    // clips a control at its bounds grown by these.
    [[nodiscard]] gf::Insets visual_outsets() const noexcept override;
    // Drops the pointer's hover: the window does not tell a box that is hidden while
    // hovered that the pointer went (docs/TOOLKIT_REQUESTS.md).
    void forget_pointer();
    std::function<void(Entry)> focused;
    // Asks the shelf for frames: the box lifts or settles when the pointer comes or goes.
    std::function<void()> wake;

  protected:
    // The button's own pointer handling, then a wake when the box turned hot or cold.
    void on_mouse_down(gf::MouseEventArgs& arguments) override;
    void on_mouse_up(gf::MouseEventArgs& arguments) override;
    void on_mouse_move(gf::MouseEventArgs& arguments) override;
    void on_mouse_enter() override;
    void on_mouse_leave() override;

  private:
    // Asks for frames when the box's hot state differs from `was`.
    void wake_if_changed(bool was);
    Entry entry_;
    TextSprites& sprites_;
    double lift_ = 0;
};

// One of the shelf's scroll arrows: a plump candy arrow in the game bar's smoky blue,
// with a pale bevelled rim, lit from above (the October 1 shelf proposal). A GUI.Forms
// composite (controls/shelf-arrow.control, written by tools/make_shelf_arrow.py): the
// theme engine draws it, and this class names the direction and forwards the click.
class ShelfArrow final : public ShelfArrowControl {
  public:
    ShelfArrow(gf::StableId id, bool up);
    // Raised when the arrow is pressed and released over it, or clicked by perform_click.
    [[nodiscard]] gf::Event<ShelfArrow&>& clicked() noexcept { return clicked_; }
    // Runs the document's click command; false when the arrow is disabled.
    bool perform_click();

  private:
    void on_raised(const gf::CompositeEvent& event);
    gf::Event<ShelfArrow&> clicked_;
};

// The scrolling part of the shelf owns box layout and the planks beneath them. It
// clips its boxes while the surrounding sign stays fixed. The boxes stand in the order
// they were added (by category, then by title): each category follows the last along
// the shelves, a wooden bookend between them, and a card tag on the plank under its
// first box names it. It has no scroll bar: the
// wheel scrolls it, the keyboard reveals the chosen box, and two candy arrows hover
// one above the other at its right side, over the wall beside the boxes; each press
// glides one shelf, and an arrow dims when there is no more shelf its way.
class ShelfRows final : public gf::Control {
  public:
    explicit ShelfRows(gf::StableId id);
    void add_box(const std::shared_ptr<ShelfBox>& box);
    // Makes the two arrows. The shelf holds them, after its scene so they float above
    // it, and places them at arrow_slot.
    void add_arrows();
    [[nodiscard]] const std::shared_ptr<ShelfArrow>& arrow(bool up) const { return up ? up_ : down_; }
    void arrange(gf::Rect bounds) override;
    // Lays out the boxes, the shelves and the arrows' slots for shelves of `size`; the
    // same size again changes nothing. The shelf calls it as it arranges, so the arrows
    // it holds are placed in the same pass.
    void place(gf::Size size);
    // Where an arrow hovers, in the shelves' own coordinates.
    [[nodiscard]] gf::Rect arrow_slot(bool up) const { return up ? up_slot_ : down_slot_; }
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    void on_pointer_bubble(gf::PointerEvent& event) override;
    // A wheel turn over the shelves (the route's target phase and bubble, or a test):
    // sets handled when the shelves moved or their glide's target did.
    void wheel(gf::PointerEvent& event);
    void reveal(Entry entry);
    // The boxes in shelf order: where an entry stands, which stands at a place, and the
    // place a number of shelves up (negative) or down from one, nearest across.
    [[nodiscard]] int position_of(Entry entry) const;
    [[nodiscard]] Entry entry_at(int position) const;
    [[nodiscard]] int count() const { return static_cast<int>(boxes_.size()); }
    [[nodiscard]] int vertical(int position, int shelves) const;
    // Advances a glide started by an arrow; returns true while still moving.
    bool step(double dt, bool reduced);
    [[nodiscard]] int columns() const { return columns_; }
    [[nodiscard]] int page_rows() const;
    [[nodiscard]] bool scrollable() const { return limit() > 0; }
    [[nodiscard]] double scroll_offset() const { return offset_; }
    // Asks the shelf for animation frames while a glide runs.
    std::function<void()> wake;
    // The planks' wood, owned by the shelf; plain colour until it is made.
    const ShelfWood* wood = nullptr;
    // The lettering for the categories' tags, owned by the shelf.
    TextSprites* sprites = nullptr;
    // True while the shelf's scene draws the planks and the boxes: the rows paint
    // nothing, and while a glide runs the boxes keep their places until it settles.
    bool drawn_by_scene = false;
    // The shelves for the scene: each shelf's plank, bookends and tags, in the shelves'
    // own (unscrolled) coordinates; the boxes and their slots in shelf order.
    void paint_shelf(gf::Painter& painter, std::size_t shelf) const;
    [[nodiscard]] std::size_t shelf_count() const { return shelf_lines_.size(); }
    [[nodiscard]] double shelf_line(std::size_t shelf) const { return shelf_lines_[shelf]; }
    [[nodiscard]] const std::vector<gf::Rect>& slots() const { return slots_; }
    [[nodiscard]] const std::vector<std::shared_ptr<ShelfBox>>& boxes() const { return boxes_; }
    // Counts the arrangements: the scene draws its layers again after one.
    [[nodiscard]] std::uint64_t arrangement() const { return arrangement_; }

  protected:
    // A wheel at the target phase scrolls the shelves, then the event is raised.
    void on_mouse_wheel(gf::MouseEventArgs& arguments) override;

  private:
    // A bookend standing on a shelf, and a category's tag under its first box.
    struct Bookend {
        double x = 0, line = 0, height = 0;
        std::size_t shelf = 0;
    };
    struct Tag {
        int category = 0;
        double x = 0, line = 0;
        std::size_t shelf = 0;
    };
    std::vector<std::shared_ptr<ShelfBox>> boxes_;
    std::vector<gf::Rect> slots_;
    std::vector<int> slot_shelves_;
    std::vector<double> shelf_lines_;
    std::vector<Bookend> bookends_;
    std::vector<Tag> tags_;
    std::shared_ptr<ShelfArrow> up_, down_;
    gf::Rect up_slot_{}, down_slot_{};
    gf::Size placed_{};
    bool was_placed_ = false;
    int columns_ = 1;
    double pitch_ = 1, content_ = 0, offset_ = 0, target_ = 0;
    std::uint64_t arrangement_ = 0;
    [[nodiscard]] double limit() const;
    void scroll_shelves(int shelves);
    void jump_to(double offset);
    void arrange_boxes();
};

// Paints the launch transition above the shelf: the chosen box's art grows to fill
// the window, then the game opens.
class LaunchCurtain final : public gf::Control {
  public:
    explicit LaunchCurtain(gf::StableId id) : Control(std::move(id)) {
        hit_test_transparent = true;
    }
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    gf::Rect from{};
    Entry entry = entries.front();
    double progress = 0;
};

// Shows the shelf's scene: the live surface its producer draws. It stands over the
// shelves and the boxes, which then paint nothing and only take the pointer and the
// keyboard (the pointer passes through it), and under the arrows, the switches and the
// launch curtain. The window copies the scene's frames straight through except where a
// control is painted above this one, so nothing that paints nothing stands above it.
class ShelfSurface final : public gf::Control {
  public:
    explicit ShelfSurface(gf::StableId id) : Control(std::move(id)) {
        focusable = false;
        hit_test_transparent = true;
    }
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    // The scene's surface, shown once its first frame is out.
    std::shared_ptr<gf::LiveSurface> surface;
};

// The PlaySuite main menu: a lit wall of shelves holding every game as a box,
// a sign with the master switches and the Settings button (the switches observe the
// SettingsStore), and a ticket describing the box under the pointer.
// One click on a box opens its game.
class ShelfView final : public gf::Control {
  public:
    ShelfView(gf::StableId id, TextSprites& sprites);
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree();
    void arrange(gf::Rect bounds) override;
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    void on_key_bubble(gf::KeyEvent& e) override;
    void on_pointer_preview(gf::PointerEvent& e) override;
    // A wheel the shelves did not take (over an arrow, say) scrolls them.
    void on_pointer_bubble(gf::PointerEvent& e) override;
    void select(Entry entry);
    [[nodiscard]] Entry selection() const {
        return selection_;
    }
    // Binds the sign's switches to the masters; the model must outlive this use of it.
    void bind_masters(SuiteModel& model);
    void set_reduced(bool reduced);
    void set_progress(Entry entry, bool started);
    void focus_selection();
    // Where help's ? sits on a shelf of this size: at the end of the row of switches.
    [[nodiscard]] static gf::Rect help_slot(gf::Size size);
    std::function<void(Entry)> open;
    // New lettering is ready (TextSprites::update): the scene draws its layers again.
    void lettering_changed();
    void on_visible_changed() override;

  private:
    TextSprites& sprites_;
    std::array<std::shared_ptr<ShelfBox>, entry_count> boxes_{};
    std::shared_ptr<ShelfRows> rows_;
    std::shared_ptr<ShelfSurface> scene_view_;
    std::shared_ptr<LaunchCurtain> curtain_;
    bool launching_ = false;
    double launch_t_ = 0;
    void launch(Entry entry);
    std::array<std::shared_ptr<SuiteButton>, 4> switches_{};
    std::unique_ptr<games::PacedFrames> timer_;
    std::chrono::steady_clock::time_point last_{};
    Entry selection_ = entries.front();
    Entry shown_ = entries.front(); // the box the ticket describes: last hovered or chosen
    std::array<bool, entry_count> started_{};
    bool reduced_ = false;
    gf::Rect header_{}, ticket_{};
    ShelfWood wood_;
    double wood_scale_ = 0;
    gf::Rect rows_area_{};
    // The wall, the sign and the ticket, as on_paint drew them before the scene.
    void paint_fixed(gf::Painter& p) const;
    // The ticket changed (the box it describes, or that box's progress).
    void ticket_changed();

    // The scene (shelf_scene.hpp): the shelf drawn by its own producer into a live
    // surface the window presents, GUI.Forms' arrows, switches and launch curtain over it.
    enum class SceneLayerKind { shelf, box };
    // Lays a frame when anything changed; true while a frame is owed (no buffer was free).
    bool scene_frame();
    // PLAYSUITE_SHELF_FRAME_CHECK probe: the frame written into `published`
    // against a fresh full render at the same offset (shelf.cpp).
    void check_scene_frame(const SceneTarget& published, const std::uint32_t* fixed, std::size_t fixed_stride,
                           SceneRect rows, int dx, int dy, int offset, std::uint64_t held_generation,
                           SceneRect repair, SceneRect damage) const;
    void stop_scene() noexcept;
    // Paints part `index` of `kind` into `layer`, covering `cover` (device pixels in the
    // shelves' content), through a framebuffer kept in `held` for layers of its size.
    bool draw_layer(std::unique_ptr<gf::PaintFramebuffer>& held, SceneLayer& layer, SceneRect cover,
                    SceneLayerKind kind, std::size_t index);
    // A framebuffer `width` by `height` device pixels, kept in `held` while the size holds.
    gf::PaintFramebuffer* framebuffer(std::unique_ptr<gf::PaintFramebuffer>& held, int width, int height);
    [[nodiscard]] SceneRect shelf_cover(std::size_t shelf) const;
    [[nodiscard]] SceneRect box_cover(std::size_t box, gf::Insets outsets) const;
    void forget_layers();
    std::shared_ptr<gf::LiveSurface> surface_;
    bool direct_ = false, live_ = false, owed_ = false;
    double scene_scale_ = 0;
    int device_width_ = 0, device_height_ = 0;
    std::unique_ptr<gf::PaintFramebuffer> fixed_frame_, shelf_frame_, box_frame_;
    bool fixed_drawn_ = false;
    gf::Rect fixed_stale_{};         // logical area of the fixed layer to paint again
    std::vector<SceneLayer> shelf_layers_, box_layers_;
    std::vector<ShelfBox::Look> box_looks_;
    std::uint64_t scene_arrangement_ = 0;
    int scene_offset_ = 0;           // the scroll of the last frame, in device pixels
    SceneRect owed_damage_{};
    SceneFrames frames_;
    void on_attached_to_window() override;
    void on_detaching_from_window(gf::SurfaceRoot& window) noexcept override;
    void tick();
    void request_animation();
    void focused_box(Entry entry);
};
} // namespace games
