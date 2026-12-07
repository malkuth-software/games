#include "thieves_view.hpp"

#include "gen.hpp"
#include "platform/audio.hpp"
#include "platform/text.hpp"
#include "help_route.hpp"

#include "gui_forms/surface_material.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ct {

namespace {
const Col kInk = hex(0x3A2A1A), kPaper = hex(0xF6EED8), kPaperDark = hex(0xE6D8B4), kLeafGreen = hex(0x5A8A34), kLeafDark = hex(0x2E5A1E);
const Col kOrange = hex(0xF08A24), kGold = hex(0xF4C430), kSilver = hex(0xC8D0D8), kBronze = hex(0xC8804A);
const char* kSeasonName[] = {"spring", "summer", "autumn", "winter", "night"};

bool script_index(std::string_view value, int limit, int& result) {
    if (value.empty() || value.size() > 7) return false;
    int number = 0;
    for (char digit : value) {
        if (digit < '0' || digit > '9') return false;
        number = number * 10 + digit - '0';
        if (number >= limit) return false;
    }
    result = number;
    return true;
}
std::uint64_t seed_now() { return static_cast<std::uint64_t>(wall_clock() * 1000) ^ 0x7417EF5ULL; }
std::string joined(const std::string& xsb) { std::string s = xsb; std::replace(s.begin(), s.end(), '\n', '|'); return s; }
std::string split(const std::string& s) { std::string x = s; std::replace(x.begin(), x.end(), '|', '\n'); return x; }

// a little pumpkin medal for the HUD and the map, in game pixels
void medal_icon(Canvas& c, double x, double y, double r, int medal) {
    const Col ring = medal == 3 ? kGold : medal == 2 ? kSilver : medal == 1 ? kBronze : hex(0xB8AC90);
    c.fill_circle(x, y, r + 1.2, hex(0x3A2A1A, .8f));
    c.fill_circle(x, y, r, medal ? kOrange : hex(0xD8CCB0));
    if (medal) {
        c.stroke_line(x, y - r + 1, x, y + r - 1, hex(0xC86010, .7f), .8);
        c.begin(); c.ellipse(x, y, r * .5, r - .8); c.stroke(hex(0xC86010, .6f), .8);
    }
    c.fill_rect(x - .6, y - r - 2, 1.4, 2.4, hex(0x5A7A22));
    c.begin(); c.circle(x, y, r + .4); c.stroke(ring, 1.4);
}
}  // namespace

ThievesView::ThievesView(gf::StableId id, Options opt) : gf::Control(std::move(id)), opt_(opt), show_(seed_now()) {
    cab_front_ = !opt_.hosted;
    focusable = true;
    // Every release over the view is a click: a quick second press is another click, not a
    // double click. (The opaque style went in GUI.Forms 0.6, audit A17.)
    set_style(gf::ControlStyles::standard_double_click, false);
    {
        gf::SurfaceMaterial none;
        none.fills = {gf::MaterialFillLayer::solid(gf::Color::rgba(0, 0, 0))};
        set_authored_surface_material(none);
    }
    accessible_name = "Catching Thieves. Raccoon bandits are raiding the bear's garden from their burrows. Push a pumpkin onto every burrow to trap them. "
                        "Arrow keys or WASD walk; walking into a pumpkin pushes it. Click a square to walk there. Z undo, R restart, H or F1 help; Hint is in the command capsule and the difficulty in Settings.";
    rng_ = seed_now() | 1;
    load_tables();
    if (load_save(save_path(opt_.dev), save_)) {
        if (migrate(save_, table_)) write_save(save_path(opt_.dev), save_);
    } else {
        save_ = SaveData{};
        save_.format = 2;
        save_.difficulty = save_.garden_tier = kTutorial;
    }
    // resume the garden in play exactly, moves and all
    bool resumed = false;
    if (save_.level >= 0) resumed = enter(save_.level, save_.history);
    else if (!save_.endless_xsb.empty()) {
        LevelEntry e;
        if (Level::parse(split(save_.endless_xsb), e.level)) {
            e.level.solution = save_.endless_solution;
            e.level.title = save_.garden_title;
            e.par = save_.garden_par;
            e.tier = tier_rule(save_.garden_tier).key;
            e.section = difficulty_name(save_.garden_tier);
            enter_fresh(e, save_.history);
            resumed = true;
        }
    }
    if (!resumed) deal();
    if (const char* sc = std::getenv("CT_SCRIPT"); sc && opt_.dev) {
        std::string all = sc;
        for (size_t pos = 0; pos < all.size();) {
            size_t end = all.find(',', pos);
            if (end == std::string::npos) end = all.size();
            const std::string item = all.substr(pos, end - pos);
            const size_t colon = item.find(':');
            if (colon != std::string::npos) script_.push_back({std::atof(item.c_str()), item.substr(colon + 1)});
            pos = end + 1;
        }
    }
}

ThievesView::~ThievesView() {
    audio_stop();
    join(hint_);
    join(gen_);
    for (std::unique_ptr<Worker>& w : retired_) join(w);
    join_field();
}

void ThievesView::join_field() {
    if (field_) { (*field_).cancel = true; if ((*field_).th.joinable()) (*field_).th.join(); }
    field_.reset();
}

// Only from the frame loop, so the field grows only while the game is in front.
void ThievesView::grow_field(Season season) {
    if (field_shown_ && field_season_ == season) return;
    if (field_ && (*field_).season == season && !(*field_).cancel) {
        if (!(*field_).done) return;
        // a field that failed to grow is not tried again for this season: the plain lawn stays
        if ((*field_).art && (*(*field_).art).ready()) garden_.set_field((*field_).art);
        field_shown_ = true;
        field_season_ = season;
        render_dirty_ = true;
        join_field();
        return;
    }
    join_field();
    field_ = std::make_unique<FieldWorker>();
    (*field_).season = season;
    (*field_).wakes = static_cast<bool>(timer_);
    (*field_).wake = worker_wake();
    (*field_).th = std::thread(&ThievesView::field_worker, field_.get());
}

games::PacedFrames::Wake ThievesView::worker_wake() const {
    return timer_ ? (*timer_).wake() : games::PacedFrames::Wake{};
}

void ThievesView::field_worker(FieldWorker* worker) {
    (*worker).art = std::make_shared<const FieldArt>(make_field((*worker).season, &(*worker).cancel));
    (*worker).done = true;
    (*worker).wake();
}

void ThievesView::join(std::unique_ptr<Worker>& w) {
    if (w) { (*w).cancellation.request_stop(); if ((*w).th.joinable()) (*w).th.join(); }
    w.reset();
}

// Tells a generator to stop and lets it wind down on its own (poll_workers joins it once it
// is done), so choosing a difficulty never waits for a garden nobody wants any more.
void ThievesView::retire(std::unique_ptr<Worker>& w) {
    if (!w) return;
    (*w).cancellation.request_stop();
    retired_.push_back(std::move(w));
}

void ThievesView::on_attached_to_window() {
    audio_start(asset_dir());
    timer_ = std::make_unique<games::PacedFrames>(*this);
    subs_.push_back((*timer_).tick().subscribe(*this, gf::Delegate<>::bind<ThievesView, &ThievesView::tick>(*this)));
    last_ = std::chrono::steady_clock::now();
    if (cab_front_ && visible.read()) (*timer_).start();
}

