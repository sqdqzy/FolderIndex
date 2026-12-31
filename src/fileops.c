/* fileops.c : open / reveal / properties / rename / delete / new folder / copy-paste */
#include "app.h"
#include <shellapi.h>
#include <shlobj.h>
#include <ole2.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- helpers */

static wchar_t *path_join(const wchar_t *dir, const wchar_t *name) {
    size_t dl = wcslen(dir), nl = wcslen(name);
    BOOL sep = (dl > 0 && dir[dl - 1] != L'\\');
    wchar_t *out = xmalloc((dl + (sep ? 1 : 0) + nl + 1) * sizeof(wchar_t));
    memcpy(out, dir, dl * sizeof(wchar_t));
    if (sep) out[dl] = L'\\';
    memcpy(out + dl + (sep ? 1 : 0), name, (nl + 1) * sizeof(wchar_t));
    return out;
}

/* parent directory of a full path; returns FALSE for a drive root */
static BOOL path_parent(const wchar_t *full, wchar_t *out, int cch) {
    const wchar_t *last = NULL, *p;
    size_t n;
    for (p = full; *p; p++) if (*p == L'\\') last = p;
    if (!last) return FALSE;
    n = (size_t)(last - full);
    if (n == 0) return FALSE;
    if (n == 2 && full[1] == L':') n = 3;   /* C:\a -> C:\ */
    if (n >= (size_t)cch) return FALSE;
    memcpy(out, full, n * sizeof(wchar_t));
    out[n] = 0;
    if (n > 3 || !(n == 3 && out[1] == L':')) {
        while (n > 0 && out[n - 1] == L'\\') out[--n] = 0;
    }
    return out[0] != 0;
}

static const wchar_t *base_ptr(const wchar_t *path) {
    const wchar_t *p = path, *last = path;
    for (; *p; p++) if (*p == L'\\' || *p == L'/') last = p + 1;
    return *last ? last : path;
}

static void winerr_text(DWORD e, wchar_t *out, int cch) {
    wchar_t *msg = NULL;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             NULL, e, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             (LPWSTR)&msg, 0, NULL);
    if (n && msg) {
        wchar_t *p = msg;
        size_t len;
        while (*p == L' ' || *p == L'\t') p++;
        len = wcslen(p);
        while (len > 0 && (p[len - 1] == L'\r' || p[len - 1] == L'\n' || p[len - 1] == L' ' ||
                           p[len - 1] == L'.')) p[--len] = 0;
        wfmt(out, cch, L"%ls", p);
        LocalFree(msg);
    } else {
        wfmt(out, cch, L"错误 %lu", (unsigned long)e);
    }
}

static BOOL valid_file_name(const wchar_t *s) {
    const wchar_t *p;
    size_t n;
    if (!s || !*s) return FALSE;
    if (!wcscmp(s, L".") || !wcscmp(s, L"..")) return FALSE;
    for (p = s; *p; p++) {
        if (*p < 32) return FALSE;
        if (wcschr(L"<>:\"/\\|?*", *p)) return FALSE;
    }
    n = wcslen(s);
    if (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'.')) return FALSE;
    if (n > 240) return FALSE;
    return TRUE;
}

/* ---------------------------------------------------------------- clipboard */

static BOOL clip_set_text(HWND hwnd, const wchar_t *s) {
    size_t bytes = (wcslen(s) + 1) * sizeof(wchar_t);
    HGLOBAL g;
    BOOL ok = FALSE;
    if (!OpenClipboard(hwnd)) return FALSE;
    EmptyClipboard();
    g = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (g) {
        void *p = GlobalLock(g);
        if (p) {
            memcpy(p, s, bytes);
            GlobalUnlock(g);
            if (SetClipboardData(CF_UNICODETEXT, g)) ok = TRUE;
            else GlobalFree(g);
        } else {
            GlobalFree(g);
        }
    }
    CloseClipboard();
    return ok;
}

