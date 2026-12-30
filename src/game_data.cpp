#include "game_data.hpp"
#include "runtime_paths.hpp"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace games {
namespace {
bool valid_name(std::string_view name) {
    if (name.empty() || name.size() > 64 || name.front() == '.') {
        return false;
    }
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}
bool valid_path(std::string_view relative) {
    std::size_t start = 0;
    while (start <= relative.size()) {
        std::size_t end = relative.find('/', start);
        if (end == std::string_view::npos) {
            end = relative.size();
        }
        if (!valid_name(relative.substr(start, end - start))) {
            return false;
        }
        start = end + 1;
    }
    return true;
}
std::filesystem::path entry(std::string_view game, std::string_view name) {
    return state_directory() / "game-data" / std::string(game) / std::string(name);
}
}  // namespace

std::optional<std::string> read_file_bounded(const std::filesystem::path& path, std::size_t limit) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error || size > limit) {
        return std::nullopt;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    // Read one byte past the limit: a file that grew after its size was asked is refused too.
    std::string bytes(static_cast<std::size_t>(size) + 1, '\0');
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const std::size_t read = static_cast<std::size_t>(file.gcount());
    if (read > limit || read > static_cast<std::size_t>(size)) {
        return std::nullopt;
    }
    bytes.resize(read);
    return bytes;
}

bool replace_file(const std::filesystem::path& path, std::string_view bytes) {
    std::error_code error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), error);
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    bool written = false;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (file) {
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            file.flush();
            file.close();
            written = !file.fail();
        }
    }
    if (!written) {
        std::filesystem::remove(temporary, error);
        return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return false;
    }
    return true;
}

bool save_game_data(std::string_view game, std::string_view name, std::string_view bytes) {
    if (!valid_name(game) || !valid_name(name) || bytes.size() > game_data_limit) {
        return false;
    }
    return replace_file(entry(game, name), bytes);
}

std::optional<std::string> load_game_data(std::string_view game, std::string_view name) {
    if (!valid_name(game) || !valid_name(name)) {
        return std::nullopt;
    }
    return read_file_bounded(entry(game, name), game_data_limit);
}

bool erase_game_data(std::string_view game, std::string_view name) {
    if (!valid_name(game) || !valid_name(name)) {
        return false;
    }
    std::error_code error;
    const bool removed = std::filesystem::remove(entry(game, name), error);
    return removed && !error;
}

std::optional<std::string> load_game_asset(std::string_view relative) {
    if (!valid_path(relative)) {
        return std::nullopt;
    }
    // Assets are bounded by the gate's per-file limit; allow the largest approved file.
    constexpr std::size_t asset_limit = 64 * 1024 * 1024;
    return read_file_bounded(std::filesystem::path(asset_directory()) / std::string(relative), asset_limit);
}

}  // namespace games
