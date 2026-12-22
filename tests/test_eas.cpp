#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "eas_analyzer.hpp"
#include "eas_report.hpp"
#include "material_patterns.hpp"

namespace {

int g_passed = 0;

void check(bool cond, const char* msg, int line) {
    if (!cond) {
        std::cerr << "FAIL at line " << line << ": " << msg << '\n';
        std::exit(1);
    }
    ++g_passed;
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testRelOpsAndParsing() {
    // EXACTLY (and omitted piece defaults to EXACTLY 0)
    {
        auto r = eas::parseMaterialRule("00 q1r2l4p3 q0r*l*p*");
        CHECK(r.move_depth == 0);
        CHECK(!r.both_colors);
        eas::MaterialCounts w{1, 2, 4, 3};
        eas::MaterialCounts b{0, 0, 0, 0};
        CHECK(r.side1.matches(w, b));
        CHECK(r.side2.matches(b, w));
        w.q = 2;
        CHECK(!r.side1.matches(w, b));
    }

    // AT_LEAST (bare +, N+, *) and AT_MOST (bare -, N-)
    {
        auto r = eas::parseMaterialRule("00 q+r1-l-p3+ q*r*l*p4-");
        eas::MaterialCounts w{1, 1, 1, 3};
        eas::MaterialCounts b{0, 0, 0, 4};
        CHECK(r.side1.matches(w, b) && r.side2.matches(b, w));
        w.q = 0;
        CHECK(!r.side1.matches(w, b));
        w.q = 1;
        w.r = 2;
        CHECK(!r.side1.matches(w, b));
        w.r = 1;
        w.l = 2;
        CHECK(!r.side1.matches(w, b));
        w.l = 1;
        b.p = 5;
        CHECK(!r.side2.matches(b, w));
    }

    // EQ_OPP (=), NE_OPP (#)
    {
        auto r = eas::parseMaterialRule("00 q*r*l*p* q=r#l*p*");
        eas::MaterialCounts w{1, 2, 2, 8};
        eas::MaterialCounts b{1, 1, 2, 8};
        CHECK(r.side2.matches(b, w));
        b.r = 2;
        CHECK(!r.side2.matches(b, w));
        b.r = 1;
        b.q = 0;
        CHECK(!r.side2.matches(b, w));
    }

    // CRITICAL pgn-extract semantics:
    // N>= means EXACTLY other + N; N<= means EXACTLY other - N
    // N>  means >= other + N;      N<  means <= other - N
    {
        auto r = eas::parseMaterialRule("00 q*r*l*p* q1>=r2<=l1>p2<");
        eas::MaterialCounts w{1, 2, 2, 5};
        eas::MaterialCounts b{2, 0, 3, 3};
        CHECK(r.side2.matches(b, w));
        // l1> allows >= other + 1 (e.g. 4 vs 2)
        b.l = 4;
        CHECK(r.side2.matches(b, w));
        // p2< allows <= other - 2 (e.g. 2 vs 5)
        b.p = 2;
        CHECK(r.side2.matches(b, w));
        // q1>= rejects other + 2 (must be exact!)
        b.q = 3;
        CHECK(!r.side2.matches(b, w));
        b.q = 2;
        // r2<= rejects other - 3 (must be exact!)
        eas::MaterialCounts w2{1, 3, 2, 5};
        eas::MaterialCounts b2{2, 0, 3, 3};
        CHECK(!r.side2.matches(b2, w2));
    }

    // Omitted pieces default to EXACTLY 0
    {
        auto r = eas::parseMaterialRule("00 r1 p1");
        CHECK(r.side1.matches({0, 1, 0, 0}, {0, 0, 0, 1}));
        CHECK(!r.side1.matches({0, 1, 1, 0}, {0, 0, 0, 1}));
    }
}

void testPatternMatcherDepthAndColors() {
    std::vector<eas::MaterialRule> rules;
    rules.push_back(eas::parseMaterialRule("02 r*l*p* q1>=r=l=p*", false));
    eas::PatternMatcher pm(&rules);

    eas::MaterialCounts sac_w{0, 2, 2, 8};
    eas::MaterialCounts sac_b{1, 2, 2, 8};
    eas::MaterialCounts eq{1, 2, 2, 8};

    // Depth 02 requires 3 consecutive matching positions (0 -> 1 -> 2 -> match).
    pm.step(sac_w, sac_b, 10);
    CHECK(!pm.matched());
    pm.step(sac_w, sac_b, 11);
    CHECK(!pm.matched());
    // Interrupt before 3rd match -> resets counter.
    pm.step(eq, eq, 12);
    CHECK(!pm.matched());
    pm.step(sac_w, sac_b, 13);
    CHECK(!pm.matched());
    pm.step(sac_w, sac_b, 14);
    CHECK(!pm.matched());
    pm.step(sac_w, sac_b, 15);
    CHECK(pm.matched());
    CHECK(pm.firstMatchPly() == 15);

    // Non-both_colors matcher must NOT match swapped colors.
    pm.reset();
    pm.step(sac_b, sac_w, 1);
    pm.step(sac_b, sac_w, 2);
    pm.step(sac_b, sac_w, 3);
    CHECK(!pm.matched());

    // both_colors matcher MUST match swapped colors.
    rules[0].both_colors = true;
    pm.reset();
    pm.step(sac_b, sac_w, 1);
    pm.step(sac_b, sac_w, 2);
    pm.step(sac_b, sac_w, 3);
    CHECK(pm.matched());
    CHECK(pm.firstMatchPly() == 3);

    // move_depth 00 matches immediately on first matching position.
    std::vector<eas::MaterialRule> instant;
    instant.push_back(eas::parseMaterialRule("00 q*r*l*p* q*r*l*p3-", true));
    eas::PatternMatcher pm0(&instant);
    pm0.step({1, 2, 2, 8}, {1, 2, 2, 3}, 42);
    CHECK(pm0.matched());
    CHECK(pm0.firstMatchPly() == 42);
}

void testPatternBankCounts() {
    const auto& bank = eas::PatternBank::instance();
    CHECK(bank.sac_white[0].size() == 152);
    CHECK(bank.sac_white[1].size() == 123);
    CHECK(bank.sac_white[2].size() == 98);
    CHECK(bank.sac_white[3].size() == 91);
    CHECK(bank.sac_white[4].size() == 84);
    CHECK(bank.sac_white[5].size() == 14);

    CHECK(bank.sac_black[0].size() == 152);
    CHECK(bank.sac_black[1].size() == 123);
    CHECK(bank.sac_black[2].size() == 98);
    CHECK(bank.sac_black[3].size() == 91);
    CHECK(bank.sac_black[4].size() == 84);
    CHECK(bank.sac_black[5].size() == 14);

    CHECK(bank.no_endgame.size() == 16);
    CHECK(bank.no_endgame_draws.size() == 18);
    CHECK(bank.imbalance.size() == 24);
}

void testScoringArithmetic() {
    // computePercent
    {
        auto p0 = eas::computePercent(0, 5);
        CHECK(p0.x100 == 0 && p0.formatted == "00.00%");

        auto p1 = eas::computePercent(1000, 237);
        CHECK(p1.x100 == 2370 && p1.formatted == "23.70%");

        auto p2 = eas::computePercent(1000, 763);
        CHECK(p2.x100 == 7630 && p2.formatted == "76.30%");

        auto p3 = eas::computePercent(1000, 73);
        CHECK(p3.x100 == 730 && p3.formatted == "07.30%");

        auto p4 = eas::computePercent(20, 20);
        CHECK(p4.x100 == 10000 && p4.formatted == "100.0%");

        // Half-up rounding: 1/3 -> 33.33%, 2/3 -> 66.67%
        auto p5 = eas::computePercent(3, 1);
        CHECK(p5.x100 == 3333 && p5.formatted == "33.33%");
        auto p6 = eas::computePercent(3, 2);
        CHECK(p6.x100 == 6667 && p6.formatted == "66.67%");
    }

    // computeMoveAverage
    {
        CHECK(eas::computeMoveAverage(100, 0) == 0);
        // 80 plies / 1 game -> 40 moves
        CHECK(eas::computeMoveAverage(80, 1) == 40);
        // 81 plies / 2 games = 40.5 -> rounds up to 41 plies -> 20 moves
        CHECK(eas::computeMoveAverage(81, 2) == 20);
        // 83 plies / 2 games = 41.5 -> rounds up to 42 plies -> 21 moves
        CHECK(eas::computeMoveAverage(83, 2) == 21);
    }

    // Bad-draw formula from ReadMe.txt / eas_scoring_explanation.txt:
    // 23.7% bad draws -> 76.3% good -> gd=76 -> 76^3/3000=146 -> 146^2=21316
    CHECK(eas::computeBadDrawPoints(1000, 237) == 21316);
    // 0% bad draws -> 100^3/3000=333 -> 333^2=110889
    CHECK(eas::computeBadDrawPoints(50, 0) == 110889);
    // 100% bad draws -> 0
    CHECK(eas::computeBadDrawPoints(50, 50) == 0);

    // isTerminationError
    CHECK(eas::isTerminationError("Abandoned"));
    CHECK(eas::isTerminationError("Time forfeit"));
    CHECK(eas::isTerminationError("Rules infraction"));
    CHECK(eas::isTerminationError("Engine stalled"));
    CHECK(eas::isTerminationError("Connection lost"));
    CHECK(eas::isTerminationError("Illegal move"));
    CHECK(eas::isTerminationError("Loose connection"));
    CHECK(!eas::isTerminationError("Normal"));
    CHECK(!eas::isTerminationError("adjudication"));
    CHECK(!eas::isTerminationError(""));
}

void testEndToEndPgnAndReports() {
    // Construct a synthetic multi-game PGN testing:
    // 1. Fool's mate with "*" result fixed to "0-1"
    // 2. Termination error game excluded from wins
    // 3. White early 1-pawn sacrifice win (gambit held >= 9 plies)
    // 4. Queen sacrifice win (held >= 9 plies)
    // 5. Bad draw (before endgame, no disadvantage)
    // 6. Saved draw (before endgame, White was down a pawn -> NOT bad draw for White)
    const std::string pgn =
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Beta\"]\n"
        "[Result \"*\"]\n"
        "\n"
        "1. f3 e5 2. g4 Qh4# *\n"
        "\n"
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Gamma\"]\n"
        "[Result \"1-0\"]\n"
        "[Termination \"Abandoned\"]\n"
        "\n"
        "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 1-0\n"
        "\n"
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Beta\"]\n"
        "[Result \"1-0\"]\n"
        "\n"
        "1. e4 e5 2. d4 exd4 3. c3 dxc3 4. Bc4 cxb2 5. Bxb2 d6 6. Nf3 Nc6 "
        "7. O-O Nf6 8. Re1 Be7 9. Nc3 O-O 10. Nd5 Be6 1-0\n"
        "\n"
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Beta\"]\n"
        "[Result \"1-0\"]\n"
        "\n"
        "1. e4 e5 2. Qh5 Nc6 3. Qxf7+ Kxf7 4. Nf3 Ke8 5. Bb5 d6 6. O-O Nf6 "
        "7. Re1 Be7 8. d4 exd4 9. Nxd4 Bd7 10. Bxc6 bxc6 1-0\n"
        "\n"
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Beta\"]\n"
        "[Result \"1/2-1/2\"]\n"
        "\n"
        "1. e4 e5 2. Nf3 Nc6 3. Bc4 Bc5 4. O-O Nf6 5. d3 d6 1/2-1/2\n"
        "\n"
        "[Event \"Test\"]\n"
        "[White \"Alpha\"]\n"
        "[Black \"Beta\"]\n"
        "[Result \"1/2-1/2\"]\n"
        "\n"
        "1. e4 e5 2. d4 exd4 3. c3 dxc3 4. Bc4 cxb2 5. Bxb2 d6 6. Nf3 Nc6 "
        "7. O-O Nf6 8. Re1 Be7 9. Nc3 O-O 1/2-1/2\n"
        "\n";

    std::istringstream iss(pgn);
    int64_t warnings = 0;
    auto games = eas::analyzePgnStream(iss, true, &warnings);
    CHECK(warnings == 0);
    CHECK(games.size() == 6);

    // Game 0: Fool's mate fixed to BLACK_WIN
    CHECK(games[0].outcome == eas::GameOutcome::BLACK_WIN);
    CHECK(games[0].plies == 4);
    CHECK(games[0].fullMoves() == 2);

    // Game 1: Error game
    CHECK(games[1].is_error_game);

    // Game 2: White sacrifices 2 pawns in Danish Gambit (held >= 9 plies) -> 2_pawnsac_white matched
    CHECK(games[2].white_1sac_ply >= 0);
    CHECK(games[2].white_sac_level == 2);

    // Game 3: Legal queen sac win (held >= 9 plies)
    CHECK(games[3].white_sac_level == 9);
    CHECK(games[3].white_1sac_ply >= 0);

    // Game 4: Draw before endgame -> reached_endgame_draw == false
    CHECK(games[4].outcome == eas::GameOutcome::DRAW);
    CHECK(!games[4].reached_endgame_draw);
    // Game 5: Draw before endgame with White down 2 pawns (Danish Gambit)
    CHECK(games[5].outcome == eas::GameOutcome::DRAW);
    CHECK(!games[5].reached_endgame_draw);
    CHECK(games[5].white_1sac_ply >= 0);

    eas::AnalyzeOptions opts;
    opts.hard_moveaverage = 60;  // override -> shortwin=45, sh_level4=30, earlysac=30, earlysearch=38
    auto results = eas::computeEasResults(games, opts);
    CHECK(results.avg_length_all_wins == 60);
    CHECK(results.shortwin_movelimit == 45);
    CHECK(results.sh_level1 == 45);
    CHECK(results.sh_level2 == 40);
    CHECK(results.sh_level3 == 35);
    CHECK(results.sh_level4 == 30);
    CHECK(results.sh_level5 == 25);
    CHECK(results.earlysac_limit == 30);
    CHECK(results.earlysearchsac_limit == 38);
    CHECK(results.engines.size() == 3);

    // Verify Alpha: 2 wins (games[2] + games[3]), 2 draws (games[4] bad, games[5] saved!)
    const eas::EngineStats* alpha = nullptr;
    const eas::EngineStats* beta = nullptr;
    for (const auto& es : results.engines) {
        if (es.name == "Alpha") alpha = &es;
        if (es.name == "Beta") beta = &es;
    }
    CHECK(alpha != nullptr && beta != nullptr);
    CHECK(alpha->numb_wins == 2);
    CHECK(alpha->numb_draws == 2);
    CHECK(alpha->numb_bad_draws == 1);   // game 4 bad, game 5 saved by White's pawn sac
    CHECK(beta->numb_bad_draws == 2);    // game 4 bad, game 5 bad (Beta had +1 pawn adv!)
    CHECK(alpha->warning);               // < 50 wins and < 30 draws
    CHECK(alpha->sac_q_pct.x100 == 5000);  // 1 of 2 wins is Q sac
    CHECK(alpha->early_sacs_pct.x100 == 10000);  // both sacs happened early (<= 38 plies)

    // Gauntlet mode selects Alpha (played all 6 games)
    eas::AnalyzeOptions gopts;
    gopts.gauntlet = true;
    auto gres = eas::computeEasResults(games, gopts);
    CHECK(gres.engines.size() == 1);
    CHECK(gres.engines[0].name == "Alpha");

    // Write outputs to a temp directory and verify contents
    const std::string tmp_dir = "tests/tmp_eas_out";
    std::filesystem::create_directories(tmp_dir);
    const std::string report_path = tmp_dir + "/statistics_EAS_ratinglist.txt";
    const std::string iw_path = tmp_dir + "/interesting_wins.pgn";
    const std::string err_path = tmp_dir + "/errorgames.pgn";

    eas::writeStatisticsReport(report_path, "test.pgn", results);
    int64_t iw_count = eas::writeInterestingWinsPgn(iw_path, games, results);
    int64_t err_count = eas::writeErrorGamesPgn(err_path, games, results);

    CHECK(iw_count == 3);   // qgames[0] (Q sac), games[2] (1-sac), games[0] (very short)
    CHECK(err_count == 1);  // games[1]

    // Verify ordering in interesting_wins.pgn: Q sac before 2-sac before very short
    std::ifstream iw_in(iw_path);
    std::string iw_content((std::istreambuf_iterator<char>(iw_in)),
                           std::istreambuf_iterator<char>());
    iw_in.close();
    auto pos_q = iw_content.find("EAS-Tool: Queen Sacrifice found in this game");
    auto pos_2 = iw_content.find("EAS-Tool: 2 PawnUnits Sacrifice found in this game");
    auto pos_s = iw_content.find("EAS-Tool: Game was very short");
    CHECK(pos_q != std::string::npos);
    CHECK(pos_2 != std::string::npos);
    CHECK(pos_s != std::string::npos);
    CHECK(pos_q < pos_2 && pos_2 < pos_s);

    // Verify report contains all 3 rating lists and single-stats
    std::ifstream rep_in(report_path);
    std::string rep_content((std::istreambuf_iterator<char>(rep_in)),
                            std::istreambuf_iterator<char>());
    rep_in.close();
    CHECK(rep_content.find("EAS single-statistics") != std::string::npos);
    CHECK(rep_content.find("2nd Ratinglist") != std::string::npos);
    CHECK(rep_content.find("3rd Ratinglist") != std::string::npos);
    CHECK(rep_content.find("Alpha") != std::string::npos);
    CHECK(rep_content.find("WARNING: Not enough games") != std::string::npos);

    std::filesystem::remove_all(tmp_dir);
}

void testWrappedCommentsAndPgnEdgeCases() {
    // Tests CRLF endings, newline directly between move and '{ comment }' (the exact
    // SF_VLTC_all_games.pgn bug fixed in chess.hpp), multi-line comments, NAGs,
    // nested variations, glued move numbers (1.e4 1...e5), and 0-0 castling normalization.
    const std::string pgn =
        "[Event \"Wrapped Test\"]\r\n"
        "[White \"PlayerA\"]\r\n"
        "[Black \"PlayerB\"]\r\n"
        "[Result \"1/2-1/2\"]\r\n"
        "\r\n"
        "1.e4 { book } 1...e5\r\n"
        "{ multi-line\r\n"
        "comment }\r\n"
        "2. Nf3! $1 Nc6?\r\n"
        "{ comment with (parens) } 3. Bc4 (3. Bb5 a6 (3... Nf6)) "
        "3... Bc5\r\n"
        "4. 0-0 Nf6 5. d3 d6 1/2-1/2\r\n"
        "\r\n"
        "[Event \"Second\"]\r\n"
        "[White \"PlayerB\"]\r\n"
        "[Black \"PlayerA\"]\r\n"
        "[Result \"1-0\"]\r\n"
        "\r\n"
        "1. g4 e5 2. f3 Qh4# 0-1\r\n";

    std::istringstream iss(pgn);
    int64_t warnings = 0;
    auto games = eas::analyzePgnStream(iss, true, &warnings);
    CHECK(warnings == 0);
    CHECK(games.size() == 2);
    CHECK(games[0].outcome == eas::GameOutcome::DRAW);
    CHECK(games[0].plies == 10);
    CHECK(games[0].san_moves.size() == 10);
    CHECK(games[0].san_moves[0] == "e4");
    CHECK(games[0].san_moves[1] == "e5");
    CHECK(games[0].san_moves[2] == "Nf3");
    CHECK(games[0].san_moves[3] == "Nc6");
    CHECK(games[0].san_moves[6] == "O-O");

    // Second game: checkmate overrides header Result "1-0" to BLACK_WIN ("0-1")
    CHECK(games[1].outcome == eas::GameOutcome::BLACK_WIN);
    CHECK(games[1].plies == 4);
}

void testCsvReportOutput() {
    eas::EasResults res;
    res.avg_length_all_wins = 87;
    res.shortwin_movelimit = 72;
    res.earlysac_limit = 43;

    eas::EngineStats es;
    es.name = "Engine, \"Pro\"";
    es.total_eas = 239381;
    es.eas_sacs = 26790;
    es.eas_earlysacs = 117584;
    es.eas_short_wins = 76782;
    es.eas_bad_draws = 18225;
    es.numb_wins = 230;
    es.numb_draws = 500;
    es.numb_bad_draws = 127;
    es.avg_length_eng_wins = 85;
    es.all_sacs_pct = {957, "09.57%"};
    es.sac_q_pct = {0, "00.00%"};
    es.sac_5_pct = {43, "00.43%"};
    es.sac_4_pct = {0, "00.00%"};
    es.sac_3_pct = {43, "00.43%"};
    es.sac_2_pct = {130, "01.30%"};
    es.sac_1_pct = {739, "07.39%"};
    es.early_sacs_pct = {5909, "59.09%"};
    es.all_shorts_pct = {2478, "24.78%"};
    es.very_short_pct = {10000, "100.0%"};
    es.bad_draws_pct = {2534, "25.34%"};
    es.warning = false;
    res.engines.push_back(es);

    std::ostringstream oss;
    eas::writeCsvReport(oss, res);
    const std::string csv = oss.str();

    const std::string expected_header =
        "rank,engine,eas_score,eas_sacs,eas_earlysacs,eas_short_wins,eas_bad_draws,"
        "wins,draws,bad_draws,avg_win_moves,avg_all_win_moves,shortwin_limit,earlysac_limit,"
        "sacs_pct,sac_q_pct,sac_5_pct,sac_4_pct,sac_3_pct,sac_2_pct,sac_1_pct,"
        "early_sacs_pct,all_shorts_pct,very_short_pct,bad_draws_pct,warning\n";
    const std::string expected_row =
        "1,\"Engine, \"\"Pro\"\"\",239381,26790,117584,76782,18225,"
        "230,500,127,85,87,72,43,"
        "9.57,0.00,0.43,0.00,0.43,1.30,7.39,59.09,24.78,100.00,25.34,0\n";
    CHECK(csv == expected_header + expected_row);
}

}  // namespace

int main() {
    testRelOpsAndParsing();
    testPatternMatcherDepthAndColors();
    testPatternBankCounts();
    testScoringArithmetic();
    testEndToEndPgnAndReports();
    testWrappedCommentsAndPgnEdgeCases();
    testCsvReportOutput();
    std::cout << "All " << g_passed << " checks passed!\n";
    return 0;
}
