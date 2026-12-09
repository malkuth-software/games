#include "suite.hpp"
#include "game_module.hpp"
#include "presentation.hpp"
#include <algorithm>
#include <cmath>
namespace games {
namespace {
constexpr gf::Color rgb(int r, int g, int b, int a = 255) {
    return gf::Color::rgba(static_cast<unsigned char>(r), static_cast<unsigned char>(g),
                           static_cast<unsigned char>(b), static_cast<unsigned char>(a));
}
} // namespace
const EntryInfo& entry_info(Entry entry) { return game_descriptor(entry).info; }
const char* suite_name() {
    return "PlaySuite";
}
const char* category_name(int category) {
    static constexpr const char* names[category_count] = {"Cards", "Logic & puzzles", "Matching", "Skill", "Quiet corner"};
    return category >= 0 && category < category_count ? names[category] : "";
}
gf::Color mix_color(gf::Color a, gf::Color b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    struct MixChannel {
        double t;
        unsigned char operator()(unsigned char x, unsigned char y) const {
            return static_cast<unsigned char>(std::lround(x * (1 - t) + y * t));
        }
    };
    MixChannel m{t};
    return gf::Color::rgba(m(a.red, b.red), m(a.green, b.green), m(a.blue, b.blue),
                           m(a.alpha, b.alpha));
}
gf::Color with_alpha(gf::Color c, int alpha) {
    c.alpha = static_cast<unsigned char>(std::clamp(alpha, 0, 255));
    return c;
}
void fill_vertical(gf::Painter& p, gf::Rect r, gf::Color top, gf::Color bottom) {
    const gf::GradientStop stops[] = {{0, top}, {1, bottom}};
    p.fill_linear_gradient(r, {r.x, r.y}, {r.x, r.y + r.height}, stops);
}
gf::Color gloss_ink(GlossTone tone, bool enabled) {
    gf::Color ink = tone == GlossTone::gold    ? rgb(59, 42, 7)
                    : tone == GlossTone::navy  ? rgb(255, 255, 255)
                    : tone == GlossTone::smoke ? rgb(242, 244, 248)
                                               : rgb(23, 43, 83);
    return enabled ? ink : with_alpha(ink, 110);
}
void paint_gloss(gf::Painter& p, gf::Rect r, double radius, GlossTone tone, GlossState s) {
    std::array<gf::Color, 4> c{};
    gf::Color border{};
    switch (tone) {
    case GlossTone::chrome:
        c = {rgb(255, 255, 255), rgb(219, 227, 239), rgb(189, 201, 220), rgb(230, 235, 243)};
        border = rgb(100, 114, 139);
        if (s.hot)
            c = {rgb(255, 255, 255), rgb(238, 243, 255), rgb(215, 227, 255), rgb(255, 255, 255)};
        break;
    case GlossTone::gold:
        c = {rgb(255, 244, 214), rgb(255, 226, 160), rgb(242, 199, 102), rgb(255, 233, 180)};
        border = rgb(138, 106, 34);
        if (s.hot)
            c = {rgb(255, 250, 230), rgb(255, 234, 178), rgb(248, 210, 120), rgb(255, 240, 200)};
        break;
    case GlossTone::navy:
        c = {rgb(90, 127, 214), rgb(42, 78, 168), rgb(23, 52, 127), rgb(58, 95, 189)};
        border = rgb(10, 24, 64);
        if (s.hot)
            c = {rgb(112, 148, 232), rgb(58, 96, 190), rgb(34, 66, 150), rgb(76, 114, 208)};
        break;
    case GlossTone::smoke:
        c = {rgb(88, 100, 128, 235), rgb(58, 68, 92, 235), rgb(40, 48, 68, 235),
             rgb(52, 62, 84, 235)};
        border = rgb(255, 255, 255, 80);
        if (s.hot)
            c = {rgb(112, 126, 158, 245), rgb(76, 88, 116, 245), rgb(54, 64, 88, 245),
                 rgb(70, 82, 108, 245)};
        break;
    }
    if (s.down)
        c = {c[2], c[2], c[1], c[0]};
    if (!s.enabled)
        for (gf::Color& x : c)
            x = mix_color(x, rgb(150, 156, 168, x.alpha), .45);
    if (!s.down && s.enabled)
        p.draw_box_shadow(r, radius, {0, 2}, 2, 0, rgb(10, 18, 40, 70));
    p.save();
    p.clip_rounded_rect(r, radius);
    const gf::GradientStop stops[] = {{0, c[0]}, {.48, c[1]}, {.52, c[2]}, {1, c[3]}};
    p.fill_linear_gradient(r, {r.x, r.y}, {r.x, r.y + r.height}, stops);
    // A bright line a little under a flat top, fading out before the corners. A pill or a
    // circle has none: just under its rim it reads as a second, top-only border, and its
    // gradient already carries the shine.
    const bool rounded_end = radius * 2 >= std::min(r.width, r.height) * .8;
    const double inset = radius * .6 + 2, x0 = r.x + inset, x1 = r.x + r.width - inset;
    if (!rounded_end && x1 - x0 > 4) {
        const gf::Color shine = rgb(255, 255, 255,
                                    tone == GlossTone::smoke ? 40
                                    : s.down                 ? 30
                                                             : 150);
        const double fade = std::min(.25, 10 / (x1 - x0));
        const gf::GradientStop line[] = {{0, rgb(255, 255, 255, 0)},
                                         {fade, shine},
                                         {1 - fade, shine},
                                         {1, rgb(255, 255, 255, 0)}};
        p.fill_linear_gradient({x0, r.y + 2, x1 - x0, 1}, {x0, r.y}, {x1, r.y}, line);
    }
    p.restore();
    p.stroke_rounded_rect(r, radius, border, 1);
    if (s.hot || s.focus)
        p.stroke_rounded_rect({r.x - 2, r.y - 2, r.width + 4, r.height + 4}, radius + 2,
                              rgb(255, 210, 122), 2);
}
const char* gloss_class(GlossTone tone) {
    switch (tone) {
    case GlossTone::gold:
        return "gold";
    case GlossTone::navy:
        return "navy";
    case GlossTone::smoke:
        return "smoke";
    case GlossTone::chrome:
        break;
    }
    return "chrome";
}
gf::Rect outset(gf::Rect r, double amount) {
    const gf::Rect result{r.x - amount, r.y - amount, r.width + 2 * amount, r.height + 2 * amount};
    return result;
}
// The theme names a part by its key's part name (`::part(face)`); a part painted with
// a role only matches `::role(face)` rules. The names are the stock parts' own.
stxlib::Optional<gf::PartKey> skin_part_key(gf::PartRole role) {
    switch (role) {
    case gf::PartRole::face:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"face", {}, {}});
    case gf::PartRole::focus:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"focus", {}, {}});
    case gf::PartRole::indicator:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"indicator", {}, {}});
    case gf::PartRole::label:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"label", {}, {}});
    case gf::PartRole::track:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"track", {}, {}});
    case gf::PartRole::fill:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"fill", {}, {}});
    case gf::PartRole::thumb:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"thumb", {}, {}});
    case gf::PartRole::well:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"well", {}, {}});
    case gf::PartRole::glyph:
        return stxlib::Optional<gf::PartKey>::of(gf::PartKey{"glyph", {}, {}});
    default:
        break;
    }
    return stxlib::Optional<gf::PartKey>::none();
}
void paint_skin_part(gf::Painter& p, const gf::Control& control, gf::PartRole role, gf::Rect bounds,
                     gf::AnatomyStateSet states, std::optional<double> radius, gf::ControlVisualRole family) {
    gf::PartPaint part{};
    part.role = role;
    part.key = skin_part_key(role);
    part.bounds = bounds;
    part.states = states;
    part.family = family;
    if (radius)
        part.corner_radius.set(*radius);
    gf::paint_part(p, control, part);
}
gf::PartMark glyph_mark(Glyph glyph, bool crossed) {
    switch (glyph) {
    case Glyph::none:
        return gf::PartMark::none;
    case Glyph::back:
        return gf::PartMark::back;
    case Glyph::music:
        return crossed ? gf::PartMark::music_off : gf::PartMark::music;
    case Glyph::sound:
        return crossed ? gf::PartMark::speaker_off : gf::PartMark::speaker;
    case Glyph::motion:
        return crossed ? gf::PartMark::motion_off : gf::PartMark::motion;
    case Glyph::more:
        return gf::PartMark::ellipsis;
    case Glyph::settings:
        return gf::PartMark::gear;
    }
    return gf::PartMark::none;
}
void paint_entry_emblem(gf::Painter& p,gf::Rect r,Entry entry) { game_descriptor(entry).cover(p,r); }
void SuiteButton::set_semantics_shown(bool shown) {
    if (semantics_shown_ == shown)
        return;
    semantics_shown_ = shown;
    invalidate(gf::Dirty::semantics | gf::Dirty::accessibility);
}

