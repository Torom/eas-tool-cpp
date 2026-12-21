#include "eas_report.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <unordered_set>

namespace eas {

namespace {

constexpr std::string_view WARNING_SUFFIX =
    "   XXXXX WARNING: Not enough games, EAS-score not reliable [50+ wins and 30+ draws needed] XXXXX";

constexpr std::array<std::string_view, 9> CATEGORY_ANNOTATORS = {
    "EAS-Tool: Queen Sacrifice found in this game",
    "EAS-Tool: 5+ PawnUnits Sacrifice found in this game",
    "EAS-Tool: 4 PawnUnits Sacrifice found in this game",
    "EAS-Tool: 3 PawnUnits Sacrifice found in this game",
    "EAS-Tool: 2 PawnUnits Sacrifice found in this game",
    "EAS-Tool: 1 PawnUnit Sacrifice found in this game",
    "EAS-Tool: Game was very short",
    "EAS-Tool: Game ended before endgame (material)",
    "EAS-Tool: Material imbalance found in this game",
};

std::string padRight(int64_t val, int width) {
    std::string s = std::to_string(val);
    if (static_cast<int>(s.size()) < width) {
        s.insert(0, static_cast<std::size_t>(width) - s.size(), ' ');
    }
    return s;
}

std::string padZero(int val, int width) {
    std::string s = std::to_string(val);
    if (static_cast<int>(s.size()) < width) {
        s.insert(0, static_cast<std::size_t>(width) - s.size(), '0');
    }
    return s;
}

struct StatEntry {
    int sort_key = 0;
    std::string value_str;
    std::string name;
};

void writeSingleStatBlock(std::ostream& out,
                          const std::string& label,
                          const std::vector<StatEntry>& entries,
                          std::size_t top_n) {
    const std::size_t limit = std::min(top_n, entries.size());
    const std::string indent(label.size(), ' ');
    if (limit == 0) {
        out << label << '\n';
        return;
    }
    for (std::size_t i = 0; i < limit; ++i) {
        out << (i == 0 ? label : indent)
            << "[" << (i + 1) << "]:"
            << entries[i].value_str << " " << entries[i].name << '\n';
    }
}

void writePgnGame(std::ostream& out,
                  const GameRecord& g,
                  std::string_view annotator_override = {}) {
    bool wrote_annotator = false;
    bool wrote_plycount = false;
    const std::string ply_str = std::to_string(g.plies);

    for (const auto& [k, v] : g.headers) {
        if (k == "Annotator" && !annotator_override.empty()) {
            out << "[Annotator \"" << annotator_override << "\"]\n";
            wrote_annotator = true;
        } else if (k == "PlyCount") {
            out << "[PlyCount \"" << ply_str << "\"]\n";
            wrote_plycount = true;
        } else {
            out << '[' << k << " \"" << v << "\"]\n";
        }
    }

    if (!annotator_override.empty() && !wrote_annotator) {
        out << "[Annotator \"" << annotator_override << "\"]\n";
    }
    if (!wrote_plycount) {
        out << "[PlyCount \"" << ply_str << "\"]\n";
    }

    out << '\n';

    const std::string result = outcomeToString(g.outcome);
    std::size_t col = 0;
    auto emitToken = [&](const std::string& tok) {
        if (col == 0) {
            out << tok;
            col = tok.size();
        } else if (col + 1 + tok.size() > 80) {
            out << '\n' << tok;
            col = tok.size();
        } else {
            out << ' ' << tok;
            col += 1 + tok.size();
        }
    };

    for (std::size_t i = 0; i < g.san_moves.size(); ++i) {
        if ((i % 2) == 0) {
            emitToken(std::to_string(i / 2 + 1) + ".");
        }
        emitToken(g.san_moves[i]);
    }
    emitToken(result);
    out << "\n\n";
}

std::string formatPctDecimal(int x100) {
    return std::to_string(x100 / 100) + '.' + padZero(x100 % 100, 2);
}

std::string escapeCsvField(const std::string& field) {
    if (field.find_first_of(",\"\n\r") == std::string::npos) {
        return field;
    }
    std::string escaped;
    escaped.reserve(field.size() + 2);
    escaped.push_back('"');
    for (char ch : field) {
        if (ch == '"') {
            escaped.push_back('"');
        }
        escaped.push_back(ch);
    }
    escaped.push_back('"');
    return escaped;
}

std::unordered_set<std::string> buildEvaluatedSet(const EasResults& results) {
    std::unordered_set<std::string> evaluated;
    evaluated.reserve(results.engines.size());
    for (const auto& es : results.engines) {
        evaluated.insert(es.name);
    }
    return evaluated;
}

}  // namespace

void writeStatisticsReport(const std::string& path,
                           const std::string& input_filename,
                           const EasResults& results) {
    std::ofstream out(path);
    if (!out) {
        throw std::runtime_error("Failed to open report output file: " + path);
    }

    out << "*****************************************************************************\n";
    out << "*** Engine Aggressiveness Tool V6.0 Score points Ratinglist\n";
    out << "*****************************************************************************\n";
    out << "*** Meanwhile, the scoring-system of the EAS-Tool got really complex, so\n";
    out << "*** please check out the ReadMe-file, where you find the explanation...\n";
    out << "*****************************************************************************\n";
    out << "*** Evaluated file: " << input_filename << '\n';
    out << "*****************************************************************************\n";
    out << "                         early           bad  avg.win\n";
    out << "Rank  EAS-Score  sacs    sacs   shorts  draws  moves  Engine/player\n";
    out << "---------------------------------------------------------------------------\n";

    for (std::size_t i = 0; i < results.engines.size(); ++i) {
        const auto& es = results.engines[i];
        out << padRight(static_cast<int64_t>(i + 1), 4)
            << "   " << padRight(es.total_eas, 7)
            << "  " << es.all_sacs_pct.formatted
            << "  " << es.early_sacs_pct.formatted
            << "  " << es.all_shorts_pct.formatted
            << "  " << es.bad_draws_pct.formatted
            << "  " << padRight(es.avg_length_eng_wins, 3)
            << "   " << es.name;
        if (es.warning) {
            out << WARNING_SUFFIX;
        }
        out << '\n';
    }

    out << "-------------------------------------------------------------------\n";
    out << "*** Average length of all won games:            " << results.avg_length_all_wins
        << " moves\n";
    out << "*** Movelimit for early sac bonus  :             " << results.earlysac_limit
        << " moves\n";

    // EAS single-statistics (6 categories, Top 5 each).
    std::vector<StatEntry> statA, statB, statC, statD, statE, statF;
    const std::size_t n = results.engines.size();
    statA.reserve(n);
    statB.reserve(n);
    statC.reserve(n);
    statD.reserve(n);
    statE.reserve(n);
    statF.reserve(n);

    for (const auto& es : results.engines) {
        statA.push_back({es.early_sacs_pct.x100, es.early_sacs_pct.formatted, es.name});
        statB.push_back({es.all_sacs_pct.x100, es.all_sacs_pct.formatted, es.name});
        statC.push_back({es.very_short_pct.x100, es.very_short_pct.formatted, es.name});
        statD.push_back({es.all_shorts_pct.x100, es.all_shorts_pct.formatted, es.name});
        statE.push_back({es.avg_length_eng_wins, padZero(es.avg_length_eng_wins, 3), es.name});
        statF.push_back({es.bad_draws_pct.x100, es.bad_draws_pct.formatted, es.name});
    }

    auto sortDesc = [](std::vector<StatEntry>& v) {
        std::sort(v.begin(), v.end(), [](const StatEntry& a, const StatEntry& b) {
            if (a.sort_key != b.sort_key) return a.sort_key > b.sort_key;
            return a.name < b.name;
        });
    };
    auto sortAsc = [](std::vector<StatEntry>& v) {
        std::sort(v.begin(), v.end(), [](const StatEntry& a, const StatEntry& b) {
            if (a.sort_key != b.sort_key) return a.sort_key < b.sort_key;
            return a.name < b.name;
        });
    };

    sortDesc(statA);
    sortDesc(statB);
    sortDesc(statC);
    sortDesc(statD);
    sortAsc(statE);
    sortAsc(statF);

    out << "*********************************************************************************************\n";
    out << "*********************************************************************************************\n";
    out << "*********************************************************************************************\n";
    out << "*** EAS single-statistics (6 categories, each with Top5 engines):\n";
    out << "*********************************************************************************************\n";

    writeSingleStatBlock(out, "A: Early sacrifices (percents of all sacs)           : ", statA, 5);
    writeSingleStatBlock(out, "B: Most sacrifices overall                           : ", statB, 5);
    std::string labelC = "C: Very short wins (" + std::to_string(results.sh_level4) +
                         " moves or less)                : ";
    writeSingleStatBlock(out, labelC, statC, 5);
    writeSingleStatBlock(out, "D: Most short wins overall                           : ", statD, 5);
    writeSingleStatBlock(out, "E: Average length of all won games                   : ", statE, 5);
    writeSingleStatBlock(out, "F: Smallest number of bad draws                      : ", statF, 5);

    out << "*********************************************************************************************\n";
    out << "*********************************************************************************************\n";

    // 2nd Ratinglist with detailed percentages.
    out << "*****************************************************************************\n";
    out << "*****************************************************************************\n";
    out << "*****************************************************************************\n";
    out << "*** 2nd Ratinglist with more stats in percent-values ************************\n";
    out << "*****************************************************************************\n";
    out << "*** Average length of all won games                  :" << results.avg_length_all_wins
        << " moves\n";
    out << "*** Calculated limit for short wins giving EAS-points: " << results.shortwin_movelimit
        << " moves\n";
    out << "*** Movelimit for early sac bonus                    : " << results.earlysac_limit
        << " moves\n";
    out << "*****************************************************************************\n";
    out << "                       avg.win                                                               early                                                            bad\n";
    out << "Rank  EAS-Score   wins  moves   sacs    sacsQ    sacs5+   sacs4    sacs3    sacs2    sacs1   sacs   all shorts short"
        << results.sh_level5 << "  short" << results.sh_level4 << "  short" << results.sh_level3
        << "  short" << results.sh_level2 << "  short" << results.sh_level1
        << "   draws    Engine/player\n";
    out << "-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------\n";

    for (std::size_t i = 0; i < results.engines.size(); ++i) {
        const auto& es = results.engines[i];
        out << padRight(static_cast<int64_t>(i + 1), 4)
            << "   " << padRight(es.total_eas, 7)
            << "   " << padRight(es.numb_wins, 6)
            << "  " << padRight(es.avg_length_eng_wins, 3)
            << "   " << es.all_sacs_pct.formatted
            << " =[" << es.sac_q_pct.formatted
            << " + " << es.sac_5_pct.formatted
            << " + " << es.sac_4_pct.formatted
            << " + " << es.sac_3_pct.formatted
            << " + " << es.sac_2_pct.formatted
            << " + " << es.sac_1_pct.formatted << "] "
            << es.early_sacs_pct.formatted
            << "   " << es.all_shorts_pct.formatted
            << " = [" << es.short_l5_pct.formatted
            << " + " << es.short_l4_pct.formatted
            << " + " << es.short_l3_pct.formatted
            << " + " << es.short_l2_pct.formatted
            << " + " << es.short_l1_pct.formatted << "]  "
            << es.bad_draws_pct.formatted
            << "   " << es.name << '\n';
    }

    // 3rd Ratinglist showing EAS points instead of percentages.
    out << "*****************************************************************************\n";
    out << "*****************************************************************************\n";
    out << "*****************************************************************************\n";
    out << "*** 3rd Ratinglist, showing EAS-points instead of percents ******************\n";
    out << "*****************************************************************************\n";
    out << "*** (Mention, 5000 EAS-points are added to early sac bonus, for each move,***\n";
    out << "*** the average length of won games of the engine is shorter than the     ***\n";
    out << "*** average length of all wins in the source.pgn.)                        ***\n";
    out << "*****************************************************************************\n";
    out << "*****************************************************************************\n";
    out << "                             early              bad\n";
    out << "Rank  EAS-Score      sacs     sacs   shorts    draws    Engine/player\n";
    out << "-------------------------------------------------------------------------------------\n";

    for (std::size_t i = 0; i < results.engines.size(); ++i) {
        const auto& es = results.engines[i];
        out << padRight(static_cast<int64_t>(i + 1), 4)
            << "   " << padRight(es.total_eas, 7)
            << "    " << padRight(es.eas_sacs, 7)
            << "  " << padRight(es.eas_earlysacs, 7)
            << "  " << padRight(es.eas_short_wins, 7)
            << "  " << padRight(es.eas_bad_draws, 7)
            << "    " << es.name << '\n';
    }

    out << "********************************************************************************************\n";
    out << "********************************************************************************************\n";
    out << "****************************************************\n";
    out << "*** EAS-Tool (C) 2025 Stefan Pohl (www.sp-cc.de) ***\n";
    out << "****************************************************\n";
}

void writeCsvReport(std::ostream& out, const EasResults& results) {
    out << "rank,engine,eas_score,eas_sacs,eas_earlysacs,eas_short_wins,eas_bad_draws,"
           "wins,draws,bad_draws,avg_win_moves,avg_all_win_moves,shortwin_limit,earlysac_limit,"
           "sacs_pct,sac_q_pct,sac_5_pct,sac_4_pct,sac_3_pct,sac_2_pct,sac_1_pct,"
           "early_sacs_pct,all_shorts_pct,very_short_pct,bad_draws_pct,warning\n";

    for (std::size_t i = 0; i < results.engines.size(); ++i) {
        const auto& es = results.engines[i];
        out << (i + 1) << ','
            << escapeCsvField(es.name) << ','
            << es.total_eas << ','
            << es.eas_sacs << ','
            << es.eas_earlysacs << ','
            << es.eas_short_wins << ','
            << es.eas_bad_draws << ','
            << es.numb_wins << ','
            << es.numb_draws << ','
            << es.numb_bad_draws << ','
            << es.avg_length_eng_wins << ','
            << results.avg_length_all_wins << ','
            << results.shortwin_movelimit << ','
            << results.earlysac_limit << ','
            << formatPctDecimal(es.all_sacs_pct.x100) << ','
            << formatPctDecimal(es.sac_q_pct.x100) << ','
            << formatPctDecimal(es.sac_5_pct.x100) << ','
            << formatPctDecimal(es.sac_4_pct.x100) << ','
            << formatPctDecimal(es.sac_3_pct.x100) << ','
            << formatPctDecimal(es.sac_2_pct.x100) << ','
            << formatPctDecimal(es.sac_1_pct.x100) << ','
            << formatPctDecimal(es.early_sacs_pct.x100) << ','
            << formatPctDecimal(es.all_shorts_pct.x100) << ','
            << formatPctDecimal(es.very_short_pct.x100) << ','
            << formatPctDecimal(es.bad_draws_pct.x100) << ','
            << (es.warning ? 1 : 0) << '\n';
    }
}

int64_t writeInterestingWinsPgn(const std::string& path,
                                const std::vector<GameRecord>& games,
                                const EasResults& results) {
    std::ofstream out(path);
    if (!out) {
        throw std::runtime_error("Failed to open interesting wins PGN output: " + path);
    }

    const auto evaluated = buildEvaluatedSet(results);
    std::array<std::vector<const GameRecord*>, 9> categories;

    for (const auto& g : games) {
        if (g.is_error_game) {
            continue;
        }
        const bool white_win = (g.outcome == GameOutcome::WHITE_WIN);
        const bool black_win = (g.outcome == GameOutcome::BLACK_WIN);
        if (!white_win && !black_win) {
            continue;
        }

        const std::string& winner = white_win ? g.white : g.black;
        if (evaluated.find(winner) == evaluated.end()) {
            continue;
        }

        const int sac_level = white_win ? g.white_sac_level : g.black_sac_level;
        int cat = -1;
        if (sac_level == 9) {
            cat = 0;
        } else if (sac_level == 5) {
            cat = 1;
        } else if (sac_level == 4) {
            cat = 2;
        } else if (sac_level == 3) {
            cat = 3;
        } else if (sac_level == 2) {
            cat = 4;
        } else if (sac_level == 1) {
            cat = 5;
        } else if (g.fullMoves() <= results.sh_level4) {
            cat = 6;
        } else if (!g.reached_endgame_win) {
            cat = 7;
        } else if (g.has_imbalance) {
            cat = 8;
        }

        if (cat >= 0) {
            categories[static_cast<std::size_t>(cat)].push_back(&g);
        }
    }

    int64_t total_written = 0;
    for (std::size_t c = 0; c < categories.size(); ++c) {
        auto& list = categories[c];
        std::stable_sort(list.begin(), list.end(), [](const GameRecord* a, const GameRecord* b) {
            return a->fullMoves() < b->fullMoves();
        });
        for (const GameRecord* g : list) {
            writePgnGame(out, *g, CATEGORY_ANNOTATORS[c]);
            ++total_written;
        }
    }

    return total_written;
}

int64_t writeErrorGamesPgn(const std::string& path,
                           const std::vector<GameRecord>& games,
                           const EasResults& results) {
    std::ofstream out(path);
    if (!out) {
        throw std::runtime_error("Failed to open error games PGN output: " + path);
    }

    const auto evaluated = buildEvaluatedSet(results);
    int64_t total_written = 0;

    for (const auto& g : games) {
        if (!g.is_error_game) {
            continue;
        }
        const bool white_win = (g.outcome == GameOutcome::WHITE_WIN);
        const bool black_win = (g.outcome == GameOutcome::BLACK_WIN);
        if (!white_win && !black_win) {
            continue;
        }

        const std::string& winner = white_win ? g.white : g.black;
        if (evaluated.find(winner) == evaluated.end()) {
            continue;
        }

        writePgnGame(out, g);
        ++total_written;
    }

    return total_written;
}

}  // namespace eas
