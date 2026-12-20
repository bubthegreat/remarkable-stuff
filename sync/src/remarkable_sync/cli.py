"""Command-line entry point for remarkable-sync.

Subcommands:
  register    exchange a one-time code for a device token (saved locally)
  sync-down   mirror reMarkable originals into a Google Drive folder
"""

from __future__ import annotations

import argparse
import copy
import glob
import logging
import sys
import time
from pathlib import Path

from remarkable_sync.drive.filesystem import FilesystemDrive
from remarkable_sync.manifest import load_manifest, save_manifest
from remarkable_sync.remarkable.client import RemarkableClient, register_device
from remarkable_sync.remarkable.tree import build_documents
from remarkable_sync.sync.down import sync_down
from remarkable_sync.sync.drive_scan import scan_drive
from remarkable_sync.sync.state import load_state, save_state, state_dir_for
from remarkable_sync.sync.up import sync_up
from remarkable_sync.sync.watch import PollState, snapshot_drive, unsettled_rels

log = logging.getLogger("remarkable_sync")


def setup_logging(verbose: bool) -> None:
    """Send package logs to stdout, flushed per line so long runs stream live."""
    handler = logging.StreamHandler(sys.stdout)
    handler.setFormatter(
        logging.Formatter("%(asctime)s %(levelname)s %(message)s", "%Y-%m-%d %H:%M:%S")
    )
    root = logging.getLogger("remarkable_sync")
    root.setLevel(logging.DEBUG if verbose else logging.INFO)
    root.handlers = [handler]
    root.propagate = False


# Candidate locations for a Google Drive for Desktop mount, checked in order.
_DRIVE_MOUNT_GLOBS = [
    "/mnt/g/My Drive",
    "/mnt/*/Users/*/My Drive",
]


def detect_drive_mount() -> str | None:
    """Return the first existing local Google Drive mount, or None."""
    for pattern in _DRIVE_MOUNT_GLOBS:
        for match in sorted(glob.glob(pattern)):
            if Path(match).is_dir():
                return match
    return None


def _cmd_register(args: argparse.Namespace) -> int:
    log.info("registering device with reMarkable ...")
    token = register_device(args.code)
    Path(args.device_token_file).write_text(token)
    Path(args.device_token_file).chmod(0o600)
    log.info("device token saved to %s", args.device_token_file)
    return 0


def _load_documents(
    client: RemarkableClient, manifest_path: Path, refresh: bool, limit: int, workers: int
):
    # A limited walk is partial, so never read or write the shared manifest cache.
    if limit:
        return build_documents(client, limit=limit, workers=workers)
    if manifest_path.exists() and not refresh:
        log.info("loading cached manifest: %s", manifest_path)
        return load_manifest(manifest_path)
    documents = build_documents(client, workers=workers)
    save_manifest(documents, manifest_path)
    log.info("manifest saved to %s", manifest_path)
    return documents


def _make_drive_backend(args: argparse.Namespace):
    """Choose the Drive backend and return ``(backend, root_id)``.

    Filesystem (a mounted Google Drive folder) is the default; the Google API
    backend is opt-in via ``--use-api`` for headless environments without a mount.
    """
    if args.use_api:
        from remarkable_sync.drive.client import DriveClient, load_credentials

        creds = load_credentials(Path(args.client_secret), Path(args.drive_token))
        drive = DriveClient(creds)
        root_id = drive.ensure_folder(args.drive_folder, "root")
        log.info("[api] Drive target folder '%s' id=%s", args.drive_folder, root_id)
        return drive, root_id

    mount = args.drive_path or detect_drive_mount()
    if not mount:
        raise SystemExit(
            "no Google Drive mount found; pass --drive-path <dir> or --use-api"
        )
    drive = FilesystemDrive(mount)
    root_id = drive.resolve_root(args.drive_folder)
    log.info("[filesystem] Drive mount '%s' -> target folder %s", mount, root_id)
    return drive, root_id


