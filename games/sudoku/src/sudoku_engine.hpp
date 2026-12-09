#pragma once
// The Sudoku generator: a C++ port of the owner's JavaScript engine (engine.mjs,
// version 1.0.0, kept beside this file as the reference). For every seed and
// difficulty it returns exactly the puzzle and solution the JavaScript engine
// returns: the same seed hash and random sequence, the same exact search and carving
// order, and the same rating arithmetic in IEEE doubles, step by step.
// tests/sudoku_engine_tests.cpp holds it to a corpus the JavaScript engine wrote
// (tests/fixtures/sudoku_golden.tsv, tools/make_sudoku_golden.mjs).
//
// Ported: named difficulties (easy, medium, hard) with a calibration profile, clue
// symmetry none or rotational, and the engine's default budgets. Not ported, because
// nothing here uses them: numeric difficulty, generation without a calibration, the
// deduction trace and the other exports.
#include <array>
#include <string>
#include <vector>

namespace games::sudoku_engine {

// 81 cells, row-major; 0 is an empty cell, 1 to 9 a digit.
using Board = std::array<int, 81>;

enum class Symmetry { none, rotational };

// The offline difficulty profile (calibration.json): for easy, medium and hard, the
// ascending scores of logic-solvable carving checkpoints.
struct Calibration {
    std::array<std::vector<double>, 3> scores;
};

// Reads calibration.json's text. Returns false and leaves destination untouched unless
// the profile's version is the engine's and every band holds a non-empty ascending list
// of finite scores.
[[nodiscard]] bool read_calibration(const std::string& text, Calibration& destination);

struct Generated {
    Board puzzle{};
    Board solution{};
    double score = 0.0;            // the returned puzzle's rating score
    int attempts = 0;              // carving trajectories tried
    int candidates = 0;            // puzzles of the requested band met on the way
    int matched_trajectories = 0;  // trajectories that met at least one
    int uniqueness_checks = 0;     // exact solution counts, the final recheck included
};

// band: 0 easy, 1 medium, 2 hard. seed: any UTF-8 text. Throws std::invalid_argument for
// a band outside 0 to 2, and std::runtime_error, as the JavaScript engine throws, when
// no puzzle of the band is found in 256 trajectories or an exact search exhausts its
// node budget where the engine does not catch that.
[[nodiscard]] Generated generate(int band, const std::string& seed, const Calibration& calibration,
                                 Symmetry symmetry = Symmetry::none);

} // namespace games::sudoku_engine
