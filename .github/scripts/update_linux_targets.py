"""Point the Ubuntu (LTS) and Fedora entries of the Linux build matrix at the two latest releases."""

import json
import re
from datetime import date
from pathlib import Path
from urllib.request import urlopen

WORKFLOW = Path(__file__).resolve().parents[1] / "workflows" / "cmake.yml"
DISTROS = {"Ubuntu": lambda r: r["lts"] is True, "Fedora": lambda r: True}


def latest_two(distro, wanted):
    with urlopen(f"https://endoflife.date/api/{distro.lower()}.json", timeout=30) as response:
        releases = json.load(response)
    today = date.today().isoformat()
    cycles = [r["cycle"] for r in releases if wanted(r) and r["releaseDate"] <= today]
    return sorted(cycles, key=lambda v: tuple(map(int, v.split("."))))[-2:]


def version_key(version):
    return tuple(map(int, version.split(".")))


with open(WORKFLOW, newline="") as f:
    text = f.read()

for distro, wanted in DISTROS.items():
    current = sorted(set(re.findall(rf"name: {distro}-([\d.]+)-", text)), key=version_key)
    latest = latest_two(distro, wanted)
    if len(latest) != len(current):
        raise SystemExit(f"{distro}: expected {len(current)} releases, found {latest}")

    mapping = dict(zip(current, latest))
    text = re.sub(rf"\b({distro}-|{distro.lower()}:)([\d.]+)", lambda m: m[1] + mapping.get(m[2], m[2]), text)
    if mapping != {v: v for v in current}:
        print(f"{distro}: {', '.join(current)} -> {', '.join(latest)}")

with open(WORKFLOW, "w", newline="") as f:
    f.write(text)
