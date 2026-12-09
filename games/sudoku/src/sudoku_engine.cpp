#include "sudoku_engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>

// Every floating-point step reproduces engine.mjs, where each operation rounds on its
// own; a fused multiply-add would round once and change scores. CMake also passes
// -ffp-contract=off for this library.
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

namespace games::sudoku_engine {
namespace {

constexpr int all_candidates = 511;            // the nine candidate bits
constexpr int clue_floor = 23;                 // carving keeps at least this many clues
constexpr int rating_clue_ceiling = 46;        // checkpoints are rated from here down
constexpr long carve_node_budget = 200000;     // carve's maxNodes
constexpr long final_node_budget = 2000000;    // solveExact's default maxNodes
constexpr int max_attempts = 256;
constexpr int candidate_budget = 6;
constexpr double tolerance = 0.12;
constexpr double requested_quantile = 0.5;     // a named band aims at its median
constexpr const char* engine_version = "1.0.0";
constexpr const char* band_names[3] = {"easy", "medium", "hard"};

// Math.log2(n) for n = 0 to 9 as V8 computes it (tools/make_sudoku_golden.mjs --log2
// prints them); written out so no platform's log2 can differ in the last place. The
// entry for 0 is unused: an empty candidate mask adds nothing.
constexpr double log2_of_count[10] = {0.0,
                                      0x0p+0,
                                      0x1.0000000000000p+0,
                                      0x1.95c01a39fbd68p+0,
                                      0x1.0000000000000p+1,
                                      0x1.2934f0979a371p+1,
                                      0x1.4ae00d1cfdeb4p+1,
                                      0x1.675767f54042dp+1,
                                      0x1.8000000000000p+1,
                                      0x1.95c01a39fbd68p+1};

// The constraint graph. Units: rows 0-8, columns 9-17, boxes 18-26, each holding its
// cells in ascending order. Peers: a cell's row, then the column cells not yet listed,
// then the box cells not yet listed (engine.mjs's order).
struct Tables {
    std::array<int, 512> population{};  // set bits in a mask
    std::array<int, 512> digit{};       // the highest set bit as a digit 1-9; 0 for 0
    std::array<int, 81> row{};
    std::array<int, 81> column{};
    std::array<int, 81> box{};
    std::array<std::array<int, 9>, 27> units{};
    std::array<std::array<int, 20>, 81> peers{};
};

Tables make_tables() {
    Tables made;
    for (int mask = 0; mask < 512; ++mask) {
        int count = 0;
        int highest = 0;
        for (int bit = 0; bit < 9; ++bit) {
            if ((mask & (1 << bit)) != 0) {
                ++count;
                highest = bit + 1;
            }
        }
        made.population[static_cast<std::size_t>(mask)] = count;
        made.digit[static_cast<std::size_t>(mask)] = highest;
    }
    std::array<int, 27> filled{};
    for (int cell = 0; cell < 81; ++cell) {
        const std::size_t index = static_cast<std::size_t>(cell);
        const int row = cell / 9;
        const int column = cell % 9;
        const int box = (cell / 27) * 3 + (cell % 9) / 3;
        made.row[index] = row;
        made.column[index] = column;
        made.box[index] = box;
        const int unit_of[3] = {row, 9 + column, 18 + box};
        for (const int unit : unit_of) {
            const std::size_t u = static_cast<std::size_t>(unit);
            made.units[u][static_cast<std::size_t>(filled[u])] = cell;
            ++filled[u];
        }
    }
    for (int cell = 0; cell < 81; ++cell) {
        const std::size_t index = static_cast<std::size_t>(cell);
        std::array<bool, 81> listed{};
        listed[index] = true;
        int count = 0;
        const int unit_of[3] = {made.row[index], 9 + made.column[index], 18 + made.box[index]};
        for (const int unit : unit_of) {
            for (const int other : made.units[static_cast<std::size_t>(unit)]) {
                const std::size_t other_index = static_cast<std::size_t>(other);
                if (listed[other_index]) {
                    continue;
                }
                listed[other_index] = true;
                made.peers[index][static_cast<std::size_t>(count)] = other;
                ++count;
            }
        }
    }
    return made;
}

const Tables& tables() {
    static const Tables built = make_tables();
    return built;
}

int population(int mask) {
    return tables().population[static_cast<std::size_t>(mask)];
}

int digit_of(int mask) {
    return tables().digit[static_cast<std::size_t>(mask)];
}

int cell_at(int unit, int position) {
    return tables().units[static_cast<std::size_t>(unit)][static_cast<std::size_t>(position)];
}

bool unit_contains(int unit, int cell) {
    const Tables& graph = tables();
    const std::size_t index = static_cast<std::size_t>(cell);
    if (unit < 9) {
        return graph.row[index] == unit;
    }
    if (unit < 18) {
        return graph.column[index] == unit - 9;
    }
    return graph.box[index] == unit - 18;
}

// One UTF-8 sequence starting at text[offset]: its code point, and how many bytes it
// takes. A malformed byte reads as U+FFFD and takes one byte.
struct CodePoint {
    std::uint32_t value = 0;
    std::size_t length = 1;
};

CodePoint decode_utf8(const std::string& text, std::size_t offset) {
    const std::uint32_t lead = static_cast<unsigned char>(text[offset]);
    CodePoint replacement{.value = 0xFFFD, .length = 1};
    if (lead < 0x80) {
        return CodePoint{.value = lead, .length = 1};
    }
    std::size_t length = 0;
    std::uint32_t value = 0;
    std::uint32_t minimum = 0;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        value = lead & 0x1F;
        minimum = 0x80;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        value = lead & 0x0F;
        minimum = 0x800;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        value = lead & 0x07;
        minimum = 0x10000;
    } else {
        return replacement;
    }
    if (offset + length > text.size()) {
        return replacement;
    }
    for (std::size_t k = 1; k < length; ++k) {
        const std::uint32_t continuation = static_cast<unsigned char>(text[offset + k]);
        if ((continuation & 0xC0) != 0x80) {
            return replacement;
        }
        value = (value << 6) | (continuation & 0x3F);
    }
    const bool surrogate = value >= 0xD800 && value <= 0xDFFF;
    if (value < minimum || value > 0x10FFFF || surrogate) {
        return replacement;
    }
    return CodePoint{.value = value, .length = length};
}

// createRng: FNV-1a over the first UTF-16 unit of each code point of the seed (the
// engine hashes `for (const ch of seed) ch.charCodeAt(0)`), then mulberry32. next()
// returns an integer over 2^32, in [0, 1).
class SeededRandom {
  public:
    explicit SeededRandom(const std::string& seed) {
        std::uint32_t hash = 2166136261u;
        std::size_t offset = 0;
        while (offset < seed.size()) {
            const CodePoint point = decode_utf8(seed, offset);
            offset += point.length;
            std::uint32_t unit = point.value;
            if (unit > 0xFFFF) {
                unit = 0xD800u + ((unit - 0x10000u) >> 10);
            }
            const std::uint32_t mixed = hash ^ unit;
            hash = mixed * 16777619u;
        }
        state_ = hash;
    }

