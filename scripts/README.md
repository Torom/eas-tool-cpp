# Scripts

Helper scripts for running batch analyses with `eas_tool`.

## `fishtest_eas_timeline.py`

Streams historical Stockfish Fishtest LTC PGN archives from Hugging Face ([`official-stockfish/fishtest_pgns`](https://huggingface.co/datasets/official-stockfish/fishtest_pgns)) directly through `eas_tool --csv -` without extracting PGNs to disk.

For each time period (quarter or month), it selects a finished single-thread LTC run (`60+0.6` or `40+0.4`) against Stockfish `master`, computes the EAS V6.0 stats for the `Base` engine using a fixed `--avg-win-length`, appends results incrementally to a CSV file (resumable), and renders a two-panel SVG timeline chart marking opening book changes, adjudication changes, the NNUE milestone, and the `2019 Q1–Q3` archive gap.

### Requirements

- Compiled `eas_tool` binary in the repository root (`make`)
- **Python 3** (standard library only — no `pip` packages needed)
- `curl` and `gzip` available on `PATH`
- Internet access to Hugging Face
- *(Optional)* `HF_TOKEN` environment variable for higher Hugging Face API rate limits

### Usage

```bash
# Quarterly timeline (default: 2018-Q2 to latest, fixed avg_win_length = 75)
python3 scripts/fishtest_eas_timeline.py

# Monthly timeline
python3 scripts/fishtest_eas_timeline.py --granularity month

# Re-render the SVG directly from an existing CSV without downloading anything
python3 scripts/fishtest_eas_timeline.py --render-only
```

### Options

| Option | Default | Description |
| --- | --- | --- |
| `--granularity` | `quarter` | Aggregation period (`quarter` or `month`). |
| `--avg-win-length` | `75` | Fixed `--avg-win-length` passed to `eas_tool` for consistent scaling across periods. |
| `--min-games` | `10000` | Minimum total games in test metadata. |
| `--max-games` | `120000` | Maximum total games in test metadata. |
| `--min-wins` | `200` | Minimum wins for the `Base` engine (skips truncated/lopsided PGNs). |
| `--out-csv` | `fishtest_eas_timeline.csv` | Output CSV file path (resumes if it already exists). |
| `--out-svg` | `fishtest_eas_timeline.svg` | Output SVG chart path. |
| `--eas-bin` | `./eas_tool` | Path to the compiled `eas_tool` binary. |
| `--render-only` | off | Skip Hugging Face queries and regenerate the SVG from `--out-csv`. |

### Outputs

- `fishtest_eas_timeline.csv` — One row per period with test metadata (`book`, `tc`, `total_games`), EAS total and component scores, win/draw counts, average win lengths, and raw percentages.
- `fishtest_eas_timeline.svg` — Two-panel chart (EAS score & component percentages) with hover tooltips and annotated external influences.
