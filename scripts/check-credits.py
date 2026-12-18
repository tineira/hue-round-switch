#!/usr/bin/env python3
"""Check that THIRD_PARTY.json credits every core and library pinned in sketch.yaml.

Every platform and library under the profile in sketch.yaml must appear in
THIRD_PARTY.json with the same version, so a bump cannot ship stale credits.

A core from tineira/esp32-arduino-pm (version X.Y.Z-pmN, power management) must
also name that release's index as its platform_index_url, and THIRD_PARTY.json
must credit "esp32-arduino-pm" at the same version.
Run from the repo root (or pass the root as the only argument). Exit 1 on any
mismatch, with GitHub Actions ::error:: lines.

Used by build.yml (pull requests, before merge) and firmware.yml (release).
"""
import json
import os
import re
import sys

# sketch.yaml platform -> THIRD_PARTY.json entry name.
PLATFORM_NAMES = {"esp32:esp32": "Arduino-ESP32 core"}

# The rebuilt core (README, "Core"): its version, its index URL and its credit.
PM_VERSION = re.compile(r"^\d+\.\d+\.\d+-pm\d+$")
PM_INDEX_URL = "https://github.com/tineira/esp32-arduino-pm/releases/download/v{v}/package_esp32_pm_index.json"
PM_CREDIT = "esp32-arduino-pm"


def fail(msg):
    print(f"::error::{msg}")
    return 1


def main(root):
    try:
        with open(os.path.join(root, "THIRD_PARTY.json"), encoding="utf-8") as f:
            credits = json.load(f)
    except (OSError, ValueError) as e:
        return fail(f"THIRD_PARTY.json is not valid JSON: {e}")
    if not isinstance(credits, list) or not all(isinstance(c, dict) for c in credits):
        return fail("THIRD_PARTY.json must be a JSON array of objects.")
    listed = {c.get("name"): c.get("version") for c in credits}

    pins, section = [], None
    platforms = []  # [entry, version, platform_index_url or None], in sketch.yaml order
    with open(os.path.join(root, "sketch.yaml"), encoding="utf-8") as f:
        for line in f:
            s = line.split("#", 1)[0].rstrip()
            item = re.match(r"^\s*-\s*(?:platform:\s*)?(.+?)\s*\(([^)]+)\)$", s)
            key = re.match(r"^\s*([\w-]+):", s)
            index = re.match(r"^\s*platform_index_url:\s*(\S+)$", s)
            if item and section:
                name, version = item.group(1), item.group(2)
                entry = f"{name} ({version})"
                if section == "platforms":
                    if name not in PLATFORM_NAMES:
                        return fail(f"sketch.yaml platform '{entry}' has no THIRD_PARTY.json mapping.")
                    name = PLATFORM_NAMES[name]
                    platforms.append([entry, version, None])
                pins.append((name, version, entry))
            elif index and section == "platforms" and platforms:
                platforms[-1][2] = index.group(1)
            elif key and key.group(1) != "platform_index_url":
                section = key.group(1) if key.group(1) in ("platforms", "libraries") else None
    if not pins:
        return fail("No platforms or libraries found in sketch.yaml.")

    bad = False
    for entry, version, url in platforms:
        if not PM_VERSION.match(version):
            continue
        want = PM_INDEX_URL.format(v=version)
        if url != want:
            fail(f"sketch.yaml pins '{entry}' with platform_index_url '{url}'; it must be '{want}'.")
            bad = True
        pins.append((PM_CREDIT, version, f"{entry} (esp32-arduino-pm)"))
    for name, version, entry in pins:
        if name not in listed:
            fail(f"sketch.yaml pins '{entry}' but THIRD_PARTY.json has no entry named '{name}'.")
            bad = True
        elif listed[name] != version:
            fail(f"sketch.yaml pins '{entry}' but THIRD_PARTY.json lists '{name}' at version '{listed[name]}'.")
            bad = True
    if bad:
        return 1
    print("THIRD_PARTY.json covers sketch.yaml: " + ", ".join(e for _, _, e in pins))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))
