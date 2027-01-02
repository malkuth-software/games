#include "suite_settings.hpp"
#include "runtime_paths.hpp"
#include "storage.hpp"
#if GAMES_SETTINGS_STORE
#include <gui_forms/controls/settings.hpp>
#include <stxlib/path.hpp>
#include <stxlib/settings.hpp>
#endif
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
namespace games {
namespace {
bool read_flag(const std::string& value, bool& destination) {
    if (value != "0" && value != "1")
        return false;
    destination = value == "1";
    return true;
}
bool read_percent(const std::string& value, double& destination) {
    std::istringstream in(value);
    int percent = -1;
    if (!(in >> percent) || percent < 0 || percent > 100)
        return false;
    destination = percent / 100.0;
    return true;
}
int percent(double volume) {
    return static_cast<int>(std::lround(std::clamp(volume, 0.0, 1.0) * 100));
}
} // namespace
bool SuiteSettings::operator==(const SuiteSettings& other) const {
    return music == other.music && sound == other.sound && reduced == other.reduced &&
           percent(music_volume) == percent(other.music_volume) &&
           percent(sound_volume) == percent(other.sound_volume) && card_back == other.card_back &&
           card_face == other.card_face && card_move_glow == other.card_move_glow && card_glint == other.card_glint &&
           percent(card_emboss) == percent(other.card_emboss) && percent(card_sparkle) == percent(other.card_sparkle) &&
           percent(card_glare) == percent(other.card_glare) && percent(card_emboss_size) == percent(other.card_emboss_size) &&
           percent(card_grain) == percent(other.card_grain);
}
double audio_gain(double volume) {
    const double position = std::clamp(volume, 0.0, 1.0);
    return position * position;
}
std::string encode_suite_settings(const SuiteSettings& s) {
    std::ostringstream out;
    out << "PLAYSUITE_SETTINGS 1\n"
        << "music=" << (s.music ? 1 : 0) << "\nsound=" << (s.sound ? 1 : 0)
        << "\nreduced_motion=" << (s.reduced ? 1 : 0) << "\nmusic_volume=" << percent(s.music_volume)
        << "\nsound_volume=" << percent(s.sound_volume) << "\ncard_backs=" << s.card_back << "\ncard_faces=" << s.card_face
        << "\ncard_move_glow=" << (s.card_move_glow ? 1 : 0) << "\ncard_glint=" << (s.card_glint ? 1 : 0)
        << "\ncard_emboss=" << percent(s.card_emboss) << "\ncard_sparkle=" << percent(s.card_sparkle)
        << "\ncard_glare=" << percent(s.card_glare) << "\ncard_emboss_size=" << percent(s.card_emboss_size)
        << "\ncard_grain=" << percent(s.card_grain) << '\n';
    return out.str();
}
bool decode_suite_settings(const std::string& text, SuiteSettings& destination) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("PLAYSUITE_SETTINGS ", 0) != 0)
        return false;
    SuiteSettings next;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = line.substr(0, equals), value = line.substr(equals + 1);
        bool good = true;
        if (key == "music")
            good = read_flag(value, next.music);
        else if (key == "sound")
            good = read_flag(value, next.sound);
        else if (key == "reduced_motion")
            good = read_flag(value, next.reduced);
        else if (key == "music_volume")
            good = read_percent(value, next.music_volume);
        else if (key == "sound_volume")
            good = read_percent(value, next.sound_volume);
        else if (key == "card_backs") {
            // Saved as card_backs since the 1899 back became the default; an older card_back
            // line is passed over, so every player starts once on it.
            std::istringstream number(value);
            int back = -1;
            good = static_cast<bool>(number >> back) && back >= 0 && back < card_back_count;
            if (good)
                next.card_back = back;
        } else if (key == "card_move_glow") {
            good = read_flag(value, next.card_move_glow);
        } else if (key == "card_glint") {
            good = read_flag(value, next.card_glint);
        } else if (key == "card_emboss") {
            good = read_percent(value, next.card_emboss);
        } else if (key == "card_sparkle") {
            good = read_percent(value, next.card_sparkle);
        } else if (key == "card_glare") {
            good = read_percent(value, next.card_glare);
        } else if (key == "card_emboss_size") {
            good = read_percent(value, next.card_emboss_size);
        } else if (key == "card_grain") {
            good = read_percent(value, next.card_grain);
        } else if (key == "card_faces") {
            // Saved as card_faces since Classic became the default; an older card_face line
            // is passed over, so every player starts once on Classic.
            std::istringstream number(value);
            int face = -1;
            good = static_cast<bool>(number >> face) && face >= 0 && face < card_face_count;
            if (good)
                next.card_face = face;
        }
        if (!good)
            return false;
    }
    destination = next;
    return true;
}
std::filesystem::path suite_settings_path() {
    return state_directory() / "playsuite-settings-v1.txt";
}
// The older files: the settings file, else the cabinet.
static SuiteSettings load_older_settings() {
    SuiteSettings result;
    std::error_code error;
    const std::filesystem::path path = suite_settings_path();
    if (std::filesystem::file_size(path, error) <= 4096 && !error) {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        if (decode_suite_settings(text.str(), result))
            return result;
    }
    // Before this file existed the card cabinet carried the masters and the back.
    Cabinet cabinet;
    if (load_cabinet(cabinet_path(), cabinet)) {
        result.music = cabinet.music;
        result.sound = cabinet.sound;
        result.reduced = cabinet.reduced;
        result.card_back = std::clamp(cabinet.back, 0, card_back_count - 1);
    }
    return result;
}
std::filesystem::path suite_store_directory() {
    return state_directory() / "settings";
}
static bool save_older_settings(const SuiteSettings& settings);
#if GAMES_SETTINGS_STORE
namespace {
// The store's keys: SuiteSettings' fields with their defaults and the ranges
// SettingsStore::set clamps to.
bool declare_suite_keys(stxlib::settings::Schema& schema) {
    const SuiteSettings d{};
    bool ok = schema.add_boolean("audio.music", d.music).succeeded();
    ok = ok && schema.add_boolean("audio.sound", d.sound).succeeded();
    ok = ok && schema.add_boolean("motion.reduced", d.reduced).succeeded();
    ok = ok && schema.add_real("audio.music-volume", 0, 1, d.music_volume).succeeded();
    ok = ok && schema.add_real("audio.sound-volume", 0, 1, d.sound_volume).succeeded();
    ok = ok && schema.add_integer("cards.back", 0, card_back_count - 1, d.card_back).succeeded();
    ok = ok && schema.add_integer("cards.face", 0, card_face_count - 1, d.card_face).succeeded();
    ok = ok && schema.add_boolean("cards.move-glow", d.card_move_glow).succeeded();
    ok = ok && schema.add_boolean("cards.glint", d.card_glint).succeeded();
    ok = ok && schema.add_real("cards.emboss", 0, 1, d.card_emboss).succeeded();
    ok = ok && schema.add_real("cards.emboss-size", 0, 1, d.card_emboss_size).succeeded();
    ok = ok && schema.add_real("cards.sparkle", 0, 1, d.card_sparkle).succeeded();
    ok = ok && schema.add_real("cards.grain", 0, 1, d.card_grain).succeeded();
    ok = ok && schema.add_real("cards.glare", 0, 1, d.card_glare).succeeded();
    return ok;
}
// The suite's store in suite_store_directory(); an invalid Settings when it
// cannot open (the older files then carry the settings alone).
gui_forms::Settings open_suite_store() {
    stxlib::OperationResult<gui_forms::SettingsPlan> created =
        gui_forms::SettingsPlan::create("app.malkuthsoft.playsuite");
    if (created.failed()) return gui_forms::Settings{};
    gui_forms::SettingsPlan plan = std::move(created).take_value();
    if (!declare_suite_keys(plan.preferences())) return gui_forms::Settings{};
    // The folder as UTF-8, with forward slashes, so a Windows path reads too.
    std::u8string folder;
    try {
        folder = suite_store_directory().generic_u8string();
    } catch (const std::exception&) {
        return gui_forms::Settings{};
    }
    stxlib::OperationResult<stxlib::Path> path =
        stxlib::Path::parse_bytes(reinterpret_cast<const char*>(folder.data()), folder.size());
    if (path.failed()) return gui_forms::Settings{};
    stxlib::OperationResult<gui_forms::Settings> opened =
        gui_forms::Settings::open_in(std::move(plan), *path.value(), *path.value());
    if (opened.failed()) return gui_forms::Settings{};
    return std::move(opened).take_value();
}
SuiteSettings read_store(gui_forms::Settings& stored) {
    const stxlib::settings::Store& store = stored.preferences();
    SuiteSettings result;
    result.music = store.boolean("audio.music");
    result.sound = store.boolean("audio.sound");
    result.reduced = store.boolean("motion.reduced");
    result.music_volume = store.real("audio.music-volume");
    result.sound_volume = store.real("audio.sound-volume");
    result.card_back = static_cast<int>(store.integer("cards.back"));
    result.card_face = static_cast<int>(store.integer("cards.face"));
    result.card_move_glow = store.boolean("cards.move-glow");
    result.card_glint = store.boolean("cards.glint");
    result.card_emboss = store.real("cards.emboss");
    result.card_emboss_size = store.real("cards.emboss-size");
    result.card_sparkle = store.real("cards.sparkle");
    result.card_grain = store.real("cards.grain");
    result.card_glare = store.real("cards.glare");
    return result;
}
bool write_store(gui_forms::Settings& stored, const SuiteSettings& s) {
    stxlib::settings::Store& store = stored.preferences();
    bool ok = store.set_boolean("audio.music", s.music).succeeded();
    ok = store.set_boolean("audio.sound", s.sound).succeeded() && ok;
    ok = store.set_boolean("motion.reduced", s.reduced).succeeded() && ok;
    ok = store.set_real("audio.music-volume", s.music_volume).succeeded() && ok;
    ok = store.set_real("audio.sound-volume", s.sound_volume).succeeded() && ok;
    ok = store.set_integer("cards.back", s.card_back).succeeded() && ok;
    ok = store.set_integer("cards.face", s.card_face).succeeded() && ok;
    ok = store.set_boolean("cards.move-glow", s.card_move_glow).succeeded() && ok;
    ok = store.set_boolean("cards.glint", s.card_glint).succeeded() && ok;
    ok = store.set_real("cards.emboss", s.card_emboss).succeeded() && ok;
    ok = store.set_real("cards.emboss-size", s.card_emboss_size).succeeded() && ok;
    ok = store.set_real("cards.sparkle", s.card_sparkle).succeeded() && ok;
    ok = store.set_real("cards.grain", s.card_grain).succeeded() && ok;
    ok = store.set_real("cards.glare", s.card_glare).succeeded() && ok;
    return ok;
}
} // namespace
SuiteSettings load_suite_settings() {
    gui_forms::Settings stored = open_suite_store();
    // Before the store has a file, the older files hold the settings; the
    // first save moves them into the store.
    if (!stored.valid() || stored.preferences().load_state() == stxlib::settings::LoadState::fresh)
        return load_older_settings();
    return read_store(stored);
}
bool save_suite_settings(const SuiteSettings& settings) {
    gui_forms::Settings stored = open_suite_store();
    const bool kept = stored.valid() && write_store(stored, settings) && stored.save().succeeded();
    // For one release the older settings file and the cabinet are written
    // too, for an earlier PlaySuite reading the same folder.
    const bool older = save_older_settings(settings);
    return kept || older;
}
#else
SuiteSettings load_suite_settings() {
    return load_older_settings();
}
bool save_suite_settings(const SuiteSettings& settings) {
    return save_older_settings(settings);
}
#endif
static bool save_older_settings(const SuiteSettings& settings) {
    const std::filesystem::path path = suite_settings_path();
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << encode_suite_settings(settings);
        out.close();
        if (!out)
            return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error)
        return false;
    Cabinet cabinet;
    if (load_cabinet(cabinet_path(), cabinet) &&
        (cabinet.music != settings.music || cabinet.sound != settings.sound ||
         cabinet.reduced != settings.reduced || cabinet.back != cabinet_back(settings.card_back))) {
        cabinet.music = settings.music;
        cabinet.sound = settings.sound;
        cabinet.reduced = settings.reduced;
        cabinet.back = cabinet_back(settings.card_back);
        static_cast<void>(save_cabinet(cabinet_path(), cabinet));
    }
    return true;
}

