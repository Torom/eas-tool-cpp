#include "eas_analyzer.hpp"

#include <algorithm>
#include <array>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#include "chess.hpp"
#include "material_patterns.hpp"

namespace eas {

namespace {

constexpr std::array<std::string_view, 9> TERMINATION_ERROR_SUBSTRINGS = {
    "bandon", "talled", "onnect", "orfeit", "ime", "llegal", "raction", "ules", "oose"
};

GameOutcome parseResultString(std::string_view result) noexcept {
    if (result == "1-0") return GameOutcome::WHITE_WIN;
    if (result == "0-1") return GameOutcome::BLACK_WIN;
    if (result == "1/2-1/2") return GameOutcome::DRAW;
    return GameOutcome::UNKNOWN;
}

MaterialCounts extractMaterial(const chess::Board& board, chess::Color color) noexcept {
    MaterialCounts mc;
    mc.q = board.pieces(chess::PieceType::QUEEN, color).count();
    mc.r = board.pieces(chess::PieceType::ROOK, color).count();
    mc.l = board.pieces(chess::PieceType::BISHOP, color).count() +
           board.pieces(chess::PieceType::KNIGHT, color).count();
    mc.p = board.pieces(chess::PieceType::PAWN, color).count();
    return mc;
}

class EasPgnVisitor final : public chess::pgn::Visitor {
   public:
    EasPgnVisitor(std::vector<GameRecord>& games, bool store_pgn, int64_t& parse_warnings)
        : games_(games),
          store_pgn_(store_pgn),
          parse_warnings_(parse_warnings),
          bank_(PatternBank::instance()),
          startpos_board_(chess::constants::STARTPOS) {
        for (std::size_t i = 0; i < 6; ++i) {
            sac_white_[i].setRules(&bank_.sac_white[i], true);
            sac_black_[i].setRules(&bank_.sac_black[i], true);
        }
        no_endgame_.setRules(&bank_.no_endgame, false);
        no_endgame_draws_.setRules(&bank_.no_endgame_draws, false);
        imbalance_.setRules(&bank_.imbalance, true);
    }

    void startPgn() override {
        record_ = GameRecord{};
        fen_.clear();
        is_chess960_ = false;
        in_moves_ = false;
        move_error_ = false;
    }

    void header(std::string_view key, std::string_view value) override {
        if (key == "White") {
            record_.white = std::string(value);
        } else if (key == "Black") {
            record_.black = std::string(value);
        } else if (key == "Result") {
            record_.outcome = parseResultString(value);
        } else if (key == "Termination") {
            if (isTerminationError(value)) {
                record_.is_error_game = true;
            }
        } else if (key == "FEN") {
            fen_ = std::string(value);
        } else if (key == "Variant") {
            if (value == "Chess960" || value == "Fischerandom" || value == "fischerandom" ||
                value == "chess960") {
                is_chess960_ = true;
            }
        }

        if (store_pgn_) {
            record_.headers.emplace_back(std::string(key), std::string(value));
        }
    }

    void startMoves() override {
        in_moves_ = true;
        board_.set960(is_chess960_);
        if (!fen_.empty()) {
            if (!board_.setFen(fen_)) {
                move_error_ = true;
                ++parse_warnings_;
                return;
            }
        } else {
            board_ = startpos_board_;
            if (is_chess960_) board_.set960(true);
        }

        resetMatchers();
        stepMatchers(0);
    }

    void move(std::string_view move_str, std::string_view /*comment*/) override {
        if (move_error_ || !in_moves_) {
            return;
        }

        if (move_str.empty() || move_str == "1-0" || move_str == "0-1" ||
            move_str == "1/2-1/2" || move_str == "*") {
            return;
        }

        std::string_view san = move_str;
        while (!san.empty() && (san.back() == '!' || san.back() == '?')) {
            san.remove_suffix(1);
        }
        if (san.empty()) {
            return;
        }

        if (san.size() >= 3 && san[0] == '0' && san[1] == '-') {
            scratch_.assign(san);
            if (scratch_.size() >= 5 && scratch_.compare(0, 5, "0-0-0") == 0) {
                scratch_[0] = 'O';
                scratch_[2] = 'O';
                scratch_[4] = 'O';
                san = scratch_;
            } else if (scratch_.compare(0, 3, "0-0") == 0) {
                scratch_[0] = 'O';
                scratch_[2] = 'O';
                san = scratch_;
            }
        }

        chess::Move mv = chess::Move::NO_MOVE;
        try {
            mv = chess::uci::parseSan(board_, san, movelist_);
        } catch (...) {
            move_error_ = true;
            ++parse_warnings_;
            return;
        }

        if (mv == chess::Move::NO_MOVE) {
            move_error_ = true;
            ++parse_warnings_;
            return;
        }

        board_.makeMove(mv);
        ++record_.plies;

        if (store_pgn_) {
            record_.san_moves.emplace_back(san);
        }

        stepMatchers(record_.plies);
    }

