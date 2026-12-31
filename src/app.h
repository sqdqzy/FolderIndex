/*
 * FolderIndex - 文件夹索引器
 * app.h : shared types, constants and cross-module declarations
 */
#ifndef APP_H
#define APP_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <wchar.h>

#define APP_TITLE        L"文件夹索引"
#define APP_CLASS        L"FolderIndexWndClass"
#define WM_APP_SCAN_DONE    (WM_APP + 61)
#define WM_APP_SEARCH_BATCH (WM_APP + 62)

#define TIMER_REVEAL 1
#define TIMER_NOTICE 2
#define TIMER_SEARCH 3

#define REVEAL_STEP  600   /* rows revealed per 16 ms tick while a big folder streams in */
#define REVEAL_BATCH 180   /* rows revealed immediately when a folder finishes scanning */
#define ROW_H        30    /* logical row height at 96 dpi */
#define SEARCH_MAX_HITS 5000  /* upper bound of collected search hits */

/* directory load state */
enum { LS_UNLOADED = 0, LS_LOADING = 1, LS_LOADED = 2, LS_ERROR = 3 };
/* flattened row kinds */
enum { ROW_NODE = 0, ROW_MORE = 1, ROW_LOADING = 2, ROW_EMPTY = 3, ROW_ERROR = 4, ROW_HIT = 5 };
/* sort keys */
enum { SORT_NAME = 0, SORT_SIZE = 1, SORT_TIME = 2, SORT_TYPE = 3 };
/* hit test ids */
enum {
    HIT_NONE = 0,
    HIT_PICK, HIT_REFRESH, HIT_EXPORT,
    HIT_CHIP_TIME, HIT_CHIP_SIZE, HIT_CHIP_TYPE, HIT_CHIP_HIDDEN, HIT_CHIP_ALL,
    HIT_WELCOME_PICK, HIT_TREE, HIT_SCROLLBAR,
    HIT_SEARCH_CLEAR,
    HIT_COL_NAME, HIT_COL_SIZE, HIT_COL_TIME, HIT_COL_TYPE,
    HIT_SORT_NAME, HIT_SORT_SIZE, HIT_SORT_TIME, HIT_SORT_TYPE, HIT_FOLDER_FIRST,
    HIT_OP_NEW, HIT_OP_RENAME, HIT_OP_DELETE
};

/* context-menu / command ids shared by ui.c and fileops.c */
enum {
    CMD_NONE = 0,
    CMD_OPEN = 1, CMD_REVEAL, CMD_COPY_PATH, CMD_COPY, CMD_CUT, CMD_PASTE,
    CMD_RENAME, CMD_DELETE, CMD_NEWFOLDER, CMD_PROPERTIES, CMD_REFRESH, CMD_EXPORT, CMD_PICK
};

typedef struct Node Node;
typedef struct App App;
typedef struct ScanReq ScanReq;
typedef struct ScanResult ScanResult;

typedef struct {
    BOOL showTime, showSize, showType, showHidden, showAll;
    int threshold;   /* collapse when a folder holds more than this many items */
    int showFirst;   /* how many items to show before the "... more" placeholder */
    int sortKey;     /* SORT_NAME / SORT_SIZE / SORT_TIME / SORT_TYPE */
    BOOL sortAsc;    /* ascending order */
    BOOL foldersFirst; /* keep directories grouped before files */
} Options;

struct Node {
    wchar_t *name;
    uint64_t size;      /* bytes (files) */
    uint64_t mtime;     /* FILETIME as 64-bit */
    DWORD attrib;
    BOOL isDir, isLink;
    Node *parent;
    Node **child;
    int count, cap;
    int loadState;
    DWORD loadErr;
    BOOL expanded;
    BOOL forceAll;      /* this folder ignores the collapse limit */
    int revealed;       /* how many eligible children are currently displayed */
    int depth;
};

typedef struct {
    Node *node;         /* ROW_NODE: the node; placeholders: owning directory; ROW_HIT: NULL */
    int depth;
    int kind;
    int hidden;         /* ROW_MORE: how many items are not shown */
    int aux;            /* ROW_HIT: index into App.hits */
} Row;

/* A single search hit. full is a private copy; rel/name point inside full. */
typedef struct {
    wchar_t *full;
    const wchar_t *rel;   /* path relative to the search root */
    const wchar_t *name;  /* last path component */
    uint64_t size, mtime;
    DWORD attrib;
    BOOL isDir, isLink;
} SearchHit;

/* batch posted from the search worker to the UI thread */
typedef struct {
    SearchHit *hits;
    int count;
    uint32_t gen;
    BOOL done;
    BOOL truncated;
    BOOL cancelled;
    int dirs;
    int scanned;
    double ms;
    DWORD err;
} SearchBatch;

struct ScanResult {
    Node **items; int count; int cap;
    DWORD err;
    double ms;
    Node *dir;          /* owner directory (UI-thread pointer, never touched by worker) */
    wchar_t *path;      /* requested directory path (owned; validated on the UI thread) */
    uint32_t gen;
};