gf::SemanticDescriptor SuiteButton::semantic_descriptor() const {
    gf::SemanticDescriptor descriptor = gf::Button::semantic_descriptor();
    if (!semantics_shown_)
        descriptor.exposed = false;
    return descriptor;
}

SuiteButton::SuiteButton(gf::StableId id, std::string text, GlossTone tone)
    : Button(std::move(id), std::move(text)), tone_(tone) {
    use_mnemonic = false;
    font = gf::FontSpec{gf::FontRole::content, 13, 700, false, .2};
    restyle();
}
void SuiteButton::restyle() {
    // A pill or a circle: paint_gloss judged it by the face (radius * 2 at least .8 of
    // the face's shorter side); the shell's pills are radius 15 on faces under 37.5
    // points tall, so the radius decides it here and the class needs no layout.
    const bool rounded_end = radius_ == round || radius_ >= 12;
    std::vector<std::string> names{"gloss", gloss_class(tone_)};
    if (rounded_end)
        names.push_back("rounded-end");
    classes = std::move(names);
}
void SuiteButton::set_tone(GlossTone tone) {
    if (tone_ == tone)
        return;
    tone_ = tone;
    restyle();
    invalidate(gf::Dirty::paint);
}
void SuiteButton::set_glyph(Glyph glyph, bool crossed) {
    if (glyph_ == glyph && crossed_ == crossed)
        return;
    glyph_ = glyph;
    crossed_ = crossed;
    invalidate(gf::Dirty::paint);
}
void SuiteButton::set_radius(double radius) {
    if (radius_ == radius)
        return;
    radius_ = radius;
    restyle();
    invalidate(gf::Dirty::paint);
}
void SuiteButton::set_checked(bool checked) {
    // Hosts refresh command states often; unchanged states must not cause repaints.
    if (checked_ == checked)
        return;
    checked_ = checked;
    invalidate(gf::Dirty::paint);
}
void SuiteButton::set_switch(SwitchLook look, std::string on_name, std::string off_name) {
    const bool first = look_ == SwitchLook::none;
    look_ = look;
    on_name_ = std::move(on_name);
    off_name_ = std::move(off_name);
    if (first)
        gf::on(selected_changed(), *this, &SuiteButton::switched);
    switched(selected.read());
}
void SuiteButton::switched(bool on) {
    accessible_name = on ? on_name_ : off_name_;
    invalidate(gf::Dirty::paint);
}
bool SuiteButton::crossed() const {
    return crossed_ || (look_ == SwitchLook::crossed_when_off && !selected.read()) ||
           (look_ == SwitchLook::crossed_when_on && selected.read());
}
bool SuiteButton::checked() const {
    return checked_ || (look_ == SwitchLook::lit_when_on && selected.read());
}
gf::AnatomyStateSet SuiteButton::anatomy_states() const {
    gf::AnatomyStateSet states = gf::Button::anatomy_states();
    if (checked())
        states.insert(gf::AnatomyState::checked);
    else
        states.erase(gf::AnatomyState::checked);
    return states;
}
double SuiteButton::preferred_width() const {
    const double chars = static_cast<double>(text.read().size());
    const double label = chars > 0 ? chars * 7.3 + 24 : 0;
    const double glyph = glyph_ != Glyph::none ? (label > 0 ? 22 : 34) : 0;
    return std::max(34.0, label + glyph);
}
void SuiteButton::on_paint(gf::Painter& p, gf::Rect) {
    // The face leaves room inside the control for the hover ring, 2 points out with a
    // 2-point stroke, so the ring is never cut off (a circle's top would look flat).
    gf::Rect b = client_rectangle();
    gf::Rect r{3, 3, b.width - 6, b.height - 6};
    double radius = std::min(radius_, r.height * .5);
    if (radius_ == round) {
        const double side = std::min(r.width, r.height);
        r = {(b.width - side) * .5, 3, side, side};
        radius = side * .5;
    }
    const gf::AnatomyStateSet states = anatomy_states();
    // The face's rim was a 1-point stroke centred on r; the theme's border lies inside
    // the part, so the part is r grown by half a point.
    paint_skin_part(p, *this, gf::PartRole::face, outset(r, .5), states, radius + .5);
    // The ring: a 2-point stroke 2 points out (r grown by 2), shown when hot, focused,
    // or selected (a switch's selected state is its command's; other buttons show
    // selection as focus). As a border inside the part: r grown by 3.
    const bool selection_cue = look_ == SwitchLook::none && selected.read();
    if (hovered_visual() || focus_cue_visible() || selection_cue)
        paint_skin_part(p, *this, gf::PartRole::focus, outset(r, 3), states, radius + 3);
    double x = r.x + 10;
    const double shift = pressed_visual() ? 1 : 0;
    if (glyph_ != Glyph::none) {
        // The glyph is a part mark the theme inks: button.gloss.<tone>::part(glyph), gold
        // when lit, the slash of a crossed switch in the part's muted colour.
        double s = std::min(20.0, r.height - 8);
        double gx = text.read().empty() ? r.x + (r.width - s) * .5 : x;
        gf::PartPaint mark{};
        mark.role = gf::PartRole::glyph;
        mark.key = skin_part_key(gf::PartRole::glyph);
        mark.states = states;
        mark.family = gf::ControlVisualRole::button;
        mark.mark = glyph_mark(glyph_, crossed());
        mark.bounds = {gx + shift, r.y + (r.height - s) * .5 + shift, s, s};
        gf::paint_part(p, *this, mark);
        x = gx + s + 4;
    }
    if (!text.read().empty()) {
        const gf::FontSpec f = font.read();
        const gf::Size m = p.measure_text_utf8(text.read(), f);
        const double tx = glyph_ == Glyph::none ? r.x + (r.width - m.width) * .5 : x;
        gf::PartPaint label{};
        label.role = gf::PartRole::label;
        label.key = skin_part_key(gf::PartRole::label);
        label.states = states;
        label.family = gf::ControlVisualRole::button;
        label.text = text.read();
        label.font = f;
        label.measured_text.set(m);
        const gf::Point baseline{tx + shift, r.y + (r.height + f.size * .72) * .5 + shift};
        gf::paint_text_part_at(p, *this, label, baseline, m.width);
    }
}
} // namespace games