void ThievesView::on_detaching_from_window(gf::SurfaceRoot&) noexcept {
    try { persist(); } catch (...) {}
    if (timer_) (*timer_).stop();
    timer_.reset();
    pixels_.reset();
    pixels_attached_ = false;
    if (hint_) (*hint_).cancellation.request_stop();
    if (gen_) (*gen_).cancellation.request_stop();
    if (field_) (*field_).cancel = true;
    audio_stop();
}

void ThievesView::activate() {
    if (attached_window()) static_cast<void>((*attached_window()).request_focus(shared_from_this()));
}

void ThievesView::request_frame() {
    render_dirty_ = true;
    if (timer_ && cab_front_ && visible.read()) {
        if (!(*timer_).enabled()) last_ = std::chrono::steady_clock::now();
        (*timer_).start();
    }
}

void ThievesView::set_cabinet(bool foreground, bool music, bool sound, bool reduced) {
    const bool returning = foreground && !cab_front_;
    cab_front_ = foreground; cab_music_ = music; cab_sound_ = sound; cab_reduced_ = reduced;
    audio_cabinet(foreground, music, sound);
    if (!foreground) {
        if (timer_) (*timer_).stop();
        queue_.clear(); pressed_.clear(); hover_.clear(); mouse_in_ = false; hover_cell_ = -1;
        show_.state().hover_cell = -1; show_.state().path.clear();
        cursor = stxlib::Optional<gf::CursorKind>::of(gf::CursorKind::arrow);
        if (hint_) (*hint_).cancellation.request_stop();
        if (gen_) (*gen_).cancellation.request_stop();
        if (field_) (*field_).cancel = true;
        persist();
        return;
    }
    if (returning) {
        if (hint_ && (*hint_).cancellation.stop_requested()) { join(hint_); show_.thinking(false); }
        if (gen_ && (*gen_).cancellation.stop_requested()) join(gen_);
        if (!gen_ && save_.difficulty >= kEasy) start_gen(save_.difficulty);
    }
    if (reduced) { show_.settle(board_); if (won_) won_t_ = 9; }
    audio_music(std::string("ct_music_") + kSeasonName[static_cast<int>(show_.state().season)],
                music && (opt_.hosted || save_.settings.music));
    request_frame();
}

std::vector<games::GameSetting> ThievesView::settings() const {
    std::vector<std::string> names;
    for (int d = 0; d < kDifficulties; ++d) names.push_back(difficulty_name(d));
    return {{"level", "Difficulty", games::GameSetting::Kind::choice, static_cast<double>(save_.difficulty), names, 0,
             kDifficulties - 1, 1, "An untouched garden is dealt again; otherwise the next garden uses it."}};
}

void ThievesView::change_setting(std::string_view id, double value) {
    const int d = static_cast<int>(std::lround(value));
    if (id != "level" || d < 0 || d >= kDifficulties || d == save_.difficulty) return;
    choose_difficulty(d);
}

void ThievesView::choose_difficulty(int d) {
    // an untouched garden is replaced at once; otherwise the difficulty applies to the next one
    set_difficulty(d);
    if (board_.moves() == 0 && !won_) { open(Panel::none); deal(); }
    else say(std::string("Your next garden will be ") + difficulty_name(save_.difficulty) + ".", kPaper);
    layout_buttons();
    request_frame();
}

std::vector<games::GameCommand> ThievesView::commands() const {
    return {{"new", "New garden", true, false, true},
            {"restart", "Start over", panel_ == Panel::none},
            {"undo", "Undo", board_.moves() > 0 && !won_ && panel_ == Panel::none},
            {"hint", "Hint", !won_ && panel_ == Panel::none},
            {"help", "Help", true, panel_ == Panel::help}};
}

void ThievesView::run_command(std::string_view id) {
    if (!cab_front_) return;
    for (const games::GameCommand& command : commands()) {
        if (command.id != id || !command.enabled) continue;
        if (id == "new") { open(Panel::none); next(); }
        else if (id == "help") open(panel_ == Panel::help ? Panel::none : Panel::help);
        else action(std::string(id));
        request_frame();
        return;
    }
}

std::string ThievesView::hit_button() const {
    for (const Button& button : buttons_)
        if (button.enabled && mouse_x_ >= button.x && mouse_x_ < button.x + button.w &&
            mouse_y_ >= button.y && mouse_y_ < button.y + button.h) return button.id;
    return {};
}

bool ThievesView::controls_fit() const {
    for (const Button& button : buttons_)
        if (button.x < 0 || button.y < 0 || button.w < 1 || button.h < 1 ||
            button.x + button.w > pw_ || button.y + button.h > ph_) return false;
    return true;
}

void ThievesView::arrange(gf::Rect bounds) {
    arrange_self(bounds);
    hud_w_ = bounds.width < 850 ? 88 : 128;
    pw_ = std::max(64, static_cast<int>(std::ceil(bounds.width / pixel_)));
    ph_ = std::max(64, static_cast<int>(std::ceil(bounds.height / pixel_)));
    frame_.resize(pw_, ph_);
    garden_.resize(pw_, ph_, hud_w_, top_clear());
    bs_ = attached_window() ? (*attached_window()).scale() : 1.0;
    phys_w_ = std::max(1, static_cast<int>(std::lround(bounds.width * bs_)));
    phys_h_ = std::max(1, static_cast<int>(std::lround(bounds.height * bs_)));
    // The surface takes its new size with the layout, before the next frame is drawn.
    if (pixels_.live()) static_cast<void>(pixels_.configure(phys_w_, phys_h_));
    layout_buttons();
    request_frame();
}

void ThievesView::on_paint(gf::Painter& p, gf::Rect) {
    const gf::Rect b = client_rectangle();
    if (pixels_.live()) p.draw_live_surface(pixels_.live(), b);
    else p.fill_rect(b, gf::Color::rgba(120, 180, 80));
}

// ------------------------------------------------------------------ the gardens
void ThievesView::load_tables() {
    std::filesystem::path tables = std::filesystem::path(asset_dir()) / "catchingthieves/levels/gardens.txt";
    if (!std::filesystem::is_regular_file(tables)) tables = std::filesystem::path(asset_dir()) / "levels/gardens.txt";
    std::ifstream f(tables);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string err;
    if (!load_levels(ss.str(), table_, &err) || table_.empty()) {
        throw std::runtime_error("Catching Thieves garden tables missing or invalid: " + tables.string() + " " + err);
    }
    for (size_t i = 0; i < table_.size(); ++i) by_id_[table_[i].id] = i;
}

int ThievesView::random(int n) {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 7;
    rng_ ^= rng_ << 17;
    return n > 0 ? static_cast<int>((rng_ >> 11) % static_cast<std::uint64_t>(n)) : 0;
}

// A garden's season is chosen at random, never the same twice running, so a
// session passes through the whole year and all five arrangements of the
// music; it says nothing about difficulty, which the HUD names. Lessons are
// always in spring, the brightest and plainest scene.
int ThievesView::pick_season() {
    if (save_.difficulty == kTutorial) return 0;
    const int s = random(4);
    return s >= save_.season ? s + 1 : s;
}

