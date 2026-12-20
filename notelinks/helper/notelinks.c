// notelinks: adds linked note pages to a PDF in the tablet's library, and removes the links again.
//
//   notelinks add LIBRARY STORE REQUEST   handle one request file, print the result
//   notelinks serve LIBRARY STORE RUN     handle RUN/request whenever it appears, answer in RUN/result
//
// A request is lines of text: request id, document id, page id, areas, phrase. The areas are one "x y w h"
// (reader scene units) for each line the phrase covers, separated by ";".
// Two other requests have a command as their third and last line. Pages are page numbers of the PDF, from 0:
//   list            which pages are notes? The answer is "ok" and their numbers. The document may be open.
//   remove N N ...  take the links to and the marks for these notes away. Their pages stay in the PDF; the reader
//                   then takes them out of the document.
// The answer is one line: "<request id> ok" or "<request id> error <reason>".
//
// Otherwise the document must be closed in the reader. The PDF is never edited in place: a new file is written,
// checked and renamed over it, and the first original is kept in STORE/originals.

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#define UNIT (72.0f / 226.0f)             // points per scene unit; scene x = 0 is the middle of the page
#define NOTE_W (1620 * UNIT)              // a note page is exactly one Paper Pro screen,
#define NOTE_H (2160 * UNIT)              // or the reader would scale what is written on it
#define SQUARE 45                         // engineering paper: 5 squares to the inch, every fifth line stronger
#define LABEL_SIZE 10
#define LABEL_X 60
#define LABEL_Y 34
#define MAX_LINES 100
#define UNDERLINE 0.7f
#define MAX_NOTES 1000
#define ANSWER 8192

typedef struct {
    enum { ADD, LIST, REMOVE } what;
    char id[64], doc[64], page[64], text[512];
    fz_rect area[MAX_LINES]; int lines;
    int note[MAX_NOTES], notes;           // for REMOVE
} request;

static int is_id(const char *s) {         // ids become file names: letters, digits and dashes only
    if (!*s) return 0;
    for (; *s; s++) if (!strchr("0123456789abcdefABCDEF-", *s)) return 0;
    return 1;
}

static int read_line(FILE *f, char *out, size_t size) {
    if (!fgets(out, (int)size, f)) return 0;
    size_t n = strlen(out);
    if (n && out[n - 1] != '\n') { int c; while ((c = fgetc(f)) != EOF && c != '\n') ; }
    out[strcspn(out, "\r\n")] = 0;
    return 1;
}

static int read_areas(const char *s, request *r) {
    for (;;) {
        float x, y, w, h; int used = 0;
        if (r->lines == MAX_LINES || sscanf(s, "%f %f %f %f%n", &x, &y, &w, &h, &used) != 4 || !(w > 0) || !(h > 0)) return 0;
        r->area[r->lines++] = fz_make_rect(x, y, x + w, y + h);
        s += used;
        if (!*s) return 1;
        if (*s++ != ';') return 0;
    }
}

static int read_command(const char *s, request *r) {
    if (!strcmp(s, "list")) { r->what = LIST; return 1; }
    if (strncmp(s, "remove ", 7)) return 0;
    r->what = REMOVE;
    for (s += 6; *s; ) {
        int n, used = 0;
        if (r->notes == MAX_NOTES || *s != ' ' || sscanf(s, "%d%n", &n, &used) != 1 || n < 0) return 0;
        r->note[r->notes++] = n;
        s += used;
    }
    return r->notes > 0;
}

static const char *read_request(const char *path, request *r) {
    char line[MAX_LINES * 80];
    memset(r, 0, sizeof *r);
    FILE *f = fopen(path, "r");
    if (!f) return "cannot read the request";
    int ok = read_line(f, r->id, sizeof r->id) && read_line(f, r->doc, sizeof r->doc)
        && read_line(f, line, sizeof line);
    if (ok && !read_command(line, r)) {
        snprintf(r->page, sizeof r->page, "%s", line);
        ok = strlen(line) < sizeof r->page && is_id(r->page) && read_line(f, line, sizeof line)
            && read_areas(line, r) && read_line(f, r->text, sizeof r->text);
    }
    fclose(f);
    if (!ok || !is_id(r->id) || !is_id(r->doc)) return "bad request";
    return NULL;
}

