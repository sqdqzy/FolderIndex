/* main.c : entry point, interactive GUI loop, --snapshot and --bench modes */
#define COBJMACROS
#include "app.h"
#include <objbase.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int run_gui(HINSTANCE inst, int argc, wchar_t **argv, int show) {
    App *a = app_create(inst, NULL, FALSE, 0, 0);
    if (!a || !a->hwnd) return 1;
    app_show(a->hwnd, show);
    if (argc >= 2 && argv[1][0] && argv[1][0] != L'-') app_load_path(a, argv[1]);
    {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    app_destroy(a);
    return 0;
}

/* ------------------------------------------------------------ shared helpers */

static int arg_int(const wchar_t *s, int def) {
    wchar_t *e;
    long v = wcstol(s, &e, 10);
    return (e != s) ? (int)v : def;
}

static int parse_sort_name(const wchar_t *s) {
    if (!_wcsicmp(s, L"size")) return SORT_SIZE;
    if (!_wcsicmp(s, L"time")) return SORT_TIME;
    if (!_wcsicmp(s, L"type")) return SORT_TYPE;
    return SORT_NAME;
}

#define PARSE_SORT_FLAGS(s) \
    if (!wcscmp((s), L"--sort") && i + 1 < argc) { opt.sortKey = parse_sort_name(argv[++i]); opt.sortAsc = sort_default_asc(opt.sortKey) != 0; } \
    else if (!wcscmp((s), L"--asc")) opt.sortAsc = TRUE; \
    else if (!wcscmp((s), L"--desc")) opt.sortAsc = FALSE; \
    else if (!wcscmp((s), L"--nofolders")) opt.foldersFirst = FALSE;

typedef struct { int dirs, nodes; } LoadStats;

static void headless_init_tree(App *a, const wchar_t *norm) {
    a->gen = 1;
    a->rootPath = xwcsdup(norm);
    a->root = node_new(norm, TRUE, 0, 0, FILE_ATTRIBUTE_DIRECTORY);
    a->root->expanded = TRUE;
    a->root->loadState = LS_LOADING;
    a->root->depth = 0;
    a->sel = a->root;
    ui_set_path_text(a, norm);
    {
        wchar_t title[600];
        wfmt(title, 600, L"%ls - %ls", APP_TITLE, norm);
        SetWindowTextW(a->hwnd, title);
    }
}

static void snap_load(App *a, Node *dir, int depthLeft, LoadStats *st) {
    wchar_t *path = node_full_path(dir);
    ScanResult *res = scan_dir_sync(path);
    free(path);
    app_attach_sync(a, dir, res);
    st->dirs++;
    st->nodes += dir->count;
    if (depthLeft > 0) {
        int i;
        for (i = 0; i < dir->count; i++) {
            Node *c = dir->child[i];
            if (c->isDir && !c->isLink) {
                c->expanded = TRUE;
                snap_load(a, c, depthLeft - 1, st);
            }
        }
    }
}

/* --------------------------------------------------------------- snapshot */

static int run_snapshot(HINSTANCE inst, int argc, wchar_t **argv) {
    const wchar_t *folder, *out;
    Options opt = options_default();
    int depth = 2, width = 0, height = 0, scroll = 0;
    const wchar_t *notice = NULL;
    const wchar_t *searchQuery = NULL;
    BOOL noticeErr = FALSE;
    BOOL welcome = FALSE;
    int i;
    wchar_t norm[4096];
    App *a;
    LoadStats st;

    if (argc < 4) return 2;
    folder = argv[2];
    out = argv[3];
    for (i = 4; i < argc; i++) {
        const wchar_t *s = argv[i];
        if (!wcscmp(s, L"--welcome")) welcome = TRUE;
        else if (!wcscmp(s, L"--all")) opt.showAll = TRUE;
        else if (!wcscmp(s, L"--hidden")) opt.showHidden = TRUE;
        else if (!wcscmp(s, L"--no-time")) opt.showTime = FALSE;
        else if (!wcscmp(s, L"--no-size")) opt.showSize = FALSE;
        else if (!wcscmp(s, L"--no-type")) opt.showType = FALSE;
        else if (!wcscmp(s, L"--thr") && i + 1 < argc) opt.threshold = arg_int(argv[++i], opt.threshold);
        else if (!wcscmp(s, L"--first") && i + 1 < argc) opt.showFirst = arg_int(argv[++i], opt.showFirst);
        else if (!wcscmp(s, L"--depth") && i + 1 < argc) depth = arg_int(argv[++i], depth);
        else if (!wcscmp(s, L"--width") && i + 1 < argc) width = arg_int(argv[++i], width);
        else if (!wcscmp(s, L"--height") && i + 1 < argc) height = arg_int(argv[++i], height);
        else if (!wcscmp(s, L"--scroll") && i + 1 < argc) scroll = arg_int(argv[++i], scroll);
        else if (!wcscmp(s, L"--notice") && i + 1 < argc) notice = argv[++i];
        else if (!wcscmp(s, L"--notice-err") && i + 1 < argc) { notice = argv[++i]; noticeErr = TRUE; }
        else if (!wcscmp(s, L"--search") && i + 1 < argc) searchQuery = argv[++i];
        else PARSE_SORT_FLAGS(s)
    }
    if (!welcome && !path_normalize(folder, norm, 4096)) return 3;
    a = app_create(inst, &opt, TRUE, width, height);
    if (!a || !a->hwnd) return 4;
    memset(&st, 0, sizeof(st));
    if (!welcome) {
        headless_init_tree(a, norm);
        snap_load(a, a->root, depth, &st);
        app_reveal_all(a);
        app_rebuild_rows(a);
        if (searchQuery && searchQuery[0]) search_run_into_app_sync(a, searchQuery);
        if (scroll > 0) {
            a->scrollRow = scroll;
            app_ensure_visible(a, scroll);
        }
        if (notice) app_notice(a, noticeErr, L"%ls", notice);
    }
    {
        int W = a->W, H = a->H;
        BITMAPINFO bi;
        void *bits = NULL;
        HDC dc = CreateCompatibleDC(NULL);
        HBITMAP bmp;
        BOOL ok = FALSE;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = H;      /* bottom-up: matches BMP file layout */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp) {
            HGDIOBJ ob = SelectObject(dc, bmp);
            ui_render(dc, a, W, H);
            ui_composite_edits(dc, a);
            GdiFlush();
            SelectObject(dc, ob);
            {
                FILE *f = _wfopen(out, L"wb");
                if (f) {
                    BITMAPFILEHEADER fh;
                    DWORD imgSize = (DWORD)W * 4u * (DWORD)H;
                    memset(&fh, 0, sizeof(fh));
                    fh.bfType = 0x4D42;
                    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
                    fh.bfSize = fh.bfOffBits + imgSize;
                    fwrite(&fh, sizeof(fh), 1, f);
                    fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
                    fwrite(bits, 1, imgSize, f);
                    fclose(f);
                    ok = TRUE;
                }
            }
            DeleteObject(bmp);
        }
        DeleteDC(dc);
        app_destroy(a);
        return ok ? 0 : 5;
    }
}

/* ----------------------------------------------------------------- export */

