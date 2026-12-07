#include "sudoku.hpp"
#include "sudoku_engine.hpp"
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace games {
namespace {
std::string read_source(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("The bundled Sudoku calibration is missing.");
    }
    std::ostringstream source;
    source << file.rdbuf();
    return source.str();
}
}

// Runs on a background job. The calibration is the bundled asset; the seed is the only
// other input.
Sudoku SudokuJob::operator()() const {
    if (difficulty < 0 || difficulty > 2) {
        throw std::invalid_argument("Sudoku difficulty must be easy, medium or hard.");
    }
    sudoku_engine::Calibration calibration;
    const std::string text = read_source(asset_path + "/sudoku/calibration.json");
    if (!sudoku_engine::read_calibration(text, calibration)) {
        throw std::runtime_error("The bundled Sudoku calibration is unreadable.");
    }
    const sudoku_engine::Generated generated = sudoku_engine::generate(difficulty, seed, calibration);
    Sudoku game;
    game.seed = seed;
    game.difficulty = difficulty;
    game.puzzle = generated.puzzle;
    game.solution = generated.solution;
    game.grid.values = game.puzzle;
    if (!game.invariant()) {
        throw std::runtime_error("The Sudoku engine returned an invalid puzzle.");
    }
    game.message = "Left click to set · right click to note";
    return game;
}
} // namespace games
