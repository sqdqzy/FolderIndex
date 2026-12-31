/* ui.c : custom-drawn Win32 interface (header, chips, virtual tree, status bar) */
#define COBJMACROS
#include "app.h"
#include <windowsx.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------------ palette */
#define C_BG           RGB(0xF3, 0xF5, 0xF9)
#define C_SURFACE      RGB(0xFF, 0xFF, 0xFF)
#define C_BORDER       RGB(0xDC, 0xE2, 0xEB)
#define C_BORDER_SOFT  RGB(0xEA, 0xEE, 0xF4)
#define C_TEXT         RGB(0x1B, 0x22, 0x30)
#define C_MUTED        RGB(0x62, 0x6D, 0x80)
#define C_FAINT        RGB(0x96, 0xA0, 0xB0)
#define C_ACCENT       RGB(0x2F, 0x6B, 0xFF)
#define C_ACCENT_H     RGB(0x21, 0x5A, 0xF0)
#define C_ACCENT_D     RGB(0x18, 0x48, 0xC8)
#define C_ACCENT_SOFT  RGB(0xE8, 0xF0, 0xFF)
#define C_ACCENT_BD    RGB(0xB6, 0xCE, 0xFF)
#define C_ACCENT_TX    RGB(0x1D, 0x4E, 0xD8)
#define C_ROW_HOVER    RGB(0xF2, 0xF5, 0xFB)
#define C_ROW_SEL      RGB(0xE2, 0xEC, 0xFF)
#define C_HEAD_BG      RGB(0xF9, 0xFA, 0xFC)
#define C_WARN         RGB(0xC2, 0x41, 0x0C)

/* ------------------------------------------------------------------ basics */
int ui_scale(const App *a, int v) { return MulDiv(v, a->dpi, 96); }

static RECT RWH(int x, int y, int w, int h) {
    RECT r;
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    return r;
}

static void fill(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void hline(HDC dc, int x1, int x2, int y, COLORREF c) {
    SetDCPenColor(dc, c);
    SelectObject(dc, GetStockObject(DC_PEN));
    MoveToEx(dc, x1, y, NULL);
    LineTo(dc, x2, y);
}

/* Uses the stock DC_PEN / DC_BRUSH objects so no GDI handles are allocated per call. */
static void fill_round(HDC dc, RECT r, int rad, COLORREF fillc, COLORREF border, int bw) {
    HGDIOBJ op, ob;
    (void)bw;
    if (rad < 1) rad = 1;
    SetDCBrushColor(dc, fillc);
    SetDCPenColor(dc, border);
    op = SelectObject(dc, GetStockObject(DC_PEN));
    ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad * 2, rad * 2);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

static void dtext(HDC dc, HFONT f, const wchar_t *s, RECT r, COLORREF c, UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}

static int text_w(App *a, HFONT f, const wchar_t *s) {
    HDC dc = GetDC(a->hwnd);
    SIZE sz;
    HGDIOBJ of;
    if (!dc) return (int)wcslen(s) * ui_scale(a, 12);
    of = SelectObject(dc, f);
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, of);
    ReleaseDC(a->hwnd, dc);
    return sz.cx;
}

/* Fast single-line text cell: plain ExtTextOutW when the string fits, DrawTextW + ellipsis otherwise. */
static void dtext_cell(HDC dc, HFONT f, const wchar_t *s, int x, int y, int w, int h, COLORREF c, BOOL right, BOOL ellipsis) {
    HGDIOBJ of;
    SIZE sz;
    int len;
    RECT rr;
    if (w <= 0) return;
    rr.left = x; rr.top = y; rr.right = x + w; rr.bottom = y + h;
    of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    len = (int)wcslen(s);
    if (len > 0 && GetTextExtentPoint32W(dc, s, len, &sz) && sz.cx <= w) {
        int tx = right ? x + w - sz.cx : x;
        ExtTextOutW(dc, tx, y + (h - sz.cy) / 2, ETO_CLIPPED, &rr, s, (UINT)len, NULL);
    } else if (len > 0) {
        DrawTextW(dc, s, len, &rr, DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | (right ? DT_RIGHT : DT_LEFT) |
                                        (ellipsis ? DT_END_ELLIPSIS : DT_NOCLIP));
    }
    SelectObject(dc, of);
}

static int chip_width(App *a, const wchar_t *label) {
    return ui_scale(a, 11 + 14 + 6 + 13) + text_w(a, a->fUI, label);
}

/* small filled triangle used as sort indicator */
static void draw_tri(HDC dc, int cx, int cy, int r, BOOL up, COLORREF col) {
    POINT pts[3];
    if (r < 2) r = 2;
    if (up) {
        pts[0].x = cx - r;     pts[0].y = cy + r / 2 + 1;
        pts[1].x = cx;         pts[1].y = cy - r / 2;
        pts[2].x = cx + r;     pts[2].y = cy + r / 2 + 1;
    } else {
        pts[0].x = cx - r;     pts[0].y = cy - r / 2 - 1;
        pts[1].x = cx;         pts[1].y = cy + r / 2;
        pts[2].x = cx + r;     pts[2].y = cy - r / 2 - 1;
    }
    SetDCBrushColor(dc, col);
    SetDCPenColor(dc, col);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    Polygon(dc, pts, 3);
}

