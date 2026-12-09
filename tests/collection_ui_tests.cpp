#include "gui_forms/components/business_card/business_card.hpp"
#include "collection.hpp"
#include "table.hpp"
#include "puzzle_view.hpp"
#include "sudoku_view.hpp"
#include "eggy_view.hpp"
#include "fourpegs_view.hpp"
#include "atomprobe_view.hpp"
#include "pcm_player.hpp"
#include "settings_sheet.hpp"
#include "gui_forms/window.hpp"
#if defined(GAMES_GUI_FORMS_APP_FONTS)
#include "gui_forms/typography/app_fonts/app_fonts.hpp"
#endif
#include "test_paths.hpp"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
namespace gf = gui_forms;
using namespace games;
class NullPainter final : public gf::Painter {
  public:
    std::set<std::string> text_seen;
    void save() override {}
    void restore() override {}
    void translate(gf::Point) override {}
    void clip_rect(gf::Rect) override {}
    void fill_rect(gf::Rect, gf::Color) override {}
    void stroke_rect(gf::Rect, gf::Color, double) override {}
    void draw_line(gf::Point, gf::Point, gf::Color, double) override {}
    void draw_text_utf8(gf::Point, std::string_view text, gf::FontSpec, gf::Color) override {
        text_seen.emplace(text);
    }
    void draw_image(gf::ImageId, gf::Rect, double) override {}
};
class OffsetHost final : public gf::Control {
  public:
    OffsetHost(gf::StableId id, std::shared_ptr<gf::Control> view)
        : Control(std::move(id)), view_(std::move(view)) {}
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree() {
        add_child(view_);
    }
    void arrange(gf::Rect b) override {
        arrange_self(b);
        set_child_layout(view_, {70, 90, b.width - 140, b.height - 180});
    }

