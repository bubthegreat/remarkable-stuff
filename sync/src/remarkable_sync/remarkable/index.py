"""Parsing and hashing of reMarkable sync index files.

An index file lists the children of a collection (the root, or a single
document). Its wire format and the root-hash algorithm are documented in the
project's remarkable-cloud-sync-api reference and mirror ddvk/rmapi's sync15
and erikbrinkman/rmapi-js.
"""

from __future__ import annotations

import hashlib
from dataclasses import dataclass

COLLECTION_TYPE = "80000000"
FILE_TYPE = "0"


@dataclass(frozen=True)
class Entry:
    """One line of an index: a pointer to a child blob."""

    hash: str
    type: str
    id: str
    subfiles: int
    size: int

    @classmethod
    def parse(cls, line: str) -> "Entry":
        fields = line.split(":")
        if len(fields) != 5:
            raise ValueError(f"index line has {len(fields)} fields, expected 5: {line!r}")
        h, type_, id_, subfiles, size = fields
        return cls(hash=h, type=type_, id=id_, subfiles=int(subfiles), size=int(size))

    def line(self) -> str:
        return f"{self.hash}:{self.type}:{self.id}:{self.subfiles}:{self.size}"


def parse_index(content: bytes) -> list[Entry]:
    """Parse an index blob into its child entries.

    Handles both schema 3 and schema 4 (schema 4 carries an extra info line
    directly after the version line, which is skipped).
    """
    text = content.decode("utf-8").strip("\n")
    if not text:
        return []
    lines = text.split("\n")
    schema, rest = lines[0], lines[1:]
    if schema == "4" and rest:
        rest = rest[1:]  # drop the "0:{id}:{count}:{size}" info line
    elif schema not in ("3", "4"):
        raise ValueError(f"unsupported index schema version {schema!r}")
    return [Entry.parse(line) for line in rest if line]


def serialize_index(entries: list[Entry]) -> bytes:
    """Serialize entries to a schema-3 index blob (the write-side format).

    Children are sorted by id, matching the live blobs; the blob itself is
    stored at the collection hash of its entries (see :func:`hash_entries`),
    not at the sha256 of these bytes.
    """
    lines = [e.line() for e in sorted(entries, key=lambda e: e.id)]
    return ("3\n" + "".join(line + "\n" for line in lines)).encode()


def hash_entries(entries: list[Entry]) -> str:
    """Compute the collection hash: sha256 over child hashes, sorted by id.

    Matches reMarkable's content-addressable tree: children are ordered by
    document id, and each child's *raw* (hex-decoded) hash bytes are fed to a
    single sha256. Returns the hex digest.
    """
    hasher = hashlib.sha256()
    for entry in sorted(entries, key=lambda e: e.id):
        hasher.update(bytes.fromhex(entry.hash))
    return hasher.hexdigest()
