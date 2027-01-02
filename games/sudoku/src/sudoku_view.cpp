#include "sudoku_view.hpp"
#include "audio.hpp"
#include "gui_forms/window.hpp"
#include "help_route.hpp"
#include "presentation.hpp"
#include "storage.hpp"
#include "suite.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include "stable_ids.hpp"
namespace games {
// The PlaySuite capsule floats above the board.
static constexpr double kTop = 54;
namespace {
// A digit (or the eraser) set into the paper beside the board: it lights white under
// the pointer and gold while it is the chosen tool.
class PadNumeral final : public gf::Button {
  public:
    PadNumeral(gf::StableId id, std::string text) : Button(std::move(id), std::move(text)) {}
    bool chosen = false, dark = false;
    void on_paint(gf::Painter& p, gf::Rect) override {
        const gf::Rect r = client_rectangle();
        const bool hot = (hovered_visual() || pressed_visual()) && enabled.read();
        const gf::Color gold = gf::Color::rgba(255, 196, 72);
        const gf::Color white = gf::Color::rgba(255, 255, 255);
        const gf::Color sunk = !enabled.read() ? (dark ? gf::Color::rgba(255, 255, 255, 12)
                                                  : gf::Color::rgba(28, 60, 110, 22))
                                          : (dark ? gf::Color::rgba(160, 196, 240, 70)
                                                  : gf::Color::rgba(40, 76, 130, 70));
        const gf::Color ink = chosen ? gold : hot ? white : sunk;
        if (chosen || hot) {
            const gf::GradientStop glow[] = {
                {0, chosen ? gf::Color::rgba(255, 190, 60, 120)
                           : dark ? gf::Color::rgba(200, 225, 255, 70)
                                  : gf::Color::rgba(40, 90, 170, 90)},
                {1, gf::Color::rgba(255, 255, 255, 0)}};
            p.fill_radial_gradient(r, {r.width * .5, r.height * .5},
                                   {r.width * .6, r.height * .6}, glow);
        }
        const gf::FontSpec f{gf::FontRole::content, std::min(r.height * .86, r.width * .8), 700,
                             false};
        const gf::Size m = p.measure_text_utf8(text.read(), f);
        const gf::Point at{(r.width - m.width) * .5, r.height * .5 + f.size * .36};
        // Pressed into the paper: a light edge below, a shadow above.
        if (!chosen && !hot && enabled.read())
            p.draw_text_utf8({at.x, at.y + 1}, text.read(), f,
                             dark ? gf::Color::rgba(0, 0, 0, 90) : gf::Color::rgba(255, 255, 255, 160));
        if (chosen || hot)
            p.draw_text_utf8({at.x, at.y + 1.5}, text.read(), f,
                             chosen ? gf::Color::rgba(120, 70, 0, 150) : gf::Color::rgba(10, 30, 70, 120));
        p.draw_text_utf8(at, text.read(), f, ink);
        if (focus_cue_visible())
            p.stroke_rounded_rect({2, 2, r.width - 4, r.height - 4}, 6, ink, 1.5);
    }
};
} // namespace
static std::filesystem::path sudoku_path() {
    return cabinet_path().parent_path() / "sudoku-v1.txt";
}
SudokuView::SudokuView(gf::StableId id) : gf::Control(std::move(id)) {
    focusable = true;
    accessible_name = "Sudoku. Choose a digit; click a square to set it, right click to make a "
                        "note. Arrow keys move; N toggles notes; Z undoes.";
    game.load(sudoku_path());
    set_skin_class(*this, game.dark ? ButtonSkin::slate : ButtonSkin::blue);
    difficulty_ = game.difficulty;
}
void SudokuView::initialize_control_tree() {
    const char* labels[] = {"New game", "Undo",  "Notes",      "Light / dark",
                            "Easy",     "Help",  "Top scores", "1",
                            "2",        "3",     "4",          "5",
                            "6",        "7",     "8",          "9",
                            "Erase",    "Close", "Save name",  "New game"};
    for (int i = 0; i < 20; ++i) {
        if (i >= 7 && i <= 16) {
            buttons_[i] = gf::make_control<PadNumeral>(games::stable_id("sudoku." + std::to_string(i)),
                                                       i == 16 ? "×" : labels[i]);
        } else {
            std::shared_ptr<SuiteButton> button = gf::make_control<SuiteButton>(
                games::stable_id("sudoku." + std::to_string(i)), labels[i],
                game.dark ? GlossTone::smoke : GlossTone::chrome);
            (*button).set_radius(4);
            (*button).font = gf::FontSpec{gf::FontRole::content, 14.0, 700, false};
            buttons_[i] = button;
        }
        (*buttons_[i]).accessible_name = labels[i];
        add_child(buttons_[i]);
        subscriptions_.push_back(
            (*buttons_[i])
                .clicked()
                .subscribe(
                    *this,
                    gf::Delegate<gf::ButtonBase&>::bind<SudokuView, &SudokuView::action>(*this)));
        // New game, Undo, Notes, theme, difficulty, Help and Top scores run from the capsule.
        if (i >= 17 || i < 7)
            (*buttons_[i]).visible = false;
    }
    const char* levels[] = {"Easy", "Medium", "Hard"};
    (*buttons_[4]).text = levels[difficulty_];
    name_ = gf::make_control<gf::TextBox>(gf::StableId("sudoku.name"), game.player_name);
    (*name_).maximum_length = 24;
    (*name_).accessible_name = "Your name for the top scores";
    (*name_).visible = false;
    add_child(name_);
}
void SudokuView::on_attached_to_window() {
    timer_ = std::make_unique<gf::Timer>(*attached_window(), std::chrono::milliseconds(16));
    subscriptions_.push_back((*timer_).tick().subscribe(
        *this, gf::Delegate<>::bind<SudokuView, &SudokuView::tick>(*this)));
}
void SudokuView::on_detaching_from_window(gf::SurfaceRoot&) noexcept {
    persist();
    if (timer_)
        (*timer_).stop();
    timer_.reset();
}
void SudokuView::activate() {
    Cabinet preferences;
    if (load_cabinet(cabinet_path(), preferences)) {
        sound_ = preferences.sound;
        music_ = preferences.music;
        reduced_ = preferences.reduced;
    }
    music_play(game.dark ? "sudoku_night" : "sudoku_day", music_);
    if (game.seed.empty() && !busy_)
        new_game();
    if (game.over && !game.recorded)
        panel(2);
    refresh_pad();
    if (attached_window())
        static_cast<void>((*attached_window()).request_focus(shared_from_this()));
}
void SudokuView::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    // The board takes what the window allows below the capsule; the digits stand in a
    // column beside it, one tenth of its height each.
    cell_ = std::clamp(std::min((bounds.height - kTop - 40) / 9, (bounds.width - 40) / 10.3),
                       22.0, 62.0);
    const double column = cell_ * 1.1, gap = cell_ * .2;
    const double left = std::round((bounds.width - column - gap - cell_ * 9) * .5);
    board_ = {left, kTop + 22, cell_ * 9, cell_ * 9};
    const double unit = board_.height / 10;
    for (int i = 7; i < 17; ++i)
        set_child_layout(buttons_[i], {board_.x + board_.width + gap, board_.y + (i - 7) * unit, column, unit});
    popup_ = {std::max(8.0, bounds.width * .5 - 310), kTop + 6, std::min(620.0, bounds.width - 16),
              std::min(515.0, bounds.height - kTop - 14)};
    set_child_layout(buttons_[17], {popup_.x + 512, popup_.y + 18, 85, 32});
    set_child_layout(name_, {popup_.x + 28, popup_.y + 111, 255, 34});
    set_child_layout(buttons_[18], {popup_.x + 300, popup_.y + 111, 110, 34});
    set_child_layout(buttons_[19], {popup_.x + 475, popup_.y + popup_.height - 44, 120, 30});
}
void SudokuView::text(gf::Painter& p, double x, double y, const std::string& value, double size,
                      gf::Color color) {
    p.draw_text_utf8({x, y}, value, {gf::FontRole::content, size, 600, false}, color);
}
// Finished digits sink into the paper; the chosen tool (a digit or the eraser) is gold.
void SudokuView::refresh_pad() {
    std::array<int, 10> placed{};
    for (int i = 0; i < 81; ++i)
        if (game.grid.values[i] && game.grid.values[i] == game.solution[i])
            ++placed[game.grid.values[i]];
    for (int n = 1; n <= 10; ++n) {
        PadNumeral& numeral = static_cast<PadNumeral&>(*buttons_[static_cast<std::size_t>(n + 6)]);
        const int tool = n == 10 ? 0 : n;
        const bool usable = (n == 10 || placed[n] < 9) && !panel_ && !busy_;
        if (numeral.chosen != (tool == digit_) || numeral.dark != game.dark) {
            numeral.chosen = tool == digit_;
            numeral.dark = game.dark;
            numeral.invalidate(gf::Dirty::paint);
        }
        if (numeral.enabled.read() != usable)
            numeral.enabled = usable;
    }
}
void SudokuView::on_paint(gf::Painter& p, gf::Rect) {
    gf::Rect b = client_rectangle();
    const bool dark = game.dark;
    gf::Color paper = dark ? gf::Color::rgba(24, 36, 58) : gf::Color::rgba(255, 255, 253);
    gf::Color ink = dark ? gf::Color::rgba(226, 236, 250) : gf::Color::rgba(28, 40, 62);
    gf::Color blue = dark ? gf::Color::rgba(120, 196, 255) : gf::Color::rgba(28, 98, 190);
    // Day: blue-grey writing paper. Night: deep navy with a faint glow behind the board.
    fill_vertical(p, b, dark ? gf::Color::rgba(14, 22, 40) : gf::Color::rgba(226, 236, 248),
                  dark ? gf::Color::rgba(6, 10, 22) : gf::Color::rgba(196, 212, 232));
    const gf::GradientStop halo[] = {
        {0, dark ? gf::Color::rgba(60, 110, 180, 90) : gf::Color::rgba(255, 255, 255, 200)},
        {1, gf::Color::rgba(255, 255, 255, 0)}};
    p.fill_radial_gradient(b, {board_.x + board_.width * .5, board_.y + board_.height * .5},
                           {board_.width * .9, board_.height * .9}, halo);
    const gf::Rect card{board_.x - 8, board_.y - 8, board_.width + 16, board_.height + 16};
    p.draw_box_shadow(card, 8, {0, 8}, 24, 0, gf::Color::rgba(10, 30, 60, dark ? 150 : 70));
    p.fill_rounded_rect(card, 8, paper);
    p.stroke_rounded_rect(
        card, 8, dark ? gf::Color::rgba(80, 120, 170, 120) : gf::Color::rgba(160, 182, 210), 1);
    // The square being worked is marked only for the keyboard; the pointer marks itself.
    const int cursor = keyboard_ ? selected_ : -1;
    int focus = hover_ >= 0 ? hover_ : cursor;
    int match = focus >= 0 ? game.grid.values[focus] : 0;
    double elapsed =
        std::chrono::duration<double>(gf::FrameClock::now() - celebration_start_).count();
    for (int i = 0; i < 81; ++i) {
        gf::Rect r{board_.x + (i % 9) * cell_, board_.y + (i / 9) * cell_, cell_, cell_};
        // Alternate boxes carry a faint tint so the 3 × 3 structure reads at a glance.
        if (((i / 27) + (i % 9) / 3) % 2 == 1)
            p.fill_rect(r, dark ? gf::Color::rgba(255, 255, 255, 8)
                                : gf::Color::rgba(28, 98, 190, 10));
        bool same = match && game.grid.values[i] == match;
        bool cross = focus >= 0 && (i / 9 == focus / 9 || i % 9 == focus % 9 ||
                                    (i / 27 == focus / 27 && (i % 9) / 3 == (focus % 9) / 3));
        if (cross)
            p.fill_rect(r, dark ? gf::Color::rgba(90, 150, 220, 30)
                                : gf::Color::rgba(28, 98, 190, 18));
        if (same)
            p.fill_rect(r, dark ? gf::Color::rgba(90, 170, 255, 80)
                                : gf::Color::rgba(28, 98, 190, 46));
        if (i == cursor)
            p.fill_rect(r, dark ? gf::Color::rgba(255, 210, 122, 60)
                                : gf::Color::rgba(255, 214, 120, 110));
        bool celebrate = false;
        for (int unit : celebrated_)
            celebrate = celebrate || (unit < 9    ? i / 9 == unit
                                      : unit < 18 ? i % 9 == unit - 9
                                                  : (i / 27) * 3 + (i % 9) / 3 == unit - 18);
        if (celebrate && !reduced_ && elapsed < .8) {
            double wave = std::max(0.0, 1 - std::abs(elapsed * 12 - (i % 9 + i / 9) * .4 - 1));
            p.fill_rect(r, gf::Color::rgba(255, 214, 120, static_cast<unsigned char>(wave * 170)));
        }
        int value = game.grid.values[i];
        if (value) {
            bool wrong = value != game.solution[i];
            const gf::FontSpec f{gf::FontRole::content, cell_ * .54,
                                 static_cast<std::uint16_t>(game.puzzle[i] ? 700 : 600), false};
            const std::string digit = std::to_string(value);
            const gf::Size m = p.measure_text_utf8(digit, f);
            p.draw_text_utf8({r.x + (cell_ - m.width) * .5, r.y + cell_ * .7}, digit, f,
                             wrong            ? gf::Color::rgba(214, 64, 78)
                             : game.puzzle[i] ? ink
                                              : blue);
            if (wrong)
                p.draw_line({r.x + cell_ * .3, r.y + cell_ * .8},
                            {r.x + cell_ * .7, r.y + cell_ * .8}, gf::Color::rgba(214, 64, 78), 2);
        } else {
            const gf::FontSpec small{gf::FontRole::content, cell_ * .22, 600, false};
            for (int n = 1; n <= 9; ++n)
                if (game.grid.notes[i] & (1 << (n - 1)))
                    p.draw_text_utf8({r.x + cell_ * (.12 + (n - 1) % 3 * .3),
                                      r.y + cell_ * (.29 + (n - 1) / 3 * .3)},
                                     std::to_string(n), small,
                                     n == match ? blue
                                     : dark     ? gf::Color::rgba(150, 176, 210)
                                                : gf::Color::rgba(110, 128, 156));
        }
    }
    // The thin lines first, then the box lines over them, so no thin line crosses a thick one.
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i <= 9; ++i) {
            const bool major = i % 3 == 0;
            if (major != (pass == 1))
                continue;
            gf::Color line =
                major ? (dark ? gf::Color::rgba(140, 190, 240) : gf::Color::rgba(34, 58, 96))
                      : (dark ? gf::Color::rgba(64, 86, 116) : gf::Color::rgba(196, 210, 228));
            p.draw_line({board_.x + i * cell_, board_.y},
                        {board_.x + i * cell_, board_.y + board_.height}, line, major ? 2.2 : 1);
            p.draw_line({board_.x, board_.y + i * cell_},
                        {board_.x + board_.width, board_.y + i * cell_}, line, major ? 2.2 : 1);
        }
    if (cursor >= 0)
        p.stroke_rect({board_.x + (selected_ % 9) * cell_ + 1.5,
                       board_.y + (selected_ / 9) * cell_ + 1.5, cell_ - 3, cell_ - 3},
                      dark ? gf::Color::rgba(255, 210, 122) : gf::Color::rgba(200, 140, 30), 2);
    // Status pills above the board.
    const gf::FontSpec pill{gf::FontRole::content, 12, 700, false};
    const char* levels[] = {"EASY", "MEDIUM", "HARD"};
    const std::string left = std::string(levels[std::clamp(game.difficulty, 0, 2)]) +
                             "  ·  MISTAKES " + std::to_string(game.errors);
    p.draw_text_utf8({board_.x, board_.y - 16}, left, pill,
                     game.errors ? gf::Color::rgba(214, 64, 78) : ink);
    // The lit numeral already shows the chosen digit; only notes mode needs saying.
    if (notes_ || save_failed_) {
        const std::string unsaved = "NOT SAVED";
        const std::string right = save_failed_ ? (notes_ ? unsaved + "  ·  NOTES ON" : unsaved) : std::string("NOTES ON");
        const gf::Size rm = p.measure_text_utf8(right, pill);
        p.draw_text_utf8({board_.x + board_.width - rm.width, board_.y - 16}, right, pill,
                         save_failed_ ? gf::Color::rgba(214, 64, 78) : blue);
    }
    if (busy_) {
        const gf::FontSpec note{gf::FontRole::content, 15, 600, false};
        const std::string making = "Making a new puzzle…";
        p.draw_text_utf8({board_.x + (board_.width - p.measure_text_utf8(making, note).width) * .5,
                          board_.y + board_.height + 24},
                         making, note, ink);
    }
    if (!panel_)
        return;
    p.fill_rect(b, gf::Color::rgba(6, 18, 34, 135));
    p.fill_rounded_rect(popup_, 12, paper);
    p.draw_text_utf8({popup_.x + 28, popup_.y + 42},
                     panel_ == 1 ? "A quiet place to think" : "TOP SCORES",
                     {gf::FontRole::content, 25, 700, false}, ink);
    p.draw_line({popup_.x + 28, popup_.y + 54}, {popup_.x + 140, popup_.y + 54}, blue, 2);
    if (panel_ == 1) {
        const char* lines[] = {"Fill each row, column, and 3 × 3 box with digits 1–9.",
                               "Choose a digit right of the board. Click to set; right click to note.",
                               "Keyboard: arrows move; type a digit to set it; N toggles notes.",
                               "Backspace erases. Z undoes. Mistakes stay counted after undo.",
                               "Hover a filled square to highlight its digit, row, and column.",
                               "Your puzzle saves after each change and resumes on reopening.",
                               "Difficulty selects the next puzzle; New game creates it offline.",
                               "Top scores keep ten names per difficulty, with fewest mistakes."};
        for (int i = 0; i < 8; ++i)
            text(p, popup_.x + 28, popup_.y + 89 + i * 39, lines[i], 14, ink);
    } else {
        const char* levels[] = {"Easy", "Medium", "Hard"};
        text(p, popup_.x + 28, popup_.y + 72,
             std::string(levels[game.difficulty]) + " · Fewest mistakes" +
                 (game.over ? " · Your result: " + std::to_string(game.errors) : ""),
             16, blue);
        if (!game.qualifies())
            text(p, popup_.x + 28, popup_.y + 120,
                 game.recorded ? "Your name is saved." : "Complete a puzzle to enter your name.",
                 14, ink);
        const std::vector<TopScore>& list = game.scores[game.difficulty];
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            text(p, popup_.x + 28, popup_.y + 169 + i * 27, std::to_string(i + 1), 16, blue);
            text(p, popup_.x + 73, popup_.y + 169 + i * 27, list[i].name, 16, ink);
            text(p, popup_.x + 530, popup_.y + 169 + i * 27, std::to_string(list[i].value), 16,
                 blue);
        }
    }
}
void SudokuView::panel(int kind) {
    if (kind == 1 && games::route_help(*this))
        return;
    panel_ = kind;
    for (int i = 0; i < 17; ++i)
        (*buttons_[i]).enabled = !kind && !busy_;
    (*buttons_[17]).visible = kind != 0;
    (*buttons_[18]).visible = kind == 2 && game.qualifies();
    (*buttons_[19]).visible = kind == 2 && game.over;
    (*name_).visible = kind == 2 && game.qualifies();
    if (kind == 2)
        (*name_).text = game.player_name;
    refresh_pad();
    if (attached_window())
        static_cast<void>(
            (*attached_window()).request_focus(kind ? buttons_[17] : shared_from_this()));
    invalidate(gf::Dirty::paint);
}
void SudokuView::new_game() {
    if (busy_)
        return;
    busy_ = true;
    std::string seed = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    generation_ = std::async(std::launch::async, SudokuJob{asset_directory(), seed, difficulty_});
    panel(0);
    if (timer_)
        (*timer_).start();
}
void SudokuView::tick() {
    const bool animated = !celebrated_.empty();
    if (busy_ && generation_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        // A failure here is the generator's own invariant or the bundle's calibration asset:
        // it is not caught into a string nobody reads, it ends the turn and the program.
        Sudoku result = generation_.get();
        result.scores = game.scores;
        result.player_name = game.player_name;
        result.dark = game.dark;
        game = std::move(result);
        selected_ = 0;
        hover_ = -1;
        celebrated_.clear();
        persist();
        if (effectively_visible())
            music_play(game.dark ? "sudoku_night" : "sudoku_day", music_);
        busy_ = false;
        panel(0);
    }
    if (!celebrated_.empty() &&
        std::chrono::duration<double>(gf::FrameClock::now() - celebration_start_).count() >= .8)
        celebrated_.clear();
    if (!busy_ && celebrated_.empty() && timer_)
        (*timer_).stop();
    // Generation runs on its worker. The waiting message is static; repaint
    // only the celebration (including its last frame). panel() publishes a
    // completed generation and its status text when the result arrives.
    if (animated && effectively_visible())
        invalidate(board_);
}
void SudokuView::persist() {
    if (game.seed.empty())
        return;
    // A save that cannot be written is a state of the game, shown on the board until a save
    // succeeds.
    const bool failed = !game.save(sudoku_path());
    if (failed != save_failed_) {
        save_failed_ = failed;
        invalidate(gf::Dirty::paint);   // the pill sits above the board
    }
}
void SudokuView::edit(int digit, bool note) {
    if (busy_ || panel_ || game.seed.empty())
        return;
    std::array<bool, 27> before{};
    for (int i = 0; i < 27; ++i)
        before[i] = game.complete_unit(i);
    int errors_before = game.errors;
    int note_before = game.grid.notes[selected_];
    if (!game.set(selected_, digit, note))
        return;
    celebrated_.clear();
    for (int i = 0; i < 27; ++i)
        if (!before[i] && game.complete_unit(i))
            celebrated_.push_back(i);
    celebration_start_ = gf::FrameClock::now();
    if (!reduced_ && !celebrated_.empty() && timer_)
        (*timer_).start();
    persist();
    refresh_pad();
    if (game.over) {
        sound_play("stinger_win_sudoku", sound_);
        panel(2);
    } else if (game.errors > errors_before)
        sound_play("sudoku_error", sound_);
    else if (!celebrated_.empty())
        sound_play(celebrated_.front() < 9    ? "sudoku_row_complete"
                   : celebrated_.front() < 18 ? "sudoku_column_complete"
                                              : "sudoku_box_complete",
                   sound_);
    else
        sound_play(digit == 0 ? "sudoku_erase"
                   : note     ? (game.grid.notes[selected_] < note_before ? "sudoku_note_remove"
                                                                          : "sudoku_note_place")
                              : "sudoku_digit_place",
                   sound_);
    invalidate(gf::Dirty::paint);
}
std::vector<GameCommand> SudokuView::commands() const {
    return {{"new", "New game", !busy_, false, true},
            {"undo", "Undo", panel_ == 0},
            {"notes", "Notes", panel_ == 0, notes_},
            {"help", "Help", true, panel_ == 1},
            {"scores", "Top scores", true, panel_ == 2}};
}
std::vector<GameSetting> SudokuView::settings() const {
    return {{"level", "Next puzzle", GameSetting::Kind::choice, static_cast<double>(difficulty_),
             {"Easy", "Medium", "Hard"}, 0, 2, 1, "New game deals at this level."},
            {"theme", "Board", GameSetting::Kind::choice, game.dark ? 1.0 : 0.0, {"Day", "Night"}, 0, 1, 1, ""}};
}
void SudokuView::change_setting(std::string_view id, double value) {
    const int choice = static_cast<int>(std::lround(value));
    if (id == "level" && choice >= 0 && choice < 3)
        while (difficulty_ != choice)
            action(*buttons_[4]);
    else if (id == "theme" && (choice == 1) != game.dark)
        action(*buttons_[3]);
}
void SudokuView::run_command(std::string_view id) {
    const char* ids[] = {"new", "undo", "notes", "theme", "level", "help", "scores"};
    for (int i = 0; i < 7; ++i)
        if (id == ids[i]) {
            if ((i == 5 && panel_ == 1) || (i == 6 && panel_ == 2)) {
                panel(0);
                return;
            }
            if (i < 2)
                panel(0);
            action(*buttons_[static_cast<std::size_t>(i)]);
            return;
        }
}
void SudokuView::action(gf::ButtonBase& button) {
    int index = std::stoi(std::string(button.stable_id().value().substr(7)));
    if (index == 0 || index == 19)
        new_game();
    if (index == 1) {
        game.undo();
        persist();
    }
    if (index == 2) {
        notes_ = !notes_;
        (*buttons_[2]).text = notes_ ? "Notes on" : "Notes";
    }
    if (index == 3) {
        game.dark = !game.dark;
        set_skin_class(*this, game.dark ? ButtonSkin::slate : ButtonSkin::blue);
        for (std::size_t i = 0; i < buttons_.size(); ++i)
            if (i < 7 || i > 16)
                (*std::static_pointer_cast<SuiteButton>(buttons_[i]))
                    .set_tone(game.dark ? GlossTone::smoke : GlossTone::chrome);
        persist();
        music_play(game.dark ? "sudoku_night" : "sudoku_day", music_);
    }
    if (index == 4) {
        difficulty_ = (difficulty_ + 1) % 3;
        const char* levels[] = {"Easy", "Medium", "Hard"};
        (*buttons_[4]).text = levels[difficulty_];
    }
    if (index == 5)
        panel(1);
    if (index == 6)
        panel(2);
    if (index >= 7 && index <= 15)
        digit_ = index - 6;
    if (index == 16)
        digit_ = 0; // the eraser: the next square clicked is cleared
    if (index == 17)
        panel(0);
    if (index == 18) {
        if (game.record(std::string((*name_).text.read()))) {
            persist();
            panel(2);
        }
    }
    refresh_pad();
    if (!panel_ && attached_window())
        static_cast<void>((*attached_window()).request_focus(shared_from_this()));
    invalidate(gf::Dirty::paint);
}
// The pointer, in GUI.Forms' raisers: hover follows the moves, and a press on
// a cell selects it and enters the chosen digit (a note with the secondary
// button or in notes mode). Nothing reacts under a panel or while busy.
int SudokuView::cell_at(gf::Point local) const {
    if (local.x >= board_.x && local.y >= board_.y && local.x < board_.x + board_.width &&
        local.y < board_.y + board_.height)
        return static_cast<int>((local.x - board_.x) / cell_) + 9 * static_cast<int>((local.y - board_.y) / cell_);
    return -1;
}