SettingsObservation::~SettingsObservation() {
    if (id_)
        SettingsStore::shared().forget(id_);
}
SettingsObservation::SettingsObservation(SettingsObservation&& other) noexcept : id_(other.id_) {
    other.id_ = 0;
}
SettingsObservation& SettingsObservation::operator=(SettingsObservation&& other) noexcept {
    if (this != &other) {
        if (id_)
            SettingsStore::shared().forget(id_);
        id_ = other.id_;
        other.id_ = 0;
    }
    return *this;
}
SettingsStore& SettingsStore::shared() {
    static SettingsStore store;
    return store;
}
const SuiteSettings& SettingsStore::values() {
    // The state folder can change between reads (GAMES_STATE_DIR), so the location is asked each time.
    std::u8string location = suite_settings_path().generic_u8string();
    if (!loaded_ || location != loaded_from_) {
        values_ = load_suite_settings();
        loaded_from_ = std::move(location);
        loaded_ = true;
    }
    return values_;
}
void SettingsStore::set(const SuiteSettings& requested) {
    SuiteSettings next = requested;
    next.music_volume = std::clamp(next.music_volume, 0.0, 1.0);
    next.sound_volume = std::clamp(next.sound_volume, 0.0, 1.0);
    next.card_back = std::clamp(next.card_back, 0, card_back_count - 1);
    next.card_face = std::clamp(next.card_face, 0, card_face_count - 1);
    next.card_emboss = std::clamp(next.card_emboss, 0.0, 1.0);
    next.card_sparkle = std::clamp(next.card_sparkle, 0.0, 1.0);
    next.card_glare = std::clamp(next.card_glare, 0.0, 1.0);
    next.card_emboss_size = std::clamp(next.card_emboss_size, 0.0, 1.0);
    next.card_grain = std::clamp(next.card_grain, 0.0, 1.0);
    if (next == values())
        return;
    values_ = next;
    static_cast<void>(save_suite_settings(values_));
    // Observers may observe or forget during the call; iterate over a copy and
    // skip any that a previous observer dropped.
    const std::vector<Observer> current = observers_;
    for (const Observer& observer : current)
        if (subscribed(observer.id))
            observer.changed();
}
bool SettingsStore::subscribed(std::size_t id) const {
    for (const Observer& observer : observers_)
        if (observer.id == id)
            return true;
    return false;
}
void SettingsStore::toggle_music() {
    SuiteSettings next = values();
    next.music = !next.music;
    set(next);
}
void SettingsStore::toggle_sound() {
    SuiteSettings next = values();
    next.sound = !next.sound;
    set(next);
}
void SettingsStore::toggle_reduced() {
    SuiteSettings next = values();
    next.reduced = !next.reduced;
    set(next);
}
SettingsObservation SettingsStore::observe(std::function<void()> changed) {
    const std::size_t id = next_id_++;
    observers_.push_back({id, std::move(changed)});
    return SettingsObservation(id);
}
void SettingsStore::forget(std::size_t id) {
    for (std::size_t i = 0; i < observers_.size(); ++i)
        if (observers_[i].id == id) {
            observers_.erase(observers_.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}
void SettingsStore::reload() {
    loaded_ = false;
}
} // namespace games
