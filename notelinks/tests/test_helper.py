"""Runs the real helper (the build for this computer) on small libraries made here."""
import json
import os
import subprocess
import time
from pathlib import Path

import pymupdf
import pytest

HELPER = Path(__file__).parent.parent / "build" / "notelinks-host"
UNIT = 72 / 226
DOC = "22222222-2222-4333-8444-555555555555"
PHRASE = "Nicene creed"


def page_id(n):
    return f"a{n}a0a0a0-aaaa-4aaa-8aaa-aaaaaaaaaaaa"


def make_pdf(path, pages=3, width=445, height=594, change=None, **save):
    pdf = pymupdf.open()
    for n in range(pages):
        page = pdf.new_page(width=width, height=height)
        page.insert_text((90, 130), f"Page {n + 1}. They agreed on the {PHRASE} here.", fontsize=9.5)
    if change:
        change(pdf)
    pdf.save(path, **save)


def content(version, redirs):
    """A .content file whose pages show the given PDF pages; -1 is an added notebook page."""
    ids = [page_id(n) for n in range(len(redirs))]
    if version == 1:
        return {"formatVersion": 1, "pages": ids, "redirectionPageMap": redirs, "pageCount": len(ids)}
    pages = [{"id": i, **({"redir": {"timestamp": "1:2", "value": r}} if r >= 0 else {"template": {"value": "Blank"}})} for i, r in zip(ids, redirs)]
    return {"formatVersion": 2, "cPages": {"pages": pages}, "pageCount": len(ids)}


class Tablet:
    def __init__(self, root):
        self.library, self.store, self.request = root / "library", root / "store", root / "request"
        self.library.mkdir()
        self.pdf = self.library / f"{DOC}.pdf"
        self.original = self.store / "originals" / f"{DOC}.pdf"

    def describe(self, version, redirs):
        (self.library / f"{DOC}.content").write_text(json.dumps(content(version, redirs)))

    def scene_rect(self, pdf_page, phrase=PHRASE):
        page = pymupdf.open(self.pdf)[pdf_page]
        r, middle = page.search_for(phrase)[0], page.rect.width / 2
        return (r.x0 - middle) / UNIT, r.y0 / UNIT, r.width / UNIT, r.height / UNIT

    def add(self, page=0, rect=None, phrase=PHRASE, doc=DOC, pdf_page=None):
        rect = rect or self.scene_rect(page if pdf_page is None else pdf_page)
        lines = rect if isinstance(rect, list) else [rect]           # one area for each line of the phrase
        areas = ";".join(" ".join(map(str, r)) for r in lines)
        self.request.write_text("\n".join(["17", doc, page_id(page), areas, phrase]) + "\n")
        out = subprocess.run([HELPER, "add", self.library, self.store, self.request], capture_output=True, text=True)
        return out.stdout.strip()

    def ask(self, *lines):
        self.request.write_text("\n".join(["17", DOC, *lines]) + "\n")
        return subprocess.run([HELPER, "add", self.library, self.store, self.request], capture_output=True, text=True).stdout.strip()

    def links(self, n):
        return [(l["page"], l["from"]) for l in pymupdf.open(self.pdf)[n].get_links() if l["kind"] == pymupdf.LINK_GOTO]


@pytest.fixture
def tablet(tmp_path):
    t = Tablet(tmp_path)
    make_pdf(t.pdf)
    t.describe(1, [0, 1, 2])
    return t


@pytest.mark.parametrize("version", [1, 2])
def test_note_page_with_links_both_ways(tablet, version):
    tablet.describe(version, [0, 1, 2])
    assert tablet.add(page=1) == "17 ok"
    pdf = pymupdf.open(tablet.pdf)
    assert pdf.page_count == 4 and not pdf.is_repaired
    [(target, area)] = tablet.links(1)
    assert target == 3 and area.contains(pdf[1].search_for(PHRASE)[0])
    assert area.width < pdf[1].search_for(PHRASE)[0].width + 5
    [(target, area)] = tablet.links(3)
    assert target == 1 and area.contains(pdf[3].search_for(f"< p. 2: {PHRASE}")[0])
    assert (round(pdf[3].rect.width, 1), round(pdf[3].rect.height, 1)) == (516.1, 688.1)
    assert tablet.links(0) == tablet.links(2) == []


