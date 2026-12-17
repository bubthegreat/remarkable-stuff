"""CRC32C (Castagnoli polynomial), pure Python.

Google Cloud Storage — which backs the reMarkable blob store — validates
uploads against an ``x-goog-hash: crc32c=<base64>`` header. zlib's crc32 uses
a different polynomial, so the table is built here (reflected 0x1EDC6F41).
"""
from __future__ import annotations

import base64

_POLY = 0x82F63B78  # 0x1EDC6F41 bit-reflected

_TABLE = []
for _i in range(256):
    _crc = _i
    for _ in range(8):
        _crc = (_crc >> 1) ^ _POLY if _crc & 1 else _crc >> 1
    _TABLE.append(_crc)


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc = (crc >> 8) ^ _TABLE[(crc ^ byte) & 0xFF]
    return crc ^ 0xFFFFFFFF


def crc32c_b64(data: bytes) -> str:
    """Base64 of the big-endian checksum, the x-goog-hash wire form."""
    return base64.b64encode(crc32c(data).to_bytes(4, "big")).decode()
