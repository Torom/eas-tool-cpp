# eas-tool-cpp

A cross-platform **C++17** re-implementation of Stefan Pohl's **Engine Aggressiveness Statistics (EAS) Tool V6.0**.  
Unlike Elo ratings, the EAS score measures how aggressively chess engines (or human players) play based on sacrifices, short wins, early sacrifices, and avoided "bad draws".

This standalone port replaces the original Windows batch scripts and external helper binaries (`pgn-extract`, `nameList`, `summary`, `tagCreate`) with a single fast binary powered by [chess-library](https://github.com/Disservin/chess-library) and embedded material pattern tables.

> **AI Note:** This C++ port was created with **Gemini**.

## Credits & Permission

- **Original concept, scoring rules, and material patterns:** **Stefan Pohl** ([www.sp-cc.de](https://www.sp-cc.de/)).  
  Published with Stefan Pohl's permission.
- **Original Windows tool (V6.0):** [engines_aggressiveness_statistics_tool_v6.0.7z](https://www.sp-cc.de/files/engines_aggressiveness_statistics_tool_v6.0.7z)
- **Chess & PGN library:** [Disservin/chess-library](https://github.com/Disservin/chess-library) (`include/chess.hpp`, MIT License).

## Project Structure

```text
.
├── include/
│   ├── chess.hpp               # Disservin's chess-library (single-header)
│   ├── eas_analyzer.hpp        # PGN analysis and EAS V6.0 scoring logic
│   ├── eas_report.hpp          # Rating list and categorized PGN writers
│   ├── material_patterns.hpp   # pgn-extract-compatible material matcher
│   └── pattern_data.hpp        # Embedded EAS V6.0 material pattern rules
├── src/
│   ├── main.cpp                # CLI entry point
│   ├── eas_analyzer.cpp
│   ├── eas_report.cpp
│   └── material_patterns.cpp
├── tests/
│   └── test_eas.cpp            # Unit and integration tests
├── Makefile
├── LICENSE
├── .gitignore
└── README.md
```

## Build & Test

Requires a C++17 compiler (e.g. `g++` or `clang++`) and `make`.

```bash
make        # builds ./eas_tool
make test   # builds and runs ./test_eas
make clean  # removes compiled binaries and object files
```

## Usage

```bash
./eas_tool [options] <input.pgn|->
```

Use `-` to read PGN data from `stdin`.

### Options

| Option | Description |
| --- | --- |
| `--gauntlet` | Evaluate only the engine/player with the most games (like the Gauntlet version of EAS V6.0). |
| `--engine <name>` | Evaluate only the specified engine/player. |
| `--avg-win-length <N>` | Override the calculated average length of all won games (in moves). |
| `--output-dir <dir>` | Directory for output files (default: current directory). |
| `--no-pgn-output` | Skip writing `interesting_wins.pgn` and `errorgames.pgn`. |
| `--csv` | Output results as CSV to `stdout` and skip file outputs. |
| `-h`, `--help` | Show usage help. |

### Examples

```bash
# Evaluate all engines/players in a PGN database
./eas_tool games.pgn

# Gauntlet mode with hardcoded average win length and custom output directory
./eas_tool --gauntlet --avg-win-length 85 --output-dir out games.pgn

# Fast rating-list-only run for a single engine
./eas_tool --engine "Stockfish" --no-pgn-output games.pgn

# Read from stdin and print CSV to stdout
gzip -dc games.pgn.gz | ./eas_tool --csv -
```

## Output Files

1. **`statistics_EAS_ratinglist.txt`**  
   Contains:
   - The main EAS V6.0 ranking table (with reliability warning if an engine has fewer than 50 wins or 30 draws).
   - Top 5 single-statistics (categories A–F).
   - A detailed 2nd rating list with percentage breakdowns.
   - A 3rd rating list showing EAS points per category.
2. **`interesting_wins.pgn`**  
   Deduplicated non-error wins categorized (1: Queen sac, 2: 5+ pawn units sac, 3: 4 pawn units sac, 4: 3 pawn units sac, 5: 2 pawn units sac, 6: 1 pawn unit sac, 7: very short win, 8: ended before endgame material, 9: material imbalance), sorted by length within each category and tagged with `[Annotator "EAS-Tool: ..."]`.
3. **`errorgames.pgn`**  
   Won games with non-regular `Termination` tags (e.g. `Abandoned`, `Time forfeit`, `Rules infraction`) excluded from scoring.

## EAS V6.0 Scoring Summary

All components are based on percentages (so weaker engines can still achieve high aggressiveness ratings):

1. **Sacrifices** (share of won games, `percent * 100` weighted):
   - 1 pawn unit: `×10`, 2: `×50`, 3: `×100`, 4: `×150`, 5+: `×200`, Queen sac: `×250`.
2. **Very short wins** (share of won games relative to `shortwin_movelimit = clamp(avg_win_length - 15, 30, 95)`):
   - Thresholds at `-20`, `-15`, `-10`, `-5`, `0` moves relative to the limit, weighted `×100`, `×68`, `×42`, `×27`, `×18`.
3. **Early sacrifice & average-length bonus**:
   - `((early_sac_percent_x100) / 18)^2`, where early sacrifices occur at or before `max(10, avg_win_length / 2) + 8` plies.
   - Plus `5000` points for each full move the engine's average win length is shorter than the database average.
4. **Bad draws** (draws before endgame material or after holding a material advantage, unless saved from a material disadvantage):
   - Let `gd` be the truncated integer percentage of *good* draws. Points: `((gd^3) / 3000)^2`.

## License

This C++ port (`Torom/eas-tool-cpp`) is licensed under the [MIT License](LICENSE) — Copyright (c) 2026 Torsten Hellwig.

- [`include/chess.hpp`](include/chess.hpp) ([Disservin/chess-library](https://github.com/Disservin/chess-library)) is licensed under the MIT License (Copyright (c) 2023 disservin).
- The original EAS Tool V6.0 concept, scoring rules, and material patterns are by Stefan Pohl ([www.sp-cc.de](https://www.sp-cc.de/)) and are included/published with his permission.