def test_note_page_is_engineering_paper(tablet):
    assert tablet.add() == "17 ok"
    page = pymupdf.open(tablet.pdf)[3]
    pix = page.get_pixmap(matrix=pymupdf.Matrix(1 / UNIT, 1 / UNIT), colorspace=pymupdf.csGRAY)      # as on the screen
    assert (pix.width, pix.height) == (1620, 2160)
    row = [pix.pixel(x, 1100)[0] for x in range(1620)]        # between two lines: only the upright ones cross it
    lines = [x for x in range(1, 1620) if row[x] < 250 and row[x - 1] >= 250]
    assert lines == [x - (x % 225 == 0) for x in range(45, 1620, 45)]         # small squares, evenly spaced
    assert min(row[224:226]) < min(row[44:46]) and min(row) > 100             # every fifth is stronger; none hides ink
    column = [pix.pixel(700, y)[0] for y in range(2160)]
    assert sum(column[y] < 250 and column[y - 1] >= 250 for y in range(1, 2160)) == 47


@pytest.mark.parametrize("version", [1, 2])
def test_page_numbers_follow_added_notebook_pages(tablet, version):
    tablet.describe(version, [0, -1, 1, 2])
    assert tablet.add(page=2, pdf_page=1) == "17 ok"
    assert [t for t, _ in tablet.links(1)] == [3] and tablet.links(2) == []


def test_several_notes_and_the_first_original_is_kept(tablet):
    plain = tablet.pdf.read_bytes()
    for n in (0, 0, 2):
        assert tablet.add(page=n) == "17 ok"
    assert tablet.original.read_bytes() == plain
    assert tablet.pdf.read_bytes().startswith(plain)          # only ever appended to
    assert [t for t, _ in tablet.links(0)] == [3, 4] and [t for t, _ in tablet.links(2)] == [5]
    assert [tablet.links(n)[0][0] for n in (3, 4, 5)] == [0, 0, 2]


@pytest.mark.parametrize("save", [{"use_objstms": 1}, {"garbage": 4, "deflate": True}, {"linear": False, "pretty": True}])
def test_other_ways_pdfs_are_written(tablet, save):
    make_pdf(tablet.pdf, **save)
    assert tablet.add() == "17 ok" and [t for t, _ in tablet.links(0)] == [3]


def test_existing_links_and_contents_survive(tablet):
    def change(pdf):
        pdf[0].insert_link({"kind": pymupdf.LINK_GOTO, "page": 2, "from": pymupdf.Rect(50, 300, 99, 320), "to": pymupdf.Point(0, 0)})
        pdf.set_toc([[1, "One", 1], [1, "Three", 3]])
    make_pdf(tablet.pdf, change=change)
    assert tablet.add() == "17 ok"
    assert sorted(t for t, _ in tablet.links(0)) == [2, 3]
    assert [t[1] for t in pymupdf.open(tablet.pdf).get_toc()] == ["One", "Three"]


@pytest.mark.parametrize("rotation", [0, 90, 180, 270])
def test_rotated_pages(tablet, rotation):
    make_pdf(tablet.pdf, change=lambda pdf: [p.set_rotation(rotation) for p in pdf])
    page = pymupdf.open(tablet.pdf)[0]
    seen = page.search_for(PHRASE)[0] * page.rotation_matrix    # where it is on the screen
    middle = page.rect.width / 2
    assert tablet.add(rect=((seen.x0 - middle) / UNIT, seen.y0 / UNIT, seen.width / UNIT, seen.height / UNIT)) == "17 ok"
    page = pymupdf.open(tablet.pdf)[0]
    link = fitz_rect(page.get_links()[0]["from"])
    assert link.contains(page.search_for(PHRASE)[0]) or link.contains(seen), (link, seen)


def fitz_rect(r):
    return pymupdf.Rect(r) + (-0.1, -0.1, 0.1, 0.1)


def test_cropped_page(tablet):
    make_pdf(tablet.pdf, change=lambda pdf: pdf[0].set_cropbox(pymupdf.Rect(60, 80, 400, 500)))
    assert tablet.add() == "17 ok"
    page = pymupdf.open(tablet.pdf)[0]
    assert fitz_rect(page.get_links()[0]["from"]).contains(page.search_for(PHRASE)[0])


