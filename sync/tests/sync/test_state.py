import json

from remarkable_sync.sync.state import (
    STATE_FILENAME,
    CacheEntry,
    Pairing,
    SyncState,
    load_state,
    save_state,
    state_dir_for,
)


def test_tombstone_ttl_and_clear():
    s = SyncState(perf_cache={}, pairings={}, tombstones={})
    s.add_tombstone("h1", now=1000.0)
    assert s.is_tombstoned("h1", now=1000.0)
    assert s.is_tombstoned("h1", now=1000.0 + 9 * 86400)
    assert not s.is_tombstoned("h1", now=1000.0 + 11 * 86400)  # expired (10-day TTL)
    s.clear_tombstone("h1")
    assert not s.is_tombstoned("h1", now=1000.0)


def test_prune_drops_expired_tombstones():
    s = SyncState({}, {}, {"old": 0.0, "new": 1_000_000.0})
    s.prune_tombstones(now=1_000_000.0)
    assert "old" not in s.tombstones and "new" in s.tombstones


def test_save_then_load_round_trip(tmp_path):
    d = state_dir_for(tmp_path)
    s = SyncState(
        perf_cache={"a.pdf": CacheEntry(10, 1.5, "hA")},
        pairings={"a.pdf": Pairing("hA", "doc-1")},
        tombstones={"hZ": 5.0},
    )
    save_state(s, d)
    loaded = load_state(d)
    assert loaded.perf_cache["a.pdf"] == CacheEntry(10, 1.5, "hA")
    assert loaded.pairings["a.pdf"] == Pairing("hA", "doc-1")
    assert loaded.tombstones == {"hZ": 5.0}


def test_load_missing_returns_empty(tmp_path):
    s = load_state(state_dir_for(tmp_path))
    assert s.is_empty()


def test_save_keeps_previous_as_bak_and_load_recovers_from_corrupt_primary(tmp_path):
    d = state_dir_for(tmp_path)
    save_state(SyncState({}, {"a": Pairing("h", "d1")}, {}), d)  # v1
    save_state(SyncState({}, {"a": Pairing("h", "d2")}, {}), d)  # v2 -> v1 becomes .bak
    (d / STATE_FILENAME).write_text("{ this is : not json")  # corrupt primary
    recovered = load_state(d)
    assert recovered.pairings["a"].device_doc_id == "d1"  # fell back to .bak
    assert json  # keep import used