    void endPgn() override {
        if (!in_moves_) {
            board_.set960(is_chess960_);
            if (!fen_.empty()) {
                board_.setFen(fen_);
            } else {
                board_ = startpos_board_;
                if (is_chess960_) board_.set960(true);
            }
            resetMatchers();
        } else if (!move_error_) {
            // Fix result tag for checkmate/stalemate like pgn-extract --fixresulttags.
            const auto [reason, res] = board_.isGameOver();
            if (reason == chess::GameResultReason::CHECKMATE) {
                const chess::Color winner = ~board_.sideToMove();
                record_.outcome = (winner == chess::Color::WHITE) ? GameOutcome::WHITE_WIN
                                                                  : GameOutcome::BLACK_WIN;
            } else if (reason == chess::GameResultReason::STALEMATE) {
                record_.outcome = GameOutcome::DRAW;
            }
        }

        // Store hierarchical sacrifice levels and first 1-pawn sac plies.
        record_.white_1sac_ply = sac_white_[0].firstMatchPly();
        record_.black_1sac_ply = sac_black_[0].firstMatchPly();

        record_.white_sac_level = 0;
        for (std::size_t i = 0; i < SAC_LEVELS.size(); ++i) {
            if (sac_white_[i].matched()) {
                record_.white_sac_level = SAC_LEVELS[i];
            } else {
                break;
            }
        }

        record_.black_sac_level = 0;
        for (std::size_t i = 0; i < SAC_LEVELS.size(); ++i) {
            if (sac_black_[i].matched()) {
                record_.black_sac_level = SAC_LEVELS[i];
            } else {
                break;
            }
        }

        record_.reached_endgame_win = no_endgame_.matched();
        record_.reached_endgame_draw = no_endgame_draws_.matched();
        record_.has_imbalance = imbalance_.matched();

        if (store_pgn_) {
            const std::string fixed_result = outcomeToString(record_.outcome);
            bool found_result = false;
            for (auto& [k, v] : record_.headers) {
                if (k == "Result") {
                    v = fixed_result;
                    found_result = true;
                    break;
                }
            }
            if (!found_result) {
                record_.headers.emplace_back("Result", fixed_result);
            }
        }

        // Skip completely empty phantom games.
        if (!record_.white.empty() || !record_.black.empty() || record_.plies > 0) {
            games_.push_back(std::move(record_));
        }
    }

   private:
    void resetMatchers() noexcept {
        for (auto& m : sac_white_) m.reset();
        for (auto& m : sac_black_) m.reset();
        no_endgame_.reset();
        no_endgame_draws_.reset();
        imbalance_.reset();
    }

    void stepMatchers(int ply) noexcept {
        const MaterialCounts w = extractMaterial(board_, chess::Color::WHITE);
        const MaterialCounts b = extractMaterial(board_, chess::Color::BLACK);

        // Determine which matchers are needed based on the Result header.
        // If result is UNKNOWN (could be fixed by checkmate/stalemate), run all.
        const GameOutcome hint = record_.outcome;
        const bool run_white_sacs = (hint == GameOutcome::WHITE_WIN || hint == GameOutcome::UNKNOWN);
        const bool run_black_sacs = (hint == GameOutcome::BLACK_WIN || hint == GameOutcome::UNKNOWN);
        const bool run_draw_checks = (hint == GameOutcome::DRAW || hint == GameOutcome::UNKNOWN);
        const bool run_win_checks = (hint == GameOutcome::WHITE_WIN ||
                                     hint == GameOutcome::BLACK_WIN ||
                                     hint == GameOutcome::UNKNOWN);

        if (run_white_sacs) {
            for (auto& m : sac_white_) {
                m.step(w, b, ply);
            }
        } else if (run_draw_checks) {
            // Draws need 1_pawnsac_white to detect material advantage/disadvantage.
            sac_white_[0].step(w, b, ply);
        }

        if (run_black_sacs) {
            for (auto& m : sac_black_) {
                m.step(w, b, ply);
            }
        } else if (run_draw_checks) {
            // Draws need 1_pawnsac_black to detect material advantage/disadvantage.
            sac_black_[0].step(w, b, ply);
        }

        if (run_win_checks) {
            no_endgame_.step(w, b, ply);
            imbalance_.step(w, b, ply);
        }
        if (run_draw_checks) {
            no_endgame_draws_.step(w, b, ply);
        }
    }

