#include "shelf.hpp"
#include "gui_forms/window.hpp"
#include "help_content.hpp"
#include "presentation.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../new-games/kit/png_writer.hpp"
#include <span>
#include "stable_ids.hpp"
namespace games {
namespace {
constexpr gf::Color rgb(int r, int g, int b, int a = 255) {
    return gf::Color::rgba(static_cast<unsigned char>(r), static_cast<unsigned char>(g),
                           static_cast<unsigned char>(b), static_cast<unsigned char>(a));
}
constexpr double kLiftRoom = 22; // above a box: how far it lifts, and its top face
constexpr double kTravel = 16;
constexpr double kAspect = 1.38; // box height / width, like a big-box game
constexpr double kTagRoom = 24;  // below a shelf: its category's tag
constexpr gf::Color gold = rgb(255, 210, 122);
std::string upper(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
// A plank seen slightly from above, the boxes standing on it at `y`: its top runs back
// behind them, its front edge catches the light, and it throws a soft shadow down the
// wall. Grained in oak once the wood is made.
void paint_plank(gf::Painter& p, double x, double y, double w, const ShelfWood* wood) {
    const double top = y - 3, front = y + 5, thick = 12;
    const gf::GradientStop drop[] = {{0, rgb(8, 4, 2, 150)}, {.35, rgb(8, 4, 2, 70)}, {1, rgb(8, 4, 2, 0)}};
    const gf::Rect below{x - 4, front + thick, w + 8, 20};
    p.fill_linear_gradient(below, {x, below.y}, {x, below.y + below.height}, drop);
    const gf::Rect upper{x, top, w, front - top};
    const gf::Rect face{x, front, w, thick};
    if (wood != nullptr && (*wood).ready()) {
        const gf::Size tile{ShelfWood::plank_w, ShelfWood::plank_h};
        p.fill_image_pattern((*wood).plank, (*wood).plank_pixels, upper, tile);
        p.fill_image_pattern((*wood).plank, (*wood).plank_pixels, face, tile);
    } else {
        p.fill_rect(upper, rgb(160, 110, 66));
        p.fill_rect(face, rgb(112, 70, 38));
    }
    // The top darkens toward the wall, in the boxes' shade; the front falls away below.
    const gf::GradientStop back[] = {{0, rgb(20, 10, 4, 150)}, {.6, rgb(20, 10, 4, 30)}, {1, rgb(255, 232, 196, 40)}};
    p.fill_linear_gradient(upper, {x, upper.y}, {x, upper.y + upper.height}, back);
    const gf::GradientStop fall[] = {{0, rgb(255, 236, 204, 36)}, {.4, rgb(0, 0, 0, 0)}, {1, rgb(10, 5, 2, 110)}};
    p.fill_linear_gradient(face, {x, face.y}, {x, face.y + face.height}, fall);
    // The rounded nosing: a bright line where top meets front, a dark one under the front.
    p.draw_line({x, front}, {x + w, front}, rgb(238, 196, 146, 190), 1);
    p.draw_line({x, front + 1}, {x + w, front + 1}, rgb(255, 230, 190, 60), 1);
    p.draw_line({x, front + thick}, {x + w, front + thick}, rgb(26, 14, 6), 1);
    // The plank's ends, end grain darker.
    p.fill_rect({x, top, 2, front + thick - top}, rgb(40, 22, 10, 120));
    p.fill_rect({x + w - 2, top, 2, front + thick - top}, rgb(40, 22, 10, 160));
}
// A wooden bookend standing on the plank at `line`, seen as the boxes are: its front in
// the light, its top and right side receding up and to the right.
void paint_bookend(gf::Painter& p, double x, double line, double width, double height, const ShelfWood* wood) {
    const double depth = width * .9, rise = depth * .62;
    const gf::Rect front{x, line - height, width, height};
    p.draw_box_shadow({front.x + depth * .5, front.y - rise, front.width, front.height}, 2, {3, 2}, 5, 0, rgb(0, 0, 0, 150));
    paint_polygon(p,
                  {{front.x + width, front.y}, {front.x + width + depth, front.y - rise},
                   {front.x + width + depth, line - rise}, {front.x + width, line}},
                  rgb(58, 34, 18));
    paint_polygon(p, {{front.x, front.y}, {front.x + depth, front.y - rise}, {front.x + width + depth, front.y - rise},
                      {front.x + width, front.y}},
                  rgb(196, 146, 94));
    if (wood != nullptr && (*wood).ready())
        p.fill_image_pattern((*wood).plank, (*wood).plank_pixels, front, {ShelfWood::plank_w, ShelfWood::plank_h});
    else
        p.fill_rect(front, rgb(150, 100, 58));
    const gf::GradientStop light[] = {{0, rgb(255, 232, 196, 50)}, {.5, rgb(0, 0, 0, 0)}, {1, rgb(10, 5, 2, 90)}};
    p.fill_linear_gradient(front, {front.x, front.y}, {front.x, line}, light);
    p.draw_line({front.x, front.y + .5}, {front.x + width, front.y + .5}, rgb(255, 228, 186, 150), 1);
    p.draw_line({front.x + .5, front.y}, {front.x + .5, line}, rgb(255, 228, 186, 60), 1);
    p.draw_line({front.x + width - .5, front.y}, {front.x + width - .5, line}, rgb(26, 14, 6, 160), 1);
}
// A category's name on a card tag fixed to the plank's front edge, under the first box.
void paint_tag(gf::Painter& p, TextSprites& sprites, const std::string& name, double x, double line) {
    const SpriteSpec text{upper(name), Face::condensed, true, 13, rgb(66, 40, 20)};
    const gf::Size size = sprites.measure(text);
    const gf::Rect card{x + 4, line + 4, size.width + 18, size.height + 6};
    p.draw_box_shadow(card, 2, {0, 2}, 5, 0, rgb(0, 0, 0, 160));
    fill_vertical(p, card, rgb(248, 240, 218), rgb(226, 210, 176));
    p.stroke_rect(card, rgb(120, 86, 46, 210), 1);
    sprites.draw(p, text, {card.x + 9, card.y + 3});
}
} // namespace

ShelfBox::ShelfBox(gf::StableId id, Entry entry, TextSprites& sprites)
    : Button(std::move(id), entry_info(entry).title), entry_(entry), sprites_(sprites) {
    use_mnemonic = false;
    accessible_name = std::string(entry_info(entry).title) + ". " + entry_info(entry).blurb;
}
void ShelfBox::on_focus_changed(bool has_focus) {
    gf::Button::on_focus_changed(has_focus);
    if (has_focus && focused)
        focused(entry_);
    // The keyboard's cue comes or goes: the scene draws the box again.
    if (drawn_by_scene && wake)
        wake();
}
void ShelfBox::wake_if_changed(bool was) {
    // A leave reaches only the box itself, so the shelf's frames start here.
    if (hot() != was && wake)
        wake();
}
void ShelfBox::on_mouse_down(gf::MouseEventArgs& arguments) {
    const bool was = hot();
    gf::Button::on_mouse_down(arguments);
    wake_if_changed(was);
}
void ShelfBox::on_mouse_up(gf::MouseEventArgs& arguments) {
    const bool was = hot();
    gf::Button::on_mouse_up(arguments);
    wake_if_changed(was);
}
void ShelfBox::on_mouse_move(gf::MouseEventArgs& arguments) {
    const bool was = hot();
    gf::Button::on_mouse_move(arguments);
    wake_if_changed(was);
}
void ShelfBox::on_mouse_enter() {
    const bool was = hot();
    gf::Button::on_mouse_enter();
    wake_if_changed(was);
}
void ShelfBox::on_mouse_leave() {
    const bool was = hot();
    gf::Button::on_mouse_leave();
    wake_if_changed(was);
}
void ShelfBox::forget_pointer() {
    if (!hovered_visual())
        return;
    gf::Button::on_mouse_leave();
    // The shelf is going away, so there are no frames to settle in: settle now.
    lift_ = selected.read() && focus_cue_visible() ? 1.0 : 0.0;
    if (!drawn_by_scene)
        invalidate(gf::Dirty::paint);
}
bool ShelfBox::step(double dt, bool reduced) {
    // The game last open stays marked by its gold rim; it stands up off the shelf only while
    // the keys are moving the selection, or under the pointer.
    const double target = selected.read() && focus_cue_visible() ? 1.0 : hot() ? .55 : 0.0;
    const double next = reduced ? target : lift_ + (target - lift_) * std::min(1.0, dt * 13);
    const bool moving = std::abs(next - target) > .002;
    if (std::abs(next - lift_) > 1e-4) {
        lift_ = moving ? next : target;
        if (!drawn_by_scene)
            invalidate(gf::Dirty::paint);
    }
    return moving;
}
gf::Insets ShelfBox::visual_outsets() const noexcept {
    // The glow (blur 14, spread 2) and the softest shadow (blur 11, offset 5 by 7),
    // whose tail below the box still shows at 24.
    constexpr double reach = 32;
    return {reach, reach, reach, reach};
}
ShelfBox::Look ShelfBox::look() const {
    return {lift_, selected.read(), focus_cue_visible(), visual_outsets()};
}
void ShelfBox::on_paint(gf::Painter& p, gf::Rect) {
    if (drawn_by_scene)
        return;
    const gf::Rect b = client_rectangle();
    paint_box(p, {b.width, b.height});
}
void ShelfBox::paint_box(gf::Painter& p, gf::Size box_size) const {
    const EntryInfo& info = entry_info(entry_);
    const gf::Rect b{0, 0, box_size.width, box_size.height};
    const double h = b.height - kLiftRoom, depth = std::max(4.0, b.width * .07);
    // Seen from a little above and to the left, as the planks are: the top and the right
    // side recede up and to the right.
    const double rise = std::min(kLiftRoom - kTravel, depth * .62);
    const double y0 = kLiftRoom - kTravel + kTravel * (1 - lift_);
    const gf::Rect c{0, y0, b.width - depth, h};
    // Shadow falls onto the wall behind; it softens as the box comes forward.
    p.draw_box_shadow({c.x + depth * .5, c.y - rise, c.width, c.height}, 2, {3 + lift_ * 2, 2 + lift_ * 5},
                      5 + lift_ * 6, 0, rgb(0, 0, 0, 150));
    if (selected.read())
        p.draw_box_shadow(c, 3, {0, 0}, 14, 2, with_alpha(gold, 150));
    // Right side, in shade, darker toward the back.
    paint_polygon(p,
                  {{c.x + c.width, c.y},
                   {c.x + c.width + depth, c.y - rise},
                   {c.x + c.width + depth, c.y + c.height - rise},
                   {c.x + c.width, c.y + c.height}},
                  mix_color(info.cover_bottom, rgb(0, 0, 0), .42));
    p.draw_line({c.x + c.width + .5, c.y}, {c.x + c.width + .5, c.y + c.height}, rgb(0, 0, 0, 90), 1);
    // Top, in the light from above.
    paint_polygon(p,
                  {{c.x, c.y}, {c.x + depth, c.y - rise}, {c.x + c.width + depth, c.y - rise}, {c.x + c.width, c.y}},
                  mix_color(info.cover_top, rgb(255, 255, 255), .22));
    p.draw_line({c.x + depth, c.y - rise}, {c.x + c.width + depth, c.y - rise}, rgb(255, 255, 255, 90), 1);
    p.draw_line({c.x + c.width, c.y}, {c.x + c.width + depth, c.y - rise}, with_alpha(info.accent, 110), 1);
    p.save();
    p.clip_rect(c);
    fill_vertical(p, c, info.cover_top, info.cover_bottom);
    // A soft glow behind the emblem, like studio lighting on box art.
    const double emblem = std::min(c.width * .62, c.height * .42);
    const gf::Point center{c.x + c.width * .5, c.y + c.height * .42};
    const gf::GradientStop glow[] = {{0, with_alpha(info.accent, 110)},
                                     {1, with_alpha(info.accent, 0)}};
    p.fill_radial_gradient({center.x - emblem, center.y - emblem, emblem * 2, emblem * 2}, center,
                           {emblem * .95, emblem * .95}, glow);
    paint_entry_emblem(p, {center.x - emblem * .5, center.y - emblem * .5, emblem, emblem}, entry_);
    // Title, condensed and uppercase, on a dark scrim so every cover reads.
    const double title_y = c.y + c.height * .7;
    p.fill_rect({c.x, title_y - 2, c.width, c.height * .3 + 2}, rgb(0, 0, 0, 70));
    double size = std::clamp(c.width * .17, 10.0, 22.0);
    std::string title = upper(info.title);
    SpriteSpec t{title, Face::condensed, true, size, rgb(255, 255, 255)};
    gf::Size ts = sprites_.measure(t);
    while (ts.width > c.width - 8 && size > 9) {
        size -= 1;
        t.size = size;
        ts = sprites_.measure(t);
    }
    sprites_.draw(p, t, {c.x + (c.width - ts.width) * .5, title_y});
    SpriteSpec k{upper(info.kind), Face::condensed, false, std::clamp(size * .62, 8.0, 13.0),
                 info.accent};
    gf::Size ks = sprites_.measure(k);
    if (ks.width <= c.width - 6)
        sprites_.draw(p, k, {c.x + (c.width - ks.width) * .5, title_y + ts.height * .92});
    p.fill_rect({c.x, c.y + c.height - 4, c.width, 4}, info.accent);
    // Gloss sheen across the shrink-wrap.
    const gf::GradientStop sheen[] = {{0, rgb(255, 255, 255, 70)},
                                      {.42, rgb(255, 255, 255, 12)},
                                      {.43, rgb(255, 255, 255, 0)},
                                      {1, rgb(255, 255, 255, 0)}};
    p.fill_linear_gradient(c, {c.x, c.y}, {c.x + c.width, c.y + c.height}, sheen);
    p.restore();
    p.draw_line({c.x + .5, c.y}, {c.x + .5, c.y + c.height}, rgb(255, 255, 255, 70), 1);
    p.stroke_rect(c, selected.read() ? gold : rgb(0, 0, 0, 160), selected.read() ? 2 : 1);
    if (focus_cue_visible() && !selected.read())
        p.stroke_rect({c.x - 3, c.y - 3, c.width + 6, c.height + 6}, with_alpha(gold, 200), 1);
}

namespace {
// A title as the shelf files it: without a leading "The", ignoring case.
std::string filed_as(const char* title) {
    std::string s = title;
    if (s.rfind("The ", 0) == 0)
        s = s.substr(4);
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// The shelf's order: by category, then by title.
bool shelved_before(Entry a, Entry b) {
    const EntryInfo& x = entry_info(a);
    const EntryInfo& y = entry_info(b);
    if (x.category != y.category)
        return x.category < y.category;
    return filed_as(x.title) < filed_as(y.title);
}
} // namespace
ShelfArrow::ShelfArrow(gf::StableId id, bool up) : ShelfArrowControl(std::move(id)) {
    accessible_name = up ? "Move the shelves up" : "Move the shelves down";
    // The keyboard already moves through the shelves; the arrows are for the pointer.
    focusable = false;
    // The look clips each layer to the outline pointing this way.
    classes = std::vector<std::string>{up ? "up" : "down"};
    gf::on(raised(), *this, &ShelfArrow::on_raised);
}
bool ShelfArrow::perform_click() {
    return perform("click");
}
void ShelfArrow::on_raised(const gf::CompositeEvent& event) {
    if (event.name == "clicked")
        clicked_.emit(*this);
}
ShelfRows::ShelfRows(gf::StableId id) : Control(std::move(id)) {
    focusable = false;
    accessible_name = "Game shelves";
}
void ShelfRows::add_arrows() {
    up_ = gf::make_control<ShelfArrow>(gf::StableId("shelf.rows.up"), true);
    down_ = gf::make_control<ShelfArrow>(gf::StableId("shelf.rows.down"), false);
    gf::on((*up_).clicked(), *this, &ShelfRows::scroll_shelves, -1);
    gf::on((*down_).clicked(), *this, &ShelfRows::scroll_shelves, 1);
}
void ShelfRows::add_box(const std::shared_ptr<ShelfBox>& box) {
    boxes_.push_back(box);
    add_child(box);
}
void ShelfRows::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    place({bounds.width, bounds.height});
}
void ShelfRows::place(gf::Size bounds) {
    if (was_placed_ && bounds.width == placed_.width && bounds.height == placed_.height)
        return;
    was_placed_ = true;
    placed_ = bounds;
    // The boxes keep the shelf's own sizes and columns (as wide as when it had a native
    // scroll bar); the arrows hover in the room left over at the right.
    const double width = std::max(1.0, bounds.width - 24);
    const double margin = 14;
    const double gap = 18;
    const double available = std::max(1.0, width - margin * 2);
    const double preferred = std::clamp((bounds.height - kLiftRoom - 26) / kAspect,
                                      112.0, 150.0);
    columns_ = std::max(1, static_cast<int>((available + gap) / (preferred + gap)));
    columns_ = std::min(columns_, std::max(1, static_cast<int>(boxes_.size())));
    double box_width = std::clamp((available - gap * (columns_ - 1)) / columns_, 112.0, preferred);
    // The arrows need a column of their own at the right: at a width where the boxes
    // would fill the row to the edge, a column gives way to them.
    constexpr double arrows = 72;
    while (columns_ > 1 && bounds.width - (margin + 6 + columns_ * box_width + (columns_ - 1) * gap) < arrows) {
        --columns_;
        box_width = std::clamp((available - gap * (columns_ - 1)) / columns_, 112.0, preferred);
    }
    const double box_height = box_width * kAspect + kLiftRoom;
    pitch_ = box_height + 26;
    slots_.clear();
    slot_shelves_.clear();
    shelf_lines_.clear();
    bookends_.clear();
    tags_.clear();
    // Rows start at the left so the spare width gathers at the right, for the arrows.
    const double full_row = columns_ * box_width + (columns_ - 1) * gap;
    const double left = std::max(margin, std::min((width - full_row) * .5, margin + 6));
    const double right = left + full_row + .5;
    // A bookend between two categories: narrow, a little nearer each box than a gap.
    constexpr double bookend = 16, beside = 10;
    double x = left, y = 8;
    int shelf = 0, category = -1;
    bool empty = true;
    const double face_height = box_width * kAspect;
    for (const std::shared_ptr<ShelfBox>& box : boxes_) {
        const int next = entry_info((*box).entry()).category;
        if (next != category && !empty) {
            // A new category on the same shelf stands past a bookend, if there is room.
            const double start = x - gap + beside;
            if (start + bookend + beside + box_width <= right) {
                bookends_.push_back({start, y + box_height, face_height * .58, static_cast<std::size_t>(shelf)});
                x = start + bookend + beside;
            } else {
                x = right + 1;
            }
        }
        if (!empty && x + box_width > right) {
            shelf_lines_.push_back(y + box_height);
            y += pitch_;
            x = left;
            ++shelf;
        }
        if (next != category)
            tags_.push_back({next, x, y + box_height, static_cast<std::size_t>(shelf)});
        category = next;
        slots_.push_back({x, y, box_width, box_height});
        slot_shelves_.push_back(shelf);
        x += box_width + gap;
        empty = false;
    }
    if (!empty) {
        shelf_lines_.push_back(y + box_height);
        y += pitch_;
    }
    content_ = y;
    // Half as large again as the game bar's buttons and a button's height apart, as far
    // as the spare width at the right and the shelves' height allow.
    double row_right = 0;
    for (const gf::Rect& slot : slots_)
        row_right = std::max(row_right, slot.x + slot.width);
    const double room = std::max(1.0, bounds.width - row_right - 6);
    const double scale = std::clamp(std::min({(bounds.height - 16) / (62 * 3), room / 64, 1.5}), .6, 1.5);
    const double arrow_width = 64 * scale, arrow_height = 62 * scale, arrow_gap = arrow_height;
    const double arrow_x = row_right + (bounds.width - row_right - arrow_width) * .5;
    const double arrow_y = (bounds.height - arrow_height * 2 - arrow_gap) * .5;
    up_slot_ = {arrow_x, arrow_y, arrow_width, arrow_height};
    down_slot_ = {arrow_x, arrow_y + arrow_height + arrow_gap, arrow_width, arrow_height};
    offset_ = std::clamp(offset_, 0.0, limit());
    target_ = std::clamp(target_, 0.0, limit());
    ++arrangement_;
    arrange_boxes();
}
double ShelfRows::limit() const {
    // The placed height: the shelf places the rows before their own arrangement.
    return std::max(0.0, content_ - placed_.height);
}
void ShelfRows::arrange_boxes() {
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        gf::Rect slot = slots_[index];
        slot.y -= offset_;
        set_child_layout(boxes_[index], slot);
    }
    // An arrow dims when its end is reached (judged by where the glide is going, so it
    // does not flicker during one).
    if (up_) {
        (*up_).enabled = target_ > .5;
        (*down_).enabled = target_ < limit() - .5;
    }
    if (!drawn_by_scene)
        invalidate(gf::Dirty::paint);
    else if (wake)
        wake();
}
void ShelfRows::jump_to(double offset) {
    offset = std::clamp(offset, 0.0, limit());
    if (offset == offset_ && offset == target_)
        return;
    offset_ = target_ = offset;
    arrange_boxes();
}
void ShelfRows::scroll_shelves(int shelves) {
    // Whole shelves: from wherever the wheel left it, the next plank lines up at the top.
    const double shelf = shelves < 0 ? std::ceil(target_ / pitch_ - .01) : std::floor(target_ / pitch_ + .01);
    target_ = std::clamp((shelf + shelves) * pitch_, 0.0, limit());
    arrange_boxes();
    if (wake)
        wake();
}
bool ShelfRows::step(double dt, bool reduced) {
    if (offset_ == target_)
        return false;
    const double next = offset_ + (target_ - offset_) * std::min(1.0, dt * 14);
    offset_ = reduced || std::abs(target_ - next) < .5 ? target_ : next;
    // Drawn by the scene, the boxes (hit targets only) take their places when the glide
    // settles; the scene lays the shelves at the scroll every frame.
    if (!drawn_by_scene || offset_ == target_)
        arrange_boxes();
    return offset_ != target_;
}
void ShelfRows::wheel(gf::PointerEvent& event) {
    if (event.action != gf::PointerAction::wheel || event.handled || !scrollable())
        return;
    // Trackpad points move the shelves at once, under the finger. Wheel lines glide: each
    // notch moves the glide's target 48 points on from where it was going, and step()
    // eases the shelves there frame by frame (a notch used to jump 48 points in one frame).
    if (event.wheel_unit == gf::WheelDeltaUnit::pixels) {
        const double before = offset_;
        jump_to(offset_ - event.wheel_delta.y);
        event.handled = offset_ != before;
        return;
    }
    const double before = target_;
    target_ = std::clamp(target_ - event.wheel_delta.y * 48, 0.0, limit());
    event.handled = target_ != before;
    if (event.handled) {
        arrange_boxes();
        if (wake)
            wake();
    }
}
void ShelfRows::on_mouse_wheel(gf::MouseEventArgs& arguments) {
    gf::PointerEvent event = gf::pointer_event_of(arguments);
    wheel(event);
    arguments.handled = event.handled;
    gf::Control::on_mouse_wheel(arguments);
}
void ShelfRows::on_pointer_bubble(gf::PointerEvent& event) {
    wheel(event);
}
int ShelfRows::position_of(Entry entry) const {
    for (std::size_t i = 0; i < boxes_.size(); ++i)
        if ((*boxes_[i]).entry() == entry)
            return static_cast<int>(i);
    return -1;
}
Entry ShelfRows::entry_at(int position) const {
    return (*boxes_[static_cast<std::size_t>(std::clamp(position, 0, count() - 1))]).entry();
}
int ShelfRows::vertical(int position, int shelves) const {
    if (position < 0 || static_cast<std::size_t>(position) >= slots_.size())
        return position;
    const int last = slot_shelves_.back();
    const int shelf = std::clamp(slot_shelves_[static_cast<std::size_t>(position)] + shelves, 0, last);
    if (shelf == slot_shelves_[static_cast<std::size_t>(position)])
        return shelves < 0 ? 0 : count() - 1;
    // The box on that shelf nearest across.
    const double across = slots_[static_cast<std::size_t>(position)].x + slots_[static_cast<std::size_t>(position)].width * .5;
    int best = position;
    double nearest = 1e18;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slot_shelves_[i] != shelf)
            continue;
        const double d = std::abs(slots_[i].x + slots_[i].width * .5 - across);
        if (d < nearest) {
            nearest = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}
void ShelfRows::reveal(Entry entry) {
    const int index = position_of(entry);
    if (index < 0 || static_cast<std::size_t>(index) >= slots_.size())
        return;
    const gf::Rect slot = slots_[static_cast<std::size_t>(index)];
    const double height = client_rectangle().height;
    if (height <= 0)
        return;
    double y = offset_;
    // Keep the margin above a revealed box, so the top row reveals the shelf's top.
    if (slot.height > height || slot.y < y)
        y = slot.y - 8;
    else if (slot.bottom() + kTagRoom > y + height)
        y = slot.bottom() + kTagRoom - height;
    jump_to(y);
}
int ShelfRows::page_rows() const {
    return std::max(1, static_cast<int>(client_rectangle().height / pitch_));
}
void ShelfRows::paint_shelf(gf::Painter& p, std::size_t shelf) const {
    const double width = client_rectangle().width;
    paint_plank(p, 10, shelf_lines_[shelf], width - 20, wood);
    for (const Bookend& end : bookends_)
        if (end.shelf == shelf)
            paint_bookend(p, end.x, end.line, 16, end.height, wood);
    if (sprites != nullptr)
        for (const Tag& tag : tags_)
            if (tag.shelf == shelf)
                paint_tag(p, *sprites, category_name(tag.category), tag.x, tag.line);
}
void ShelfRows::on_paint(gf::Painter& p, gf::Rect) {
    if (drawn_by_scene)
        return;
    const gf::Rect view = client_rectangle();
    p.save();
    p.clip_rect(view);
    for (double line : shelf_lines_)
        paint_plank(p, 10, line - offset_, view.width - 20, wood);
    for (const Bookend& end : bookends_)
        paint_bookend(p, end.x, end.line - offset_, 16, end.height, wood);
    if (sprites != nullptr)
        for (const Tag& tag : tags_)
            paint_tag(p, *sprites, category_name(tag.category), tag.x, tag.line - offset_);
    p.restore();
}

void LaunchCurtain::on_paint(gf::Painter& p, gf::Rect) {
    if (progress <= 0)
        return;
    const gf::Rect b = client_rectangle();
    const double t = progress * progress * (3 - 2 * progress);
    const gf::Rect r{from.x + (b.x - from.x) * t, from.y + (b.y - from.y) * t,
                     from.width + (b.width - from.width) * t,
                     from.height + (b.height - from.height) * t};
    const EntryInfo& info = entry_info(entry);
    p.draw_box_shadow(r, 6 * (1 - t), {0, 10 * (1 - t)}, 24, 0,
                      rgb(0, 0, 0, static_cast<int>(160 * (1 - t))));
    fill_vertical(p, r, info.cover_top, info.cover_bottom);
    const double emblem = std::min(r.width, r.height) * (.5 - .2 * t);
    const gf::GradientStop glow[] = {{0, with_alpha(info.accent, 140)},
                                     {1, with_alpha(info.accent, 0)}};
    const gf::Point c{r.x + r.width * .5, r.y + r.height * .45};
    p.fill_radial_gradient(r, c, {emblem * 1.4, emblem * 1.4}, glow);
    paint_entry_emblem(p, {c.x - emblem * .5, c.y - emblem * .5, emblem, emblem}, entry);
}
ShelfView::ShelfView(gf::StableId id, TextSprites& sprites)
    : Control(std::move(id)), sprites_(sprites) {
    focusable = false;
}
void ShelfView::initialize_control_tree() {
    rows_ = gf::make_control<ShelfRows>(gf::StableId("shelf.rows"));
    (*rows_).sprites = &sprites_;
    add_child(rows_);
    for (int i = 0; i < entry_count; ++i) {
        boxes_[i] = gf::make_control<ShelfBox>(games::stable_id("shelf.box." + std::to_string(static_cast<int>(entries[i]))),
                                               entries[i], sprites_);
        (*boxes_[i]).focused = std::bind(&ShelfView::focused_box, this, entries[i]);
        (*boxes_[i]).wake = std::bind_front(&ShelfView::request_animation, this);
        gf::on((*boxes_[i]).clicked(), *this, &ShelfView::launch, entries[i]);
    }
    // On the shelves by category, then by title.
    std::array<Entry, entry_count> shelved = entries;
    std::stable_sort(shelved.begin(), shelved.end(), shelved_before);
    for (Entry entry : shelved)
        (*rows_).add_box(boxes_[static_cast<std::size_t>(entry_index(entry))]);
    (*rows_).add_arrows();
    (*rows_).wake = std::bind_front(&ShelfView::request_animation, this);
    // The scene over the shelves, the arrows over the scene.
    scene_view_ = gf::make_control<ShelfSurface>(gf::StableId("shelf.scene"));
    add_child(scene_view_);
    add_child((*rows_).arrow(true));
    add_child((*rows_).arrow(false));
    for (int i = 0; i < 4; ++i) {
        switches_[i] = make_master_switch("shelf.", i);
        add_child(switches_[i]);
    }
    curtain_ = gf::make_control<LaunchCurtain>(gf::StableId("shelf.curtain"));
    (*curtain_).visible = false;
    add_child(curtain_);
    select(selection_);
}
void ShelfView::bind_masters(SuiteModel& model) {
    bind_master_switches(switches_, model);
}
void ShelfView::launch(Entry entry) {
    if (launching_ || !valid_entry(entry))
        return;
    select(entry);
    (*rows_).reveal(entry);
    if (reduced_ || !timer_) {
        for (const std::shared_ptr<ShelfBox>& box : boxes_)
            (*box).forget_pointer();
        if (open)
            open(entry);
        return;
    }
    request_animation();
    launching_ = true;
    launch_t_ = 0;
    (*curtain_).entry = entry;
    const std::shared_ptr<ShelfBox>& box = boxes_[static_cast<std::size_t>(entry_index(entry))];
    const gf::Rect r = (*box).client_rectangle();
    const gf::Point origin = point_from_window((*box).point_to_window({0, 0}));
    (*curtain_).from = {origin.x, origin.y + 16, r.width * .93, r.height - 16};
    (*curtain_).progress = 0;
    (*curtain_).visible = true;
    last_ = std::chrono::steady_clock::now();
}
void ShelfView::on_attached_to_window() {
    wood_.make(*attached_window());
    wood_scale_ = (*attached_window()).scale();
    (*rows_).wood = &wood_;
    timer_ = std::make_unique<games::PacedFrames>(*this);
    gf::on((*timer_).tick(), *this, &ShelfView::tick);
    last_ = std::chrono::steady_clock::now();
    (*timer_).start();
}
void ShelfView::on_detaching_from_window(gf::SurfaceRoot& window) noexcept {
    if (timer_)
        (*timer_).stop();
    timer_.reset();
    stop_scene();
    try {
        wood_.release(window);
    } catch (...) {
    }
    wood_scale_ = 0;
}
void ShelfView::request_animation() {
    if (!timer_ || !visible.read())
        return;
    // Stopped: the first step after this counts from now, not from the last
    // step before the rest (no fixed 0.1 s step after a rest).
    if (!(*timer_).enabled())
        last_ = std::chrono::steady_clock::now();
    (*timer_).start();
}
void ShelfView::on_pointer_preview(gf::PointerEvent& e) {
    request_animation();
    gf::Control::on_pointer_preview(e);
}
void ShelfView::tick() {
    // The surface whose pacer schedules the next frame.
    (*timer_).set_surface(surface_);
    const std::chrono::steady_clock::time_point now = (*timer_).display_time();
    const double dt = std::clamp(std::chrono::duration<double>(now - last_).count(), 0.0, .1);
    last_ = now;
    if (!visible.read()) {
        if (timer_)
            (*timer_).stop();
        return;
    }
    bool moving = (*rows_).step(dt, reduced_) || launching_;
    // The ticket describes the last box pointed at (or chosen from the keyboard) and stays
    // on it when the pointer moves off to a switch or an arrow.
    Entry shown = shown_;
    for (const std::shared_ptr<ShelfBox>& box : boxes_) {
        moving = (*box).step(dt, reduced_) || moving;
        if ((*box).hot())
            shown = (*box).entry();
    }
    if (shown != shown_) {
        shown_ = shown;
        ticket_changed();
    }
    if (launching_) {
        launch_t_ += dt / .2;
        (*curtain_).progress = std::min(1.0, launch_t_);
        (*curtain_).invalidate(gf::Dirty::paint);
        if (launch_t_ >= 1.0) {
            launching_ = false;
            (*curtain_).visible = false;
            (*curtain_).progress = 0;
            // The shelf hides for the game: no box keeps the pointer it had.
            for (const std::shared_ptr<ShelfBox>& box : boxes_)
                (*box).forget_pointer();
            if (open)
                open((*curtain_).entry);
        }
    }
    // The scene lays its frame after everything has moved.
    moving = scene_frame() || moving;
    if (!moving && timer_)
        (*timer_).stop();
}
void ShelfView::set_reduced(bool reduced) {
    reduced_ = reduced;
    request_animation();
}
void ShelfView::set_progress(Entry entry, bool started) {
    const int index = entry_index(entry);
    if (index < 0)
        return;
    started_[static_cast<std::size_t>(index)] = started;
    if (entry == selection_ || entry == shown_)
        ticket_changed();
}
void ShelfView::select(Entry entry) {
    if (!valid_entry(entry))
        return;
    request_animation();
    selection_ = entry;
    shown_ = entry;
    for (const std::shared_ptr<ShelfBox>& box : boxes_)
        if (box)
            (*box).selected = (*box).entry() == entry;
    ticket_changed();
}
void ShelfView::focus_selection() {
    (*rows_).reveal(selection_);
    if (attached_window())
        static_cast<void>(
            (*attached_window()).request_focus(boxes_[static_cast<std::size_t>(entry_index(selection_))]));
}
void ShelfView::focused_box(Entry entry) {
    select(entry);
    (*rows_).reveal(entry);
}
void ShelfView::on_key_bubble(gf::KeyEvent& e) {
    if (e.handled || e.action != gf::KeyAction::down)
        return;
    using K = gf::PhysicalKey;
    // In the shelves' order: along a shelf, and up and down to the box nearest across.
    const ShelfRows& rows = *rows_;
    const int i = rows.position_of(selection_);
    const int last = rows.count() - 1;
    int next = i;
    if (e.physical_key == K::left)
        next = std::max(0, i - 1);
    else if (e.physical_key == K::right)
        next = std::min(last, i + 1);
    else if (e.physical_key == K::up)
        next = rows.vertical(i, -1);
    else if (e.physical_key == K::down)
        next = rows.vertical(i, 1);
    else if (e.physical_key == K::page_up)
        next = rows.vertical(i, -rows.page_rows());
    else if (e.physical_key == K::page_down)
        next = rows.vertical(i, rows.page_rows());
    else if (e.physical_key == K::home)
        next = 0;
    else if (e.physical_key == K::end)
        next = last;
    else
        return;
    select(rows.entry_at(next));
    focus_selection();
    e.handled = true;
}
gf::Rect ShelfView::help_slot(gf::Size size) {
    const bool compact = size.height < 520 || size.width < 760;
    const double header = compact ? 54 : 76, sw = compact ? 34 : 38;
    return {size.width - (compact ? 10 : 22) - 44, (header - sw) * .5, sw, sw};
}
void ShelfView::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    // The wood is made at the window's scale; a move to another display makes it again.
    if (attached_window() != nullptr && wood_scale_ != 0 && (*attached_window()).scale() != wood_scale_) {
        wood_.make(*attached_window());
        wood_scale_ = (*attached_window()).scale();
    }
    const double w = bounds.width, h = bounds.height;
    const bool compact = h < 520 || w < 760;
    header_ = {0, 0, w, compact ? 54.0 : 76.0};
    const double footer = compact ? 8.0 : 14.0;
    ticket_ = {0, h - footer - (compact ? 74.0 : 96.0), w, compact ? 74.0 : 96.0};
    const double top = header_.height + 4, bottom = ticket_.y - 4;
    rows_area_ = {0, top, w, std::max(1.0, bottom - top)};
    set_child_layout(rows_, rows_area_);
    (*rows_).place({rows_area_.width, rows_area_.height});
    for (const bool up : {true, false}) {
        const gf::Rect slot = (*rows_).arrow_slot(up);
        set_child_layout((*rows_).arrow(up), {rows_area_.x + slot.x, rows_area_.y + slot.y, slot.width, slot.height});
    }
    set_child_layout(scene_view_, {0, 0, w, h});
    fixed_drawn_ = false;
    request_animation();
    set_child_layout(curtain_, {0, 0, w, h});
    const double sw = compact ? 34 : 38;
    for (int i = 0; i < 4; ++i)
        set_child_layout(switches_[i], {w - (4 - i) * (sw + 6) - (compact ? 10 : 22) - 44,
                                        (header_.height - sw) * .5, sw, sw});
}
void ShelfView::on_paint(gf::Painter& p, gf::Rect) {
    // Once the scene is live it draws the wall, the sign and the ticket.
    if (live_ && surface_)
        return;
    paint_fixed(p);
}
void ShelfSurface::on_paint(gf::Painter& p, gf::Rect) {
    if (surface)
        p.draw_live_surface(surface, client_rectangle());
}
void ShelfView::on_pointer_bubble(gf::PointerEvent& e) {
    if (rows_)
        (*rows_).wheel(e);
}
void ShelfView::paint_fixed(gf::Painter& p) const {
    const gf::Rect b = client_rectangle();
    const EntryInfo& chosen = entry_info(shown_);
    // Walnut wall of vertical boards, falling into shade toward the floor, with a warm
    // spotlight from above.
    if (wood_.ready()) {
        p.fill_image_pattern(wood_.wall, wood_.wall_pixels, b, {ShelfWood::wall_w, ShelfWood::wall_h});
        // Boards differ a little in tone.
        for (double x = 0; x < b.width; x += 92)
            if (static_cast<int>(x / 92) % 3 != 1)
                p.fill_rect({x, 0, 92, b.height}, rgb(10, 5, 2, static_cast<int>(x / 92) % 3 == 0 ? 26 : 50));
        const gf::GradientStop shade[] = {{0, rgb(0, 0, 0, 0)}, {1, rgb(8, 4, 2, 120)}};
        p.fill_linear_gradient(b, {0, header_.height}, {0, b.height}, shade);
    } else {
        fill_vertical(p, b, rgb(58, 36, 22), rgb(30, 18, 10));
    }
    for (double x = 0; x < b.width; x += 92) {
        p.draw_line({x, header_.height}, {x, b.height}, rgb(14, 7, 3, 170), 1);
        p.draw_line({x + 1, header_.height}, {x + 1, b.height}, rgb(140, 96, 58, 46), 1);
    }
    const gf::GradientStop spot[] = {{0, rgb(255, 214, 150, 60)}, {1, rgb(255, 214, 150, 0)}};
    p.fill_radial_gradient(b, {b.width * .5, header_.height}, {b.width * .62, b.height * .78},
                           spot);
    // Header sign.
    fill_vertical(p, header_, rgb(28, 17, 10), rgb(16, 9, 5));
    p.draw_line({0, header_.height - 2}, {b.width, header_.height - 2}, rgb(140, 102, 48), 1);
    p.draw_line({0, header_.height - 1}, {b.width, header_.height - 1}, rgb(255, 210, 122, 200), 1);
    const bool compact = header_.height < 70;
    SpriteSpec name{suite_name(), Face::serif, true, compact ? 24.0 : 34.0, rgb(255, 228, 168)};
    gf::Size ns = sprites_.measure(name);
    const double nx = compact ? 16 : 28, ny = (header_.height - ns.height) * .5 - (compact ? 0 : 6);
    // A faint engraved shadow under the lettering.
    sprites_.draw(p, {name.text, name.face, true, name.size, rgb(0, 0, 0, 160)}, {nx + 1, ny + 2});
    sprites_.draw(p, name, {nx, ny});
    if (!compact) {
        SpriteSpec tag{std::to_string(entry_count) + " GAMES  ·  CHOOSE A BOX TO PLAY",
                       Face::condensed, false, 12, rgb(201, 176, 138)};
        sprites_.draw(p, tag, {nx + 2, ny + ns.height - 2});
    } else {
        SpriteSpec tag{std::to_string(entry_count) + " GAMES", Face::condensed, false, 12, rgb(201,176,138)};
        sprites_.draw(p,tag,{nx+ns.width+16,ny+6});
    }
    // Ticket for the chosen box: cream card stock with a perforated edge.
    const double inset = compact ? 10 : 20;
    gf::Rect t{inset, ticket_.y + 8, b.width - inset * 2, ticket_.height - 16};
    p.draw_box_shadow(t, 4, {0, 3}, 8, 0, rgb(0, 0, 0, 140));
    fill_vertical(p, t, rgb(247, 238, 214), rgb(232, 218, 186));
    p.stroke_rect(t, rgb(120, 86, 46), 1);
    p.draw_line({t.x + 4, t.y + 4}, {t.x + t.width - 4, t.y + 4}, rgb(160, 120, 70, 90), 1);
    for (double y = t.y + 8; y < t.y + t.height - 4; y += 10)
        p.fill_rounded_rect({t.x - 3, y, 6, 6}, 3, rgb(40, 24, 14));
    const double em = t.height - 18;
    gf::Rect swatch{t.x + 16, t.y + 9, em * .78, em};
    fill_vertical(p, swatch, chosen.cover_top, chosen.cover_bottom);
    p.stroke_rect(swatch, rgb(60, 40, 20), 1);
    paint_entry_emblem(
        p,
        {swatch.x + 3, swatch.y + (em - swatch.width + 6) * .5, swatch.width - 6, swatch.width - 6},
        shown_);
    const double tx = swatch.x + swatch.width + 16;
    const double text_right = b.width - inset - 16;
    SpriteSpec title{chosen.title, Face::serif, true, compact ? 19.0 : 25.0, rgb(52, 30, 14)};
    gf::Size ts = sprites_.measure(title);
    double ty = t.y + (compact ? 7 : 10);
    sprites_.draw(p, title, {tx, ty});
    SpriteSpec kind{upper(chosen.kind), Face::condensed, true, compact ? 11.0 : 13.0,
                    mix_color(chosen.cover_top, rgb(0, 0, 0), .2)};
    const double kx = tx + ts.width + 12;
    if (kx + 120 < text_right)
        sprites_.draw(p, kind, {kx, ty + ts.height - (compact ? 15 : 18)});
    gf::FontSpec body{gf::FontRole::content, compact ? 12.0 : 14.0, 400, false};
    std::string blurb = chosen.blurb;
    while (blurb.size() > 8 && p.measure_text_utf8(blurb, body).width > text_right - tx) {
        std::size_t cut = blurb.rfind(' ', blurb.size() - 2);
        blurb = blurb.substr(0, cut == std::string::npos ? blurb.size() - 4 : cut) + "…";
    }
    p.draw_text_utf8({tx, ty + ts.height + (compact ? 12 : 17)}, blurb, body, rgb(92, 70, 48));
    if (!compact)
        p.draw_text_utf8({tx, t.y + t.height - 8},
                         started_[static_cast<std::size_t>(entry_index(shown_))]
                             ? "Game in progress. Click the box to pick up where you left off."
                             : "Click a box to play.",
                         {gf::FontRole::content, 11, 400, false}, rgb(140, 116, 86));
}
void ShelfView::ticket_changed() {
    if (!live_)
        invalidate(gf::Dirty::paint);
    // The ticket and its shadow, to the foot of the shelf.
    const gf::Rect b = client_rectangle();
    fixed_stale_ = {0, std::max(0.0, ticket_.y - 2), b.width, std::max(0.0, b.height - ticket_.y + 2)};
    request_animation();
}
void ShelfView::lettering_changed() {
    fixed_drawn_ = false;
    forget_layers();
    request_animation();
}
void ShelfView::on_visible_changed() {
    gf::Control::on_visible_changed();
    request_animation();
}
void ShelfView::forget_layers() {
    shelf_layers_.clear();
    box_layers_.clear();
    box_looks_.clear();
}
void ShelfView::stop_scene() noexcept {
    if (surface_) {
        try {
            if (gf::Window* window = attached_window())
                static_cast<void>((*window).withdraw_live_surface_presentation(scene_view_, surface_));
        } catch (...) {
        }
    }
    surface_.reset();
    if (scene_view_)
        (*scene_view_).surface.reset();
    direct_ = live_ = owed_ = false;
    fixed_frame_.reset();
    shelf_frame_.reset();
    box_frame_.reset();
    fixed_drawn_ = false;
    forget_layers();
    scene_scale_ = 0;
    device_width_ = device_height_ = 0;
    owed_damage_ = {};
    if (rows_)
        (*rows_).drawn_by_scene = false;
    for (const std::shared_ptr<ShelfBox>& box : boxes_)
        if (box)
            (*box).drawn_by_scene = false;
}
gf::PaintFramebuffer* ShelfView::framebuffer(std::unique_ptr<gf::PaintFramebuffer>& held, int width, int height) {
    if (held && static_cast<int>((*held).width()) == width && static_cast<int>((*held).height()) == height)
        return held.get();
    held.reset();
    gf::Window* window = attached_window();
    if (window == nullptr || width <= 0 || height <= 0 || scene_scale_ <= 0)
        return nullptr;
    // A quarter of a pixel short, so the raster's ceiling is the size itself.
    const gf::Size logical{(width - .25) / scene_scale_, (height - .25) / scene_scale_};
    held = (*window).create_framebuffer(logical, scene_scale_);
    if (held && (static_cast<int>((*held).width()) != width || static_cast<int>((*held).height()) != height))
        held.reset();
    return held.get();
}
SceneRect ShelfView::shelf_cover(std::size_t shelf) const {
    // The plank with its shadow and tags below the line, the bookends above it.
    const std::vector<gf::Rect>& slots = (*rows_).slots();
    const double height = slots.empty() ? 0.0 : slots.front().height;
    const double line = (*rows_).shelf_line(shelf);
    return device_cover(0, line - height - 8, rows_area_.width, height + 56, scene_scale_);
}
SceneRect ShelfView::box_cover(std::size_t box, gf::Insets outsets) const {
    // The box's slot grown by its outsets, where the window clips the control: its
    // shadow and its glow when chosen reach that far.
    const gf::Rect slot = (*rows_).slots()[box];
    return device_cover(slot.x - outsets.left, slot.y - outsets.top, slot.width + outsets.left + outsets.right,
                        slot.height + outsets.top + outsets.bottom, scene_scale_);
}
// The frame check probe's helpers, defined below with the probe.
namespace {
bool shelf_frame_check_on();
void check_canvas_settled(std::span<const std::byte> pixels, const char* what);
} // namespace
bool ShelfView::draw_layer(std::unique_ptr<gf::PaintFramebuffer>& held, SceneLayer& layer, SceneRect cover,
                           SceneLayerKind kind, std::size_t index) {
    const int width = cover.x1 - cover.x0, height = cover.y1 - cover.y0;
    gf::Window* window = attached_window();
    gf::PaintFramebuffer* frame = framebuffer(held, width, height);
    layer.drawn = false;
    if (window == nullptr || frame == nullptr)
        return false;
    const gf::Rect whole{0, 0, width / scene_scale_, height / scene_scale_};
    if (!(*frame).begin((*window).image_resources(), whole))
        return false;
    // The framebuffer is kept for the next layer of its size: cleared to transparent
    // (its pixels exist once a frame has begun).
    const std::span<std::byte> clear = (*frame).pixels();
    if (clear.data() == nullptr) {
        (*frame).end();
        return false;
    }
    std::fill(clear.begin(), clear.end(), std::byte{0});
    gf::Painter& p = (*frame).painter();
    // The cover starts at a whole device pixel of the shelves' content; the part keeps
    // its own place inside it, fractions and all, as it had on the window.
    const gf::Point origin{-cover.x0 / scene_scale_, -cover.y0 / scene_scale_};
    p.save();
    if (kind == SceneLayerKind::shelf) {
        p.translate(origin);
        (*rows_).paint_shelf(p, index);
    } else {
        const gf::Rect slot = (*rows_).slots()[index];
        p.translate({slot.x + origin.x, slot.y + origin.y});
        (*(*rows_).boxes()[index]).paint_box(p, {slot.width, slot.height});
    }
    p.restore();
    (*frame).end();
    if (shelf_frame_check_on())
        check_canvas_settled((*frame).pixels(), kind == SceneLayerKind::shelf ? "shelf layer" : "box layer");
    take_layer(layer, (*frame).pixels(), (*frame).row_bytes(), width, height);
    layer.x = cover.x0;
    layer.y = cover.y0;
    return layer.drawn;
}