@pytest.mark.parametrize("phrase", ["Ἐν ἀρχῇ ἦν ὁ λόγος", "Никейский символ веры", "naïve “quotes” — ok", "x" * 900, "", "(un)balanced \\ ) ("])
def test_any_phrase(tablet, phrase):
    rect = tablet.scene_rect(0)
    assert tablet.add(phrase=phrase, rect=rect) == "17 ok"
    text = pymupdf.open(tablet.pdf)[3].get_text().strip()
    assert text.startswith("< p. 1:") and phrase[:8] in text
    assert "�" not in text


def refused(tablet, **request):
    before, stat = tablet.pdf.read_bytes(), os.stat(tablet.pdf)
    answer = tablet.add(**request)
    assert answer.startswith("17 error ") and tablet.pdf.read_bytes() == before and os.stat(tablet.pdf).st_ino == stat.st_ino
    assert not (tablet.store / "work.pdf").exists()
    return answer


RECT = (-100, 350, 150, 40)


def test_refusals_leave_the_pdf_alone(tablet):
    assert "not in the document" in refused(tablet, page=7, rect=RECT)
    assert "outside the page" in refused(tablet, rect=(9000, 350, 10, 10))
    tablet.describe(1, [0, 1, 2, -1])
    assert "not a PDF page" in refused(tablet, page=3, rect=RECT)
    tablet.describe(1, [0, 1, 2, 8])
    assert "not in the PDF" in refused(tablet, page=3, rect=RECT)
    (tablet.library / f"{DOC}.content").write_text("{ not json")
    refused(tablet, rect=RECT)


def test_protected_pdf_is_refused(tablet):
    for user in ("secret", ""):
        make_pdf(tablet.pdf, encryption=pymupdf.PDF_ENCRYPT_AES_256, owner_pw="owner", user_pw=user)
        assert "protected" in refused(tablet, rect=RECT)


def test_garbage_is_refused(tablet):
    tablet.pdf.write_bytes(b"not a pdf at all")
    refused(tablet, rect=RECT)


def test_damaged_but_readable_pdf_works(tablet):
    data = tablet.pdf.read_bytes()
    tablet.pdf.write_bytes(data[: data.rindex(b"startxref")] + b"startxref\n99999999\n%%EOF\n")
    assert tablet.add(rect=RECT) == "17 ok"
    assert tablet.original.read_bytes() != data


@pytest.mark.parametrize("doc", ["../../etc/passwd", "a/b", "", "x y"])
def test_document_ids_cannot_leave_the_library(tablet, doc):
    assert tablet.add(doc=doc, rect=RECT) == "17 error bad request"


def test_serve_answers_requests(tablet, tmp_path):
    run = tmp_path / "run"
    server = subprocess.Popen([HELPER, "serve", tablet.library, tablet.store, run], stderr=subprocess.PIPE, text=True)
    try:
        assert "waiting" in server.stderr.readline()
        rect = " ".join(map(str, tablet.scene_rect(0)))
        for n in ("101", "102"):
            (run / "request").write_text(f"{n}\n{DOC}\n{page_id(0)}\n{rect}\n{PHRASE}\n")
            for _ in range(100):
                if (run / "result").exists() and (run / "result").read_text() == f"{n} ok\n":
                    break
                time.sleep(0.05)
            else:
                pytest.fail("no answer")
        assert [t for t, _ in tablet.links(0)] == [3, 4]
    finally:
        server.kill()


def colours(page, area):
    """Share of dark, blue and white pixels in an area of the drawn page."""
    pix = page.get_pixmap(clip=area, matrix=pymupdf.Matrix(6, 6), alpha=False)
    px = [pix.pixel(x, y) for x in range(pix.width) for y in range(pix.height)]
    def share(test): return sum(map(test, px)) / len(px)
    return share(lambda c: c[2] < 90), share(lambda c: c[0] < 90 and c[2] > 200), share(lambda c: min(c) > 240)