    std::vector<GameRecord>& games_;
    bool store_pgn_;
    int64_t& parse_warnings_;
    const PatternBank& bank_;

    const chess::Board startpos_board_;
    chess::Board board_;
    chess::Movelist movelist_;
    GameRecord record_;
    std::string fen_;
    std::string scratch_;
    bool is_chess960_ = false;
    bool in_moves_ = false;
    bool move_error_ = false;

    std::array<PatternMatcher, 6> sac_white_;
    std::array<PatternMatcher, 6> sac_black_;
    PatternMatcher no_endgame_;
    PatternMatcher no_endgame_draws_;
    PatternMatcher imbalance_;
};

}  // namespace

bool isTerminationError(std::string_view termination) noexcept {
    for (std::string_view sub : TERMINATION_ERROR_SUBSTRINGS) {
        if (termination.find(sub) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

int computeMoveAverage(int64_t total_plies, int64_t num_games) noexcept {
    if (num_games <= 0) {
        return 0;
    }
    const int64_t rounded_plies = (2 * total_plies + num_games) / (2 * num_games);
    return static_cast<int>(rounded_plies / 2);
}

PercentResult computePercent(int64_t total, int64_t count) {
    PercentResult res;
    if (total <= 0) {
        res.x100 = 0;
        res.formatted = "00.00%";
        return res;
    }

    const int64_t rounded = (count * 20000 + total) / (2 * total);
    if (rounded >= 10000) {
        res.x100 = 10000;
        res.formatted = "100.0%";
        return res;
    }

    res.x100 = static_cast<int>(rounded);
    const int whole = res.x100 / 100;
    const int frac = res.x100 % 100;

    std::ostringstream oss;
    oss << std::setw(2) << std::setfill('0') << whole << '.'
        << std::setw(2) << std::setfill('0') << frac << '%';
    res.formatted = oss.str();
    return res;
}

int64_t computeBadDrawPoints(int64_t total_draws, int64_t bad_draws) {
    const int64_t good_draws = total_draws - bad_draws;
    const PercentResult good_pct = computePercent(total_draws, good_draws);
    const int64_t gd = good_pct.x100 / 100;  // Integer truncation as in EAS_Tool_V6.0.bat
    const int64_t temp_bd = (gd * gd * gd) / 3000;
    return temp_bd * temp_bd;
}

std::string outcomeToString(GameOutcome outcome) {
    switch (outcome) {
        case GameOutcome::WHITE_WIN:
            return "1-0";
        case GameOutcome::BLACK_WIN:
            return "0-1";
        case GameOutcome::DRAW:
            return "1/2-1/2";
        case GameOutcome::UNKNOWN:
            return "*";
    }
    return "*";
}

std::vector<GameRecord> analyzePgnStream(std::istream& input,
                                         bool store_pgn,
                                         int64_t* parse_warnings) {
    std::vector<GameRecord> games;
    int64_t warnings = 0;

    EasPgnVisitor visitor(games, store_pgn, warnings);
    chess::pgn::StreamParser parser(input);
    parser.setParseVariations(false);
    parser.readGames(visitor);

    if (parse_warnings) {
        *parse_warnings = warnings;
    }
    return games;
}

EasResults computeEasResults(const std::vector<GameRecord>& games,
                             const AnalyzeOptions& options) {
    EasResults results;
    results.total_games = static_cast<int64_t>(games.size());

    // 1) Global average length of all won games (newsource_onlywins.pgn in .bat).
    int64_t all_win_plies = 0;
    int64_t all_win_count = 0;
    for (const auto& g : games) {
        if (g.outcome == GameOutcome::WHITE_WIN || g.outcome == GameOutcome::BLACK_WIN) {
            all_win_plies += g.plies;
            ++all_win_count;
        }
    }

    results.avg_length_all_wins = (options.hard_moveaverage > 0)
                                      ? options.hard_moveaverage
                                      : computeMoveAverage(all_win_plies, all_win_count);

    results.shortwin_movelimit = std::clamp(results.avg_length_all_wins - 15, 30, 95);
    results.sh_level1 = results.shortwin_movelimit;
    results.sh_level2 = results.shortwin_movelimit - 5;
    results.sh_level3 = results.shortwin_movelimit - 10;
    results.sh_level4 = results.shortwin_movelimit - 15;
    results.sh_level5 = results.shortwin_movelimit - 20;

    results.earlysac_limit = std::max(10, results.avg_length_all_wins / 2);
    results.earlysearchsac_limit = results.earlysac_limit + 8;

    // 2) Collect unique engines and game counts.
    std::unordered_map<std::string, int64_t> game_counts;
    std::unordered_map<std::string, std::vector<std::size_t>> engine_games;
    for (std::size_t idx = 0; idx < games.size(); ++idx) {
        const auto& g = games[idx];
        if (!g.white.empty()) {
            ++game_counts[g.white];
            engine_games[g.white].push_back(idx);
        }
        if (!g.black.empty() && g.black != g.white) {
            ++game_counts[g.black];
            engine_games[g.black].push_back(idx);
        } else if (!g.black.empty()) {
            ++game_counts[g.black];
        }
    }

    std::vector<std::string> selected_engines;
    if (!options.target_engine.empty()) {
        if (game_counts.find(options.target_engine) == game_counts.end()) {
            throw std::runtime_error("Target engine not found in PGN: " + options.target_engine);
        }
        selected_engines.push_back(options.target_engine);
    } else if (options.gauntlet) {
        std::string best_name;
        int64_t best_count = -1;
        for (const auto& [name, count] : game_counts) {
            if (count > best_count || (count == best_count && name < best_name)) {
                best_count = count;
                best_name = name;
            }
        }
        if (!best_name.empty()) {
            selected_engines.push_back(best_name);
        }
    } else {
        selected_engines.reserve(game_counts.size());
        for (const auto& [name, _] : game_counts) {
            selected_engines.push_back(name);
        }
        std::sort(selected_engines.begin(), selected_engines.end());
    }

    // 3) Evaluate each engine.
    results.engines.reserve(selected_engines.size());
    for (const std::string& name : selected_engines) {
        EngineStats es;
        es.name = name;

        int64_t win_plies_sum = 0;
        int64_t short_l5 = 0;
        int64_t short_l4 = 0;
        int64_t short_l3 = 0;
        int64_t short_l2 = 0;
        int64_t short_l1 = 0;

        int64_t sac_opt1 = 0;
        int64_t sac_opt2 = 0;
        int64_t sac_opt3 = 0;
        int64_t sac_opt4 = 0;
        int64_t sac_opt5 = 0;
        int64_t sac_opt9 = 0;
        int64_t numb_1sacs = 0;
        int64_t numb_early = 0;

        const auto& indices = engine_games[name];
        for (std::size_t idx : indices) {
            const auto& g = games[idx];
            const bool is_white = (g.white == name);
            const bool is_black = (g.black == name);

            if (g.outcome == GameOutcome::DRAW && (is_white || is_black)) {
                ++es.numb_draws;
                bool adv = false;
                bool disadv = false;
                if (is_white) {
                    adv = adv || (g.black_1sac_ply >= 0);
                    disadv = disadv || (g.white_1sac_ply >= 0);
                }
                if (is_black) {
                    adv = adv || (g.white_1sac_ply >= 0);
                    disadv = disadv || (g.black_1sac_ply >= 0);
                }
                const bool bad_draw = (!g.reached_endgame_draw || adv) && !disadv;
                if (bad_draw) {
                    ++es.numb_bad_draws;
                }
                continue;
            }

            if (g.is_error_game) {
                continue;
            }

            const bool won_as_white = (is_white && g.outcome == GameOutcome::WHITE_WIN);
            const bool won_as_black = (is_black && g.outcome == GameOutcome::BLACK_WIN);
            if (!won_as_white && !won_as_black) {
                continue;
            }

            ++es.numb_wins;
            win_plies_sum += g.plies;

            const int moves = g.fullMoves();
            if (moves <= results.sh_level5) {
                ++short_l5;
            } else if (moves <= results.sh_level4) {
                ++short_l4;
            } else if (moves <= results.sh_level3) {
                ++short_l3;
            } else if (moves <= results.sh_level2) {
                ++short_l2;
            } else if (moves <= results.sh_level1) {
                ++short_l1;
            }

            const int sac_level = won_as_white ? g.white_sac_level : g.black_sac_level;
            const int sac1_ply = won_as_white ? g.white_1sac_ply : g.black_1sac_ply;

            if (sac_level >= 1) {
                ++numb_1sacs;
                if (sac1_ply >= 0 && sac1_ply <= results.earlysearchsac_limit) {
                    ++numb_early;
                }
            }

            switch (sac_level) {
                case 9:
                    ++sac_opt9;
                    break;
                case 5:
                    ++sac_opt5;
                    break;
                case 4:
                    ++sac_opt4;
                    break;
                case 3:
                    ++sac_opt3;
                    break;
                case 2:
                    ++sac_opt2;
                    break;
                case 1:
                    ++sac_opt1;
                    break;
                default:
                    break;
            }
        }

        es.avg_length_eng_wins = computeMoveAverage(win_plies_sum, es.numb_wins);
        es.warning = (es.numb_wins < 50 || es.numb_draws < 30);

        // Bad draws
        es.bad_draws_pct = computePercent(es.numb_draws, es.numb_bad_draws);
        es.eas_bad_draws = computeBadDrawPoints(es.numb_draws, es.numb_bad_draws);

        // Short wins
        es.short_l5_pct = computePercent(es.numb_wins, short_l5);
        es.short_l4_pct = computePercent(es.numb_wins, short_l4);
        es.short_l3_pct = computePercent(es.numb_wins, short_l3);
        es.short_l2_pct = computePercent(es.numb_wins, short_l2);
        es.short_l1_pct = computePercent(es.numb_wins, short_l1);
        const int64_t very_short_wins = short_l5 + short_l4;
        const int64_t all_short_wins = very_short_wins + short_l3 + short_l2 + short_l1;
        es.very_short_pct = computePercent(es.numb_wins, very_short_wins);
        es.all_shorts_pct = computePercent(es.numb_wins, all_short_wins);

        es.eas_short_wins = static_cast<int64_t>(es.short_l5_pct.x100) * 100 +
                            static_cast<int64_t>(es.short_l4_pct.x100) * 68 +
                            static_cast<int64_t>(es.short_l3_pct.x100) * 42 +
                            static_cast<int64_t>(es.short_l2_pct.x100) * 27 +
                            static_cast<int64_t>(es.short_l1_pct.x100) * 18;

        // Early sacrifices + average win length bonus
        es.early_sacs_pct = computePercent(numb_1sacs, numb_early);
        const int64_t early_term = es.early_sacs_pct.x100 / 18;
        es.eas_earlysacs = early_term * early_term;
        const int avg_diff = results.avg_length_all_wins - es.avg_length_eng_wins;
        if (avg_diff > 0) {
            es.eas_earlysacs += static_cast<int64_t>(avg_diff) * 5000;
        }

        // Sacrifices
        const int64_t sac_sum = sac_opt1 + sac_opt2 + sac_opt3 + sac_opt4 + sac_opt5 + sac_opt9;
        es.all_sacs_pct = computePercent(es.numb_wins, sac_sum);
        es.sac_1_pct = computePercent(es.numb_wins, sac_opt1);
        es.sac_2_pct = computePercent(es.numb_wins, sac_opt2);
        es.sac_3_pct = computePercent(es.numb_wins, sac_opt3);
        es.sac_4_pct = computePercent(es.numb_wins, sac_opt4);
        es.sac_5_pct = computePercent(es.numb_wins, sac_opt5);
        es.sac_q_pct = computePercent(es.numb_wins, sac_opt9);

        es.eas_sacs = static_cast<int64_t>(es.sac_1_pct.x100) * 10 +
                      static_cast<int64_t>(es.sac_2_pct.x100) * 50 +
                      static_cast<int64_t>(es.sac_3_pct.x100) * 100 +
                      static_cast<int64_t>(es.sac_4_pct.x100) * 150 +
                      static_cast<int64_t>(es.sac_5_pct.x100) * 200 +
                      static_cast<int64_t>(es.sac_q_pct.x100) * 250;

        es.total_eas = es.eas_bad_draws + es.eas_short_wins + es.eas_earlysacs + es.eas_sacs;
        results.engines.push_back(std::move(es));
    }

    // Sort descending by EAS score; tie-break alphabetically.
    std::sort(results.engines.begin(), results.engines.end(),
              [](const EngineStats& a, const EngineStats& b) {
                  if (a.total_eas != b.total_eas) {
                      return a.total_eas > b.total_eas;
                  }
                  return a.name < b.name;
              });

    return results;
}

}  // namespace eas