// ---------------------------------------------------------------- frame check probe
// PLAYSUITE_SHELF_FRAME_CHECK=1 (a diagnostic probe, not for folding): after
// each frame is written, the scene renders a fresh full frame at the same
// offset from the same caches and compares it with the buffer it publishes;
// a mismatch logs the frame, the offset, the buffer's held generation, the
// repair used and the first mismatching rectangle, and the first five write
// both images as PNG into PLAYSUITE_SHELF_FRAME_DIR. Each canvas read is
// checked too: its pixels read twice after end() must agree (a canvas still
// being written when read would not). Off, it costs one cached flag test.
namespace {
bool shelf_frame_check_asked() {
    const char* value = std::getenv("PLAYSUITE_SHELF_FRAME_CHECK");
    return value != nullptr && value[0] == '1';
}
bool shelf_frame_check_on() {
    static const bool on = shelf_frame_check_asked();
    return on;
}
struct ShelfFrameCheck {
    std::uint64_t frames = 0;
    std::uint64_t mismatches = 0;
    std::uint64_t canvas_reads = 0;
    std::uint64_t canvas_unsettled = 0;
};
ShelfFrameCheck& shelf_frame_check() {
    static ShelfFrameCheck check;
    return check;
}
std::uint64_t pixels_checksum(std::span<const std::byte> pixels) {
    std::uint64_t sum = 1469598103934665603ULL;
    for (const std::byte b : pixels)
        sum = (sum ^ static_cast<std::uint64_t>(b)) * 1099511628211ULL;
    return sum;
}
// A canvas's pixels read twice after end(): equal when it finished drawing.
void check_canvas_settled(std::span<const std::byte> pixels, const char* what) {
    ShelfFrameCheck& check = shelf_frame_check();
    ++check.canvas_reads;
    const std::uint64_t first = pixels_checksum(pixels);
    const std::uint64_t second = pixels_checksum(pixels);
    if (first != second) {
        ++check.canvas_unsettled;
        std::fprintf(stderr, "shelf-frame-check: canvas %s still changing after end() (read %llu)\n", what,
                     static_cast<unsigned long long>(check.canvas_reads));
    }
}
void write_scene_png(const std::string& path, const std::uint32_t* pixels, std::size_t stride, int width, int height) {
    std::vector<std::uint8_t> bgra(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);
    for (int y = 0; y < height; ++y)
        std::memcpy(bgra.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4U,
                    pixels + static_cast<std::size_t>(y) * stride, static_cast<std::size_t>(width) * 4U);
    if (!kit::write_png(path, width, height, bgra))
        std::fprintf(stderr, "shelf-frame-check: could not write %s\n", path.c_str());
}
} // namespace