@pytest.mark.parametrize("rotation", [0, 90, 180, 270])
def test_phrase_looks_like_a_hyperlink(tablet, rotation):
    make_pdf(tablet.pdf, change=lambda pdf: [p.set_rotation(rotation) for p in pdf])
    page = pymupdf.open(tablet.pdf)[0]
    phrase = page.search_for(PHRASE)[0]
    seen, middle = phrase * page.rotation_matrix, page.rect.width / 2
    assert tablet.add(rect=((seen.x0 - middle) / UNIT, seen.y0 / UNIT, seen.width / UNIT, seen.height / UNIT)) == "17 ok"
    page = pymupdf.open(tablet.pdf)[0]
    dark, blue, white = colours(page, seen)
    assert dark < 0.001 and blue > 0.1 and white > 0.5        # the letters turned blue, the paper stayed white
    x0, y0, x1, y1 = seen
    assert colours(page, pymupdf.Rect(x0 + 1, y1 - 0.5, x1 - 1, y1 - 0.2))[1] > 0.95     # underline, at the bottom as seen
    if rotation in (0, 180):                                  # else the letters themselves reach the top edge
        assert colours(page, pymupdf.Rect(x0 + 1, y0 + 0.1, x1 - 1, y0 + 0.6))[1] < 0.05     # no box
    assert PHRASE in page.get_text()


def test_phrase_over_several_lines(tablet):
    def two_lines(pdf):
        pdf[0].insert_text((300, 300), "a longer phrase that", fontsize=9.5)
        pdf[0].insert_text((90, 314), "runs on. But not this", fontsize=9.5)
    make_pdf(tablet.pdf, change=two_lines)
    rects = [tablet.scene_rect(0, "phrase that"), tablet.scene_rect(0, "runs on.")]
    assert tablet.add(rect=rects, phrase="phrase that runs on.") == "17 ok"
    page = pymupdf.open(tablet.pdf)[0]
    links = [area for target, area in tablet.links(0) if target == 3]
    assert len(links) == 2
    for words in ("phrase that", "runs on."):
        assert any(link.contains(page.search_for(words)[0]) for link in links)
        assert colours(page, page.search_for(words)[0])[0] < 0.001
    for words in ("a longer", "But not this"):
        assert not any(link.intersects(page.search_for(words)[0] + (2, 2, -4, -2)) for link in links)
        assert colours(page, page.search_for(words)[0] + (0, 0, -3, 0))[1] < 0.01


def test_an_earlier_mark_survives_the_next_note(tablet):
    assert tablet.add(page=0) == "17 ok"
    first = pymupdf.open(tablet.pdf)[0].get_pixmap().samples
    assert tablet.add(page=1) == "17 ok"
    assert pymupdf.open(tablet.pdf)[0].get_pixmap().samples == first


@pytest.mark.parametrize("areas", ["", "1 2 3", "1 2 0 5", "1 2 3 4;", "1 2 3 4;5 6", "1 2 3 4 5", "x", ";".join(["1 2 3 4"] * 200)])
def test_bad_areas_are_refused(tablet, areas):
    before = tablet.pdf.read_bytes()
    tablet.request.write_text("\n".join(["17", DOC, page_id(0), areas, PHRASE]) + "\n")
    out = subprocess.run([HELPER, "add", tablet.library, tablet.store, tablet.request], capture_output=True, text=True).stdout
    assert out.strip() == "17 error bad request" and tablet.pdf.read_bytes() == before


def test_ebook(tablet):
    """An e-book's .pdf is the reader's own rendering; the .epub next to it is left alone."""
    (tablet.library / f"{DOC}.epub").write_bytes(b"book")
    (tablet.library / f"{DOC}.content").write_text(json.dumps({**content(1, [0, 1, 2]), "fileType": "epub", "textScale": 1}))
    assert tablet.add(page=1) == "17 ok"
    assert [t for t, _ in tablet.links(1)] == [3] and (tablet.library / f"{DOC}.epub").read_bytes() == b"book"


def look(tablet, n):
    return pymupdf.open(tablet.pdf)[n].get_pixmap(matrix=pymupdf.Matrix(2, 2)).samples


def marks(tablet, n):
    return [a.type[1] for a in pymupdf.open(tablet.pdf)[n].annots()]


def test_list_tells_note_pages_from_the_others(tablet):
    def change(pdf):                                          # same size as a note, with a link, but not a note
        page = pdf.new_page(width=516.1062, height=688.1416)
        page.insert_link({"kind": pymupdf.LINK_GOTO, "page": 0, "from": pymupdf.Rect(100, 100, 200, 120)})
        pdf.new_page(width=516.1062, height=688.1416)
    make_pdf(tablet.pdf, change=change)
    assert tablet.ask("list") == "17 ok"
    tablet.add(page=0), tablet.add(page=2)
    before = tablet.pdf.read_bytes()
    assert tablet.ask("list") == "17 ok 5 6" and tablet.pdf.read_bytes() == before