static int run_export(HINSTANCE inst, int argc, wchar_t **argv) {
    const wchar_t *folder, *out;
    Options opt = options_default();
    int depth = 3, i;
    wchar_t norm[4096];
    App *a;
    LoadStats st;
    BOOL ok;

    if (argc < 4) return 2;
    folder = argv[2];
    out = argv[3];
    for (i = 4; i < argc; i++) {
        const wchar_t *s = argv[i];
        if (!wcscmp(s, L"--all")) opt.showAll = TRUE;
        else if (!wcscmp(s, L"--hidden")) opt.showHidden = TRUE;
        else if (!wcscmp(s, L"--no-time")) opt.showTime = FALSE;
        else if (!wcscmp(s, L"--no-size")) opt.showSize = FALSE;
        else if (!wcscmp(s, L"--no-type")) opt.showType = FALSE;
        else if (!wcscmp(s, L"--thr") && i + 1 < argc) opt.threshold = arg_int(argv[++i], opt.threshold);
        else if (!wcscmp(s, L"--first") && i + 1 < argc) opt.showFirst = arg_int(argv[++i], opt.showFirst);
        else if (!wcscmp(s, L"--depth") && i + 1 < argc) depth = arg_int(argv[++i], depth);
        else PARSE_SORT_FLAGS(s)
    }
    if (!path_normalize(folder, norm, 4096)) return 3;
    a = app_create(inst, &opt, TRUE, 0, 0);
    if (!a || !a->hwnd) return 4;
    headless_init_tree(a, norm);
    memset(&st, 0, sizeof(st));
    snap_load(a, a->root, depth, &st);
    app_reveal_all(a);
    app_rebuild_rows(a);
    ok = app_export_text(a, out);
    app_destroy(a);
    return ok ? 0 : 5;
}

/* ------------------------------------------------------------------ bench */

static int run_bench(HINSTANCE inst, int argc, wchar_t **argv) {
    const wchar_t *folder, *out;
    Options opt = options_default();
    int depth = 2, frames = 80, i;
    wchar_t norm[4096];
    App *a;
    LoadStats st;
    double t0, rootMs, expandMs, rebuildMs, renderMs, scrollAvg, scrollMax;
    int W, H, visRows, maxScroll, rowCount;
    FILE *f;

    if (argc < 4) return 2;
    folder = argv[2];
    out = argv[3];
    for (i = 4; i < argc; i++) {
        const wchar_t *s = argv[i];
        if (!wcscmp(s, L"--all")) opt.showAll = TRUE;
        else if (!wcscmp(s, L"--hidden")) opt.showHidden = TRUE;
        else if (!wcscmp(s, L"--no-time")) opt.showTime = FALSE;
        else if (!wcscmp(s, L"--no-size")) opt.showSize = FALSE;
        else if (!wcscmp(s, L"--no-type")) opt.showType = FALSE;
        else if (!wcscmp(s, L"--thr") && i + 1 < argc) opt.threshold = arg_int(argv[++i], opt.threshold);
        else if (!wcscmp(s, L"--first") && i + 1 < argc) opt.showFirst = arg_int(argv[++i], opt.showFirst);
        else if (!wcscmp(s, L"--depth") && i + 1 < argc) depth = arg_int(argv[++i], depth);
        else if (!wcscmp(s, L"--frames") && i + 1 < argc) frames = arg_int(argv[++i], frames);
        else PARSE_SORT_FLAGS(s)
        if (frames < 5) frames = 5;
    }
    if (!path_normalize(folder, norm, 4096)) return 3;
    a = app_create(inst, &opt, TRUE, 0, 0);
    if (!a || !a->hwnd) return 4;
    headless_init_tree(a, norm);
    memset(&st, 0, sizeof(st));
    t0 = now_ms();

    /* the very first directory (root) is scanned before the timer starts */
    {
        wchar_t *path = node_full_path(a->root);
        ScanResult *res = scan_dir_sync(path);
        free(path);
        rootMs = res->ms;
        app_attach_sync(a, a->root, res);
        st.dirs++;
        st.nodes += a->root->count;
        if (depth > 0) {
            int k;
            for (k = 0; k < a->root->count; k++) {
                Node *c = a->root->child[k];
                if (c->isDir && !c->isLink) {
                    c->expanded = TRUE;
                    snap_load(a, c, depth - 1, &st);
                }
            }
        }
    }
    expandMs = now_ms() - t0;
    app_reveal_all(a);
    app_rebuild_rows(a);
    rowCount = a->rowCount;
    W = a->W; H = a->H;
    visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
    if (visRows < 1) visRows = 1;
    maxScroll = rowCount - visRows;
    if (maxScroll < 1) maxScroll = 1;

    /* row rebuild cost */
    t0 = now_ms();
    for (i = 0; i < frames; i++) app_rebuild_rows(a);
    rebuildMs = (now_ms() - t0) / frames;

    /* render cost + scroll frame cost into a DIB */
    {
        BITMAPINFO bi;
        void *bits = NULL;
        HDC dc = CreateCompatibleDC(NULL);
        HBITMAP bmp;
        HGDIOBJ ob;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        ob = SelectObject(dc, bmp);

        t0 = now_ms();
        for (i = 0; i < frames; i++) {
            ui_render(dc, a, W, H);
            GdiFlush();
        }
        renderMs = (now_ms() - t0) / frames;

        scrollAvg = 0;
        scrollMax = 0;
        for (i = 0; i < frames * 2; i++) {
            double f0 = now_ms(), dt;
            a->scrollRow = (int)(((long long)i * 7919) % maxScroll);
            ui_update_scrollbar(a);
            ui_render(dc, a, W, H);
            GdiFlush();
            dt = now_ms() - f0;
            scrollAvg += dt;
            if (dt > scrollMax) scrollMax = dt;
        }
        scrollAvg /= (double)(frames * 2);

        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
    }
    rowCount = a->rowCount;

    f = _wfopen(out, L"wb");
    if (!f) {
        app_destroy(a);
        return 5;
    }
    {
        char u8[4096];
        WideCharToMultiByte(CP_UTF8, 0, norm, -1, u8, sizeof(u8), NULL, NULL);
        fprintf(f, "folder=%s\n", u8);
    }
    fprintf(f, "mode=%s\n", opt.showAll ? "all" : "capped");
    fprintf(f, "threshold=%d\n", opt.threshold);
    fprintf(f, "showFirst=%d\n", opt.showFirst);
    fprintf(f, "depth=%d\n", depth);
    fprintf(f, "dirs_loaded=%d\n", st.dirs);
    fprintf(f, "nodes=%d\n", st.nodes);
    fprintf(f, "rows=%d\n", rowCount);
    fprintf(f, "window=%dx%d\n", W, H);
    fprintf(f, "root_scan_ms=%.3f\n", rootMs);
    fprintf(f, "expand_ms=%.3f\n", expandMs);
    fprintf(f, "rebuild_rows_ms=%.3f\n", rebuildMs);
    fprintf(f, "render_ms=%.3f\n", renderMs);
    fprintf(f, "scroll_avg_ms=%.3f\n", scrollAvg);
    fprintf(f, "scroll_max_ms=%.3f\n", scrollMax);
    fprintf(f, "frames=%d\n", frames);
    fclose(f);
    app_destroy(a);
    return 0;
}

/* ------------------------------------------------------------------- find
 * Headless recursive name search: --find <folder> <query> <out.txt> [--hidden] [sort flags]
 */
static void write_utf8_line(FILE *f, const wchar_t *line) {
    int need = WideCharToMultiByte(CP_UTF8, 0, line, -1, NULL, 0, NULL, NULL);
    char *buf;
    if (need <= 1) return;
    buf = xmalloc((size_t)need + 1);
    WideCharToMultiByte(CP_UTF8, 0, line, -1, buf, need, NULL, NULL);
    buf[need - 1] = '\n';
    fwrite(buf, 1, (size_t)need, f);
    free(buf);
}