// Which page of the PDF a page of the document shows; -1 for an added notebook page.
static int pdf_page_of(fz_context *ctx, const char *content, const char *page_id) {
    fz_buffer *buf = fz_read_file(ctx, content);
    fz_pool *pool = NULL; int found = -2, i;
    fz_var(pool); fz_var(found);
    fz_try(ctx) {
        pool = fz_new_pool(ctx);
        fz_json *root = fz_parse_json(ctx, pool, fz_string_from_buffer(ctx, buf));
        fz_json *c = fz_json_object_get(ctx, root, "cPages");
        if (c) {                          // formatVersion 2
            fz_json *pages = fz_json_object_get(ctx, c, "pages");
            for (i = 0; i < fz_json_array_length(ctx, pages); i++) {
                fz_json *p = fz_json_array_get(ctx, pages, i);
                fz_json *id = fz_json_object_get(ctx, p, "id"), *redir = fz_json_object_get(ctx, p, "redir");
                if (strcmp(fz_json_to_string(ctx, id), page_id)) continue;
                found = redir ? (int)fz_json_to_number(ctx, fz_json_object_get(ctx, redir, "value")) : -1;
            }
        } else {                          // formatVersion 1; no map means no added pages
            fz_json *pages = fz_json_object_get(ctx, root, "pages");
            fz_json *map = fz_json_object_get(ctx, root, "redirectionPageMap");
            for (i = 0; pages && i < fz_json_array_length(ctx, pages); i++) {
                if (strcmp(fz_json_to_string(ctx, fz_json_array_get(ctx, pages, i)), page_id)) continue;
                found = map && i < fz_json_array_length(ctx, map) ? (int)fz_json_to_number(ctx, fz_json_array_get(ctx, map, i)) : i;
            }
        }
    }
    fz_always(ctx) { fz_drop_pool(ctx, pool); fz_drop_buffer(ctx, buf); }
    fz_catch(ctx) fz_rethrow(ctx);
    if (found == -2) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the page is not in the document");
    return found;
}

static void add_link(fz_context *ctx, pdf_document *doc, pdf_page *page, fz_rect area, int target) {
    char uri[64];
    snprintf(uri, sizeof uri, "#page=%d&view=Fit", target + 1);
    fz_drop_link(ctx, pdf_create_link(ctx, page, area, uri));
}

// Text with a fallback font for scripts Helvetica lacks. Returns the width.
static float draw_label(fz_context *ctx, fz_device *dev, fz_matrix ctm, const char *s, float max_width) {
    static const float blue[3] = { 0, 0, 1 };
    fz_font *font = fz_new_base14_font(ctx, "Helvetica");
    fz_text *text = NULL; float x = 0;
    fz_var(text);
    fz_try(ctx) {
        text = fz_new_text(ctx);
        while (*s && x < max_width) {
            int rune; fz_font *used = font;
            s += fz_chartorune(&rune, s);
            int gid = fz_encode_character_with_fallback(ctx, font, rune, 0, FZ_LANG_UNSET, &used);
            fz_show_glyph(ctx, text, used, fz_make_matrix(LABEL_SIZE, 0, 0, -LABEL_SIZE, LABEL_X + x, LABEL_Y),
                gid, rune, 0, 0, FZ_BIDI_LTR, FZ_LANG_UNSET);
            x += fz_advance_glyph(ctx, used, gid, 0) * LABEL_SIZE;
        }
        fz_fill_text(ctx, dev, text, ctm, fz_device_rgb(ctx), blue, 1, fz_default_color_params);
    }
    fz_always(ctx) { fz_drop_text(ctx, text); fz_drop_font(ctx, font); }
    fz_catch(ctx) fz_rethrow(ctx);
    return x;
}