    double next() {
        state_ += 0x6D2B79F5u;
        const std::uint32_t shifted = state_ ^ (state_ >> 15);
        std::uint32_t t = shifted * (1u | state_);
        const std::uint32_t product = (t ^ (t >> 7)) * (61u | t);
        const std::uint32_t sum = t + product;
        t ^= sum;
        const std::uint32_t result = t ^ (t >> 14);
        const double value = static_cast<double>(result) / 4294967296.0;
        return value;
    }

  private:
    std::uint32_t state_ = 0;
};

// Fisher-Yates from the top, as the engine's shuffle: j = floor(next() * (i + 1)).
void shuffle(std::span<int> values, SeededRandom& random) {
    for (int i = static_cast<int>(values.size()) - 1; i > 0; --i) {
        const double draw = random.next();
        const double scaled = draw * static_cast<double>(i + 1);
        const int j = static_cast<int>(std::floor(scaled));
        std::swap(values[static_cast<std::size_t>(i)], values[static_cast<std::size_t>(j)]);
    }
}

// Row, column and box digit masks of a board; false when two clues conflict.
struct UnitMasks {
    std::array<int, 9> rows{};
    std::array<int, 9> columns{};
    std::array<int, 9> boxes{};
};

[[nodiscard]] bool build_masks(const Board& board, UnitMasks& destination) {
    const Tables& graph = tables();
    UnitMasks masks;
    for (std::size_t i = 0; i < 81; ++i) {
        if (board[i] == 0) {
            continue;
        }
        const int bit = 1 << (board[i] - 1);
        const std::size_t r = static_cast<std::size_t>(graph.row[i]);
        const std::size_t c = static_cast<std::size_t>(graph.column[i]);
        const std::size_t b = static_cast<std::size_t>(graph.box[i]);
        const int used = masks.rows[r] | masks.columns[c] | masks.boxes[b];
        if ((used & bit) != 0) {
            return false;
        }
        masks.rows[r] |= bit;
        masks.columns[c] |= bit;
        masks.boxes[b] |= bit;
    }
    destination = masks;
    return true;
}

struct SearchResult {
    int count = 0;
    bool exhausted = false;  // the node budget ran out: the count proves nothing
    Board solution{};        // the first solution found, when count > 0
};

// solveExact: exact list-colouring search, minimum remaining candidates first, which
// stops at `limit` solutions. With a random source it breaks ties by reservoir draw
// and tries a cell's digits in shuffled order, as the engine does.
class ExactSearch {
  public:
    ExactSearch(const Board& board, int limit, long max_nodes, SeededRandom* random)
        : board_(board), limit_(limit), max_nodes_(max_nodes), random_(random) {}