int ThievesView::medal(int pushes) const {
    const int par = current_.par;
    if (pushes <= 0) return 0;
    if (par <= 0) return 1;
    if (pushes <= par) return 3;
    if (pushes <= par + std::max(2, par / 5)) return 2;
    return 1;
}

void ThievesView::begin_level() {
    garden_.set_level(board_.level());
    show_.set_level(board_, garden_, static_cast<Season>(std::clamp(save_.season, 0, 4)));
    show_.state().fade = cab_reduced_ ? 0 : 1;
    queue_.clear();
    won_ = false;
    stuck_ = board_.stuck();
    show_.stuck(stuck_);
    join(hint_);
    show_.state().hint_from = -1;
    if (board_.solved()) { won_ = true; won_t_ = 9; show_.won(); }
    if (cab_reduced_) show_.settle(board_);
    dirty_ = true;
    layout_buttons();
    request_frame();
}

// New garden: a lesson chosen at random, or a garden grown fresh in the
// background for this difficulty, or, while that is still growing, one from
// the verified tables that has not been dealt yet. Dealing never waits.
void ThievesView::deal() {
    const int d = save_.difficulty;
    if (d >= kEasy && gen_ && (*gen_).done && (*gen_).tier == d) {
        LevelEntry e;
        bool ok = false;
        { std::lock_guard<std::mutex> lk((*gen_).m); ok = (*gen_).level.level.player >= 0; e = (*gen_).level; }
        join(gen_);
        if (ok) {
            save_.season = pick_season();
            enter_fresh(e);
            return;
        }
    }
    const std::string key = tier_rule(d).key;
    std::vector<int> fresh, any;
    for (const LevelEntry& e : table_) {
        if (e.tier != key || e.id == save_.level) continue;
        any.push_back(e.id);
        if (!save_.played.count(e.id)) fresh.push_back(e.id);
    }
    if (fresh.empty()) {
        // every garden of this tier has been dealt: they all come round again
        for (int id : any) save_.played.erase(id);
        fresh = any;
    }
    if (fresh.empty()) return;
    const bool every_lesson = d == kTutorial && fresh.size() == any.size() && save_.tiers[kTutorial].cleared >= static_cast<int>(any.size());
    save_.season = pick_season();
    enter(fresh[static_cast<size_t>(random(static_cast<int>(fresh.size())))]);
    if (every_lesson) {
        say("You've seen every lesson. Try Easy, in Settings.", kGold);
        play("ct_stinger_book", .8f);
    }
}

bool ThievesView::enter(int id, const std::string& history) {
    const std::map<int, size_t>::const_iterator it = by_id_.find(id);
    if (it == by_id_.end()) return false;
    current_ = table_[(*it).second];
    save_.level = id;
    save_.garden_tier = std::max(0, difficulty_from_key(current_.tier));
    save_.endless_xsb.clear();
    save_.endless_solution.clear();
    save_.garden_title.clear();
    save_.garden_par = 0;
    save_.played.insert(id);
    board_.load(current_.level);
    if (!history.empty() && !board_.replay(history)) board_.restart();
    save_.history = board_.history();
    begin_level();
    say(current_.level.title, kPaper);
    persist();
    if (cab_front_ && save_.difficulty >= kEasy) start_gen(save_.difficulty);
    return true;
}

void ThievesView::enter_fresh(const LevelEntry& e, const std::string& history) {
    current_ = e;
    save_.level = -1;
    save_.garden_tier = std::max(0, difficulty_from_key(e.tier));
    save_.endless_xsb = joined(e.level.xsb());
    save_.endless_solution = e.level.solution;
    save_.garden_title = e.level.title;
    save_.garden_par = e.par;
    board_.load(e.level);
    if (!history.empty() && !board_.replay(history)) board_.restart();
    save_.history = board_.history();
    begin_level();
    say(e.level.title, kPaper);
    persist();
    // grow the next one in the background
    if (cab_front_ && save_.difficulty >= kEasy) start_gen(save_.difficulty);
}

void ThievesView::set_difficulty(int difficulty) {
    difficulty = std::clamp(difficulty, 0, kDifficulties - 1);
    if (difficulty == save_.difficulty) return;
    save_.difficulty = difficulty;
    if (gen_ && (*gen_).tier != difficulty) retire(gen_);
    if (difficulty >= kEasy && cab_front_) start_gen(difficulty);
    persist();
}

void ThievesView::start_gen(int tier) {
    if (gen_ && (*gen_).tier == tier && (!(*gen_).done || (*gen_).level.level.player >= 0)) return;  // growing, or grown
    retire(gen_);
    gen_ = std::make_unique<Worker>();
    (*gen_).tier = tier;
    (*gen_).wakes = static_cast<bool>(timer_);
    (*gen_).wake = worker_wake();
    (*gen_).th = std::thread(&ThievesView::generate_worker, gen_.get(), tier, seed_now() ^ rng_);
    request_frame();
}

void ThievesView::generate_worker(Worker* worker, int tier, std::uint64_t seed) {
    const CancellationToken stop = (*worker).cancellation.get_token();
    const Grown grown = grow(tier, seed, stop);
    std::lock_guard<std::mutex> lock((*worker).m);
    if (grown.ok && !stop.stop_requested()) (*worker).level = grown.entry;
    (*worker).done = true;
    (*worker).wake();
}

bool ThievesView::same_position(const Board& x) const {
            std::vector<int> p = x.boxes(), q = board_.boxes();
            std::sort(p.begin(), p.end());
            std::sort(q.begin(), q.end());
            if (p != q) return false;
            // the bear must be able to walk from one spot to the other
            const Level& lv = x.level();
            std::vector<char> seen(static_cast<size_t>(lv.w * lv.h), 0);
            std::vector<int> st{x.player()};
            seen[static_cast<size_t>(x.player())] = 1;
            while (!st.empty()) {
                const int c = st.back();
                st.pop_back();
                if (c == board_.player()) return true;
                for (int d = 0; d < 4; ++d) {
                    const int n = lv.step(c, d);
                    // the rules say where he may walk: one-way gates and open pits included
                    if (x.can_walk(c, d) && !seen[static_cast<size_t>(n)]) { seen[static_cast<size_t>(n)] = 1; st.push_back(n); }
                }
            }
            return false;
}

