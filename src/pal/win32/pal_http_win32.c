/* RV-323 (R369, R370, D-411): see pal_http.h. */
#include "rubraview/pal/pal_http.h"
#include "rubraview/version.h"
#include "rubraview/pal/pal_wide.h"
#include "rubraview/pal/pal_fs.h"
#include <windows.h>
#include <winhttp.h>

static void say(rubraview_http_reply_t *out, const char *what, DWORD err) {
    rubraview_fmt(out->why, sizeof out->why, "{} (error {})", PROVEN_ARG(what), PROVEN_ARG((unsigned long)err));
}

/* UTF-8 to a new wide string (rubraview_free it); NULL when it does not convert. */
static wchar_t *wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)rubraview_alloc((size_t)n * sizeof(wchar_t));
    if (w && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) { rubraview_free(w); return NULL; }
    return w;
}

/* The request made and its answer's headers read; the caller reads the body. */
typedef struct http_call {
    HINTERNET session, connect, request;
} http_call_t;

static void call_close(http_call_t *c) {
    if (c->request) WinHttpCloseHandle(c->request);
    if (c->connect) WinHttpCloseHandle(c->connect);
    if (c->session) WinHttpCloseHandle(c->session);
    c->request = c->connect = c->session = NULL;
}

static bool call_start(http_call_t *c, const char *method, const char *url, const char *content_type, const uint8_t *body,
                       size_t body_size, const char *header, uint32_t timeout_ms, bool (*address_ok)(const char *),
                       rubraview_http_reply_t *out) {
    proven_sys_mem_set(c, 0, sizeof *c);
    if (!method || !url || body_size > 0x7FFFFFFF) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("bad request")); return false; }
    wchar_t *wurl = wide(url), *wmethod = wide(method);
    wchar_t *wheaders = NULL;
    char head[512];
    int hn = 0;
    if (content_type) hn += rubraview_fmt(head + hn, sizeof head - (size_t)hn, "Content-Type: {}\r\n", PROVEN_ARG(content_type));
    if (header && hn >= 0) hn += rubraview_fmt(head + hn, sizeof head - (size_t)hn, "{}\r\n", PROVEN_ARG(header));
    if (hn > 0) wheaders = wide(head);
    bool ok = false;
    URL_COMPONENTS parts = { .dwStructSize = sizeof parts };
    wchar_t host[256] = { 0 }, path[2048] = { 0 };
    parts.lpszHostName = host; parts.dwHostNameLength = RUBRAVIEW_COUNT_OF(host);
    parts.lpszUrlPath = path;  parts.dwUrlPathLength = RUBRAVIEW_COUNT_OF(path);
    wchar_t extra[2048] = { 0 };
    parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = RUBRAVIEW_COUNT_OF(extra);
    if (!wurl || !wmethod || !WinHttpCrackUrl(wurl, 0, 0, &parts)) { say(out, "address not understood", GetLastError()); goto done; }
    if (parts.nScheme != INTERNET_SCHEME_HTTPS) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("only https")); goto done; }
    {
        wchar_t agent[96];
        MultiByteToWideChar(CP_UTF8, 0, "Rubraview " RUBRAVIEW_VERSION_STRING " (https://github.com/rubidus-api/rubraview)", -1, agent, RUBRAVIEW_COUNT_OF(agent));
        c->session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!c->session) c->session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);   /* before Windows 8.1 */
    }
    if (!c->session) { say(out, "no network session", GetLastError()); goto done; }
    WinHttpSetTimeouts(c->session, (int)timeout_ms, (int)timeout_ms, (int)timeout_ms, (int)timeout_ms);
    c->connect = WinHttpConnect(c->session, host, parts.nPort, 0);
    if (!c->connect) { say(out, "could not reach the server", GetLastError()); goto done; }
    {
        wchar_t object[4096];
        object[0] = 0;
        size_t a = rubraview_wlen(path), b = rubraview_wlen(extra);
        if (a + b + 1 > RUBRAVIEW_COUNT_OF(object)) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("address too long")); goto done; }
        rubraview_wcopy(object, RUBRAVIEW_COUNT_OF(object), path);
        rubraview_wcat(object, RUBRAVIEW_COUNT_OF(object), extra);
        c->request = WinHttpOpenRequest(c->connect, wmethod, object, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    }
    if (!c->request) { say(out, "could not make the request", GetLastError()); goto done; }
    if (!WinHttpSendRequest(c->request, wheaders ? wheaders : WINHTTP_NO_ADDITIONAL_HEADERS, wheaders ? (DWORD)-1L : 0,
                            (LPVOID)body, (DWORD)body_size, (DWORD)body_size, 0) ||
        !WinHttpReceiveResponse(c->request, NULL)) {
        DWORD e = GetLastError();
        say(out, e == ERROR_WINHTTP_TIMEOUT ? "no answer in time" : e == ERROR_WINHTTP_NAME_NOT_RESOLVED ? "no network (the name was not found)"
                 : e == ERROR_WINHTTP_CANNOT_CONNECT ? "could not connect" : "the request failed", e);
        goto done;
    }
    if (address_ok) {   /* RV-341: where the answer came from, after any redirect (WinHTTP never goes from https to http) */
        wchar_t final_url[4096];
        DWORD len = sizeof final_url;
        char utf8[4096 * 3];
        if (!WinHttpQueryOption(c->request, WINHTTP_OPTION_URL, final_url, &len) ||
            WideCharToMultiByte(CP_UTF8, 0, final_url, -1, utf8, (int)sizeof utf8, NULL, NULL) <= 0 || !address_ok(utf8)) {
            rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the answer came from an address not allowed"));
            goto done;
        }
    }
    {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(c->request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        out->status = (int)status;
    }
    ok = true;
done:
    if (!ok) call_close(c);
    rubraview_free(wurl);
    rubraview_free(wmethod);
    rubraview_free(wheaders);
    return ok;
}

