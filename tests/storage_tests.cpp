#include "storage.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>
#include "test_paths.hpp"
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
int main() {
    std::filesystem::path root =
        games_test::scratch_directory("games-storage-test-");
    std::filesystem::path path = root / "save.txt";
    games::Cabinet source;
    source.active = 2;
    source.back = 3;
    source.reduced = true;
    for (int i = 0; i < games::kind_count; ++i) {
        source.started[i] = true;
        source.games[i].deal(static_cast<games::Kind>(i), 1234 + i);
    }
    source.player_name = "Ada \"Ace\"";
    source.result_recorded[2] = true;
    games::State finished = source.games[2].state;
    finished.over = true;
    for (int i = 0; i < 15; ++i) {
        finished.moves = 100 - i;
        require(games::add_top_score(source.top_scores, finished, "Player " + std::to_string(i)),
                "qualifying result");
    }
    require(source.top_scores[5].size() == 10, "only top ten retained");
    require(source.top_scores[5].front().value == 86 && source.top_scores[5].back().value == 95,
            "low move counts rank first");
    finished.moves = 999;
    require(!games::qualifies(source.top_scores, finished), "nonqualifying result excluded");
    finished.kind = games::Kind::solitaire;
    finished.score = 300;
    require(games::add_top_score(source.top_scores, finished, source.player_name),
            "solitaire high score");
    finished.score = 400;
    require(games::add_top_score(source.top_scores, finished, "Bea"), "higher score accepted");
    require(source.top_scores[0].front().value == 400, "higher solitaire score ranks first");
    finished.draw_count = 3;
    require(games::qualifies(source.top_scores, finished) && source.top_scores[1].empty(),
            "draw profiles isolated");
    require(!games::add_top_score(source.top_scores, finished, "   "), "blank names rejected");
    require(!games::add_top_score(source.top_scores, finished, "A\nB"),
            "control characters rejected");
    source.games[0].draw();
    {
        // A TriPeaks run under way: its count is kept.
        games::Game& peaks = source.games[static_cast<int>(games::Kind::tripeaks)];
        const games::Move m = peaks.hint();
        if (m.from >= 0)
            require(peaks.move(m), "TriPeaks play");
        else
            require(peaks.draw(), "TriPeaks turn");
    }
    source.games[3].pass({0, 1, 2});
    source.games[3].play(source.games[3].computer_choice());
    require(games::save_cabinet(path, source), "save");
    games::Cabinet loaded;
    require(games::load_cabinet(path, loaded), "load");
    require(loaded.active == 2 && loaded.back == 3 && loaded.reduced, "settings roundtrip");
    require(loaded.player_name == source.player_name && loaded.result_recorded[2],
            "name and result latch roundtrip");
    require(loaded.top_scores[5].size() == 10 && loaded.top_scores[0][1].name == source.player_name,
            "named scores survive quit");
    require(loaded.games[4].state.run == source.games[4].state.run, "TriPeaks run roundtrip");
    for (int i = 0; i < games::kind_count; ++i) {
        require(loaded.games[i].invariant(), "saved conservation");
        require(loaded.games[i].state.seed == source.games[i].state.seed, "saved seed");
        for (int p = 0; p < games::pile_count; ++p) {
            const games::Pile& a = source.games[i].state.piles[p];
            const games::Pile& b = loaded.games[i].state.piles[p];
            require(a.size() == b.size(), "pile size");
            for (std::size_t c = 0; c < a.size(); ++c)
                require(a[c].id == b[c].id && a[c].up == b[c].up, "card order/visibility");
        }
    }
    {
        std::ofstream out(path, std::ios::app);
        out << "corrupt";
    }
    require(!games::load_cabinet(path, loaded), "corruption rejected");
    require(loaded.back == 3, "failed read preserves previous cabinet");
    {
        std::ofstream out(path);
        out << "RAINSTAR_GAMES 999 0\n";
    }
    require(!games::load_cabinet(path, loaded), "unknown version rejected");
    {
        // A version 2 save, as PlaySuite wrote it before TriPeaks: four games of 20 piles and
        // seven score lists. It still loads, TriPeaks not yet started.
        games::Game klondike;
        klondike.deal(games::Kind::solitaire, 77);
        std::ostringstream payload;
        payload << "0 0 0 1 1\n1\n0 77 0 0 0 1 1 0 0 0 0 0 1 0\n0 0 0 0 0 0 0 0 \n";
        for (int p = 0; p < 20; ++p) {
            const games::Pile& pile = klondike.state.piles[p];
            payload << pile.size();
            for (const games::Card& c : pile)
                payload << ' ' << c.rank << ' ' << c.suit << ' ' << c.id << ' ' << c.up;
            payload << '\n';
        }
        payload << "0\n0\n0\n0 0 0 0 \n\"Old Hand\"\n";
        for (int profile = 0; profile < 7; ++profile)
            payload << (profile == 0 ? "1\n\"Old Hand\" 120\n" : "0\n");
        const std::string data = payload.str();
        std::uint64_t hash = 14695981039346656037ULL;
        for (unsigned char c : data) {
            hash ^= c;
            hash *= 1099511628211ULL;
        }
        {
            std::ofstream out(path, std::ios::binary);
            out << "RAINSTAR_GAMES 2 " << hash << '\n' << data;
        }
        games::Cabinet old;
        require(games::load_cabinet(path, old), "a version 2 save loads");
        require(old.started[0] && !old.started[4] && old.player_name == "Old Hand" && old.top_scores[0].size() == 1 &&
                    old.top_scores[0][0].value == 120 && old.top_scores[7].empty() && old.games[0].state.seed == 77,
                "its game, name and scores kept; TriPeaks not started");
        require(games::save_cabinet(path, old) && games::load_cabinet(path, loaded) && loaded.started[0], "saved again as version 3");
    }
    {
        // Save admission, the class: a saved card game is admitted only in a shape play reaches
        // (Game::invariant is the reader's test). Each crafted state below keeps all 52 or 104
        // cards, so only the shape is wrong; each must be refused. The dealt states are the
        // negative control and must be admitted.
        std::vector<games::Game> dealt(games::kind_count);
        for (int k = 0; k < games::kind_count; ++k) {
            dealt[k].deal(static_cast<games::Kind>(k), 4321 + k);
            require(dealt[k].invariant(), "a dealt game is admitted (control)");
        }
        std::vector<games::Game> crafted;
        {
            // Klondike: a 25-card talon (the solver's talon holds 24).
            games::Game g = dealt[static_cast<int>(games::Kind::solitaire)];
            games::Card c = g.state.piles[0].back();
            g.state.piles[0].pop_back();
            c.up = false;
            g.state.piles[14].push_back(c);
            crafted.push_back(g);
        }
        {
            // Klondike: a column with more face-down cards than its deal gives it.
            games::Game g = dealt[static_cast<int>(games::Kind::solitaire)];
            games::Card c = g.state.piles[6].back();
            g.state.piles[6].pop_back();
            c.up = false;
            g.state.piles[1].insert(g.state.piles[1].begin(), c);
            g.state.piles[6].back().up = true;
            crafted.push_back(g);
        }
        {
            // Spider: a 51-card stock.
            games::Game g = dealt[static_cast<int>(games::Kind::spider)];
            games::Card c = g.state.piles[0].back();
            g.state.piles[0].pop_back();
            g.state.piles[0].back().up = true;
            c.up = false;
            g.state.piles[14].push_back(c);
            crafted.push_back(g);
        }
        {
            // FreeCell: two cards in one cell.
            games::Game g = dealt[static_cast<int>(games::Kind::freecell)];
            for (int n = 0; n < 2; ++n) {
                g.state.piles[16].push_back(g.state.piles[n].back());
                g.state.piles[n].pop_back();
            }
            crafted.push_back(g);
        }
        {
            // Hearts: a card on the trick with the turn still at the leader.
            games::Game g = dealt[static_cast<int>(games::Kind::hearts)];
            g.state.passing = false;
            g.state.piles[10].push_back(g.state.piles[static_cast<std::size_t>(g.state.leader)].back());
            g.state.piles[static_cast<std::size_t>(g.state.leader)].pop_back();
            crafted.push_back(g);
        }
        {
            // TriPeaks: two cards at one place.
            games::Game g = dealt[static_cast<int>(games::Kind::tripeaks)];
            const int place = games::tripeaks_pile(0);
            g.state.piles[static_cast<std::size_t>(place)].push_back(g.state.piles[15].back());
            g.state.piles[15].pop_back();
            if (g.state.piles[15].empty()) {
                g.state.piles[15].push_back(g.state.piles[14].back());
                g.state.piles[14].pop_back();
            }
            crafted.push_back(g);
        }
        {
            // Any kind: a card whose rank is not the one its id names.
            games::Game g = dealt[static_cast<int>(games::Kind::freecell)];
            g.state.piles[0].back().rank = g.state.piles[0].back().rank % 13 + 1;
            crafted.push_back(g);
        }
        {
            // Any kind: one card twice, another missing.
            games::Game g = dealt[static_cast<int>(games::Kind::freecell)];
            g.state.piles[0].back() = g.state.piles[1].back();
            crafted.push_back(g);
        }
        for (const games::Game& g : crafted)
            require(!g.invariant(), "a crafted card state is refused");
    }
    std::filesystem::remove_all(root);
    std::cout << "Passed: all-game saves, card ordering, settings, checksum, future-version "
                 "rejection and unchanged destination on failure.\n";
}
