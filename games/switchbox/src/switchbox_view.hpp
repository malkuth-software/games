#pragma once
#include "game_text.hpp"
#include "pixel_surface.hpp"
// The game as a GUI.Forms control: frame loop, input, HUD, speech, dialogs,
// autosave, sound. The frame is a small pixel-art image the compositor
// magnifies; text is drawn crisply on top as cached layers.
#include "actor.hpp"
#include "mole.hpp"
#include "platform/lines.hpp"
#include "gui_forms/host/cursor_interaction/cursor_interaction.hpp"
#include "gui_forms/window.hpp"
#include "save.hpp"
#include "stage.hpp"

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/timer.hpp"
#include "paced_frames.hpp"
#include "gui_forms/events/key_events/key_events.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <stxlib/random.hpp>

namespace sbx {
namespace gf = gui_forms;

struct Options {
    bool hosted = false; // the collection owns help and music preferences
    bool dev = false;  // separate save file
};

class SwitchboxView final : public gf::Control {
public:
    bool editing_name() const { return panel_ == Panel::name; }
    SwitchboxView(gf::StableId id, Options opt);
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree() {}
    void arrange(gf::Rect bounds) override;
    void on_paint(gf::Painter& p, gf::Rect damage) override;
    void on_mouse_down(gf::MouseEventArgs& e) override;
    void on_mouse_up(gf::MouseEventArgs& e) override;
    void on_mouse_move(gf::MouseEventArgs& e) override;
    void on_mouse_leave() override;
    void on_mouse_click(gf::MouseEventArgs& e) override;
    void on_key_down(gf::KeyEventArgs& e) override;
    void on_key_bubble(gf::KeyEvent& e) override;
    void on_key_press(gf::KeyPressEventArgs& e) override;
    void on_mouse_capture_changed() override;
    void activate();
    // Cabinet hosting: the collection's master switches gate this game's own
    // music and sound settings; `foreground` is false while another game shows.
    void set_cabinet(bool foreground, bool music, bool sound, bool reduced_motion);
    // Ticks the game has run: the count advances whether or not the picture changes.
    std::uint64_t ticks() const { return ticks_; }
    // Host commands: "new" (a fresh combination), "help" and "scores" toggle like the in-frame buttons.
    void host_command(const std::string& id);
    // "help", "scores" or "" for the panel a host should show as active.
    [[nodiscard]] std::string host_panel() const;

private:
    enum class Panel { none, help, scores, name };
    struct Button { std::string id, label; int x, y, w, h; };
    struct Bubble { std::string text; double age = 0, dur = 0; int shown = 0; bool muffled = false, special = false; };
    struct HiText { std::string s; bool bold; double size; int wrap; int x, y; Col c; };

    // Stable render input while the live simulation and audio advance.
    struct RenderState {
        Puzzle puzzle_{1};
        SaveData save_{};
        StageState st_{};
        Bubble bubble_{};
        Mole mole_{};
        std::string name_entry_, pressed_, hover_;
        std::vector<Button> buttons_;
        Panel panel_ = Panel::none;
        bool actor_hidden_ = false, cab_reduced_ = false;
        int last_steps_ = 0, result_hits_ = 0;
        double result_t_ = 0, t_ = 0;
    };
    std::unique_ptr<RenderState> rendering_;
    bool rendering_pending_ = false;
    std::unique_ptr<games::GameText> game_text_;
    void capture_render_state();
    void layout_render_buttons();

