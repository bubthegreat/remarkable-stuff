"""Persist and reload the walked document tree, to avoid re-walking the cloud.

Walking the full tree is thousands of requests; caching the result to a local
manifest makes repeated sync runs fast and offline-inspectable.
"""

from __future__ import annotations

import json
from dataclasses import asdict
from pathlib import Path

from remarkable_sync.remarkable.tree import Document


def save_manifest(documents: list[Document], path: Path) -> None:
    path.write_text(json.dumps([asdict(d) for d in documents], indent=2))


def load_manifest(path: Path) -> list[Document]:
    raw = json.loads(path.read_text())
    return [Document(**item) for item in raw]