static int run_find(HINSTANCE inst, int argc, wchar_t **argv) {
    const wchar_t *folder, *query, *out;
    Options opt = options_default();
    BOOL hidden = FALSE, trunc = FALSE;
    wchar_t norm[4096], *line;
    SearchHit *hits = NULL;
    int count = 0, dirs = 0, i;
    double ms = 0;
    FILE *f;
    (void)inst;
    if (argc < 5) return 2;
    folder = argv[2];
    query = argv[3];
    out = argv[4];
    for (i = 5; i < argc; i++) {
        const wchar_t *s = argv[i];
        if (!wcscmp(s, L"--hidden")) hidden = TRUE;
        else PARSE_SORT_FLAGS(s)
    }
    if (!path_normalize(folder, norm, 4096)) return 3;
    if (!search_run_sync(norm, query, hidden, &hits, &count, &dirs, &ms, &trunc)) return 4;
    search_sort_array(&opt, hits, count);
    f = _wfopen(out, L"wb");
    if (!f) {
        search_hits_free(hits, count);
        return 5;
    }
    fwrite("\xEF\xBB\xBF", 1, 3, f);
    line = xmalloc(20000 * sizeof(wchar_t));
    wfmt(line, 20000, L"# 搜索: %ls", query);
    write_utf8_line(f, line);
    wfmt(line, 20000, L"# 根目录: %ls", norm);
    write_utf8_line(f, line);
    wfmt(line, 20000, L"# 结果: %d 个 · 扫描 %d 个文件夹 · %.1f ms%ls", count, dirs, ms,
         trunc ? L" · 已达上限" : L"");
    write_utf8_line(f, line);
    for (i = 0; i < count; i++) {
        SearchHit *h = &hits[i];
        if (h->isDir) wfmt(line, 20000, L"[D]\t%ls", h->rel);
        else wfmt(line, 20000, L"[F]\t%ls\t%I64u", h->rel, (unsigned __int64)h->size);
        write_utf8_line(f, line);
    }
    free(line);
    fclose(f);
    search_hits_free(hits, count);
    return 0;
}

/* ----------------------------------------------------------------- uitest
 * Drives the real interactive window (hidden) through synthetic mouse /
 * keyboard / timer messages against the background scanner, to verify the
 * event handlers end to end.  Usage: --uitest <folder> <out-prefix>
 */

static void pump_ms(int ms) {
    double t0 = now_ms();
    while (now_ms() - t0 < ms) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(4);
    }
}

static void pump_while_loading(App *a, Node *n) {
    int i;
    for (i = 0; i < 200 && n && n->loadState == LS_LOADING; i++) pump_ms(10);
}

static void ut_log(FILE *f, const wchar_t *name, BOOL ok, const wchar_t *detail) {
    char nb[512], db[1024];
    WideCharToMultiByte(CP_UTF8, 0, name, -1, nb, sizeof(nb), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, detail, -1, db, sizeof(db), NULL, NULL);
    fprintf(f, "%s | %s | %s\n", ok ? "PASS" : "FAIL", nb, db);
    fflush(f);
}

static BOOL ut_save(App *a, const wchar_t *path) {
    int W = a->W, H = a->H;
    BITMAPINFO bi;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp;
    BOOL ok = FALSE;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bmp) {
        HGDIOBJ ob = SelectObject(dc, bmp);
        FILE *f;
        ui_render(dc, a, W, H);
        ui_composite_edits(dc, a);
        GdiFlush();
        SelectObject(dc, ob);
        f = _wfopen(path, L"wb");
        if (f) {
            BITMAPFILEHEADER fh;
            DWORD imgSize = (DWORD)W * 4u * (DWORD)H;
            memset(&fh, 0, sizeof(fh));
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
            fh.bfSize = fh.bfOffBits + imgSize;
            fwrite(&fh, sizeof(fh), 1, f);
            fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
            fwrite(bits, 1, imgSize, f);
            fclose(f);
            ok = TRUE;
        }
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    return ok;
}

static POINT rect_center(RECT r) {
    POINT p;
    p.x = (r.left + r.right) / 2;
    p.y = (r.top + r.bottom) / 2;
    return p;
}

static void ut_click(App *a, int x, int y, BOOL dbl) {
    LPARAM lp = MAKELPARAM(x, y);
    SendMessageW(a->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    SendMessageW(a->hwnd, WM_LBUTTONUP, 0, lp);
    if (dbl) {
        SendMessageW(a->hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, lp);
        SendMessageW(a->hwnd, WM_LBUTTONUP, 0, lp);
    }
}

static int ut_row_y(App *a, int row) {
    return a->rowsTop + (row - a->scrollRow) * ui_scale(a, ROW_H) + ui_scale(a, ROW_H) / 2;
}

static void ut_click_row(App *a, int row) {
    int x = ui_scale(a, 120) + a->rows[row].depth * ui_scale(a, 19);
    ut_click(a, x, ut_row_y(a, row), FALSE);
}

static int ut_find_row_node(App *a, const wchar_t *name) {
    int i;
    for (i = 0; i < a->rowCount; i++) {
        if (a->rows[i].kind == ROW_NODE && a->rows[i].node && !wcscmp(a->rows[i].node->name, name))
            return i;
    }
    return -1;
}

static BOOL ut_names_are(App *a, const wchar_t *const *expect, int n) {
    int i;
    if (a->rowCount != n + 1) return FALSE;
    for (i = 0; i < n; i++) {
        if (a->rows[i + 1].kind != ROW_NODE || wcscmp(a->rows[i + 1].node->name, expect[i]) != 0) return FALSE;
    }
    return TRUE;
}

static const wchar_t *ut_join_tree(App *a) {
    static wchar_t buf[1200];
    int i;
    buf[0] = 0;
    for (i = 1; i < a->rowCount && i < 12; i++) {
        if (a->rows[i].kind == ROW_NODE && a->rows[i].node) {
            if (buf[0]) wcscat(buf, L", ");
            wcscat(buf, a->rows[i].node->name);
            if (wcslen(buf) > 1000) break;
        }
    }
    return buf;
}

static BOOL ut_hits_are(App *a, const wchar_t *const *names, int n) {
    int i;
    if (a->rowCount != n || a->hitCount != n) return FALSE;
    for (i = 0; i < n; i++) {
        if (a->rows[i].kind != ROW_HIT || a->rows[i].aux != i) return FALSE;
        if (wcscmp(a->hits[i].name, names[i]) != 0) return FALSE;
    }
    return TRUE;
}

static const wchar_t *ut_join_hits(App *a) {
    static wchar_t buf[1200];
    int i;
    buf[0] = 0;
    for (i = 0; i < a->hitCount && i < 12; i++) {
        if (buf[0]) wcscat(buf, L", ");
        wcscat(buf, a->hits[i].rel);
        if (wcslen(buf) > 1000) break;
    }
    return buf;
}

static BOOL ut_mkfile(const wchar_t *path, int size) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    if (size > 0) {
        char *buf = xcalloc(1, (size_t)size);
        DWORD wr = 0;
        WriteFile(h, buf, (DWORD)size, &wr, NULL);
        free(buf);
    }
    CloseHandle(h);
    return TRUE;
}

