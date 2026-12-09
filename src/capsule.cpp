#include "capsule.hpp"
#include <algorithm>
#include <cmath>
#include "stable_ids.hpp"
namespace games {
namespace {
constexpr double kPad = 5, kGap = 4, kButton = 32, kIcon = 34;
constexpr double kMargin = CommandCapsule::shadow_margin;
double ease(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
// The title's size in points (Barlow Condensed Bold, as the hand-drawn lettering had it).
constexpr double kTitleSize = 19;
} // namespace
CommandCapsule::CommandCapsule(gf::StableId id, const CapsuleTitleFamily& title_family)
    : CommandCapsuleControl(std::move(id)), title_face_(title_family) {
    accessible_name = "Game commands";
    set_paint_plane(gf::PaintPlane::overlay);
}
void CommandCapsule::initialize_control_tree() {
    // The document's children (the title label) first, then the face it is drawn in.
    CommandCapsuleControl::initialize_control_tree();
    title_label_ = std::dynamic_pointer_cast<gf::Label>(child("title"));
    if (title_label_)
        (*title_label_).font = stxlib::Optional<gf::FontSpec>::of(title_face_.font(kTitleSize));
    back_ = gf::make_control<SuiteButton>(gf::StableId("capsule.back"), "", GlossTone::smoke);
    (*back_).set_glyph(Glyph::back);
    (*back_).set_radius(SuiteButton::round);
    (*back_).accessible_name = "Back to the shelf";
    add_child(back_);
    more_ = gf::make_control<SuiteButton>(gf::StableId("capsule.more"), "", GlossTone::smoke);
    (*more_).set_glyph(Glyph::more);
    (*more_).set_radius(SuiteButton::round);
    (*more_).accessible_name = "Keep the commands open";
    add_child(more_);
    for (int i = 0; i < 4; ++i) {
        switches_[i] = make_master_switch("capsule.", i);
        add_child(switches_[i]);
    }
    gf::on((*back_).clicked(), *this, &CommandCapsule::on_back);
    gf::on((*more_).clicked(), *this, &CommandCapsule::on_more);
}
void CommandCapsule::bind_masters(SuiteModel& model) {
    bind_master_switches(switches_, model);
}
void CommandCapsule::on_back() {
    if (back)
        back();
}
void CommandCapsule::on_more() {
    pinned_ = !pinned_;
    (*more_).set_checked(pinned_);
    if (!pinned_)
        idle_ = .3;
}
void CommandCapsule::on_command(int index) {
    if (command && index < static_cast<int>(commands_.size())) {
        const std::string id = commands_[static_cast<std::size_t>(index)].id;
        command(id);
    }
}
void CommandCapsule::set_game(std::string title, std::vector<GameCommand> commands) {
    // The same buttons (ids, kinds and tones) are kept: a changed label (Pause turning to
    // Resume), enabled or checked state is written on the button, and only a relabelled
    // capsule is laid out again, alone. Only a different set of commands rebuilds them.
    bool same = title == title_ && commands.size() == commands_.size();
    for (std::size_t i = 0; same && i < commands.size(); ++i)
        same = commands[i].id == commands_[i].id && commands[i].primary == commands_[i].primary &&
               commands[i].toggle == commands_[i].toggle;
    if (same) {
        bool relabelled = false;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            SuiteButton& button = *buttons_[i];
            if (commands[i].label != commands_[i].label) {
                button.text = commands[i].label;
                button.accessible_name = commands[i].label;
                relabelled = true;
            }
            if (button.enabled.read() != commands[i].enabled)
                button.enabled = commands[i].enabled;
            button.set_checked(commands[i].checked);
        }
        commands_ = std::move(commands);
        if (relabelled) {
            // A new label changes the slots and the capsule's placement (its size): a
            // layout, which its shell takes as an arrange (the capsule is a boundary).
            layout_slots();
            invalidate(gf::Dirty::layout | gf::Dirty::paint);
        }
        return;
    }
    for (const std::shared_ptr<SuiteButton>& b : buttons_)
        static_cast<void>(remove_child((*b).runtime_id()));
    buttons_.clear();
    title_ = std::move(title);
    write_title(title_);
    commands_ = std::move(commands);
    for (const GameCommand& c : commands_) {
        std::shared_ptr<SuiteButton> b =
            gf::make_control<SuiteButton>(games::stable_id("capsule.cmd." + c.id), c.label,
                                          c.primary ? (c.toggle ? GlossTone::navy : GlossTone::gold)
                                                    : GlossTone::smoke);
        (*b).set_radius(15);
        (*b).font = gf::FontSpec{gf::FontRole::content, 13, 700, false, .2};
        (*b).enabled = c.enabled;
        (*b).set_checked(c.checked);
        (*b).accessible_name = c.label;
        add_child(b);
        gf::on((*b).clicked(), *this, &CommandCapsule::on_command, static_cast<int>(buttons_.size()));
        buttons_.push_back(std::move(b));
    }
    layout_slots();
    invalidate(gf::Dirty::layout | gf::Dirty::paint);
}
void CommandCapsule::set_maximum_width(double width) {
    max_width_ = std::max(200.0, width);
    layout_slots();
}
void CommandCapsule::fold() {
    pinned_ = false;
    (*more_).set_checked(false);
    open_ = 0;
    idle_ = 1;
}
void CommandCapsule::layout_slots() {
    slots_.clear();
    // The title label's own width, measured by GUI.Forms' text engine in its face.
    double title_text = 0;
    if (title_label_) {
        const gf::Size wanted = (*title_label_).measure({max_width_, kButton});
        title_text = wanted.width;
    }
    title_width_ = std::ceil(title_text) + 18;
    double x = kPad, y = kPad, right = 0;

    struct PlaceSlot {
        std::vector<Slot>& slots_;
        double max_width_;
        double& x;
        double& y;
        double& right;
        void operator()(const std::shared_ptr<SuiteButton>& b, double w, bool folded) const {
            if (!folded && x + w + kPad > max_width_ && x > kPad + kIcon + 1) {
                right = std::max(right, x - kGap);
                x = kPad + kIcon + kGap;
                y += kButton + kGap;
            }
            slots_.push_back({b, {kMargin + x, kMargin + y, w, kButton}, folded});
            x += w + kGap;
        }
    };
    PlaceSlot place{slots_, max_width_, x, y, right};
    place(back_, kIcon, true);
    x += title_width_ + kGap;
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (commands_[i].primary)
            place(buttons_[i], (*buttons_[i]).preferred_width(), true);
    place(more_, kIcon, true);
    folded_size_ = {x - kGap + kPad, kButton + 2 * kPad};
    for (std::size_t i = 0; i < commands_.size(); ++i)
        if (!commands_[i].primary)
            place(buttons_[i], (*buttons_[i]).preferred_width(), false);
    x += 8;
    for (const std::shared_ptr<SuiteButton>& s : switches_)
        place(s, kIcon, false);
    right = std::max(right, x - kGap);
    open_size_ = {std::max(folded_size_.width, right + kPad), y + kButton + kPad};
}
gf::Size CommandCapsule::pill_size() const {
    const double t = ease(open_);
    return {std::ceil(folded_size_.width + (open_size_.width - folded_size_.width) * t),
            std::ceil(folded_size_.height + (open_size_.height - folded_size_.height) * t)};
}
gf::Rect CommandCapsule::placement(gf::Rect area) const {
    // While it moves, the envelope: the open pill holds every frame between folded and open.
    const bool moving = open_ > 0.0 && open_ < 1.0;
    const gf::Size pill = moving ? gf::Size{std::ceil(std::max(folded_size_.width, open_size_.width)),
                                            std::ceil(std::max(folded_size_.height, open_size_.height))}
                                 : pill_size();
    const double w = pill.width, h = pill.height;
    // Expansion must not move Back or the primary commands away from a
    // pointer approaching them. Keep the same leading edge in both states.
    return {area.x + 8 - kMargin, area.y + 6 - kMargin, std::ceil(w) + 2 * kMargin,
            std::ceil(h) + 2 * kMargin};
}
CommandCapsule::Step CommandCapsule::step(double dt, bool inside, bool reduced) {
    if (inside || pinned_)
        idle_ = 0;
    else
        idle_ += dt;
    // Opening is immediate on hover; folding waits a moment so passing pointers don't flicker it.
    const double target = inside || pinned_ || (open_ > 0 && idle_ < .45) ? 1.0 : 0.0;
    double next = reduced ? target : open_ + std::clamp(target - open_, -dt * 5.5, dt * 6.5);
    if (std::abs(next - open_) < 1e-6)
        return Step::still;
    // The clamp lands exactly on the target, so the ends are exact.
    const bool was_resting = open_ == 0.0 || open_ == 1.0;
    const bool rests = next == 0.0 || next == 1.0;
    open_ = next;
    return was_resting || rests ? Step::end : Step::frame;
}
bool CommandCapsule::slot_inside(const Slot& slot, gf::Size pill) {
    const bool inside = slot.rect.x + slot.rect.width <= kMargin + pill.width - kPad + .5 &&
                        slot.rect.y + slot.rect.height <= kMargin + pill.height - kPad + .5;
    return inside;
}
std::uint64_t CommandCapsule::reached() const {
    if (slots_.size() > 64)
        return ~std::uint64_t{0};
    const gf::Size pill = pill_size();
    std::uint64_t mask = 0;
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (slot_inside(slots_[i], pill))
            mask |= std::uint64_t{1} << i;
    return mask;
}
gf::Dirty CommandCapsule::frame_marks() const {
    const gf::Dirty drawn = gf::Dirty::paint | gf::Dirty::hit_test;
    const gf::Dirty marks = reached() == reached_ && slots_.size() <= 64 ? drawn : drawn | gf::Dirty::arrange;
    return marks;
}
void CommandCapsule::arrange(gf::Rect bounds) {
    for (const std::shared_ptr<gf::Control>& child : children())
        if ((*child).paint_plane() != gf::PaintPlane::overlay)
            (*child).set_paint_plane(gf::PaintPlane::overlay);
    // The composite lays out its parts (the pill) and its document children; the commands and
    // the title are placed here.
    CommandCapsuleControl::arrange(bounds);
    // The slots do not depend on how far the pill is open: a frame of its
    // motion places the slots it has, and measures nothing (retained mode).
    // A title or command change lays them out where it happens (set_game,
    // set_maximum_width); the end of the motion lays the shell out, and
    // with it the slots, so a font that changed meanwhile is taken there.
    const bool moving = open_ > 0.0 && open_ < 1.0;
    if (!moving || slots_.empty()) layout_slots();
    if (title_label_)
        set_child_layout(title_label_, {kMargin + kPad + kIcon + kGap + 9, kMargin + kPad, title_width_ - 18, kButton});
    // The pill, not the control bounds, decides what shows: a host may crop the shadow margin.
    const gf::Size pill = pill_size();
    for (const Slot& s : slots_) {
        const bool inside = slot_inside(s, pill);
        // Every button stays visible: a change of visibility is a layout input, so showing
        // the folded commands as the pill opens would measure each of them (in a second
        // pass of the end that starts the motion). A slot the pill does not reach is placed
        // with no extent at the pill's inner corner, inside the capsule's bounds: at its own
        // slot it would lie outside the folded capsule, and a visible child there is
        // overflow the window fits (moving the capsule, Back with it). It is out of the
        // tab order and of accessibility; all three are written only on a change, so a
        // settled capsule leaves its buttons untouched between a press and its release.
        set_child_layout(s.button, inside ? s.rect : gf::Rect{kMargin + kPad, kMargin + kPad, 0, 0});
        if ((*s.button).tab_stop.read() != inside)
            (*s.button).tab_stop = inside;
        (*s.button).set_semantics_shown(inside);
    }
    reached_ = reached();
}
bool CommandCapsule::hit_test_local(gf::Point local) const {
    const gf::Size pill = pill_size();
    return local.x >= kMargin && local.y >= kMargin && local.x < kMargin + pill.width &&
           local.y < kMargin + pill.height;
}
} // namespace games
