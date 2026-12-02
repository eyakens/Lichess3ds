import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
used = set()
for name in ("app.c", "ui.c", "lichess.c"):
    used.update((root / "source" / name).read_text(encoding="utf-8"))
header = (root / "source" / "assets_font.h").read_text(encoding="utf-8")
have = {int(m) for m in re.findall(r"^\s+\{(\d+),", header, re.M)}
missing = sorted(cp for cp in map(ord, used) if cp >= 32 and cp not in have)
print("missing:", [(hex(cp), chr(cp)) for cp in missing])
sys.exit(1 if missing else 0)