static void ut_set_time(const wchar_t *path, int y, int mo, int d, int hh, int mi) {
    SYSTEMTIME st;
    FILETIME ft;
    HANDLE h;
    memset(&st, 0, sizeof(st));
    st.wYear = (WORD)y;
    st.wMonth = (WORD)mo;
    st.wDay = (WORD)d;
    st.wHour = (WORD)hh;
    st.wMinute = (WORD)mi;
    if (!SystemTimeToFileTime(&st, &ft)) return;
    h = CreateFileW(path, FILE_WRITE_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFileTime(h, NULL, NULL, &ft);
        CloseHandle(h);
    }
}

static void ut_rmtree(const wchar_t *dir) {
    wchar_t pat[1200];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wfmt(pat, 1200, L"%ls\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            wchar_t child[1200];
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wfmt(child, 1200, L"%ls\\%ls", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                ut_rmtree(child);
            } else {
                SetFileAttributesW(child, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    SetFileAttributesW(dir, FILE_ATTRIBUTE_NORMAL);
    {
        int t;
        for (t = 0; t < 10; t++) {
            if (RemoveDirectoryW(dir)) break;
            if (GetLastError() == ERROR_FILE_NOT_FOUND) break;
            Sleep(50);
        }
    }
}

static void ut_wait_search(App *a, const wchar_t *q) {
    int i;
    for (i = 0; i < 400; i++) {
        if (a->searchActive && a->searchQuery && !wcscmp(a->searchQuery, q) && !a->searchRunning) break;
        pump_ms(10);
    }
    pump_ms(30);
}

static int run_uitest(HINSTANCE inst, int argc, wchar_t **argv) {
    const wchar_t *folder, *prefix;
    wchar_t norm[4096], path[600];
    App *a;
    FILE *log;
    int pass = 0, fail = 0, r0, r1, i;
    wchar_t detail[1024];

    if (argc < 4) return 2;
    folder = argv[2];
    prefix = argv[3];
    wfmt(path, 600, L"%ls.log", prefix);
    log = _wfopen(path, L"wb");
    if (!log) return 5;
    if (!path_normalize(folder, norm, 4096)) { fclose(log); return 3; }

    a = app_create(inst, NULL, FALSE, 0, 0);
    if (!a || !a->hwnd) { fclose(log); return 4; }

#define CHECK(cond, name, fmt, ...) do { \
        BOOL _ok = (cond) != 0; \
        wfmt(detail, 1024, fmt, ##__VA_ARGS__); \
        ut_log(log, name, _ok, detail); \
        if (_ok) pass++; else fail++; \
    } while (0)

    /* 1. initial asynchronous load */
    app_load_path(a, norm);
    for (i = 0; i < 200 && !(a->root && a->root->loadState == LS_LOADED); i++) pump_ms(10);
    CHECK(a->root && a->root->loadState == LS_LOADED, L"初始加载", L"root=%p state=%d rows=%d ms=%.2f",
          (void *)a->root, a->root ? a->root->loadState : -1, a->rowCount, a->rootMs);
    r0 = a->rowCount;
    CHECK(r0 >= 1 && a->sel == a->root, L"初始选择", L"rows=%d", r0);
    wfmt(path, 600, L"%ls_01_initial.bmp", prefix);
    ut_save(a, path);

    /* 2. click "全部列出" chip */
    {
        POINT p = rect_center(a->rcChipAll);
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(30);
        r1 = a->rowCount;
        CHECK(a->opt.showAll && r1 > r0, L"点击 全部列出", L"showAll=%d rows %d -> %d", a->opt.showAll, r0, r1);
        wfmt(path, 600, L"%ls_02_showall.bmp", prefix);
        ut_save(a, path);
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(30);
        CHECK(!a->opt.showAll && a->rowCount == r0, L"再点 全部列出 还原", L"showAll=%d rows=%d (expect %d)", a->opt.showAll, a->rowCount, r0);
    }

    /* 3. keyboard navigation: Home, Down, Right (expand on demand), Left (collapse) */
    SendMessageW(a->hwnd, WM_KEYDOWN, VK_HOME, 0);
    pump_ms(10);
    CHECK(a->sel == a->root && a->scrollRow == 0, L"Home 回到根", L"scrollRow=%d", a->scrollRow);
    SendMessageW(a->hwnd, WM_KEYDOWN, VK_DOWN, 0);
    pump_ms(10);
    {
        Node *n1 = a->sel;
        CHECK(n1 && n1 != a->root, L"方向键下移", L"sel=%ls", n1 ? n1->name : L"(null)");
        if (n1 && n1->isDir) {
            int before = a->rowCount;
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_RIGHT, 0);
            pump_while_loading(a, n1);
            pump_ms(30);
            CHECK(n1->expanded && a->rowCount > before, L"方向键右键按需加载", L"dir=%ls state=%d rows %d -> %d",
                  n1->name, n1->loadState, before, a->rowCount);
            wfmt(path, 600, L"%ls_03_expanded.bmp", prefix);
            ut_save(a, path);
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_LEFT, 0);
            pump_ms(20);
            CHECK(!n1->expanded && a->rowCount == before, L"方向键左键折叠", L"rows=%d (expect %d)", a->rowCount, before);
            /* re-expand from cache: must be instant (no LS_LOADING) */
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_RIGHT, 0);
            pump_ms(10);
            CHECK(n1->expanded && a->rowCount > before, L"再次展开使用缓存", L"state=%d rows=%d", n1->loadState, a->rowCount);
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_LEFT, 0);
            pump_ms(10);
        }
    }

    /* 4. click the "… 还有 N 项" placeholder of an expanded directory */
    SendMessageW(a->hwnd, WM_KEYDOWN, VK_HOME, 0);
    pump_ms(10);
    {
        int more = -1, more2 = -1;
        for (i = 0; i < a->rowCount; i++) {
            if (a->rows[i].kind == ROW_MORE) { if (more < 0) more = i; else if (more2 < 0) more2 = i; }
        }
        if (more >= 0) {
            Node *owner = a->rows[more].node;
            int hidden = a->rows[more].hidden;
            int before = a->rowCount;
            int yy = ut_row_y(a, more);
            int xx = ui_scale(a, 12) + a->rows[more].depth * ui_scale(a, 19) + ui_scale(a, 70);
            ut_click(a, xx, yy, FALSE);
            pump_ms(30);
            CHECK(owner->forceAll && a->rowCount > before, L"点击省略占位展开全部", L"dir=%ls hidden=%d rows %d -> %d",
                  owner->name, hidden, before, a->rowCount);
            wfmt(path, 600, L"%ls_04_clickmore.bmp", prefix);
            ut_save(a, path);
        } else {
            CHECK(FALSE, L"点击省略占位展开全部", L"no placeholder row found");
        }
    }

    /* 5. expand a directory (so content exceeds the viewport), wheel scrolling, scrollbar paging */
    {
        int row = -1, before, xx, yy;
        Node *d = NULL;
        for (i = 0; i < a->rowCount; i++) {
            if (a->rows[i].kind == ROW_NODE && a->rows[i].node->isDir && a->rows[i].node != a->root) { row = i; break; }
        }
        if (row >= 0) {
            d = a->rows[row].node;
            xx = ui_scale(a, 12) + a->rows[row].depth * ui_scale(a, 19) + ui_scale(a, 80);
            yy = ut_row_y(a, row);
            ut_click(a, xx, yy, TRUE);
            pump_while_loading(a, d);
            pump_ms(30);
            CHECK(d && d->expanded && a->rowCount > 18, L"展开目录使内容超出一屏", L"dir=%ls rows=%d", d ? d->name : L"", a->rowCount);
        }
        before = a->scrollRow;
        SendMessageW(a->hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, (short)-120 * 3), MAKELPARAM(200, 200));
        pump_ms(20);
        CHECK(a->scrollRow > before, L"滚轮向下滚动", L"scrollRow %d -> %d", before, a->scrollRow);
        SendMessageW(a->hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, (short)120 * 3), MAKELPARAM(200, 200));
        pump_ms(20);
        CHECK(a->scrollRow == before, L"滚轮向上滚动", L"scrollRow=%d", a->scrollRow);
        if (a->sbVisible) {
            int sx = (a->rcTrack.left + a->rcTrack.right) / 2;
            int sy = (a->rcThumb.bottom + a->rcTrack.bottom) / 2;
            if (sy > a->rcThumb.bottom && sy < a->rcTrack.bottom) {
                ut_click(a, sx, sy, FALSE);
                pump_ms(20);
                CHECK(a->scrollRow > before, L"点击滚动条轨道翻页", L"scrollRow %d -> %d", before, a->scrollRow);
            } else {
                CHECK(FALSE, L"点击滚动条轨道翻页", L"thumb covers test point");
            }
        } else {
            CHECK(FALSE, L"点击滚动条轨道翻页", L"scrollbar not visible rows=%d", a->rowCount);
        }
        if (d && d->expanded) { /* collapse again for the following steps */
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_HOME, 0);
            pump_ms(10);
            if (app_row_of_node(a, d) >= 0) {
                ut_click(a, xx, ut_row_y(a, app_row_of_node(a, d)), TRUE);
                pump_ms(20);
            }
        }
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_HOME, 0);
        pump_ms(10);
    }

    /* 6. numeric edits: type 3 + Enter, then Up arrow */
    SetWindowTextW(a->editThr, L"3");
    SendMessageW(a->editThr, WM_KEYDOWN, VK_RETURN, 0);
    pump_ms(20);
    CHECK(a->opt.threshold == 3, L"阈值输入 3 回车", L"threshold=%d", a->opt.threshold);
    SendMessageW(a->editThr, WM_KEYDOWN, VK_UP, 0);
    pump_ms(20);
    {
        wchar_t txt[16];
        GetWindowTextW(a->editThr, txt, 16);
        CHECK(a->opt.threshold == 4 && !wcscmp(txt, L"4"), L"阈值输入框上方向键 +1", L"threshold=%d text=%ls", a->opt.threshold, txt);
    }
    SendMessageW(a->editPath, WM_KEYDOWN, VK_ESCAPE, 0);
    pump_ms(10);
    ui_apply_numeric(a, 102, 10, TRUE);
    ui_apply_numeric(a, 103, 5, TRUE);
    pump_ms(20);
    {
        wchar_t t1[16], t2[16];
        GetWindowTextW(a->editThr, t1, 16);
        GetWindowTextW(a->editFirst, t2, 16);
        CHECK(a->opt.threshold == 10 && a->opt.showFirst == 5 && !wcscmp(t1, L"10") && !wcscmp(t2, L"5"),
              L"恢复默认阈值", L"threshold=%d first=%d thrText=%ls firstText=%ls", a->opt.threshold, a->opt.showFirst, t1, t2);
    }

    /* 7. toggle timestamp / size / type chips */
    {
        POINT p = rect_center(a->rcChipTime);
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(20);
        CHECK(!a->opt.showTime && a->colTimeX < 0, L"关闭修改时间列", L"showTime=%d colTimeX=%d", a->opt.showTime, a->colTimeX);
        wfmt(path, 600, L"%ls_05_notime.bmp", prefix);
        ut_save(a, path);
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(20);
        CHECK(a->opt.showTime && a->colTimeX >= 0, L"重新打开修改时间列", L"colTimeX=%d", a->colTimeX);
    }

    /* 8. double-click / double-click again a directory row toggles it */
    {
        int row = -1;
        for (i = 0; i < a->rowCount; i++) {
            if (a->rows[i].kind == ROW_NODE && a->rows[i].node->isDir && a->rows[i].node != a->root) { row = i; break; }
        }
        if (row >= 0) {
            Node *d = a->rows[row].node;
            int before = a->rowCount;
            BOOL was = d->expanded;
            int xx = ui_scale(a, 12) + a->rows[row].depth * ui_scale(a, 19) + ui_scale(a, 80);
            ut_click(a, xx, ut_row_y(a, row), TRUE);
            pump_while_loading(a, d);
            pump_ms(30);
            if (!was) CHECK(d->expanded && a->rowCount > before, L"双击文件夹展开", L"dir=%ls rows %d -> %d", d->name, before, a->rowCount);
            else      CHECK(!d->expanded && a->rowCount < before, L"双击文件夹折叠", L"dir=%ls rows %d -> %d", d->name, before, a->rowCount);
            /* click it again (single click on row text selects, dblclick toggles back) */
            {
                int rr = -1;
                for (i = 0; i < a->rowCount && rr < 0; i++) if (a->rows[i].kind == ROW_NODE && a->rows[i].node == d) rr = i;
                if (rr >= 0) {
                    SendMessageW(a->hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(xx, ut_row_y(a, rr)));
                    pump_while_loading(a, d);
                    pump_ms(20);
                    CHECK(d->expanded == was, L"再次双击还原", L"expanded=%d", d->expanded);
                }
            }
        }
    }

    /* 9. F5 refresh rebuilds the tree from disk */
    SendMessageW(a->hwnd, WM_KEYDOWN, VK_F5, 0);
    for (i = 0; i < 200 && !(a->root && a->root->loadState == LS_LOADED); i++) pump_ms(10);
    pump_ms(30);
    CHECK(a->root && a->root->loadState == LS_LOADED && a->rowCount == r0, L"F5 刷新", L"rows=%d (expect %d) loaded=%d", a->rowCount, r0, a->root ? a->root->loadState : -1);

    /* 10. invalid path shows notice and keeps current tree */
    {
        const wchar_t *beforePath = a->rootPath;
        app_load_path(a, L"Z:\\definitely_missing_folder_xyz");
        pump_ms(20);
        CHECK(a->noticeErr && a->rootPath == beforePath && a->root && a->root->loadState == LS_LOADED, L"无效路径提示", L"notice=%ls", a->notice);
        wfmt(path, 600, L"%ls_06_notice.bmp", prefix);
        ut_save(a, path);
        SendMessageW(a->hwnd, WM_TIMER, TIMER_NOTICE, 0);
        pump_ms(10);
        CHECK(a->notice[0] == 0, L"提示自动清除", L"notice=%.0ls", a->notice);
    }

    /* 11. streaming reveal: with 全部列出 on, refresh a huge folder and watch rows arrive in batches */
    {
        POINT p = rect_center(a->rcChipAll);
        int expected, mid;
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(20);
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_F5, 0);
        for (i = 0; i < 300 && !(a->root && a->root->loadState == LS_LOADED); i++) pump_ms(10);
        mid = a->rowCount;
        expected = 1 + node_count_eligible(a, a->root);
        for (i = 0; i < 800 && a->rowCount < expected; i++) pump_ms(10);
        CHECK(a->rowCount == expected && (expected <= 1000 || mid < expected), L"全部列出下的分批流式显示",
              L"expected=%d mid=%d final=%d", expected, mid, a->rowCount);
        if (expected > 1000) {
            wfmt(path, 600, L"%ls_07_streaming.bmp", prefix);
            ut_save(a, path);
        }
        ut_click(a, p.x, p.y, FALSE);
        pump_ms(20);
    }

    /* 12. reload via path edit: type a new folder and press Enter */
    {
        wchar_t sub[4200];
        Node *dir = NULL;
        for (i = 0; i < a->root->count && !dir; i++) if (a->root->child[i]->isDir) dir = a->root->child[i];
        if (dir) {
            wchar_t *full = node_full_path(dir);
            wfmt(sub, 4200, L"%ls", full);
            free(full);
            SetWindowTextW(a->editPath, sub);
            SendMessageW(a->editPath, WM_KEYDOWN, VK_RETURN, 0);
            for (i = 0; i < 200 && !(a->root && a->root->loadState == LS_LOADED && !wcscmp(a->rootPath, sub)); i++) pump_ms(10);
            CHECK(a->root && a->root->loadState == LS_LOADED && !wcscmp(a->rootPath, sub), L"路径框输入回车切换文件夹",
                  L"rootPath=%ls rows=%d selIsRoot=%d", a->rootPath ? a->rootPath : L"", a->rowCount, a->sel == a->root);
            CHECK(a->sel == a->root && a->scrollRow == 0, L"切换后选中根节点", L"sel=%ls scroll=%d", a->sel ? a->sel->name : L"", a->scrollRow);
        }
    }

    /* ================= 13. sorting / search / file operations ================= */
    {
        wchar_t tmpdir[1024], p[1200];
        static const wchar_t *exp_name[] = { L"Alpha", L"Beta", L"sub", L"a.log", L"b.txt", L"中文字.txt" };
        static const wchar_t *exp_size_desc[] = { L"Alpha", L"Beta", L"sub", L"a.log", L"中文字.txt", L"b.txt" };
        static const wchar_t *exp_size_asc[] = { L"Alpha", L"Beta", L"sub", L"b.txt", L"中文字.txt", L"a.log" };
        static const wchar_t *exp_nofolder[] = { L"a.log", L"Alpha", L"b.txt", L"Beta", L"sub", L"中文字.txt" };
        static const wchar_t *exp_time_desc[] = { L"sub", L"Beta", L"Alpha", L"a.log", L"中文字.txt", L"b.txt" };
        static const wchar_t *exp_time_asc[] = { L"Alpha", L"Beta", L"sub", L"b.txt", L"中文字.txt", L"a.log" };
        static const wchar_t *exp_txt[] = { L"b.txt", L"x.txt", L"z.txt", L"中文字.txt" };

        wfmt(tmpdir, 1024, L"%ls_work", prefix);
        for (i = 0; tmpdir[i]; i++) if (tmpdir[i] == L'/') tmpdir[i] = L'\\';
        ut_rmtree(tmpdir);
        CHECK(CreateDirectoryW(tmpdir, NULL) != 0, L"创建临时工作目录", L"err=%lu dir=%ls",
              (unsigned long)GetLastError(), tmpdir);
        wfmt(p, 1200, L"%ls\\Alpha", tmpdir); CreateDirectoryW(p, NULL);
        wfmt(p, 1200, L"%ls\\Beta", tmpdir); CreateDirectoryW(p, NULL);
        wfmt(p, 1200, L"%ls\\sub", tmpdir); CreateDirectoryW(p, NULL);
        wfmt(p, 1200, L"%ls\\a.log", tmpdir); ut_mkfile(p, 30);
        wfmt(p, 1200, L"%ls\\b.txt", tmpdir); ut_mkfile(p, 10);
        wfmt(p, 1200, L"%ls\\中文字.txt", tmpdir); ut_mkfile(p, 20);
        wfmt(p, 1200, L"%ls\\sub\\x.txt", tmpdir); ut_mkfile(p, 5);
        wfmt(p, 1200, L"%ls\\sub\\z.txt", tmpdir); ut_mkfile(p, 7);
        wfmt(p, 1200, L"%ls\\a.log", tmpdir); ut_set_time(p, 2024, 3, 1, 10, 0);
        wfmt(p, 1200, L"%ls\\b.txt", tmpdir); ut_set_time(p, 2024, 1, 1, 10, 0);
        wfmt(p, 1200, L"%ls\\中文字.txt", tmpdir); ut_set_time(p, 2024, 2, 1, 10, 0);
        wfmt(p, 1200, L"%ls\\sub\\x.txt", tmpdir); ut_set_time(p, 2024, 4, 1, 10, 0);
        wfmt(p, 1200, L"%ls\\sub\\z.txt", tmpdir); ut_set_time(p, 2024, 5, 1, 10, 0);
        wfmt(p, 1200, L"%ls\\Alpha", tmpdir); ut_set_time(p, 2023, 1, 1, 9, 0);
        wfmt(p, 1200, L"%ls\\Beta", tmpdir); ut_set_time(p, 2023, 2, 1, 9, 0);
        wfmt(p, 1200, L"%ls\\sub", tmpdir); ut_set_time(p, 2023, 3, 1, 9, 0);


        app_load_path(a, tmpdir);
        for (i = 0; i < 300 && !(a->root && a->root->loadState == LS_LOADED && a->rootPath && !wcscmp(a->rootPath, tmpdir)); i++)
            pump_ms(10);
        pump_ms(30);
        CHECK(a->root && a->root->loadState == LS_LOADED && a->root->count == 6,
              L"载入临时工作目录", L"state=%d count=%d rows=%d dir=%ls exists=%d rootPath=%ls notice=%ls",
              a->root ? a->root->loadState : -1,
              a->root ? a->root->count : -1, a->rowCount, tmpdir, attrib_of(tmpdir) != INVALID_FILE_ATTRIBUTES,
              a->rootPath ? a->rootPath : L"", a->notice);
        CHECK(ut_names_are(a, exp_name, 6), L"默认排序：名称升序 + 文件夹优先", L"%ls", ut_join_tree(a));

        /* 14. sorting via sort chips and column headers */
        {
            POINT cp = rect_center(a->rcSortSize);
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_SIZE && !a->opt.sortAsc && ut_names_are(a, exp_size_desc, 6),
                  L"点击 大小 排序（默认降序）", L"key=%d asc=%d list=%ls", a->opt.sortKey, a->opt.sortAsc, ut_join_tree(a));
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_SIZE && a->opt.sortAsc && ut_names_are(a, exp_size_asc, 6),
                  L"再点 大小 切换升序", L"asc=%d list=%ls", a->opt.sortAsc, ut_join_tree(a));
            cp = rect_center(a->rcSortName);
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_NAME && a->opt.sortAsc && ut_names_are(a, exp_name, 6),
                  L"点击 名称 排序", L"key=%d list=%ls", a->opt.sortKey, ut_join_tree(a));
            cp = rect_center(a->rcFolderFirst);
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(!a->opt.foldersFirst && ut_names_are(a, exp_nofolder, 6), L"关闭 文件夹优先（混合排序）",
                  L"ff=%d list=%ls", a->opt.foldersFirst, ut_join_tree(a));
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.foldersFirst && ut_names_are(a, exp_name, 6), L"恢复 文件夹优先", L"list=%ls", ut_join_tree(a));
            cp = rect_center(a->rcColTime);
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_TIME && !a->opt.sortAsc && ut_names_are(a, exp_time_desc, 6),
                  L"点击列头 修改时间 排序（默认降序）", L"key=%d asc=%d list=%ls", a->opt.sortKey, a->opt.sortAsc, ut_join_tree(a));
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_TIME && a->opt.sortAsc && ut_names_are(a, exp_time_asc, 6),
                  L"再点列头切换升序", L"asc=%d list=%ls", a->opt.sortAsc, ut_join_tree(a));
            cp = rect_center(a->rcSortName);
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            CHECK(a->opt.sortKey == SORT_NAME && a->opt.sortAsc && a->opt.foldersFirst && ut_names_are(a, exp_name, 6),
                  L"恢复默认排序", L"key=%d list=%ls", a->opt.sortKey, ut_join_tree(a));
        }

        /* 15. search: substring, streaming results, wildcard, navigation, clear */
        SetWindowTextW(a->editSearch, L"txt");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"txt");
        CHECK(a->searchActive && !a->searchRunning && a->hitCount == 4 && ut_hits_are(a, exp_txt, 4),
              L"搜索 txt 命中并排序", L"hits=%d rows=%d list=%ls", a->hitCount, a->rowCount, ut_join_hits(a));
        ut_click(a, ui_scale(a, 400), ut_row_y(a, 1), FALSE);
        pump_ms(20);
        {
            int afterClick = a->selHit;
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_DOWN, 0);
            pump_ms(20);
            CHECK(afterClick == 1 && a->selHit == 2, L"搜索结果点击与方向键选择", L"click->%d down->%d", afterClick, a->selHit);
        }
        SetWindowTextW(a->editSearch, L"*.log");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"*.log");
        CHECK(a->hitCount == 1 && !wcscmp(a->hits[0].name, L"a.log"), L"通配符搜索 *.log", L"hits=%d first=%ls",
              a->hitCount, a->hitCount ? a->hits[0].name : L"");
        SetWindowTextW(a->editSearch, L"sub");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"sub");
        CHECK(a->hitCount == 1 && a->hits[0].isDir && !wcscmp(a->hits[0].rel, L"sub"), L"搜索目录名 sub", L"hits=%d rel=%ls",
              a->hitCount, a->hitCount ? a->hits[0].rel : L"");
        SetWindowTextW(a->editSearch, L"中文");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"中文");
        CHECK(a->hitCount == 1 && !wcscmp(a->hits[0].rel, L"中文字.txt"), L"中文关键词搜索", L"hits=%d rel=%ls",
              a->hitCount, a->hitCount ? a->hits[0].rel : L"");
        SetWindowTextW(a->editSearch, L"zzz_nomatch");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"zzz_nomatch");
        CHECK(a->hitCount == 0 && a->rowCount == 1 && a->rows[0].kind == ROW_EMPTY, L"无结果占位行", L"hits=%d rows=%d kind=%d",
              a->hitCount, a->rowCount, a->rowCount ? a->rows[0].kind : -1);
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
        pump_ms(20);
        {
            wchar_t stxt[64];
            GetWindowTextW(a->editSearch, stxt, 64);
            CHECK(!a->searchActive && a->rowCount == 7 && stxt[0] == 0, L"Esc 清除搜索并返回树", L"active=%d rows=%d searchText=%.0ls",
                  a->searchActive, a->rowCount, stxt);
        }
        SetWindowTextW(a->editSearch, L"b.txt");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"b.txt");
        {
            POINT cp = rect_center(a->rcSearchClear);
            BOOL beforeActive = a->searchActive;
            ut_click(a, cp.x, cp.y, FALSE);
            pump_ms(20);
            wchar_t stxt[64];
            GetWindowTextW(a->editSearch, stxt, 64);
            CHECK(beforeActive && !a->searchActive && a->rowCount == 7 && stxt[0] == 0, L"点击 × 清除搜索", L"active=%d rows=%d text=%.0ls",
                  a->searchActive, a->rowCount, stxt);
        }

        /* 16. file operations on the temp folder */
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_HOME, 0);
        pump_ms(10);
        fileop_new_folder(a);
        {
            BOOL gotRename = FALSE;
            for (i = 0; i < 300 && !gotRename; i++) { pump_ms(10); gotRename = a->renameActive != 0; }
            CHECK(gotRename && a->sel && !wcscmp(a->sel->name, L"新建文件夹"),
                  L"新建文件夹并进入内联重命名", L"rename=%d sel=%ls", a->renameActive, a->sel ? a->sel->name : L"");
            SetWindowTextW(a->editRename, L"新建目录A");
            SendMessageW(a->editRename, WM_KEYDOWN, VK_RETURN, 0);
            pump_ms(50);
            wfmt(p, 1200, L"%ls\\新建目录A", tmpdir);
            CHECK(!a->renameActive && attrib_of(p) != INVALID_FILE_ATTRIBUTES && ut_find_row_node(a, L"新建目录A") >= 0,
                  L"内联重命名提交（新建文件夹）", L"rename=%d exists=%d", a->renameActive, attrib_of(p) != INVALID_FILE_ATTRIBUTES);
        }
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_F2, 0);
        pump_ms(20);
        CHECK(a->renameActive == 1, L"F2 进入内联重命名", L"rename=%d sel=%ls", a->renameActive, a->sel ? a->sel->name : L"");
        SetWindowTextW(a->editRename, L"bad/name");
        SendMessageW(a->editRename, WM_KEYDOWN, VK_RETURN, 0);
        pump_ms(20);
        CHECK(a->renameActive == 1 && a->noticeErr, L"非法名称被拒绝", L"rename=%d notice=%ls", a->renameActive, a->notice);
        SendMessageW(a->editRename, WM_KEYDOWN, VK_ESCAPE, 0);
        pump_ms(20);
        CHECK(a->renameActive == 0, L"Esc 取消重命名", L"rename=%d", a->renameActive);

        {
            int rowA = ut_find_row_node(a, L"a.log");
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            SendMessageW(a->hwnd, WM_KEYDOWN, VK_F2, 0);
            pump_ms(20);
            {
                int sel = a->renameActive;
                BOOL sameBefore = (sel == 1);
                SetWindowTextW(a->editRename, L"renamed.log");
                SendMessageW(a->editRename, WM_KEYDOWN, VK_RETURN, 0);
                pump_ms(60);
                {
                    wchar_t oldp[1200], newp[1200];
                    wfmt(oldp, 1200, L"%ls\\a.log", tmpdir);
                    wfmt(newp, 1200, L"%ls\\renamed.log", tmpdir);
                    CHECK(sameBefore && !a->renameActive && attrib_of(oldp) == INVALID_FILE_ATTRIBUTES &&
                              attrib_of(newp) != INVALID_FILE_ATTRIBUTES && ut_find_row_node(a, L"renamed.log") >= 0,
                          L"重命名文件", L"oldExists=%d newExists=%d row=%d", attrib_of(oldp) != INVALID_FILE_ATTRIBUTES,
                          attrib_of(newp) != INVALID_FILE_ATTRIBUTES, ut_find_row_node(a, L"renamed.log"));
                }
            }
        }
        {
            int rowA = ut_find_row_node(a, L"renamed.log");
            BOOL delOk = FALSE;
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            delOk = fileop_delete_selected(a, FALSE);
            pump_ms(50);
            wfmt(p, 1200, L"%ls\\renamed.log", tmpdir);
            CHECK(delOk && attrib_of(p) == INVALID_FILE_ATTRIBUTES && ut_find_row_node(a, L"renamed.log") < 0 && !a->noticeErr,
                  L"删除文件到回收站", L"ok=%d gone=%d notice=%ls", delOk, attrib_of(p) == INVALID_FILE_ATTRIBUTES, a->notice);
        }

        /* copy b.txt -> Alpha */
        {
            int rowA = ut_find_row_node(a, L"b.txt");
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            fileop_copy_selected(a, FALSE);
            pump_ms(20);
            rowA = ut_find_row_node(a, L"Alpha");
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            fileop_paste(a);
            wfmt(p, 1200, L"%ls\\Alpha\\b.txt", tmpdir);
            for (i = 0; i < 300 && attrib_of(p) == INVALID_FILE_ATTRIBUTES; i++) pump_ms(10);
            pump_ms(180);
            {
                Node *alpha = NULL;
                int rr;
                for (rr = 0; rr < a->root->count; rr++) if (!wcscmp(a->root->child[rr]->name, L"Alpha")) alpha = a->root->child[rr];
                CHECK(attrib_of(p) != INVALID_FILE_ATTRIBUTES && !a->noticeErr, L"复制并粘贴到 Alpha",
                      L"exists=%d notice=%ls", attrib_of(p) != INVALID_FILE_ATTRIBUTES, a->notice);
                if (alpha) {
                    app_toggle(a, alpha);
                    pump_ms(120);
                    CHECK(ut_find_row_node(a, L"b.txt") >= 0, L"粘贴后目标文件夹刷新显示 b.txt", L"rows=%d", a->rowCount);
                    app_toggle(a, alpha);
                    pump_ms(20);
                }
            }
        }
        /* cut sub\x.txt -> Beta */
        {
            Node *sub = NULL, *beta = NULL;
            int rr, rowA;
            for (rr = 0; rr < a->root->count; rr++) {
                if (!wcscmp(a->root->child[rr]->name, L"sub")) sub = a->root->child[rr];
                if (!wcscmp(a->root->child[rr]->name, L"Beta")) beta = a->root->child[rr];
            }
            if (sub) { app_toggle(a, sub); pump_ms(120); }
            rowA = ut_find_row_node(a, L"x.txt");
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            fileop_copy_selected(a, TRUE);
            pump_ms(20);
            if (sub) { app_toggle(a, sub); pump_ms(20); }
            rowA = ut_find_row_node(a, L"Beta");
            if (rowA >= 0) ut_click_row(a, rowA);
            pump_ms(20);
            fileop_paste(a);
            {
                wchar_t srcp[1200], dstp[1200];
                wfmt(srcp, 1200, L"%ls\\sub\\x.txt", tmpdir);
                wfmt(dstp, 1200, L"%ls\\Beta\\x.txt", tmpdir);
                for (i = 0; i < 300 && (attrib_of(dstp) == INVALID_FILE_ATTRIBUTES || attrib_of(srcp) != INVALID_FILE_ATTRIBUTES); i++)
                    pump_ms(10);
                pump_ms(180);
                CHECK(attrib_of(srcp) == INVALID_FILE_ATTRIBUTES && attrib_of(dstp) != INVALID_FILE_ATTRIBUTES,
                      L"剪切并粘贴（移动文件）", L"srcGone=%d dstExists=%d notice=%ls",
                      attrib_of(srcp) == INVALID_FILE_ATTRIBUTES, attrib_of(dstp) != INVALID_FILE_ATTRIBUTES, a->notice);
                if (beta) {
                    if (!beta->expanded) app_toggle(a, beta);
                    for (i = 0; i < 100 && ut_find_row_node(a, L"x.txt") < 0 && beta->loadState == LS_LOADING; i++) pump_ms(10);
                    pump_ms(120);
                    CHECK(ut_find_row_node(a, L"x.txt") >= 0, L"移动后目标文件夹刷新显示 x.txt",
                          L"rows=%d exp=%d state=%d", a->rowCount, beta->expanded, beta->loadState);
                    if (beta->expanded) { app_toggle(a, beta); pump_ms(20); }
                }
            }
        }
        /* rename & delete from search results */
        SetWindowTextW(a->editSearch, L"中文");
        SendMessageW(a->editSearch, WM_KEYDOWN, VK_RETURN, 0);
        ut_wait_search(a, L"中文");
        CHECK(a->searchActive && a->hitCount == 1 && a->selHit == 0, L"搜索“中文”命中 1 项", L"hits=%d sel=%d", a->hitCount, a->selHit);
        SendMessageW(a->hwnd, WM_KEYDOWN, VK_F2, 0);
        pump_ms(20);
        CHECK(a->renameActive == 2, L"搜索结果中 F2 重命名", L"rename=%d", a->renameActive);
        SetWindowTextW(a->editRename, L"中文名.txt");
        SendMessageW(a->editRename, WM_KEYDOWN, VK_RETURN, 0);
        pump_ms(80);
        {
            wchar_t oldp[1200], newp[1200];
            wfmt(oldp, 1200, L"%ls\\中文字.txt", tmpdir);
            wfmt(newp, 1200, L"%ls\\中文名.txt", tmpdir);
            CHECK(!a->renameActive && attrib_of(oldp) == INVALID_FILE_ATTRIBUTES && attrib_of(newp) != INVALID_FILE_ATTRIBUTES &&
                      a->hitCount == 1 && !wcscmp(a->hits[0].name, L"中文名.txt"),
                  L"搜索命中重命名同步", L"hit=%ls oldGone=%d newExists=%d", a->hitCount ? a->hits[0].name : L"",
                  attrib_of(oldp) == INVALID_FILE_ATTRIBUTES, attrib_of(newp) != INVALID_FILE_ATTRIBUTES);
        }
        {
            BOOL delOk = fileop_delete_selected(a, FALSE);
            pump_ms(60);
            wfmt(p, 1200, L"%ls\\中文名.txt", tmpdir);
            CHECK(delOk && attrib_of(p) == INVALID_FILE_ATTRIBUTES && a->searchActive && a->hitCount == 0 &&
                      a->rowCount == 1 && a->rows[0].kind == ROW_EMPTY,
                  L"搜索命中删除同步", L"ok=%d hits=%d rows=%d kind=%d", delOk, a->hitCount, a->rowCount,
                  a->rowCount ? a->rows[0].kind : -1);
        }
        search_clear(a);
        pump_ms(300);

        ut_rmtree(tmpdir);
        CHECK(attrib_of(tmpdir) == INVALID_FILE_ATTRIBUTES, L"清理临时工作目录", L"exists=%d", attrib_of(tmpdir) != INVALID_FILE_ATTRIBUTES);
    }
    wfmt(path, 600, L"%ls_08_searchfile.bmp", prefix);
    ut_save(a, path);

    fprintf(log, "SUMMARY pass=%d fail=%d\n", pass, fail);
    fclose(log);
#undef CHECK
    app_destroy(a);
    return fail == 0 ? 0 : 1;
}

/* ------------------------------------------------------------------- entry */

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
    int argc = 0, rc = 0;
    wchar_t **argv;
    (void)prev; (void)cmd;
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (argv && argc >= 2 && !wcscmp(argv[1], L"--snapshot")) rc = run_snapshot(inst, argc, argv);
    else if (argv && argc >= 2 && !wcscmp(argv[1], L"--export")) rc = run_export(inst, argc, argv);
    else if (argv && argc >= 2 && !wcscmp(argv[1], L"--bench")) rc = run_bench(inst, argc, argv);
    else if (argv && argc >= 2 && !wcscmp(argv[1], L"--find")) rc = run_find(inst, argc, argv);
    else if (argv && argc >= 2 && !wcscmp(argv[1], L"--uitest")) rc = run_uitest(inst, argc, argv);
    else rc = run_gui(inst, argc, argv, show);
    CoUninitialize();
    if (argv) LocalFree(argv);
    return rc;
}
