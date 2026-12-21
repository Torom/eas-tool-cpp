#!/usr/bin/env python3
"""Stream historical Stockfish Fishtest LTC PGNs from Hugging Face and compute
a quarterly or monthly EAS V6.0 aggressiveness timeline with zero disk extraction.
"""

import argparse
import collections
import csv
import io
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request
from xml.sax.saxutils import escape as xml_escape

REPO_ID = "official-stockfish/fishtest_pgns"
API_TREE_BASE = f"https://huggingface.co/api/datasets/{REPO_ID}/tree/main"
RESOLVE_BASE = f"https://huggingface.co/datasets/{REPO_ID}/resolve/main"
DATE_DIR_RE = re.compile(r"^(\d{2})-(\d{2})-(\d{2})$")
NEXT_LINK_RE = re.compile(r'<([^>]+)>;\s*rel="next"')

CSV_COLUMNS = [
    "period",
    "date",
    "test_id",
    "tc",
    "threads",
    "book",
    "total_games",
    "engine",
    "eas_score",
    "eas_sacs",
    "eas_earlysacs",
    "eas_short_wins",
    "eas_bad_draws",
    "wins",
    "draws",
    "bad_draws",
    "avg_win_moves",
    "avg_all_win_moves",
    "sacs_pct",
    "sac_q_pct",
    "sac_5_pct",
    "sac_4_pct",
    "sac_3_pct",
    "sac_2_pct",
    "sac_1_pct",
    "early_sacs_pct",
    "all_shorts_pct",
    "very_short_pct",
    "bad_draws_pct",
    "warning",
]


def _request_headers() -> dict:
    headers = {"User-Agent": "eas-tool-cpp-timeline/1.0"}
    token = os.environ.get("HF_TOKEN")
    if token:
        headers["Authorization"] = f"Bearer {token}"
    return headers


def fetch_json_url(url: str, timeout: int = 30):
    req = urllib.request.Request(url, headers=_request_headers())
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        link = resp.headers.get("Link", "")
        data = json.loads(resp.read().decode("utf-8"))
        return data, link


def hf_tree_list(subpath: str = "") -> list:
    url = f"{API_TREE_BASE}/{subpath}" if subpath else API_TREE_BASE
    items = []
    while url:
        data, link = fetch_json_url(url)
        if isinstance(data, list):
            items.extend(data)
        match = NEXT_LINK_RE.search(link)
        url = match.group(1) if match else ""
    return items


def list_date_dirs() -> list:
    items = hf_tree_list("")
    dates = []
    for item in items:
        if item.get("type") == "directory":
            path = item.get("path", "")
            if DATE_DIR_RE.match(path):
                dates.append(path)
    dates.sort()
    return dates


def date_to_period(date_str: str, granularity: str) -> str:
    yy, mm, _dd = date_str.split("-")
    year = 2000 + int(yy)
    month = int(mm)
    if granularity == "quarter":
        quarter = (month - 1) // 3 + 1
        return f"{year:04d}-Q{quarter}"
    return f"{year:04d}-{month:02d}"


def middle_out_order(items: list) -> list:
    if not items:
        return []
    mid = len(items) // 2
    ordered = [items[mid]]
    step = 1
    while mid - step >= 0 or mid + step < len(items):
        if mid + step < len(items):
            ordered.append(items[mid + step])
        if mid - step >= 0:
            ordered.append(items[mid - step])
        step += 1
    return ordered


