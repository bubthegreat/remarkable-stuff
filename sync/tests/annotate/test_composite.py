import json
from pathlib import Path

import fitz
import pytest

from remarkable_sync.annotate.composite import render_annotated_pdf, render_notebook
from remarkable_sync.annotate.model import AnnotatedDoc, RmPage
from remarkable_sync.annotate.transform import PageGeometry, rm_to_pdf

FIX = Path(__file__).parent.parent / "fixtures" / "annotation"
pytestmark = pytest.mark.skipif(not (FIX / "pg4.rm").exists(), reason="private fixtures absent")


def test_render_notebook_makes_a_page_per_entry():
    # no fixtures needed: three entries -> three notebook pages (blank ones ok)
    out, strokes = render_notebook([None, None, None])
    d = fitz.open("pdf", out)
    assert d.page_count == 3
    assert strokes == 0  # all blank


def test_transform_is_scale_and_center():
    geom = PageGeometry(612.0, 792.0)
    # x centred on the page, uniform 72/226 scale, y from top
    assert rm_to_pdf(0.0, 0.0, geom) == (306.0, 0.0)
    x, y = rm_to_pdf(226.0, 226.0, geom)
    assert round(x, 3) == round(306.0 + 72.0, 3) and round(y, 3) == 72.0


def test_render_annotated_pdf_adds_ink_to_the_right_page():
    original = (FIX / "doc.pdf").read_bytes()
    content = json.loads((FIX / "doc.content").read_text())
    doc = AnnotatedDoc("doc", True, "hpdf", content, [RmPage("pg4", "h4", 4)])
    rm_map = {"h4": (FIX / "pg4.rm").read_bytes()}

    out = render_annotated_pdf(original, doc, rm_map.get)

    rendered = fitz.open("pdf", out)
    base = fitz.open("pdf", original)
    assert rendered.page_count == base.page_count
    # the annotated page gained vector drawings; an un-annotated page did not
    assert len(rendered[4].get_drawings()) > len(base[4].get_drawings())
    assert len(rendered[0].get_drawings()) == len(base[0].get_drawings())