static BOOL clip_set_files(HWND hwnd, const wchar_t **paths, int count, BOOL cut) {
    size_t total = sizeof(DROPFILES);
    int i;
    HGLOBAL hDrop = NULL;
    BOOL ok = FALSE;
    UINT effFmt = RegisterClipboardFormatW(L"Preferred DropEffect");

    for (i = 0; i < count; i++) total += (wcslen(paths[i]) + 2) * sizeof(wchar_t);
    if (!OpenClipboard(hwnd)) return FALSE;
    EmptyClipboard();

    hDrop = GlobalAlloc(GMEM_MOVEABLE, total);
    if (hDrop) {
        DROPFILES *df = (DROPFILES *)GlobalLock(hDrop);
        if (df) {
            wchar_t *w;
            memset(df, 0, sizeof(*df));
            df->pFiles = sizeof(DROPFILES);
            df->fWide = TRUE;
            w = (wchar_t *)((char *)df + sizeof(DROPFILES));
            for (i = 0; i < count; i++) {
                size_t l = wcslen(paths[i]) + 1;
                memcpy(w, paths[i], l * sizeof(wchar_t));
                w += l;
            }
            *w = 0;
            GlobalUnlock(hDrop);
            if (SetClipboardData(CF_HDROP, hDrop)) ok = TRUE;
            else GlobalFree(hDrop);
        } else {
            GlobalFree(hDrop);
        }
    }
    if (ok && effFmt) {
        HGLOBAL hEff = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (hEff) {
            DWORD *e = (DWORD *)GlobalLock(hEff);
            if (e) {
                *e = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
                GlobalUnlock(hEff);
                if (!SetClipboardData(effFmt, hEff)) GlobalFree(hEff);
            } else {
                GlobalFree(hEff);
            }
        }
    }
    if (ok && count > 0) {
        size_t bytes = (wcslen(paths[0]) + 1) * sizeof(wchar_t);
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (g) {
            void *p = GlobalLock(g);
            if (p) {
                memcpy(p, paths[0], bytes);
                GlobalUnlock(g);
                if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
            } else {
                GlobalFree(g);
            }
        }
    }
    CloseClipboard();
    return ok;
}

static BOOL clip_get_files(HWND hwnd, wchar_t ***outPaths, int *outCount, BOOL *outCut) {
    wchar_t **paths = NULL;
    int count = 0, cap = 0;
    BOOL cut = FALSE;
    if (!OpenClipboard(hwnd)) return FALSE;
    {
        HANDLE h = GetClipboardData(CF_HDROP);
        if (h) {
            HDROP hd = (HDROP)h;
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0), i;
            for (i = 0; i < n; i++) {
                UINT len = DragQueryFileW(hd, i, NULL, 0);
                wchar_t *p;
                if (!len) continue;
                p = xmalloc(((size_t)len + 1) * sizeof(wchar_t));
                if (DragQueryFileW(hd, i, p, len + 1) == 0) { free(p); continue; }
                if (count == cap) {
                    cap = cap ? cap * 2 : 4;
                    paths = xrealloc(paths, (size_t)cap * sizeof(wchar_t *));
                }
                paths[count++] = p;
            }
            {
                UINT fmt = RegisterClipboardFormatW(L"Preferred DropEffect");
                if (fmt) {
                    HANDLE he = GetClipboardData(fmt);
                    if (he) {
                        DWORD *eff = (DWORD *)GlobalLock(he);
                        if (eff) {
                            if (*eff == DROPEFFECT_MOVE) cut = TRUE;
                            GlobalUnlock(he);
                        }
                    }
                }
            }
        }
    }
    CloseClipboard();
    if (count == 0) {
        free(paths);
        return FALSE;
    }
    *outPaths = paths;
    *outCount = count;
    *outCut = cut;
    return TRUE;
}