void ShelfView::check_scene_frame(const SceneTarget& published, const std::uint32_t* fixed, std::size_t fixed_stride,
                                  SceneRect rows, int dx, int dy, int offset, std::uint64_t held_generation,
                                  SceneRect repair, SceneRect damage) const {
    ShelfFrameCheck& check = shelf_frame_check();
    ++check.frames;
    const int width = published.width, height = published.height;
    std::vector<std::uint32_t> fresh(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const SceneTarget target{fresh.data(), static_cast<std::size_t>(width), width, height};
    const SceneRect whole{0, 0, width, height};
    copy_area(target, fixed, fixed_stride, whole);
    for (const SceneLayer& layer : shelf_layers_)
        lay_over(target, layer, layer.x + dx, layer.y + dy, rows);
    for (const SceneLayer& layer : box_layers_)
        lay_over(target, layer, layer.x + dx, layer.y + dy, rows);
    SceneRect wrong{};
    std::uint64_t count = 0;
    for (int y = 0; y < height; ++y) {
        const std::uint32_t* a = published.pixels + static_cast<std::size_t>(y) * published.stride;
        const std::uint32_t* b = fresh.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            if (a[x] == b[x])
                continue;
            ++count;
            wrong = wrong.united(SceneRect{x, y, x + 1, y + 1});
        }
    }
    if (count == 0)
        return;
    ++check.mismatches;
    std::fprintf(stderr,
                 "shelf-frame-check: mismatch frame %llu (scene frame %llu) offset %d held_generation %llu "
                 "repair [%d,%d,%d,%d] damage [%d,%d,%d,%d] rows [%d,%d,%d,%d] wrong [%d,%d,%d,%d] pixels %llu; "
                 "canvas reads %llu unsettled %llu\n",
                 static_cast<unsigned long long>(check.frames), static_cast<unsigned long long>(frames_.frame()), offset,
                 static_cast<unsigned long long>(held_generation), repair.x0, repair.y0, repair.x1, repair.y1,
                 damage.x0, damage.y0, damage.x1, damage.y1, rows.x0, rows.y0, rows.x1, rows.y1, wrong.x0, wrong.y0,
                 wrong.x1, wrong.y1, static_cast<unsigned long long>(count),
                 static_cast<unsigned long long>(check.canvas_reads),
                 static_cast<unsigned long long>(check.canvas_unsettled));
    const char* folder = std::getenv("PLAYSUITE_SHELF_FRAME_DIR");
    if (folder == nullptr || check.mismatches > 5U)
        return;
    const std::string stem = std::string(folder) + "/shelf-frame-" + std::to_string(check.frames);
    write_scene_png(stem + "-published.png", published.pixels, published.stride, width, height);
    write_scene_png(stem + "-fresh.png", fresh.data(), static_cast<std::size_t>(width), width, height);
}

