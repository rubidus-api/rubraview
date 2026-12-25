/*
 * A child process of ours, started (RV-411, RFC-0017 S-2). See pal_child_win32.h.
 */
#ifdef _WIN32
#include "rubraview/core.h"
#include "rubraview/pal/pal_child_win32.h"

bool rubraview_pal_child_start(rubraview_child_t *out, const wchar_t *program, wchar_t *line, const wchar_t *folder,
                               HANDLE *give, size_t count, const HANDLE standard[3]) {
    *out = (rubraview_child_t){ 0 };
    if (!program || !line || !give || count == 0) return false;
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)rubraview_alloc(attr_size);
    if (!attrs || !InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) { rubraview_free(attrs); return false; }
    PROCESS_INFORMATION pi = { 0 };
    BOOL started = FALSE;
    /* without the list it would be given every inheritable handle of ours: not started then */
    if (UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give, count * sizeof *give, NULL, NULL)) {
        STARTUPINFOEXW si = { .StartupInfo = { .cb = sizeof si }, .lpAttributeList = attrs };
        if (standard) {
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdInput = standard[0];
            si.StartupInfo.hStdOutput = standard[1];
            si.StartupInfo.hStdError = standard[2];
        }
        started = CreateProcessW(program, line, NULL, NULL, TRUE, CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                                 NULL, folder, &si.StartupInfo, &pi);
    }
    DeleteProcThreadAttributeList(attrs);
    rubraview_free(attrs);
    if (!started) return false;
    out->process = pi.hProcess;
    out->job = CreateJobObjectW(NULL, NULL);
    if (out->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        SetInformationJobObject(out->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        AssignProcessToJobObject(out->job, pi.hProcess);   /* before its first instruction: it was made suspended */
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return true;
}
#endif