    SearchResult run() {
        SearchResult result;
        if (!build_masks(board_, masks_)) {
            return result;
        }
        visit();
        result.count = count_;
        result.exhausted = exhausted_;
        result.solution = solution_;
        return result;
    }

  private:
    void visit() {
        ++nodes_;
        if (nodes_ > max_nodes_) {
            exhausted_ = true;
            return;
        }
        const Tables& graph = tables();
        int cell = -1;
        int choices = 0;
        int best = 10;
        int ties = 0;
        for (int i = 0; i < 81; ++i) {
            const std::size_t index = static_cast<std::size_t>(i);
            if (board_[index] != 0) {
                continue;
            }
            const int used = masks_.rows[static_cast<std::size_t>(graph.row[index])] |
                             masks_.columns[static_cast<std::size_t>(graph.column[index])] |
                             masks_.boxes[static_cast<std::size_t>(graph.box[index])];
            const int bits = all_candidates & ~used;
            const int count = population(bits);
            if (count == 0) {
                return;
            }
            if (count < best) {
                best = count;
                cell = i;
                choices = bits;
                ties = 1;
                if (count == 1) {
                    break;
                }
            } else if (random_ != nullptr && count == best) {
                const double draw = (*random_).next();
                ++ties;
                const double chance = 1.0 / static_cast<double>(ties);
                if (draw < chance) {
                    cell = i;
                    choices = bits;
                }
            }
        }
        if (cell < 0) {
            ++count_;
            if (count_ == 1) {
                solution_ = board_;
            }
            return;
        }
        const std::size_t index = static_cast<std::size_t>(cell);
        const std::size_t r = static_cast<std::size_t>(graph.row[index]);
        const std::size_t c = static_cast<std::size_t>(graph.column[index]);
        const std::size_t b = static_cast<std::size_t>(graph.box[index]);
        std::array<int, 9> options{};
        std::size_t option_count = 0;
        while (choices != 0) {
            const int bit = choices & -choices;
            choices ^= bit;
            options[option_count] = bit;
            ++option_count;
        }
        if (random_ != nullptr) {
            shuffle(std::span<int>(options.data(), option_count), *random_);
        }
        for (std::size_t k = 0; k < option_count; ++k) {
            const int bit = options[k];
            board_[index] = digit_of(bit);
            masks_.rows[r] |= bit;
            masks_.columns[c] |= bit;
            masks_.boxes[b] |= bit;
            visit();
            if (exhausted_) {
                return;
            }
            board_[index] = 0;
            masks_.rows[r] ^= bit;
            masks_.columns[c] ^= bit;
            masks_.boxes[b] ^= bit;
            if (count_ >= limit_) {
                return;
            }
        }
    }

