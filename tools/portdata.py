"""Reads data/, the facts about the Epilogue's objects that tools/gen_port_data.py extracted (contents: see there)."""
from __future__ import annotations

import json
import lzma
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIR = os.path.join(ROOT, "data")
WHISPERS = os.path.join(ROOT, "data" if os.path.isdir(os.path.join(ROOT, "files")) else r"out\build", "whispers.zip")  # tools/whispers.py; release: data


def lines(name):
    with lzma.open(os.path.join(DIR, name), "rt", encoding="utf-8") as fh:
        yield from map(json.loads, fh)


def tables() -> dict:
    with open(os.path.join(DIR, "tables.json"), encoding="utf-8") as fh:
        return json.load(fh)
