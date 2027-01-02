#include "game_data.hpp"
#include "runtime_paths.hpp"
#include <stxlib/files.hpp>
#include <utility>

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
// `folder` (generic UTF-8 text, as generic_u8string gives it) joined with `tail`, names
// already checked and separated by '/'; nothing when the text is not a path.
std::optional<stxlib::Path> folder_path(std::u8string folder, std::string_view tail) {
    folder.push_back(u8'/');
    folder.append(reinterpret_cast<const char8_t*>(tail.data()), tail.size());
    stxlib::OperationResult<stxlib::Path> parsed =
        stxlib::Path::parse_bytes(reinterpret_cast<const char*>(folder.data()), folder.size());
    if (parsed.failed()) {
        return std::nullopt;
    }
    return std::move(parsed).take_value();
}
std::optional<stxlib::Path> entry(std::string_view game, std::string_view name) {
    std::string tail = "game-data/";
    tail.append(game);
    tail.push_back('/');
    tail.append(name);
    return folder_path(state_directory().generic_u8string(), tail);
}
}  // namespace

std::optional<stxlib::Path> state_file(std::string_view name) {
    if (!valid_name(name)) {
        return std::nullopt;
    }
    return folder_path(state_directory().generic_u8string(), name);
}

std::optional<std::string> read_file_bounded(const stxlib::Path& path, std::size_t limit) {
    stxlib::OperationResult<stxlib::File> opened = stxlib::File::open(path, stxlib::FileMode::read);
    if (opened.failed()) {
        return std::nullopt;
    }
    stxlib::File file = std::move(opened).take_value();
    const stxlib::OperationResult<stxlib::u64> size = file.size();
    if (size.failed() || *size.value() > limit) {
        return std::nullopt;
    }
    const std::size_t expected = static_cast<std::size_t>(*size.value());
    // Read one byte past the size: a file that grew after its size was asked is refused too.
    std::string bytes(expected + 1, '\0');
    std::size_t read = 0;
    while (read < bytes.size()) {
        const stxlib::MutableView<stxlib::Byte> room(reinterpret_cast<stxlib::Byte*>(bytes.data()) + read,
                                                     bytes.size() - read);
        const stxlib::OperationResult<stxlib::usize> got = file.read(room);
        if (got.failed()) {
            return std::nullopt;
        }
        if (*got.value() == 0) {
            break;
        }
        read += *got.value();
    }
    if (read > expected) {
        return std::nullopt;
    }
    bytes.resize(read);
    return bytes;
}

bool replace_file(const stxlib::Path& path, std::string_view bytes) {
    const stxlib::OperationResult<stxlib::Path> folder = path.parent();
    if (folder.succeeded()) {
        // A folder that cannot be made fails the write below.
        static_cast<void>(stxlib::create_directories(*folder.value()));
    }
    const stxlib::View<stxlib::Byte> content(reinterpret_cast<const stxlib::Byte*>(bytes.data()), bytes.size());
    return stxlib::write_file(path, content, stxlib::Durability::ordered).succeeded();
}

bool file_present(const stxlib::Path& path) {
    return stxlib::inspect(path, stxlib::LinkMode::follow).succeeded();
}

bool set_aside_file(const stxlib::Path& path) {
    const stxlib::PathText text = path.text();
    std::string aside(text.data(), text.count());
    aside += ".refused";
    const stxlib::OperationResult<stxlib::Path> target = stxlib::Path::parse_wtf8(aside.data(), aside.size());
    if (target.failed()) {
        return false;
    }
    return stxlib::rename(path, *target.value()).succeeded();
}

bool save_game_data(std::string_view game, std::string_view name, std::string_view bytes) {
    if (!valid_name(game) || !valid_name(name) || bytes.size() > game_data_limit) {
        return false;
    }
    const std::optional<stxlib::Path> path = entry(game, name);
    return path && replace_file(*path, bytes);
}

std::optional<std::string> load_game_data(std::string_view game, std::string_view name) {
    if (!valid_name(game) || !valid_name(name)) {
        return std::nullopt;
    }
    const std::optional<stxlib::Path> path = entry(game, name);
    if (!path) {
        return std::nullopt;
    }
    return read_file_bounded(*path, game_data_limit);
}

bool erase_game_data(std::string_view game, std::string_view name) {
    if (!valid_name(game) || !valid_name(name)) {
        return false;
    }
    const std::optional<stxlib::Path> path = entry(game, name);
    return path && stxlib::remove(*path).succeeded();
}

std::optional<std::string> load_game_asset(std::string_view relative) {
    if (!valid_path(relative)) {
        return std::nullopt;
    }
    const std::optional<stxlib::Path> path = folder_path(asset_directory_text(), relative);
    if (!path) {
        return std::nullopt;
    }
    // Assets are bounded by the gate's per-file limit; allow the largest approved file.
    constexpr std::size_t asset_limit = 64 * 1024 * 1024;
    return read_file_bounded(*path, asset_limit);
}

}  // namespace games