void SudokuView::on_mouse_move(gf::MouseEventArgs& event) {
    if (!panel_ && !busy_) {
        const int cell = cell_at(event.location);
        if (hover_ != cell) {
            hover_ = cell;
            invalidate(board_);
        }
    }
    gf::Control::on_mouse_move(event);
}

void SudokuView::on_mouse_down(gf::MouseEventArgs& event) {
    const int cell = panel_ || busy_ ? -1 : cell_at(event.location);
    if (cell >= 0) {
        selected_ = cell;
        if (attached_window())
            static_cast<void>((*attached_window()).request_focus(shared_from_this()));
        keyboard_ = false;
        edit(digit_, digit_ != 0 && (notes_ || event.button == gf::PointerButton::secondary));
        invalidate(gf::Dirty::paint);
        event.handled = true;
    }
    if (is_alive()) gf::Control::on_mouse_down(event);
}

// The keys: the view's own handling runs after the base raised the event, on
// a key its subscribers left unhandled; keys bubbling from a focused child
// take the same handling.
void SudokuView::on_key_down(gf::KeyEventArgs& e) {
    gf::Control::on_key_down(e);
    key_down(e);
}

void SudokuView::on_key_bubble(gf::KeyEvent& e) {
    if (e.action != gf::KeyAction::down) return;
    gf::KeyEventArgs arguments = gf::key_event_arguments(e);
    key_down(arguments);
    e.handled = arguments.handled;
}