// The squares of the note page. Lines fill whole pixels of the screen, or they would look uneven. Two passes, so
// that the stronger lines lie on top.
static void draw_grid(fz_context *ctx, fz_device *dev) {
    int strong, i, side;
    for (strong = 0; strong < 2; strong++) {
        float grey = strong ? 0.62f : 0.8f;
        fz_path *path = fz_new_path(ctx);
        fz_try(ctx) {
            for (side = 0; side < 2; side++)
                for (i = 1; i * SQUARE < (side ? 2160 : 1620); i++) {
                    float at = (i * SQUARE - strong) * UNIT, end = (i * SQUARE + 1) * UNIT;
                    if ((i % 5 == 0) != strong) continue;
                    if (side) fz_rectto(ctx, path, 0, at, NOTE_W, end); else fz_rectto(ctx, path, at, 0, end, NOTE_H);
                }
            fz_fill_path(ctx, dev, path, 0, fz_identity, fz_device_gray(ctx), &grey, 1, fz_default_color_params);
        }
        fz_always(ctx) fz_drop_path(ctx, path);
        fz_catch(ctx) fz_rethrow(ctx);
    }
}

// Append a note page that links back to page `from`; returns its number.
static int add_note_page(fz_context *ctx, pdf_document *doc, int from, const char *phrase) {
    fz_rect box = fz_make_rect(0, 0, NOTE_W, NOTE_H);
    char label[600]; float width = 0; int number = pdf_count_pages(ctx, doc);
    pdf_obj *res = NULL, *obj = NULL; fz_buffer *contents = NULL; fz_device *dev = NULL; pdf_page *page = NULL;
    fz_var(res); fz_var(obj); fz_var(contents); fz_var(dev); fz_var(page); fz_var(width);
    snprintf(label, sizeof label, "< p. %d: %s", from + 1, phrase);
    fz_try(ctx) {
        dev = pdf_page_write(ctx, doc, box, &res, &contents);
        draw_grid(ctx, dev);
        width = draw_label(ctx, dev, fz_identity, label, NOTE_W - 2 * LABEL_X);
        fz_close_device(ctx, dev);
        obj = pdf_add_page(ctx, doc, box, 0, res, contents);
        pdf_insert_page(ctx, doc, -1, obj);
        page = pdf_load_page(ctx, doc, number);
        add_link(ctx, doc, page, fz_make_rect(LABEL_X - 10, 12, LABEL_X + width + 14, 48), from);
    }
    fz_always(ctx) {
        fz_drop_page(ctx, (fz_page *)page); fz_drop_device(ctx, dev); fz_drop_buffer(ctx, contents);
        pdf_drop_obj(ctx, obj); pdf_drop_obj(ctx, res);
    }
    fz_catch(ctx) fz_rethrow(ctx);
    return number;
}

