/*
 * R462 (RV-335, D-456): an area's words read by Windows in a process of its own: a picture from outside goes into a
 * component of Windows there, and one that ends it ends that process, not the viewer.
 *
 * This same program started with `--ocr <in> <out>`, two pipes (app_child_start, arclist.c). One request goes in, the
 * pixels after it; one answer comes back, the text after it. Nothing is written to disk or sent anywhere.
 */
#include "app.h"

#define OCR_MAGIC ((uint32_t)'R' | (uint32_t)'O' << 8 | (uint32_t)'C' << 16 | (uint32_t)'R' << 24)
#define OCR_TEXT_MAX (1u << 20)

typedef struct ocr_ask { uint32_t magic; int32_t width, height; char language[32]; } ocr_ask_t;
typedef struct ocr_said { uint32_t magic, state, size; char used[32]; } ocr_said_t;

static bool pipe_write(HANDLE to, const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    while (size > 0) {
        DWORD put = 0, part = size > (1u << 20) ? 1u << 20 : (DWORD)size;
        if (!WriteFile(to, p, part, &put, NULL) || put == 0) return false;
        p += put;
        size -= put;
    }
    return true;
}

static bool pipe_read(HANDLE from, void *data, size_t size) {
    uint8_t *p = (uint8_t *)data;
    while (size > 0) {
        DWORD got = 0, part = size > (1u << 20) ? 1u << 20 : (DWORD)size;
        if (!ReadFile(from, p, part, &got, NULL) || got == 0) return false;
        p += got;
        size -= got;
    }
    return true;
}

/* The answer's `size` bytes once they are there; the child's end, a stop or two minutes end the wait. */
static bool answer_read(app_child_t *c, void *data, size_t size, atomic_int *stop, ULONGLONG until) {
    uint8_t *p = (uint8_t *)data;
    while (size > 0) {
        if (atomic_load(stop) || GetTickCount64() > until) return false;
        bool over = WaitForSingleObject(c->process, 0) == WAIT_OBJECT_0;   /* asked first: what it said before its end is still read */
        DWORD there = 0;
        if (!PeekNamedPipe(c->out, NULL, 0, NULL, &there, NULL)) there = 0;
        if (there == 0) {
            if (over) return false;
            (void)WaitForSingleObject(c->process, 10);
            continue;
        }
        if (there > size) there = (DWORD)size;
        DWORD got = 0;
        if (!ReadFile(c->out, p, there, &got, NULL) || got == 0) return false;
        p += got;
        size -= got;
    }
    return true;
}

rubraview_ocr_state_t ocr_read_apart(proven_mem_view_t bgra, int32_t width, int32_t height, const char *language, atomic_int *stop,
                                     char **text, size_t *size, char used[32]) {
    *text = NULL;
    *size = 0;
    used[0] = '\0';
    ocr_ask_t ask = { .magic = OCR_MAGIC, .width = width, .height = height };
    rubraview_fmt(ask.language, sizeof ask.language, "{}", PROVEN_ARG(language));
    app_child_t c;
    if (!app_child_start(&c, L"--ocr")) return RUBRAVIEW_OCR_FAILED;
    ocr_said_t said = { 0 };
    ULONGLONG until = GetTickCount64() + 120000u;
    rubraview_ocr_state_t state = RUBRAVIEW_OCR_FAILED;
    if (pipe_write(c.in, &ask, sizeof ask) && pipe_write(c.in, bgra.ptr, bgra.size) && answer_read(&c, &said, sizeof said, stop, until) &&
        said.magic == OCR_MAGIC && said.state <= RUBRAVIEW_OCR_FAILED && said.size <= OCR_TEXT_MAX) {
        said.used[sizeof said.used - 1] = '\0';
        proven_sys_mem_copy(used, said.used, sizeof said.used);
        state = (rubraview_ocr_state_t)said.state;
        if (state == RUBRAVIEW_OCR_OK) {
            char *t = said.size > 0 ? (char *)rubraview_alloc(said.size) : NULL;
            if (t && answer_read(&c, t, said.size, stop, until)) { *text = t; *size = said.size; }
            else { rubraview_free(t); state = RUBRAVIEW_OCR_FAILED; }
        }
    }
    app_child_close(&c);
    return state;
}

static LONG WINAPI ocr_crash(EXCEPTION_POINTERS *e) {
    (void)e;
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_EXECUTE_HANDLER;
}

int ocr_main(const wchar_t *in_text, const wchar_t *out_text) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(ocr_crash);
    HANDLE in = (HANDLE)(uintptr_t)_wcstoui64(in_text, NULL, 10), to = (HANDLE)(uintptr_t)_wcstoui64(out_text, NULL, 10);
    ocr_ask_t ask;
    if (!pipe_read(in, &ask, sizeof ask) || ask.magic != OCR_MAGIC || ask.width <= 0 || ask.height <= 0 ||
        (uint64_t)ask.width * (uint64_t)ask.height > (uint64_t)100000000u) return 2;
    ask.language[sizeof ask.language - 1] = '\0';
    size_t whole = (size_t)ask.width * 4u * (size_t)ask.height, size = 0;
    uint8_t *bgra = (uint8_t *)rubraview_alloc(whole);
    char *text = (char *)rubraview_alloc(OCR_TEXT_MAX);
    if (!bgra || !text || !pipe_read(in, bgra, whole)) return 1;
    ocr_said_t said = { .magic = OCR_MAGIC };
    said.state = (uint32_t)rubraview_pal_ocr_read(rubraview_mem_view(bgra, whole), ask.width, ask.height, ask.language,
                                                  rubraview_mem_mut((uint8_t *)text, OCR_TEXT_MAX), &size, said.used);
    said.size = (uint32_t)size;
    return pipe_write(to, &said, sizeof said) && pipe_write(to, text, size) ? 0 : 1;   /* its memory goes with it */
}
