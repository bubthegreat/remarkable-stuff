"""Tests for reMarkable sync index parsing and hashing.

Index format (validated live against a real account, see the project's
remarkable-cloud-sync-api reference):

  line 1: schema version, "3" or "4"
  (schema 4 only) line 2: info line "0:{id}:{count}:{size}"
  remaining lines: entries "hash:type:id:subfiles:size"
"""

from remarkable_sync.remarkable.index import Entry, hash_entries, parse_index


def test_parse_schema_3_index():
    raw = (
        b"3\n"
        b"aaaa:80000000:doc-1:2:100\n"
        b"bbbb:0:doc-2:0:50\n"
    )
    entries = parse_index(raw)
    assert entries == [
        Entry(hash="aaaa", type="80000000", id="doc-1", subfiles=2, size=100),
        Entry(hash="bbbb", type="0", id="doc-2", subfiles=0, size=50),
    ]


def test_parse_schema_4_skips_info_line():
    raw = (
        b"4\n"
        b"0:root:1:100\n"
        b"cccc:0:doc-3:3:100\n"
    )
    entries = parse_index(raw)
    assert entries == [
        Entry(hash="cccc", type="0", id="doc-3", subfiles=3, size=100),
    ]


def test_parse_tolerates_trailing_newline():
    raw = b"3\ndddd:0:doc-4:0:10\n"
    entries = parse_index(raw)
    assert len(entries) == 1
    assert entries[0].id == "doc-4"


def test_parse_empty_index():
    assert parse_index(b"3\n") == []


def test_hash_entries_is_sha256_over_sorted_child_hashes():
    # Root hash = sha256 of the concatenated raw bytes of each child hash,
    # with children sorted by document id. Two entries, deliberately given
    # out of id-order, must hash identically regardless of input order.
    e1 = Entry(hash="00" * 32, type="0", id="b-doc", subfiles=0, size=1)
    e2 = Entry(hash="ff" * 32, type="0", id="a-doc", subfiles=0, size=1)
    assert hash_entries([e1, e2]) == hash_entries([e2, e1])


def test_hash_entries_known_value():
    import hashlib

    e = Entry(hash="ab" * 32, type="0", id="only", subfiles=0, size=1)
    expected = hashlib.sha256(bytes.fromhex("ab" * 32)).hexdigest()
    assert hash_entries([e]) == expected