// Make the phrase look like a hyperlink, and make it one: every line gets blue letters, an underline and a link.
// The letters are coloured by a blue area in "screen" mode, which turns black blue and leaves white alone.
// It is an annotation, so the page itself is not changed.
static void mark_phrase(fz_context *ctx, pdf_document *doc, int from, int note, const request *q) {
    pdf_page *page = pdf_load_page(ctx, doc, from);
    pdf_annot *mark = NULL; pdf_obj *res = NULL, *form = NULL; fz_buffer *fill = NULL, *under = NULL;
    fz_var(mark); fz_var(res); fz_var(form); fz_var(fill); fz_var(under);
    fz_try(ctx) {
        static const float blue[3] = { 0, 0, 1 };
        fz_rect b = pdf_bound_page(ctx, page, FZ_CROP_BOX), box, all = fz_empty_rect;
        fz_matrix to_page, to_pdf; fz_quad quads[MAX_LINES];
        float mid = (b.x0 + b.x1) / 2;
        pdf_page_transform(ctx, page, &box, &to_page);
        to_pdf = fz_invert_matrix(to_page);
        fill = fz_new_buffer(ctx, 256); under = fz_new_buffer(ctx, 256);
        fz_append_string(ctx, fill, "q /Screen gs 0 0 1 rg\n");
        fz_append_string(ctx, under, "q 0 0 1 rg\n");
        for (int i = 0; i < q->lines; i++) {
            fz_rect a = q->area[i], p, u;
            fz_rect r = fz_make_rect(mid + a.x0 * UNIT, b.y0 + a.y0 * UNIT, mid + a.x1 * UNIT, b.y0 + a.y1 * UNIT);
            r = fz_intersect_rect(r, b);
            if (fz_is_empty_rect(r)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the phrase is outside the page");
            p = fz_transform_rect(r, to_pdf);
            u = fz_transform_rect(fz_make_rect(r.x0, r.y1 - UNDERLINE, r.x1, r.y1), to_pdf);
            fz_append_printf(ctx, fill, "%g %g %g %g re\n", p.x0, p.y0, p.x1 - p.x0, p.y1 - p.y0);
            fz_append_printf(ctx, under, "%g %g %g %g re\n", u.x0, u.y0, u.x1 - u.x0, u.y1 - u.y0);
            all = i ? fz_union_rect(all, p) : p;
            quads[i] = fz_quad_from_rect(r);
            add_link(ctx, doc, page, fz_intersect_rect(fz_expand_rect(r, 1.5f), b), note);     // easier to tap
        }
        fz_append_string(ctx, fill, "f Q\n"); fz_append_string(ctx, under, "f Q\n");
        fz_append_buffer(ctx, fill, under);

        mark = pdf_create_annot(ctx, page, PDF_ANNOT_UNDERLINE);
        pdf_set_annot_quad_points(ctx, mark, q->lines, quads);
        pdf_set_annot_color(ctx, mark, 3, blue);
        pdf_set_annot_flags(ctx, mark, PDF_ANNOT_IS_PRINT | PDF_ANNOT_IS_READ_ONLY | PDF_ANNOT_IS_LOCKED);
        pdf_update_annot(ctx, mark);
        // replace the plain underline that MuPDF drew
        res = pdf_new_dict(ctx, doc, 1);
        pdf_dict_putp_drop(ctx, res, "ExtGState/Screen/BM", PDF_NAME(Screen));
        form = pdf_new_xobject(ctx, doc, all, fz_identity, res, fill);
        pdf_dict_put_rect(ctx, pdf_annot_obj(ctx, mark), PDF_NAME(Rect), all);
        pdf_dict_putl(ctx, pdf_annot_obj(ctx, mark), form, PDF_NAME(AP), PDF_NAME(N), NULL);
    }
    fz_always(ctx) {
        pdf_drop_annot(ctx, mark); pdf_drop_obj(ctx, form); pdf_drop_obj(ctx, res);
        fz_drop_buffer(ctx, fill); fz_drop_buffer(ctx, under); fz_drop_page(ctx, (fz_page *)page);
    }
    fz_catch(ctx) fz_rethrow(ctx);
}

// The page that a link made by add_link leads to; -1 for anything else.
static int target_of(fz_context *ctx, pdf_document *doc, pdf_obj *annot) {
    pdf_obj *to = pdf_array_get(ctx, pdf_dict_getp(ctx, annot, "A/D"), 0);
    if (!pdf_name_eq(ctx, pdf_dict_get(ctx, annot, PDF_NAME(Subtype)), PDF_NAME(Link)) || !pdf_is_indirect(ctx, to)) return -1;
    return pdf_lookup_page_number(ctx, doc, to);
}

static int near(float a, float b) { return a - b < 0.01f && b - a < 0.01f; }

// If page n is a note, the page it belongs to, else -1. A note has the size of the screen and, in its first
// annotation, the link behind its label.
static int origin_of(fz_context *ctx, pdf_document *doc, int n) {
    pdf_obj *page = pdf_lookup_page_obj(ctx, doc, n), *link = pdf_array_get(ctx, pdf_dict_get(ctx, page, PDF_NAME(Annots)), 0);
    fz_rect box, r;
    if (!link) return -1;
    box = pdf_dict_get_rect(ctx, page, PDF_NAME(MediaBox)); r = pdf_dict_get_rect(ctx, link, PDF_NAME(Rect));
    if (!near(box.x1 - box.x0, NOTE_W) || !near(box.y1 - box.y0, NOTE_H)) return -1;
    if (!near(r.x0, LABEL_X - 10) || !near(r.y0, NOTE_H - 48) || !near(r.y1, NOTE_H - 12)) return -1;
    return target_of(ctx, doc, link);
}

static int is_mark(fz_context *ctx, pdf_obj *annot, pdf_obj *subtype) {
    return pdf_name_eq(ctx, pdf_dict_get(ctx, annot, PDF_NAME(Subtype)), subtype)
        && pdf_dict_get_int(ctx, annot, PDF_NAME(F)) == (PDF_ANNOT_IS_PRINT | PDF_ANNOT_IS_READ_ONLY | PDF_ANNOT_IS_LOCKED);
}

// Undo mark_phrase. Its links lie next to each other with the mark right behind them; the first version
// drew a box, right in front of its one link.
static int remove_links(fz_context *ctx, pdf_document *doc, int from, int note) {
    pdf_obj *annots = pdf_dict_get(ctx, pdf_lookup_page_obj(ctx, doc, from), PDF_NAME(Annots));
    int first = 0, end, count = pdf_array_len(ctx, annots);
    while (first < count && target_of(ctx, doc, pdf_array_get(ctx, annots, first)) != note) first++;
    if (first == count) return 0;
    for (end = first; end < count && target_of(ctx, doc, pdf_array_get(ctx, annots, end)) == note; ) end++;
    if (end < count && is_mark(ctx, pdf_array_get(ctx, annots, end), PDF_NAME(Underline))) end++;
    else if (first > 0 && is_mark(ctx, pdf_array_get(ctx, annots, first - 1), PDF_NAME(Square))) first--;
    while (end > first) pdf_array_delete(ctx, annots, --end);
    return 1;
}

static void list_notes(fz_context *ctx, const char *path, char *out, size_t size) {
    pdf_document *doc = pdf_open_document(ctx, path);
    size_t used = 0;
    *out = 0;
    fz_try(ctx) {
        int n, pages = pdf_count_pages(ctx, doc);
        for (n = 0; n < pages && used + 12 < size; n++)
            if (origin_of(ctx, doc, n) >= 0) used += snprintf(out + used, size - used, " %d", n);
    }
    fz_always(ctx) pdf_drop_document(ctx, doc);
    fz_catch(ctx) fz_rethrow(ctx);
}

static int links_to(fz_context *ctx, fz_document *doc, int from, int target) {
    fz_page *page = fz_load_page(ctx, doc, from);
    fz_link *links = NULL, *l; int found = 0;
    fz_var(links); fz_var(found);
    fz_try(ctx) {
        links = fz_load_links(ctx, page);
        for (l = links; l; l = l->next)
            if (!fz_is_external_link(ctx, l->uri)
                && fz_page_number_from_location(ctx, doc, fz_resolve_link(ctx, doc, l->uri, NULL, NULL)) == target) found = 1;
    }
    fz_always(ctx) { fz_drop_link(ctx, links); fz_drop_page(ctx, page); }
    fz_catch(ctx) fz_rethrow(ctx);
    return found;
}

static void check_result(fz_context *ctx, const char *path, int pages, const request *r, int from) {
    fz_document *doc = fz_open_document(ctx, path);
    fz_try(ctx) {
        if (pdf_was_repaired(ctx, pdf_specifics(ctx, doc))) fz_throw(ctx, FZ_ERROR_FORMAT, "the new PDF is damaged");
        if (fz_count_pages(ctx, doc) != pages) fz_throw(ctx, FZ_ERROR_FORMAT, "the new PDF has the wrong page count");
        if (r->what == ADD && (!links_to(ctx, doc, from, pages - 1) || !links_to(ctx, doc, pages - 1, from)))
            fz_throw(ctx, FZ_ERROR_FORMAT, "the new PDF lacks a link");
        for (int i = 0; i < r->notes; i++)
            if (links_to(ctx, doc, origin_of(ctx, pdf_specifics(ctx, doc), r->note[i]), r->note[i]))
                fz_throw(ctx, FZ_ERROR_FORMAT, "a link is still there");
    }
    fz_always(ctx) fz_drop_document(ctx, doc);
    fz_catch(ctx) fz_rethrow(ctx);
}

static void copy_file(fz_context *ctx, const char *from, const char *to) {
    static char buf[1 << 16]; size_t n; int bad = 0;
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    if (!out) { if (in) fclose(in); fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot copy the PDF"); }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) { bad = 1; break; }
    bad |= ferror(in); fclose(in); bad |= fclose(out) != 0;
    if (bad) fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot copy the PDF (disk full?)");
}

static void sync_path(const char *path) { int fd = open(path, O_RDONLY); if (fd >= 0) { fsync(fd); close(fd); } }

static void change_pdf(fz_context *ctx, const char *library, const char *store, const request *r) {
    char pdf_path[512], content[512], work[512], original[512];
    pdf_document *doc = NULL; struct stat before, after;
    fz_var(doc);
    snprintf(pdf_path, sizeof pdf_path, "%s/%s.pdf", library, r->doc);
    snprintf(content, sizeof content, "%s/%s.content", library, r->doc);
    snprintf(work, sizeof work, "%s/work.pdf", store);
    snprintf(original, sizeof original, "%s/originals", store);
    mkdir(store, 0755); mkdir(original, 0755);
    snprintf(original, sizeof original, "%s/originals/%s.pdf", store, r->doc);
    if (stat(pdf_path, &before)) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the document has no PDF");

    fz_try(ctx) {
        int from = r->what == ADD ? pdf_page_of(ctx, content, r->page) : 0, pages, changed = 1;
        pdf_write_options opts = pdf_default_write_options;
        if (from < 0) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the page is not a PDF page");
        copy_file(ctx, pdf_path, work);
        doc = pdf_open_document(ctx, work);
        if (pdf_needs_password(ctx, doc) || pdf_dict_get(ctx, pdf_trailer(ctx, doc), PDF_NAME(Encrypt)))
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "the PDF is protected");
        pages = pdf_count_pages(ctx, doc);
        if (from >= pages) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the page is not in the PDF");
        if (r->what == ADD) {
            mark_phrase(ctx, doc, from, add_note_page(ctx, doc, from, r->text), r);
            pages++;
        } else {
            changed = 0;
            for (int i = 0; i < r->notes; i++) {
                int origin = r->note[i] < pages ? origin_of(ctx, doc, r->note[i]) : -1;
                if (origin < 0) fz_throw(ctx, FZ_ERROR_ARGUMENT, "the page is not a note");
                changed |= remove_links(ctx, doc, origin, r->note[i]);
            }
        }
        if (!changed) break;              // the links are gone already
        // Appending keeps every byte of the original and is quick for a large book.
        opts.do_incremental = pdf_can_be_saved_incrementally(ctx, doc);
        if (!opts.do_incremental) { opts.do_garbage = 1; opts.do_compress = 1; }
        if (opts.do_incremental) pdf_save_document(ctx, doc, work, &opts);
        else {
            char full[520]; snprintf(full, sizeof full, "%s.full", work);
            pdf_save_document(ctx, doc, full, &opts);
            if (rename(full, work)) fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot write the new PDF");
        }
        pdf_drop_document(ctx, doc); doc = NULL;
        check_result(ctx, work, pages, r, from);

        if (stat(pdf_path, &after) || after.st_ino != before.st_ino || after.st_size != before.st_size || after.st_mtime != before.st_mtime)
            fz_throw(ctx, FZ_ERROR_SYSTEM, "the PDF changed meanwhile");
        if (link(pdf_path, original) && errno != EEXIST) fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot keep the original");
        sync_path(work);
        if (rename(work, pdf_path)) fz_throw(ctx, FZ_ERROR_SYSTEM, "cannot replace the PDF");
        sync_path(library);
    }
    fz_always(ctx) { pdf_drop_document(ctx, doc); unlink(work); }
    fz_catch(ctx) fz_rethrow(ctx);
}

static void handle(const char *library, const char *store, const char *path, char *answer, size_t size) {
    static request r; const char *bad = read_request(path, &r);
    if (bad) { snprintf(answer, size, "%s error %s", is_id(r.id) ? r.id : "-", bad); return; }
    fz_context *ctx = fz_new_context(NULL, NULL, 64 << 20);
    if (!ctx) { snprintf(answer, size, "%s error out of memory", r.id); return; }
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        if (r.what == LIST) {
            char pdf[512], notes[ANSWER - 100];
            snprintf(pdf, sizeof pdf, "%s/%s.pdf", library, r.doc);
            list_notes(ctx, pdf, notes, sizeof notes);
            snprintf(answer, size, "%s ok%s", r.id, notes);
        } else {
            change_pdf(ctx, library, store, &r);
            snprintf(answer, size, "%s ok", r.id);
        }
    }
    fz_catch(ctx) snprintf(answer, size, "%s error %s", r.id, fz_caught_message(ctx));
    fz_drop_context(ctx);
}

