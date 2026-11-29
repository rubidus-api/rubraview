#ifndef RUBRAVIEW_ARCHIVE_EXTS_H
#define RUBRAVIEW_ARCHIVE_EXTS_H

/*
 * The archives the viewer opens as books, one list for the core and the app (R383, RV-340: the core's copy had
 * drifted from the app's). FultaArc finds each format from its content; the names only choose what is listed.
 *
 * RFC-0011 B4 (owner, 2026-11-28): ISO 9660 and UDF images, Microsoft CAB, LZH/LHA and the tar family (plain and
 * gzip, bzip2, xz, zstd, lzip wrapped), which FultaArc reads since v0.1.0. A single compressed file (.gz, .xz,
 * .zst ...), cpio and deb stay extract-only: they are rarely books.
 */
#define RUBRAVIEW_ARCHIVE_BOOKS \
    "*.cbz;*.zip;*.cb7;*.7z;*.cbr;*.rar;*.alz;*.egg;" \
    "*.cbt;*.tar;*.tgz;*.tbz;*.tbz2;*.txz;*.tzst;*.tlz;*.tar.gz;*.tar.bz2;*.tar.xz;*.tar.zst;*.tar.lz;" \
    "*.iso;*.udf;*.cab;*.lzh;*.lha"

/* What can be extracted besides (RV-207): the books and the rest FultaArc reads. */
#define RUBRAVIEW_ARCHIVE_EXTRACT_ONLY "*.gz;*.bz2;*.xz;*.zst;*.lz;*.cpio;*.deb"

#endif