/* The body into memory, at most `max_bytes` (`too_big` set when there was more). */
static bool read_to_memory(HINTERNET request, size_t max_bytes, bool *too_big, rubraview_http_reply_t *out) {
    size_t cap = 64u * 1024u, n = 0;
    uint8_t *buf = (uint8_t *)rubraview_alloc(cap + 1);
    if (!buf) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("no memory")); return false; }
    for (;;) {
        DWORD avail = 0, got = 0;
        if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
        if (n + avail > max_bytes) { if (too_big) *too_big = true; avail = (DWORD)(max_bytes - n); }
        if (avail == 0) break;
        if (n + avail > cap) {
            size_t grown = cap * 2 < n + avail ? n + avail : cap * 2;
            uint8_t *more = (uint8_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = buf, .size = grown + 1 });
            if (!more) break;
            buf = more;
            cap = grown;
        }
        if (!WinHttpReadData(request, buf + n, avail, &got) || got == 0) break;
        n += got;
    }
    buf[n] = 0;
    out->body = buf;
    out->size = n;
    return true;
}

bool rubraview_pal_http(const char *method, const char *url, const char *content_type, const uint8_t *body, size_t body_size,
                        const char *header, uint32_t timeout_ms, size_t max_bytes, rubraview_http_reply_t *out) {
    if (!out) return false;
    proven_sys_mem_set(out, 0, sizeof *out);
    if (max_bytes == 0) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("bad request")); return false; }
    http_call_t c;
    if (!call_start(&c, method, url, content_type, body, body_size, header, timeout_ms, NULL, out)) return false;
    bool ok = read_to_memory(c.request, max_bytes, NULL, out);
    call_close(&c);
    return ok;
}

bool rubraview_pal_http_get(const rubraview_http_get_t *how, rubraview_http_reply_t *out) {
    if (!out) return false;
    proven_sys_mem_set(out, 0, sizeof *out);
    if (!how || !how->url || how->max_bytes == 0) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("bad request")); return false; }
    http_call_t c;
    if (!call_start(&c, "GET", how->url, NULL, NULL, 0, how->header, how->timeout_ms, how->address_ok, out)) return false;
    bool ok = false;
    if (out->status != 200) {   /* nothing written for an error page */
        rubraview_fmt(out->why, sizeof out->why, "the server answered {}", PROVEN_ARG(out->status));
        goto done;
    }
    {
        wchar_t length[32];
        DWORD len = sizeof length;
        if (how->total) *how->total = -1;
        if (WinHttpQueryHeaders(c.request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &len, WINHTTP_NO_HEADER_INDEX)) {
            int64_t v = 0;
            for (size_t i = 0; length[i] >= L'0' && length[i] <= L'9' && i < 19; ++i) v = v * 10 + (length[i] - L'0');
            if (v > 0 && (uint64_t)v > how->max_bytes) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the file is larger than allowed")); goto done; }
            if (how->total) *how->total = v;
        }
    }
    if (!how->to_file) {
        bool too_big = false;
        ok = read_to_memory(c.request, (size_t)how->max_bytes, &too_big, out);
        if (ok && too_big) { rubraview_pal_http_free(out); rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the answer is larger than allowed")); ok = false; }
        goto done;
    }
    {
        wchar_t wpath[1024];
        if (!rubraview_pal_path_wide(proven_u8str_view_from_cstr(how->to_file), wpath, RUBRAVIEW_COUNT_OF(wpath))) {
            rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the file's name is too long"));
            goto done;
        }
        HANDLE f = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) { say(out, "could not make the file", GetLastError()); goto done; }
        enum { CHUNK = 256 * 1024 };
        uint8_t *buf = (uint8_t *)rubraview_alloc(CHUNK);
        uint64_t n = 0;
        bool wrote = buf != NULL, cut = false;
        while (wrote) {
            if (how->stop && InterlockedCompareExchange(how->stop, 0, 0)) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("stopped")); wrote = false; break; }
            DWORD avail = 0, got = 0, put = 0;
            if (!WinHttpQueryDataAvailable(c.request, &avail)) { say(out, "the download broke off", GetLastError()); wrote = false; break; }
            if (avail == 0) break;
            if (avail > CHUNK) avail = CHUNK;
            if (n + avail > how->max_bytes) { rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the file is larger than allowed")); wrote = false; break; }
            if (!WinHttpReadData(c.request, buf, avail, &got)) { say(out, "the download broke off", GetLastError()); wrote = false; break; }
            if (got == 0) break;
            if (!WriteFile(f, buf, got, &put, NULL) || put != got) { say(out, "could not write the file", GetLastError()); wrote = false; break; }
            n += got;
            if (how->got) InterlockedExchange64(how->got, (LONG64)n);
        }
        if (wrote && how->total && *how->total > 0 && (uint64_t)*how->total != n) { cut = true; rubraview_fmt(out->why, sizeof out->why, "{}", PROVEN_ARG("the download ended early")); }
        rubraview_free(buf);
        CloseHandle(f);
        if (!wrote || cut) { DeleteFileW(wpath); goto done; }
        out->size = (size_t)n;
        ok = true;
    }
done:
    call_close(&c);
    return ok;
}

void rubraview_pal_http_free(rubraview_http_reply_t *reply) {
    if (!reply) return;
    rubraview_free(reply->body);
    reply->body = NULL;
    reply->size = 0;
}
