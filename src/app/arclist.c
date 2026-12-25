/*
 * RV-392 P4 (R446, D-443 Q2): an archive's entries listed in a process of its own, for a reading's thread. A broken
 * archive that ends its reader ends that process, not the viewer; a share that does not answer is left with it.
 *
 * This same program started with `--arc-list <in> <out>`, two pipes inherited by their handles and nothing else of ours.
 * One LIST goes in (the passwords with it: they are never on a command line), LISTED messages and a LISTED_END come
 * back (jobwire.h). A job object ends the child with the viewer.
 */
#include "app.h"
#include "rubraview/pal/pal_wide.h"

#define ARC_PIPE_BYTES (256u * 1024u)

/* The password just typed, alone; or the ones that worked this session, the newest first. */
void arc_keys_take(const app_state_t *app, arc_keys_t *keys) {
    *keys = (arc_keys_t){ 0 };
    if (app->open_password && app->open_password_len > 0 && app->open_password_len <= sizeof keys->text[0]) {
        proven_sys_mem_copy(keys->text[0], app->open_password, app->open_password_len);
        keys->len[0] = app->open_password_len;
        keys->n = 1;
        keys->given = true;
        return;
    }
    for (size_t k = app->password_count; k > 0; --k) {
        proven_sys_mem_copy(keys->text[keys->n], app->passwords[k - 1], app->password_lens[k - 1]);
        keys->len[keys->n++] = app->password_lens[k - 1];
    }
}

void arc_keys_wipe(arc_keys_t *keys) { secure_wipe(rubraview_mem_mut(keys, sizeof *keys)); }

/* Read here: what the child does, and what is done when no child can be started. */
static rubraview_archive_result_t list_here(const char *path, rubraview_codepage_t codepage, const proven_u8str_view_t *keys, size_t n,
                                            rubraview_archive_index_t *ix) {
    rubraview_archive_result_t r = rubraview_archive_index_read(path, codepage, NULL, ix);
    for (size_t k = 0; k < n && (r == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || r == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG); ++k) {
        char pw[513];
        if (keys[k].size >= sizeof pw) continue;
        proven_sys_mem_copy(pw, keys[k].ptr, keys[k].size);
        pw[keys[k].size] = '\0';
        r = rubraview_archive_index_read(path, codepage, pw, ix);
        secure_wipe(rubraview_mem_mut(pw, sizeof pw));
    }
    return r;
}

/* ---- the viewer's side ---- */

typedef app_child_t child_t;

void app_child_close(app_child_t *c) {
    if (c->in) CloseHandle(c->in);
    if (c->out) CloseHandle(c->out);
    if (c->process) CloseHandle(c->process);
    if (c->job) CloseHandle(c->job);   /* and with it the child, were it running */
    *c = (child_t){ 0 };
}