void ThievesView::start_hint() {
    if (won_) return;
    if (hint_ && !(*hint_).done) { say("Thinking...", kPaper); return; }
    show_.hinted();
    // instant when the garden still lies somewhere along its known best solution: the rest of it is still best
    if (!current_.level.solution.empty()) {
        Board b;
        b.load(current_.level);
        const std::string& sol = current_.level.solution;
        int pushes_left = 0;
        for (char c : sol) pushes_left += c >= 'A' && c <= 'Z';
        for (size_t k = 0; k <= sol.size(); ++k) {
            const bool at_push = k == sol.size() || (sol[k] >= 'A' && sol[k] <= 'Z');
            if (at_push && same_position(b) && k < sol.size()) {
                // the next push from here: its pumpkin is in front of where the bear will stand
                Board w = b;
                const int d = dir_of(sol[k]);
                show_.state().hint_from = w.level().step(w.player(), d);
                show_.state().hint_dir = d;
                show_.state().hint_t = 0;
                say("Push that one " + std::string(d == kUp ? "up" : d == kDown ? "down" : d == kLeft ? "left" : "right") + ". " + std::to_string(pushes_left) +
                        (pushes_left == 1 ? " push to go." : " pushes to go."),
                    hex(0xFFF2A0));
                play("ct_hint", .6f, 1.2f);
                return;
            }
            if (k == sol.size() || !b.move(dir_of(sol[k]))) break;
            if (sol[k] >= 'A' && sol[k] <= 'Z') --pushes_left;
        }
    }
    join(hint_);
    hint_ = std::make_unique<Worker>();
    hint_for_ = board_.history();
    (*hint_).wakes = static_cast<bool>(timer_);
    (*hint_).wake = worker_wake();
    (*hint_).th = std::thread(&ThievesView::hint_worker, hint_.get(), board_);
    request_frame();
    say("Let me think...", kPaper);
    play("ct_hint", .5f);
    show_.thinking(true);
}

void ThievesView::hint_worker(Worker* worker, Board board) {
    const SolveResult result = solve(board, 2500000, (*worker).cancellation.get_token());
    std::lock_guard<std::mutex> lock((*worker).m);
    (*worker).solve = result;
    (*worker).done = true;
    (*worker).wake();
}

