#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#include <string.h>
#include "rubraview/pal/pal_process.h"
#include "rubraview/pal/pal_net.h"
#include "rubraview/pal/pal_wide.h"
#include "rubraview/iogov.h"

static proven_u8str_view_t wide_to_u8(proven_arena_t *arena, const WCHAR *wide) {
    int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (len <= 1) return (proven_u8str_view_t){0};
    proven_result_mem_mut_t res = proven_arena_alloc(arena, (proven_size_t)len);
    if (!proven_is_ok(res.err)) return (proven_u8str_view_t){0};
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, (char*)res.value.ptr, len, NULL, NULL);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = (proven_size_t)(len - 1) };
}

bool rubraview_pal_process_ui_language(char *buf, size_t cap) {
    if (!buf || cap == 0) return false;
    WCHAR name[LOCALE_NAME_MAX_LENGTH];
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0) <= 0) return false;
    int n = WideCharToMultiByte(CP_UTF8, 0, name, -1, buf, (int)cap, NULL, NULL);
    return n > 1;
}

proven_u8str_view_t rubraview_pal_process_executable(proven_arena_t *arena) {
    if (!arena) return (proven_u8str_view_t){0};
    WCHAR path[32768];
    DWORD n = GetModuleFileNameW(NULL, path, (DWORD)(sizeof(path) / sizeof(path[0])));
    if (n == 0 || n >= sizeof(path) / sizeof(path[0])) return (proven_u8str_view_t){0};
    return wide_to_u8(arena, path);
}