    Options opt_;
    SaveData save_;
    Puzzle puzzle_;
    Actor actor_;
    stxlib::random::Xoshiro256PlusPlus draws_;  // the sounds' clip and rate variation
    Stage stage_;
    StageState st_;
    LineBank lines_;
    Canvas frame_;
    render::PixelSurface pixels_;     // the window end: the small frame enlarged, and the text
    bool pixels_attached_ = false;
    std::unique_ptr<games::PacedFrames> timer_;
    std::vector<gf::SubscriptionToken> subs_;
    std::chrono::steady_clock::time_point last_{};
    double t_ = 0, save_t_ = 0;
    std::uint64_t ticks_ = 0;
    Bubble bubble_;
    Panel panel_ = Panel::none;
    std::vector<Button> buttons_;
    std::string pressed_, hover_;
    void track_pointer(gf::Point local);
    std::string hit_button() const;
    void end_hold();
    void key_down(gf::KeyEventArgs& e);
    // The painted button a release ended, for the click that follows it.
    std::string released_;
    double mouse_x_ = 0, mouse_y_ = 0;  // game pixels
    bool mouse_in_ = false;
    int pixel_ = 2;            // points per game pixel
    double bs_ = 2;            // backing scale
    int pw_ = 0, ph_ = 0;      // frame size in game pixels
    int phys_w_ = 0, phys_h_ = 0;
    std::array<double, kSwitches> lamp_delay_{};  // ripple timing when lamps go out
    int last_steps_ = 0;       // steps of the combination just cracked
    int pending_score_ = 0;    // a cracked combination waiting for the celebration to end
    std::string name_entry_;
    bool dirty_ = false;
    // mischief
    int hold_sw_ = -1;          // the switch the mouse button is holding down
    bool hold_blocked_ = false; // she forced it down: ignore the hold until the button comes up
    bool mouse_down_ = false;
    int same_sw_ = -1, same_count_ = 0;  // repeated flips of one switch: she steals it
    Mole mole_;
    double mole_pending_ = -1;  // she is hiding before the whack-a-mole begins
    double mole_after_ = 0;     // switches settling back into place afterwards
    double result_t_ = 0;       // the whack-a-mole score stays on screen a moment
    int result_hits_ = 0;
    bool cursor_hidden_ = false;
    gf::CursorHiddenLease cursor_lease_{};
    bool cab_front_ = true, cab_music_ = true, cab_sound_ = true;
    bool cab_reduced_ = false;
    std::vector<std::pair<double, int>> script_;  // dev: SBX_SCRIPT="t:switch,..." flips (-1 head, 7 next correct, 8 whack, 9 a wrong one, 10 the stolen hole)

    std::vector<HiText> texts_;

    void on_attached_to_window() override;
    void on_detaching_from_window(gf::SurfaceRoot& window) noexcept override;
    void on_focus_changed(bool focused) override;
    void cursor_active_changed(bool active);
    void cursor_capture_changed(const gf::PointerCaptureChange& change);
    void cancel_cursor_interaction();
    void cursor_refused(gf::CursorStatus status);
    void tick();
    void publish();
    void flip(int sw);
    void persist();
    void play(const std::string& name, float gain = 1, float rate = 1);
    [[nodiscard]] int draw_below(int bound);
    void say(const std::string& category);
    void say_text(const std::string& text, bool special = false);
    void mischief(double dt);
    void mole_tick(double dt);
    void draw_mole_hud();
    void react(Reaction r);
    void action(const std::string& id);
    void open(Panel p);
    void layout_buttons();
    // drawing
    void compose();
    [[nodiscard]] int top_clear() const;
    void draw_hud();
    void draw_bubble();
    void draw_panel();
    void draw_button(const Button& b);
    games::TextImage tmask(const std::string& s, bool bold, double size, int wrap_game);
    int text(const std::string& s, int x, int y, Col c, double size = 9, bool bold = false, int wrap = 0);
    int text_w(const std::string& s, double size, bool bold);
    int text_h(const std::string& s, double size, bool bold, int wrap = 0);
    // The texts over the frame at window resolution: what they show and where, and drawn
    // inside `clip`.
    [[nodiscard]] std::vector<render::PixelSurface::Text> text_marks(double k);
    void blit_texts(const render::Target& target, render::Rect clip, double k);
};

}  // namespace sbx