static void draw_magnifier(App *a, HDC dc, int cx, int cy) {
    int r = ui_scale(a, 5);
    int pw = ui_scale(a, 2);
    HPEN pen;
    HGDIOBJ op, ob;
    if (pw < 1) pw = 1;
    pen = CreatePen(PS_SOLID, pw, C_MUTED);
    op = SelectObject(dc, pen);
    ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    MoveToEx(dc, cx + r * 3 / 4, cy + r * 3 / 4, NULL);
    LineTo(dc, cx + r * 3 / 2 + ui_scale(a, 1), cy + r * 3 / 2 + ui_scale(a, 1));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void draw_sort_chip(App *a, HDC dc, RECT rc, const wchar_t *label, BOOL on, BOOL hot, BOOL asc) {
    int h = rc.bottom - rc.top;
    COLORREF bg = on ? C_ACCENT_SOFT : (hot ? RGB(0xEE, 0xF1, 0xF7) : C_SURFACE);
    COLORREF bd = on ? C_ACCENT_BD : (hot ? RGB(0xC7, 0xD0, 0xDE) : RGB(0xDA, 0xE0, 0xEA));
    COLORREF tx = on ? C_ACCENT_TX : RGB(0x46, 0x51, 0x63);
    RECT tr;
    fill_round(dc, rc, h / 2, bg, bd, 1);
    tr = RWH(rc.left + ui_scale(a, 10), rc.top, (rc.right - rc.left) - ui_scale(a, 26), h);
    dtext(dc, a->fUI, label, tr, tx, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_tri(dc, rc.right - ui_scale(a, 11), rc.top + h / 2, ui_scale(a, 4),
             on ? asc : TRUE, on ? C_ACCENT_TX : C_FAINT);
}

/* ------------------------------------------------------------------ icons */
static BOOL ext_in(const wchar_t *e, const wchar_t *list) {
    size_t n = wcslen(e);
    const wchar_t *p = list;
    while (*p) {
        const wchar_t *q = p;
        size_t i;
        BOOL same = TRUE;
        while (*q && *q != L' ') q++;
        if ((size_t)(q - p) == n) {
            for (i = 0; i < n; i++) {
                wchar_t c = e[i];
                if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
                if (c != p[i]) { same = FALSE; break; }
            }
            if (same) return TRUE;
        }
        p = *q ? q + 1 : q;
    }
    return FALSE;
}

static COLORREF ext_color(const wchar_t *name) {
    const wchar_t *e = ext_of(name);
    if (!*e) return RGB(0x8C, 0x9B, 0xB2);
    if (ext_in(e, L"png jpg jpeg gif bmp webp svg ico psd tif tiff heic")) return RGB(0x16, 0xA3, 0x4A);
    if (ext_in(e, L"c h cpp hpp cc hh py js ts jsx tsx java go rs cs json xml html css scss sh bat cmd rb php lua sql yaml yml toml")) return RGB(0x3B, 0x82, 0xF6);
    if (ext_in(e, L"txt md doc docx pdf xls xlsx ppt pptx csv log ini rst")) return RGB(0xF9, 0x73, 0x16);
    if (ext_in(e, L"mp3 wav flac aac ogg m4a mp4 mkv avi mov wmv flv webm")) return RGB(0xEC, 0x48, 0x99);
    if (ext_in(e, L"zip rar 7z tar gz bz2 xz iso cab")) return RGB(0x8B, 0x5C, 0xF6);
    if (ext_in(e, L"exe dll msi sys com")) return RGB(0x0E, 0xA5, 0xE9);
    return RGB(0x8C, 0x9B, 0xB2);
}

static void draw_folder_icon(HDC dc, int x, int y, int s) {
    RECT tab = RWH(x + s * 2 / 16, y + s * 2 / 16, s * 7 / 16, s * 4 / 16);
    RECT body = RWH(x + s * 1 / 16, y + s * 5 / 16, s * 14 / 16, s * 10 / 16);
    int rad = s * 2 / 16; if (rad < 1) rad = 1;
    fill(dc, tab, RGB(0xE2, 0x9A, 0x18));
    fill_round(dc, body, rad, RGB(0xF7, 0xB9, 0x43), RGB(0xE0, 0x98, 0x17), 1);
    fill(dc, RWH(x + s * 3 / 16, y + s * 7 / 16, s * 6 / 16, s / 16 > 1 ? s / 16 : 1), RGB(0xFF, 0xDE, 0x8A));
}

static void draw_file_icon(HDC dc, int x, int y, int s, COLORREF accent) {
    int l = x + s * 3 / 16, t = y + s / 16, w = s * 10 / 16, h = s * 14 / 16;
    int f = w * 4 / 10;
    int barh = s / 8 > 2 ? s / 8 : 2;
    POINT tri[3];

    if (f < 3) f = 3;
    fill_round(dc, RWH(l, t, w, h), s / 16 > 1 ? s / 16 : 1, RGB(255, 255, 255), RGB(0x93, 0xA3, 0xBB), 1);
    tri[0].x = l + w - f; tri[0].y = t + 1;
    tri[1].x = l + w - 1; tri[1].y = t + f;
    tri[2].x = l + w - f; tri[2].y = t + f;
    SetDCBrushColor(dc, RGB(0xCB, 0xD6, 0xE5));
    SetDCPenColor(dc, RGB(0x93, 0xA3, 0xBB));
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    Polygon(dc, tri, 3);
    fill(dc, RWH(l + w * 2 / 10, t + h * 55 / 100, w * 5 / 10, barh), accent);
}

static void draw_chevron(App *a, HDC dc, int x, int y, int rowH, BOOL expanded, BOOL strong) {
    int cx = x + ui_scale(a, 9), cy = y + rowH / 2, r = ui_scale(a, 4);
    int pw = ui_scale(a, 2);
    POINT pts[3];
    HPEN pen;
    HGDIOBJ op;
    if (pw < 1) pw = 1;
    if (expanded) {
        pts[0].x = cx - r;     pts[0].y = cy - r / 2;
        pts[1].x = cx;         pts[1].y = cy + r / 2;
        pts[2].x = cx + r;     pts[2].y = cy - r / 2;
    } else {
        pts[0].x = cx - r / 2; pts[0].y = cy - r;
        pts[1].x = cx + r / 2; pts[1].y = cy;
        pts[2].x = cx - r / 2; pts[2].y = cy + r;
    }
    pen = CreatePen(PS_SOLID, pw, strong ? C_TEXT : C_MUTED);
    op = SelectObject(dc, pen);
    Polyline(dc, pts, 3);
    SelectObject(dc, op);
    DeleteObject(pen);
}

/* ------------------------------------------------------------------ layout */
static void rename_place_edit(App *a);

static void move_edits(App *a) {
    if (!a->editPath) return;
    {
        int pad = ui_scale(a, 12);
        SetWindowPos(a->editPath, NULL, a->rcPath.left + pad, a->rcPath.top + ui_scale(a, 6),
                     (a->rcPath.right - a->rcPath.left) - pad * 2, ui_scale(a, 22),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (a->editSearch) {
        int sx = a->rcSearch.left + ui_scale(a, 30);
        int sy = a->rcSearch.top + ui_scale(a, 6);
        int sw = (a->rcSearch.right - ui_scale(a, 28)) - sx;
        if (sw < ui_scale(a, 20)) sw = ui_scale(a, 20);
        SetWindowPos(a->editSearch, NULL, sx, sy, sw, ui_scale(a, 22), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetWindowPos(a->editThr, NULL, a->rcThr.left + 3, a->rcThr.top + 2,
                 (a->rcThr.right - a->rcThr.left) - 6, (a->rcThr.bottom - a->rcThr.top) - 4,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(a->editFirst, NULL, a->rcFirst.left + 3, a->rcFirst.top + 2,
                 (a->rcFirst.right - a->rcFirst.left) - 6, (a->rcFirst.bottom - a->rcFirst.top) - 4,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    if (a->editRename && a->renameActive) rename_place_edit(a);
}

void ui_update_scrollbar(App *a) {
    int viewH = a->treeBottom - a->rowsTop;
    int rowH = ui_scale(a, ROW_H);
    int total = a->rowCount;
    int trackTop = a->rowsTop + ui_scale(a, 4);
    int trackBot = a->treeBottom - ui_scale(a, 4);
    int trackH = trackBot - trackTop;
    int contentH = total * rowH;

    a->rcTrack = RWH(a->W - ui_scale(a, 14), trackTop, ui_scale(a, 14), trackH > 0 ? trackH : 0);
    if (total <= 0 || viewH <= 0 || contentH <= viewH || trackH <= 0) {
        a->sbVisible = FALSE;
        SetRectEmpty(&a->rcThumb);
        return;
    }
    a->sbVisible = TRUE;
    {
        int thumbH = MulDiv(trackH, viewH, contentH);
        int visRows = viewH / rowH;
        int maxScroll, pos;
        if (visRows < 1) visRows = 1;
        maxScroll = total - visRows;
        if (maxScroll < 0) maxScroll = 0;
        if (thumbH < ui_scale(a, 36)) thumbH = ui_scale(a, 36);
        if (thumbH > trackH) thumbH = trackH;
        pos = maxScroll > 0 ? MulDiv(trackH - thumbH, a->scrollRow, maxScroll) : 0;
        if (pos < 0) pos = 0;
        if (pos > trackH - thumbH) pos = trackH - thumbH;
        a->rcThumb = RWH(a->W - ui_scale(a, 11), trackTop + pos, ui_scale(a, 6), thumbH);
    }
}

void ui_layout(App *a) {
    int W = a->W, H = a->H, M = ui_scale(a, 16);
    int row1Y = ui_scale(a, 14), row1H = ui_scale(a, 34);
    int btnW = ui_scale(a, 84), gap = ui_scale(a, 8);
    int pickW = ui_scale(a, 128);
    int searchW = ui_scale(a, 232);
    int x, y2, h2, y3, h3, treeTop, right;

    a->rcPick = RWH(M, row1Y, pickW, row1H);
    a->rcRefresh = RWH(W - M - btnW, row1Y, btnW, row1H);
    a->rcExport = RWH(W - M - btnW - gap - btnW, row1Y, btnW, row1H);
    a->rcSearch = RWH(a->rcExport.left - ui_scale(a, 10) - searchW, row1Y, searchW, row1H);
    {
        int cw = ui_scale(a, 26);
        a->rcSearchClear = RWH(a->rcSearch.right - cw - ui_scale(a, 4), row1Y + (row1H - cw) / 2, cw, cw);
    }
    x = M + pickW + ui_scale(a, 10);
    a->rcPath = RWH(x, row1Y, a->rcSearch.left - ui_scale(a, 10) - x, row1H);

    y2 = ui_scale(a, 58);
    h2 = ui_scale(a, 28);
    x = M;
    a->rcChipTime = RWH(x, y2, chip_width(a, L"修改时间"), h2); x = a->rcChipTime.right + gap;
    a->rcChipSize = RWH(x, y2, chip_width(a, L"文件大小"), h2); x = a->rcChipSize.right + gap;
    a->rcChipType = RWH(x, y2, chip_width(a, L"类型"), h2);     x = a->rcChipType.right + gap;
    a->rcChipHidden = RWH(x, y2, chip_width(a, L"隐藏项目"), h2);

    {
        int chipAllW = chip_width(a, L"全部列出");
        int ew = ui_scale(a, 48), eg = ui_scale(a, 6);
        int w1 = text_w(a, a->fSmall, L"条目超过");
        int w2 = text_w(a, a->fSmall, L"时仅显示前");
        int w3 = text_w(a, a->fSmall, L"项");
        int cx = W - M - chipAllW - ui_scale(a, 16);
        a->rcChipAll = RWH(W - M - chipAllW, y2, chipAllW, h2);
        cx -= w3; a->rcLbl3 = RWH(cx, y2, w3, h2); cx -= eg;
        cx -= ew; a->rcFirst = RWH(cx, y2 + ui_scale(a, 3), ew, h2 - ui_scale(a, 6)); cx -= eg;
        cx -= w2; a->rcLbl2 = RWH(cx, y2, w2, h2); cx -= eg;
        cx -= ew; a->rcThr = RWH(cx, y2 + ui_scale(a, 3), ew, h2 - ui_scale(a, 6)); cx -= eg;
        cx -= w1; a->rcLbl1 = RWH(cx, y2, w1, h2);
    }

    /* row 3: sort chips on the left, quick operation buttons on the right */
    y3 = ui_scale(a, 93);
    h3 = ui_scale(a, 28);
    {
        int tw = text_w(a, a->fSmall, L"排序：");
        int sg = ui_scale(a, 4);
        x = M;
        a->rcLblSort = RWH(x, y3, tw, h3);
        x += tw + ui_scale(a, 2);
        a->rcSortName = RWH(x, y3, text_w(a, a->fUI, L"名称") + ui_scale(a, 38), h3);
        x = a->rcSortName.right + sg;
        a->rcSortSize = RWH(x, y3, text_w(a, a->fUI, L"大小") + ui_scale(a, 38), h3);
        x = a->rcSortSize.right + sg;
        a->rcSortTime = RWH(x, y3, text_w(a, a->fUI, L"修改时间") + ui_scale(a, 38), h3);
        x = a->rcSortTime.right + sg;
        a->rcSortType = RWH(x, y3, text_w(a, a->fUI, L"类型") + ui_scale(a, 38), h3);
        x = a->rcSortType.right + ui_scale(a, 8);
        a->rcFolderFirst = RWH(x, y3, chip_width(a, L"文件夹优先"), h3);
    }
    {
        int wNew = ui_scale(a, 92), wRen = ui_scale(a, 68), wDel = ui_scale(a, 56), og = ui_scale(a, 6);
        a->rcOpDelete = RWH(W - M - wDel, y3, wDel, h3);
        a->rcOpRename = RWH(a->rcOpDelete.left - og - wRen, y3, wRen, h3);
        a->rcOpNew = RWH(a->rcOpRename.left - og - wNew, y3, wNew, h3);
    }

    treeTop = ui_scale(a, 128);
    a->treeTop = treeTop;
    a->treeBottom = H - ui_scale(a, 30);
    a->rowsTop = treeTop + ui_scale(a, 32);
    a->rcTree = RWH(0, a->treeTop, W, a->treeBottom - a->treeTop);
    a->rcColHead = RWH(0, a->treeTop, W, ui_scale(a, 32));
    a->rcRows = RWH(0, a->rowsTop, W, a->treeBottom - a->rowsTop);
    a->rcStatus = RWH(0, H - ui_scale(a, 30), W, ui_scale(a, 30));
    {
        int cy = a->treeTop + (a->treeBottom - a->treeTop) / 2;
        a->rcWelcomeBtn = RWH(W / 2 - ui_scale(a, 96), cy + ui_scale(a, 66), ui_scale(a, 192), ui_scale(a, 42));
    }
    {
        right = W - M;
        a->colSizeX = a->colTimeX = a->colTypeX = -1;
        if (a->opt.showType) { a->colTypeX = right - ui_scale(a, 112); right = a->colTypeX; }
        if (a->opt.showTime) { a->colTimeX = right - ui_scale(a, 158); right = a->colTimeX; }
        if (a->opt.showSize) { a->colSizeX = right - ui_scale(a, 100); right = a->colSizeX; }
        a->nameRight = right - ui_scale(a, 8);
    }
    {
        int chH = ui_scale(a, 32);
        int rightBound = W - ui_scale(a, 4);
        a->rcColName = RWH(ui_scale(a, 4), treeTop, a->nameRight - ui_scale(a, 4), chH);
        if (a->colSizeX >= 0) {
            int rb = a->colTimeX >= 0 ? a->colTimeX : (a->colTypeX >= 0 ? a->colTypeX : rightBound);
            int left = a->colSizeX - ui_scale(a, 4);
            a->rcColSize = RWH(left, treeTop, rb - left, chH);
        } else {
            SetRectEmpty(&a->rcColSize);
        }
        if (a->colTimeX >= 0) {
            int rb = a->colTypeX >= 0 ? a->colTypeX : rightBound;
            a->rcColTime = RWH(a->colTimeX, treeTop, rb - a->colTimeX, chH);
        } else {
            SetRectEmpty(&a->rcColTime);
        }
        if (a->colTypeX >= 0) {
            a->rcColType = RWH(a->colTypeX, treeTop, rightBound - a->colTypeX, chH);
        } else {
            SetRectEmpty(&a->rcColType);
        }
    }
    move_edits(a);
    ui_update_scrollbar(a);
}

/* ------------------------------------------------------------------ widgets */
static void draw_checkbox(HDC dc, int bx, int by, int bs, BOOL on) {
    RECT b = RWH(bx, by, bs, bs);
    if (on) {
        HPEN pen;
        HGDIOBJ op;
        POINT pts[3];
        fill_round(dc, b, 4, C_ACCENT, C_ACCENT, 1);
        pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
        op = SelectObject(dc, pen);
        pts[0].x = bx + bs * 22 / 100; pts[0].y = by + bs * 52 / 100;
        pts[1].x = bx + bs * 43 / 100; pts[1].y = by + bs * 72 / 100;
        pts[2].x = bx + bs * 78 / 100; pts[2].y = by + bs * 30 / 100;
        Polyline(dc, pts, 3);
        SelectObject(dc, op);
        DeleteObject(pen);
    } else {
        fill_round(dc, b, 4, C_SURFACE, RGB(0xB4, 0xBE, 0xCE), 1);
    }
}

static void draw_primary_btn(App *a, HDC dc, RECT rc, const wchar_t *label, BOOL hot, BOOL pressed) {
    COLORREF c = pressed ? C_ACCENT_D : (hot ? C_ACCENT_H : C_ACCENT);
    fill_round(dc, rc, ui_scale(a, 8), c, c, 1);
    dtext(dc, a->fSemi, label, rc, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void draw_secondary_btn(App *a, HDC dc, RECT rc, const wchar_t *label, BOOL hot, BOOL pressed) {
    COLORREF bg = pressed ? RGB(0xE3, 0xE8, 0xF1) : (hot ? RGB(0xED, 0xF0, 0xF6) : C_SURFACE);
    COLORREF bd = hot ? RGB(0xC7, 0xD0, 0xDE) : C_BORDER;
    fill_round(dc, rc, ui_scale(a, 8), bg, bd, 1);
    dtext(dc, a->fUI, label, rc, C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void draw_chip(App *a, HDC dc, RECT rc, const wchar_t *label, BOOL on, BOOL hot) {
    int h = rc.bottom - rc.top;
    int bs = ui_scale(a, 14);
    COLORREF bg = on ? C_ACCENT_SOFT : (hot ? RGB(0xEE, 0xF1, 0xF7) : C_SURFACE);
    COLORREF bd = on ? C_ACCENT_BD : (hot ? RGB(0xC7, 0xD0, 0xDE) : RGB(0xDA, 0xE0, 0xEA));
    int bx = rc.left + ui_scale(a, 11), by = rc.top + (h - bs) / 2;
    RECT tr;
    fill_round(dc, rc, h / 2, bg, bd, 1);
    draw_checkbox(dc, bx, by, bs, on);
    tr = RWH(bx + bs + ui_scale(a, 6), rc.top, rc.right - (bx + bs + ui_scale(a, 6)) - ui_scale(a, 4), h);
    dtext(dc, a->fUI, label, tr, on ? C_ACCENT_TX : RGB(0x46, 0x51, 0x63), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static void draw_num_box(App *a, HDC dc, RECT rc, BOOL focused) {
    fill_round(dc, rc, ui_scale(a, 7), C_SURFACE, focused ? C_ACCENT : RGB(0xC9, 0xD2, 0xE0), focused ? 2 : 1);
}

/* ------------------------------------------------------------------ header */
static BOOL search_edit_has_text(App *a) {
    return a->editSearch && GetWindowTextLengthW(a->editSearch) > 0;
}

static void draw_search_box(App *a, HDC dc) {
    BOOL focused = (a->focusEdit == 4);
    COLORREF bd = focused ? C_ACCENT : (a->searchActive ? C_ACCENT_BD : C_BORDER);
    fill_round(dc, a->rcSearch, ui_scale(a, 8), C_SURFACE, bd, focused ? 2 : 1);
    draw_magnifier(a, dc, a->rcSearch.left + ui_scale(a, 16),
                   a->rcSearch.top + (a->rcSearch.bottom - a->rcSearch.top) / 2);
    if (search_edit_has_text(a)) {
        BOOL hot = (a->hot == HIT_SEARCH_CLEAR);
        int cx = (a->rcSearchClear.left + a->rcSearchClear.right) / 2;
        int cy = (a->rcSearchClear.top + a->rcSearchClear.bottom) / 2;
        int d = ui_scale(a, 4);
        int pw = ui_scale(a, 2);
        HPEN pen;
        HGDIOBJ op;
        if (pw < 1) pw = 1;
        if (hot) fill_round(dc, a->rcSearchClear, ui_scale(a, 12), RGB(0xE6, 0xEC, 0xF6),
                            RGB(0xE6, 0xEC, 0xF6), 1);
        pen = CreatePen(PS_SOLID, pw, hot ? C_TEXT : C_MUTED);
        op = SelectObject(dc, pen);
        MoveToEx(dc, cx - d, cy - d, NULL);
        LineTo(dc, cx + d + 1, cy + d + 1);
        MoveToEx(dc, cx + d, cy - d, NULL);
        LineTo(dc, cx - d - 1, cy + d + 1);
        SelectObject(dc, op);
        DeleteObject(pen);
    }
}

static void draw_header(App *a, HDC dc) {
    draw_primary_btn(a, dc, a->rcPick, L"选择文件夹", a->hot == HIT_PICK, a->active == HIT_PICK);
    fill_round(dc, a->rcPath, ui_scale(a, 8), C_SURFACE, a->focusEdit == 1 ? C_ACCENT : C_BORDER,
               a->focusEdit == 1 ? 2 : 1);
    draw_search_box(a, dc);
    draw_secondary_btn(a, dc, a->rcRefresh, L"刷新", a->hot == HIT_REFRESH, a->active == HIT_REFRESH);
    draw_secondary_btn(a, dc, a->rcExport, L"导出", a->hot == HIT_EXPORT, a->active == HIT_EXPORT);

    draw_chip(a, dc, a->rcChipTime, L"修改时间", a->opt.showTime, a->hot == HIT_CHIP_TIME);
    draw_chip(a, dc, a->rcChipSize, L"文件大小", a->opt.showSize, a->hot == HIT_CHIP_SIZE);
    draw_chip(a, dc, a->rcChipType, L"类型", a->opt.showType, a->hot == HIT_CHIP_TYPE);
    draw_chip(a, dc, a->rcChipHidden, L"隐藏项目", a->opt.showHidden, a->hot == HIT_CHIP_HIDDEN);

    dtext(dc, a->fSmall, L"条目超过", a->rcLbl1, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_num_box(a, dc, a->rcThr, a->focusEdit == 2);
    dtext(dc, a->fSmall, L"时仅显示前", a->rcLbl2, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_num_box(a, dc, a->rcFirst, a->focusEdit == 3);
    dtext(dc, a->fSmall, L"项", a->rcLbl3, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_chip(a, dc, a->rcChipAll, L"全部列出", a->opt.showAll, a->hot == HIT_CHIP_ALL);

    /* row 3 */
    dtext(dc, a->fSmall, L"排序：", a->rcLblSort, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_sort_chip(a, dc, a->rcSortName, L"名称", a->opt.sortKey == SORT_NAME, a->hot == HIT_SORT_NAME, a->opt.sortAsc);
    draw_sort_chip(a, dc, a->rcSortSize, L"大小", a->opt.sortKey == SORT_SIZE, a->hot == HIT_SORT_SIZE, a->opt.sortAsc);
    draw_sort_chip(a, dc, a->rcSortTime, L"修改时间", a->opt.sortKey == SORT_TIME, a->hot == HIT_SORT_TIME, a->opt.sortAsc);
    draw_sort_chip(a, dc, a->rcSortType, L"类型", a->opt.sortKey == SORT_TYPE, a->hot == HIT_SORT_TYPE, a->opt.sortAsc);
    draw_chip(a, dc, a->rcFolderFirst, L"文件夹优先", a->opt.foldersFirst, a->hot == HIT_FOLDER_FIRST);
    draw_secondary_btn(a, dc, a->rcOpNew, L"新建文件夹", a->hot == HIT_OP_NEW, a->active == HIT_OP_NEW);
    draw_secondary_btn(a, dc, a->rcOpRename, L"重命名", a->hot == HIT_OP_RENAME, a->active == HIT_OP_RENAME);
    draw_secondary_btn(a, dc, a->rcOpDelete, L"删除", a->hot == HIT_OP_DELETE, a->active == HIT_OP_DELETE);

    hline(dc, 0, a->W, a->treeTop - 1, C_BORDER);
}

/* ------------------------------------------------------------------ welcome */
static void draw_welcome(App *a, HDC dc) {
    int W = a->W;
    int cx = W / 2;
    int cy = a->treeTop + (a->treeBottom - a->treeTop) / 2;
    int tile = ui_scale(a, 88);
    RECT rt = RWH(cx - tile / 2, cy - ui_scale(a, 132), tile, tile);
    RECT tr;
    fill_round(dc, rt, ui_scale(a, 22), RGB(0xE6, 0xEE, 0xFF), RGB(0xD6, 0xE3, 0xFF), 1);
    draw_folder_icon(dc, cx - ui_scale(a, 25), rt.top + ui_scale(a, 21), ui_scale(a, 50));
    tr = RWH(cx - ui_scale(a, 340), cy - ui_scale(a, 22), ui_scale(a, 680), ui_scale(a, 38));
    dtext(dc, a->fTitle, L"选择一个文件夹开始索引", tr, C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    tr = RWH(cx - ui_scale(a, 380), cy + ui_scale(a, 20), ui_scale(a, 760), ui_scale(a, 24));
    dtext(dc, a->fUI, L"在上方输入或粘贴路径后回车，也可以把文件夹直接拖进窗口", tr, C_MUTED,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    draw_primary_btn(a, dc, a->rcWelcomeBtn, L"选择文件夹…", a->hot == HIT_WELCOME_PICK, a->active == HIT_WELCOME_PICK);
}

/* -------------------------------------------------------------------- tree */
static void err_text(DWORD err, wchar_t *out, int cch) {
    const wchar_t *m = NULL;
    switch (err) {
        case ERROR_ACCESS_DENIED:     m = L"拒绝访问"; break;
        case ERROR_PATH_NOT_FOUND:    m = L"找不到路径"; break;
        case ERROR_FILE_NOT_FOUND:    m = L"找不到文件夹"; break;
        case ERROR_SHARING_VIOLATION: m = L"文件被占用"; break;
        default: break;
    }
    if (m) wfmt(out, cch, L"无法访问：%ls", m);
    else   wfmt(out, cch, L"无法访问（错误 %u）", (unsigned)err);
}

/* Draws a search hit's name (with the matched substring highlighted) followed by
   its location relative to the search root in faint text. */
static void draw_hit_name(App *a, HDC dc, const SearchHit *h, int x, int y, int rowH, int maxW) {
    HGDIOBJ of = SelectObject(dc, a->fRow);
    SIZE sz;
    int nlen = (int)wcslen(h->name), idx = -1, cy;
    BOOL hasRange = FALSE;
    if (a->searchQuery && a->searchQuery[0] &&
        !wcschr(a->searchQuery, L'*') && !wcschr(a->searchQuery, L'?')) {
        hasRange = wcsistr(h->name, a->searchQuery, &idx);
    }
    GetTextExtentPoint32W(dc, h->name, nlen, &sz);
    if (sz.cx <= maxW && !(hasRange && idx >= 0 && idx >= nlen)) {
        cy = y + (rowH - sz.cy) / 2;
        SetBkMode(dc, TRANSPARENT);
        if (hasRange && idx >= 0) {
            int qlen = (int)wcslen(a->searchQuery);
            int cx = x;
            SIZE part;
            if (idx + qlen > nlen) qlen = nlen - idx;
            if (idx > 0) {
                SetTextColor(dc, C_TEXT);
                ExtTextOutW(dc, cx, cy, 0, NULL, h->name, (UINT)idx, NULL);
                GetTextExtentPoint32W(dc, h->name, idx, &part);
                cx += part.cx;
            }
            if (qlen > 0) {
                SetTextColor(dc, C_ACCENT_TX);
                ExtTextOutW(dc, cx, cy, 0, NULL, h->name + idx, (UINT)qlen, NULL);
                GetTextExtentPoint32W(dc, h->name + idx, qlen, &part);
                cx += part.cx;
            }
            if (idx + qlen < nlen) {
                SetTextColor(dc, C_TEXT);
                ExtTextOutW(dc, cx, cy, 0, NULL, h->name + idx + qlen, (UINT)(nlen - idx - qlen), NULL);
            }
        } else {
            SetTextColor(dc, C_TEXT);
            ExtTextOutW(dc, x, cy, 0, NULL, h->name, (UINT)nlen, NULL);
        }
        SelectObject(dc, of);
        if (wcscmp(h->rel, h->name) != 0) {
            int pw = maxW - sz.cx - ui_scale(a, 10);
            if (pw > ui_scale(a, 36)) {
                dtext_cell(dc, a->fSmall, h->rel, x + sz.cx + ui_scale(a, 10), y, pw, rowH,
                           C_FAINT, FALSE, TRUE);
            }
        }
        return;
    }
    SelectObject(dc, of);
    dtext_cell(dc, a->fRow, h->name, x, y, maxW, rowH, C_TEXT, FALSE, TRUE);
}

static void draw_hit_row(App *a, HDC dc, Row *r, int y, int rowH, BOOL sel, BOOL hov) {
    SearchHit *h = &a->hits[r->aux];
    int x = ui_scale(a, 12), tx = x + ui_scale(a, 40);
    int ix = x + ui_scale(a, 18), iy = y + (rowH - ui_scale(a, 16)) / 2;
    if (sel) {
        fill(dc, RWH(0, y, a->W, rowH), C_ROW_SEL);
        fill(dc, RWH(0, y, ui_scale(a, 3), rowH), C_ACCENT);
    } else if (hov) {
        fill(dc, RWH(0, y, a->W, rowH), C_ROW_HOVER);
    }
    if (h->isDir) draw_folder_icon(dc, ix, iy, ui_scale(a, 16));
    else draw_file_icon(dc, ix, iy, ui_scale(a, 16), ext_color(h->name));
    if (a->nameRight - tx > ui_scale(a, 8))
        draw_hit_name(a, dc, h, tx, y, rowH, a->nameRight - tx);
    if (a->colSizeX >= 0) {
        wchar_t buf[48];
        buf[0] = 0;
        if (!h->isDir) fmt_size(h->size, buf, 48);
        dtext_cell(dc, a->fRow, buf, a->colSizeX, y, ui_scale(a, 100) - ui_scale(a, 16), rowH, C_MUTED, TRUE, FALSE);
    }
    if (a->colTimeX >= 0) {
        wchar_t buf[48];
        fmt_time(h->mtime, buf, 48);
        dtext_cell(dc, a->fRow, buf, a->colTimeX + ui_scale(a, 6), y, ui_scale(a, 150), rowH, C_MUTED, FALSE, FALSE);
    }
    if (a->colTypeX >= 0) {
        wchar_t buf[48];
        type_text_parts(h->isDir, h->isLink, h->name, buf, 48);
        dtext_cell(dc, a->fSmall, buf, a->colTypeX + ui_scale(a, 6), y, ui_scale(a, 110), rowH, C_MUTED, FALSE, TRUE);
    }
}

static void draw_row(App *a, HDC dc, int index, int y, int rowH) {
    Row *r = &a->rows[index];
    BOOL sel = (r->kind == ROW_NODE && r->node == a->sel) ||
               (r->kind == ROW_HIT && r->aux == a->selHit);
    BOOL hov = (a->hoverRow == index);
    int x = ui_scale(a, 12);
    int tx;

    if (r->kind == ROW_HIT) {
        draw_hit_row(a, dc, r, y, rowH, sel, hov);
        return;
    }
    x += r->depth * ui_scale(a, 19);
    tx = x + ui_scale(a, 18) + ui_scale(a, 16) + ui_scale(a, 6);

    if (sel)      fill(dc, RWH(0, y, a->W, rowH), C_ROW_SEL);
    else if (hov) fill(dc, RWH(0, y, a->W, rowH), C_ROW_HOVER);
    if (sel)      fill(dc, RWH(0, y, ui_scale(a, 3), rowH), C_ACCENT);

    if (r->kind == ROW_NODE) {
        Node *n = r->node;
        int ix = x + ui_scale(a, 18), iy = y + (rowH - ui_scale(a, 16)) / 2;
        if (n->isDir) draw_chevron(a, dc, x, y, rowH, n->expanded, hov || sel);
        if (n->isDir) draw_folder_icon(dc, ix, iy, ui_scale(a, 16));
        else          draw_file_icon(dc, ix, iy, ui_scale(a, 16), ext_color(n->name));

        if (a->nameRight - tx > ui_scale(a, 8)) {
            dtext_cell(dc, a->fRow, n->name, tx, y, a->nameRight - tx, rowH, C_TEXT, FALSE, TRUE);
        }
        if (a->colSizeX >= 0) {
            wchar_t buf[48];
            buf[0] = 0;
            if (!n->isDir) fmt_size(n->size, buf, 48);
            dtext_cell(dc, a->fRow, buf, a->colSizeX, y, ui_scale(a, 100) - ui_scale(a, 16), rowH, C_MUTED, TRUE, FALSE);
        }
        if (a->colTimeX >= 0) {
            wchar_t buf[48];
            fmt_time(n->mtime, buf, 48);
            dtext_cell(dc, a->fRow, buf, a->colTimeX + ui_scale(a, 6), y, ui_scale(a, 150), rowH, C_MUTED, FALSE, FALSE);
        }
        if (a->colTypeX >= 0) {
            wchar_t buf[48];
            type_text(n, buf, 48);
            dtext_cell(dc, a->fSmall, buf, a->colTypeX + ui_scale(a, 6), y, ui_scale(a, 110), rowH, C_MUTED, FALSE, TRUE);
        }
    } else {
        wchar_t buf[160];
        COLORREF col;
        switch (r->kind) {
            case ROW_MORE:
                wfmt(buf, 160, L"… 还有 %d 项未显示（点击展开全部）", r->hidden);
                col = hov ? C_ACCENT : RGB(0x54, 0x63, 0x7E);
                break;
            case ROW_LOADING:
                wfmt(buf, 160, a->searchActive ? L"正在搜索…" : L"正在读取…");
                col = C_FAINT;
                break;
            case ROW_EMPTY:
                wfmt(buf, 160, a->searchActive ? L"没有找到匹配的项目" : L"（空文件夹）");
                col = C_FAINT;
                break;
            default:
                err_text(r->node ? r->node->loadErr : 0, buf, 160);
                col = C_WARN;
                break;
        }
        dtext_cell(dc, a->fRow, buf, tx, y, a->nameRight - tx, rowH, col, FALSE, TRUE);
    }
}

static void draw_col_label(App *a, HDC dc, RECT rc, const wchar_t *label, BOOL rightAlign,
                           BOOL active, BOOL asc, BOOL hot) {
    int tw = text_w(a, a->fSmall, label);
    int ah = ui_scale(a, 12);
    int h = rc.bottom - rc.top;
    int cy = rc.top + h / 2;
    COLORREF col = active ? C_TEXT : (hot ? C_MUTED : C_FAINT);
    if (rightAlign) {
        int xr = rc.right - (active ? ah : 0);
        dtext_cell(dc, a->fSmall, label, xr - tw, rc.top, tw + 1, h, col, FALSE, FALSE);
        if (active) draw_tri(dc, rc.right - ui_scale(a, 6), cy, ui_scale(a, 4), asc, C_ACCENT);
    } else {
        dtext_cell(dc, a->fSmall, label, rc.left, rc.top, tw + 1, h, col, FALSE, FALSE);
        if (active) draw_tri(dc, rc.left + tw + ui_scale(a, 8), cy, ui_scale(a, 4), asc, C_ACCENT);
    }
}

static void draw_colhead(App *a, HDC dc) {
    RECT h = a->rcColHead;
    RECT r;
    fill(dc, h, C_HEAD_BG);
    hline(dc, 0, a->W, h.bottom - 1, C_BORDER_SOFT);
    r = a->rcColName;
    r.left += ui_scale(a, 10);
    draw_col_label(a, dc, r, a->searchActive ? L"搜索结果" : L"名称", FALSE,
                   a->opt.sortKey == SORT_NAME, a->opt.sortAsc, a->hot == HIT_COL_NAME);
    if (a->colSizeX >= 0) {
        draw_col_label(a, dc, a->rcColSize, L"大小", TRUE,
                       a->opt.sortKey == SORT_SIZE, a->opt.sortAsc, a->hot == HIT_COL_SIZE);
    }
    if (a->colTimeX >= 0) {
        r = a->rcColTime;
        r.left += ui_scale(a, 6);
        draw_col_label(a, dc, r, L"修改时间", FALSE,
                       a->opt.sortKey == SORT_TIME, a->opt.sortAsc, a->hot == HIT_COL_TIME);
    }
    if (a->colTypeX >= 0) {
        r = a->rcColType;
        r.left += ui_scale(a, 6);
        draw_col_label(a, dc, r, L"类型", FALSE,
                       a->opt.sortKey == SORT_TYPE, a->opt.sortAsc, a->hot == HIT_COL_TYPE);
    }
}

static void draw_tree(App *a, HDC dc) {
    int rowH = ui_scale(a, ROW_H);
    int i;
    fill(dc, a->rcTree, C_SURFACE);
    draw_colhead(a, dc);
    {
        int save = SaveDC(dc);
        int vis = (a->treeBottom - a->rowsTop) / rowH + 1;
        IntersectClipRect(dc, 0, a->rowsTop, a->W, a->treeBottom);
        for (i = a->scrollRow; i < a->rowCount && i < a->scrollRow + vis; i++) {
            int y = a->rowsTop + (i - a->scrollRow) * rowH;
            if (y >= a->treeBottom) break;
            draw_row(a, dc, i, y, rowH);
        }
        RestoreDC(dc, save);
    }
    if (a->sbVisible) {
        COLORREF c = (a->sbDragging || a->sbHot) ? RGB(0x9E, 0xAA, 0xBD) : RGB(0xC7, 0xCF, 0xDB);
        fill_round(dc, a->rcThumb, (a->rcThumb.right - a->rcThumb.left) / 2, c, c, 1);
    }
}

static void draw_status(App *a, HDC dc) {
    RECT s = a->rcStatus;
    RECT tr;
    int leftW;
    fill(dc, s, C_BG);
    hline(dc, 0, a->W, s.top, C_BORDER);
    leftW = a->W * 62 / 100;
    if (a->notice[0]) {
        tr = RWH(ui_scale(a, 16), s.top, a->W - ui_scale(a, 32), s.bottom - s.top);
        dtext(dc, a->fSmall, a->notice, tr, a->noticeErr ? C_WARN : C_MUTED,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else if (a->searchActive) {
        wchar_t buf[700], part[200];
        wfmt(buf, 700, L"搜索“%ls”：%d 个结果", a->searchQuery ? a->searchQuery : L"", a->hitCount);
        if (a->searchRunning) {
            wcscat(buf, L"  ·  正在搜索…");
        } else {
            wfmt(part, 200, L"  ·  已扫描 %d 个文件夹 / %d 项  ·  用时 %.1f ms", a->searchDirs, a->searchScanned, a->searchMs);
            wcscat(buf, part);
            if (a->searchTruncated) wcscat(buf, L"  ·  已达上限");
        }
        tr = RWH(ui_scale(a, 16), s.top, leftW, s.bottom - s.top);
        dtext(dc, a->fSmall, buf, tr, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else if (a->root) {
        wchar_t buf[512], part[128];
        wfmt(buf, 512, L"文件夹 %d  ·  文件 %d  ·  可见 %d 行", a->stDirs, a->stFiles, a->rowCount);
        if (a->rootMsValid) {
            wfmt(part, 128, L"  ·  根目录扫描 %.2f ms", a->rootMs);
            wcscat(buf, part);
        }
        if (a->stLoading) wcscat(buf, L"  ·  正在读取…");
        tr = RWH(ui_scale(a, 16), s.top, leftW, s.bottom - s.top);
        dtext(dc, a->fSmall, buf, tr, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    {
        const wchar_t *hint = a->searchActive
            ? L"双击打开 / 进入  ·  Esc 清除搜索  ·  F2 重命名  ·  Del 删除  ·  右键更多"
            : L"双击展开 / 折叠  ·  F2 重命名  ·  Del 删除  ·  Ctrl+F 搜索  ·  右键更多";
        tr = RWH(ui_scale(a, 16), s.top, a->W - ui_scale(a, 32), s.bottom - s.top);
        dtext(dc, a->fSmall, hint, tr, C_FAINT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

void ui_render(HDC dc, App *a, int W, int H) {
    int save = SaveDC(dc);
    fill(dc, RWH(0, 0, W, a->treeTop), C_BG);          /* header band */
    draw_header(a, dc);
    fill(dc, a->rcTree, C_SURFACE);                   /* white content surface */
    if (a->root) {
        draw_tree(a, dc);
    } else {
        draw_welcome(a, dc);
    }
    draw_status(a, dc);
    RestoreDC(dc, save);
}

/* ------------------------------------------------------------------ timers */
void ui_invalidate(App *a) {
    if (a->hwnd) InvalidateRect(a->hwnd, NULL, FALSE);
}

void ui_ensure_timer(App *a) {
    if (a->hwnd && !a->headless) SetTimer(a->hwnd, TIMER_REVEAL, 16, NULL);
}

void ui_clear_timer(App *a) {
    if (a->hwnd) KillTimer(a->hwnd, TIMER_REVEAL);
}

void app_notice(App *a, BOOL err, const wchar_t *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(a->notice, 510, fmt, ap);
    a->notice[510] = 0;
    va_end(ap);
    a->noticeErr = err;
    if (a->hwnd && !a->headless) SetTimer(a->hwnd, TIMER_NOTICE, 5000, NULL);
    ui_invalidate(a);
}

/* ------------------------------------------------------------------ edits */
static void commit_numeric(App *a, int id);
static void step_numeric(App *a, int id, int delta);

static LRESULT CALLBACK edit_subclass_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uid, DWORD_PTR ref) {
    App *a = (App *)ref;
    int id = (int)uid;

    if (msg == WM_KEYDOWN) {
        BOOL ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (id == 105) {   /* inline rename */
            if (wp == VK_RETURN) { ui_rename_commit(a); return 0; }
            if (wp == VK_ESCAPE) { ui_rename_cancel(a); SetFocus(a->hwnd); return 0; }
            if ((wp == 'A' || wp == 'a') && ctrl) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
            return DefSubclassProc(h, msg, wp, lp);
        }
        if (id == 104) {   /* search box */
            if (wp == VK_RETURN) { ui_search_submit(a); SetFocus(a->hwnd); return 0; }
            if (wp == VK_ESCAPE) { search_clear(a); SetFocus(a->hwnd); return 0; }
            if (wp == VK_DOWN) {
                SetFocus(a->hwnd);
                if (a->searchActive && a->hitCount > 0) {
                    if (app_selected_row(a) < 0) a->selHit = 0;
                    { int r = app_selected_row(a); if (r >= 0) app_ensure_visible(a, r); }
                    ui_invalidate(a);
                }
                return 0;
            }
            if ((wp == 'A' || wp == 'a') && ctrl) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
            return DefSubclassProc(h, msg, wp, lp);
        }
        if (wp == VK_RETURN) {
            if (id == 101) {
                wchar_t buf[4096];
                GetWindowTextW(h, buf, 4096);
                app_load_path(a, buf);
            } else {
                commit_numeric(a, id);
            }
            SetFocus(a->hwnd);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            if (id == 101) ui_set_path_text(a, a->rootPath ? a->rootPath : L"");
            else ui_sync_edit_texts(a);
            SetFocus(a->hwnd);
            return 0;
        }
        if ((id == 102 || id == 103) && (wp == VK_UP || wp == VK_DOWN)) {
            step_numeric(a, id, wp == VK_UP ? 1 : -1);
            return 0;
        }
        if (id == 101 && (wp == 'A' || wp == 'a') && ctrl) {
            SendMessageW(h, EM_SETSEL, 0, -1);
            return 0;
        }
    }
    if (msg == WM_CHAR && (wp == L'\r' || wp == L'\n' || wp == 27 || wp == L'\t')) return 0;
    if (msg == WM_KILLFOCUS && id == 105 && a->renameActive) {
        ui_rename_commit(a);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, edit_subclass_proc, uid);
    return DefSubclassProc(h, msg, wp, lp);
}

static HWND mk_edit(App *a, int id, DWORD extra) {
    HWND h = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | extra, 0, 0, 10, 10,
                             a->hwnd, (HMENU)(INT_PTR)id, a->inst, NULL);
    if (!h) return NULL;
    SendMessageW(h, WM_SETFONT, (WPARAM)a->fUI, TRUE);
    SetWindowSubclass(h, edit_subclass_proc, (UINT_PTR)id, (DWORD_PTR)a);
    return h;
}

void ui_set_path_text(App *a, const wchar_t *s) {
    if (a->editPath) SetWindowTextW(a->editPath, s ? s : L"");
}

void ui_set_search_text(App *a, const wchar_t *s) {
    if (!a->editSearch) return;
    a->syncingSearch = TRUE;
    SetWindowTextW(a->editSearch, s ? s : L"");
    a->syncingSearch = FALSE;
    ui_invalidate(a);
}

void ui_sync_edit_texts(App *a) {
    wchar_t buf[16];
    if (a->editThr) { wfmt(buf, 16, L"%d", a->opt.threshold); SetWindowTextW(a->editThr, buf); }
    if (a->editFirst) { wfmt(buf, 16, L"%d", a->opt.showFirst); SetWindowTextW(a->editFirst, buf); }
}

/* ------------------------------------------------------ inline rename & search */

static void rename_place_edit(App *a) {
    int row, tx, y, rowH, w;
    if (!a->editRename || !a->renameActive) return;
    row = app_selected_row(a);
    if (row < 0) return;
    rowH = ui_scale(a, ROW_H);
    y = a->rowsTop + (row - a->scrollRow) * rowH;
    if (a->renameActive == 1) {
        Row *r = &a->rows[row];
        int x0 = ui_scale(a, 12) + r->depth * ui_scale(a, 19);
        tx = x0 + ui_scale(a, 18) + ui_scale(a, 16) + ui_scale(a, 6) - ui_scale(a, 2);
    } else {
        tx = ui_scale(a, 12) + ui_scale(a, 40) - ui_scale(a, 2);
    }
    w = text_w(a, a->fRow, a->renameOldName ? a->renameOldName : L"") + ui_scale(a, 44);
    if (w < ui_scale(a, 190)) w = ui_scale(a, 190);
    if (tx + w > a->nameRight - ui_scale(a, 4)) w = a->nameRight - ui_scale(a, 4) - tx;
    if (w < ui_scale(a, 90)) w = ui_scale(a, 90);
    SetWindowPos(a->editRename, NULL, tx, y + ui_scale(a, 2), w, rowH - ui_scale(a, 4),
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

void ui_rename_begin(App *a) {
    wchar_t *full = NULL;
    const wchar_t *name = NULL;
    BOOL isDir = FALSE, isRoot = FALSE;
    if (!a->editRename) return;
    if (a->renameActive) {
        ui_rename_commit(a);
        if (a->renameActive) return;
    }
    if (!app_selection_info(a, &full, &name, &isDir, &isRoot)) {
        app_notice(a, TRUE, L"没有选中项目");
        return;
    }
    if (isRoot) {
        app_notice(a, TRUE, L"不能重命名根目录");
        free(full);
        return;
    }
    if (app_selected_row(a) < 0) {
        free(full);
        return;
    }
    free(a->renameOldFull);
    free(a->renameOldName);
    a->renameOldName = xwcsdup(name);
    a->renameOldFull = full;
    a->renameIsDir = isDir;
    a->renameActive = a->searchActive ? 2 : 1;
    a->renameNode = a->searchActive ? NULL : a->sel;
    a->renameHit = a->searchActive ? a->selHit : -1;
    rename_place_edit(a);
    ShowWindow(a->editRename, SW_SHOW);
    SetWindowTextW(a->editRename, a->renameOldName);
    SetFocus(a->editRename);
    {
        int n = (int)wcslen(a->renameOldName), sel = n;
        if (!isDir) {
            const wchar_t *dot = wcsrchr(a->renameOldName, L'.');
            if (dot && dot != a->renameOldName) sel = (int)(dot - a->renameOldName);
        }
        SendMessageW(a->editRename, EM_SETSEL, 0, sel);
    }
    ui_invalidate(a);
}

void ui_rename_cancel(App *a) {
    if (!a->renameActive) return;
    a->renameActive = 0;
    a->renameNode = NULL;
    a->renameHit = -1;
    free(a->renameOldFull);
    a->renameOldFull = NULL;
    free(a->renameOldName);
    a->renameOldName = NULL;
    if (a->editRename && IsWindow(a->editRename)) ShowWindow(a->editRename, SW_HIDE);
    if (a->hwnd && IsWindow(a->hwnd)) ui_invalidate(a);
}

void ui_rename_commit(App *a) {
    wchar_t buf[400], err[512], *newFull;
    int mode, hitIdx;
    Node *node;
    wchar_t *oldFull;
    if (!a->renameActive) return;
    if (!a->editRename || !IsWindow(a->editRename)) { ui_rename_cancel(a); return; }
    GetWindowTextW(a->editRename, buf, 400);
    trim_ws(buf);
    if (!buf[0] || (a->renameOldName && !wcscmp(buf, a->renameOldName))) {
        ui_rename_cancel(a);
        SetFocus(a->hwnd);
        return;
    }
    oldFull = a->renameOldFull;
    err[0] = 0;
    if (!fileop_rename_path(a, oldFull, buf, err, 512)) {
        app_notice(a, TRUE, L"%ls", err);
        if (IsWindow(a->editRename)) {
            SetFocus(a->editRename);
            SendMessageW(a->editRename, EM_SETSEL, 0, -1);
        }
        return;
    }
    mode = a->renameActive;
    node = a->renameNode;
    hitIdx = a->renameHit;
    {
        const wchar_t *slash = wcsrchr(oldFull, L'\\');
        size_t plen = slash ? (size_t)(slash - oldFull) + 1 : 0;
        size_t nlen = wcslen(buf);
        newFull = xmalloc((plen + nlen + 1) * sizeof(wchar_t));
        if (plen) memcpy(newFull, oldFull, plen * sizeof(wchar_t));
        memcpy(newFull + plen, buf, (nlen + 1) * sizeof(wchar_t));
    }
    a->renameActive = 0;
    if (IsWindow(a->editRename)) ShowWindow(a->editRename, SW_HIDE);
    if (mode == 1 && node) {
        app_rename_node(a, node, buf);
    } else if (mode == 2) {
        search_on_rename(a, oldFull, newFull);
        app_rebuild_rows(a);
        ui_invalidate(a);
    }
    (void)hitIdx;
    app_notice(a, FALSE, L"已重命名：%ls", buf);
    free(newFull);
    free(a->renameOldFull);
    a->renameOldFull = NULL;
    free(a->renameOldName);
    a->renameOldName = NULL;
    a->renameNode = NULL;
    a->renameHit = -1;
    if (a->hwnd && IsWindow(a->hwnd)) SetFocus(a->hwnd);
}

void ui_search_submit(App *a) {
    wchar_t buf[1024];
    if (a->hwnd && !a->headless) KillTimer(a->hwnd, TIMER_SEARCH);
    if (!a->root) {
        app_notice(a, TRUE, L"请先选择一个文件夹");
        return;
    }
    if (!a->editSearch) return;
    GetWindowTextW(a->editSearch, buf, 1024);
    trim_ws(buf);
    if (!buf[0]) {
        if (a->searchActive) search_clear(a);
        return;
    }
    search_start(a, buf);
}

void ui_search_focus(App *a) {
    if (!a->editSearch) return;
    SetFocus(a->editSearch);
    SendMessageW(a->editSearch, EM_SETSEL, 0, -1);
    ui_invalidate(a);
}

static void commit_numeric(App *a, int id) {
    HWND h = (id == 102) ? a->editThr : a->editFirst;
    wchar_t buf[32], *end;
    long v;
    GetWindowTextW(h, buf, 32);
    v = wcstol(buf, &end, 10);
    if (end == buf) v = (id == 102) ? a->opt.threshold : a->opt.showFirst;
    if (v < 1) v = 1;
    if (v > 9999) v = 9999;
    ui_apply_numeric(a, id, (int)v, TRUE);
}

static void step_numeric(App *a, int id, int delta) {
    long v = (id == 102) ? a->opt.threshold : a->opt.showFirst;
    v += delta;
    if (v < 1) v = 1;
    if (v > 9999) v = 9999;
    ui_apply_numeric(a, id, (int)v, TRUE);
}

void ui_apply_numeric(App *a, int which, int value, BOOL fromEdit) {
    if (which == 102) {
        if (a->opt.threshold == value) { ui_sync_edit_texts(a); return; }
        a->opt.threshold = value;
    } else {
        if (a->opt.showFirst == value) { ui_sync_edit_texts(a); return; }
        a->opt.showFirst = value;
    }
    ui_sync_edit_texts(a);
    app_options_changed(a);
}

static int edit_id_from_focus(App *a) {
    HWND f = GetFocus();
    if (f && f == a->editPath) return 1;
    if (f && f == a->editThr) return 2;
    if (f && f == a->editFirst) return 3;
    if (f && f == a->editSearch) return 4;
    return 0;
}

/* --------------------------------------------------------------- actions */
static const wchar_t *base_name_ptr(const wchar_t *path) {
    const wchar_t *p = path, *last = path;
    for (; *p; p++) if (*p == L'\\' || *p == L'/') last = p + 1;
    return *last ? last : path;
}

void app_open_folder_dialog(App *a) {
    IFileOpenDialog *dlg = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileOpenDialog, (void **)&dlg);
    if (FAILED(hr) || !dlg) {
        app_notice(a, TRUE, L"无法打开文件夹选择对话框");
        return;
    }
    {
        DWORD opts = 0;
        dlg->lpVtbl->GetOptions(dlg, &opts);
        dlg->lpVtbl->SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->lpVtbl->SetTitle(dlg, L"选择要索引的文件夹");
        if (SUCCEEDED(dlg->lpVtbl->Show(dlg, a->hwnd))) {
            IShellItem *item = NULL;
            if (SUCCEEDED(dlg->lpVtbl->GetResult(dlg, &item)) && item) {
                PWSTR psz = NULL;
                if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &psz)) && psz) {
                    app_load_path(a, psz);
                    CoTaskMemFree(psz);
                }
                item->lpVtbl->Release(item);
            }
        }
    }
    dlg->lpVtbl->Release(dlg);
}

void app_export_dialog(App *a) {
    IFileSaveDialog *dlg = NULL;
    HRESULT hr;
    if (!a->root) return;
    hr = CoCreateInstance(&CLSID_FileSaveDialog, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IFileSaveDialog, (void **)&dlg);
    if (FAILED(hr) || !dlg) {
        app_notice(a, TRUE, L"无法打开保存对话框");
        return;
    }
    {
        COMDLG_FILTERSPEC spec;
        DWORD opts = 0;
        spec.pszName = L"文本文件 (*.txt)";
        spec.pszSpec = L"*.txt";
        dlg->lpVtbl->GetOptions(dlg, &opts);
        dlg->lpVtbl->SetOptions(dlg, opts | FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM |
                                         FOS_PATHMUSTEXIST | FOS_NOREADONLYRETURN);
        dlg->lpVtbl->SetFileTypes(dlg, 1, &spec);
        dlg->lpVtbl->SetDefaultExtension(dlg, L"txt");
        {
            wchar_t defname[320];
            wfmt(defname, 320, L"%ls-索引.txt", base_name_ptr(a->rootPath ? a->rootPath : L"folder"));
            dlg->lpVtbl->SetFileName(dlg, defname);
        }
        if (SUCCEEDED(dlg->lpVtbl->Show(dlg, a->hwnd))) {
            IShellItem *item = NULL;
            if (SUCCEEDED(dlg->lpVtbl->GetResult(dlg, &item)) && item) {
                PWSTR psz = NULL;
                if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &psz)) && psz) {
                    if (app_export_text(a, psz)) app_notice(a, FALSE, L"已导出：%ls", psz);
                    else app_notice(a, TRUE, L"导出失败：无法写入文件");
                    CoTaskMemFree(psz);
                }
                item->lpVtbl->Release(item);
            }
        }
    }
    dlg->lpVtbl->Release(dlg);
}

/* ------------------------------------------------------------- hit-testing */
static int row_at(App *a, int y) {
    int rowH = ui_scale(a, ROW_H);
    int row;
    if (y < a->rowsTop || y >= a->treeBottom) return -1;
    row = a->scrollRow + (y - a->rowsTop) / rowH;
    if (row < 0 || row >= a->rowCount) return -1;
    return row;
}

static int hit_test(App *a, int x, int y) {
    POINT pt;
    pt.x = x; pt.y = y;
    if (!a->root) {
        if (PtInRect(&a->rcWelcomeBtn, pt)) return HIT_WELCOME_PICK;
        if (PtInRect(&a->rcPick, pt)) return HIT_PICK;
        return HIT_NONE;
    }
    if (PtInRect(&a->rcPick, pt)) return HIT_PICK;
    if (PtInRect(&a->rcRefresh, pt)) return HIT_REFRESH;
    if (PtInRect(&a->rcExport, pt)) return HIT_EXPORT;
    if (search_edit_has_text(a) && PtInRect(&a->rcSearchClear, pt)) return HIT_SEARCH_CLEAR;
    if (PtInRect(&a->rcChipTime, pt)) return HIT_CHIP_TIME;
    if (PtInRect(&a->rcChipSize, pt)) return HIT_CHIP_SIZE;
    if (PtInRect(&a->rcChipType, pt)) return HIT_CHIP_TYPE;
    if (PtInRect(&a->rcChipHidden, pt)) return HIT_CHIP_HIDDEN;
    if (PtInRect(&a->rcChipAll, pt)) return HIT_CHIP_ALL;
    if (PtInRect(&a->rcSortName, pt)) return HIT_SORT_NAME;
    if (PtInRect(&a->rcSortSize, pt)) return HIT_SORT_SIZE;
    if (PtInRect(&a->rcSortTime, pt)) return HIT_SORT_TIME;
    if (PtInRect(&a->rcSortType, pt)) return HIT_SORT_TYPE;
    if (PtInRect(&a->rcFolderFirst, pt)) return HIT_FOLDER_FIRST;
    if (PtInRect(&a->rcOpNew, pt)) return HIT_OP_NEW;
    if (PtInRect(&a->rcOpRename, pt)) return HIT_OP_RENAME;
    if (PtInRect(&a->rcOpDelete, pt)) return HIT_OP_DELETE;
    if (PtInRect(&a->rcColName, pt)) return HIT_COL_NAME;
    if (a->colSizeX >= 0 && PtInRect(&a->rcColSize, pt)) return HIT_COL_SIZE;
    if (a->colTimeX >= 0 && PtInRect(&a->rcColTime, pt)) return HIT_COL_TIME;
    if (a->colTypeX >= 0 && PtInRect(&a->rcColType, pt)) return HIT_COL_TYPE;
    if (a->sbVisible && PtInRect(&a->rcTrack, pt)) return HIT_SCROLLBAR;
    if (PtInRect(&a->rcRows, pt)) return HIT_TREE;
    return HIT_NONE;
}

static void clamp_scroll(App *a) {
    int rowH = ui_scale(a, ROW_H);
    int visRows = (a->treeBottom - a->rowsTop) / rowH;
    int maxScroll;
    if (visRows < 1) visRows = 1;
    maxScroll = a->rowCount - visRows;
    if (maxScroll < 0) maxScroll = 0;
    if (a->scrollRow > maxScroll) a->scrollRow = maxScroll;
    if (a->scrollRow < 0) a->scrollRow = 0;
}

static void scroll_by(App *a, int rows) {
    if (a->renameActive) ui_rename_cancel(a);
    a->scrollRow += rows;
    clamp_scroll(a);
    ui_update_scrollbar(a);
    ui_invalidate(a);
}

static void do_activate(App *a, int id, int x, int y) {
    (void)x; (void)y;
    switch (id) {
        case HIT_PICK: case HIT_WELCOME_PICK: app_open_folder_dialog(a); break;
        case HIT_REFRESH: app_refresh(a); break;
        case HIT_EXPORT: app_export_dialog(a); break;
        case HIT_SEARCH_CLEAR: search_clear(a); break;
        case HIT_CHIP_TIME: a->opt.showTime = !a->opt.showTime; ui_layout(a); ui_invalidate(a); break;
        case HIT_CHIP_SIZE: a->opt.showSize = !a->opt.showSize; ui_layout(a); ui_invalidate(a); break;
        case HIT_CHIP_TYPE: a->opt.showType = !a->opt.showType; ui_layout(a); ui_invalidate(a); break;
        case HIT_CHIP_HIDDEN:
            a->opt.showHidden = !a->opt.showHidden;
            if (a->searchActive) {
                wchar_t *q = xwcsdup(a->searchQuery ? a->searchQuery : L"");
                search_start(a, q);
                free(q);
            } else {
                app_options_changed(a);
            }
            break;
        case HIT_CHIP_ALL: a->opt.showAll = !a->opt.showAll; app_options_changed(a); break;
        case HIT_COL_NAME: case HIT_SORT_NAME: app_sort_click(a, SORT_NAME); break;
        case HIT_COL_SIZE: case HIT_SORT_SIZE: app_sort_click(a, SORT_SIZE); break;
        case HIT_COL_TIME: case HIT_SORT_TIME: app_sort_click(a, SORT_TIME); break;
        case HIT_COL_TYPE: case HIT_SORT_TYPE: app_sort_click(a, SORT_TYPE); break;
        case HIT_FOLDER_FIRST: app_toggle_folders_first(a); break;
        case HIT_OP_NEW: fileop_new_folder(a); break;
        case HIT_OP_RENAME: ui_rename_begin(a); break;
        case HIT_OP_DELETE: fileop_delete_selected(a, TRUE); break;
        default: break;
    }
}

static void row_click(App *a, int x, int y) {
    int row = row_at(a, y);
    if (row < 0) return;
    {
        Row *r = &a->rows[row];
        if (r->kind == ROW_HIT) {
            a->selHit = r->aux;
            app_ensure_visible(a, row);
            ui_invalidate(a);
        } else if (r->kind == ROW_NODE) {
            Node *n = r->node;
            int ix = ui_scale(a, 12) + r->depth * ui_scale(a, 19);
            BOOL onChev = (x >= ix && x < ix + ui_scale(a, 18));
            a->sel = n;
            if (onChev && n->isDir) app_toggle(a, n);
            else { app_ensure_visible(a, row); ui_invalidate(a); }
        } else if (r->kind == ROW_MORE) {
            app_show_all_for(a, r->node);
        } else {
            ui_invalidate(a);
        }
    }
}

static void row_dblclick(App *a, int x, int y) {
    int row = row_at(a, y);
    if (row < 0) return;
    {
        Row *r = &a->rows[row];
        if (r->kind == ROW_HIT) {
            SearchHit *h = &a->hits[r->aux];
            a->selHit = r->aux;
            if (h->isDir) {
                wchar_t *p = xwcsdup(h->full);
                search_clear(a);
                app_load_path(a, p);
                free(p);
            } else {
                fileop_open_path(a, h->full, FALSE);
            }
        } else if (r->kind == ROW_NODE) {
            Node *n = r->node;
            if (n->isDir) {
                int ix = ui_scale(a, 12) + r->depth * ui_scale(a, 19);
                if (x >= ix && x < ix + ui_scale(a, 18)) return;   /* chevron click already toggled on button-down */
                a->sel = n;
                app_toggle(a, n);
            } else {
                wchar_t *p = node_full_path(n);
                a->sel = n;
                ui_invalidate(a);
                fileop_open_path(a, p, FALSE);
                free(p);
            }
        } else if (r->kind == ROW_MORE) {
            app_show_all_for(a, r->node);
        }
    }
}

static void show_context_menu(App *a, int sx, int sy) {
    HMENU m = CreatePopupMenu();
    POINT pt;
    int x, y, cmd = 0;
    BOOL rowCtx = FALSE, isDir = FALSE, isRoot = FALSE;

    if (!m) return;
    if (sx == -1 && sy == -1) {
        int row = app_selected_row(a);
        x = a->W / 3;
        y = row >= 0 ? a->rowsTop + (row - a->scrollRow) * ui_scale(a, ROW_H) + ui_scale(a, ROW_H)
                     : a->rowsTop + ui_scale(a, ROW_H);
        pt.x = x; pt.y = y;
        ClientToScreen(a->hwnd, &pt);
        sx = pt.x; sy = pt.y;
        rowCtx = a->root != NULL;
    } else {
        pt.x = sx; pt.y = sy;
        ScreenToClient(a->hwnd, &pt);
        if (a->root && PtInRect(&a->rcRows, pt)) {
            int row = row_at(a, pt.y);
            if (row >= 0 && (a->rows[row].kind == ROW_NODE || a->rows[row].kind == ROW_HIT)) {
                if (a->rows[row].kind == ROW_NODE) a->sel = a->rows[row].node;
                else a->selHit = a->rows[row].aux;
                ui_invalidate(a);
                rowCtx = TRUE;
            }
        }
    }

    if (rowCtx && app_selection_info(a, NULL, NULL, &isDir, &isRoot)) {
        AppendMenuW(m, MF_STRING, CMD_OPEN, (isDir && !a->searchActive) ? L"展开 / 折叠\tEnter" : L"打开\tEnter");
        AppendMenuW(m, MF_STRING, CMD_REVEAL, L"在资源管理器中显示");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        if (!isRoot) {
            AppendMenuW(m, MF_STRING, CMD_COPY, L"复制\tCtrl+C");
            AppendMenuW(m, MF_STRING, CMD_CUT, L"剪切\tCtrl+X");
        }
        AppendMenuW(m, MF_STRING, CMD_COPY_PATH, L"复制路径\tCtrl+Shift+C");
        if (!isRoot) {
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING, CMD_RENAME, L"重命名\tF2");
            AppendMenuW(m, MF_STRING, CMD_DELETE, L"删除\tDel");
        }
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, CMD_PROPERTIES, L"属性\tAlt+Enter");
    } else {
        AppendMenuW(m, MF_STRING, CMD_NEWFOLDER, L"新建文件夹\tCtrl+Shift+N");
        AppendMenuW(m, MF_STRING, CMD_PASTE, L"粘贴\tCtrl+V");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, CMD_REFRESH, L"刷新\tF5");
        AppendMenuW(m, MF_STRING, CMD_EXPORT, L"导出当前视图…");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, CMD_PICK, L"选择文件夹…\tCtrl+O");
    }
    SetForegroundWindow(a->hwnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN, sx, sy, 0, a->hwnd, NULL);
    DestroyMenu(m);
    if (cmd) fileop_context_action(a, cmd);
    PostMessageW(a->hwnd, WM_NULL, 0, 0);
}

static void on_key(App *a, WPARAM vk) {
    BOOL ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    BOOL shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    int rowH = ui_scale(a, ROW_H);
    int visRows = (a->treeBottom - a->rowsTop) / rowH;
    int cur;
    if (visRows < 1) visRows = 1;
    if (vk == 'F' && ctrl) { ui_search_focus(a); return; }
    if (!a->root) {
        if (vk == 'O' && ctrl) app_open_folder_dialog(a);
        return;
    }
    if (vk == VK_ESCAPE) {
        if (a->renameActive) { ui_rename_cancel(a); return; }
        if (a->searchActive) { search_clear(a); ui_invalidate(a); }
        return;
    }
    cur = app_selected_row(a);
    switch (vk) {
        case VK_UP: app_move_sel(a, -1); break;
        case VK_DOWN: app_move_sel(a, 1); break;
        case VK_PRIOR: app_move_sel(a, -(visRows - 1)); break;
        case VK_NEXT: app_move_sel(a, visRows - 1); break;
        case VK_HOME:
            a->scrollRow = 0;
            if (a->rowCount > 0) {
                if (a->searchActive) {
                    if (a->rows[0].kind == ROW_HIT) a->selHit = a->rows[0].aux;
                } else if (a->rows[0].kind == ROW_NODE) {
                    a->sel = a->rows[0].node;
                }
            }
            ui_update_scrollbar(a);
            ui_invalidate(a);
            break;
        case VK_END: {
            int i = a->rowCount - 1;
            int kind = a->searchActive ? ROW_HIT : ROW_NODE;
            while (i >= 0 && a->rows[i].kind != kind) i--;
            if (i >= 0) {
                if (a->searchActive) a->selHit = a->rows[i].aux;
                else a->sel = a->rows[i].node;
                app_ensure_visible(a, i);
                ui_invalidate(a);
            }
            break;
        }
        case VK_RIGHT:
            if (!a->searchActive && cur >= 0 && a->rows[cur].kind == ROW_NODE) {
                Node *n = a->rows[cur].node;
                if (n->isDir) {
                    if (!n->expanded) app_expand(a, n, TRUE);
                    else if (cur + 1 < a->rowCount && a->rows[cur + 1].kind == ROW_NODE) {
                        a->sel = a->rows[cur + 1].node;
                        app_ensure_visible(a, cur + 1);
                        ui_invalidate(a);
                    }
                }
            }
            break;
        case VK_LEFT:
            if (!a->searchActive && cur >= 0 && a->rows[cur].kind == ROW_NODE) {
                Node *n = a->rows[cur].node;
                if (n->isDir && n->expanded) {
                    app_expand(a, n, FALSE);
                } else if (n->parent) {
                    a->sel = n->parent;
                    {
                        int r = app_selected_row(a);
                        if (r >= 0) app_ensure_visible(a, r);
                    }
                    ui_invalidate(a);
                }
            }
            break;
        case VK_RETURN:
            if (a->searchActive) {
                if (cur >= 0 && a->rows[cur].kind == ROW_HIT) {
                    SearchHit *h = &a->hits[a->rows[cur].aux];
                    if (h->isDir) {
                        wchar_t *p = xwcsdup(h->full);
                        search_clear(a);
                        app_load_path(a, p);
                        free(p);
                    } else {
                        fileop_open_path(a, h->full, FALSE);
                    }
                }
            } else if (cur >= 0 && a->rows[cur].kind == ROW_NODE) {
                Node *n = a->rows[cur].node;
                if (n->isDir) app_toggle(a, n);
                else {
                    wchar_t *p = node_full_path(n);
                    fileop_open_path(a, p, FALSE);
                    free(p);
                }
            }
            break;
        case VK_SPACE:
            if (!a->searchActive && cur >= 0 && a->rows[cur].kind == ROW_NODE && a->rows[cur].node->isDir)
                app_toggle(a, a->rows[cur].node);
            break;
        case VK_F2: ui_rename_begin(a); break;
        case VK_DELETE: fileop_delete_selected(a, TRUE); break;
        case VK_F5:
            if (a->searchActive) {
                wchar_t *q = xwcsdup(a->searchQuery ? a->searchQuery : L"");
                search_start(a, q);
                free(q);
            } else {
                app_refresh(a);
            }
            break;
        case 'C':
            if (ctrl) {
                if (shift) fileop_copy_path_selected(a);
                else fileop_copy_selected(a, FALSE);
            }
            break;
        case 'X':
            if (ctrl) fileop_copy_selected(a, TRUE);
            break;
        case 'V':
            if (ctrl) fileop_paste(a);
            break;
        case 'N':
            if (ctrl && shift) fileop_new_folder(a);
            break;
        case 'O':
            if (ctrl) app_open_folder_dialog(a);
            break;
        default:
            break;
    }
}

/* --------------------------------------------------------------- window */
static void ensure_backbuffer(App *a, int W, int H) {
    HDC sdc;
    if (a->memDC && a->memW == W && a->memH == H) return;
    if (a->memDC) {
        SelectObject(a->memDC, a->memOldBmp);
        DeleteObject(a->memBmp);
        DeleteDC(a->memDC);
        a->memDC = NULL;
    }
    sdc = GetDC(a->hwnd);
    a->memDC = CreateCompatibleDC(sdc);
    a->memBmp = CreateCompatibleBitmap(sdc, W > 0 ? W : 1, H > 0 ? H : 1);
    a->memOldBmp = (HBITMAP)SelectObject(a->memDC, a->memBmp);
    ReleaseDC(a->hwnd, sdc);
    a->memW = W;
    a->memH = H;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App *a = (App *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        a = (App *)cs->lpCreateParams;
        if (a) {
            a->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)a);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!a) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                if (a->renameActive) ui_rename_cancel(a);
                a->W = LOWORD(lp);
                a->H = HIWORD(lp);
                ui_layout(a);
                ui_invalidate(a);
            }
            return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lp;
            RECT r;
            DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
            DWORD ex = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            r.left = 0; r.top = 0;
            r.right = ui_scale(a, 920);
            r.bottom = ui_scale(a, 540);
            AdjustWindowRectEx(&r, style, FALSE, ex);
            mmi->ptMinTrackSize.x = r.right - r.left;
            mmi->ptMinTrackSize.y = r.bottom - r.top;
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (a->W > 0 && a->H > 0) {
                ensure_backbuffer(a, a->W, a->H);
                if (a->memDC) {
                    ui_render(a->memDC, a, a->W, a->H);
                    BitBlt(dc, 0, 0, a->W, a->H, a->memDC, 0, 0, SRCCOPY);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_REVEAL) {
                if (!app_reveal_step(a)) KillTimer(hwnd, TIMER_REVEAL);
            } else if (wp == TIMER_NOTICE) {
                KillTimer(hwnd, TIMER_NOTICE);
                a->notice[0] = 0;
                ui_invalidate(a);
            } else if (wp == TIMER_SEARCH) {
                KillTimer(hwnd, TIMER_SEARCH);
                ui_search_submit(a);
            }
            return 0;
        case WM_APP_SCAN_DONE:
            app_on_scan_done(a, (uint32_t)wp, (ScanResult *)lp);
            return 0;
        case WM_APP_SEARCH_BATCH:
            search_on_batch(a, (SearchBatch *)lp);
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wp;
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, C_SURFACE);
            return (LRESULT)a->brWhite;
        }
        case WM_COMMAND: {
            int code = HIWORD(wp);
            HWND ctl = (HWND)lp;
            if (ctl == a->editPath || ctl == a->editThr || ctl == a->editFirst || ctl == a->editSearch) {
                if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                    int nf = edit_id_from_focus(a);
                    if (nf != a->focusEdit) { a->focusEdit = nf; ui_invalidate(a); }
                }
            }
            if (ctl == a->editSearch && code == EN_CHANGE && !a->syncingSearch) {
                wchar_t buf[1024];
                GetWindowTextW(a->editSearch, buf, 1024);
                trim_ws(buf);
                if (!buf[0]) {
                    if (a->searchActive || a->searchRunning) search_clear(a);
                    ui_invalidate(a);
                } else if (a->hwnd && !a->headless) {
                    SetTimer(a->hwnd, TIMER_SEARCH, 260, NULL);
                }
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (a->sbDragging) {
                int trackH = a->rcTrack.bottom - a->rcTrack.top;
                int thumbH = a->rcThumb.bottom - a->rcThumb.top;
                int visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
                int maxScroll, pos;
                if (visRows < 1) visRows = 1;
                maxScroll = a->rowCount - visRows;
                if (maxScroll < 0) maxScroll = 0;
                pos = y - a->sbDragOff - a->rcTrack.top;
                if (pos < 0) pos = 0;
                if (pos > trackH - thumbH) pos = trackH - thumbH;
                a->scrollRow = (trackH - thumbH) > 0 ? (pos * maxScroll + (trackH - thumbH) / 2) / (trackH - thumbH) : 0;
                clamp_scroll(a);
                a->hoverRow = -1;
                ui_update_scrollbar(a);
                ui_invalidate(a);
                return 0;
            }
            {
                POINT pt;
                int hit, newRow = -1, newHot;
                BOOL newSbHot;
                pt.x = x; pt.y = y;
                hit = hit_test(a, x, y);
                newHot = hit;
                if (hit == HIT_TREE) newRow = row_at(a, y);
                newSbHot = a->sbVisible && PtInRect(&a->rcTrack, pt);
                if (newRow != a->hoverRow || newHot != a->hot || newSbHot != a->sbHot) {
                    a->hoverRow = newRow;
                    a->hot = newHot;
                    a->sbHot = newSbHot;
                    ui_invalidate(a);
                }
                {
                    TRACKMOUSEEVENT tme;
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    tme.dwHoverTime = 0;
                    TrackMouseEvent(&tme);
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (a->hot || a->hoverRow >= 0 || a->sbHot) {
                a->hot = HIT_NONE;
                a->hoverRow = -1;
                a->sbHot = FALSE;
                ui_invalidate(a);
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                {
                    int hit = hit_test(a, pt.x, pt.y);
                    BOOL hand = (hit == HIT_PICK || hit == HIT_REFRESH || hit == HIT_EXPORT ||
                                 hit == HIT_CHIP_TIME || hit == HIT_CHIP_SIZE || hit == HIT_CHIP_TYPE ||
                                 hit == HIT_CHIP_HIDDEN || hit == HIT_CHIP_ALL || hit == HIT_WELCOME_PICK ||
                                 hit == HIT_SEARCH_CLEAR || hit == HIT_COL_NAME || hit == HIT_COL_SIZE ||
                                 hit == HIT_COL_TIME || hit == HIT_COL_TYPE || hit == HIT_SORT_NAME ||
                                 hit == HIT_SORT_SIZE || hit == HIT_SORT_TIME || hit == HIT_SORT_TYPE ||
                                 hit == HIT_FOLDER_FIRST || hit == HIT_OP_NEW || hit == HIT_OP_RENAME ||
                                 hit == HIT_OP_DELETE);
                    if (hit == HIT_TREE) {
                        int r = row_at(a, pt.y);
                        if (r >= 0 && a->rows[r].kind == ROW_MORE) hand = TRUE;
                    }
                    SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            int hit;
            POINT pt;
            SetFocus(hwnd);
            hit = hit_test(a, x, y);
            if (hit == HIT_NONE) {
                pt.x = x; pt.y = y;
                if (PtInRect(&a->rcSearch, pt) && a->editSearch) {
                    SetFocus(a->editSearch);
                    return 0;
                }
                return 0;
            }
            if (hit == HIT_SCROLLBAR) {
                POINT sp;
                sp.x = x; sp.y = y;
                if (a->renameActive) ui_rename_cancel(a);
                if (PtInRect(&a->rcThumb, sp)) {
                    a->sbDragging = TRUE;
                    a->sbDragOff = y - a->rcThumb.top;
                    SetCapture(hwnd);
                } else {
                    int visRows = (a->treeBottom - a->rowsTop) / ui_scale(a, ROW_H);
                    int page = visRows - 1;
                    if (page < 1) page = 1;
                    scroll_by(a, y < a->rcThumb.top ? -page : page);
                }
                return 0;
            }
            if (hit == HIT_TREE) {
                row_click(a, x, y);
                return 0;
            }
            a->active = hit;
            a->hot = hit;
            SetCapture(hwnd);
            ui_invalidate(a);
            return 0;
        }
        case WM_LBUTTONUP: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (a->sbDragging) {
                a->sbDragging = FALSE;
                ReleaseCapture();
                ui_invalidate(a);
                return 0;
            }
            if (a->active) {
                int id = a->active;
                int hit;
                a->active = 0;
                hit = hit_test(a, x, y);
                if (GetCapture() == hwnd) ReleaseCapture();
                if (hit == id) do_activate(a, id, x, y);
                ui_invalidate(a);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (hit_test(a, x, y) == HIT_TREE) row_dblclick(a, x, y);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta;
            int steps;
            if (!a->root) return 0;
            if (a->renameActive) ui_rename_cancel(a);
            delta = GET_WHEEL_DELTA_WPARAM(wp);
            a->wheelAcc += delta;
            steps = a->wheelAcc / WHEEL_DELTA;
            a->wheelAcc -= steps * WHEEL_DELTA;
            if (steps) scroll_by(a, -steps * 3);
            return 0;
        }
        case WM_KEYDOWN:
            on_key(a, wp);
            return 0;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN) {
                wchar_t *full = NULL;
                const wchar_t *name = NULL;
                BOOL isDir = FALSE, isRoot = FALSE;
                if (app_selection_info(a, &full, &name, &isDir, &isRoot)) {
                    fileop_properties_path(a, full);
                    free(full);
                }
                return 0;
            }
            break;
        case WM_CONTEXTMENU: {
            int sx = GET_X_LPARAM(lp), sy = GET_Y_LPARAM(lp);
            show_context_menu(a, sx, sy);
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hd = (HDROP)wp;
            wchar_t path[4096];
            if (DragQueryFileW(hd, 0, path, 4096)) {
                DWORD at = GetFileAttributesW(path);
                if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) app_load_path(a, path);
                else app_notice(a, TRUE, L"只能拖入文件夹");
            }
            DragFinish(hd);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            scan_stop(a);
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HFONT mkfont(int dpi, int pt10, int weight) {
    LOGFONTW lf;
    HFONT f;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -MulDiv(pt10, dpi, 720);
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    wcscpy(lf.lfFaceName, L"Microsoft YaHei UI");
    f = CreateFontIndirectW(&lf);
    if (!f) {
        wcscpy(lf.lfFaceName, L"Microsoft YaHei");
        f = CreateFontIndirectW(&lf);
    }
    if (!f) f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    return f;
}

static void register_class(HINSTANCE inst) {
    static BOOL done = FALSE;
    WNDCLASSEXW wc;
    if (done) return;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = APP_CLASS;
    RegisterClassExW(&wc);
    done = TRUE;
}

App *app_create(HINSTANCE inst, const Options *opt, BOOL headless, int clientW, int clientH) {
    App *a = xcalloc(1, sizeof(App));
    a->inst = inst;
    a->opt = opt ? *opt : options_default();
    if (a->opt.threshold < 1) a->opt.threshold = 1;
    if (a->opt.showFirst < 1) a->opt.showFirst = 1;
    a->headless = headless;
    a->hoverRow = -1;

    {
        HDC sdc = GetDC(NULL);
        a->dpi = sdc ? GetDeviceCaps(sdc, LOGPIXELSX) : 96;
        if (sdc) ReleaseDC(NULL, sdc);
        if (a->dpi < 96) a->dpi = 96;
    }
    a->brWhite = CreateSolidBrush(C_SURFACE);
    a->fUI = mkfont(a->dpi, 90, FW_NORMAL);
    a->fSmall = mkfont(a->dpi, 82, FW_NORMAL);
    a->fRow = mkfont(a->dpi, 97, FW_NORMAL);
    a->fSemi = mkfont(a->dpi, 90, 600);
    a->fTitle = mkfont(a->dpi, 185, 600);

    register_class(inst);

    if (clientW > 0) clientW = MulDiv(clientW, a->dpi, 96);
    if (clientH > 0) clientH = MulDiv(clientH, a->dpi, 96);
    if (clientW <= 0) clientW = MulDiv(1120, a->dpi, 96);
    if (clientH <= 0) clientH = MulDiv(720, a->dpi, 96);
    {
        RECT r;
        DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        int ow, oh, wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
        r.left = 0; r.top = 0; r.right = clientW; r.bottom = clientH;
        AdjustWindowRectEx(&r, style, FALSE, 0);
        ow = r.right - r.left;
        oh = r.bottom - r.top;
        if (headless) {
            wx = -32000; wy = -32000;
        } else {
            HMONITOR mon = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO mi;
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(mon, &mi)) {
                wx = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - ow) / 2;
                wy = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - oh) / 2;
                if (wx < mi.rcWork.left) wx = mi.rcWork.left;
                if (wy < mi.rcWork.top) wy = mi.rcWork.top;
            }
        }
        CreateWindowExW(0, APP_CLASS, APP_TITLE, style, wx, wy, ow, oh, NULL, NULL, inst, a);
    }
    if (!a->hwnd) return a;

    a->editPath = mk_edit(a, 101, ES_LEFT);
    a->editThr = mk_edit(a, 102, ES_CENTER | ES_NUMBER);
    a->editFirst = mk_edit(a, 103, ES_CENTER | ES_NUMBER);
    a->editSearch = mk_edit(a, 104, ES_LEFT);
    a->editRename = mk_edit(a, 105, ES_LEFT | ES_AUTOHSCROLL);
    if (a->editPath) {
        SendMessageW(a->editPath, EM_SETCUEBANNER, FALSE, (LPARAM)L"输入或粘贴文件夹路径，回车加载");
        SendMessageW(a->editPath, EM_SETLIMITTEXT, 4000, 0);
    }
    if (a->editThr) SendMessageW(a->editThr, EM_SETLIMITTEXT, 4, 0);
    if (a->editFirst) SendMessageW(a->editFirst, EM_SETLIMITTEXT, 4, 0);
    if (a->editSearch) {
        SendMessageW(a->editSearch, EM_SETCUEBANNER, FALSE, (LPARAM)app_cue_search());
        SendMessageW(a->editSearch, EM_SETLIMITTEXT, 512, 0);
    }
    if (a->editRename) {
        SendMessageW(a->editRename, WM_SETFONT, (WPARAM)a->fRow, TRUE);
        SendMessageW(a->editRename, EM_SETLIMITTEXT, 300, 0);
        ShowWindow(a->editRename, SW_HIDE);
    }
    ui_sync_edit_texts(a);

    {
        RECT cr;
        GetClientRect(a->hwnd, &cr);
        a->W = cr.right;
        a->H = cr.bottom;
    }
    ui_layout(a);
    if (!headless) {
        scan_start(a);
        search_start_worker(a);
        DragAcceptFiles(a->hwnd, TRUE);
    }
    return a;
}

void app_show(HWND hwnd, int show) {
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
}

void app_destroy(App *a) {
    if (!a) return;
    if (a->hEvent) scan_stop(a);
    if (a->sEvent) search_stop(a);
    if (a->hwnd && IsWindow(a->hwnd)) DestroyWindow(a->hwnd);
    app_clear_tree(a);
    search_hits_free(a->hits, a->hitCount);
    a->hits = NULL;
    a->hitCount = a->hitCap = 0;
    free(a->searchQuery);
    a->searchQuery = NULL;
    free(a->renameOldFull);
    free(a->renameOldName);
    free(a->rows);
    if (a->memDC) {
        SelectObject(a->memDC, a->memOldBmp);
        DeleteObject(a->memBmp);
        DeleteDC(a->memDC);
    }
    if (a->fUI) DeleteObject(a->fUI);
    if (a->fSmall) DeleteObject(a->fSmall);
    if (a->fRow) DeleteObject(a->fRow);
    if (a->fSemi) DeleteObject(a->fSemi);
    if (a->fTitle) DeleteObject(a->fTitle);
    if (a->brWhite) DeleteObject(a->brWhite);
    free(a);
}

const wchar_t *app_cue_path(void) {
    return L"输入或粘贴文件夹路径，回车加载";
}

const wchar_t *app_cue_search(void) {
    return L"搜索文件名（回车搜索）";
}

/* Paint the real EDIT children into an arbitrary DC (used by snapshot mode). */
void ui_composite_edits(HDC dc, App *a) {
    HWND list[5];
    const wchar_t *cues[5];
    int i;
    list[0] = a->editPath;  cues[0] = app_cue_path();
    list[1] = a->editThr;   cues[1] = NULL;
    list[2] = a->editFirst; cues[2] = NULL;
    list[3] = a->editSearch; cues[3] = app_cue_search();
    list[4] = a->editRename; cues[4] = NULL;
    for (i = 0; i < 5; i++) {
        RECT rc;
        wchar_t txt[4096];
        if (!list[i]) continue;
        if (i == 4 && !a->renameActive) continue;
        GetWindowRect(list[i], &rc);
        MapWindowPoints(NULL, a->hwnd, (POINT *)&rc, 2);
        GetWindowTextW(list[i], txt, 4096);
        if (!txt[0]) {
            if (cues[i]) {
                RECT tr = rc;
                dtext(dc, a->fUI, cues[i], tr, C_FAINT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            continue;
        }
        {
            POINT old;
            SetViewportOrgEx(dc, rc.left, rc.top, &old);
            SendMessageW(list[i], WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT | PRF_ERASEBKGND);
            SetViewportOrgEx(dc, old.x, old.y, NULL);
        }
    }
}