def select_tests_for_period(dates: list, min_games: int, max_games: int, min_wins: int, exclude_ids: set):
    for date_str in middle_out_order(dates)[:25]:
        try:
            entries = hf_tree_list(date_str)
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
            print(f"  [warn] list {date_str}: {exc}", file=sys.stderr, flush=True)
            continue

        test_dirs = [
            e["path"].split("/", 1)[1]
            for e in entries
            if e.get("type") == "directory" and "/" in e.get("path", "")
        ]
        for test_id in test_dirs[:25]:
            if test_id in exclude_ids:
                continue
            json_url = f"{RESOLVE_BASE}/{date_str}/{test_id}/{test_id}.json"
            try:
                meta, _ = fetch_json_url(json_url, timeout=20)
            except (urllib.error.URLError, TimeoutError, json.JSONDecodeError):
                continue

            if not meta.get("finished", False):
                continue
            if meta.get("deleted", False) or meta.get("failed", False):
                continue

            args = meta.get("args", {})
            base_is_master = (
                meta.get("base_same_as_master") is True
                or str(args.get("base_tag", "")).lower() == "master"
            )
            if not base_is_master:
                continue

            if args.get("threads") != 1:
                continue
            tc = str(args.get("tc", ""))
            if tc not in ("60+0.6", "40+0.4"):
                continue

            results = meta.get("results", {})
            wins = int(results.get("wins", 0))
            losses = int(results.get("losses", 0))
            draws = int(results.get("draws", 0))
            total = wins + losses + draws
            if not (min_games <= total <= max_games):
                continue
            if wins < min_wins or losses < min_wins:
                continue

            yield date_str, test_id, meta, total