    Board board_;
    UnitMasks masks_;
    int limit_ = 2;
    long max_nodes_ = final_node_budget;
    SeededRandom* random_ = nullptr;  // observed; null for a deterministic count
    int count_ = 0;
    long nodes_ = 0;
    bool exhausted_ = false;
    Board solution_{};
};

// countSolutions: 0, 1, or 2 for two or more.
SearchResult count_solutions(const Board& board, long max_nodes) {
    ExactSearch search(board, 2, max_nodes, nullptr);
    const SearchResult result = search.run();
    return result;
}

// The rating solver's techniques: tier and weight as engine.mjs's TECHNIQUES.
enum class Technique { naked_single, hidden_single, locked_candidate, naked_pair, hidden_pair, naked_triple, x_wing };

struct TechniqueCost {
    int tier = 1;
    int weight = 1;
};

TechniqueCost cost_of(Technique technique) {
    switch (technique) {
    case Technique::naked_single:
        return TechniqueCost{.tier = 1, .weight = 1};
    case Technique::hidden_single:
        return TechniqueCost{.tier = 1, .weight = 2};
    case Technique::locked_candidate:
        return TechniqueCost{.tier = 2, .weight = 12};
    case Technique::naked_pair:
        return TechniqueCost{.tier = 3, .weight = 24};
    case Technique::hidden_pair:
        return TechniqueCost{.tier = 3, .weight = 30};
    case Technique::naked_triple:
        return TechniqueCost{.tier = 3, .weight = 36};
    case Technique::x_wing:
        return TechniqueCost{.tier = 3, .weight = 48};
    }
    return TechniqueCost{};
}

struct Rating {
    bool solved = false;
    int tier = 1;        // 1 easy, 2 medium, 3 hard
    double score = 0.0;  // meaningful when solved
};

struct Removal {
    int cell = 0;
    int bits = 0;
};

// analyze with maxTier 3: deterministic deductions that never guess, from the easiest
// technique up, and the score
//     tier * 1000 + effort + entropy * 0.2 + eliminations * 0.5
// evaluated left to right in doubles, as the engine evaluates it.
class Rater {
  public:
    explicit Rater(const Board& board) : board_(board) {}

    Rating run() {
        Rating rating;
        UnitMasks initial;
        if (!build_masks(board_, initial)) {
            return rating;
        }
        const Tables& graph = tables();
        for (std::size_t i = 0; i < 81; ++i) {
            if (board_[i] != 0) {
                continue;
            }
            const int used = initial.rows[static_cast<std::size_t>(graph.row[i])] |
                             initial.columns[static_cast<std::size_t>(graph.column[i])] |
                             initial.boxes[static_cast<std::size_t>(graph.box[i])];
            candidates_[i] = all_candidates & ~used;
        }
        double entropy = 0.0;
        for (std::size_t i = 0; i < 81; ++i) {
            if (candidates_[i] != 0) {
                const double bits = log2_of_count[static_cast<std::size_t>(population(candidates_[i]))];
                entropy = entropy + bits;
            }
        }
        while (!contradiction_ && has_empty_cell()) {
            if (single()) {
                continue;
            }
            if (contradiction_) {
                break;
            }
            if (locked()) {
                continue;
            }
            if (naked(2) || hidden_pair() || naked(3) || x_wing()) {
                continue;
            }
            break;
        }
        UnitMasks final_masks;
        const bool consistent = build_masks(board_, final_masks);
        rating.solved = !contradiction_ && !has_empty_cell() && consistent;
        rating.tier = tier_;
        if (rating.solved) {
            const double base = static_cast<double>(tier_ * 1000 + effort_);
            const double entropy_term = entropy * 0.2;
            const double elimination_term = static_cast<double>(eliminations_) * 0.5;
            const double with_entropy = base + entropy_term;
            rating.score = with_entropy + elimination_term;
        }
        return rating;
    }

  private:
    bool has_empty_cell() const {
        for (const int value : board_) {
            if (value == 0) {
                return true;
            }
        }
        return false;
    }

    void record(Technique technique) {
        const TechniqueCost cost = cost_of(technique);
        tier_ = std::max(tier_, cost.tier);
        effort_ += cost.weight;
    }

    void place(int cell, int digit, Technique technique) {
        const std::size_t index = static_cast<std::size_t>(cell);
        board_[index] = digit;
        candidates_[index] = 0;
        const int bit = 1 << (digit - 1);
        for (const int peer : tables().peers[index]) {
            const std::size_t p = static_cast<std::size_t>(peer);
            if (board_[p] != 0) {
                continue;
            }
            candidates_[p] &= ~bit;
            if (candidates_[p] == 0) {
                contradiction_ = true;
            }
        }
        record(technique);
    }

    void add_removal(const Removal& removal) {
        removals_[removal_count_] = removal;
        ++removal_count_;
    }