static bool start_process(proven_u8str_view_t command_line, DWORD flags) {
    if (command_line.size == 0) return false;

    int wide_len = MultiByteToWideChar(CP_UTF8, 0, (const char *)command_line.ptr, (int)command_line.size, NULL, 0);
    if (wide_len <= 0) return false;
    /* CreateProcessW may write into the command line, so it gets a
       writable copy rather than a pointer into the caller's arena. */
    WCHAR *wide = (WCHAR*)HeapAlloc(GetProcessHeap(), 0, ((size_t)wide_len + 1) * sizeof(WCHAR));
    if (!wide) return false;
    MultiByteToWideChar(CP_UTF8, 0, (LPCCH)command_line.ptr, (int)command_line.size, wide, wide_len);
    wide[wide_len] = L'\0';

    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    /* The handles are closed at once — nothing here waits for it, which
       is the point: the process outlives this viewer. */
    BOOL ok = CreateProcessW(NULL, wide, NULL, NULL, FALSE,
                             flags, NULL, NULL, &si, &pi);
    HeapFree(GetProcessHeap(), 0, wide);
    if (!ok) return false;
    AllowSetForegroundWindow(pi.dwProcessId);   /* RV-372: a job's window comes up in front, with the keys */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool rubraview_pal_process_run_wait(proven_u8str_view_t command_line, uint32_t timeout_ms, int *exit_code) {
    if (exit_code) *exit_code = -1;
    if (command_line.size == 0) return false;
    int wide_len = MultiByteToWideChar(CP_UTF8, 0, (const char *)command_line.ptr, (int)command_line.size, NULL, 0);
    if (wide_len <= 0) return false;
    WCHAR *wide = (WCHAR*)HeapAlloc(GetProcessHeap(), 0, ((size_t)wide_len + 1) * sizeof(WCHAR));
    if (!wide) return false;
    MultiByteToWideChar(CP_UTF8, 0, (LPCCH)command_line.ptr, (int)command_line.size, wide, wide_len);
    wide[wide_len] = L'\0';
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi = {0};
    BOOL ok = CreateProcessW(NULL, wide, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    HeapFree(GetProcessHeap(), 0, wide);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    bool ended = WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_OBJECT_0;
    DWORD code = 0;
    if (!ended) TerminateProcess(pi.hProcess, 1);   /* past its time: it is ended, and counts as failed */
    else if (GetExitCodeProcess(pi.hProcess, &code) && exit_code) *exit_code = (int)code;
    CloseHandle(pi.hProcess);
    return ended;
}

bool rubraview_pal_process_start_console(proven_u8str_view_t command_line) {
    return start_process(command_line, CREATE_NEW_CONSOLE);   /* a window of its own to report into */
}

bool rubraview_pal_process_start(proven_u8str_view_t command_line) {
    return start_process(command_line, 0);
}

bool rubraview_pal_process_start_apart(proven_u8str_view_t command_line) {
    return start_process(command_line, CREATE_BREAKAWAY_FROM_JOB) || start_process(command_line, 0);   /* a job that holds on: as it is */
}

static bool started_of(HANDLE h, uint64_t *started) {
    FILETIME created, ended, kernel, user;
    if (!GetProcessTimes(h, &created, &ended, &kernel, &user)) return false;
    if (started) *started = ((uint64_t)created.dwHighDateTime << 32) | created.dwLowDateTime;
    return true;
}

bool rubraview_pal_process_started(uint32_t pid, uint64_t *started) {
    if (pid == 0) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    DWORD code = 0;
    bool running = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE && started_of(h, started);
    CloseHandle(h);
    return running;
}

uint32_t rubraview_pal_process_self(uint64_t *started) {
    if (!started_of(GetCurrentProcess(), started) && started) *started = 0;
    return (uint32_t)GetCurrentProcessId();
}

uint64_t rubraview_mhost_children_read_bytes(void);   /* pal_media_host.c */

bool rubraview_pal_process_read_bytes(uint64_t *bytes) {
    if (!bytes) return false;
    IO_COUNTERS io;
    if (!GetProcessIoCounters(GetCurrentProcess(), &io)) return false;
    *bytes = io.ReadTransferCount + rubraview_mhost_children_read_bytes();
    return true;
}

bool rubraview_pal_process_write_bytes(uint64_t *bytes) {
    if (!bytes) return false;
    IO_COUNTERS io;
    if (!GetProcessIoCounters(GetCurrentProcess(), &io)) return false;
    *bytes = io.WriteTransferCount;
    return true;
}

static uint64_t ft_u64(FILETIME ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
}

bool rubraview_pal_process_cpu_times(uint64_t *sys_idle, uint64_t *sys_total, uint64_t *proc_total) {
    FILETIME idle, kernel, user;
    if (!GetSystemTimes(&idle, &kernel, &user)) return false;
    if (sys_idle) *sys_idle = ft_u64(idle);
    if (sys_total) *sys_total = ft_u64(kernel) + ft_u64(user);
    if (proc_total) {
        FILETIME c, e, pk, pu;
        if (GetProcessTimes(GetCurrentProcess(), &c, &e, &pk, &pu)) {
            *proc_total = ft_u64(pk) + ft_u64(pu);
        } else {
            *proc_total = 0;
        }
    }
    return true;
}

uint32_t rubraview_pal_process_cpu_count(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (uint32_t)si.dwNumberOfProcessors : 1u;
}

int32_t rubraview_pal_storage_tier(proven_u8str_view_t path) {
    if (path.size == 0) return (int32_t)RUBRAVIEW_IO_SLOW_DISK;
    if (rubraview_pal_net_is_remote(path)) return (int32_t)RUBRAVIEW_IO_REMOTE_SMB;

    WCHAR wide[4096], volume[MAX_PATH];
    if (!rubraview_pal_path_wide(path, wide, 4096) || !GetVolumePathNameW(wide, volume, MAX_PATH)) {
        return (int32_t)RUBRAVIEW_IO_SLOW_DISK;
    }
    UINT dtype = GetDriveTypeW(volume);
    if (dtype == DRIVE_REMOTE) return (int32_t)RUBRAVIEW_IO_REMOTE_SMB;
    if (dtype != DRIVE_FIXED) return (int32_t)RUBRAVIEW_IO_SLOW_DISK;
    if (!(volume[0] && volume[1] == L':')) return (int32_t)RUBRAVIEW_IO_SLOW_DISK;

    WCHAR letter = volume[0];
    if (letter >= L'a' && letter <= L'z') letter = (WCHAR)(letter - L'a' + L'A');
    static volatile LONG g_drive_tier[26]; /* 0=unknown, 1=FAST_SSD, 2=SLOW_DISK */
    int idx = (letter >= L'A' && letter <= L'Z') ? (int)(letter - L'A') : -1;
    if (idx >= 0) {
        LONG cached = InterlockedCompareExchange(&g_drive_tier[idx], 0, 0);
        if (cached == 1) return (int32_t)RUBRAVIEW_IO_FAST_SSD;
        if (cached == 2) return (int32_t)RUBRAVIEW_IO_SLOW_DISK;
    }

    int32_t tier = (int32_t)RUBRAVIEW_IO_SLOW_DISK;
    WCHAR device[8] = { L'\\', L'\\', L'.', L'\\', letter, L':', 0 };
    HANDLE drive = CreateFileW(device, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (drive != INVALID_HANDLE_VALUE) {
        STORAGE_PROPERTY_QUERY query = {
            .PropertyId = StorageDeviceSeekPenaltyProperty,
            .QueryType = PropertyStandardQuery,
        };
        DEVICE_SEEK_PENALTY_DESCRIPTOR answer = {0};
        DWORD got = 0;
        if (DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                            &answer, sizeof(answer), &got, NULL) && got >= sizeof(answer)) {
            tier = answer.IncursSeekPenalty ? (int32_t)RUBRAVIEW_IO_SLOW_DISK : (int32_t)RUBRAVIEW_IO_FAST_SSD;
        }
        CloseHandle(drive);
    }
    if (idx >= 0) {
        InterlockedExchange(&g_drive_tier[idx], tier == (int32_t)RUBRAVIEW_IO_FAST_SSD ? 1 : 2);
    }
    return tier;
}

#endif /* _WIN32 */

/* GetCurrentPackageFamilyName is in kernel32 from Windows 8; looked up by
   name so nothing more is linked. APPMODEL_ERROR_NO_PACKAGE (15700) when
   the program was not started from a package. */
bool rubraview_pal_process_packaged(char *family, size_t cap) {
    typedef LONG (WINAPI *family_fn)(UINT32 *, PWSTR);
    if (family && cap > 0) family[0] = '\0';
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    family_fn get = kernel ? (family_fn)(void *)GetProcAddress(kernel, "GetCurrentPackageFamilyName") : NULL;
    if (!get) return false;
    WCHAR name[256];
    UINT32 length = 256;
    if (get(&length, name) != ERROR_SUCCESS) return false;
    if (family && cap > 0 && WideCharToMultiByte(CP_UTF8, 0, name, -1, family, (int)cap, NULL, NULL) <= 0) family[0] = '\0';
    return true;
}
