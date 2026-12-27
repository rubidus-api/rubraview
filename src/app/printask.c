/*
 * The printers, a printer's papers and its sheet, asked off the UI thread (R467.2, RV-420): a spooler that hangs or a
 * network printer that is off answers after a long time or never, and the window stood still with it. One asking at a
 * time: what is wanted meanwhile is asked when it has ended. The panel is up at once and is filled in when they answer.
 */
#include "app.h"

struct print_ask {
    print_ask_kind_t kind;
    int32_t want_paper, orientation;           /* a paper's own number, not its row */
    char printer[256];                         /* the one asked about; for PRINT_ASK_DEVICES the one last chosen */
    char names[32][256];
    size_t count;
    int32_t chosen;
    rubraview_printer_paper_t papers[160];
    size_t paper_count;
    int32_t paper;
    rubraview_print_sheet_t sheet;
    bool sheet_ok;
    HANDLE thread;
    volatile LONG done;
};

static SRWLOCK g_wake_lock = SRWLOCK_INIT;
static rubraview_window_t *g_wake;             /* NULL once the window goes: a thread still asking then wakes nobody */

static void ask_devices(print_ask_t *a) {
    size_t size = 1u << 20;
    void *mem = rubraview_alloc(size);
    if (!mem) return;
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = size });
    proven_u8str_view_t names[32];
    int32_t def = -1;
    size_t n = rubraview_pal_printers(&arena, names, 32, &def);
    a->chosen = -1;
    int32_t last = -1;
    for (size_t i = 0; i < n; ++i) {
        if (names[i].size >= sizeof(a->names[0])) continue;
        proven_sys_mem_copy(a->names[a->count], names[i].ptr, names[i].size);
        a->names[a->count][names[i].size] = '\0';
        if ((int32_t)i == def) a->chosen = (int32_t)a->count;
        if (a->printer[0] && proven_u8str_view_eq(names[i], cstr(a->printer))) last = (int32_t)a->count;
        a->count++;
    }
    rubraview_free(mem);
    if (last >= 0) a->chosen = last;
    if (a->chosen < 0 && a->count > 0) a->chosen = 0;
    rubraview_fmt(a->printer, sizeof(a->printer), "{}", PROVEN_ARG(a->chosen >= 0 ? a->names[a->chosen] : ""));
}

static void ask_papers(print_ask_t *a) {
    int32_t own = 0;
    a->paper = -1;
    a->paper_count = rubraview_pal_printer_papers(cstr(a->printer), a->papers, 160, &own);
    for (size_t i = 0; i < a->paper_count; ++i) if (a->papers[i].id == a->want_paper) a->paper = (int32_t)i;
    for (size_t i = 0; i < a->paper_count && a->paper < 0; ++i) if (a->papers[i].id == own) a->paper = (int32_t)i;
    a->want_paper = a->paper >= 0 ? a->papers[a->paper].id : 0;
}

static DWORD WINAPI ask_run(LPVOID param) {
    print_ask_t *a = (print_ask_t *)param;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);   /* a printer's driver may want it */
    if (a->kind == PRINT_ASK_DEVICES) ask_devices(a);
    if (a->printer[0]) {
        if (a->kind != PRINT_ASK_SHEET) ask_papers(a);
        a->sheet_ok = rubraview_pal_printer_sheet(cstr(a->printer), a->want_paper, a->orientation, &a->sheet);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    AcquireSRWLockExclusive(&g_wake_lock);
    InterlockedExchange(&a->done, 1);
    if (g_wake) rubraview_pal_window_wake(g_wake);
    ReleaseSRWLockExclusive(&g_wake_lock);
    return 0;
}

void print_ask(app_state_t *app, print_ask_kind_t kind) {
    if (kind > app->print_asking) app->print_asking = kind;
    app->print_sheet_ok = false;
    if (app->print_ask) {
        if (kind > app->print_ask_next) app->print_ask_next = kind;
        return;
    }
    print_ask_t *a = (print_ask_t *)rubraview_alloc_zero(1, sizeof(*a));
    if (!a) { app->print_asking = PRINT_ASK_NONE; return; }
    a->kind = kind;
    a->orientation = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("print"), PROVEN_LIT("orientation")));
    a->want_paper = kind == PRINT_ASK_SHEET
        ? (app->print_paper >= 0 && (size_t)app->print_paper < app->print_paper_count ? app->print_papers[app->print_paper].id : 0)
        : (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("print"), PROVEN_LIT("paper")));
    proven_u8str_view_t name = kind == PRINT_ASK_DEVICES ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("print"), PROVEN_LIT("printer"))
                                                         : print_printer_name(app);
    if (name.size < sizeof(a->printer)) rubraview_fmt(a->printer, sizeof(a->printer), "{}", PROVEN_ARG(name));
    AcquireSRWLockExclusive(&g_wake_lock);
    g_wake = app->window;
    ReleaseSRWLockExclusive(&g_wake_lock);
    a->thread = CreateThread(NULL, 0, ask_run, a, 0, NULL);
    if (!a->thread) { rubraview_free(a); app->print_asking = PRINT_ASK_NONE; return; }
    app->print_ask = a;
}

/* Each pass: what the printer answered, when the panel is still there and asks about that one. */
void print_ask_poll(app_state_t *app) {
    print_ask_t *a = app->print_ask;
    if (!a || !InterlockedCompareExchange(&a->done, 0, 0)) return;
    WaitForSingleObject(a->thread, INFINITE);
    CloseHandle(a->thread);
    app->print_ask = NULL;
    print_ask_kind_t next = app->print_ask_next;
    app->print_ask_next = PRINT_ASK_NONE;
    app->print_asking = next;
    if (!app->panel.open || !app->panel_is_print) {
        app->print_asking = PRINT_ASK_NONE;
        rubraview_free(a);
        return;
    }
    if (a->kind == PRINT_ASK_DEVICES && next != PRINT_ASK_DEVICES) {
        proven_sys_mem_copy(app->print_printer_names, a->names, sizeof(a->names));
        app->print_printer_count = a->count;
        app->print_printer = a->chosen;
    }
    if (next == PRINT_ASK_NONE && proven_u8str_view_eq(cstr(a->printer), print_printer_name(app))) {
        if (a->kind != PRINT_ASK_SHEET) {
            proven_sys_mem_copy(app->print_papers, a->papers, sizeof(a->papers));
            app->print_paper_count = a->paper_count;
            app->print_paper = a->paper;
        }
        app->print_sheet = a->sheet;
        app->print_sheet_ok = a->sheet_ok;
    }
    bool rows = a->kind != PRINT_ASK_SHEET;
    rubraview_free(a);
    if (next != PRINT_ASK_NONE) print_ask(app, next);
    if (rows) panel_open_print(app);
    app->media_new_picture = true;   /* drawn: the scene's summary does not name the sheet */
}

/* The window goes: a printer that has not answered is not waited for. */
void print_ask_quit(app_state_t *app) {
    AcquireSRWLockExclusive(&g_wake_lock);
    g_wake = NULL;
    ReleaseSRWLockExclusive(&g_wake_lock);
    app->print_ask = NULL;
}