bool ShelfView::scene_frame() {
    gf::Window* window = attached_window();
    // Nothing to lay before the rows have placed every box.
    if (window == nullptr || !visible.read() || !wood_.ready() || !rows_ || rows_area_.empty() ||
        (*rows_).slots().size() != (*rows_).boxes().size())
        return false;
    const gf::Rect b = client_rectangle();
    const double scale = (*window).scale();
    const int width = std::max(1, static_cast<int>(std::lround(b.width * scale)));
    const int height = std::max(1, static_cast<int>(std::lround(b.height * scale)));
    const SceneRect whole{0, 0, width, height};
    SceneRect damage{};
    if (!surface_ || scale != scene_scale_ || width != device_width_ || height != device_height_) {
        scene_scale_ = scale;
        device_width_ = width;
        device_height_ = height;
        fixed_frame_.reset();
        shelf_frame_.reset();
        box_frame_.reset();
        fixed_drawn_ = false;
        forget_layers();
        frames_.reset(width, height);
        owed_damage_ = {};
        // Without a framebuffer painter (a headless window) the controls paint the shelf.
        if (framebuffer(fixed_frame_, width, height) == nullptr)
            return false;
        gf::LiveSurfaceDescription description;
        description.width = static_cast<std::uint32_t>(width);
        description.height = static_cast<std::uint32_t>(height);
        description.pixel_format = gf::native_live_surface_pixel_format();
        description.opaque = true;
        if (surface_) {
            // The window shows the old picture, scaled, until a frame at this size comes.
            if (!(*surface_).reconfigure(description)) {
                stop_scene();
                return false;
            }
        } else {
            surface_ = gf::LiveSurface::create(description);
            if (!surface_)
                return false;
            direct_ = (*window).queue_live_surface_presentation(scene_view_, surface_);
        }
        damage = whole;
    }
    if ((*rows_).arrangement() != scene_arrangement_) {
        scene_arrangement_ = (*rows_).arrangement();
        forget_layers();
        damage = whole;
    }
    // The wall, the sign and the ticket: whole after an arrangement, else what changed.
    gf::PaintFramebuffer* fixed = framebuffer(fixed_frame_, width, height);
    if (fixed == nullptr)
        return false;
    if (!fixed_drawn_ || !fixed_stale_.empty()) {
        const gf::Rect area = fixed_drawn_ ? fixed_stale_ : gf::Rect{0, 0, width / scale, height / scale};
        if (!(*fixed).begin((*window).image_resources(), area))
            return false;
        paint_fixed((*fixed).painter());
        (*fixed).end();
        if (shelf_frame_check_on())
            check_canvas_settled((*fixed).pixels(), "fixed");
        damage = damage.united(fixed_drawn_ ? device_cover(area.x, area.y, area.width, area.height, scale) : whole);
        fixed_drawn_ = true;
        fixed_stale_ = {};
    }
    // The shelves' content stands at (dx, dy) of the frame: the rows' place less the scroll.
    const SceneRect rows =
        device_cover(rows_area_.x, rows_area_.y, rows_area_.width, rows_area_.height, scale).intersected(whole);
    const int offset = static_cast<int>(std::lround((*rows_).scroll_offset() * scale));
    if (offset != scene_offset_) {
        scene_offset_ = offset;
        damage = damage.united(rows);
    }
    const int dx = static_cast<int>(std::lround(rows_area_.x * scale));
    const int dy = static_cast<int>(std::lround(rows_area_.y * scale)) - offset;
    // Parts in view are drawn when wanted; parts more than a view away are let go.
    const SceneRect seen = rows.moved(-dx, -dy);
    const int page = seen.y1 - seen.y0;
    const SceneRect nearby{seen.x0 - width, seen.y0 - page, seen.x1 + width, seen.y1 + page};
    shelf_layers_.resize((*rows_).shelf_count());
    for (std::size_t i = 0; i < shelf_layers_.size(); ++i) {
        const SceneRect cover = shelf_cover(i);
        if (!cover.intersected(seen).empty()) {
            if (!shelf_layers_[i].drawn)
                static_cast<void>(draw_layer(shelf_frame_, shelf_layers_[i], cover, SceneLayerKind::shelf, i));
        } else if (shelf_layers_[i].drawn && cover.intersected(nearby).empty()) {
            shelf_layers_[i].forget();
        }
    }
    const std::vector<std::shared_ptr<ShelfBox>>& boxes = (*rows_).boxes();
    box_layers_.resize(boxes.size());
    box_looks_.resize(boxes.size());
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const ShelfBox::Look look = (*boxes[i]).look();
        const SceneRect cover = box_cover(i, look.outsets);
        if (!cover.intersected(seen).empty()) {
            if (!box_layers_[i].drawn || !look.same(box_looks_[i])) {
                if (box_layers_[i].drawn)
                    damage = damage.united(box_layers_[i].bounds().united(cover).moved(dx, dy).intersected(rows));
                static_cast<void>(draw_layer(box_frame_, box_layers_[i], cover, SceneLayerKind::box, i));
                box_looks_[i] = look;
            }
        } else if (box_layers_[i].drawn && cover.intersected(nearby).empty()) {
            box_layers_[i].forget();
        }
    }
    damage = damage.united(owed_damage_);
    if (damage.empty()) {
        owed_ = false;
        return false;
    }
    gf::LiveSurfaceWriteLease lease = (*surface_).try_acquire_write();
    if (!lease || static_cast<int>(lease.width()) != width || static_cast<int>(lease.height()) != height ||
        lease.row_bytes() % 4U != 0U) {
        if (lease)
            lease.abandon();
        // No buffer is free: the frame is laid on the next tick.
        owed_damage_ = damage;
        owed_ = true;
        return true;
    }
    owed_damage_ = {};
    const std::span<std::byte> bytes = lease.pixels();
    const SceneTarget target{reinterpret_cast<std::uint32_t*>(bytes.data()), lease.row_bytes() / 4U, width, height};
    const SceneRect repair = frames_.repair(bytes.data(), damage);
    const std::span<std::byte> fixed_bytes = (*fixed).pixels();
    if (fixed_bytes.data() == nullptr) {
        lease.abandon();
        return false;
    }
    copy_area(target, reinterpret_cast<const std::uint32_t*>(fixed_bytes.data()), (*fixed).row_bytes() / 4U, repair);
    const SceneRect content = repair.intersected(rows);
    if (!content.empty()) {
        for (const SceneLayer& layer : shelf_layers_)
            lay_over(target, layer, layer.x + dx, layer.y + dy, content);
        for (const SceneLayer& layer : box_layers_)
            lay_over(target, layer, layer.x + dx, layer.y + dy, content);
    }
    if (shelf_frame_check_on())
        check_scene_frame(target, reinterpret_cast<const std::uint32_t*>(fixed_bytes.data()), (*fixed).row_bytes() / 4U,
                          rows, dx, dy, offset, lease.held_generation(), repair, damage);
    static_cast<void>(lease.publish(gf::Rect{static_cast<double>(damage.x0), static_cast<double>(damage.y0),
                                             static_cast<double>(damage.x1 - damage.x0),
                                             static_cast<double>(damage.y1 - damage.y0)}));
    frames_.published(bytes.data(), damage);
    owed_ = false;
    if (!live_) {
        // The first frame is out: from here the scene draws the shelf, the controls
        // only take the pointer and the keyboard.
        live_ = true;
        (*rows_).drawn_by_scene = true;
        (*rows_).invalidate(gf::Dirty::paint);
        for (const std::shared_ptr<ShelfBox>& box : boxes) {
            (*box).drawn_by_scene = true;
            (*box).invalidate(gf::Dirty::paint);
        }
        (*scene_view_).surface = surface_;
        (*scene_view_).invalidate(gf::Dirty::paint);
        invalidate(gf::Dirty::paint);
    } else if (!direct_) {
        (*scene_view_).invalidate(gf::Dirty::paint);
    }
    return false;
}
} // namespace games
