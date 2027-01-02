#pragma once
#include <filesystem>
#include <string>
namespace games {
void initialize_assets(const char* executable);
std::string asset_directory();
// The asset folder as generic UTF-8 text ('/' between names on every host), for stxlib::Path.
std::u8string asset_directory_text();
std::filesystem::path state_directory();
}
