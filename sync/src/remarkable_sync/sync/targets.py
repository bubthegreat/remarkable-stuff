"""Map a reMarkable document to its Drive location (parent folder + filename)."""

from __future__ import annotations

from remarkable_sync.remarkable.tree import Document


def target_location(document: Document) -> tuple[str, str]:
    """Return ``(parent_path, filename)`` for a document in Drive.

    The parent path is the document's reMarkable path minus its own name. The
    filename is the document name plus the original's extension, unless the name
    already carries that extension (reMarkable visibleNames sometimes do).
    """
    parts = [p for p in document.path.split("/") if p]
    parent_path = "/".join(parts[:-1])
    ext = document.payload_name.rsplit(".", 1)[-1]
    name = (document.name or document.id).replace("/", "_")
    if name.lower().endswith(f".{ext.lower()}"):
        filename = name
    else:
        filename = f"{name}.{ext}"
    return parent_path, filename
