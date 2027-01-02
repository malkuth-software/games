#pragma once
// Saves and assets for a game without the game opening files itself. A
// contributed game uses only these: tools/check_contribution.py refuses games
// that reach the file system, the environment or threads directly unless
// PlaySuite approves it (tools/game_approvals.json).
//
// `game` is the game's id from GAME.json. Names and asset paths are checked:
// a name is 1 to 64 of a-z, 0-9, '_', '-' and '.', not starting with '.'; an
// asset path is such names joined by '/'. Nothing outside the game's save folder
// or the prepared assets can be named.
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <stxlib/path.hpp>

namespace games {

inline constexpr std::size_t game_data_limit = 1024 * 1024;

// Replaces the entry atomically: on failure the previous entry is unchanged.
// False when the name is invalid, the data exceeds game_data_limit or the write fails.
bool save_game_data(std::string_view game, std::string_view name, std::string_view bytes);
// The entry, or nothing when it is missing, invalid or larger than the limit.
[[nodiscard]] std::optional<std::string> load_game_data(std::string_view game, std::string_view name);
bool erase_game_data(std::string_view game, std::string_view name);
// A file from the prepared assets ("audio/tg_press.ogg"), or nothing.
[[nodiscard]] std::optional<std::string> load_game_asset(std::string_view relative);

// The file `name` (a name as above) in the suite's save folder, state_directory(): where a
// game's own save lives. Nothing when the name is invalid or the folder's text is not a path.
[[nodiscard]] std::optional<stxlib::Path> state_file(std::string_view name);
// The one save writer of the suite. Replaces the file at `path` with `bytes` only once all of
// them are on stable storage: they go to a uniquely named sibling temporary, made by exclusive
// creation, that is written and flushed (stxlib::Durability::ordered) and then renamed over the
// file (stxlib::write_file). When any step fails the answer is false, the temporary is removed
// and the previous file is unchanged, so a save is replaced only by a whole file, a crash
// included. The folder is made when it is missing.
[[nodiscard]] bool replace_file(const stxlib::Path& path, std::string_view bytes);
// The file's bytes, or nothing when it is missing, unreadable or larger than `limit`: the
// one bounded reader a game's own save goes through. A file that grows while it is read is
// refused too.
[[nodiscard]] std::optional<std::string> read_file_bounded(const stxlib::Path& path, std::size_t limit);
// True when something has the name `path` (a link is followed).
[[nodiscard]] bool file_present(const stxlib::Path& path);
// Moves the file at `path` aside to its name with ".refused" appended, replacing an earlier
// one there, so the next save cannot replace it. False when nothing was moved.
bool set_aside_file(const stxlib::Path& path);

}  // namespace games