def test_remove_takes_the_look_and_both_links_away(tablet):
    plain = look(tablet, 1)
    tablet.add(page=1)
    assert look(tablet, 1) != plain
    assert tablet.ask("remove 3") == "17 ok"
    assert look(tablet, 1) == plain and tablet.links(1) == [] and marks(tablet, 1) == []
    pdf = pymupdf.open(tablet.pdf)
    assert pdf.page_count == 4 and not pdf.is_repaired        # the reader takes the page out of the document
    assert tablet.ask("list") == "17 ok 3"                    # still known as a note, so it can be deleted later
    assert tablet.ask("remove 3") == "17 ok"


def test_remove_leaves_other_notes_alone(tablet):
    looks = [look(tablet, 0)]
    for phrase in ("Nicene", "creed", "agreed"):
        assert tablet.add(page=0, rect=tablet.scene_rect(0, phrase), phrase=phrase) == "17 ok"
        looks.append(look(tablet, 0))
    assert tablet.ask("remove 5") == "17 ok" and look(tablet, 0) == looks[2]
    assert tablet.ask("remove 3") == "17 ok"
    assert [t for t, _ in tablet.links(0)] == [4] and tablet.links(4)[0][0] == 0 and marks(tablet, 0) == ["Underline"]
    assert tablet.ask("remove 4") == "17 ok" and look(tablet, 0) == looks[0]


def test_remove_one_of_two_notes_on_the_same_phrase(tablet):
    tablet.add(), tablet.add()
    assert tablet.ask("remove 3") == "17 ok"
    assert [t for t, _ in tablet.links(0)] == [4] and marks(tablet, 0) == ["Underline"]


def test_remove_several_at_once_and_phrases_over_lines(tablet):
    plain = look(tablet, 0), look(tablet, 1)
    tablet.add(page=0, rect=[tablet.scene_rect(0, "They agreed"), tablet.scene_rect(0, "creed")]), tablet.add(page=1)
    assert tablet.ask("remove 3 4") == "17 ok"
    assert (look(tablet, 0), look(tablet, 1)) == plain and tablet.links(0) == tablet.links(1) == []


def test_remove_a_note_with_the_box_of_the_first_version(tablet):
    """Version 1 drew a box and put it in front of the link."""
    tablet.add(page=0)
    pdf = pymupdf.open(tablet.pdf)
    link, mark = [int(x.split()[0]) for x in pdf.xref_get_key(pdf[0].xref, "Annots")[1].strip("[]").split(" R") if x.strip()]
    pdf.xref_set_key(mark, "Subtype", "/Square")
    pdf.xref_set_key(pdf[0].xref, "Annots", f"[{mark} 0 R {link} 0 R]")
    pdf.saveIncr()
    assert marks(tablet, 0) == ["Square"]
    assert tablet.ask("remove 3") == "17 ok" and marks(tablet, 0) == [] and tablet.links(0) == []


def test_remove_keeps_what_the_document_already_had(tablet):
    def change(pdf):
        page = pdf[0]
        page.insert_link({"kind": pymupdf.LINK_GOTO, "page": 2, "from": pymupdf.Rect(50, 300, 99, 320), "to": pymupdf.Point(0, 0)})
        page.add_underline_annot(page.search_for(PHRASE)[0])
        page.add_rect_annot(page.search_for(PHRASE)[0])
    make_pdf(tablet.pdf, change=change)
    plain = look(tablet, 0)
    assert tablet.add() == "17 ok" and tablet.ask("remove 3") == "17 ok"
    assert look(tablet, 0) == plain and [t for t, _ in tablet.links(0)] == [2] and marks(tablet, 0) == ["Underline", "Square"]


@pytest.mark.parametrize("what", ["remove 0", "remove 3 1", "remove 9", "remove -1", "remove", "remove x", "remove 3x", "removed 3", "delete 3", "list 3"])
def test_remove_refuses_anything_but_notes(tablet, what):
    tablet.add(page=0)
    before, inode = tablet.pdf.read_bytes(), os.stat(tablet.pdf).st_ino
    assert tablet.ask(what).startswith("17 error ")
    assert tablet.pdf.read_bytes() == before and os.stat(tablet.pdf).st_ino == inode and not (tablet.store / "work.pdf").exists()