def stream_and_analyze(date_str: str, test_id: str, eas_bin: str, avg_win_length: int) -> list:
    pgn_url = f"{RESOLVE_BASE}/{date_str}/{test_id}/{test_id}.pgn.gz"
    cmd_eas = [eas_bin, "--csv"]
    if avg_win_length > 0:
        cmd_eas.extend(["--avg-win-length", str(avg_win_length)])
    cmd_eas.append("-")

    curl_cmd = ["curl", "-sfL", pgn_url]
    token = os.environ.get("HF_TOKEN")
    if token:
        curl_cmd.extend(["-H", f"Authorization: Bearer {token}"])

    p_curl = subprocess.Popen(curl_cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    p_gzip = subprocess.Popen(
        ["gzip", "-dc"], stdin=p_curl.stdout, stdout=subprocess.PIPE, stderr=subprocess.PIPE
    )
    p_curl.stdout.close()
    p_eas = subprocess.Popen(
        cmd_eas, stdin=p_gzip.stdout, stdout=subprocess.PIPE, stderr=subprocess.PIPE
    )
    p_gzip.stdout.close()

    eas_out, eas_err = p_eas.communicate()
    _, gzip_err = p_gzip.communicate()
    _, curl_err = p_curl.communicate()

    if p_curl.returncode != 0:
        raise RuntimeError(f"curl failed ({p_curl.returncode}): {curl_err.decode(errors='replace').strip()}")
    if p_gzip.returncode != 0:
        raise RuntimeError(f"gzip failed ({p_gzip.returncode}): {gzip_err.decode(errors='replace').strip()}")
    if p_eas.returncode != 0:
        raise RuntimeError(f"eas_tool failed ({p_eas.returncode}): {eas_err.decode(errors='replace').strip()}")

    reader = csv.DictReader(io.StringIO(eas_out.decode("utf-8", errors="replace")))
    return list(reader)


def pick_base_row(rows: list, resolved_base: str):
    if not rows:
        return None
    for row in rows:
        if row.get("engine", "").startswith("Base-"):
            return row
    if resolved_base:
        prefix = resolved_base[:7]
        for row in rows:
            if prefix in row.get("engine", ""):
                return row
    return rows[0]


def load_existing_rows(path: str) -> list:
    if not os.path.exists(path):
        return []
    with open(path, "r", encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def short_book_name(book: str) -> str:
    b = book.replace(".epd", "").replace(".pgn", "")
    mapping = {
        "UHO_XXL_+0.90_+1.19": "UHO_XXL",
        "UHO_Lichess_4852_v1": "UHO_Lichess_4852",
    }
    return mapping.get(b, b)


def render_svg(rows: list, out_path: str, avg_win_length: int) -> None:
    if not rows:
        return

    w, h = 1160, 770
    left, right = 78, 36
    plot_w = w - left - right

    p1_top, p1_h = 104, 260
    p2_top, p2_h = 434, 240

    n = len(rows)

    def x_pos(i: int) -> float:
        if n == 1:
            return left + plot_w / 2
        return left + (plot_w * i) / (n - 1)

    eas_vals = [float(r["eas_score"]) for r in rows]
    eas_min = max(0.0, min(eas_vals) * 0.85)
    eas_max = max(eas_vals) * 1.15
    if eas_max <= eas_min:
        eas_max = eas_min + 1000.0

    def y1_pos(v: float) -> float:
        return p1_top + p1_h - ((v - eas_min) / (eas_max - eas_min)) * p1_h

    pct_series = [
        ("sacs_pct", "Sacs %", "#d9480f"),
        ("early_sacs_pct", "Early Sacs %", "#2b8a3e"),
        ("all_shorts_pct", "Short Wins %", "#1971c2"),
        ("bad_draws_pct", "Bad Draws %", "#862e9c"),
    ]
    all_pct = [float(r[k]) for r in rows for k, _, _ in pct_series]
    pct_max = max(10.0, max(all_pct) * 1.12)

    def y2_pos(v: float) -> float:
        return p2_top + p2_h - (v / pct_max) * p2_h

    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">',
        '<style>',
        '  text { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; fill: #212529; }',
        '  .title { font-size: 19px; font-weight: 700; }',
        '  .subtitle { font-size: 12px; fill: #495057; }',
        '  .panel-title { font-size: 13px; font-weight: 600; }',
        '  .axis { font-size: 10px; fill: #495057; }',
        '  .note { font-size: 9px; fill: #5c636a; }',
        '  .evt-book { font-size: 9px; fill: #495057; font-weight: 500; }',
        '  .evt-adj { font-size: 9.5px; fill: #d9480f; font-weight: 700; }',
        '  .evt-nnue { font-size: 10px; fill: #c92a2a; font-weight: 700; }',
        '  .evt-gap { font-size: 9px; fill: #866800; font-weight: 600; }',
        '  .grid { stroke: #e9ecef; stroke-width: 1; }',
        '  .frame { fill: #ffffff; stroke: #ced4da; stroke-width: 1; }',
        '</style>',
        f'<rect width="{w}" height="{h}" fill="#f8f9fa"/>',
        '<text x="78" y="30" class="title">Stockfish Master — Historical EAS V6.0 Timeline (Fishtest LTC)</text>',
        f'<text x="78" y="48" class="subtitle">Fixed avg_win_length = {avg_win_length} moves | Single-thread LTC (60+0.6 / 40+0.4) | Source: official-stockfish/fishtest_pgns</text>',
        # Top marker legend
        '<line x1="78" y1="68" x2="100" y2="68" stroke="#c92a2a" stroke-width="1.6" stroke-dasharray="6,3"/>',
        '<text x="106" y="71.5" class="axis">Engine milestone (NNUE)</text>',
        '<line x1="258" y1="68" x2="280" y2="68" stroke="#d9480f" stroke-width="1.6" stroke-dasharray="5,3"/>',
        '<text x="286" y="71.5" class="axis">Adjudication change</text>',
        '<line x1="422" y1="68" x2="444" y2="68" stroke="#868e96" stroke-width="1.2" stroke-dasharray="3,3"/>',
        '<text x="450" y="71.5" class="axis">Opening book change</text>',
        '<rect x="590" y="61" width="18" height="12" fill="#fff3bf" fill-opacity="0.8" stroke="#e0c268" stroke-width="0.8"/>',
        '<text x="614" y="71.5" class="axis">Archive gap (2019 Q1–Q3, ≤50 games/PGN)</text>',
        # Panel frames
        f'<rect x="{left}" y="{p1_top}" width="{plot_w}" height="{p1_h}" class="frame"/>',
        f'<rect x="{left}" y="{p2_top}" width="{plot_w}" height="{p2_h}" class="frame"/>',
        f'<text x="{left}" y="{p1_top - 10}" class="panel-title">EAS-Score (Master / Base)</text>',
        f'<text x="{left}" y="{p2_top - 10}" class="panel-title">Component Percentages (%)</text>',
    ]

    # Grid lines Panel 1
    for t in range(6):
        val = eas_min + (eas_max - eas_min) * t / 5.0
        yy = y1_pos(val)
        lines.append(f'<line x1="{left}" y1="{yy:.1f}" x2="{left + plot_w}" y2="{yy:.1f}" class="grid"/>')
        lines.append(f'<text x="{left - 8}" y="{yy + 3.5:.1f}" text-anchor="end" class="axis">{int(round(val)):,}</text>')

    # Grid lines Panel 2
    for t in range(6):
        val = pct_max * t / 5.0
        yy = y2_pos(val)
        lines.append(f'<line x1="{left}" y1="{yy:.1f}" x2="{left + plot_w}" y2="{yy:.1f}" class="grid"/>')
        lines.append(f'<text x="{left - 8}" y="{yy + 3.5:.1f}" text-anchor="end" class="axis">{val:.0f}%</text>')

    # 1) Archive gap shaded band between 2018-Q4 and 2019-Q4
    idx_by_period = {r["period"]: i for i, r in enumerate(rows)}
    if "2018-Q4" in idx_by_period and "2019-Q4" in idx_by_period:
        i0 = idx_by_period["2018-Q4"]
        i1 = idx_by_period["2019-Q4"]
        x0 = x_pos(i0)
        x1 = x_pos(i1)
        band_x = x0 + 6
        band_w = max(8.0, (x1 - x0) - 12)
        cx = band_x + band_w / 2
        lines.append(f'<rect x="{band_x:.1f}" y="{p1_top + 1}" width="{band_w:.1f}" height="{p1_h - 2}" fill="#fff3bf" fill-opacity="0.55"/>')
        lines.append(f'<rect x="{band_x:.1f}" y="{p2_top + 1}" width="{band_w:.1f}" height="{p2_h - 2}" fill="#fff3bf" fill-opacity="0.55"/>')
        lines.append(f'<text x="{cx:.1f}" y="{p1_top + 16}" text-anchor="middle" class="evt-gap">2019</text>')
        lines.append(f'<text x="{cx:.1f}" y="{p1_top + 27}" text-anchor="middle" class="evt-gap">gap</text>')

    # 2) Opening book change markers (staggered lanes near top of Panel 1 to avoid collisions)
    prev_book = None
    book_events = []
    for i, r in enumerate(rows):
        book = r.get("book", "")
        if prev_book is not None and book != prev_book:
            book_events.append((i, short_book_name(book)))
        prev_book = book

    # Custom vertical lane offsets (row index 0..3) for known tight clusters
    book_lane = {
        "2020-Q1": 0,
        "2021-Q2": 0,
        "2021-Q3": 1,
        "2021-Q4": 2,
        "2023-Q3": 0,
        "2023-Q4": 1,
        "2025-Q2": 0,
        "2025-Q3": 1,
    }
    for k_idx, (i, lbl) in enumerate(book_events):
        xx = x_pos(i)
        period = rows[i]["period"]
        lane = book_lane.get(period, k_idx % 3)
        ly = p1_top + 14 + lane * 13
        anchor = "end" if xx > left + plot_w - 115 else "start"
        tx = xx - 3 if anchor == "end" else xx + 3
        lines.append(f'<line x1="{xx:.1f}" y1="{p1_top}" x2="{xx:.1f}" y2="{p1_top + p1_h}" stroke="#adb5bd" stroke-width="1" stroke-dasharray="3,3"/>')
        lines.append(f'<line x1="{xx:.1f}" y1="{p2_top}" x2="{xx:.1f}" y2="{p2_top + p2_h}" stroke="#adb5bd" stroke-width="1" stroke-dasharray="3,3"/>')
        lines.append(f'<text x="{tx:.1f}" y="{ly}" text-anchor="{anchor}" class="evt-book">{xml_escape(lbl)}</text>')

    # 3) Adjudication change markers (orange dashed lines)
    adj_events = [
        ("2022-Q4", "Adj. change (AvgM 42→63)", p1_top + p1_h - 14, "start"),
        ("2026-Q4", "Played to mate (AvgM 67→87)", p1_top + 115, "end"),
    ]
    for period, label, ly, anchor in adj_events:
        if period in idx_by_period:
            xx = x_pos(idx_by_period[period])
            tx = xx + 4 if anchor == "start" else xx - 4
            lines.append(f'<line x1="{xx:.1f}" y1="{p1_top}" x2="{xx:.1f}" y2="{p1_top + p1_h}" stroke="#d9480f" stroke-width="1.5" stroke-dasharray="5,3"/>')
            lines.append(f'<line x1="{xx:.1f}" y1="{p2_top}" x2="{xx:.1f}" y2="{p2_top + p2_h}" stroke="#d9480f" stroke-width="1.5" stroke-dasharray="5,3"/>')
            lines.append(f'<text x="{tx:.1f}" y="{ly}" text-anchor="{anchor}" class="evt-adj">{xml_escape(label)}</text>')

    # 4) Engine milestone: NNUE (2020-Q3)
    for period in ("2020-Q3", "2020-08"):
        if period in idx_by_period:
            xx = x_pos(idx_by_period[period])
            lines.append(f'<line x1="{xx:.1f}" y1="{p1_top}" x2="{xx:.1f}" y2="{p1_top + p1_h}" stroke="#c92a2a" stroke-width="1.6" stroke-dasharray="6,3"/>')
            lines.append(f'<line x1="{xx:.1f}" y1="{p2_top}" x2="{xx:.1f}" y2="{p2_top + p2_h}" stroke="#c92a2a" stroke-width="1.6" stroke-dasharray="6,3"/>')
            lines.append(f'<text x="{xx + 4:.1f}" y="{p1_top + p1_h - 14}" class="evt-nnue">NNUE (SF 12)</text>')
            break

    # X-axis ticks (show up to ~18 labels)
    step = max(1, (n + 17) // 18)
    for i, r in enumerate(rows):
        if i % step == 0 or i == n - 1:
            xx = x_pos(i)
            lbl = xml_escape(r["period"])
            lines.append(f'<line x1="{xx:.1f}" y1="{p2_top + p2_h}" x2="{xx:.1f}" y2="{p2_top + p2_h + 5}" stroke="#868e96" stroke-width="1"/>')
            lines.append(f'<text x="{xx:.1f}" y="{p2_top + p2_h + 18}" text-anchor="end" transform="rotate(-35 {xx:.1f} {p2_top + p2_h + 18})" class="axis">{lbl}</text>')

    # Panel 1 polyline + dots
    pts1 = " ".join(f"{x_pos(i):.1f},{y1_pos(float(r['eas_score'])):.1f}" for i, r in enumerate(rows))
    lines.append(f'<polyline fill="none" stroke="#1864ab" stroke-width="2.4" points="{pts1}"/>')
    for i, r in enumerate(rows):
        xx = x_pos(i)
        yy = y1_pos(float(r["eas_score"]))
        tip = xml_escape(
            f"{r['period']} ({r['date']}): EAS={int(r['eas_score']):,}, "
            f"AvgM={r['avg_win_moves']}, book={r['book']}, wins={r['wins']}"
        )
        lines.append(f'<circle cx="{xx:.1f}" cy="{yy:.1f}" r="3.4" fill="#1864ab"><title>{tip}</title></circle>')

    # Panel 2 polylines + dots
    for key, label, color in pct_series:
        pts = " ".join(f"{x_pos(i):.1f},{y2_pos(float(r[key])):.1f}" for i, r in enumerate(rows))
        lines.append(f'<polyline fill="none" stroke="{color}" stroke-width="2.0" points="{pts}"/>')
        for i, r in enumerate(rows):
            xx = x_pos(i)
            yy = y2_pos(float(r[key]))
            tip = xml_escape(f"{r['period']} {label}: {r[key]}% (AvgM={r['avg_win_moves']})")
            lines.append(f'<circle cx="{xx:.1f}" cy="{yy:.1f}" r="2.6" fill="{color}"><title>{tip}</title></circle>')

    # Panel 2 legend
    legend_offsets = [0, 82, 186, 296]
    lx = left + plot_w - 385
    ly = p2_top - 10
    for idx, (_key, label, color) in enumerate(pct_series):
        ox = lx + legend_offsets[idx]
        lines.append(f'<line x1="{ox}" y1="{ly - 4}" x2="{ox + 16}" y2="{ly - 4}" stroke="{color}" stroke-width="2.5"/>')
        lines.append(f'<text x="{ox + 21}" y="{ly}" class="axis">{label}</text>')

    lines.append(
        f'<text x="{left}" y="{h - 18}" class="note">'
        'Generated by scripts/fishtest_eas_timeline.py using eas-tool-cpp (EAS Tool V6.0). '
        'Hover points for exact values, AvgM, book, and win counts.'
        '</text>'
    )
    lines.append("</svg>")

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def print_summary(rows: list) -> None:
    print("\n" + "=" * 108)
    print(f"{'Period':<8} {'Date':<9} {'TC':<7} {'Book':<24} {'Wins':>6} {'AvgM':>4} {'EAS':>8} {'Sacs%':>6} {'Early%':>7} {'Short%':>7} {'BadD%':>6}")
    print("-" * 108)
    for r in rows:
        book = r["book"][:23]
        print(
            f"{r['period']:<8} {r['date']:<9} {r['tc']:<7} {book:<24} "
            f"{int(r['wins']):>6} {int(r['avg_win_moves']):>4} {int(r['eas_score']):>8} "
            f"{float(r['sacs_pct']):>6.2f} {float(r['early_sacs_pct']):>7.2f} "
            f"{float(r['all_shorts_pct']):>7.2f} {float(r['bad_draws_pct']):>6.2f}"
        )
    print("=" * 108)


def main() -> int:
    parser = argparse.ArgumentParser(description="Analyze Stockfish Fishtest EAS V6.0 timeline.")
    parser.add_argument("--granularity", choices=["quarter", "month"], default="quarter")
    parser.add_argument("--avg-win-length", type=int, default=75)
    parser.add_argument("--min-games", type=int, default=10000)
    parser.add_argument("--max-games", type=int, default=120000)
    parser.add_argument("--min-wins", type=int, default=200)
    parser.add_argument("--out-csv", default="fishtest_eas_timeline.csv")
    parser.add_argument("--out-svg", default="fishtest_eas_timeline.svg")
    parser.add_argument("--eas-bin", default="./eas_tool")
    parser.add_argument("--render-only", action="store_true", help="Skip HF downloads and re-render SVG from existing CSV")
    args = parser.parse_args()

    if args.render_only:
        all_rows = load_existing_rows(args.out_csv)
        all_rows.sort(key=lambda r: r["period"])
        print_summary(all_rows)
        render_svg(all_rows, args.out_svg, args.avg_win_length)
        print(f"\nRe-rendered SVG to {args.out_svg} ({len(all_rows)} rows from {args.out_csv})")
        return 0

    if not os.path.isfile(args.eas_bin) or not os.access(args.eas_bin, os.X_OK):
        print(f"Error: eas binary not executable: {args.eas_bin}", file=sys.stderr)
        return 1

    existing_rows = load_existing_rows(args.out_csv)
    done_periods = {r["period"] for r in existing_rows}

    print(f"Listing date directories in {REPO_ID} ...", flush=True)
    date_dirs = list_date_dirs()
    print(f"Found {len(date_dirs)} date directories ({date_dirs[0]} .. {date_dirs[-1]}).", flush=True)

    grouped = collections.defaultdict(list)
    for d in date_dirs:
        grouped[date_to_period(d, args.granularity)].append(d)

    periods = sorted(grouped.keys())
    print(f"Total periods ({args.granularity}): {len(periods)} (already completed: {len(done_periods)})", flush=True)

    file_exists = os.path.exists(args.out_csv) and os.path.getsize(args.out_csv) > 0
    with open(args.out_csv, "a", encoding="utf-8", newline="") as csv_f:
        writer = csv.DictWriter(csv_f, fieldnames=CSV_COLUMNS)
        if not file_exists:
            writer.writeheader()
            csv_f.flush()

        for period in periods:
            if period in done_periods:
                continue

            exclude_ids = set()
            matched_row = None
            for date_str, test_id, meta, total_games in select_tests_for_period(
                grouped[period], args.min_games, args.max_games, args.min_wins, exclude_ids
            ):
                exclude_ids.add(test_id)
                test_args = meta.get("args", {})
                tc = str(test_args.get("tc", ""))
                threads = test_args.get("threads", "")
                book = str(test_args.get("book", ""))
                resolved_base = str(test_args.get("resolved_base", ""))

                try:
                    eas_rows = stream_and_analyze(date_str, test_id, args.eas_bin, args.avg_win_length)
                except Exception as exc:
                    print(f"[{period}] ERROR {date_str}/{test_id}: {exc}", file=sys.stderr, flush=True)
                    continue

                base_row = pick_base_row(eas_rows, resolved_base)
                if base_row is None:
                    continue
                if int(base_row["wins"]) < args.min_wins or int(base_row["draws"]) < 30:
                    print(
                        f"[{period}] RETRY {date_str}/{test_id[:8]} (only {base_row['wins']} wins / {base_row['draws']} draws in PGN)",
                        flush=True,
                    )
                    continue

                matched_row = {
                    "period": period,
                    "date": date_str,
                    "test_id": test_id,
                    "tc": tc,
                    "threads": threads,
                    "book": book,
                    "total_games": total_games,
                    "engine": base_row["engine"],
                    "eas_score": base_row["eas_score"],
                    "eas_sacs": base_row["eas_sacs"],
                    "eas_earlysacs": base_row["eas_earlysacs"],
                    "eas_short_wins": base_row["eas_short_wins"],
                    "eas_bad_draws": base_row["eas_bad_draws"],
                    "wins": base_row["wins"],
                    "draws": base_row["draws"],
                    "bad_draws": base_row["bad_draws"],
                    "avg_win_moves": base_row["avg_win_moves"],
                    "avg_all_win_moves": base_row["avg_all_win_moves"],
                    "sacs_pct": base_row["sacs_pct"],
                    "sac_q_pct": base_row["sac_q_pct"],
                    "sac_5_pct": base_row["sac_5_pct"],
                    "sac_4_pct": base_row["sac_4_pct"],
                    "sac_3_pct": base_row["sac_3_pct"],
                    "sac_2_pct": base_row["sac_2_pct"],
                    "sac_1_pct": base_row["sac_1_pct"],
                    "early_sacs_pct": base_row["early_sacs_pct"],
                    "all_shorts_pct": base_row["all_shorts_pct"],
                    "very_short_pct": base_row["very_short_pct"],
                    "bad_draws_pct": base_row["bad_draws_pct"],
                    "warning": base_row["warning"],
                }
                break

            if matched_row is None:
                print(f"[{period}] SKIP (no matching single-thread LTC test found)", flush=True)
                continue

            writer.writerow(matched_row)
            csv_f.flush()
            print(
                f"[{period}] {matched_row['date']}/{matched_row['test_id'][:8]} | {matched_row['tc']} | "
                f"{matched_row['book']} | games={matched_row['total_games']} | "
                f"wins={matched_row['wins']} | avgM={matched_row['avg_win_moves']} | EAS={matched_row['eas_score']}",
                flush=True,
            )

    all_rows = load_existing_rows(args.out_csv)
    all_rows.sort(key=lambda r: r["period"])
    print_summary(all_rows)
    render_svg(all_rows, args.out_svg, args.avg_win_length)
    print(f"\nSaved CSV to {args.out_csv} ({len(all_rows)} rows)")
    print(f"Saved SVG to {args.out_svg}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
