Canonical user-owned Sudoku engine handed off by Build an offline Sudoku generator.

Source SHA-256: e6c1324a58ab7ebe3521ede26cda78a179843ed86af47a7eb2a268438f0a642d.
Engine and calibration are preserved unchanged here: src/engine.mjs is the reference, and src/calibration.json is also shipped as assets/sudoku/calibration.json.

The application generates with src/sudoku_engine.cpp, a C++ port of engine.mjs (owner's approval, 2026-12-06), which replaced running engine.mjs in an embedded QuickJS. For every seed and difficulty it returns the puzzle and solution the JavaScript engine returns, with the same rating score to the last bit; tests/sudoku_engine_tests.cpp holds it to tests/fixtures/sudoku_golden.tsv, which tools/make_sudoku_golden.mjs writes from engine.mjs with Node. Regenerate that corpus if engine.mjs or the calibration ever changes, and port the change. Generation runs away from the UI thread with explicit seeds; no network, JavaScript runtime or Node installation is required by the app.
