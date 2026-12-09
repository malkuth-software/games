#pragma once
#include "capsule.hpp"
#include "card_remarks.hpp"
#include "game_module.hpp"
#include "gui_forms/timer.hpp"
#include "gui_forms/window.hpp"
#include "help_book.hpp"
#include "help_route.hpp"
#include "presentation.hpp"
#include "settings_sheet.hpp"
#include "shelf.hpp"
#include "suite_settings.hpp"
#include <set>
#include "text_sprites.hpp"
namespace games {

// The PlaySuite shell: the shelf of boxed games, every game view, the command
// capsule that floats over whichever game is open, Help and the Settings screen.
// The masters live in the SettingsStore; the shell observes it and hands every
// change to the games and to the audio volumes, wherever the change came from.
class Collection final : public gf::Control, public HelpHost {
  public:
    // `dev` turns on the games' development behaviour (scripts, unlocked levels); the
    // form-made shell (forms/playsuite.form) is constructed without it and told by
    // set_development before it is activated.
    explicit Collection(gf::StableId id, bool dev = false);
    // Sets the development flag the games are created with: before the first game
    // opens (activate, open_entry), as a game made earlier keeps the flag it had.
    void set_development(bool dev);
    ~Collection() override;
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree();
    void arrange(gf::Rect bounds) override;
    // Places the capsule again at an end of its motion (the tick calls it): in a game
    // without a rail only the capsule's slot and the release regions change, so nothing
    // else is laid out; a rail follows the capsule's height, so a railed game (or the
    // shelf) lays the shell out.
    void place_capsule();
    // A layout boundary: the shell places every child from its own arrange (the game views
    // whole, the capsule at its placement), never from a child's measure, so a child's
    // measure change lays out that child, not the table.
    [[nodiscard]] bool sizes_children_from_content() const noexcept override {
        return false;
    }
    // Its size is the window's, never its children's: a child's layout mark (the capsule's
    // arrange in each frame of its motion) stops here as an arrange, and measures nothing
    // above the child.
    [[nodiscard]] bool size_depends_on_content() const noexcept override {
        return false;
    }
    void on_paint(gf::Painter& painter, gf::Rect damage) override;
    void on_pointer_preview(gf::PointerEvent& event) override;
    void on_key_preview(gf::KeyEvent& event) override;
    void activate();
    void open_entry(Entry entry);
    void show_shelf();
    // The capsule's Back: the game's own step back when it has one, else the shelf.
    void back();
    void show_help(std::string_view topic = {}) override;
    void close_help();
    void show_settings();
    void close_settings();
    [[nodiscard]] bool settings_open() const {
        return settings_ && (*settings_).visible.read();
    }
    bool dispatch_action(std::string_view action) { return !shelf_open_ && (*games_.at(active_)).scripted_action(action); }
    void dispatch_command(const std::string& id) { run_command(id); }
    [[nodiscard]] bool help_open() const {
        return help_ && (*help_).visible.read();
    }
    // The business card in the hand: GUI.Forms' (cp33), opened from help over the whole window
    // in the window's own modal layer. That layer's overlay belongs to the window's root, outside
    // the help book, so help's contained focus scope is ended while the card is out (a nested
    // scope must lie inside the one containing it) and begun again when the card goes back.
    void show_card();
    void close_card();
    [[nodiscard]] bool card_open() const;
    [[nodiscard]] bool shelf_open() const {
        return shelf_open_;
    }
    [[nodiscard]] Entry active() const {
        return active_;
    }
    // Space reserved above games that present their own live surfaces.

  private:
    TextSprites sprites_;
    SuiteModel model_; // the masters every switch, check box and slider binds to
    std::shared_ptr<ShelfView> shelf_;
    std::shared_ptr<CommandCapsule> capsule_;
    static constexpr double rail_height = 50;
    double current_rail_height_ = rail_height;
    std::shared_ptr<HelpGlyph> help_link_;
    std::shared_ptr<HelpBook> help_;
    gf::FocusScopeId help_focus_{};
    std::shared_ptr<SettingsSheet> settings_;
    gf::FocusScopeId settings_focus_{};
    // The remarks the card in the hand makes (card_remarks.hpp), through GUI.Forms' remark
    // source, which this shell names while it lives.
    CardRemarks remarks_{0x51ed2701U};
    // The capsule title's application font family (Barlow Condensed): loaded before the
    // capsule is made, released in ~Collection; the capsule copies its number.
    CapsuleTitleFamily title_family_;
    static void write_remark(void* context, std::string& remark);
    // `origin` is the shell's window position, read where its layout is current (arrange).
    void declare_release_regions(gf::Point origin, gf::Rect capsule, gf::Rect help_link);
    // The shell's window position at its last arrange: place_capsule reads no window
    // geometry while it writes, which would lay out the window before the write ends.
    gf::Point release_origin_{};
    SettingsObservation masters_{};
    bool music_shown_ = true, sound_shown_ = true, reduced_shown_ = false;
    ModuleContext modules_;
    std::map<Entry,std::unique_ptr<GameInstance>> games_;
    std::unique_ptr<gf::Timer> timer_{};
    std::chrono::steady_clock::time_point last_tick_{};
    double refresh_ = 0;
    double quiet_ = 0;  // seconds since the last input or capsule motion
    Entry active_ = entries.front();
    bool shelf_open_ = true, reduced_ = false;
    std::set<int> opened_; // permanent IDs, including temporarily absent modules
    gf::Point pointer_{-1000, -1000};
    double capsule_width_limit_ = 0;
    void on_attached_to_window() override;
    void on_detaching_from_window(gf::SurfaceRoot& window) noexcept override;
    void tick();
    void wake();
    // Help open, the card put away (by close_card, or by the card itself) and help's focus scope
    // ended for it: begins that scope again.
    void restore_help_scope();
    void ensure_view(Entry entry);
    void visibility();
    void preferences();
    void masters_changed();
    [[nodiscard]] bool overlay(const std::shared_ptr<gf::Control>& child) const;
    void persist() const;
    void refresh_commands();
    void run_command(const std::string& id);
    bool forward_game_key(const gf::KeyEvent& event);
    void toggle(int which);
    void clicked_help();
    // A hosted game draws its own live surface below the rail and plays its own music.
    [[nodiscard]] bool hosted(Entry entry) const;
    // A game whose top edge the floating capsule would cover keeps a rail for it.
    [[nodiscard]] bool railed(Entry entry) const;
    [[nodiscard]] std::shared_ptr<gf::Control> view(Entry entry) const;
    [[nodiscard]] CommandSource* source(Entry entry) const;
};
} // namespace games