struct ScanReq {
    wchar_t *path;
    Node *dir;
    uint32_t gen;
    ScanReq *next;
};

struct App {
    HINSTANCE inst;
    HWND hwnd;
    HWND editPath, editThr, editFirst, editSearch, editRename;
    HFONT fUI, fSmall, fRow, fTitle, fSemi;
    HBRUSH brWhite;
    Options opt;
    int dpi;
    int W, H;               /* client size */

    Node *root;
    wchar_t *rootPath;
    Node *sel;              /* selected node */
    Row *rows; int rowCount, rowCap;
    uint32_t gen;
    double rootMs; BOOL rootMsValid;
    int stDirs, stFiles, stLoading;   /* cached stats for the status bar */

    int scrollRow;
    int hoverRow;           /* hovered row index or -1 */
    int hot, active;        /* hot / pressed UI element */
    int focusEdit;          /* 0 none, 1 path, 2 threshold, 3 showFirst, 4 search */
    int wheelAcc;
    wchar_t notice[512];
    BOOL noticeErr;

    /* inline rename */
    int renameActive;       /* 0 none, 1 tree node, 2 search hit */
    Node *renameNode;
    int renameHit;
    wchar_t *renameOldFull;
    wchar_t *renameOldName;
    BOOL renameIsDir;

    /* pending selection after a directory rescan (used by "new folder") */
    BOOL pendValid, pendRename;
    Node *pendDir;
    wchar_t pendName[300];

    /* background search */
    BOOL searchActive, searchRunning;
    uint32_t searchGen;
    wchar_t *searchQuery;
    SearchHit *hits; int hitCount, hitCap, selHit;
    int searchDirs, searchScanned;
    double searchMs;
    BOOL searchTruncated;
    CRITICAL_SECTION sLock;
    HANDLE sEvent, sThread;
    BOOL sQuit, sHasPending;
    wchar_t *sPendRoot, *sPendQuery;
    BOOL sPendShowHidden;
    uint32_t sPendGen;
    BOOL syncingSearch;      /* guard while setting the search edit programmatically */

    /* background scanner */
    BOOL hasWorker;
    CRITICAL_SECTION qLock;
    HANDLE hEvent, hThread;
    BOOL qQuit;
    ScanReq *qHead, *qTail;

    /* layout (client coordinates) */
    RECT rcPick, rcPath, rcRefresh, rcExport, rcSearch, rcSearchClear;
    RECT rcChipTime, rcChipSize, rcChipType, rcChipHidden, rcChipAll;
    RECT rcLbl1, rcThr, rcLbl2, rcFirst, rcLbl3;
    RECT rcLblSort, rcSortName, rcSortSize, rcSortTime, rcSortType, rcFolderFirst;
    RECT rcOpNew, rcOpRename, rcOpDelete;
    RECT rcTree, rcColHead, rcRows, rcStatus, rcWelcomeBtn;
    RECT rcColName, rcColSize, rcColTime, rcColType;
    RECT rcTrack, rcThumb;
    int colSizeX, colTimeX, colTypeX, nameRight;  /* -1 when column hidden */
    int treeTop, rowsTop, treeBottom;
    BOOL sbVisible, sbHot, sbDragging;
    int sbDragOff;

    /* back buffer */
    HDC memDC; HBITMAP memBmp; HBITMAP memOldBmp; int memW, memH;

    BOOL headless;          /* snapshot / bench mode */
};

/* ------------------------------------------------------------------ util.c */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
wchar_t *xwcsdup(const wchar_t *s);
int wfmt(wchar_t *buf, size_t cch, const wchar_t *fmt, ...);
double now_ms(void);
void fmt_size(uint64_t sz, wchar_t *out, int cch);
void fmt_time(uint64_t ft, wchar_t *out, int cch);
int nat_cmp(const wchar_t *a, const wchar_t *b);
BOOL path_normalize(const wchar_t *in, wchar_t *out, int cch);
const wchar_t *ext_of(const wchar_t *name);
void type_text(const Node *n, wchar_t *out, int cch);
void type_text_parts(BOOL isDir, BOOL isLink, const wchar_t *name, wchar_t *out, int cch);
BOOL wcsistr(const wchar_t *hay, const wchar_t *needle, int *startOut);
BOOL wcswild(const wchar_t *text, const wchar_t *pat);
Options options_default(void);
DWORD attrib_of(const wchar_t *path);
wchar_t *long_path_dup(const wchar_t *p);
void trim_ws(wchar_t *s);
int sort_default_asc(int key);

/* ------------------------------------------------------------------ scan.c */
wchar_t *scan_make_pattern(const wchar_t *dir);
ScanResult *scan_dir_sync(const wchar_t *dirPath);
void scan_result_free(ScanResult *r);
void scan_start(App *a);
void scan_stop(App *a);
BOOL scan_enqueue(App *a, Node *dir);