bool app_child_start(app_child_t *c, const wchar_t *verb) {
    *c = (child_t){ 0 };
    WCHAR exe[1024], line[1200];
    DWORD en = GetModuleFileNameW(NULL, exe, 1024);
    if (en == 0 || en >= 1024) return false;
    HANDLE theirs[2] = { NULL, NULL };
    bool ok = CreatePipe(&theirs[0], &c->in, NULL, ARC_PIPE_BYTES) && CreatePipe(&c->out, &theirs[1], NULL, ARC_PIPE_BYTES) &&
              SetHandleInformation(theirs[0], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) &&
              SetHandleInformation(theirs[1], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    ok = ok && rubraview_wfmt(line, 1200, "\"{}\" {} {} {}", PROVEN_ARG(rubraview_wide_view(exe)), PROVEN_ARG(rubraview_wide_view(verb)),
                              PROVEN_ARG((unsigned long long)(uintptr_t)theirs[0]), PROVEN_ARG((unsigned long long)(uintptr_t)theirs[1])) > 0;
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = ok ? (LPPROC_THREAD_ATTRIBUTE_LIST)rubraview_alloc(attr_size) : NULL;
    ok = attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size);
    PROCESS_INFORMATION pi = { 0 };
    if (ok) {
        ok = UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, theirs, sizeof theirs, NULL, NULL);
        STARTUPINFOEXW si = { .StartupInfo = { .cb = sizeof si }, .lpAttributeList = attrs };
        c->job = CreateJobObjectW(NULL, NULL);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        if (c->job) SetInformationJobObject(c->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        ok = ok && CreateProcessW(exe, line, NULL, NULL, TRUE, CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                                  NULL, NULL, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(attrs);
    }
    rubraview_free(attrs);
    if (theirs[0]) CloseHandle(theirs[0]);
    if (theirs[1]) CloseHandle(theirs[1]);
    if (!ok) { app_child_close(c); return false; }
    c->process = pi.hProcess;
    if (c->job) AssignProcessToJobObject(c->job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return true;
}

/* What the child says, until it has said it all: false when it ended before that, or said what is not a listing. */
static bool child_listen(child_t *c, atomic_int *stop, atomic_int *found, rubraview_jobwire_listing_t *l) {
    uint8_t *buf = NULL;
    size_t len = 0, cap = 0;
    bool ok = true;
    while (ok && !l->ended && !atomic_load(stop)) {
        bool over = WaitForSingleObject(c->process, 0) == WAIT_OBJECT_0;   /* asked first: what it said before its end is still read */
        DWORD there = 0;
        if (!PeekNamedPipe(c->out, NULL, 0, NULL, &there, NULL)) there = 0;
        if (there == 0) {
            if (over) break;
            (void)WaitForSingleObject(c->process, 4);
            continue;
        }
        if (len + there > cap) {
            size_t more = cap ? cap * 2 : ARC_PIPE_BYTES * 2;
            while (more < len + there) more *= 2;
            uint8_t *bigger = more <= 2u * RUBRAVIEW_JOBWIRE_MAX ? (uint8_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)buf, .size = more }) : NULL;
            if (!bigger) break;
            buf = bigger;
            cap = more;
        }
        DWORD got = 0;
        if (!ReadFile(c->out, buf + len, there, &got, NULL)) break;
        len += got;
        size_t at = 0, used = 0;
        rubraview_jobwire_msg_t m;
        int took = 0;
        while (ok && !l->ended && (took = rubraview_jobwire_take(buf + at, len - at, &m, &used)) == 1) {
            at += used;
            ok = rubraview_jobwire_take_listed(&m, l);
        }
        if (took < 0) ok = false;
        if (at > 0) { proven_sys_mem_move(buf, buf + at, len - at); len -= at; }
        atomic_store(found, l->ix.count > INT_MAX ? INT_MAX : (int)l->ix.count);
    }
    rubraview_free(buf);
    return ok && l->ended;
}

/* The entries of the archive at `path` into `ix`, on a thread of the caller's; `*broke` when its reader ended on it. */
rubraview_archive_result_t arclist_read(proven_u8str_view_t path, rubraview_codepage_t codepage, const arc_keys_t *keys,
                                        atomic_int *stop, atomic_int *found, rubraview_archive_index_t *ix, bool *broke) {
    *ix = (rubraview_archive_index_t){ 0 };
    *broke = false;
    proven_u8str_view_t tries[RUBRAVIEW_JOBWIRE_LIST_KEYS];
    size_t n = 0;
    for (; n < keys->n && n < RUBRAVIEW_JOBWIRE_LIST_KEYS; ++n) tries[n] = rubraview_bytes_view(keys->text[n], keys->len[n]);
    child_t c;
    if (!app_child_start(&c, L"--arc-list")) {   /* no process to be had: read here, as it was before */
        char *z = rubraview_strndup_view(path);
        rubraview_archive_result_t r = z ? list_here(z, codepage, tries, n, ix) : RUBRAVIEW_ARCHIVE_CANNOT_READ;
        rubraview_free(z);
        return r;
    }
    rubraview_jobwire_out_t ask = { 0 };
    rubraview_jobwire_put_list(&ask, path, (int32_t)codepage, tries, n);
    DWORD sent = 0;   /* the pipe holds all of it: nothing to wait for */
    bool ok = ask.len > 0 && ask.len < ARC_PIPE_BYTES && WriteFile(c.in, ask.data, (DWORD)ask.len, &sent, NULL) && sent == ask.len;
    if (ask.data) secure_wipe(rubraview_mem_mut(ask.data, ask.cap));
    rubraview_jobwire_out_free(&ask);
    rubraview_jobwire_listing_t l = { 0 };
    ok = ok && child_listen(&c, stop, found, &l);
    app_child_close(&c);   /* it has nothing more to do; one still reading (a Cancel) ends here */
    if (ok && l.result == RUBRAVIEW_ARCHIVE_DONE) { *ix = l.ix; return RUBRAVIEW_ARCHIVE_DONE; }
    rubraview_archive_index_free(&l.ix);
    if (ok) return l.result;
    if (atomic_load(stop)) return RUBRAVIEW_ARCHIVE_CANCELLED;
    *broke = true;
    return RUBRAVIEW_ARCHIVE_CANNOT_READ;
}

