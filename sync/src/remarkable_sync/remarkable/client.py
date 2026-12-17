"""HTTP client for the reMarkable cloud sync protocol.

Endpoints and the two-token auth flow are documented in the project's
remarkable-cloud-sync-api reference and tracked against the actively maintained
erikbrinkman/rmapi-js. Hosts are overridable by env var so a future region
change (or a test double) doesn't require a code change.
"""

from __future__ import annotations

import base64
import hashlib
import json
import logging
import os
import time
import uuid

import requests

from .crc32c import crc32c_b64
from .index import Entry, hash_entries, parse_index, serialize_index

log = logging.getLogger(__name__)

AUTH_HOST = os.environ.get(
    "REMARKABLE_AUTH_HOST", "https://webapp-prod.cloud.remarkable.engineering"
)
RAW_HOST = os.environ.get("REMARKABLE_RAW_HOST", "https://eu.tectonic.remarkable.com")
UPLOAD_HOST = os.environ.get("REMARKABLE_UPLOAD_HOST", "https://internal.cloud.remarkable.com")

MIME_PDF = "application/pdf"
MIME_EPUB = "application/epub+zip"
MIME_FOLDER = "folder"

_DEVICE_DESC = "desktop-linux"
_TIMEOUT = 60
_MAX_BACKOFF = 30


def _retry_after_seconds(resp: requests.Response) -> float | None:
    """Parse a Retry-After header (delta-seconds form) into a float, if present."""
    value = resp.headers.get("Retry-After")
    if not value:
        return None
    try:
        return float(value)
    except ValueError:
        return None


class AuthError(RuntimeError):
    """Raised when device registration or session-token exchange fails."""


class RootGenerationError(RuntimeError):
    """A root swap lost the generation race; refetch the root and retry."""


def register_device(code: str, *, device_desc: str = _DEVICE_DESC) -> str:
    """Exchange an 8-char one-time code for a permanent device token.

    The user gets the code from the reMarkable desktop/mobile app. The returned
    token never expires; persist it (e.g. AWS Secrets Manager) and reuse it.
    """
    resp = requests.post(
        f"{AUTH_HOST}/token/json/2/device/new",
        json={"code": code, "deviceDesc": device_desc, "deviceID": str(uuid.uuid4())},
        timeout=_TIMEOUT,
    )
    if not resp.ok:
        raise AuthError(f"device registration failed ({resp.status_code}): {resp.text[:200]}")
    return resp.text


