#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "eas_analyzer.hpp"
#include "eas_report.hpp"

namespace {

void printUsage(const char* prog) {
    std::cout << "Engine Aggressiveness Statistics (EAS) Tool V6.0 (C++ Port)\n"
              << "Based on Stefan Pohl's EAS Tool V6.0 (www.sp-cc.de)\n\n"
              << "Usage: " << prog << " [options] <input.pgn|->\n\n"
              << "Use '-' as input file to read PGN data from stdin.\n\n"
              << "Options:\n"
              << "  --gauntlet             Evaluate only the engine/player with the most games\n"
              << "  --engine <name>        Evaluate only the specified engine/player\n"
              << "  --avg-win-length <N>   Override average length of all won games (moves)\n"
              << "  --output-dir <dir>     Directory for output files (default: current dir)\n"
              << "  --no-pgn-output        Skip writing interesting_wins.pgn and errorgames.pgn\n"
              << "  --csv                  Write CSV summary to stdout and skip all file outputs\n"
              << "  -h, --help             Show this help message\n";
}

std::string formatElapsed(double seconds) {
    const int64_t total_sec = static_cast<int64_t>(seconds);
    const int64_t h = total_sec / 3600;
    const int64_t m = (total_sec % 3600) / 60;
    const int64_t s = total_sec % 60;
    std::ostringstream oss;
    oss << std::setw(2) << std::setfill('0') << h << ':'
        << std::setw(2) << std::setfill('0') << m << ':'
        << std::setw(2) << std::setfill('0') << s;
    return oss.str();
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        std::string input_path;
        std::string output_dir = ".";
        eas::AnalyzeOptions options;
        bool write_pgn_outputs = true;
        bool csv_output = false;

        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "-h" || arg == "--help") {
                printUsage(argv[0]);
                return 0;
            } else if (arg == "--gauntlet") {
                options.gauntlet = true;
            } else if (arg == "--no-pgn-output") {
                write_pgn_outputs = false;
                options.store_pgn = false;
            } else if (arg == "--csv") {
                csv_output = true;
                write_pgn_outputs = false;
                options.store_pgn = false;
            } else if (arg == "--engine") {
                if (i + 1 >= argc) {
                    throw std::invalid_argument("--engine requires a player/engine name");
                }
                options.target_engine = argv[++i];
            } else if (arg == "--avg-win-length") {
                if (i + 1 >= argc) {
                    throw std::invalid_argument("--avg-win-length requires an integer value");
                }
                const int val = std::stoi(argv[++i]);
                if (val <= 0) {
                    throw std::invalid_argument("--avg-win-length must be > 0");
                }
                options.hard_moveaverage = val;
            } else if (arg == "--output-dir") {
                if (i + 1 >= argc) {
                    throw std::invalid_argument("--output-dir requires a directory path");
                }
                output_dir = argv[++i];
            } else if (arg == "-") {
                if (input_path.empty()) {
                    input_path = arg;
                } else {
                    throw std::invalid_argument("Unexpected extra positional argument: " + arg);
                }
            } else if (!arg.empty() && arg[0] == '-') {
                throw std::invalid_argument("Unknown option: " + arg);
            } else if (input_path.empty()) {
                input_path = arg;
            } else {
                throw std::invalid_argument("Unexpected extra positional argument: " + arg);
            }
        }

        if (input_path.empty()) {
            printUsage(argv[0]);
            return 1;
        }

        if (options.gauntlet && !options.target_engine.empty()) {
            throw std::invalid_argument("--gauntlet and --engine cannot be used together");
        }

        const bool use_stdin = (input_path == "-");
        std::ifstream pgn_file;
        if (!use_stdin) {
            pgn_file.open(input_path);
            if (!pgn_file) {
                throw std::runtime_error("Failed to open input PGN file: " + input_path);
            }
        }
        std::istream& input_stream = use_stdin ? std::cin : pgn_file;

        namespace fs = std::filesystem;
        const fs::path out_dir_path(output_dir);
        if (!csv_output && !output_dir.empty() && output_dir != ".") {
            fs::create_directories(out_dir_path);
        }

        const auto t_start = std::chrono::steady_clock::now();

        if (!csv_output) {
            std::cout << "***************************************************************\n"
                      << "***        Engine Aggressiveness Statistics Tool V6.0       ***\n"
                      << "***        C++ Port (using Disservin's chess-library)       ***\n"
                      << "***************************************************************\n"
                      << "*** Parsing and analyzing: " << (use_stdin ? "stdin" : input_path) << '\n';
        }

        int64_t parse_warnings = 0;
        const auto games = eas::analyzePgnStream(input_stream, options.store_pgn, &parse_warnings);

        if (!csv_output) {
            std::cout << "*** Games parsed: " << games.size();
            if (parse_warnings > 0) {
                std::cout << " (move/FEN warnings: " << parse_warnings << ")";
            }
            std::cout << '\n';
        }

        eas::EasResults results = eas::computeEasResults(games, options);
        results.parse_warnings = parse_warnings;

        if (csv_output) {
            eas::writeCsvReport(std::cout, results);
            return 0;
        }

        std::cout << "*** Engines evaluated: " << results.engines.size() << '\n'
                  << "*** Average win length: " << results.avg_length_all_wins << " moves\n"
                  << "*** Short-win limit: " << results.shortwin_movelimit << " moves\n"
                  << "*** Early-sac limit: " << results.earlysac_limit << " moves\n";

        const std::string display_name =
            use_stdin ? std::string("stdin") : fs::path(input_path).filename().string();
        const std::string report_path = (out_dir_path / "statistics_EAS_ratinglist.txt").string();
        eas::writeStatisticsReport(report_path, display_name, results);
        std::cout << "*** Rating list written to: " << report_path << '\n';

        if (write_pgn_outputs) {
            const std::string interesting_path = (out_dir_path / "interesting_wins.pgn").string();
            const std::string error_path = (out_dir_path / "errorgames.pgn").string();
            const int64_t numb_interesting =
                eas::writeInterestingWinsPgn(interesting_path, games, results);
            const int64_t numb_errors = eas::writeErrorGamesPgn(error_path, games, results);
            std::cout << "*** " << numb_interesting << " interesting wins stored in "
                      << interesting_path << '\n'
                      << "*** " << numb_errors << " error games stored in " << error_path << '\n';
        }

        const auto t_end = std::chrono::steady_clock::now();
        const double elapsed =
            std::chrono::duration_cast<std::chrono::duration<double>>(t_end - t_start).count();
        std::cout << "*** Elapsed time: " << formatElapsed(elapsed) << " (" << std::fixed
                  << std::setprecision(3) << elapsed << "s)\n"
                  << "*** Finished\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << '\n';
        return 1;
    }
}