/* ------------------------------------------------------------------ tree.c */
Node *node_new(const wchar_t *name, BOOL isDir, uint64_t size, uint64_t mtime, DWORD attrib);
void node_free_tree(Node *n);
wchar_t *node_full_path(const Node *n);
int node_count_eligible(App *a, const Node *d);
int target_visible(App *a, const Node *d, int total);
void app_clear_tree(App *a);
void app_start_load(App *a, const wchar_t *normalizedPath);
void app_load_path(App *a, const wchar_t *input);
void app_refresh(App *a);
void app_on_scan_done(App *a, uint32_t gen, ScanResult *res);
void app_attach_sync(App *a, Node *dir, ScanResult *res);
void app_rebuild_rows(App *a);
BOOL app_reveal_step(App *a);
void app_expand(App *a, Node *d, BOOL expand);
void app_toggle(App *a, Node *d);
void app_show_all_for(App *a, Node *d);
void app_reveal_all(App *a);
void app_options_changed(App *a);
int app_row_of_node(App *a, const Node *n);
int app_selected_row(App *a);
void app_ensure_visible(App *a, int row);
void app_move_sel(App *a, int delta);
void app_compute_stats(App *a, int *dirs, int *files, int *loading);
BOOL app_export_text(App *a, const wchar_t *file);
void app_sort_dir(App *a, Node *dir);
void app_apply_sort_all(App *a);
void app_sort_click(App *a, int key);
void app_toggle_folders_first(App *a);
void app_reload_dir(App *a, Node *dir);
Node *app_find_dir_by_path(App *a, const wchar_t *full);
void app_remove_node(App *a, Node *n);
void app_rename_node(App *a, Node *n, const wchar_t *newName);
void app_apply_pending(App *a);
BOOL node_ptr_in_tree(Node *root, const Node *target);

/* ------------------------------------------------------------------ search.c */
void search_start_worker(App *a);
void search_stop(App *a);
void search_start(App *a, const wchar_t *query);
void search_clear(App *a);
void search_on_batch(App *a, SearchBatch *b);
void search_sort_hits(App *a);
void search_on_rename(App *a, const wchar_t *oldFull, const wchar_t *newFull);
void search_on_delete(App *a, const wchar_t *full);
BOOL search_run_into_app_sync(App *a, const wchar_t *query);
BOOL search_run_sync(const wchar_t *root, const wchar_t *query, BOOL showHidden,
                     SearchHit **outHits, int *outCount, int *outDirs, double *outMs, BOOL *outTrunc);
void search_hits_free(SearchHit *hits, int count);
void search_sort_array(const Options *opt, SearchHit *hits, int count);

/* ----------------------------------------------------------------- fileops.c */
BOOL app_selection_info(App *a, wchar_t **fullOut, const wchar_t **nameOut, BOOL *isDirOut, BOOL *isRootOut);
BOOL app_target_dir_node(App *a, Node **dirOut, wchar_t **pathOut);
void fileop_open_path(App *a, const wchar_t *full, BOOL isDir);
void fileop_reveal_path(App *a, const wchar_t *full);
void fileop_properties_path(App *a, const wchar_t *full);
BOOL fileop_delete_selected(App *a, BOOL confirm);
void fileop_copy_selected(App *a, BOOL cut);
void fileop_paste(App *a);
void fileop_new_folder(App *a);
BOOL fileop_rename_path(App *a, const wchar_t *oldFull, const wchar_t *newName, wchar_t *err, int cchErr);
void fileop_copy_path_selected(App *a);
void fileop_open_selected(App *a);
void fileop_context_action(App *a, int cmd);

/* -------------------------------------------------------------------- ui.c */
int ui_scale(const App *a, int v);
void ui_update_scrollbar(App *a);
void ui_composite_edits(HDC dc, App *a);
void ui_invalidate(App *a);
void ui_layout(App *a);
void ui_ensure_timer(App *a);
void ui_clear_timer(App *a);
void app_notice(App *a, BOOL err, const wchar_t *fmt, ...);
void ui_set_path_text(App *a, const wchar_t *s);
void ui_set_search_text(App *a, const wchar_t *s);
void ui_sync_edit_texts(App *a);
void ui_render(HDC dc, App *a, int W, int H);
App *app_create(HINSTANCE inst, const Options *opt, BOOL headless, int clientW, int clientH);
void app_destroy(App *a);
void app_show(HWND hwnd, int show);
void ui_commit_options(App *a);
void ui_apply_numeric(App *a, int which, int value, BOOL fromEdit);
void app_open_folder_dialog(App *a);
void app_export_dialog(App *a);
void ui_rename_begin(App *a);
void ui_rename_cancel(App *a);
void ui_rename_commit(App *a);
void ui_search_submit(App *a);
void ui_search_focus(App *a);
const wchar_t *app_cue_path(void);
const wchar_t *app_cue_search(void);

#endif /* APP_H */