static int serve(const char *library, const char *store, const char *run) {
    char req[512], taken[512], tmp[512], result[512], answer[ANSWER];
    mkdir(run, 0755);
    snprintf(req, sizeof req, "%s/request", run); snprintf(taken, sizeof taken, "%s/taken", run);
    snprintf(tmp, sizeof tmp, "%s/result.new", run); snprintf(result, sizeof result, "%s/result", run);
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd < 0 || inotify_add_watch(fd, run, IN_CLOSE_WRITE | IN_MOVED_TO) < 0) { perror("notelinks: watch"); return 1; }
    fprintf(stderr, "notelinks: waiting in %s\n", run);
    for (;;) {
        struct stat st;
        // the reader's file write is open, write, close: an empty file is not finished yet
        if (!stat(req, &st) && st.st_size > 0 && !rename(req, taken)) {
            handle(library, store, taken, answer, sizeof answer);
            fprintf(stderr, "notelinks: %s\n", answer);
            FILE *f = fopen(tmp, "w");
            if (f) { fprintf(f, "%s\n", answer); fclose(f); rename(tmp, result); }
        }
        struct pollfd p = { fd, POLLIN, 0 };
        poll(&p, 1, -1);
        char events[4096]; while (read(fd, events, sizeof events) > 0) ;
    }
}

int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "serve")) return serve(argv[2], argv[3], argv[4]);
    if (argc == 5 && !strcmp(argv[1], "add")) {
        char answer[ANSWER]; handle(argv[2], argv[3], argv[4], answer, sizeof answer);
        puts(answer); return strstr(answer, " ok") ? 0 : 1;
    }
    fprintf(stderr, "usage: notelinks add LIBRARY STORE REQUEST | serve LIBRARY STORE RUN\n");
    return 2;
}
