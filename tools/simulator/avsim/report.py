"""Markdown report for a HIL run (verification plan §4)."""
from __future__ import annotations

import datetime
import os
import subprocess
from typing import Optional

from . import __version__
from .protocol import Info


def git_hash(repo_dir: str) -> str:
    try:
        out = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=repo_dir,
                             capture_output=True, text=True, timeout=5)
        dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=repo_dir,
                               capture_output=True, text=True, timeout=5)
        if out.returncode == 0:
            return out.stdout.strip() + (" (uncommitted changes)" if dirty.stdout.strip() else "")
    except (OSError, subprocess.SubprocessError):
        pass
    return "unknown"


def write_report(path: str, results: list, *, port: str, virtual: bool, seed: Optional[int],
                 info: Optional[Info], board_id: str, preset: str, csv_path: str, repo_dir: str) -> None:
    lines = [
        "# HIL run report",
        "",
    ]
    if virtual:
        lines += [
            "> **Target: VIRTUAL MCU (Python model).** These results exercise the simulator only.",
            "> They are not evidence about the firmware and must not be copied into test_report.md.",
            "",
        ]
    lines += [
        "| Item | Value |",
        "|---|---|",
        f"| Date | {datetime.datetime.now().isoformat(timespec='seconds')} |",
        f"| Simulator | avsim {__version__} |",
        f"| Port | {port} |",
        f"| Seed | {seed if seed is not None else 'none (random)'} |",
        f"| Firmware git hash | {git_hash(repo_dir)} |",
        f"| Build preset / env | {preset or 'not recorded'} |",
        f"| Board ID | {board_id or 'not recorded'} |",
        f"| Firmware (INFO) | {info.describe() if info else 'no INFO received'} |",
        f"| Raw frame log | `{os.path.basename(csv_path)}` |",
        "",
        "## Summary",
        "",
        "| Scenario | Title | Stimulus | Verdict | Duration |",
        "|---|---|---|---|---|",
    ]
    for r in results:
        lines.append(f"| {r.id} | {r.title} | {r.stimulus} | **{r.verdict}** | {r.duration_s:.1f} s |")
    lines += ["", "Verdicts: PASS = every check passed; FAIL = at least one check failed; "
              "INCOMPLETE = a check needs a person to judge it (see `??`); SKIPPED = not applicable to this build.",
              ""]
    for r in results:
        lines += [f"## {r.id}: {r.title}", "", f"Stimulus: {r.stimulus or 'n/a'}. Verdict: **{r.verdict}**"
                  + (f" ({r.skipped})" if r.skipped else "") + ".", ""]
        if r.checks:
            lines += ["| Check | Result | Observed |", "|---|---|---|"]
            for c in r.checks:
                res = {True: "pass", False: "**FAIL**", None: "??"}[c.passed]
                lines.append(f"| {c.name} | {res} | {c.detail.replace('|', '/')} |")
            lines.append("")
        for n in r.notes:
            lines.append(f"* {n}")
        if r.notes:
            lines.append("")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
