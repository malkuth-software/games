// The native Sudoku generator against the owner's JavaScript engine. Every line of
// tests/fixtures/sudoku_golden.tsv is a generation the JavaScript engine made
// (tools/make_sudoku_golden.mjs, Node on the M4): for seeds of every shape (the
// application's clock counts, words, text outside ASCII) at every difficulty in
// calibration.json. The native port must return the same puzzle and solution, the
// same rating score to the last bit, and the same search statistics. A difference in
// the seed hash, the random sequence, the search or carving order, a technique, or the
// floating-point steps of the score shows up here as a different line, on whichever
// platform's compiler or C library caused it.
#include "sudoku_engine.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string read_file(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

std::string board_text(const games::sudoku_engine::Board& board) {
    std::string text;
    for (const int value : board) {
        text += static_cast<char>('0' + value);
    }
    return text;
}

int band_index(const std::string& name) {
    const char* names[3] = {"easy", "medium", "hard"};
    for (int band = 0; band < 3; ++band) {
        if (name == names[band]) {
            return band;
        }
    }
    return -1;
}

} // namespace

int main() {
    games::sudoku_engine::Calibration calibration;
    const std::string calibration_text = read_file(std::string(GAMES_TEST_ASSET_DIR) + "/sudoku/calibration.json");
    if (!games::sudoku_engine::read_calibration(calibration_text, calibration)) {
        std::cerr << "The bundled calibration does not read.\n";
        return 1;
    }
    std::ifstream corpus(std::string(GAMES_TEST_FIXTURE_DIR) + "/sudoku_golden.tsv", std::ios::binary);
    if (!corpus) {
        std::cerr << "The golden corpus is missing.\n";
        return 1;
    }
    int cases = 0;
    int failures = 0;
    int per_band[3] = {0, 0, 0};
    std::string line;
    int line_number = 0;
    while (std::getline(corpus, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        const std::vector<std::string> fields = split_tabs(line);
        const int band = fields.size() == 9 ? band_index(fields[0]) : -1;
        if (band < 0) {
            std::cerr << "line " << line_number << ": malformed\n";
            ++failures;
            continue;
        }
        const std::string& seed = fields[8];
        ++cases;
        ++per_band[band];
        const games::sudoku_engine::Generated generated = games::sudoku_engine::generate(band, seed, calibration);
        const double score = std::strtod(fields[3].c_str(), nullptr);
        const bool same = board_text(generated.puzzle) == fields[1] && board_text(generated.solution) == fields[2] &&
                          generated.score == score && generated.attempts == std::atoi(fields[4].c_str()) &&
                          generated.candidates == std::atoi(fields[5].c_str()) &&
                          generated.matched_trajectories == std::atoi(fields[6].c_str()) &&
                          generated.uniqueness_checks == std::atoi(fields[7].c_str());
        if (!same) {
            ++failures;
            std::ostringstream native;
            native.precision(17);
            native << board_text(generated.puzzle) << ' ' << board_text(generated.solution) << ' ' << generated.score
                   << ' ' << generated.attempts << ' ' << generated.candidates << ' '
                   << generated.matched_trajectories << ' ' << generated.uniqueness_checks;
            std::cerr << "line " << line_number << " (" << fields[0] << ", seed \"" << seed << "\") differs\n"
                      << "  JavaScript: " << fields[1] << ' ' << fields[2] << ' ' << fields[3] << ' ' << fields[4]
                      << ' ' << fields[5] << ' ' << fields[6] << ' ' << fields[7] << "\n"
                      << "  native:     " << native.str() << "\n";
        }
    }
    if (per_band[0] == 0 || per_band[1] == 0 || per_band[2] == 0) {
        std::cerr << "The corpus must cover every difficulty.\n";
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures << " of " << cases << " generations differ from the JavaScript engine.\n";
        return 1;
    }
    std::cout << cases << " generations (" << per_band[0] << " easy, " << per_band[1] << " medium, " << per_band[2]
              << " hard) match the JavaScript engine exactly.\n";
    return 0;
}