static void clip_clear(HWND hwnd) {
    if (OpenClipboard(hwnd)) {
        EmptyClipboard();
        CloseClipboard();
    }
}

/* ------------------------------------------------------------ selection */

BOOL app_selection_info(App *a, wchar_t **fullOut, const wchar_t **nameOut, BOOL *isDirOut, BOOL *isRootOut) {
    if (a->searchActive) {
        SearchHit *h;
        if (a->selHit < 0 || a->selHit >= a->hitCount) return FALSE;
        h = &a->hits[a->selHit];
        if (fullOut) *fullOut = xwcsdup(h->full);
        if (nameOut) *nameOut = h->name;
        if (isDirOut) *isDirOut = h->isDir;
        if (isRootOut) *isRootOut = FALSE;
        return TRUE;
    }
    if (!a->sel) return FALSE;
    if (fullOut) *fullOut = node_full_path(a->sel);
    if (nameOut) *nameOut = a->sel->name;
    if (isDirOut) *isDirOut = a->sel->isDir;
    if (isRootOut) *isRootOut = (a->sel == a->root);
    return TRUE;
}

BOOL app_target_dir_node(App *a, Node **dirOut, wchar_t **pathOut) {
    Node *d = NULL;
    if (a->searchActive) {
        d = a->root;
    } else if (a->sel) {
        d = a->sel->isDir ? a->sel : a->sel->parent;
        if (!d) d = a->root;
    } else {
        d = a->root;
    }
    if (!d) return FALSE;
    if (dirOut) *dirOut = d;
    if (pathOut) *pathOut = node_full_path(d);
    return TRUE;
}

/* --------------------------------------------------------------- actions */

void fileop_open_path(App *a, const wchar_t *full, BOOL isDir) {
    if (isDir) {
        if (a->searchActive) search_clear(a);
        app_load_path(a, full);
        return;
    }
    {
        INT_PTR r = (INT_PTR)ShellExecuteW(a->hwnd, L"open", full, NULL, NULL, SW_SHOWNORMAL);
        if (r <= 32) app_notice(a, TRUE, L"无法打开：%ls", base_ptr(full));
    }
}

void fileop_open_selected(App *a) {
    wchar_t *full = NULL;
    const wchar_t *name = NULL;
    BOOL isDir = FALSE, isRoot = FALSE;
    if (!app_selection_info(a, &full, &name, &isDir, &isRoot)) {
        app_notice(a, TRUE, L"没有选中项目");
        return;
    }
    if (isRoot) {
        app_toggle(a, a->root);
    } else if (a->searchActive) {
        fileop_open_path(a, full, isDir);
    } else if (isDir) {
        app_toggle(a, a->sel);
    } else {
        fileop_open_path(a, full, FALSE);
    }
    free(full);
}

