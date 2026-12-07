// Writes the Sudoku golden corpus: what the owner's JavaScript engine
// (games/sudoku/src/engine.mjs) generates for a fixed set of seeds at every
// difficulty in calibration.json. tests/sudoku_engine_tests.cpp requires the native
// port (games/sudoku/src/sudoku_engine.cpp) to reproduce every line exactly.
//
//     node tools/make_sudoku_golden.mjs > tests/fixtures/sudoku_golden.tsv
//     node tools/make_sudoku_golden.mjs --log2
//
// One line per case, tab-separated: band, puzzle (81 digits, 0 empty, row-major),
// solution, score (JavaScript's shortest round-trip spelling), attempts, candidates,
// matched trajectories, uniqueness checks, then the seed (UTF-8, last because it may
// hold spaces). --log2 prints Math.log2(n) for n = 1..9 as exact hexadecimal doubles,
// the table the native rating uses for its candidate entropy.
import {readFileSync} from 'node:fs';
import {generate} from '../games/sudoku/src/engine.mjs';

function hexDouble(value) {
  const view = new DataView(new ArrayBuffer(8));
  view.setFloat64(0, value);
  const high = view.getUint32(0), low = view.getUint32(4);
  const exponent = (high >>> 20) & 0x7ff;
  const mantissa = ((high & 0xfffff).toString(16).padStart(5, '0')) + low.toString(16).padStart(8, '0');
  if (exponent === 0) return '0x0p+0';
  return `0x1.${mantissa}p${exponent - 1023 >= 0 ? '+' : ''}${exponent - 1023}`;
}

if (process.argv.includes('--log2')) {
  for (let n = 1; n <= 9; n++) console.log(`${n} ${hexDouble(Math.log2(n))} ${Math.log2(n)}`);
  process.exit(0);
}

const calibration = JSON.parse(readFileSync(new URL('../games/sudoku/src/calibration.json', import.meta.url)));
const bands = Object.keys(calibration.scores);

// Seeds of every shape the hash meets: the application's clock counts, the integration
// seeds, words, and text outside ASCII (two-byte, three-byte and astral characters,
// whose hash takes the first UTF-16 unit of each code point).
function seeds() {
  const list = [];
  for (let k = 0; k < 24; k++) list.push(`1765${String(1000000 + k * 7919).padStart(9, '0')}${String(k * 104729 % 1000000).padStart(6, '0')}`);
  for (let k = 0; k < 3; k++) list.push(`native-integration-${k}`);
  for (let k = 0; k < 5; k++) list.push(`golden-${k}`);
  list.push('', ' ', 'a', 'é-seed', '雪-7', '🎲-3', 'mixed ü🎲 seed', 'Ω≈ç√∫');
  return list;
}

for (const band of bands) {
  for (const seed of seeds()) {
    const result = generate({difficulty: band, seed, calibration});
    console.log([band, result.puzzle.join(''), result.solution.join(''), String(result.rating.score),
      result.stats.attempts, result.stats.candidates, result.stats.matchedTrajectories,
      result.stats.uniquenessChecks, seed].join('\t'));
  }
}
