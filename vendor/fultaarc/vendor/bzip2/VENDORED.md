# Vendored bzip2 (standard, decoder and encoder)

- Upstream: https://sourceware.org/bzip2/ , release 1.0.8 (13 July 2019)
- Archive: `bzip2-1.0.8.tar.gz`, SHA-256 `ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269`,
  downloaded 2026-10-03 from https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz
- Licence: bzip2 licence, BSD-style (`LICENSE`, verbatim)
- Copied: `bzlib.c`, `bzlib.h`, `bzlib_private.h`, `decompress.c`, `compress.c`, `blocksort.c`, `huffman.c`,
  `crctable.c`, `randtable.c` — unmodified. Built with `-DBZ_NO_STDIO`.
- Used for: reading and writing ZIP method 12 and 7z `040202`; reading EGG method 2. ALZ's cut-down framing has a decoder of its own in
  `src/alz/` (D-072).
