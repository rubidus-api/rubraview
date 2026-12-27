# Vendored miniz

This directory is a pinned snapshot of miniz, taken from the upstream
release archive rather than from a branch, so the bytes are reproducible.

- Upstream: https://github.com/richgel999/miniz
- Release: `3.1.2`
- Archive: `miniz-3.1.2.zip`, SHA-256
  `f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a`
- Retrieved: 2026-09-09
- Licence: MIT (see `LICENSE`, copied verbatim from the archive)

Copied from the archive unmodified: `miniz.c`, `miniz.h`, `LICENSE`,
`readme.md`. The examples were not copied.

## How it is used

Raw Deflate only: inflate for reading where `src/codec/inflate.c` is not used, and `tdefl_*` for writing (`src/write/write.c`).
The file was first imported with Rubraview's code. `MINIZ_NO_STDIO`, `MINIZ_NO_ARCHIVE_APIS` and the other definitions of the
Makefile (`MINIZ_DEF`) leave miniz's ZIP code out: the ZIP reader and writer are FultaArc's own.

## Updating

Do not edit the files here. To move to a newer release, replace them
from that release's archive and update the version, hash and date above.