    // Applies removals_; records the technique and returns true when anything changed.
    bool remove(Technique technique) {
        bool changed = false;
        for (std::size_t k = 0; k < removal_count_; ++k) {
            const Removal& removal = removals_[k];
            const std::size_t index = static_cast<std::size_t>(removal.cell);
            const int actual = candidates_[index] & removal.bits;
            if (actual == 0) {
                continue;
            }
            candidates_[index] &= ~actual;
            eliminations_ += population(actual);
            changed = true;
            if (candidates_[index] == 0) {
                contradiction_ = true;
            }
        }
        if (changed) {
            record(technique);
        }
        return changed;
    }

    bool single() {
        for (int i = 0; i < 81; ++i) {
            const std::size_t index = static_cast<std::size_t>(i);
            if (board_[index] != 0) {
                continue;
            }
            if (candidates_[index] == 0) {
                contradiction_ = true;
                return false;
            }
            if (population(candidates_[index]) == 1) {
                place(i, digit_of(candidates_[index]), Technique::naked_single);
                return true;
            }
        }
        for (int u = 0; u < 27; ++u) {
            int used = 0;
            for (int j = 0; j < 9; ++j) {
                const int value = board_[static_cast<std::size_t>(cell_at(u, j))];
                if (value != 0) {
                    used |= 1 << (value - 1);
                }
            }
            for (int bit = 1; bit <= 256; bit <<= 1) {
                if ((used & bit) != 0) {
                    continue;
                }
                int cell = -1;
                int count = 0;
                for (int j = 0; j < 9; ++j) {
                    const int i = cell_at(u, j);
                    if ((candidates_[static_cast<std::size_t>(i)] & bit) != 0) {
                        cell = i;
                        ++count;
                    }
                }
                if (count == 0) {
                    contradiction_ = true;
                    return false;
                }
                if (count == 1) {
                    place(cell, digit_of(bit), Technique::hidden_single);
                    return true;
                }
            }
        }
        return false;
    }

