from types import SimpleNamespace

from remarkable_sync.annotate.model import (
    build_annotated_doc,
    has_annotations,
    ordered_page_ids,
)


def test_ordered_page_ids_both_formats():
    assert ordered_page_ids({"pages": ["a", "b"]}) == ["a", "b"]
    assert ordered_page_ids({"cPages": {"pages": [{"id": "x"}, {"id": "y"}]}}) == ["x", "y"]


def _f(id_, hash_="h"):
    return SimpleNamespace(id=id_, hash=hash_)


def test_has_annotations():
    assert has_annotations([_f("d/p1.rm"), _f("d.pdf")]) is True
    assert has_annotations([_f("d.pdf"), _f("d.content")]) is False


def test_build_maps_rm_pages_to_pdf_pages_old_format():
    content = {"pages": ["p1", "p2", "p3"], "redirectionPageMap": [0, 1, 2]}
    files = [_f("doc.pdf", "hpdf"), _f("doc.content"),
             _f("doc/p1.rm", "h1"), _f("doc/p3.rm", "h3")]
    doc = build_annotated_doc("doc", files, content)
    assert doc.has_pdf and doc.pdf_hash == "hpdf"
    pages = {p.page_id: p for p in doc.rm_pages}
    assert pages["p1"].pdf_page_index == 0 and pages["p1"].rm_hash == "h1"
    assert pages["p3"].pdf_page_index == 2
    assert set(pages) == {"p1", "p3"}  # only annotated pages


def test_build_maps_rm_pages_via_cpages_new_format():
    # newer docs: cPages.pages, each with redir.value = the PDF page it annotates
    content = {"cPages": {"pages": [
        {"id": "p1", "redir": {"value": 0}},
        {"id": "p2", "redir": {"value": 33}},
        {"id": "p3", "redir": {"value": 100}},
    ]}}
    files = [_f("doc.pdf", "hpdf"), _f("doc/p2.rm", "h2"), _f("doc/p3.rm", "h3")]
    doc = build_annotated_doc("doc", files, content)
    pages = {p.page_id: p for p in doc.rm_pages}
    assert pages["p2"].pdf_page_index == 33
    assert pages["p3"].pdf_page_index == 100


def test_cpages_takes_precedence_but_empty_falls_back_to_flat():
    content = {"cPages": {"pages": []}, "pages": ["p1"], "redirectionPageMap": [5]}
    files = [_f("doc.pdf", "h"), _f("doc/p1.rm", "h1")]
    doc = build_annotated_doc("doc", files, content)
    assert doc.rm_pages[0].pdf_page_index == 5  # empty cPages -> old format