class RemarkableClient:
    """Read access to a reMarkable cloud account.

    Construct with a device token, call :meth:`authenticate` to mint a session
    token, then use the ``get_*`` methods. Satisfies the tree walker's client
    protocol.
    """

    def __init__(self, device_token: str, *, session: requests.Session | None = None):
        self._device_token = device_token
        self._session_token: str | None = None
        self._http = session or requests.Session()

    def authenticate(self) -> None:
        log.info("authenticating with reMarkable cloud ...")
        resp = self._http.post(
            f"{AUTH_HOST}/token/json/2/user/new",
            headers={"Authorization": f"Bearer {self._device_token}"},
            timeout=_TIMEOUT,
        )
        if not resp.ok:
            raise AuthError(
                f"session token exchange failed ({resp.status_code}): {resp.text[:200]}"
            )
        self._session_token = resp.text
        log.info("authenticated; session token acquired")

    def _auth_headers(self, extra: dict | None = None) -> dict:
        if self._session_token is None:
            raise AuthError("not authenticated; call authenticate() first")
        headers = {"Authorization": f"Bearer {self._session_token}"}
        if extra:
            headers.update(extra)
        return headers

    def get_root(self) -> tuple[str, int, int]:
        resp = self._http.get(
            f"{RAW_HOST}/sync/v4/root", headers=self._auth_headers(), timeout=_TIMEOUT
        )
        resp.raise_for_status()
        data = resp.json()
        return data["hash"], data["generation"], data["schemaVersion"]

    def get_blob(self, name: str, blob_hash: str, *, retries: int = 5) -> bytes:
        """Fetch a blob by hash. `name` is the required `rm-filename` header.

        Honors HTTP 429 by waiting the server's ``Retry-After`` (or a capped
        exponential backoff), and retries transient network errors, so parallel
        downloads back off instead of hammering a throttling server.
        """
        last_exc: Exception | None = None
        for attempt in range(retries):
            try:
                resp = self._http.get(
                    f"{RAW_HOST}/sync/v3/files/{blob_hash}",
                    headers=self._auth_headers({"rm-filename": name}),
                    timeout=_TIMEOUT,
                )
                if resp.status_code == 429:
                    wait = _retry_after_seconds(resp) or min(2**attempt, _MAX_BACKOFF)
                    log.warning("rate limited (429) on %s; backing off %.1fs", name, wait)
                    time.sleep(wait)
                    continue
                resp.raise_for_status()
                return resp.content
            except requests.RequestException as exc:
                last_exc = exc
                if attempt < retries - 1:
                    time.sleep(min(2**attempt, _MAX_BACKOFF))
        raise last_exc if last_exc else RuntimeError(f"exhausted retries fetching {name}")

    def get_index(self, name: str, blob_hash: str) -> list[Entry]:
        return parse_index(self.get_blob(name, blob_hash))

    def get_json(self, name: str, blob_hash: str) -> dict:
        import json

        return json.loads(self.get_blob(name, blob_hash))

    def download_original(self, document) -> bytes:
        """Download a document's original pdf/epub bytes.

        Raises ValueError for documents with no downloadable original
        (native notebooks).
        """
        if not document.has_original:
            raise ValueError(f"document {document.id} has no downloadable original")
        return self.get_blob(document.payload_name, document.payload_hash)

    def upload_file(self, visible_name: str, data: bytes, mime: str, *,
                    parent: str = "", retries: int = 5) -> tuple[str, str]:
        """Create a document/folder via the server-side ingest endpoint.

        The server performs all hash-tree bookkeeping; `rm-meta.parent` places the
        item directly in a folder (validated live). Returns (doc_id, doc_hash).

        This call always *creates*: the endpoint assigns a fresh docID and there is
        no replace-payload, delete, or move counterpart in the API. That makes it
        non-idempotent, which drives two rules here — an empty body is refused
        outright (it would create a permanently payload-less document), and only
        failures that provably never reached the server are retried.
        """
        if not data and mime != MIME_FOLDER:
            raise ValueError(f"refusing to upload an empty payload for {visible_name!r}")
        meta = base64.b64encode(
            json.dumps({"file_name": visible_name, "parent": parent}).encode()
        ).decode()
        headers = self._auth_headers({
            "Content-Type": mime, "rm-meta": meta, "rm-source": "RoR-Browser",
        })
        last_exc: Exception | None = None
        for attempt in range(retries):
            try:
                resp = self._http.post(
                    f"{UPLOAD_HOST}/doc/v2/files", headers=headers, data=data, timeout=_TIMEOUT,
                )
                if resp.status_code == 429:
                    wait = _retry_after_seconds(resp) or min(2**attempt, _MAX_BACKOFF)
                    log.warning("rate limited (429) uploading %s; backing off %.1fs", visible_name, wait)
                    time.sleep(wait)
                    continue
                # Deliberately outside the retry guard below: a 5xx or 4xx means the
                # request was received, and the server may have ingested the body
                # before failing. Re-POSTing would create a second document.
                resp.raise_for_status()
                body = resp.json()
                return body["docID"], body["hash"]
            except (requests.ConnectionError, requests.ConnectTimeout) as exc:
                # The connection never completed, so nothing can have been ingested;
                # re-sending is safe. Note ConnectTimeout subclasses both
                # ConnectionError and Timeout, and is caught here on purpose, while a
                # ReadTimeout (request sent, response lost) is left to propagate.
                last_exc = exc
                if attempt < retries - 1:
                    time.sleep(min(2**attempt, _MAX_BACKOFF))
        raise last_exc if last_exc else RuntimeError(f"upload failed for {visible_name}")

    def create_folder(self, name: str, *, parent: str = "") -> str:
        doc_id, _hash = self.upload_file(name, b"", MIME_FOLDER, parent=parent)
        return doc_id

    def put_blob(self, name: str, data: bytes, *, blob_hash: str | None = None,
                 retries: int = 5) -> str:
        """Write one blob to the content-addressed store; returns its address.

        Leaf blobs live at sha256(bytes); index blobs live at the collection
        hash of their entries, which the caller passes as `blob_hash`. The
        store is content-addressed, so a re-PUT of the same bytes is harmless
        and every failure may be retried.
        """
        if blob_hash is None:
            blob_hash = hashlib.sha256(data).hexdigest()
        headers = self._auth_headers({
            "rm-filename": name,
            "x-goog-hash": f"crc32c={crc32c_b64(data)}",
        })
        last_exc: Exception | None = None
        for attempt in range(retries):
            try:
                resp = self._http.put(
                    f"{RAW_HOST}/sync/v3/files/{blob_hash}",
                    headers=headers, data=data, timeout=_TIMEOUT,
                )
                if resp.status_code == 429:
                    wait = _retry_after_seconds(resp) or min(2**attempt, _MAX_BACKOFF)
                    log.warning("rate limited (429) writing %s; backing off %.1fs", name, wait)
                    time.sleep(wait)
                    continue
                resp.raise_for_status()
                return blob_hash
            except requests.RequestException as exc:
                last_exc = exc
                if attempt < retries - 1:
                    time.sleep(min(2**attempt, _MAX_BACKOFF))
        raise last_exc if last_exc else RuntimeError(f"exhausted retries writing {name}")

    def put_root(self, root_hash: str, generation: int, *,
                 broadcast: bool = True) -> tuple[str, int]:
        """Swap the account root to `root_hash`, guarded by `generation`.

        `broadcast` tells the cloud to notify the device/apps to re-sync.
        Raises RootGenerationError if another writer advanced the root first.
        """
        resp = self._http.put(
            f"{RAW_HOST}/sync/v3/root",
            headers=self._auth_headers(),
            json={"hash": root_hash, "generation": generation, "broadcast": broadcast},
            timeout=_TIMEOUT,
        )
        if resp.status_code in (400, 409, 412) and "precondition" in (resp.text or ""):
            raise RootGenerationError(f"root moved past generation {generation}")
        resp.raise_for_status()
        body = resp.json()
        return body["hash"], body["generation"]

    def trash_document(self, doc_id: str, *, max_attempts: int = 3) -> bool:
        """Move a document to the device trash (recoverable from the tablet UI).

        Rewrites the doc's `.metadata` blob with ``parent: "trash"``, then the
        doc index and root index above it, and swaps the root under generation
        protection. Returns True once the doc is in trash (including when it
        already was) and False when the doc is not in the root index at all.
        """
        for attempt in range(max_attempts):
            root_hash, generation, _schema = self.get_root()
            root_entries = self.get_index("root.docSchema", root_hash)
            doc_entry = next((e for e in root_entries if e.id == doc_id), None)
            if doc_entry is None:
                log.warning("trash: doc %s not in root index; nothing to do", doc_id)
                return False
            doc_entries = self.get_index(f"{doc_id}.docSchema", doc_entry.hash)
            meta_name = f"{doc_id}.metadata"
            meta_entry = next((e for e in doc_entries if e.id == meta_name), None)
            if meta_entry is None:
                raise RuntimeError(f"doc {doc_id} has no metadata blob")
            meta = json.loads(self.get_blob(meta_name, meta_entry.hash))
            if meta.get("parent") == "trash":
                return True
            meta["parent"] = "trash"
            meta["lastModified"] = str(int(time.time() * 1000))
            meta["version"] = int(meta.get("version", 0)) + 1
            meta_blob = json.dumps(meta, indent=4, sort_keys=True).encode()
            new_meta_hash = self.put_blob(meta_name, meta_blob)
            new_doc_entries = [
                Entry(new_meta_hash, e.type, e.id, e.subfiles, len(meta_blob))
                if e.id == meta_name else e
                for e in doc_entries
            ]
            new_doc_hash = hash_entries(new_doc_entries)
            self.put_blob(f"{doc_id}.docSchema", serialize_index(new_doc_entries),
                          blob_hash=new_doc_hash)
            new_root_entries = [
                Entry(new_doc_hash, e.type, e.id, len(new_doc_entries),
                      sum(c.size for c in new_doc_entries))
                if e.id == doc_id else e
                for e in root_entries
            ]
            new_root_hash = hash_entries(new_root_entries)
            self.put_blob("root.docSchema", serialize_index(new_root_entries),
                          blob_hash=new_root_hash)
            try:
                self.put_root(new_root_hash, generation)
                log.info("trashed device doc %s", doc_id)
                return True
            except RootGenerationError:
                log.warning("root generation conflict trashing %s; retrying (%d/%d)",
                            doc_id, attempt + 1, max_attempts)
                time.sleep(min(2**attempt, _MAX_BACKOFF))
        raise RootGenerationError(
            f"gave up trashing {doc_id} after {max_attempts} generation conflicts"
        )
