/* util.c : memory, string formatting, path helpers, natural sort */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <wctype.h>
#include <string.h>

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) ExitProcess(1);
    return p;
}

void *xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) ExitProcess(1);
    return p;
}

void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) ExitProcess(1);
    return q;
}

wchar_t *xwcsdup(const wchar_t *s) {
    size_t n = wcslen(s) + 1;
    wchar_t *p = xmalloc(n * sizeof(wchar_t));
    memcpy(p, s, n * sizeof(wchar_t));
    return p;
}

/* vsnwprintf wrapper that always terminates; only use %ls / %d / %u / %02d / %.2f style formats */
int wfmt(wchar_t *buf, size_t cch, const wchar_t *fmt, ...) {
    va_list ap;
    int n;
    if (!cch) return 0;
    va_start(ap, fmt);
    n = _vsnwprintf(buf, cch - 1, fmt, ap);
    va_end(ap);
    buf[cch - 1] = 0;
    return n;
}

double now_ms(void) {
    static LARGE_INTEGER freq;
    static BOOL init = FALSE;
    LARGE_INTEGER t;
    if (!init) { QueryPerformanceFrequency(&freq); init = TRUE; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

void fmt_size(uint64_t sz, wchar_t *out, int cch) {
    static const wchar_t *units[5] = { L"KB", L"MB", L"GB", L"TB", L"PB" };
    if (sz < 1024) {
        wfmt(out, cch, L"%u B", (unsigned)sz);
        return;
    }
    double v = (double)sz;
    int k = 0;
    while (v >= 1024.0 && k < 4) { v /= 1024.0; k++; }
    if (v >= 100.0)      wfmt(out, cch, L"%.0f %ls", v, units[k - 1]);
    else if (v >= 10.0)  wfmt(out, cch, L"%.1f %ls", v, units[k - 1]);
    else                 wfmt(out, cch, L"%.2f %ls", v, units[k - 1]);
}

void fmt_time(uint64_t ft, wchar_t *out, int cch) {
    FILETIME f, lf;
    SYSTEMTIME st;
    if (!ft) { if (cch) out[0] = 0; return; }
    f.dwLowDateTime = (DWORD)ft;
    f.dwHighDateTime = (DWORD)(ft >> 32);
    if (!FileTimeToLocalFileTime(&f, &lf) || !FileTimeToSystemTime(&lf, &st)) {
        if (cch) out[0] = 0;
        return;
    }
    wfmt(out, cch, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
}

/* Explorer-style natural order: digits compared numerically, case-insensitive, "file2" < "file10" */
int nat_cmp(const wchar_t *a, const wchar_t *b) {
    const wchar_t *pa = a, *pb = b;
    while (*pa && *pb) {
        if (iswdigit(*pa) && iswdigit(*pb)) {
            const wchar_t *sa = pa, *sb = pb, *da, *db;
            size_t za, zb, la, lb, i;
            while (*pa == L'0') pa++;
            while (*pb == L'0') pb++;
            da = pa; db = pb;
            while (iswdigit(*pa)) pa++;
            while (iswdigit(*pb)) pb++;
            za = (size_t)(da - sa); zb = (size_t)(db - sb);
            la = (size_t)(pa - da); lb = (size_t)(pb - db);
            if (la != lb) return la < lb ? -1 : 1;
            for (i = 0; i < la; i++) {
                if (da[i] != db[i]) return da[i] < db[i] ? -1 : 1;
            }
            if (za != zb) return za < zb ? -1 : 1;
            continue;
        }
        {
            int ca = towlower(*pa), cb = towlower(*pb);
            if (ca != cb) return ca < cb ? -1 : 1;
        }
        pa++; pb++;
    }
    if (*pa) return 1;
    if (*pb) return -1;
    return 0;
}

DWORD attrib_of(const wchar_t *path) {
    size_t n = wcslen(path);
    if (n < 240) return GetFileAttributesW(path);
    {
        wchar_t lp[3400];
        if (path[0] == L'\\' && path[1] == L'\\' && path[2] != L'?')
            wfmt(lp, 3400, L"\\\\?\\UNC\\%ls", path + 2);
        else
            wfmt(lp, 3400, L"\\\\?\\%ls", path);
        return GetFileAttributesW(lp);
    }
}

static void strip_trailing(wchar_t *s) {
    size_t n = wcslen(s);
    while (n > 0 && (s[n - 1] == L'\\' || s[n - 1] == L' ')) {
        if (n == 3 && s[1] == L':') break;             /* C:\  */
        if (s[0] == L'\\' && s[1] == L'\\') {          /* UNC: keep \\server\share\ */
            int cnt = 0; size_t i;
            for (i = 0; i < n; i++) if (s[i] == L'\\') cnt++;
            if (cnt <= 3) break;
        }
        s[--n] = 0;
    }
}

BOOL path_normalize(const wchar_t *in, wchar_t *out, int cch) {
    wchar_t tmp[4096], full[4096];
    size_t n, i;
    DWORD r, at;

    if (!in) return FALSE;
    while (*in == L' ' || *in == L'\t' || *in == L'"' || *in == L'\r' || *in == L'\n') in++;
    n = wcslen(in);
    while (n > 0 && (in[n - 1] == L' ' || in[n - 1] == L'\t' || in[n - 1] == L'"' ||
                     in[n - 1] == L'\r' || in[n - 1] == L'\n')) n--;
    if (n == 0 || n >= 3000) return FALSE;
    memcpy(tmp, in, n * sizeof(wchar_t));
    tmp[n] = 0;
    for (i = 0; i < n; i++) if (tmp[i] == L'/') tmp[i] = L'\\';

    if (wcschr(tmp, L'%')) {
        DWORD e = ExpandEnvironmentStringsW(tmp, full, 4096);
        if (e > 0 && e < 4096) wcscpy(tmp, full);
    }

    r = GetFullPathNameW(tmp, 4096, full, NULL);
    if (r == 0 || r >= 4096) return FALSE;
    strip_trailing(full);
    if (!full[0]) return FALSE;

    at = attrib_of(full);
    if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) return FALSE;

    if ((int)wcslen(full) >= cch) return FALSE;
    wcscpy(out, full);
    return TRUE;
}

const wchar_t *ext_of(const wchar_t *name) {
    const wchar_t *dot = NULL, *p;
    for (p = name; *p; p++) {
        if (*p == L'.') dot = p;
        else if (*p == L'\\') dot = NULL;
    }
    if (!dot || dot == name) return L"";
    return dot + 1;
}

void type_text_parts(BOOL isDir, BOOL isLink, const wchar_t *name, wchar_t *out, int cch) {
    const wchar_t *e;
    wchar_t up[16];
    int k;
    if (isDir) {
        if (isLink) wfmt(out, cch, L"文件夹 · 链接");
        else        wfmt(out, cch, L"文件夹");
        return;
    }
    e = ext_of(name);
    if (!*e) { wfmt(out, cch, L"文件"); return; }
    for (k = 0; e[k] && k < 15; k++) up[k] = (wchar_t)towupper(e[k]);
    up[k] = 0;
    wfmt(out, cch, L"%ls 文件", up);
}

void type_text(const Node *n, wchar_t *out, int cch) {
    type_text_parts(n->isDir, n->isLink, n->name, out, cch);
}

/* case-insensitive substring search (Unicode aware through CompareStringOrdinal) */
BOOL wcsistr(const wchar_t *hay, const wchar_t *needle, int *startOut) {
    size_t hl = wcslen(hay), nl = wcslen(needle), i;
    if (nl == 0) { if (startOut) *startOut = 0; return TRUE; }
    if (nl > hl) return FALSE;
    for (i = 0; i + nl <= hl; i++) {
        if (CompareStringOrdinal(hay + i, (int)nl, needle, (int)nl, TRUE) == CSTR_EQUAL) {
            if (startOut) *startOut = (int)i;
            return TRUE;
        }
    }
    return FALSE;
}

/* case-insensitive wildcard match supporting '*' and '?' */
BOOL wcswild(const wchar_t *text, const wchar_t *pat) {
    const wchar_t *t = text, *p = pat, *star = NULL, *tstar = NULL;
    while (*t) {
        if (*p == L'*') {
            star = p++;
            tstar = t;
        } else if (*p == L'?' ||
                   (*p && CompareStringOrdinal(t, 1, p, 1, TRUE) == CSTR_EQUAL)) {
            t++; p++;
        } else if (star) {
            p = star + 1;
            t = ++tstar;
        } else {
            return FALSE;
        }
    }
    while (*p == L'*') p++;
    return *p == 0;
}

void trim_ws(wchar_t *s) {
    wchar_t *p = s;
    size_t n;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;
    if (p != s) memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    n = wcslen(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t' || s[n - 1] == L'\r' || s[n - 1] == L'\n')) s[--n] = 0;
}

/* returns a newly allocated path with the \\?\ (or \\?\UNC\) prefix for long-path safe file APIs */
wchar_t *long_path_dup(const wchar_t *p) {
    wchar_t *out;
    size_t n = wcslen(p);
    if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') return xwcsdup(p);
    if (p[0] == L'\\' && p[1] == L'\\') {
        out = xmalloc((n + 10) * sizeof(wchar_t));
        wcscpy(out, L"\\\\?\\UNC\\");
        wcscat(out, p + 2);
        return out;
    }
    out = xmalloc((n + 6) * sizeof(wchar_t));
    wcscpy(out, L"\\\\?\\");
    wcscat(out, p);
    return out;
}

int sort_default_asc(int key) {
    if (key == SORT_SIZE || key == SORT_TIME) return 0;
    return 1;
}

Options options_default(void) {
    Options o;
    o.showTime = TRUE;
    o.showSize = TRUE;
    o.showType = TRUE;
    o.showHidden = FALSE;
    o.showAll = FALSE;
    o.threshold = 10;
    o.showFirst = 5;
    o.sortKey = SORT_NAME;
    o.sortAsc = TRUE;
    o.foldersFirst = TRUE;
    return o;
}
