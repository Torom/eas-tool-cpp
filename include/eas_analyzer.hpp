#ifndef EAS_ANALYZER_HPP
#define EAS_ANALYZER_HPP

#include <cstdint>
#include <istream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eas {

enum class GameOutcome : std::uint8_t {
    WHITE_WIN,
    BLACK_WIN,
    DRAW,
    UNKNOWN
};

struct GameRecord {
    std::string white;
    std::string black;
    GameOutcome outcome = GameOutcome::UNKNOWN;
    bool is_error_game = false;
    int plies = 0;

    // Highest hierarchical sacrifice level matched (0, 1, 2, 3, 4, 5, 9).
    int white_sac_level = 0;
    int black_sac_level = 0;

    // Earliest ply at which 1_pawnsac pattern completed (-1 if never).
    int white_1sac_ply = -1;
    int black_1sac_ply = -1;

    // Whether game reached endgame material (inverse of pgn-extract -zno_endgame*).
    bool reached_endgame_win = false;
    bool reached_endgame_draw = false;

    // Whether material imbalance pattern matched.
    bool has_imbalance = false;

    // Optional clean PGN data (populated when AnalyzeOptions::store_pgn is true).
    std::vector<std::pair<std::string, std::string>> headers;
    std::vector<std::string> san_moves;

    [[nodiscard]] int fullMoves() const noexcept { return (plies + 1) / 2; }
};

struct PercentResult {
    int x100 = 0;           // Rounded percent * 100 (0..10000)
    std::string formatted;  // e.g. "07.25%", "100.0%"
};

struct EngineStats {
    std::string name;
    int64_t numb_wins = 0;
    int64_t numb_draws = 0;
    bool warning = false;  // True when wins < 50 or draws < 30

    int avg_length_eng_wins = 0;

    // Bad draws
    int64_t numb_bad_draws = 0;
    PercentResult bad_draws_pct;

    // Short wins (mutually exclusive buckets from shortest to longest)
    PercentResult all_shorts_pct;
    PercentResult short_l5_pct;  // <= sh_level5 (weight 100)
    PercentResult short_l4_pct;  // (sh_level5, sh_level4] (weight 68)
    PercentResult short_l3_pct;  // (sh_level4, sh_level3] (weight 42)
    PercentResult short_l2_pct;  // (sh_level3, sh_level2] (weight 27)
    PercentResult short_l1_pct;  // (sh_level2, sh_level1] (weight 18)
    PercentResult very_short_pct;  // <= sh_level4 (single-stat C)

    // Sacrifices (mutually exclusive by highest hierarchical level)
    PercentResult all_sacs_pct;
    PercentResult sac_q_pct;  // level 9 (weight 250)
    PercentResult sac_5_pct;  // level 5 (weight 200)
    PercentResult sac_4_pct;  // level 4 (weight 150)
    PercentResult sac_3_pct;  // level 3 (weight 100)
    PercentResult sac_2_pct;  // level 2 (weight 50)
    PercentResult sac_1_pct;  // level 1 (weight 10)
    PercentResult early_sacs_pct;

    // EAS score breakdown
    int64_t eas_bad_draws = 0;
    int64_t eas_short_wins = 0;
    int64_t eas_earlysacs = 0;
    int64_t eas_sacs = 0;
    int64_t total_eas = 0;
};

struct AnalyzeOptions {
    int hard_moveaverage = 0;  // >0 overrides calculated avg_length_all_wins
    bool gauntlet = false;     // Evaluate only the player with the most games
    std::string target_engine; // If non-empty, evaluate only this player
    bool store_pgn = true;     // Retain headers and clean SAN moves for PGN output
};

struct EasResults {
    int avg_length_all_wins = 0;
    int shortwin_movelimit = 30;
    int sh_level1 = 30;
    int sh_level2 = 25;
    int sh_level3 = 20;
    int sh_level4 = 15;
    int sh_level5 = 10;
    int earlysac_limit = 10;
    int earlysearchsac_limit = 18;
    int64_t total_games = 0;
    int64_t parse_warnings = 0;

    std::vector<EngineStats> engines;  // Sorted descending by total_eas
};

// Pure helper functions (exposed for unit testing).
[[nodiscard]] bool isTerminationError(std::string_view termination) noexcept;
[[nodiscard]] int computeMoveAverage(int64_t total_plies, int64_t num_games) noexcept;
[[nodiscard]] PercentResult computePercent(int64_t total, int64_t count);
[[nodiscard]] int64_t computeBadDrawPoints(int64_t total_draws, int64_t bad_draws);
[[nodiscard]] std::string outcomeToString(GameOutcome outcome);

// Parse and analyze all games from a PGN input stream.
[[nodiscard]] std::vector<GameRecord> analyzePgnStream(std::istream& input,
                                                       bool store_pgn = true,
                                                       int64_t* parse_warnings = nullptr);

// Compute EAS V6.0 scoring from analyzed game records.
[[nodiscard]] EasResults computeEasResults(const std::vector<GameRecord>& games,
                                           const AnalyzeOptions& options = {});

}  // namespace eas

#endif  // EAS_ANALYZER_HPP
