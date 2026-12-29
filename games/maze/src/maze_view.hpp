#pragma once
// The game as a GUI.Forms control: the first-person maze in a small low-res
// frame the shared render engine's PixelSurface enlarges straight into the window's
// buffers (only what changed), wrapped in Windows-95 chrome gone vaporwave
// (pink-to-teal title bars): the briefing that names what you seek, the speech
// box with its speaker's portrait, the status bar, the win dialog, the trophy
// shelf and help. Keys, mouse, autosave, music and sound.
#include "maze.hpp"
#include "pixel_surface.hpp"
#include "save.hpp"
#include "session.hpp"
#include "wanderer.hpp"
#include "soft3d.hpp"
#include "suite.hpp"
#include "platform/canvas.hpp"

#include "gui_forms/basic_controls.hpp"
#include "gui_forms/timer.hpp"
#include "paced_frames.hpp"
#include "gui_forms/events/key_events/key_events.hpp"

#include <chrono>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace games {
class LiveComposer;
namespace music {
class MazeBand;
}
}  // namespace games

namespace mz {

namespace gf = gui_forms;

struct Options {
    bool hosted = true;
    bool dev = false;  // separate save file; MZ_SCRIPT allowed
    // The folder holding the painted posters/ and residents/, an input of construction: the
    // first maze is dressed in the constructor and must know it. Empty: the bundle's maze art.
    std::string art_folder;
};

class MazeView final : public gf::Control, public games::CommandSource {
public:
    MazeView(gf::StableId id, Options opt);
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree() {}
    void arrange(gf::Rect bounds) override;
    void on_paint(gf::Painter& p, gf::Rect damage) override;
    void on_mouse_down(gf::MouseEventArgs& e) override;
    void on_mouse_up(gf::MouseEventArgs& e) override;
    void on_mouse_move(gf::MouseEventArgs& e) override;
    void on_mouse_click(gf::MouseEventArgs& e) override;
    void on_key_down(gf::KeyEventArgs& e) override;
    void on_key_bubble(gf::KeyEvent& e) override;
    void activate();
    void set_cabinet(bool foreground, bool music, bool sound, bool reduced = false);
    std::vector<games::GameCommand> commands() const override;
    void run_command(std::string_view id) override;
    std::vector<games::GameSetting> settings() const override;
    void change_setting(std::string_view id, double value) override;
    bool scripted_action(std::string_view code);
    std::uint64_t published_frames() const { return published_frames_; }
    std::uint64_t timer_callbacks() const { return timer_callbacks_; }
    int current_level() const { return level_; }
    [[nodiscard]] int steps_walked() const { return sess_.play.steps; }   // in this maze (tests)
    int walked_steps() const { return sess_.play.steps; }
    bool controls_fit() const;


private:
    enum class Panel { none, help, credits };
    struct Button { std::string id, label; int x, y, w, h; };
    struct HiText { std::string s; int font; double size; int wrap; int x, y; Col c; };

    Options opt_;
    SaveData save_;
    Session sess_;
    static constexpr int kSamples = 2;  // the scene is drawn this many times finer each way, then averaged
    Soft3D r_;
    Canvas frame_;
    render::PixelSurface pixels_;  // the window end: the small frame enlarged, and the text
    bool pixels_attached_ = false;
    std::unique_ptr<games::PacedFrames> timer_;
    std::vector<gf::SubscriptionToken> subs_;
    std::chrono::steady_clock::time_point last_{};
    double t_ = 0, save_t_ = 0;
    bool dirty_ = false, awarded_ = false;

    int level_ = 1, reward_ = 0;
    int& level_reached();
    std::string maze_name() const;
    void set_difficulty(int difficulty);
    void dress(Level& level) const;
    std::uint64_t level_seed_ = 0;
    // The passive player walks until you do: a key or a click in the view hands it to you,
    // and after kIdleSeconds of nothing from you it walks on from wherever you left it.
    Wanderer wanderer_{};
    bool passive_ = true;
    double idle_t_ = 0;        // seconds since you last did anything
    double pause_t_ = 0;       // the passive player standing still (a dawdle, someone talking)
    std::uint64_t heard_ = 0;  // the speech it last stopped for
    std::shared_ptr<games::LiveComposer> band_{};  // the music, made up as it plays (the suite's maze band)
    games::music::MazeBand* maze_band_ = nullptr;   // that band, owned by band_: its style, blackout and ceiling
    int band_style_ = -1;
    std::uint32_t band_tunes_ = 0;
    int autowalk_ = 0;                // dev: steps still to walk along a best route (re-planned each step)
    Panel panel_ = Panel::none;
    int credits_page_ = 0;
    std::vector<Button> buttons_;
    std::string pressed_, hover_;
    void track_pointer(gf::Point local);
    std::string hit_button() const;
    void key_down(gf::KeyEventArgs& e);
    // The painted button a release ended, for the click that follows it.
    std::string released_;
    double mouse_x_ = 0, mouse_y_ = 0;
    bool cab_front_ = true, cab_music_ = true, cab_sound_ = true;
    std::vector<std::pair<double, std::string>> script_;

    double pixel_ = 3;
    double bs_ = 2;
    int pw_ = 0, ph_ = 0, phys_w_ = 0, phys_h_ = 0;
    bool cab_reduced_ = false, render_dirty_ = true;
    std::uint64_t published_frames_ = 0, timer_callbacks_ = 0;
    std::vector<HiText> texts_;

    void on_attached_to_window() override;
    void on_window_active(bool active);
    [[nodiscard]] bool walking_passively() const;
    void on_detaching_from_window(gf::SurfaceRoot& window) noexcept override;
    void tick();
    void request_frame();
    void on_visible_changed(bool visible);
    void publish();
    void start_level(int n);
    void advance();          // the reward room admired: on to the next maze
    void take_over();        // you play: the passive player stands aside
    void walk_passively(double dt);
    [[nodiscard]] int reward_for(int level) const;
    void persist();
    void play(const std::string& name, float gain = 1, float rate = 1);
    void action(const std::string& id);
    void open(Panel p);
    void layout_buttons();
    void run_script();
    // drawing
    void compose();
    void resolve_frame();
    void draw_status();
    void draw_speech();
    // A resident's line in a bubble pointing at it (`sx`, `sy`: where it shows, frame pixels).
    void draw_bubble(const Speech& sp, double sx, double sy);
    // Where the line showing was drawn, frame pixels: a click there puts it away.
    int speech_x_ = 0, speech_y_ = 0, speech_w_ = 0, speech_h_ = 0;
    void draw_panel();
    void window(int x, int y, int w, int h, const std::string& title);
    void bevel(int x, int y, int w, int h, bool sunken);
    void blit(const Tex32& t, int x, int y, int w, int h, float dim = 1);
    void draw_button(const Button& b);
    const Mask& tmask(const std::string& s, int font, double size, int wrap_game) const;
    int text(const std::string& s, int x, int y, Col c, double size = 9, int font = 0, int wrap = 0);
    int text_w(const std::string& s, double size, int font) const;
    int text_h(const std::string& s, double size, int font, int wrap = 0) const;
    // The texts this frame, as the surface tracks them (what and where, in window pixels).
    [[nodiscard]] std::vector<render::PixelSurface::Text> text_marks(double k) const;
    // Blends them over the enlarged frame, inside `clip`, at window resolution.
    void blit_texts(const render::Target& target, render::Rect clip, double k) const;
};

}  // namespace mz