  private:
    std::shared_ptr<gf::Control> view_;
};
static void point(gf::Window& window, gf::Control& view, gf::PointerAction action, gf::Point local,
                  gf::PointerButton button = gf::PointerButton::primary) {
    gf::PointerEvent e;
    e.action = action;
    e.button = button;
    e.position = view.point_to_window(local);
    static_cast<void>(window.dispatch_pointer(e));
}
static void click(gf::Window& window, gf::Control& view, gf::Point local,
                  gf::PointerButton button = gf::PointerButton::primary) {
    point(window, view, gf::PointerAction::down, local, button);
    point(window, view, gf::PointerAction::up, local, button);
}
static std::shared_ptr<gf::Button> button(gf::Control& root, const std::string& id) {
    for (const std::shared_ptr<gf::Control>& child : root.children()) {
        if ((*child).stable_id().value() == id)
            return std::dynamic_pointer_cast<gf::Button>(child);
        const std::shared_ptr<gf::Button> nested = button(*child, id);
        if (nested)
            return nested;
    }
    return {};
}
int main() {
    std::filesystem::path scratch = games_test::scratch_directory("games-nested-ui-");
    games_test::isolate_saves(scratch);
    Cabinet preferences;
    for (int i = 0; i < 4; ++i) {
        preferences.games[i].deal(static_cast<Kind>(i), 42);
        preferences.started[i] = true;
    }
    preferences.sound = false;
    preferences.music = false;
    preferences.reduced = true;
    assert(save_cabinet(cabinet_path(), preferences));
    NullPainter painter;
    {
        std::shared_ptr<Table> view = gf::make_control<Table>(gf::StableId("table"));
        (*view).game.deal(Kind::freecell, 42);
        std::shared_ptr<OffsetHost> host =
            gf::make_control<OffsetHost>(gf::StableId("offset"), view);
        gf::Window window(host, {1320, 980});
        window.perform_layout();
        (*view).activate();
        int card = (*view).game.state.piles[0].back().id;
        point(window, *view, gf::PointerAction::down, {80, 500});
        point(window, *view, gf::PointerAction::move, {80, 180});
        point(window, *view, gf::PointerAction::up, {80, 180});
        assert((*view).game.state.piles[16].size() == 1 &&
               (*view).game.state.piles[16].back().id == card);
    }
    {
        std::shared_ptr<SudokuView> view = gf::make_control<SudokuView>(gf::StableId("sudoku"));
        Sudoku fixture;
        fixture.seed = "nested-click";
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x)
                fixture.solution[y * 9 + x] = 1 + (x + y * 3 + y / 3 + 4) % 9;
        fixture.puzzle = fixture.solution;
        fixture.grid.values = fixture.solution;
        fixture.puzzle[0] = fixture.grid.values[0] = 0;
        (*view).game = fixture;
        std::shared_ptr<OffsetHost> host =
            gf::make_control<OffsetHost>(gf::StableId("offset"), view);
        gf::Window window(host, {1320, 980});
        window.perform_layout();
        (*view).activate();
        click(window, *view, {302, 122}, gf::PointerButton::secondary);
        assert((*view).game.grid.notes[0] == 1 && (*view).game.errors == 0);
        click(window, *view, {302, 122});
        assert((*view).game.grid.values[0] == 1 && (*view).game.errors == 1);
        (*view).run_command("undo"); // Undo lives in the PlaySuite capsule.
        assert((*view).game.grid.values[0] == 0 && (*view).game.grid.notes[0] == 1 &&
               (*view).game.errors == 1);
        Sudoku restored;
        assert(restored.load(cabinet_path().parent_path() / "sudoku-v1.txt") &&
               restored.errors == 1 && restored.grid.notes[0] == 1);
    }
    for (int kind = 0; kind < 8; ++kind) {
        std::shared_ptr<PuzzleView> view =
            gf::make_control<PuzzleView>(gf::StableId("puzzle"), static_cast<PuzzleKind>(kind));
        (*view).game.deal(42);
        std::shared_ptr<OffsetHost> host =
            gf::make_control<OffsetHost>(gf::StableId("offset"), view);
        gf::Window window(host, {1320, 980});
        window.perform_layout();
        (*view).activate();
        static_cast<void>(window.paint(painter));
        PuzzleGame& game = (*view).game;
        if ((game.kind == PuzzleKind::gems || game.kind == PuzzleKind::untangle) && (*view).board().x > 8) {
            // A press on the background beside the board hits nothing and changes nothing, so
            // it marks and publishes nothing (the class of the click that republished a whole
            // game and repainted every control above it). The pointer arrives first, so that
            // only the press and the release are measured.
            const gf::Point beside{(*view).board().x * .5, (*view).board().y + (*view).board().height * .5};
            point(window, *view, gf::PointerAction::move, beside);
            window.perform_layout();
            static_cast<void>(window.take_damage());
            static_cast<void>(window.paint(painter));
            static_cast<void>(window.take_damage());
            point(window, *view, gf::PointerAction::down, beside);
            point(window, *view, gf::PointerAction::up, beside);
            window.perform_layout();
            assert(window.take_damage().empty());
        }
        if (game.kind == PuzzleKind::gems) {
            std::array<int, 96> before = game.state.grid;
            int a = 0, b = 1;
            bool found = false;
            for (int i = 0; i < 63 && !found; ++i) {
                if (i % 8 == 7)
                    continue;
                PuzzleGame candidate = game;
                if (!candidate.gem_swap(i, i + 1)) {
                    a = i;
                    b = i + 1;
                    found = true;
                }
            }
            assert(found);
            point(window, *view, gf::PointerAction::down,
                  {(*view).board().x + (a % 8 + .5) * (*view).board().width / 8,
                   (*view).board().y + (a / 8 + .5) * (*view).board().height / 8});
            point(window, *view, gf::PointerAction::up,
                  {(*view).board().x + (b % 8 + .5) * (*view).board().width / 8,
                   (*view).board().y + (b / 8 + .5) * (*view).board().height / 8});
            assert(game.state.grid == before && game.state.moves == 0 &&
                   game.message.find("does not") != std::string::npos);
            // A click picks a gem; a click on its neighbor swaps the two.
            const gf::Point at_a{(*view).board().x + (a % 8 + .5) * (*view).board().width / 8,
                                 (*view).board().y + (a / 8 + .5) * (*view).board().height / 8};
            const gf::Point at_b{(*view).board().x + (b % 8 + .5) * (*view).board().width / 8,
                                 (*view).board().y + (b / 8 + .5) * (*view).board().height / 8};
            game.message.clear();
            point(window, *view, gf::PointerAction::down, at_a);
            point(window, *view, gf::PointerAction::up, at_a);
            assert(game.message.empty());
            point(window, *view, gf::PointerAction::down, at_b);
            assert(game.state.grid == before && game.message.find("does not") != std::string::npos);
            point(window, *view, gf::PointerAction::up, at_b);
            // Dragging the gem itself most of a cell toward its neighbor commits the swap.
            game.message.clear();
            point(window, *view, gf::PointerAction::down, at_a);
            point(window, *view, gf::PointerAction::move, {at_a.x + 4, at_a.y});
            assert(game.message.empty());
            point(window, *view, gf::PointerAction::move,
                  {at_a.x + (*view).board().width / 8 * .8, at_a.y});
            assert(game.message.find("does not") != std::string::npos);
            point(window, *view, gf::PointerAction::up,
                  {at_a.x + (*view).board().width / 8 * .8, at_a.y});
        }
        if (game.kind == PuzzleKind::pegs) {
            static_cast<void>(window.request_focus(view));
            static_cast<void>(window.dispatch_text({"a"}));
            static_cast<void>(window.dispatch_text({"a"}));
            PuzzleGame restored(game.kind);
            assert(restored.load(cabinet_path().parent_path() / "four_pegs-v1.txt"));
            assert(restored.state.marks[0] == 1 && restored.state.marks[1] == 1);
            static_cast<void>(window.dispatch_text({"b"}));
            static_cast<void>(window.dispatch_text({"c"}));
            assert((*button(*view, "four-pegs.action.3")).perform_click());
            assert(game.state.stage == 1 && game.state.grid[0] == 1 && game.state.grid[1] == 1 &&
                   game.state.grid[2] == 2 && game.state.grid[3] == 3);
        }
        if (game.kind == PuzzleKind::atom) {
            const gf::Rect board = (*view).board();
            click(window, *view,
                  {board.x + board.width / 6 * 1.5, board.y + board.height / 6 * .5});
            assert(game.state.moves == 1 && game.state.aux[0] != -99);
            click(window, *view,
                  {board.x + board.width / 6 * 1.5, board.y + board.height / 6 * 1.5});
            assert(game.state.grid[0] == 1);
        }
        if (game.kind == PuzzleKind::solve) {
            click(window, *view, {(*view).board().x + 10, (*view).board().y + 10});
            int occupied = 0;
            for (int i = 0; i < 64; ++i)
                occupied += game.state.grid[i] != 0;
            assert(occupied == static_cast<int>(game.piece_cells(0, 0, false).size()) &&
                   game.state.moves == 1);
        }
        if (game.kind == PuzzleKind::cube) {
            // Trace from a colored source onto a neighboring cell with real pointer events,
            // including a step that folds across the cube's edge.
            int source = -1, next = -1;
            for (int c = 0; c < 96 && next < 0; ++c) {
                if (!PuzzleGame::cube_playable(c) || !game.state.marks[c] ||
                    !(*view).cube_cell_point(c))
                    continue;
                for (int n = 0; n < 96; ++n)
                    if (PuzzleGame::cube_playable(n) && !game.state.marks[n] &&
                        PuzzleGame::cube_adjacent(c, n) && (*view).cube_cell_point(n)) {
                        source = c;
                        next = n;
                        break;
                    }
            }
            assert(source >= 0 && next >= 0);
            const gf::Point a = *(*view).cube_cell_point(source),
                            b = *(*view).cube_cell_point(next);
            point(window, *view, gf::PointerAction::down, a);
            for (int k = 1; k <= 8; ++k)
                point(window, *view, gf::PointerAction::move,
                      {a.x + (b.x - a.x) * k / 8, a.y + (b.y - a.y) * k / 8});
            point(window, *view, gf::PointerAction::up, b);
            const int pair = game.cube_pair(source);
            assert(pair > 0 && game.state.paths[pair - 1].size() == 2 &&
                   game.state.paths[pair - 1][1] == next);
        }
        if (game.kind == PuzzleKind::sticks) {
            click(window, *view,
                  {(*view).board().x + (*view).board().width / 2,
                   (*view).board().y + (*view).board().height / 2});
            assert(game.state.grid[18] == 1);
        }
        assert(game.invariant());
    }
    {
        PuzzleGame cube(PuzzleKind::cube);
        cube.deal(42);
        PuzzleRaster raster;
        raster.resize(300, 300);
        for (double yaw : {.4, .75, 1.1})
            for (double pitch : {-.78, -.56, -.34}) {
                raster.cube(cube, yaw, pitch, -1);
                std::set<int> faces, cells;
                for (int cell : raster.ids)
                    if (cell >= 0) {
                        assert(PuzzleGame::cube_playable(cell));
                        faces.insert(cell / 16);
                        cells.insert(cell);
                    }
                assert((faces == std::set<int>{0, 3, 4}));
                assert(cells.size() == 48);
            }
    }
    {
        std::shared_ptr<Collection> collection =
            gf::make_control<Collection>(gf::StableId("collection"));
        gf::Window window(collection, {1180, 800});
        window.perform_layout();
        struct FindChild {

            std::shared_ptr<gf::Control> operator()(gf::Control& root,
                                                    const std::string& id) const {
                for (const std::shared_ptr<gf::Control>& c : root.children())
                    if ((*c).stable_id().value() == id)
                        return c;
                return {};
            }
        };
        FindChild child{};
        std::shared_ptr<gf::Control> shelf = child(*collection, "collection.shelf"),
                                     capsule = child(*collection, "collection.capsule"),
                                     eggy = child(*collection, "collection.eggy"),
                                     cards = child(*collection, "collection.cards");
        assert(shelf && capsule && !eggy && !cards);
        // The shell's own five; no game yet. The business card in the hand is GUI.Forms' (cp33),
        // in the window's own modal layer, not a child of the shell.
        assert(!child(*collection, "collection.business-card"));
        assert(!(*collection).card_open());
        assert((*collection).children().size() == 5);
        assert((*shelf).visible.read() && !(*capsule).visible.read());
        // The shell's pointer release regions (cp33's relative pointer): on the shelf only the
        // help link, the capsule being hidden.
        assert(window.pointer_release_regions().size() == 1);
        // PlaySuite lists all thirteen games in one place, with no categories.
        for (Entry entry : entries)
            assert(button(*shelf, "shelf.box." + std::to_string(static_cast<int>(entry))) &&
                   (*button(*shelf, "shelf.box." + std::to_string(static_cast<int>(entry)))).visible.read());
        assert(!button(*shelf, "collection.category.0"));
        assert(!std::filesystem::exists(scratch / "eggy-v1.txt"));
        const std::string eggy_box = "shelf.box." + std::to_string(static_cast<int>(Entry::eggy));
        assert((*button(*shelf, eggy_box)).perform_click()); // one click opens the box
        assert((*button(*shelf, eggy_box)).selected.read());
        eggy = child(*collection, "collection.eggy");
        assert(eggy);
        window.perform_layout();
        assert(!(*shelf).visible.read() && (*eggy).visible.read() && (*capsule).visible.read());
        // In a game the capsule and the help link stay clickable over a held pointer.
        assert(window.pointer_release_regions().size() == 2);
        {
            // The capsule is a GUI.Forms composite: its pill is the document's part, and its
            // title the document's label, showing the game's name in the capsule's face (the
            // app-loaded Barlow Condensed with GAMES_GUI_FORMS_APP_FONTS, the bundled control
            // face without it), laid out after the back button.
            const std::shared_ptr<CommandCapsule> composite = std::static_pointer_cast<CommandCapsule>(capsule);
            assert((*composite).type_name() == "command_capsule"); // the registered (snake case) name
            assert(!(*composite).part_bounds("pill").empty());
            const std::shared_ptr<gf::Label> title = std::dynamic_pointer_cast<gf::Label>((*composite).child("title"));
            assert(title && (*title).text.read() == (*composite).read_title() && !(*title).text.read().empty());
            // The label's own font (unset would mean inherited): the capsule sets it.
            const stxlib::Optional<gf::FontSpec> own_font = (*title).font.read();
            assert(own_font.present());
            const gf::FontSpec font = *own_font.value();
            assert(font.weight == 700 && font.role == gf::FontRole::control);
#if defined(GAMES_GUI_FORMS_APP_FONTS)
            // The family is the app-loaded Barlow Condensed, live, and the composite's context
            // keeps it (a stock control's interface context would drop it).
            assert(font.family != gf::FontFamilyId{} && font.family == gf::app_font_family_named("Barlow Condensed"));
            assert(gf::app_font_family_state(font.family) == gf::AppFontState::live);
            assert(gf::admit_font(font, gf::FontContext::composite).family == font.family);
            assert(gf::admit_font(font, gf::FontContext::factory_bundle).family == gf::FontFamilyId{});
#endif
            assert((*title).visible.read() && (*title).arranged_bounds().x > (*button(*capsule, "capsule.back")).arranged_bounds().x);
        }
        {
            // Retained mode: between its ends the capsule's opening lays out the capsule alone,
            // never the shell or the game below it (the class: an animation laying out the
            // table every frame). Only the ends place the capsule again.
            CommandCapsule& pill = *std::static_pointer_cast<CommandCapsule>(capsule);
            pill.fold();
            (*collection).invalidate(gf::Dirty::layout);
            window.perform_layout();
            // An end places the capsule again, as the app's tick does: the capsule's slot
            // alone, never the shell (its arrange would be one more control arranged).
            assert(pill.step(.02, true, false) == CommandCapsule::Step::end);
            {
                const gf::MetricsSnapshot before = window.metrics_snapshot();
                (*collection).place_capsule();
                window.perform_layout();
                const gf::MetricsSnapshot after = window.metrics_snapshot();
                assert(after.controls_measured == before.controls_measured);
                assert(after.controls_arranged - before.controls_arranged <= 1U + pill.children().size());
            }
            // A frame paints the pill; it lays out only when the pill reaches a button's slot
            // (the class: a layout pass per animation frame).
            int painted_only = 0;
            for (int frame = 0; frame < 8; ++frame) {
                const gf::MetricsSnapshot before = window.metrics_snapshot();
                assert(pill.step(.004, true, false) == CommandCapsule::Step::frame);
                const gf::Dirty marks = pill.frame_marks();
                pill.invalidate(marks);
                window.perform_layout();
                const gf::MetricsSnapshot after = window.metrics_snapshot();
                assert(after.controls_measured == before.controls_measured);
                assert(after.controls_arranged - before.controls_arranged <= 1U + pill.children().size());
                if ((marks & gf::Dirty::arrange) == gf::Dirty::none) {
                    assert(after.arrange_passes == before.arrange_passes);
                    painted_only = painted_only + 1;
                }
            }
            assert(painted_only > 0);
            // The motion settles open: every slot the open pill holds is placed, the shell's
            // settings switch (the last slot) included (the class: a command missing on a
            // game's first open and shown on its reopen, as the opened capsule kept its
            // slot and was never arranged at rest).
            CommandCapsule::Step settled = CommandCapsule::Step::frame;
            for (int frame = 0; frame < 400 && settled != CommandCapsule::Step::end; ++frame) {
                settled = pill.step(.02, true, false);
                if (settled == CommandCapsule::Step::frame) {
                    pill.invalidate(pill.frame_marks());
                    window.perform_layout();
                }
            }
            assert(settled == CommandCapsule::Step::end && pill.open());
            (*collection).place_capsule();
            window.perform_layout();
            int placed = 0;
            for (const std::shared_ptr<gf::Control>& part : pill.children()) {
                if (!std::dynamic_pointer_cast<SuiteButton>(part))
                    continue;
                const gf::Rect at = (*part).arranged_bounds();
                assert(at.width > 0 && at.height > 0);
                placed = placed + 1;
            }
            assert(placed > 0 && button(*capsule, "capsule.settings"));
            assert((*button(*capsule, "capsule.settings")).arranged_bounds().width > 0);
            pill.fold();
            (*collection).invalidate(gf::Dirty::layout);
            window.perform_layout();
        }
        {
            // A real click, through the window's hit test (not an accessibility press), reaches a
            // capsule button over the game: the games lie below the capsule in z-order.
            const stxlib::Optional<std::size_t> capsule_place = (*collection).child_index_from_top((*capsule).runtime_id());
            const stxlib::Optional<std::size_t> game_place = (*collection).child_index_from_top((*eggy).runtime_id());
            assert(capsule_place.present() && game_place.present() && *capsule_place.value() < *game_place.value());
            const std::shared_ptr<SuiteButton> more = std::static_pointer_cast<SuiteButton>(button(*capsule, "capsule.more"));
            const gf::Rect more_bounds = (*more).arranged_bounds();
            const gf::Point middle{more_bounds.width * .5, more_bounds.height * .5};
            assert(!(*more).checked());
            click(window, *more, middle);
            assert((*more).checked());
            window.perform_layout();
            click(window, *more, middle);
            assert(!(*more).checked());
        }
        assert(!std::filesystem::exists(scratch / "eggy-v1.txt"));
        click(window, *eggy, {200, 200}); // Begin the first climb, using nested coordinates.
        assert((*button(*capsule, "capsule.back")).perform_click());
        assert((*shelf).visible.read() && !(*eggy).visible.read() && !(*capsule).visible.read());
        eggy::SaveData restored;
        assert(eggy::load_save(scratch / "eggy-v1.txt", restored));
        // Each card game is its own box and opens the shared table on that game.
        for (Entry e : {Entry::spider, Entry::freecell, Entry::hearts, Entry::solitaire}) {
            (*collection).open_entry(e);
            cards = child(*collection, "collection.cards");
            window.perform_layout();
            assert((*cards).visible.read() && !(*shelf).visible.read());
            assert(static_cast<int>((*std::static_pointer_cast<Table>(cards)).game.state.kind) ==
                   static_cast<int>(e));
            assert(button(*capsule, "capsule.cmd.new") && button(*capsule, "capsule.cmd.undo"));
            // Patience games offer Easy, Medium and Hard deals on the Settings screen, not
            // in the capsule; Hearts has no levels. Every card game shows the card backs.
            Table& table = *std::static_pointer_cast<Table>(cards);
            assert(table.uses_card_backs());
            assert(!button(*capsule, "capsule.cmd.level") && !button(*capsule, "capsule.cmd.options"));
            struct LevelValue {
                const Table& table;
                int operator()() const {
                    for (const GameSetting& setting : table.settings())
                        if (setting.id == "level") {
                            assert(setting.kind == GameSetting::Kind::choice &&
                                   setting.choices.size() == 3);
                            return static_cast<int>(setting.value);
                        }
                    return -1;
                }
            };
            const LevelValue level{table};
            if (e == Entry::hearts)
                assert(level() == -1);
            else {
                const int before = level();
                assert(before >= 0 && before < 3);
                table.change_setting("level", (before + 1) % 3);
                assert(level() == (before + 1) % 3);
                table.change_setting("level", before);
                assert(level() == before);
            }
            if (e == Entry::solitaire) {
                const int draw = table.game.state.draw_count;
                table.change_setting("draw", draw == 1 ? 1 : 0);
                assert(table.game.state.draw_count == (draw == 1 ? 3 : 1));
                table.change_setting("draw", draw == 1 ? 0 : 1);
                assert(table.game.state.draw_count == draw);
            }
            (*collection).show_shelf();
        }
        // Hovering opens the capsule; tests advance its opening directly.
        struct OpenCapsule {
            const std::shared_ptr<gf::Control>& capsule;
            const std::shared_ptr<Collection>& collection;
            gf::Window& window;
            void operator()() const {
                (*std::static_pointer_cast<CommandCapsule>(capsule)).step(1.0, true, true);
                (*collection).invalidate(gf::Dirty::layout);
                window.perform_layout();
            }
        };
        OpenCapsule open_capsule{capsule, collection, window};
        struct VisitGame {
            const FindChild& child;
            const std::shared_ptr<Collection>& collection;
            const std::shared_ptr<gf::Control>& shelf;
            gf::Window& window;
            std::shared_ptr<gf::Control> operator()(Entry e, const std::string& id) const {
                std::shared_ptr<gf::Control> view = child(*collection, id);
                assert(!view || !(*view).visible.read());
                const std::string box = "shelf.box." + std::to_string(static_cast<int>(e));
                assert((*button(*shelf, box)).perform_click());
                window.perform_layout();
                view = child(*collection, id);
                assert(view && !(*shelf).visible.read() && (*view).visible.read());
                return view;
            }
        };
        VisitGame visit{child, collection, shelf, window};
        std::shared_ptr<gf::Control> switchbox = visit(Entry::switchbox, "switchbox.view");
        assert((*button(*capsule, "capsule.back")).perform_click());
        assert((*shelf).visible.read() && !(*switchbox).visible.read());
        // The retired puzzle-view versions of Four Pegs and Atom Probe are never offered.
        assert(!child(*collection, "collection.puzzle.4") &&
               !child(*collection, "collection.puzzle.3"));
        std::shared_ptr<gf::Control> fourpegs = visit(Entry::pegs, "fourpegs.view");
        assert(!(*switchbox).visible.read());
        // Hosted explanations open the shared document, not the game's former popup.
        open_capsule();
        assert(!button(*capsule, "capsule.cmd.help"));
        (*std::static_pointer_cast<fp::FourPegsView>(fourpegs)).host_command("help");
        assert((*collection).help_open());
        assert(window.active_focus_scope_root() == child(*collection, "collection.help-book"));
        // The business card (GUI.Forms' since cp33) comes out of help into the hand, its
        // remarks from the shell's remark source (GUI.Forms' card says them around itself
        // while the pointer stays over it), and goes back with help. The page card in help lies
        // under the book's heading band (set_heading_band).
        {
            const std::shared_ptr<gf::Control> book = child(*collection, "collection.help-book");
            const std::shared_ptr<gf::BusinessCard> page =
                std::dynamic_pointer_cast<gf::BusinessCard>(child(*book, "help.business-card"));
            assert(page && (*page).heading_band_bottom().present());
        }
        assert(gf::business_card_remark_source().context == collection.get());
        // The card's layer lies outside the help book, so help's contained scope gives way to
        // the card's own while it is out, and comes back when it goes.
        (*collection).show_card();
        assert((*collection).card_open() && gf::business_card_shown(window));
        assert(window.focus_scope_depth() == 1 &&
               window.active_focus_scope_root() != child(*collection, "collection.help-book"));
        (*collection).close_card();
        assert(!(*collection).card_open() && (*collection).help_open() && window.focus_scope_depth() == 1);
        assert(window.active_focus_scope_root() == child(*collection, "collection.help-book"));
        (*collection).show_card();
        assert((*collection).card_open() && gf::business_card_shown(window));
        const std::shared_ptr<gf::BusinessCard> hand = gf::shown_business_card(window);
        assert(hand && (*hand).presentation() == gf::BusinessCardPresentation::hand);
        (*collection).close_help();
        assert(!(*collection).card_open() && window.focus_scope_depth() == 0);
        assert((*std::static_pointer_cast<fp::FourPegsView>(fourpegs)).host_panel().empty());
        assert((*button(*capsule, "capsule.back")).perform_click());
        assert((*shelf).visible.read() && !(*fourpegs).visible.read());
        std::shared_ptr<gf::Control> atomprobe = visit(Entry::atom, "atomprobe.view");
        assert(!(*fourpegs).visible.read());
        open_capsule();
        assert((*button(*capsule, "capsule.cmd.scores")).perform_click());
        assert((*std::static_pointer_cast<ap::AtomProbeView>(atomprobe)).host_panel() == "scores");
        assert((*button(*capsule, "capsule.back")).perform_click());
        assert((*shelf).visible.read() && !(*atomprobe).visible.read());
        for (Entry entry : {Entry::koikoi, Entry::parrots, Entry::liarsdice, Entry::penthesheep,
                            Entry::rockstack}) {
            (*collection).open_entry(entry);
            window.perform_layout();
            open_capsule();
            const std::string id = entry == Entry::koikoi ? "rules" : "help";
            assert(!button(*capsule, "capsule.cmd." + id));
            CommandSource* source = nullptr;
            for (const std::shared_ptr<gf::Control>& candidate : (*collection).children())
                if ((*candidate).visible.read()) {
                    CommandSource* match = dynamic_cast<CommandSource*>(candidate.get());
                    if (match)
                        source = match;
                }
            assert(source);
            (*source).run_command(id);
            assert((*collection).help_open());
            (*collection).close_help();
            for (const GameCommand& command : (*source).commands())
                if (command.id == id)
                    assert(!command.checked);
            assert((*button(*capsule, "capsule.back")).perform_click());
        }
        (*collection).open_entry(Entry::atom);
        (*collection).show_shelf();
    }
    {
        // Reopening resumes where the player left: in a game, or on the shelf.
        std::shared_ptr<Collection> collection =
            gf::make_control<Collection>(gf::StableId("collection.resume"));
        assert((*collection).shelf_open() && (*collection).active() == Entry::atom);
        (*collection).open_entry(Entry::gems);
    }
    {
        std::shared_ptr<Collection> collection =
            gf::make_control<Collection>(gf::StableId("collection.resume2"));
        assert(!(*collection).shelf_open() && (*collection).active() == Entry::gems);
    }
    {
        // One source of truth: whatever changes a master, every switch shows it at once,
        // on the shelf and in the capsule, without switching games.
        std::shared_ptr<Collection> collection =
            gf::make_control<Collection>(gf::StableId("collection.masters"));
        gf::Window window(collection, {1100, 760});
        window.perform_layout();
        SettingsStore& store = SettingsStore::shared();
        const std::shared_ptr<SuiteButton> shelf_sound =
            std::static_pointer_cast<SuiteButton>(button(*collection, "shelf.sound"));
        const std::shared_ptr<SuiteButton> capsule_sound =
            std::static_pointer_cast<SuiteButton>(button(*collection, "capsule.sound"));
        const std::shared_ptr<SuiteButton> capsule_music =
            std::static_pointer_cast<SuiteButton>(button(*collection, "capsule.music"));
        assert(shelf_sound && capsule_sound && capsule_music && button(*collection, "capsule.settings") &&
               button(*collection, "shelf.settings"));
        (*collection).open_entry(Entry::solitaire);
        window.perform_layout();
        // Open the capsule, as hovering does, so its switches can be pressed.
        for (const std::shared_ptr<gf::Control>& c : (*collection).children())
            if ((*c).stable_id().value() == "collection.capsule") {
                (*std::static_pointer_cast<CommandCapsule>(c)).step(1.0, true, true);
                (*collection).invalidate(gf::Dirty::layout);
            }
        window.perform_layout();
        const bool sound = store.values().sound;
        assert((*capsule_sound).crossed() == !sound && (*shelf_sound).crossed() == !sound);
        store.toggle_sound(); // as a game's own menu or the Settings screen would
        assert((*capsule_sound).crossed() == sound && (*shelf_sound).crossed() == sound);
        assert((*capsule_sound).accessible_name.read() == (sound ? "Sound off" : "Sound on"));
        // M, and the capsule's own switch, go through the same store.
        const bool music = store.values().music;
        gf::KeyEvent key;
        key.physical_key = gf::PhysicalKey::m;
        assert(window.dispatch_key(key));
        assert(store.values().music == !music && (*capsule_music).crossed() == music);
        assert((*capsule_music).perform_click());
        assert(store.values().music == music && (*capsule_music).crossed() == !music);
        // The Settings screen: the cog opens it over the game; its controls are the masters.
        assert((*button(*collection, "capsule.settings")).perform_click());
        window.perform_layout();
        assert((*collection).settings_open() && window.focus_scope_depth() == 1);
        assert((*std::static_pointer_cast<SuiteButton>(button(*collection, "capsule.settings"))).checked());
        std::shared_ptr<SettingsSheet> sheet;
        for (const std::shared_ptr<gf::Control>& c : (*collection).children())
            if (std::dynamic_pointer_cast<SettingsSheet>(c))
                sheet = std::static_pointer_cast<SettingsSheet>(c);
        assert(sheet && (*sheet).visible.read());
        struct FindNamed {
            std::shared_ptr<gf::Control> operator()(gf::Control& root, const std::string& suffix) const {
                for (const std::shared_ptr<gf::Control>& c : root.children()) {
                    const std::string_view id = (*c).stable_id().value();
                    if (id.size() >= suffix.size() && id.substr(id.size() - suffix.size()) == suffix)
                        return c;
                    const std::shared_ptr<gf::Control> nested = (*this)(*c, suffix);
                    if (nested)
                        return nested;
                }
                return {};
            }
        };
        FindNamed named{};
        const std::shared_ptr<gf::CheckBox> music_box =
            std::dynamic_pointer_cast<gf::CheckBox>(named(*sheet, ".check.music"));
        const std::shared_ptr<SettingSlider> music_slider =
            std::dynamic_pointer_cast<SettingSlider>(named(*sheet, ".slider.music"));
        const std::shared_ptr<SettingSlider> sound_slider =
            std::dynamic_pointer_cast<SettingSlider>(named(*sheet, ".slider.sound"));
        assert(music_box && music_slider && sound_slider);
        assert((*music_box).checked.read() == store.values().music);
        assert((*music_box).perform_click());
        assert(store.values().music == !music && (*music_box).checked.read() == !music &&
               (*capsule_music).crossed() == music);
        // Volumes: the slider moves the master and every audio path's gain with it.
        (*music_slider).value = 50;
        assert(std::abs(store.values().music_volume - .5) < 1e-9);
        assert(std::abs(bus_gain(AudioBus::music) - .25) < 1e-9);
        (*sound_slider).value = 80;
        assert(std::abs(bus_gain(AudioBus::sound) - .64) < 1e-9);
        assert(std::abs(bus_gain(AudioBus::music) - .25) < 1e-9);
        // A change elsewhere moves the slider.
        SuiteSettings next = store.values();
        next.music_volume = .7;
        store.set(next);
        assert(std::abs((*music_slider).value.read() - 70) < 1e-9);
        // Card games choose the shared card back here; the table draws it at once.
        const std::shared_ptr<gf::Button> ruby = std::dynamic_pointer_cast<gf::Button>(named(*sheet, ".back.1"));
        assert(ruby && (*ruby).perform_click() && store.values().card_back == 1);
        Cabinet mirrored;
        assert(load_cabinet(cabinet_path(), mirrored) && mirrored.back == 1);
        // The game's own section: Draw and Deals for Solitaire, as choices.
        const std::shared_ptr<SuiteButton> three =
            std::dynamic_pointer_cast<SuiteButton>(named(*sheet, ".chip.game.draw.1"));
        assert(three);
        std::shared_ptr<Table> table;
        for (const std::shared_ptr<gf::Control>& c : (*collection).children())
            if ((*c).stable_id().value() == "collection.cards")
                table = std::static_pointer_cast<Table>(c);
        assert(table);
        const int draw = (*table).game.state.draw_count;
        assert((*three).checked() == (draw == 3));
        assert((*three).perform_click() && (*table).game.state.draw_count == 3 && (*three).checked());
        // Escape closes it and hands the keyboard back.
        key.physical_key = gf::PhysicalKey::escape;
        assert(window.dispatch_key(key));
        assert(!(*collection).settings_open() && window.focus_scope_depth() == 0);
        assert(!(*std::static_pointer_cast<SuiteButton>(button(*collection, "capsule.settings"))).checked());
        // The shelf has the same screen, with the masters only.
        (*collection).show_shelf();
        window.perform_layout();
        assert((*button(*collection, "shelf.settings")).perform_click());
        window.perform_layout();
        assert((*collection).settings_open() && !named(*sheet, ".back.1") && !named(*sheet, ".chip.game.draw.0"));
        (*collection).dispatch_command("settings");
        assert(!(*collection).settings_open());
        store.set(SuiteSettings{});
    }
    {
        // Every game must keep its commands usable at the supported minimum size.
        std::shared_ptr<Collection> collection =
            gf::make_control<Collection>(gf::StableId("collection.small"));
        gf::Window window(collection, {600, 420});
        std::shared_ptr<CommandCapsule> capsule;
        for (const std::shared_ptr<gf::Control>& child : (*collection).children())
            if ((*child).stable_id().value() == "collection.capsule")
                capsule = std::static_pointer_cast<CommandCapsule>(child);
        assert(capsule);
        for (Entry entry : entries) {
            (*collection).open_entry(entry);
            window.perform_layout();
            // The same corner link and shortcuts work over every render path.
            const std::shared_ptr<gf::Button> help = button(*collection, "collection.help");
            assert(help && (*help).visible.read());
            // The link must be what the press finds there; a game control laid over it
            // would take the click. Say which game and which control, then fail.
            const gf::Control::Ptr under = window.hit_test((*help).point_to_window({18, 18}));
            if (under != help)
                std::cerr << "collection_ui: over " << entry_info(entry).title << ", the help link's press goes to "
                          << (under ? std::string((*under).stable_id().value()) : std::string("nothing")) << '\n';
            click(window, *help, {18, 18});
            if (!(*collection).help_open())
                std::cerr << "collection_ui: the help link did not open help over " << entry_info(entry).title
                          << '\n';
            assert((*collection).help_open());
            window.perform_layout();
            painter.text_seen.clear();
            static_cast<void>(window.paint(painter));
            assert(painter.text_seen.contains("PlaySuite · Help"));
            assert(painter.text_seen.contains(entry_info(entry).title));
            assert(painter.text_seen.contains("×"));
            std::shared_ptr<HelpPages> pages;
            for (const std::shared_ptr<gf::Control>& child : (*collection).children())
                if (std::dynamic_pointer_cast<HelpBook>(child))
                    for (const std::shared_ptr<gf::Control>& page : (*child).children())
                        if (std::dynamic_pointer_cast<HelpPages>(page))
                            pages = std::static_pointer_cast<HelpPages>(page);
            assert(pages);
            gf::KeyEvent key;
            key.physical_key = gf::PhysicalKey::page_down;
            assert(window.dispatch_key(key));
            window.perform_layout();
            assert((*pages).scroll_position().y > 0);
            key.physical_key = gf::PhysicalKey::page_up;
            assert(window.dispatch_key(key));
            window.perform_layout();
            assert((*pages).scroll_position().y == 0);
            key.physical_key = gf::PhysicalKey::m;
            Cabinet before, after;
            assert(load_cabinet(cabinet_path(), before));
            assert(window.dispatch_key(key));
            assert(load_cabinet(cabinet_path(), after) && after.music != before.music);
            assert((*collection).help_open() && window.focus_scope_depth() == 1);
            key.repeat = true;
            assert(window.dispatch_key(key));
            assert(load_cabinet(cabinet_path(), after) && after.music != before.music);
            key.repeat = false;
            assert(window.dispatch_key(key));
            key.physical_key = gf::PhysicalKey::h;
            assert(window.dispatch_key(key));
            assert(!(*collection).help_open() && window.focus_scope_depth() == 0);
            assert(window.dispatch_key(key));
            assert((*collection).help_open());
            key.physical_key = gf::PhysicalKey::escape;
            assert(window.dispatch_key(key));
            assert(!(*collection).help_open());
            // Every game has the shared Settings screen, inside the minimum window, with
            // its controls in one keyboard scope; Escape closes it.
            (*collection).dispatch_command("settings");
            window.perform_layout();
            assert((*collection).settings_open() && window.focus_scope_depth() == 1);
            for (const std::shared_ptr<gf::Control>& c : (*collection).children())
                if (std::dynamic_pointer_cast<SettingsSheet>(c)) {
                    const gf::Rect r = (*c).client_rectangle();
                    const gf::Point top = (*c).point_to_window({0, 0});
                    assert(top.x >= 0 && top.y >= 0 && top.x + r.width <= 600 && top.y + r.height <= 420);
                    const std::shared_ptr<gf::Control> focus = window.focused_control();
                    assert(focus && (*focus).focusable.read());
                    painter.text_seen.clear();
                    static_cast<void>(window.paint(painter));
                    assert(painter.text_seen.contains(std::string(entry_info(entry).title) + " · Settings"));
                }
            key.physical_key = gf::PhysicalKey::tab;
            key.repeat = false;
            assert(window.dispatch_key(key));
            key.physical_key = gf::PhysicalKey::escape;
            assert(window.dispatch_key(key));
            assert(!(*collection).settings_open() && window.focus_scope_depth() == 0);
            // Invoke through hit-testing, not perform_click(): a game painted
            // above the capsule must not steal its Back button's pointer input.
            const std::shared_ptr<gf::Button> back = button(*capsule, "capsule.back");
            assert(back && (*back).visible.read());
            gf::Rect back_bounds = (*back).client_rectangle();
            click(window, *back, {back_bounds.width * .5, back_bounds.height * .5});
            assert((*collection).shelf_open());
            (*collection).open_entry(entry);
            window.perform_layout();
            const gf::Point folded_back = (*back).point_to_window({0, 0});
            (*capsule).step(1.0, true, true);
            (*collection).invalidate(gf::Dirty::layout);
            window.perform_layout();
            const gf::Point expanded_back = (*back).point_to_window({0, 0});
            assert(folded_back.x == expanded_back.x && folded_back.y == expanded_back.y);
            const gf::Rect bounds = (*capsule).client_rectangle();
            for (const std::shared_ptr<gf::Control>& child : (*capsule).children()) {
                assert((*child).visible.read());
                const gf::Rect rect = (*child).client_rectangle();
                const gf::Point bottom = (*child).point_to_window({rect.width, rect.height});
                const gf::Point top = (*child).point_to_window({0, 0});
                const gf::Point parent_bottom =
                    (*capsule).point_to_window({bounds.width, bounds.height});
                assert(top.x >= 0 && top.y >= 0 && bottom.x <= 600 && bottom.y <= 420);
                assert(bottom.y <= parent_bottom.y);
            }
            back_bounds = (*back).client_rectangle();
            click(window, *back, {back_bounds.width * .5, back_bounds.height * .5});
            assert((*collection).shelf_open());
        }
    }
    std::filesystem::remove_all(scratch);
    std::cout << "Nested card drag, Sudoku note/error/undo, Gems rejection, peg draft resume, "
                 "probes and placement passed.\n";
}