def _run_down(remarkable, drive, root_id, documents, args, state) -> int:
    render = getattr(args, "render_annotations", False)
    stats = sync_down(remarkable, drive, root_id, documents, workers=args.download_workers,
                      render_annotations=render, state=state)
    log.info("=== pull (device -> Drive) complete ===")
    log.info("uploaded:            %d", stats.uploaded)
    log.info("already present:     %d", stats.already_present)
    log.info("refreshed:           %d (changed on the device)", stats.refreshed)
    if stats.kept_drive_edit:
        log.info("kept Drive edits:    %d (changed on both sides; see the warnings)", stats.kept_drive_edit)
    log.info("diagrams (.drawio):  %d", stats.drawio)
    log.info("duplicates (skipped):%d", stats.duplicates)
    log.info("name collisions fixed:%d", stats.disambiguated)
    log.info("skipped (folders):   %d", stats.skipped_folders)
    log.info("skipped (notebooks): %d", stats.skipped_no_original)
    log.info("trashed (moved):     %d", stats.trashed_moved)
    log.info("trashed (downloaded):%d", stats.trashed_downloaded)
    log.info("trashed (skipped):   %d", stats.trashed_skipped)
    log.info("failed:              %d", stats.failed)
    if stats.duplicate_notes:
        log.info("duplicate content (same file already synced):")
        for note in stats.duplicate_notes[:50]:
            log.info("  %s", note)
    if stats.cross_location_notes:
        log.info("same content in multiple folders:")
        for note in stats.cross_location_notes[:50]:
            log.info("  %s", note)
    if stats.failures:
        log.warning("failures:")
        for doc_id, msg in list(stats.failures.items())[:20]:
            log.warning("  %s: %s", doc_id, msg)
    return stats.failed


def _run_up(remarkable, drive, root_id, documents, args, state) -> int:
    if not isinstance(drive, FilesystemDrive):
        raise SystemExit("push is filesystem-only in phase 1; drop --use-api")
    if args.dry_run:
        # A dry push changes nothing that is kept: it works on a copy, so the pull
        # that ran before it can still be saved (and a dry run cannot warm a cold state).
        state = copy.deepcopy(state)
    cold = not state.pairings  # no prior pairings => can't tell new from deleted
    now = time.time()
    state.prune_tombstones(now=now)
    drive_files = scan_drive(Path(root_id), state)
    stats = sync_up(remarkable, drive, root_id, documents, drive_files, state,
                    now=now, cold=cold, confirmed=args.confirm, dry_run=args.dry_run)
    log.info("=== push (Drive -> device) complete ===")
    log.info("pushed:      %d", stats.pushed)
    log.info("replaced:    %d (edited files whose old device doc was trashed)",
             stats.replaced)
    log.info("refreshed:   %d (rewritten with identical content; no duplicate created)",
             stats.refreshed)
    log.info("fingerprinted:%d (unchanged files gaining a content fingerprint)",
             stats.fingerprinted)
    log.info("deferred:    %d (still being written; retried next run)", stats.deferred)
    log.info("quarantined: %d", stats.quarantined)
    log.info("failed:      %d", stats.failed)
    if stats.needs_confirm:
        log.warning("cold state: re-run with --dry-run to review, then --confirm to push")
    if stats.failures:
        log.warning("push failures:")
        for rel, msg in list(stats.failures.items())[:20]:
            log.warning("  %s: %s", rel, msg)
    return stats.failed


def _authed_client(args) -> RemarkableClient:
    device_token = Path(args.device_token_file).read_text().strip()
    remarkable = RemarkableClient(device_token)
    remarkable.authenticate()
    return remarkable


def _load_state_for(root_id):
    state_dir = state_dir_for(Path(root_id))
    return load_state(state_dir), state_dir


def _cmd_sync_down(args: argparse.Namespace) -> int:
    remarkable = _authed_client(args)
    documents = _load_documents(
        remarkable, Path(args.manifest), args.refresh, args.limit, args.workers
    )
    drive, root_id = _make_drive_backend(args)
    state, state_dir = _load_state_for(root_id)
    failed = _run_down(remarkable, drive, root_id, documents, args, state)
    save_state(state, state_dir)
    return 1 if failed else 0


def _cmd_sync_up(args: argparse.Namespace) -> int:
    remarkable = _authed_client(args)
    # Deletion detection needs current device truth; always walk fresh for push.
    documents = _load_documents(remarkable, Path(args.manifest), True, args.limit, args.workers)
    drive, root_id = _make_drive_backend(args)
    state, state_dir = _load_state_for(root_id)
    failed = _run_up(remarkable, drive, root_id, documents, args, state)
    save_state(state, state_dir)
    return 1 if failed else 0


def _sync_once(remarkable, drive, root_id, args) -> int:
    documents = _load_documents(remarkable, Path(args.manifest), True, args.limit, args.workers)
    state, state_dir = _load_state_for(root_id)
    down_failed = _run_down(remarkable, drive, root_id, documents, args, state)
    up_failed = _run_up(remarkable, drive, root_id, documents, args, state)
    save_state(state, state_dir)  # the pull really ran, dry run or not
    return down_failed or up_failed


def _cmd_sync(args: argparse.Namespace) -> int:
    remarkable = _authed_client(args)
    drive, root_id = _make_drive_backend(args)
    return 1 if _sync_once(remarkable, drive, root_id, args) else 0


