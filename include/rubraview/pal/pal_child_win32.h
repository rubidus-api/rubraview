#ifndef RUBRAVIEW_PAL_CHILD_WIN32_H
#define RUBRAVIEW_PAL_CHILD_WIN32_H

/*
 * RV-411 (RFC-0017 S-2): a child process of ours started the one way: it is given the handles named and no other of
 * ours, has no console window, and lives in a job that ends it when we end or when it faults. Windows only.
 */
#include <windows.h>
#include <stddef.h>

typedef struct rubraview_child {
    HANDLE process;   /* the caller's to close; NULL when it did not start */
    HANDLE job;       /* the same; closing it ends the child. NULL where no job could be made */
} rubraview_child_t;

/**
 * `program` run with the command line `line` (Windows may write into it) in `folder` (NULL: ours). `give` are the
 * `count` inheritable handles it gets, at least one. `standard`, when not NULL, are its input, output and error, which
 * must be among them. False with `out` empty when it could not be started.
 */
bool rubraview_pal_child_start(rubraview_child_t *out, const wchar_t *program, wchar_t *line, const wchar_t *folder,
                               HANDLE *give, size_t count, const HANDLE standard[3]);

#endif
