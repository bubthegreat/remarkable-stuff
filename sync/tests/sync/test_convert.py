import io
import zipfile

from PIL import Image

from remarkable_sync.sync.convert import (
    PUSH_SOURCE_EXTS,
    convert_for_push,
    image_to_pdf,
    markdown_to_epub,
)


def _png_bytes():
    buf = io.BytesIO()
    Image.new("RGB", (10, 10), "white").save(buf, "PNG")
    return buf.getvalue()


def test_image_to_pdf_produces_pdf():
    out = image_to_pdf(_png_bytes())
    assert out[:5] == b"%PDF-"


def test_markdown_to_epub_produces_epub_zip():
    out = markdown_to_epub("# Hello\n\nsome text", title="Note")
    assert out[:2] == b"PK"  # zip magic
    with zipfile.ZipFile(io.BytesIO(out)) as zf:
        assert zf.read("mimetype") == b"application/epub+zip"


def test_convert_for_push_pdf_passthrough(tmp_path):
    p = tmp_path / "a.pdf"
    p.write_bytes(b"%PDF-data")
    conv = convert_for_push(p, "a.pdf")
    assert conv.data == b"%PDF-data"
    assert conv.mime == "application/pdf"
    assert conv.visible_name == "a"


def test_convert_for_push_epub_passthrough(tmp_path):
    p = tmp_path / "b.epub"
    p.write_bytes(b"PKzipdata")
    conv = convert_for_push(p, "b.epub")
    assert conv.data == b"PKzipdata"
    assert conv.mime == "application/epub+zip"


def test_convert_for_push_markdown_becomes_epub(tmp_path):
    p = tmp_path / "notes.md"
    p.write_text("# Title\n\nbody")
    conv = convert_for_push(p, "notes.md")
    assert conv.mime == "application/epub+zip"
    assert conv.visible_name == "notes"
    assert conv.data[:2] == b"PK"


def test_convert_for_push_image_becomes_pdf(tmp_path):
    p = tmp_path / "shot.png"
    p.write_bytes(_png_bytes())
    conv = convert_for_push(p, "shot.png")
    assert conv.mime == "application/pdf"
    assert conv.visible_name == "shot"
    assert conv.data[:5] == b"%PDF-"


def test_push_source_exts_includes_new_types():
    assert {".pdf", ".epub", ".md", ".markdown", ".png", ".jpg", ".jpeg"} <= PUSH_SOURCE_EXTS