def _push_only(remarkable, drive, root_id, documents, args) -> None:
    """Push Drive changes using a cached device manifest — no fresh walk."""
    state, state_dir = _load_state_for(root_id)
    _run_up(remarkable, drive, root_id, documents, args, state)
    save_state(state, state_dir)


def _cmd_unblock(args: argparse.Namespace) -> int:
    """Clear deletion tombstones for the given Drive files so they push again."""
    from remarkable_sync.sync.drive_scan import _hash_file

    if args.use_api:
        raise SystemExit("unblock is filesystem-only; drop --use-api")
    drive, root_id = _make_drive_backend(args)
    state, state_dir = _load_state_for(root_id)
    root = Path(root_id)
    cleared = 0
    missing = 0
    for rel in args.paths:
        target = root / rel
        if target.is_file():
            files = [target]
        elif target.is_dir():
            files = [p for p in target.rglob("*") if p.is_file()]
        else:
            log.error("no such file or folder under Drive root: %s", rel)
            missing += 1
            continue
        for f in files:
            h = _hash_file(f)
            if h in state.tombstones:
                state.clear_tombstone(h)
                cleared += 1
                log.info("unblocked %s", f.relative_to(root).as_posix())
    if cleared:
        save_state(state, state_dir)
    log.info("cleared %d tombstone(s)", cleared)
    return 1 if missing else 0


def _cmd_doctor(args: argparse.Namespace) -> int:
    """Report device/state drift the sync cannot repair itself. Writes nothing."""
    import json as _json

    from remarkable_sync.sync.doctor import build_report, format_report, report_to_dict

    remarkable = _authed_client(args)
    # Always walk fresh: a stale manifest reports documents as missing and inflates
    # the orphan-pairing count, which is the opposite of useful in a diagnostic.
    documents = _load_documents(remarkable, Path(args.manifest), True, args.limit, args.workers)
    _drive, root_id = _make_drive_backend(args)
    state, _state_dir = _load_state_for(root_id)
    report = build_report(documents, state)
    if args.json:
        print(_json.dumps(report_to_dict(report), indent=2))
    else:
        print(format_report(report))
    return 0


def _cmd_watch(args: argparse.Namespace) -> int:
    remarkable = _authed_client(args)
    drive, root_id = _make_drive_backend(args)
    root = Path(root_id)
    poll = PollState()
    documents = None  # cached device manifest, valid while the device root hash is unchanged
    log.info("watching for changes every %ds (Ctrl-C to stop) ...", args.interval)
    try:
        while True:
            try:
                root_hash, _gen, _schema = remarkable.get_root()
                snap = snapshot_drive(root)
                device_changed = root_hash != poll.root_hash
                drive_changed = snap != poll.snapshot

                if device_changed or documents is None:
                    # Device moved (or first run): fresh walk, full two-way sync
                    # (this also pulls anything we just pushed, for backup).
                    log.info("device change -> full sync (walk + pull + push)")
                    documents = _load_documents(remarkable, Path(args.manifest), True,
                                                args.limit, args.workers)
                    state, state_dir = _load_state_for(root_id)
                    _run_down(remarkable, drive, root_id, documents, args, state)
                    _run_up(remarkable, drive, root_id, documents, args, state)
                    save_state(state, state_dir)  # the pull really ran
                    # Record the device state AFTER our own push, so it isn't seen
                    # as an external change next tick.
                    new_hash, _g, _s = remarkable.get_root()
                    poll = PollState(new_hash, snapshot_drive(root))
                elif drive_changed:
                    # Files still mid-write are not ready to push: uploading a
                    # partial payload is permanent, because the device API cannot
                    # replace one. Defer WITHOUT advancing the snapshot, so the
                    # change is still pending on the next tick.
                    settling = unsettled_rels(
                        snap, now=time.time(), settle=getattr(args, "settle", 0.0)
                    )
                    if settling:
                        log.info("drive change -> waiting for %d file(s) to settle: %s",
                                 len(settling), ", ".join(sorted(settling)[:5]))
                    else:
                        # Only Drive changed: push it up now using the cached device
                        # manifest (no walk). Keep the old root hash so that if the
                        # push changed the device, next tick walks to pull it for backup.
                        log.info("drive change -> push only (using cached device state)")
                        _push_only(remarkable, drive, root_id, documents, args)
                        poll = PollState(poll.root_hash, snapshot_drive(root))
                else:
                    log.debug("no changes")
            except KeyboardInterrupt:
                raise
            except Exception as exc:  # noqa: BLE001 - keep the watcher alive across errors
                log.warning("cycle error (%s); re-authenticating and retrying", exc)
                documents = None  # force a fresh walk after an error
                try:
                    remarkable.authenticate()  # session tokens expire (~24h)
                except Exception as auth_exc:  # noqa: BLE001
                    log.warning("re-auth failed: %s", auth_exc)
            _interruptible_sleep(args.interval)
    except KeyboardInterrupt:
        log.info("watch stopped")
    return 0