/* ---- the child ---- */

static LONG WINAPI arc_crash(EXCEPTION_POINTERS *e) {
    (void)e;
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_EXECUTE_HANDLER;
}

static bool send_all(HANDLE to, rubraview_jobwire_out_t *out) {
    size_t at = 0;
    while (at < out->len) {
        DWORD put = 0;
        if (!WriteFile(to, out->data + at, (DWORD)(out->len - at), &put, NULL) || put == 0) return false;   /* nobody listens now */
        at += put;
    }
    rubraview_jobwire_out_drop(out, out->len);
    return true;
}

int arclist_main(const wchar_t *in_text, const wchar_t *out_text) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(arc_crash);
    HANDLE in = (HANDLE)(uintptr_t)_wcstoui64(in_text, NULL, 10), to = (HANDLE)(uintptr_t)_wcstoui64(out_text, NULL, 10);
    static uint8_t buf[ARC_PIPE_BYTES];
    size_t len = 0, used = 0;
    rubraview_jobwire_msg_t m;
    int took;
    while ((took = rubraview_jobwire_take(buf, len, &m, &used)) == 0) {
        DWORD got = 0;
        if (len == sizeof buf || !ReadFile(in, buf + len, (DWORD)(sizeof buf - len), &got, NULL) || got == 0) return 2;
        len += got;
    }
    proven_u8str_view_t path, keys[RUBRAVIEW_JOBWIRE_LIST_KEYS];
    int32_t codepage = 0;
    size_t n = 0;
    if (took < 0 || !rubraview_jobwire_get_list(&m, &path, &codepage, keys, &n)) return 2;
    WCHAR slow[16];   /* RUBRAVIEW_READ_SLOW=<ms>: a slow share played for the VM checks, as for the other readings */
    DWORD sn = GetEnvironmentVariableW(L"RUBRAVIEW_READ_SLOW", slow, 16);
    if (sn > 0 && sn < 16) Sleep((DWORD)wcstoul(slow, NULL, 10));
    char *z = rubraview_strndup_view(path);
    if (!z) return 1;
    rubraview_archive_index_t ix = { 0 };
    rubraview_archive_result_t r = list_here(z, (rubraview_codepage_t)codepage, keys, n, &ix);
    secure_wipe(rubraview_mem_mut(buf, sizeof buf));
    rubraview_jobwire_out_t out = { 0 };
    size_t count = r == RUBRAVIEW_ARCHIVE_DONE ? ix.count : 0;
    for (size_t at = 0; at < count;)
        if (!rubraview_jobwire_put_listed(&out, &ix, &at, RUBRAVIEW_JOBWIRE_LISTED_BYTES) || !send_all(to, &out)) return 1;
    rubraview_jobwire_put_listed_end(&out, r, count);
    return send_all(to, &out) ? 0 : 1;   /* its memory goes with it */
}