    bool locked() {
        const Tables& graph = tables();
        for (int u = 0; u < 27; ++u) {
            for (int bit = 1; bit <= 256; bit <<= 1) {
                std::array<int, 9> cells{};
                int cell_count = 0;
                for (int j = 0; j < 9; ++j) {
                    const int i = cell_at(u, j);
                    if ((candidates_[static_cast<std::size_t>(i)] & bit) != 0) {
                        cells[static_cast<std::size_t>(cell_count)] = i;
                        ++cell_count;
                    }
                }
                if (cell_count < 2) {
                    continue;
                }
                const std::size_t first = static_cast<std::size_t>(cells[0]);
                std::array<int, 2> destinations{};
                int destination_count = 0;
                if (u >= 18) {
                    destinations = {graph.row[first], 9 + graph.column[first]};
                    destination_count = 2;
                } else {
                    destinations = {18 + graph.box[first], 0};
                    destination_count = 1;
                }
                for (int d = 0; d < destination_count; ++d) {
                    const int v = destinations[static_cast<std::size_t>(d)];
                    bool inside = true;
                    for (int k = 0; k < cell_count; ++k) {
                        if (!unit_contains(v, cells[static_cast<std::size_t>(k)])) {
                            inside = false;
                            break;
                        }
                    }
                    if (!inside) {
                        continue;
                    }
                    removal_count_ = 0;
                    for (int j = 0; j < 9; ++j) {
                        const int i = cell_at(v, j);
                        if (!unit_contains(u, i)) {
                            add_removal(Removal{.cell = i, .bits = bit});
                        }
                    }
                    if (remove(Technique::locked_candidate)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // Naked pairs (size 2) and triples (size 3): `size` cells of a unit whose candidates
    // together are `size` digits.
    struct NakedSet {
        int unit = 0;
        int size = 2;
        std::array<int, 9> cells{};  // the unit's cells holding 2 to `size` candidates
        int cell_count = 0;
        std::array<int, 3> selected{};
    };

    bool choose(NakedSet& set, int start, int selected_count, int bits) {
        if (selected_count == set.size) {
            if (population(bits) != set.size) {
                return false;
            }
            removal_count_ = 0;
            for (int j = 0; j < 9; ++j) {
                const int i = cell_at(set.unit, j);
                bool chosen = false;
                for (int k = 0; k < selected_count; ++k) {
                    if (set.selected[static_cast<std::size_t>(k)] == i) {
                        chosen = true;
                    }
                }
                if (!chosen) {
                    add_removal(Removal{.cell = i, .bits = bits});
                }
            }
            const Technique technique = set.size == 2 ? Technique::naked_pair : Technique::naked_triple;
            return remove(technique);
        }
        for (int k = start; k < set.cell_count; ++k) {
            const int cell = set.cells[static_cast<std::size_t>(k)];
            const int next = bits | candidates_[static_cast<std::size_t>(cell)];
            if (population(next) > set.size) {
                continue;
            }
            set.selected[static_cast<std::size_t>(selected_count)] = cell;
            if (choose(set, k + 1, selected_count + 1, next)) {
                return true;
            }
        }
        return false;
    }

    bool naked(int size) {
        for (int u = 0; u < 27; ++u) {
            NakedSet set;
            set.unit = u;
            set.size = size;
            for (int j = 0; j < 9; ++j) {
                const int i = cell_at(u, j);
                const int count = population(candidates_[static_cast<std::size_t>(i)]);
                if (count >= 2 && count <= size) {
                    set.cells[static_cast<std::size_t>(set.cell_count)] = i;
                    ++set.cell_count;
                }
            }
            if (choose(set, 0, 0, 0)) {
                return true;
            }
        }
        return false;
    }

    bool hidden_pair() {
        for (int u = 0; u < 27; ++u) {
            std::array<int, 9> positions{};  // per digit, the unit positions that hold it
            for (int j = 0; j < 9; ++j) {
                const int held = candidates_[static_cast<std::size_t>(cell_at(u, j))];
                for (int d = 0; d < 9; ++d) {
                    if ((held & (1 << d)) != 0) {
                        positions[static_cast<std::size_t>(d)] |= 1 << j;
                    }
                }
            }
            for (int a = 0; a < 8; ++a) {
                const int pair = positions[static_cast<std::size_t>(a)];
                if (population(pair) != 2) {
                    continue;
                }
                for (int b = a + 1; b < 9; ++b) {
                    if (positions[static_cast<std::size_t>(b)] != pair) {
                        continue;
                    }
                    const int bits = (1 << a) | (1 << b);
                    removal_count_ = 0;
                    for (int j = 0; j < 9; ++j) {
                        if ((pair & (1 << j)) != 0) {
                            add_removal(Removal{.cell = cell_at(u, j), .bits = all_candidates ^ bits});
                        }
                    }
                    if (remove(Technique::hidden_pair)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool x_wing() {
        const int offsets[2] = {0, 9};
        for (const int offset : offsets) {
            for (int bit = 1; bit <= 256; bit <<= 1) {
                std::array<int, 9> positions{};  // per line, the positions holding the digit
                for (int u = 0; u < 9; ++u) {
                    for (int j = 0; j < 9; ++j) {
                        if ((candidates_[static_cast<std::size_t>(cell_at(offset + u, j))] & bit) != 0) {
                            positions[static_cast<std::size_t>(u)] |= 1 << j;
                        }
                    }
                }
                for (int a = 0; a < 8; ++a) {
                    const int pair = positions[static_cast<std::size_t>(a)];
                    if (population(pair) != 2) {
                        continue;
                    }
                    for (int b = a + 1; b < 9; ++b) {
                        if (positions[static_cast<std::size_t>(b)] != pair) {
                            continue;
                        }
                        removal_count_ = 0;
                        for (int j = 0; j < 9; ++j) {
                            if ((pair & (1 << j)) == 0) {
                                continue;
                            }
                            for (int u = 0; u < 9; ++u) {
                                if (u != a && u != b) {
                                    add_removal(Removal{.cell = cell_at(offset + u, j), .bits = bit});
                                }
                            }
                        }
                        if (remove(Technique::x_wing)) {
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    Board board_;
    std::array<int, 81> candidates_{};  // candidate masks; 0 for a filled cell
    std::array<Removal, 81> removals_{};  // the elimination being tried
    std::size_t removal_count_ = 0;
    int tier_ = 1;
    int effort_ = 0;
    int eliminations_ = 0;
    bool contradiction_ = false;
};

Rating analyze(const Board& board) {
    Rater rater(board);
    const Rating rating = rater.run();
    return rating;
}

// percentile: the midrank of value among the sorted samples, in [0, 1].
double percentile(const std::vector<double>& sorted, double value) {
    const std::size_t size = sorted.size();
    std::size_t low = 0;
    std::size_t high = size;
    while (low < high) {
        const std::size_t middle = (low + high) / 2;
        if (sorted[middle] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    const std::size_t left = low;
    high = size;
    while (low < high) {
        const std::size_t middle = (low + high) / 2;
        if (sorted[middle] <= value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    const double ranks = static_cast<double>(left + low);
    const double span = static_cast<double>(2 * size);
    return ranks / span;
}

struct Candidate {
    Board puzzle{};
    Board solution{};
    Rating rating;
};

// generate's onCandidate: keeps the candidate of the band closest to the target score
// and stops the trajectory once one lands within the tolerance of the median.
class TrajectoryJudge {
  public:
    TrajectoryJudge(int band, const std::vector<double>& samples, double target)
        : band_(band), samples_(samples), target_(target) {}

    bool consider(const Board& puzzle, const Board& solution, const Rating& rating) {
        if (rating.tier - 1 != band_) {
            return false;
        }
        ++accepted;
        matched = true;
        const double distance = std::abs(rating.score - target_);
        if (distance < best_distance) {
            best = Candidate{.puzzle = puzzle, .solution = solution, .rating = rating};
            has_best = true;
            best_distance = distance;
        }
        const double actual = percentile(samples_, rating.score);
        const double error = std::abs(actual - requested_quantile);
        if (error <= tolerance) {
            done = true;
            return true;
        }
        return false;
    }

    Candidate best;
    bool has_best = false;
    double best_distance = std::numeric_limits<double>::infinity();
    int accepted = 0;
    bool matched = false;  // reset by generate before each trajectory
    bool done = false;     // reset by generate before each trajectory

  private:
    int band_ = 0;
    const std::vector<double>& samples_;
    double target_ = 0.0;
};

// carve: one clue-removal trajectory from a fresh complete grid. Returns the number of
// uniqueness checks made.
int carve(const std::string& seed, Symmetry symmetry, TrajectoryJudge& judge) {
    SeededRandom random(seed);
    const Board empty{};
    ExactSearch fill(empty, 1, carve_node_budget, &random);
    const SearchResult filled = fill.run();
    if (filled.exhausted) {
        throw std::runtime_error("Exact search node budget exhausted; uniqueness is unproved.");
    }
    const Board solution = filled.solution;
    Board board = solution;
    const int order_size = symmetry == Symmetry::none ? 81 : 41;
    std::array<int, 81> order{};
    for (int i = 0; i < order_size; ++i) {
        order[static_cast<std::size_t>(i)] = i;
    }
    shuffle(std::span<int>(order.data(), static_cast<std::size_t>(order_size)), random);
    int checks = 0;
    int clues = 81;
    for (int k = 0; k < order_size; ++k) {
        const int i = order[static_cast<std::size_t>(k)];
        std::array<int, 2> group{i, 80 - i};
        const int group_size = symmetry == Symmetry::rotational && i != 40 ? 2 : 1;
        if (clues - group_size < clue_floor) {
            continue;
        }
        std::array<int, 2> saved{};
        for (int g = 0; g < group_size; ++g) {
            const std::size_t cell = static_cast<std::size_t>(group[static_cast<std::size_t>(g)]);
            saved[static_cast<std::size_t>(g)] = board[cell];
            board[cell] = 0;
        }
        ++checks;
        const SearchResult counted = count_solutions(board, carve_node_budget);
        const bool unique = !counted.exhausted && counted.count == 1;
        if (!unique) {
            for (int g = 0; g < group_size; ++g) {
                const std::size_t cell = static_cast<std::size_t>(group[static_cast<std::size_t>(g)]);
                board[cell] = saved[static_cast<std::size_t>(g)];
            }
            continue;
        }
        clues -= group_size;
        if (clues <= rating_clue_ceiling) {
            const Rating rating = analyze(board);
            if (rating.solved && judge.consider(board, solution, rating)) {
                break;
            }
        }
    }
    return checks;
}

// One `"name"` key at or after `from`, followed by optional spaces and a colon; returns
// the offset after the colon, or npos.
std::size_t find_key(const std::string& text, const std::string& name, std::size_t from) {
    const std::string quoted = "\"" + name + "\"";
    std::size_t at = text.find(quoted, from);
    if (at == std::string::npos) {
        return at;
    }
    at += quoted.size();
    while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t')) {
        ++at;
    }
    if (at >= text.size() || text[at] != ':') {
        return std::string::npos;
    }
    return at + 1;
}

std::size_t skip_space(const std::string& text, std::size_t at) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t')) {
        ++at;
    }
    return at;
}

// A JSON array of numbers at `at`. strtod rounds a decimal correctly, as JSON.parse
// does; the program keeps the "C" numeric locale (main sets only LC_CTYPE), and any
// other would stop at the decimal point and fail the separator check.
[[nodiscard]] bool read_scores(const std::string& text, std::size_t at, std::vector<double>& destination) {
    at = skip_space(text, at);
    if (at >= text.size() || text[at] != '[') {
        return false;
    }
    std::vector<double> scores;
    ++at;
    while (true) {
        at = skip_space(text, at);
        const char* start = text.c_str() + at;
        char* end = nullptr;
        const double value = std::strtod(start, &end);
        if (end == start || !std::isfinite(value)) {
            return false;
        }
        if (!scores.empty() && value < scores.back()) {
            return false;
        }
        scores.push_back(value);
        at = skip_space(text, static_cast<std::size_t>(end - text.c_str()));
        if (at >= text.size()) {
            return false;
        }
        if (text[at] == ']') {
            break;
        }
        if (text[at] != ',') {
            return false;
        }
        ++at;
    }
    if (scores.empty()) {
        return false;
    }
    destination = std::move(scores);
    return true;
}

} // namespace

bool read_calibration(const std::string& text, Calibration& destination) {
    std::size_t version = find_key(text, "version", 0);
    if (version == std::string::npos) {
        return false;
    }
    version = skip_space(text, version);
    const std::string expected = "\"" + std::string(engine_version) + "\"";
    if (text.compare(version, expected.size(), expected) != 0) {
        return false;
    }
    const std::size_t scores = find_key(text, "scores", 0);
    if (scores == std::string::npos) {
        return false;
    }
    Calibration read;
    for (std::size_t band = 0; band < 3; ++band) {
        const std::size_t list = find_key(text, band_names[band], scores);
        if (list == std::string::npos || !read_scores(text, list, read.scores[band])) {
            return false;
        }
    }
    destination = std::move(read);
    return true;
}

Generated generate(int band, const std::string& seed, const Calibration& calibration, Symmetry symmetry) {
    if (band < 0 || band > 2) {
        throw std::invalid_argument("Difficulty must be easy, medium, hard, or [0,1].");
    }
    const std::vector<double>& samples = calibration.scores[static_cast<std::size_t>(band)];
    if (samples.empty()) {
        throw std::invalid_argument("Calibration requires sorted finite score samples.");
    }
    // empiricalQuantile(samples, 0.5): samples[max(0, ceil(0.5 * n) - 1)].
    const std::size_t target_index = (samples.size() + 1) / 2 - 1;
    const double target = samples[target_index];
    TrajectoryJudge judge(band, samples, target);
    int matched_trajectories = 0;
    int attempts = 0;
    int checks = 0;
    for (; attempts < max_attempts; ++attempts) {
        judge.done = false;
        judge.matched = false;
        const std::string trajectory = seed + ":trajectory:" + std::to_string(attempts);
        checks += carve(trajectory, symmetry, judge);
        if (judge.matched) {
            ++matched_trajectories;
        }
        if (matched_trajectories >= candidate_budget) {
            judge.done = true;
        }
        if (judge.done) {
            ++attempts;
            break;
        }
    }
    if (!judge.has_best) {
        throw std::runtime_error("No " + std::string(band_names[static_cast<std::size_t>(band)]) + " puzzle found in " +
                                 std::to_string(max_attempts) +
                                 " trajectories. Increase maxAttempts or use another seed.");
    }
    // Recheck the exact returned board; a failed search is never read as unique.
    const SearchResult recheck = count_solutions(judge.best.puzzle, final_node_budget);
    if (recheck.exhausted) {
        throw std::runtime_error("Exact search node budget exhausted; uniqueness is unproved.");
    }
    if (recheck.count != 1) {
        throw std::runtime_error("Internal uniqueness invariant failed.");
    }
    const Rating rating = analyze(judge.best.puzzle);
    if (!rating.solved || rating.tier - 1 != band) {
        throw std::runtime_error("Internal difficulty invariant failed.");
    }
    Generated generated;
    generated.puzzle = judge.best.puzzle;
    generated.solution = judge.best.solution;
    generated.score = rating.score;
    generated.attempts = attempts;
    generated.candidates = judge.accepted;
    generated.matched_trajectories = matched_trajectories;
    generated.uniqueness_checks = checks + 1;
    return generated;
}

} // namespace games::sudoku_engine