void SudokuView::key_down(gf::KeyEventArgs& e) {
    if (e.handled)
        return;
    if (e.physical_key == gf::PhysicalKey::escape) {
        panel(0);
        e.handled = true;
        return;
    }
    if (panel_ || busy_)
        return;
    if (e.physical_key == gf::PhysicalKey::left)
        selected_ = std::max(0, selected_ - 1);
    else if (e.physical_key == gf::PhysicalKey::right)
        selected_ = std::min(80, selected_ + 1);
    else if (e.physical_key == gf::PhysicalKey::up)
        selected_ = std::max(0, selected_ - 9);
    else if (e.physical_key == gf::PhysicalKey::down)
        selected_ = std::min(80, selected_ + 9);
    else if (e.physical_key == gf::PhysicalKey::n)
        notes_ = !notes_;
    else if (e.physical_key == gf::PhysicalKey::z) {
        game.undo();
        persist();
    } else if (e.physical_key == gf::PhysicalKey::backspace ||
               e.physical_key == gf::PhysicalKey::delete_forward)
        edit(0, false);
    else
        return;
    keyboard_ = true;
    hover_ = -1;
    invalidate(gf::Dirty::paint);
    e.handled = true;
}

// Committed text: a digit enters itself.
void SudokuView::on_key_press(gf::KeyPressEventArgs& event) {
    gf::Control::on_key_press(event);
    if (event.handled) return;
    if (event.text.size() == 1 && event.text[0] >= '1' && event.text[0] <= '9' && !panel_) {
        digit_ = event.text[0] - '0';
        keyboard_ = true;
        edit(digit_, notes_);
        event.handled = true;
    }
}
} // namespace games
