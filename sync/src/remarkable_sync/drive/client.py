"""Google Drive access for the sync tool.

Uses google-api-python-client with an installed-app (Desktop) OAuth flow. The
first run opens a browser for consent and caches a refresh token; later runs
(and the eventual k8s job, fed from AWS Secrets Manager) reuse it silently.
"""

from __future__ import annotations

import io
from pathlib import Path

from google.auth.transport.requests import Request
from google.oauth2.credentials import Credentials
from google_auth_oauthlib.flow import InstalledAppFlow
from googleapiclient.discovery import build
from googleapiclient.http import MediaIoBaseUpload

SCOPES = ["https://www.googleapis.com/auth/drive"]
FOLDER_MIME = "application/vnd.google-apps.folder"

MIME_BY_EXT = {
    "pdf": "application/pdf",
    "epub": "application/epub+zip",
}


def load_credentials(client_secret_path: Path, token_path: Path) -> Credentials:
    """Load cached OAuth credentials, refreshing or running consent as needed."""
    creds: Credentials | None = None
    if token_path.exists():
        creds = Credentials.from_authorized_user_file(str(token_path), SCOPES)
    if creds and creds.valid:
        return creds
    if creds and creds.expired and creds.refresh_token:
        creds.refresh(Request())
    else:
        flow = InstalledAppFlow.from_client_secrets_file(str(client_secret_path), SCOPES)
        creds = flow.run_local_server(port=0)
    token_path.write_text(creds.to_json())
    return creds


def _escape(value: str) -> str:
    """Escape a string for a Drive query literal."""
    return value.replace("\\", "\\\\").replace("'", "\\'")


class DriveClient:
    """Thin wrapper over the Drive v3 API with idempotent folder/file helpers."""

    def __init__(self, credentials: Credentials):
        self._service = build("drive", "v3", credentials=credentials)
        # cache (parent_id, name) -> folder id, and full-path -> folder id
        self._folder_cache: dict[tuple[str, str], str] = {}

    def find_child(self, name: str, parent_id: str, *, mime_type: str | None = None) -> str | None:
        """Return the id of a direct child by name, or None. Ignores trashed items."""
        query = (
            f"name = '{_escape(name)}' and '{parent_id}' in parents and trashed = false"
        )
        if mime_type == FOLDER_MIME:
            query += f" and mimeType = '{FOLDER_MIME}'"
        resp = (
            self._service.files()
            .list(q=query, fields="files(id, name)", pageSize=1)
            .execute()
        )
        files = resp.get("files", [])
        return files[0]["id"] if files else None

    def exists(self, name: str, parent_id: str) -> bool:
        """True if a non-trashed child with this name exists under parent."""
        return self.find_child(name, parent_id) is not None

    def ensure_folder(self, name: str, parent_id: str) -> str:
        """Create a folder under parent if absent; return its id. Idempotent."""
        cache_key = (parent_id, name)
        if cache_key in self._folder_cache:
            return self._folder_cache[cache_key]
        existing = self.find_child(name, parent_id, mime_type=FOLDER_MIME)
        if existing:
            self._folder_cache[cache_key] = existing
            return existing
        created = (
            self._service.files()
            .create(
                body={"name": name, "mimeType": FOLDER_MIME, "parents": [parent_id]},
                fields="id",
            )
            .execute()
        )
        folder_id = created["id"]
        self._folder_cache[cache_key] = folder_id
        return folder_id

    def ensure_folder_path(self, path: str, root_id: str) -> str:
        """Ensure a nested folder path (``a/b/c``) exists under root; return leaf id."""
        current = root_id
        for part in [p for p in path.split("/") if p]:
            current = self.ensure_folder(part, current)
        return current

    def upload_bytes(
        self, name: str, parent_id: str, data: bytes, mime_type: str, *, skip_existing: bool = True
    ) -> tuple[str, bool]:
        """Upload bytes as a file under parent.

        Returns ``(file_id, uploaded)``. When ``skip_existing`` and a same-named
        child already exists, returns its id with ``uploaded=False`` (makes bulk
        runs resumable and re-runnable without duplicating files).
        """
        if skip_existing:
            existing = self.find_child(name, parent_id)
            if existing:
                return existing, False
        media = MediaIoBaseUpload(io.BytesIO(data), mimetype=mime_type, resumable=True)
        created = (
            self._service.files()
            .create(
                body={"name": name, "parents": [parent_id]},
                media_body=media,
                fields="id",
            )
            .execute()
        )
        return created["id"], True