def _interruptible_sleep(seconds: float) -> None:
    import time as _time
    _time.sleep(seconds)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="remarkable-sync")
    parser.add_argument("-v", "--verbose", action="store_true", help="debug-level logging")
    sub = parser.add_subparsers(dest="command", required=True)

    p_reg = sub.add_parser("register", help="register a device with a one-time code")
    p_reg.add_argument("code", help="8-char one-time code from the reMarkable app")
    p_reg.add_argument("--device-token-file", default="device_token.secret")
    p_reg.set_defaults(func=_cmd_register)

    def add_common(p: argparse.ArgumentParser) -> None:
        p.add_argument("--device-token-file", default="device_token.secret")
        p.add_argument("--drive-folder", default="remarkable",
                       help="target folder name inside Drive (default: remarkable)")
        p.add_argument("--drive-path", default=None,
                       help="path to a mounted Google Drive dir (auto-detected if omitted)")
        p.add_argument("--use-api", action="store_true",
                       help="use the Google Drive API instead of a filesystem mount")
        p.add_argument("--client-secret", default="client_secret.json",
                       help="OAuth client secret JSON (only with --use-api)")
        p.add_argument("--drive-token", default="drive_token.json",
                       help="cached OAuth token path (only with --use-api)")
        p.add_argument("--manifest", default="manifest.json")
        p.add_argument("--refresh", action="store_true", help="re-walk instead of using cached manifest")
        p.add_argument("--limit", type=int, default=0, help="only walk/process first N documents")
        p.add_argument("--workers", type=int, default=8, help="parallel workers for the tree walk")
        p.add_argument("--download-workers", type=int, default=4,
                       help="parallel workers for downloading files (keep modest to avoid throttling)")

    def add_push_flags(p: argparse.ArgumentParser) -> None:
        p.add_argument("--dry-run", action="store_true", help="print planned pushes without writing (a pull in the same run still happens)")
        p.add_argument("--confirm", action="store_true", help="proceed with pushes from a cold/empty state")

    def add_render_flag(p: argparse.ArgumentParser) -> None:
        p.add_argument("--render-annotations", action="store_true",
                       help="render handwriting/highlights onto PDFs instead of the raw original")

    p_down = sub.add_parser("sync-down", help="mirror reMarkable originals to Drive (pull only)")
    add_common(p_down)
    add_render_flag(p_down)
    p_down.set_defaults(func=_cmd_sync_down)

    p_up = sub.add_parser("sync-up", help="push new Drive files to the reMarkable (push only)")
    add_common(p_up)
    add_push_flags(p_up)
    p_up.set_defaults(func=_cmd_sync_up)

    p_sync = sub.add_parser("sync", help="two-way: pull device->Drive, then push Drive->device")
    add_common(p_sync)
    add_push_flags(p_sync)
    add_render_flag(p_sync)
    p_sync.set_defaults(func=_cmd_sync)

    p_unblock = sub.add_parser(
        "unblock",
        help="clear deletion tombstones for Drive files/folders so they push again")
    p_unblock.add_argument("paths", nargs="+",
                           help="file or folder paths relative to the Drive target folder")
    p_unblock.add_argument("--drive-folder", default="remarkable",
                           help="target folder name inside Drive (default: remarkable)")
    p_unblock.add_argument("--drive-path", default=None,
                           help="path to a mounted Google Drive dir (auto-detected if omitted)")
    p_unblock.add_argument("--use-api", action="store_true", help=argparse.SUPPRESS)
    p_unblock.set_defaults(func=_cmd_unblock)

    p_doctor = sub.add_parser(
        "doctor",
        help="report duplicate device docs, empty payloads and pairing drift (read-only)")
    add_common(p_doctor)
    p_doctor.add_argument("--json", action="store_true", help="machine-readable output")
    p_doctor.set_defaults(func=_cmd_doctor)

    p_watch = sub.add_parser("watch", help="continuous live two-way sync on an interval")
    add_common(p_watch)
    add_push_flags(p_watch)
    add_render_flag(p_watch)
    p_watch.add_argument("--interval", type=float, default=30.0,
                         help="seconds between change checks (default: 30)")
    p_watch.add_argument("--settle", type=float, default=10.0,
                         help="wait until a changed file has been quiet this long before "
                              "pushing it, so files still being written aren't uploaded "
                              "half-finished (default: 10; 0 disables)")
    p_watch.set_defaults(func=_cmd_watch)

    args = parser.parse_args(argv)
    setup_logging(args.verbose)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