void fileop_reveal_path(App *a, const wchar_t *full) {
    wchar_t args[4400];
    INT_PTR r;
    if (wcslen(full) > 4200) {
        app_notice(a, TRUE, L"路径过长，无法在资源管理器中定位");
        return;
    }
    wfmt(args, 4400, L"/select,\"%ls\"", full);
    r = (INT_PTR)ShellExecuteW(a->hwnd, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
    if (r <= 32) app_notice(a, TRUE, L"无法打开资源管理器");
}

void fileop_properties_path(App *a, const wchar_t *full) {
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.hwnd = a->hwnd;
    sei.lpVerb = L"properties";
    sei.lpFile = full;
    sei.nShow = SW_SHOW;
    if (!ShellExecuteExW(&sei)) app_notice(a, TRUE, L"无法显示属性");
}

void fileop_copy_path_selected(App *a) {
    wchar_t *full = NULL;
    const wchar_t *name = NULL;
    BOOL isDir = FALSE, isRoot = FALSE;
    if (!app_selection_info(a, &full, &name, &isDir, &isRoot)) return;
    if (clip_set_text(a->hwnd, full)) app_notice(a, FALSE, L"已复制路径：%ls", name);
    else app_notice(a, TRUE, L"无法写入剪贴板");
    free(full);
}

void fileop_copy_selected(App *a, BOOL cut) {
    wchar_t *full = NULL;
    const wchar_t *name = NULL;
    BOOL isDir = FALSE, isRoot = FALSE;
    if (!app_selection_info(a, &full, &name, &isDir, &isRoot)) {
        app_notice(a, TRUE, L"没有选中项目");
        return;
    }
    if (isRoot) {
        app_notice(a, TRUE, L"不能复制或剪切根目录本身");
        free(full);
        return;
    }
    {
        const wchar_t *one = full;
        if (clip_set_files(a->hwnd, &one, 1, cut))
            app_notice(a, FALSE, cut ? L"已剪切：%ls（在目标文件夹按 Ctrl+V 粘贴）"
                                     : L"已复制：%ls（在目标文件夹按 Ctrl+V 粘贴）", name);
        else
            app_notice(a, TRUE, L"无法写入剪贴板");
    }
    free(full);
}

void fileop_paste(App *a) {
    Node *tdir = NULL;
    wchar_t *tdirPath = NULL;
    wchar_t **paths = NULL;
    int count = 0, i;
    BOOL cut = FALSE;
    wchar_t *from = NULL, *to = NULL;
    size_t total = 1;
    SHFILEOPSTRUCTW fo;
    int rc;

    if (!a->root) {
        app_notice(a, TRUE, L"请先选择一个文件夹");
        return;
    }
    if (!app_target_dir_node(a, &tdir, &tdirPath)) return;
    if (!clip_get_files(a->hwnd, &paths, &count, &cut)) {
        app_notice(a, TRUE, L"剪贴板里没有可粘贴的文件或文件夹");
        free(tdirPath);
        return;
    }
    total = 1;
    for (i = 0; i < count; i++) total += wcslen(paths[i]) + 1;
    from = xmalloc(total * sizeof(wchar_t));
    {
        wchar_t *w = from;
        for (i = 0; i < count; i++) {
            size_t l = wcslen(paths[i]) + 1;
            memcpy(w, paths[i], l * sizeof(wchar_t));
            w += l;
        }
        *w = 0;
    }
    to = xmalloc((wcslen(tdirPath) + 2) * sizeof(wchar_t));
    wcscpy(to, tdirPath);
    to[wcslen(tdirPath) + 1] = 0;

    memset(&fo, 0, sizeof(fo));
    fo.hwnd = a->hwnd;
    fo.wFunc = cut ? FO_MOVE : FO_COPY;
    fo.pFrom = from;
    fo.pTo = to;
    fo.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI;
    rc = SHFileOperationW(&fo);

    if (rc == 0 && !fo.fAnyOperationsAborted) {
        wchar_t tname[300];
        wcscpy(tname, base_ptr(tdirPath));
        if (cut) clip_clear(a->hwnd);
        if (a->searchActive) {
            wchar_t *q = xwcsdup(a->searchQuery ? a->searchQuery : L"");
            search_start(a, q);
            free(q);
        } else {
            /* collect source parents first as independent strings */
            wchar_t (*parents)[3400] = NULL;
            int npar = 0;
            if (cut) {
                parents = xmalloc((size_t)count * sizeof(*parents));
                for (i = 0; i < count; i++) {
                    if (path_parent(paths[i], parents[i], 3400)) npar++;
                    else parents[i][0] = 0;
                }
            }
            app_reload_dir(a, tdir);
            for (i = 0; i < npar; i++) {
                Node *pd = app_find_dir_by_path(a, parents[i]);
                if (pd && pd != tdir) app_reload_dir(a, pd);
            }
            free(parents);
        }
        app_notice(a, FALSE, L"已%s %d 个项目到：%ls", cut ? L"移动" : L"粘贴", count, tname);
    } else {
        app_notice(a, TRUE, L"粘贴失败（错误码 %d）", rc);
    }

    free(to);
    free(from);
    for (i = 0; i < count; i++) free(paths[i]);
    free(paths);
    free(tdirPath);
}

void fileop_new_folder(App *a) {
    Node *tdir = NULL;
    wchar_t *tdirPath = NULL;
    wchar_t name[300];
    int n;
    BOOL created = FALSE;
    if (!a->root) {
        app_notice(a, TRUE, L"请先选择一个文件夹");
        return;
    }
    if (!app_target_dir_node(a, &tdir, &tdirPath)) return;

    for (n = 1; n <= 999; n++) {
        wchar_t *full, *lp;
        if (n == 1) wcscpy(name, L"新建文件夹");
        else wfmt(name, 300, L"新建文件夹 (%d)", n);
        full = path_join(tdirPath, name);
        if (attrib_of(full) != INVALID_FILE_ATTRIBUTES) {
            free(full);
            continue;
        }
        lp = long_path_dup(full);
        if (CreateDirectoryW(lp, NULL)) {
            created = TRUE;
        } else {
            DWORD e = GetLastError();
            wchar_t msg[256];
            winerr_text(e, msg, 256);
            app_notice(a, TRUE, L"无法创建文件夹：%ls", msg);
        }
        free(lp);
        free(full);
        break;
    }
    if (!created) {
        if (n > 999) app_notice(a, TRUE, L"无法创建文件夹：名称已用完");
        free(tdirPath);
        return;
    }

    if (a->searchActive) {
        wchar_t *q = xwcsdup(a->searchQuery ? a->searchQuery : L"");
        search_start(a, q);
        free(q);
        app_notice(a, FALSE, L"已创建文件夹：%ls", name);
    } else {
        tdir->expanded = TRUE;
        a->pendValid = TRUE;
        a->pendRename = TRUE;
        a->pendDir = tdir;
        wcscpy(a->pendName, name);
        app_reload_dir(a, tdir);
        app_rebuild_rows(a);
        ui_invalidate(a);
        app_notice(a, FALSE, L"已创建文件夹：%ls（可直接输入新名称，回车确认）", name);
    }
    free(tdirPath);
}

BOOL fileop_rename_path(App *a, const wchar_t *oldFull, const wchar_t *newName, wchar_t *err, int cchErr) {
    wchar_t parent[3400], tmp[3400];
    wchar_t *dst, *srcL, *dstL;
    BOOL ok;
    DWORD e;

    if (!valid_file_name(newName)) {
        wfmt(err, cchErr, L"名称无效：不能包含 \\ / : * ? \" < > | 或以空格、点结尾");
        return FALSE;
    }
    if (!path_parent(oldFull, parent, 3400)) {
        wfmt(err, cchErr, L"不能重命名根目录");
        return FALSE;
    }
    if (wcscmp(base_ptr(oldFull), newName) == 0) return TRUE;
    wfmt(tmp, 3400, L"%ls", parent);
    dst = path_join(tmp, newName);
    if (attrib_of(dst) != INVALID_FILE_ATTRIBUTES) {
        wfmt(err, cchErr, L"当前文件夹中已存在同名项目：%ls", newName);
        free(dst);
        return FALSE;
    }
    srcL = long_path_dup(oldFull);
    dstL = long_path_dup(dst);
    ok = MoveFileExW(srcL, dstL, 0) != 0;
    e = ok ? 0 : GetLastError();
    free(srcL);
    free(dstL);
    free(dst);
    if (!ok) {
        wchar_t msg[256];
        winerr_text(e, msg, 256);
        wfmt(err, cchErr, L"重命名失败：%ls", msg);
        return FALSE;
    }
    return TRUE;
}

static BOOL shell_recycle(App *a, const wchar_t *full) {
    size_t len = wcslen(full);
    wchar_t *buf = xmalloc((len + 2) * sizeof(wchar_t));
    SHFILEOPSTRUCTW fo;
    int rc;
    memcpy(buf, full, (len + 1) * sizeof(wchar_t));
    buf[len + 1] = 0;
    memset(&fo, 0, sizeof(fo));
    fo.hwnd = a->hwnd;
    fo.wFunc = FO_DELETE;
    fo.pFrom = buf;
    fo.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    rc = SHFileOperationW(&fo);
    free(buf);
    if (rc != 0 || fo.fAnyOperationsAborted) {
        app_notice(a, TRUE, L"删除失败（错误码 %d，文件可能被占用或没有权限）", rc);
        return FALSE;
    }
    return TRUE;
}

BOOL fileop_delete_selected(App *a, BOOL confirm) {
    wchar_t *full = NULL, nameCopy[300];
    const wchar_t *name = NULL;
    BOOL isDir = FALSE, isRoot = FALSE, wasSearch;
    Node *node = NULL;

    if (!app_selection_info(a, &full, &name, &isDir, &isRoot)) {
        app_notice(a, TRUE, L"没有选中项目");
        return FALSE;
    }
    if (isRoot) {
        app_notice(a, TRUE, L"不能删除根目录");
        free(full);
        return FALSE;
    }
    wfmt(nameCopy, 300, L"%ls", name);
    if (confirm) {
        wchar_t msg[700];
        wfmt(msg, 700, L"确定要删除“%ls”吗？\n\n它将被移到回收站。", nameCopy);
        if (MessageBoxW(a->hwnd, msg, APP_TITLE, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            free(full);
            return FALSE;
        }
    }
    ui_rename_cancel(a);
    wasSearch = a->searchActive;
    if (!wasSearch) node = a->sel;
    if (!shell_recycle(a, full)) {
        free(full);
        return FALSE;
    }
    if (wasSearch) {
        search_on_delete(a, full);
    } else if (node) {
        app_remove_node(a, node);
    }
    app_notice(a, FALSE, L"已移到回收站：%ls", nameCopy);
    free(full);
    return TRUE;
}

void fileop_context_action(App *a, int cmd) {
    switch (cmd) {
        case CMD_OPEN:
            fileop_open_selected(a);
            break;
        case CMD_REVEAL: {
            wchar_t *full = NULL;
            const wchar_t *name = NULL;
            BOOL isDir = FALSE, isRoot = FALSE;
            if (app_selection_info(a, &full, &name, &isDir, &isRoot)) {
                fileop_reveal_path(a, full);
                free(full);
            }
            break;
        }
        case CMD_COPY_PATH:
            fileop_copy_path_selected(a);
            break;
        case CMD_COPY:
            fileop_copy_selected(a, FALSE);
            break;
        case CMD_CUT:
            fileop_copy_selected(a, TRUE);
            break;
        case CMD_PASTE:
            fileop_paste(a);
            break;
        case CMD_RENAME:
            ui_rename_begin(a);
            break;
        case CMD_DELETE:
            fileop_delete_selected(a, TRUE);
            break;
        case CMD_NEWFOLDER:
            fileop_new_folder(a);
            break;
        case CMD_PROPERTIES: {
            wchar_t *full = NULL;
            const wchar_t *name = NULL;
            BOOL isDir = FALSE, isRoot = FALSE;
            if (app_selection_info(a, &full, &name, &isDir, &isRoot)) {
                fileop_properties_path(a, full);
                free(full);
            }
            break;
        }
        case CMD_REFRESH:
            if (a->searchActive) {
                wchar_t *q = xwcsdup(a->searchQuery ? a->searchQuery : L"");
                search_start(a, q);
                free(q);
            } else {
                app_refresh(a);
            }
            break;
        case CMD_EXPORT:
            app_export_dialog(a);
            break;
        case CMD_PICK:
            app_open_folder_dialog(a);
            break;
        default:
            break;
    }
}