void ThievesView::poll_workers() {
    for (size_t i = 0; i < retired_.size();) {
        if ((*retired_[i]).done) {
            join(retired_[i]);
            retired_.erase(retired_.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
    if (hint_ && (*hint_).done) {
        SolveResult r;
        { std::lock_guard<std::mutex> lk((*hint_).m); r = (*hint_).solve; }
        join(hint_);
        show_.thinking(false);
        if (hint_for_ != board_.history()) return;  // the board moved on while it thought
        if (r.solved && !r.lurd.empty()) {
            // the first push of a best solution: which pumpkin, which way
            Board b = board_;
            for (char c : r.lurd) {
                const int d = dir_of(c);
                if (d < 0) break;
                if (c >= 'A' && c <= 'Z') {
                    show_.state().hint_from = b.level().step(b.player(), d);
                    show_.state().hint_dir = d;
                    show_.state().hint_t = 0;
                    break;
                }
                b.move(d);
            }
            say("Push that one " + std::string(show_.state().hint_dir == kUp ? "up" : show_.state().hint_dir == kDown ? "down" : show_.state().hint_dir == kLeft ? "left" : "right") +
                    ". " + std::to_string(r.pushes) + (r.pushes == 1 ? " push to go." : " pushes to go."),
                hex(0xFFF2A0));
            play("ct_hint", .6f, 1.2f);
        } else if (!r.exhausted) {
            say("No way out from here. Undo a few moves.", hex(0xFFB0A0));
            show_.stuck(true);
        } else {
            say("Too tangled to see from here. Try undoing.", hex(0xFFB0A0));
        }
    }
}

// ------------------------------------------------------------------ moving
void ThievesView::step(int dir) {
    if (won_ || panel_ != Panel::none) return;
    if (dir < kUp || dir > kLeft) return;
    if (queue_.size() < 3) queue_.push_back(dir);
    request_frame();
    if (cab_reduced_) commit_queued_moves();
}

std::vector<int> ThievesView::path_to(int cell) const {
    const Level& lv = board_.level();
    if (!lv.floor(cell) || board_.box_at(cell) >= 0) return {};
    std::vector<int> prev(static_cast<size_t>(lv.w * lv.h), -1), q{board_.player()};
    prev[static_cast<size_t>(board_.player())] = board_.player();
    for (size_t k = 0; k < q.size(); ++k) {
        const int c = q[k];
        if (c == cell) break;
        for (int d = 0; d < 4; ++d) {
            const int n = lv.step(c, d);
            // only steps the rules allow: one-way gates and open pits included
            if (board_.can_walk(c, d) && prev[static_cast<size_t>(n)] < 0) { prev[static_cast<size_t>(n)] = c; q.push_back(n); }
        }
    }
    if (prev[static_cast<size_t>(cell)] < 0) return {};
    std::vector<int> path;
    for (int c = cell; c != board_.player(); c = prev[static_cast<size_t>(c)]) path.push_back(c);
    std::reverse(path.begin(), path.end());
    return path;
}

void ThievesView::walk_to(int cell) {
    if (won_ || cell < 0) return;
    const Level& lv = board_.level();
    // a pumpkin right beside him: push it
    for (int d = 0; d < 4; ++d)
        if (lv.step(board_.player(), d) == cell && board_.box_at(cell) >= 0) { queue_.clear(); queue_.push_back(d); request_frame(); if (cab_reduced_) commit_queued_moves(); return; }
    const std::vector<int> path = path_to(cell);
    if (path.empty()) return;
    queue_.clear();
    int at = board_.player();
    for (int c : path) {
        for (int d = 0; d < 4; ++d)
            if (lv.step(at, d) == c) { queue_.push_back(d); break; }
        at = c;
    }
    request_frame();
    if (cab_reduced_) commit_queued_moves();
}

void ThievesView::after_move() {
    save_.history = board_.history();
    dirty_ = true;
    show_.state().hint_from = -1;
    const bool s = board_.stuck();
    if (s != stuck_) {
        stuck_ = s;
        show_.stuck(s);
        if (s) { queue_.clear(); say("That pumpkin is stuck for good. Z to undo.", hex(0xFFB0A0)); }
    }
    show_.state().stuck_cell = -1;
    if (stuck_)
        for (int b : board_.boxes())
            if (b >= 0 && !board_.level().goal[static_cast<size_t>(b)] && board_.dead_square(b)) { show_.state().stuck_cell = b; break; }
    if (board_.solved()) finish();
    if (cab_reduced_) show_.settle(board_);
    persist();
    request_frame();
}

void ThievesView::undo() {
    if (won_ || panel_ != Panel::none) return;
    queue_.clear();
    Move m;
    if (!board_.undo(&m)) return;
    show_.moved(board_, m, true);
    after_move();
}

void ThievesView::restart() {
    if (panel_ != Panel::none) return;
    queue_.clear();
    won_ = false;
    board_.restart();
    show_.restart(board_);
    stuck_ = false;
    show_.stuck(false);
    show_.state().stuck_cell = -1;
    show_.state().hint_from = -1;
    save_.history.clear();
    dirty_ = true;
    play("ct_restart", .6f);
    if (cab_reduced_) show_.settle(board_);
    persist();
    request_frame();
    layout_buttons();
}

void ThievesView::finish() {
    won_ = true;
    won_t_ = cab_reduced_ ? 9 : 0;
    queue_.clear();
    const bool perfect = current_.par > 0 && board_.pushes() <= current_.par;
    show_.won(perfect);
    if (save_.level >= 0) {
        LevelRecord& r = save_.records[save_.level];
        if (r.best_moves == 0 || board_.moves() < r.best_moves) r.best_moves = board_.moves();
        if (r.best_pushes == 0 || board_.pushes() < r.best_pushes) r.best_pushes = board_.pushes();
    }
    TierRecord& tier = save_.tiers[static_cast<size_t>(std::clamp(save_.garden_tier, 0, kDifficulties - 1))];
    ++tier.cleared;
    tier.perfect += perfect;
    persist();
    layout_buttons();
}

void ThievesView::next() {
    deal();
}

// ------------------------------------------------------------------ frame
void ThievesView::play(const std::string& name, float gain, float rate) {
    audio_sfx(name, gain, rate, (opt_.hosted || save_.settings.sound) && cab_sound_ && cab_front_ && visible.read());
}

void ThievesView::say(const std::string& s, Col c) {
    message_ = s;
    message_t_ = 0;
    static_cast<void>(c);
}

void ThievesView::persist() {
    if (save_.level >= 0) save_.history = board_.history();
    else save_.history = board_.history();
    write_save(save_path(opt_.dev), save_);
    dirty_ = false;
}

void ThievesView::run_script() {
    while (!script_.empty() && script_.front().first <= t_) {
        const std::string code = script_.front().second;
        script_.erase(script_.begin());
        static_cast<void>(scripted_action(code));
    }
}

bool ThievesView::scripted_action(std::string_view requested) {
    if (!opt_.dev || !cab_front_ || requested.size() > 128) return false;
    const std::string code(requested);
    int numeric = 0;
    if (requested.starts_with("lvl") && (!script_index(requested.substr(3), kMaxGardenId + 1, numeric) || !by_id_.count(numeric))) return false;
    if (requested.starts_with("tier") && !script_index(requested.substr(4), kDifficulties, numeric)) return false;
    if (requested.starts_with("fresh") && !script_index(requested.substr(5), kDifficulties, numeric)) return false;
    if (requested.starts_with("mv") && !script_index(requested.substr(2), board_.level().w * board_.level().h, numeric)) return false;
    if (requested.starts_with("season") && !script_index(requested.substr(6), 5, numeric)) return false;
        if (code == "u") step(kUp);
        else if (code == "d") step(kDown);
        else if (code == "l") step(kLeft);
        else if (code == "r") step(kRight);
        else if (code == "z") undo();
        else if (code == "rs") restart();
        else if (code == "h") start_hint();
        else if (code == "n") next();
        else if (code == "help") open(Panel::help);
        else if (code == "menu" && !opt_.hosted) open(Panel::menu);
        else if (code == "close") open(Panel::none);
        else if (code == "sol") {
            // the recorded solution from the start of the level, a letter per step
            for (char c : current_.level.solution) if (dir_of(c) >= 0) queue_.push_back(dir_of(c));
        }
        else if (code.rfind("lvl", 0) == 0) {
            // a table garden by its id
            if (!enter(numeric)) return false;
        }
        else if (code.rfind("season", 0) == 0) {
            // dev: show this garden in another season (0 spring .. 4 night), to judge the scene
            save_.season = numeric;
            begin_level();
        }
        else if (code.rfind("tier", 0) == 0) {
            // choose a difficulty and deal at it
            set_difficulty(numeric);
            deal();
        }
        else if (code.rfind("fresh", 0) == 0) {
            // grow a fresh garden here and now, with a fixed seed, and play it
            if (numeric < kEasy) return false;
            set_difficulty(numeric);
            const Grown grown = grow(numeric, 4242);
            if (!grown.ok) return false;
            enter_fresh(grown.entry);
        }
        else if (code == "stuckme") {
            // dev: the shortest walk that wedges a pumpkin for good (breadth-first over a few moves)
            struct N { std::string path; };
            std::vector<N> q{{""}};
            for (size_t k = 0; k < q.size() && k < 20000; ++k) {
                Board b = board_;
                if (!b.replay(q[k].path)) continue;
                if (b.stuck()) { for (char c : q[k].path) queue_.push_back(dir_of(c)); break; }
                if (q[k].path.size() >= 8) continue;
                for (int d = 0; d < 4; ++d) {
                    Board c = b;
                    Move m;
                    if (c.move(d, &m)) q.push_back({q[k].path + (m.push ? kPush[d] : kWalk[d])});
                }
            }
        }
        else if (code.rfind("mv", 0) == 0) walk_to(std::atoi(code.c_str() + 2));
        else return false;
    if (cab_reduced_) commit_queued_moves();
    request_frame();
    return true;
}

void ThievesView::commit_queued_moves() {
    while ((cab_reduced_ || !show_.busy()) && !queue_.empty() && !won_) {
        const int direction = queue_.front(); queue_.pop_front();
        Move move;
        if (board_.move(direction, &move)) { show_.moved(board_, move, false); after_move(); }
        else { show_.blocked(direction); queue_.clear(); if (cab_reduced_) show_.settle(board_); }
    }
}

void ThievesView::tick() {
    // The surface whose pacer schedules the next frame.
    (*timer_).set_surface(pixels_.live());
    ++timer_callbacks_;
    if (!cab_front_ || !visible.read()) { if (timer_) (*timer_).stop(); return; }
    const std::chrono::steady_clock::time_point now = (*timer_).display_time();
    const double dt = std::clamp(std::chrono::duration<double>(now - last_).count(), 0.0, .25);
    last_ = now; t_ += dt;
    run_script(); poll_workers(); commit_queued_moves();
    grow_field(show_.state().season);
    const bool active = !attached_window() || (*attached_window()).active();
    const bool animate = !cab_reduced_ && active;
    if (animate) show_.update(queue_.size() > 2 ? dt * 1.6 : dt, board_);
    for (const Cue& cue : show_.cues)
        if (cue.kind == Cue::sound) play(cue.text, cue.gain, cue.rate);
    show_.cues.clear();
    GardenState& state = show_.state();
    state.fade = cab_reduced_ ? 0 : std::max(0.0, state.fade - dt * 2.5);
    state.hover_cell = panel_ == Panel::none && !won_ ? hover_cell_ : -1;
    state.path.clear();
    if (state.hover_cell >= 0 && queue_.empty()) state.path = path_to(state.hover_cell);
    if (won_) won_t_ = cab_reduced_ ? 9 : won_t_ + dt;
    if (message_t_ < 4.5) { message_t_ += dt; render_dirty_ = true; }
    audio_music(std::string("ct_music_") + kSeasonName[static_cast<int>(state.season)],
                (opt_.hosted || save_.settings.music) && cab_music_);
    audio_tick(dt);
    const bool hidden = attached_window() && (*attached_window()).occluded();
    if (!hidden && !garden_.r.rgb.empty() && !frame_.px.empty() && (render_dirty_ || animate)) {
        garden_.render(state, cab_reduced_ ? 0 : t_); compose(); publish(); render_dirty_ = false;
    }
    // A worker arms the clock when it is done; only one started before the view had a
    // clock keeps it looking.
    const bool worker_pending = (hint_ && !(*hint_).done && !(*hint_).wakes) ||
                                (gen_ && !(*gen_).done && !(*gen_).wakes) || (field_ && !(*field_).wakes) ||
                                (field_ && (*field_).done);
    const bool ongoing = animate || worker_pending || !queue_.empty() || !script_.empty() ||
                         message_t_ < 4.5 || audio_needs_tick();
    if (timer_) {
        (*timer_).set_interval(std::chrono::milliseconds(animate ? (show_.busy() ? 33 : 67) : 50));
        if (!ongoing) (*timer_).stop();
    }
}

void ThievesView::publish() {
    if (!pixels_.configure(phys_w_, phys_h_)) return;
    if (!pixels_attached_ && attached_window()) {
        static_cast<void>(pixels_.attach(*attached_window(), shared_from_this()));
        pixels_attached_ = true;
        // Its paint now shows the live surface: record it again, so whatever must paint
        // the ordinary way (under a floating capsule) shows the scene, not the placeholder.
        invalidate(gf::Dirty::paint);
    }
    // Only the window pixels under what changed are drawn again.
    const double k = pixel_ * bs_;
    const std::optional<render::Surface::Frame> frame = pixels_.begin(frame_, k, text_marks(k));
    if (frame) {
        blit_texts((*frame).target, (*frame).repair, k);
        pixels_.publish();
        if (!pixels_.direct()) invalidate(gf::Dirty::paint);
    }
    text_cache_trim();
}

// ------------------------------------------------------------------ input
// The pointer, in GUI.Forms' raisers. The painted buttons fire on the derived
// click (a release over the view after a press on the same button), so the
// window's order rules apply; a press on the garden walks at once. Nothing
// reacts while the cabinet is behind another.
void ThievesView::track_pointer(gf::Point local) {
    mouse_x_ = local.x / pixel_;
    mouse_y_ = local.y / pixel_;
}

void ThievesView::update_hover() {
    hover_ = mouse_in_ ? hit_button() : std::string{};
    hover_cell_ = mouse_in_ && hover_.empty() && panel_ == Panel::none && mouse_x_ < pw_ - hud_w_ ? garden_.pick_cell(mouse_x_, mouse_y_) : -1;
    if (hover_cell_ >= 0 && !board_.level().floor(hover_cell_)) hover_cell_ = -1;
    const gf::CursorKind pointer_shape = !hover_.empty() || hover_cell_ >= 0 ? gf::CursorKind::hand : gf::CursorKind::arrow;
    cursor = stxlib::Optional<gf::CursorKind>::of(pointer_shape);
}

void ThievesView::on_mouse_move(gf::MouseEventArgs& e) {
    if (cab_front_) {
        request_frame();
        track_pointer(e.location);
        mouse_in_ = true;
        update_hover();
    }
    gf::Control::on_mouse_move(e);
}

void ThievesView::on_mouse_leave() {
    if (cab_front_) {
        request_frame();
        mouse_in_ = false;
        update_hover();
    }
    gf::Control::on_mouse_leave();
}

void ThievesView::on_mouse_down(gf::MouseEventArgs& e) {
    if (cab_front_) {
        request_frame();
        track_pointer(e.location);
        mouse_in_ = true;
        if (e.button == gf::PointerButton::primary) {
            activate();
            const std::string h = hit_button();
            if (!h.empty()) pressed_ = h;
            else if (panel_ == Panel::none && !won_) walk_to(garden_.pick_cell(mouse_x_, mouse_y_));
            e.handled = true;
        }
    }
    if (is_alive()) gf::Control::on_mouse_down(e);
}

void ThievesView::on_mouse_up(gf::MouseEventArgs& e) {
    if (cab_front_) {
        request_frame();
        track_pointer(e.location);
        released_ = pressed_;
        pressed_.clear();
        e.handled = true;
    }
    gf::Control::on_mouse_up(e);
}

void ThievesView::on_mouse_click(gf::MouseEventArgs& e) {
    const std::string released = released_;
    released_.clear();
    if (cab_front_) {
        track_pointer(e.location);
        if (!released.empty() && hit_button() == released) action(released);
    }
    if (is_alive()) gf::Control::on_mouse_click(e);
}

// The keys: the view's own handling runs after the base raised the event, on
// a key its subscribers left unhandled; keys bubbling from a focused child
// take the same handling.
void ThievesView::on_key_down(gf::KeyEventArgs& e) {
    gf::Control::on_key_down(e);
    key_down(e);
}

void ThievesView::on_key_bubble(gf::KeyEvent& e) {
    if (e.action != gf::KeyAction::down) return;
    gf::KeyEventArgs arguments = gf::key_event_arguments(e);
    key_down(arguments);
    e.handled = arguments.handled;
}

void ThievesView::key_down(gf::KeyEventArgs& e) {
    if (e.handled || !cab_front_) return;
    request_frame();
    if (opt_.hosted && e.physical_key == gf::PhysicalKey::m) return;
    using K = gf::PhysicalKey;
    const std::uint32_t k = e.physical_key;
    if (panel_ != Panel::none) {
        if (k == K::escape || k == K::enter || (k == K::f1 && panel_ == Panel::help)) open(Panel::none);
        e.handled = true;
        return;
    }
    int dir = -1;
    if (k == K::up || k == K::w) dir = kUp;
    else if (k == K::down || k == K::s) dir = kDown;
    else if (k == K::left || k == K::a) dir = kLeft;
    else if (k == K::right || k == K::d) dir = kRight;
    if (dir >= 0) {
        if (e.repeat && queue_.size() > 1) { e.handled = true; return; }
        if (!e.repeat) queue_.clear();
        step(dir);
        e.handled = true;
        return;
    }
    if (k == K::z || k == K::backspace || k == K::u) { undo(); e.handled = true; return; }
    if (k == K::r) { restart(); e.handled = true; return; }
    if (k == K::h) { open(Panel::help); e.handled = true; return; }
    if (k == K::enter || k == K::n) { if (won_) next(); e.handled = true; return; }
    if (k == K::f1) { open(Panel::help); e.handled = true; return; }
    if (k == K::m) { action("music"); e.handled = true; return; }
    if (k == K::escape) { e.handled = true; return; }
}


void ThievesView::action(const std::string& id) {
    request_frame();
    play("ct_click", .4f);
    if (panel_ == Panel::menu && (id == "undo" || id == "restart" || id == "hint" || id == "new")) open(Panel::none);
    if (id == "level") {  // the standalone menu's difficulty button steps through them
        choose_difficulty((save_.difficulty + 1) % kDifficulties);
        return;
    }
    if (id == "menu") open(panel_ == Panel::menu ? Panel::none : Panel::menu);
    else if (id == "new") next();
    else if (id == "close") open(Panel::none);
    else if (id == "undo") undo();
    else if (id == "restart") restart();
    else if (id == "hint") start_hint();
    else if (id == "help") open(Panel::help);
    else if (id == "next") next();
    else if (id == "again") restart();
    else if (id == "sound" && !opt_.hosted) { save_.settings.sound = !save_.settings.sound; dirty_ = true; persist(); layout_buttons(); }
    else if (id == "music" && !opt_.hosted) { save_.settings.music = !save_.settings.music; dirty_ = true; persist(); layout_buttons(); }
}

void ThievesView::open(Panel p) {
    if (p == Panel::help && opt_.hosted && games::route_help(*this)) return;
    panel_ = p;
    request_frame();
    pressed_.clear();
    layout_buttons();
}

// ------------------------------------------------------------------ drawing
const Mask& ThievesView::tmask(const std::string& s, int font, double size, int wrap_game) const {
    const Font f = font == 1 ? Font::speech_bold : font == 2 ? Font::title : Font::speech;
    return text_mask(s, f, size * bs_, wrap_game > 0 ? wrap_game * pixel_ * bs_ : 0);
}
int ThievesView::text(const std::string& s, int x, int y, Col c, double size, int font, int wrap) {
    texts_.push_back({s, font, size, wrap, x, y, c});
    return text_w(s, size, font);
}
int ThievesView::text_w(const std::string& s, double size, int font) const {
    return static_cast<int>(std::ceil(tmask(s, font, size, 0).w / (pixel_ * bs_)));
}
int ThievesView::text_h(const std::string& s, double size, int font, int wrap) const {
    return static_cast<int>(std::ceil(tmask(s, font, size, wrap).h / (pixel_ * bs_)));
}

void ThievesView::layout_buttons() {
    buttons_.clear();
    if (pw_ <= 0) return;
    if (panel_ == Panel::none) {
        if (opt_.hosted) return;
        buttons_.push_back({"menu", "Menu", pw_ - hud_w_ + 10, ph_ - 24, hud_w_ - 22, 16});
        if (won_) {
            // the win card's buttons, under the garden
            const int gw = pw_ - hud_w_;
            const int cy = ph_ - 40;
            buttons_.push_back({"next", "Next garden", gw / 2 + 4, cy, 86, 18, 1});
            buttons_.push_back({"again", "Play again", gw / 2 - 90, cy, 86, 18});
        }
        return;
    }
    if (panel_ == Panel::menu) {
        const char* ids[] = {"new", "restart", "undo", "hint", "level", "help", "music", "sound", "close"};
        const char* names[] = {"New garden", "Start over", "Undo", "Hint", "", "Help", "Music", "Sound", "Close"};
        const int width = (pw_ - 44) / 3;
        for (int index = 0; index < 9; ++index) {
            std::string label = names[index];
            if (index == 4) label = std::string("Difficulty: ") + difficulty_name(save_.difficulty);
            if (index == 6) label += save_.settings.music ? " on" : " off";
            if (index == 7) label += save_.settings.sound ? " on" : " off";
            buttons_.push_back({ids[index], label, 16 + index % 3 * (width + 6),
                                42 + index / 3 * 25, width, 20});
        }
        return;
    }
    if (panel_ == Panel::help) {
        const int ww = std::min(pw_ - 30, 400), wh = std::min(ph_ - 30, 300);
        const int wx = (pw_ - ww) / 2, wy = (ph_ - wh) / 2;
        buttons_.push_back({"close", "Back to the garden", wx + ww - 120, wy + wh - 22, 110, 15, 1});
        return;
    }
}

void ThievesView::draw_button(const Button& b) {
    const bool down = pressed_ == b.id, over = hover_ == b.id && b.enabled;
    const Col face = b.style == 1 ? (over ? hex(0x7AAE48) : kLeafGreen) : (over ? hex(0xFFF8E4) : kPaperDark);
    frame_.fill_rect(b.x + 1, b.y + 2, b.w, b.h, hex(0x000000, .25f));
    frame_.begin(); frame_.rrect(b.x, b.y + (down ? 1 : 0), b.w, b.h, 4); frame_.fill(face);
    frame_.begin(); frame_.rrect(b.x + .5, b.y + .5 + (down ? 1 : 0), b.w - 1, b.h - 1, 4); frame_.stroke(b.style == 1 ? kLeafDark : hex(0x8A7450), 1);
    const double size = 10.5;
    const int tw = text_w(b.label, size, 1), th = text_h(b.label, size, 1);
    text(b.label, b.x + (b.w - tw) / 2, b.y + (b.h - th) / 2 + (down ? 1 : 0), b.style == 1 ? hex(0xFFFFFF) : kInk, size, 1);
}

void ThievesView::draw_hud() {
    const int x = pw_ - hud_w_, w = hud_w_, top = std::max(0, top_clear() - 3);
    // a paper card pinned to the hedge (hosted, below Help)
    frame_.fill_rect(x + 4, top + 4, w - 8, ph_ - top - 8, hex(0x000000, .2f));
    frame_.begin(); frame_.rrect(x + 3, top + 3, w - 8, ph_ - top - 9, 6); frame_.fill(kPaper);
    frame_.begin(); frame_.rrect(x + 3.5, top + 3.5, w - 9, ph_ - top - 10, 6); frame_.stroke(kLeafDark, 1);
    int y = top + 10;
    const std::string sec = current_.section;
    text(sec, x + 10, y, kLeafGreen, 10, 1);
    y += 13;
    const std::string title = current_.level.title.empty() ? "A garden" : current_.level.title;
    text(title, x + 10, y, kInk, 13, 2, w - 22);
    y += text_h(title, 13, 2, w - 22) + 2;
    if (!current_.lesson.empty()) {
        // a lesson: its one mechanism, in a sentence
        text(current_.lesson, x + 10, y, kInk, 9.5, 0, w - 22);
        y += text_h(current_.lesson, 9.5, 0, w - 22) + 4;
    } else {
        const int cleared = save_.tiers[static_cast<size_t>(std::clamp(save_.garden_tier, 0, kDifficulties - 1))].cleared;
        text(std::to_string(cleared) + " cleared at " + difficulty_name(save_.garden_tier), x + 10, y, hex(0x8A7450), 9.5, 0, w - 22);
        y += text_h("0", 9.5, 0) + 4;
    }
    frame_.fill_rect(x + 10, y, w - 26, 1, hex(0xC8B890));
    y += 6;
    if (current_.par > 0) {
        text("Best possible", x + 10, y, hex(0x6A5A40), 10, 0);
        y += 12;
        text(std::to_string(current_.par) + " pushes", x + 10, y, kInk, 12, 1);
        y += 15;
    }
    // thieves caught so far, a pumpkin each
    y += 2;
    const int n = static_cast<int>(board_.boxes().size()), caught = board_.on_goal();
    text("Caught " + std::to_string(caught) + "/" + std::to_string(n), x + 10, y, hex(0x6A5A40), 10, 1);
    y += 18;
    // the best result here: recorded for a table garden, or this one just won
    int best = 0;
    if (save_.level >= 0 && save_.records.count(save_.level)) best = save_.records.at(save_.level).best_pushes;
    if (won_ && (best == 0 || board_.pushes() < best)) best = board_.pushes();
    if (best > 0) {
        medal_icon(frame_, x + 16, y + 6, 5, medal(best));
        text("Best: " + std::to_string(best) + " pushes", x + 26, y, hex(0x6A5A40), 10, 0, w - 36);
    }
    for (const Button& b : buttons_)
        if (b.id != "next" && b.id != "again") draw_button(b);
}

void ThievesView::draw_bubbles() {
    for (const Bubble& b : show_.bubbles) {
        V3 head;
        if (b.who < 0) head = bear_head_center(show_.state().bear) + V3{0, 0, .55};
        else if (b.who < static_cast<int>(show_.state().coons.size())) {
            const CoonPose& p = show_.state().coons[static_cast<size_t>(b.who)];
            head = (p.rise > .3 ? coon_head_center(p) : p.pos) + V3{0, 0, .55};
        } else continue;
        double hx, hy;
        garden_.to_screen(head, hx, hy);
        const double size = 10.5;
        const int wrap = 90;
        const int tw = std::min(wrap, text_w(b.text, size, 1)), th = text_h(b.text, size, 1, wrap);
        const int bw = tw + 10, bh = th + 6;
        const double pop = std::min(1.0, b.age * 8);
        int bx = static_cast<int>(hx - bw / 2.0), by = static_cast<int>(hy - bh - 6);
        bx = std::clamp(bx, 4, pw_ - hud_w_ - bw - 4);
        by = std::clamp(by, std::max(4, top_clear()), ph_ - bh - 4);
        const float a = static_cast<float>(std::min(1.0, (b.life - b.age) * 3) * pop);
        const Col fill = b.who < 0 ? hex(0xFFF8E4, a) : hex(0xFFFFFF, a);
        frame_.begin(); frame_.move(std::clamp(hx, bx + 6.0, bx + bw - 6.0) - 4, by + bh - 1); frame_.line(hx, hy - 1); frame_.line(std::clamp(hx, bx + 6.0, bx + bw - 6.0) + 4, by + bh - 1); frame_.close(); frame_.fill(fill);
        frame_.begin(); frame_.rrect(bx, by, bw, bh, 5); frame_.fill(fill);
        frame_.begin(); frame_.rrect(bx + .5, by + .5, bw - 1, bh - 1, 5); frame_.stroke(hex(0x3A2A1A, a * .8f), 1);
        text(b.text, bx + 5, by + 3, alpha(kInk, a), size, 1, wrap);
    }
}

void ThievesView::draw_win_card() {
    if (!won_ || won_t_ < 1.6) return;
    const int gw = pw_ - hud_w_;
    const int w = std::min(210, gw - 8), h = 70, x = (gw - w) / 2, y = ph_ - 92;
    const float a = static_cast<float>(std::min(1.0, (won_t_ - 1.6) * 3));
    frame_.fill_rect(x + 3, y + 3, w, h, hex(0x000000, .25f * a));
    frame_.begin(); frame_.rrect(x, y, w, h, 8); frame_.fill(alpha(kPaper, a));
    frame_.begin(); frame_.rrect(x + .5, y + .5, w - 1, h - 1, 8); frame_.stroke(alpha(kLeafDark, a), 1.2);
    const std::string head = "All the thieves are caught!";
    text(head, x + (w - text_w(head, 13, 2)) / 2, y + 6, alpha(kLeafGreen, a), 13, 2);
    std::string sub = std::to_string(board_.moves()) + " steps, " + std::to_string(board_.pushes()) + " pushes";
    if (current_.par > 0) sub += board_.pushes() <= current_.par ? "  (perfect!)" : "  (best possible " + std::to_string(current_.par) + ")";
    text(sub, x + 8, y + 23, alpha(kInk, a), 10, 0, w - 16);
    for (const Button& b : buttons_)
        if (b.id == "next" || b.id == "again") draw_button(b);
}

void ThievesView::draw_panel() {
    if (panel_ == Panel::none) return;
    if (panel_ == Panel::menu) {
        frame_.fill_rect(0, 0, pw_, ph_, hex(0x2A3A1A, .55f));
        frame_.begin(); frame_.rrect(8, 8, pw_ - 16, ph_ - 16, 8); frame_.fill(kPaper);
        text("Garden commands", 18, 16, kLeafGreen, 15, 2);
        for (const Button& button : buttons_) draw_button(button);
        return;
    }
    frame_.fill_rect(0, 0, pw_, ph_, hex(0x2A3A1A, .5f));
    const int ww = std::min(pw_ - 30, 400), wh = std::min(ph_ - 30, 300);
    const int wx = (pw_ - ww) / 2, wy = (ph_ - wh) / 2;
    frame_.begin(); frame_.rrect(wx, wy, ww, wh, 8); frame_.fill(kPaper);
    frame_.begin(); frame_.rrect(wx + .5, wy + .5, ww - 1, wh - 1, 8); frame_.stroke(kLeafDark, 1.2);
    int ly = wy + 34;
    text("Catching Thieves", wx + (ww - text_w("Catching Thieves", 16, 2)) / 2, wy + 10, kLeafGreen, 16, 2);
    const char* paragraphs[] = {
        "Push a pumpkin onto every raccoon burrow. The bear can push, never pull. A pumpkin in a corner may need Undo.",
        "Difficulty in the menu chooses Tutorial, Easy, Medium or Hard. Every garden has a verified solution; match its fewest pushes for gold.",
        "Arrows or WASD walk; click a square to walk there. Z undo, R restart. Use Hint in the menu."};
    for (int index = 0; index < 3; ++index) {
        const std::string paragraph = paragraphs[index];
        text(paragraph, wx + 14, ly, kInk, 10, 0, ww - 28);
        ly += text_h(paragraph, 10, 0, ww - 28) + 4;
    }
    for (const Button& b : buttons_) draw_button(b);
}

void ThievesView::compose() {
    texts_.clear();
    garden_.r.present(frame_, 1, 0, 0, true);
    if (panel_ != Panel::none) { draw_panel(); return; }  // text sits on its own layer above the frame: nothing from below may show through
    draw_bubbles();
    draw_hud();
    draw_win_card();
    if (!message_.empty() && message_t_ < 4.5) {
        const float a = static_cast<float>(std::clamp(4.5 - message_t_, 0.0, 1.0));
        const int gw = pw_ - hud_w_;
        const int tw = text_w(message_, 12, 1);
        const int my = top_clear() + 6;
        frame_.begin(); frame_.rrect(gw / 2.0 - tw / 2.0 - 8, my, tw + 16, 18, 8); frame_.fill(hex(0x2A2016, .55f * a));
        text(message_, gw / 2 - tw / 2, my + 2, alpha(kPaper, a), 12, 1);
    }
}

std::vector<render::PixelSurface::Text> ThievesView::text_marks(double k) const {
    const int sc = 1;
    std::vector<render::PixelSurface::Text> marks;
    marks.reserve(texts_.size());
    for (const HiText& h : texts_) {
        const Mask& m = tmask(h.s, h.font, h.size, h.wrap);
        const int ox = static_cast<int>(h.x * k), oy = static_cast<int>(h.y * k);
        std::uint64_t key = std::hash<std::string>{}(h.s);
        const float parts[] = {static_cast<float>(h.font), static_cast<float>(h.size), static_cast<float>(h.wrap), h.c.r, h.c.g, h.c.b, h.c.a};
        for (float part : parts) key = (key ^ std::hash<float>{}(part)) * 1099511628211ULL;
        marks.push_back({key, render::Rect{ox, oy, ox + m.w * sc, oy + m.h * sc}});
    }
    return marks;
}

void ThievesView::blit_texts(const render::Target& target, render::Rect clip, double k) {
    const int sc = 1;
    for (const HiText& h : texts_) {
        render::r2d::blit_text(target, clip, tmask(h.s, h.font, h.size, h.wrap), static_cast<int>(h.x * k),
                               static_cast<int>(h.y * k), sc, h.c);
    }
}

}  // namespace ct
