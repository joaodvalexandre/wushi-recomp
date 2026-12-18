"""Writes the progress chart of docs/PROGRESS.md from the to-do list docs/QOL.md.

Every item of docs/QOL.md is a line starting "- [x]" (done) or "- [ ]" (to do) under a "## n. Section" heading. The
part of docs/PROGRESS.md between the markers <!-- progress:start --> and <!-- progress:end --> is written again from
the counts; the rest of the page (the open issues and the tests not done yet) is kept as it is, written by hand.

    python tools/progress.py          # rewrite the chart
    python tools/progress.py --check  # exit 1 if the page is out of date
"""

import argparse
import datetime
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QOL = ROOT / "docs" / "QOL.md"
PAGE = ROOT / "docs" / "PROGRESS.md"
START, END = "<!-- progress:start -->", "<!-- progress:end -->"
BAR = 20  # characters of a full bar


def sections(text):
    """[(name, done, total)] in the file's order."""
    found = []
    for line in text.splitlines():
        heading = re.match(r"^## \d+\.\s+(.*?)\s*(\(.*\))?\s*$", line)
        if heading:
            found.append([heading.group(1), 0, 0])
        elif found and re.match(r"^- \[[ xX]\]", line):
            found[-1][2] += 1
            if re.match(r"^- \[[xX]\]", line):
                found[-1][1] += 1
    return [tuple(s) for s in found if s[2] > 0]


def bar(done, total):
    filled = round(BAR * done / total) if total else 0
    return "█" * filled + "░" * (BAR - filled)


def chart(rows, today):
    done = sum(r[1] for r in rows)
    total = sum(r[2] for r in rows)
    percent = round(100 * done / total) if total else 0
    lines = [
        START,
        f"**{percent}% of the planned work done**: {done} of the {total} items of [QOL.md](QOL.md) "
        f"(counted {today}; `python tools/progress.py` counts again).",
        "",
        "```mermaid",
        "xychart-beta",
        '    title "Items done per section (%)"',
        "    x-axis [" + ", ".join(f'"{name}"' for name, _, _ in rows) + "]",
        '    y-axis "Done (%)" 0 --> 100',
        "    bar [" + ", ".join(str(round(100 * d / t)) for _, d, t in rows) + "]",
        "```",
        "",
        "| Section | Done | Progress |",
        "|---|---|---|",
    ]
    for name, d, t in rows:
        lines.append(f"| {name} | {d} of {t} | `{bar(d, t)}` {round(100 * d / t)}% |")
    lines.append(f"| **All** | **{done} of {total}** | `{bar(done, total)}` **{percent}%** |")
    lines.append(END)
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="exit 1 if docs/PROGRESS.md is out of date")
    args = parser.parse_args()
    rows = sections(QOL.read_text(encoding="utf-8"))
    page = PAGE.read_text(encoding="utf-8")
    if START not in page or END not in page:
        sys.exit(f"{PAGE}: the markers {START} and {END} are missing")
    before, rest = page.split(START, 1)
    _, after = rest.split(END, 1)
    old = page[len(before):len(page) - len(after)]
    old_date = re.search(r"counted (\d{4}-\d{2}-\d{2})", old)
    today = datetime.date.today().isoformat()
    # the date changes only with the counts, so --check compares the numbers
    if old_date and chart(rows, old_date.group(1)) == old:
        print("docs/PROGRESS.md is up to date")
        return
    if args.check:
        sys.exit("docs/PROGRESS.md is out of date: python tools/progress.py")
    PAGE.write_text(before + chart(rows, today) + after, encoding="utf-8", newline="\n")
    print(f"docs/PROGRESS.md written: {sum(r[1] for r in rows)} of {sum(r[2] for r in rows)} items done")


if __name__ == "__main__":
    main()
