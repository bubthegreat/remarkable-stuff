# tests/remarkable/test_crc32c.py
"""CRC32C (Castagnoli) — the checksum GCS validates via the x-goog-hash header."""
from remarkable_sync.remarkable.crc32c import crc32c, crc32c_b64


def test_known_vector():
    # RFC 3720 appendix B / GCS reference vector.
    assert crc32c(b"123456789") == 0xE3069283


def test_empty_input():
    assert crc32c(b"") == 0


def test_b64_is_big_endian_base64_of_the_checksum():
    # GCS expects base64(4-byte big-endian crc32c).
    assert crc32c_b64(b"123456789") == "4waSgw=="
