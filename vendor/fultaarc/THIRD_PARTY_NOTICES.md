# Third-party notices

FultaArc is MIT-licensed (`LICENSE`). It contains or derives data from the following works.

| Component | Where | Licence |
|---|---|---|
| proven_c_lib v0.121.0 (proven_base and proven_crypto) | `vendor/proven/` | MIT (`vendor/proven/LICENSE`; its own notices in `vendor/proven/THIRD_PARTY_NOTICES.md`, of which Brotli and CORE-MATH belong to parts not taken) |
| LZMA SDK 26.05 (Igor Pavlov; PPMd var.H by Dmitry Shkarin) | `vendor/lzma/` | public domain (`vendor/lzma/LICENSE.txt`) |
| miniz 3.1.2 | `vendor/miniz/` | MIT (`vendor/miniz/LICENSE`) |
| bzip2 1.0.8 (Julian Seward) | `vendor/bzip2/` | bzip2 licence (`vendor/bzip2/LICENSE`) |
| Zstandard 1.5.7, decoder and encoder (Meta Platforms, Inc. and affiliates) | `vendor/zstd/` | BSD-3-Clause (`vendor/zstd/LICENSE`; upstream is dual BSD/GPLv2) |
| Unicode mapping data (Microsoft code pages 437, 866, 1251, 1252, 932, 936, 949, 950; KOI8-R) | `src/text/cp_tables.c` (generated) | Unicode License v3, below |

A program distributed with FultaArc's library inside must carry these texts: `LICENSE`, `vendor/proven/LICENSE`, `vendor/miniz/LICENSE`,
`vendor/bzip2/LICENSE`, `vendor/zstd/LICENSE`, and the Unicode License below. The LZMA SDK is in the public domain.

## Consulted, not contained

These works were used to *make* part of FultaArc but no code, table or text of theirs is in it, so they carry no
notice obligation here; they are named so that a reader checking FultaArc's licence position can see them. How each was used, and on what
terms, is set out per format in `docs/provenance/`.

| Work | Licence | How it was used |
|---|---|---|
| Haruhiko Okumura, `ar002` (1990) | public domain (the author's `00README.txt`: "released to the public domain") | read, built and run by the LHA clean room as a reference; `src/lha/lhadec/` re-expresses the format in that room's own specification and code |
| Simon Howard, lhasa 0.6.0 | ISC | its `lha` program run as a black box (output compared) and its test archives used as test data, by the LHA clean room and by FultaArc's tests (`tests/manifests/lha.txt`); its source was not read |
| UNLHA32.DLL 3.00 (Micco; compression routines by Haruyasu Yoshizaki and Haruhiko Okumura) | freeware, under its package's terms | run as a black box by the LHA clean room, at the project owner's instruction, to observe `-lh2-`/`-lh3-`; not redistributed; its source was not read |
| Yoshihiko Mino, PMarc 2.00 and PMext 2.22 | freeware, no use for profit | run privately as a black box by the LHA clean room to observe `-pm2-`; not redistributed; no PMarc source or format description was read |
| RunCPM (Mockba the Borg) | MIT | built and run by the LHA clean room as the CP/M runtime for the PMarc programs; nothing of it is in FultaArc |
| libarchive 3.7.7, RAR and RAR 5 readers | BSD-2-Clause | read by the `rar-spec` room to write RAR 2.0-7.0's specification; its test archives are private test data |
| nwaples/rardecode | BSD-2-Clause | read by the `rar-spec` room for the same specification; both notices: `docs/provenance/rar/LICENSES.md` |
| RARLAB's RAR 5.0 technical note | published by RARLAB | read by the `rar-spec` room |
| RAR 2.50, 3.93, 6.24, 7.12, WinRAR 2.90, UnRAR 7.3.1 | their own terms | run as black boxes to make and test archives; UnRAR's source was not read; not redistributed |
| ALZip 4.9 to 12.37 | its own terms | run as a black box by the ALZ, EGG and AZO rooms; not inspected, not redistributed |
| unalz 0.65 | zlib | read for the specification of the ALZ reader up to v0.1.4, which is no longer in FultaArc (`docs/provenance/alz/provenance.md`); run as an oracle |
| namu.wiki's page on AZO; LZMA SDK `lzma-specification.txt` | the page's own terms; public domain | hypotheses tested against ALZip by the AZO room |
| Windows' `cabinet.dll` and `extrac32.exe`, Microsoft's Diamond (`DIAMOND.EXE` 1.00) | their own terms | run as black boxes by the Quantum room; not inspected, not redistributed |
| 7-Zip 25.01, Info-ZIP, GNU tar, GNU ar, gzip, PKZIP 0.90-2.04g | their own terms | run only, to make or check test archives |
| FreeBSD `tar(5)`, `cpio(5)`, `ar(5)` | BSD | read as format descriptions |
| RAR 1.55 for DOS | shareware for evaluation (as recorded when the room was set up; the licence screen was not kept) | run by the `fultaarc-cleanroom-rar15` and `fultaarc-cleanroom-rar15-enc3` clean rooms as a black box (archives written from the rooms' inputs, and extracted); its `RAR.DOC` read for commands and switches only; never disassembled or inspected; not redistributed. Its output from the rooms' inputs is private test data (`tests/manifests/rar/15.txt`) |
| RAR 1.40.2 beta for DOS | no licence text in the bundle at hand | run the same way, for the older RAR 1.4 format; `RAR.DOC` read as a manual; not redistributed |
| RAR 2.50 / 2.02 / 2.00 for DOS | not recorded | run by the RAR 1.5 clean room only to test archives (an Ok/Failed verdict, nothing else); not redistributed |
| DOSBox 0.74-3, SDL | GPL-2 / LGPL-2+ | run by the RAR 1.5 clean room to execute the DOS programs; nothing of them is in FultaArc |

`src/lha/lhadec/` itself is FultaArc's own code under MIT: `src/lha/lhadec/LICENSE`, the clean room's copy, is the
MIT text of `LICENSE` with the same copyright line, without `LICENSE`'s paragraph on vendored components.

`src/rar/15/` and `src/rar/15/enc/` are likewise FultaArc's own code under MIT: their files carry the clean
rooms' SPDX headers and MIT text (`src/rar/15/unpack15.h`, `src/rar/15/enc/rar15_cipher.c`).

If FultaArc ever publishes its LHA test archives (the lhasa corpus, kept in the private fixtures), lhasa's ISC
copyright and permission notice must go with them.

## Unicode License v3

UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright © 1991-2026 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY DOWNLOADING, INSTALLING, COPYING OR OTHERWISE
USING DATA FILES, AND/OR SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE TERMS AND
CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES
OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a copy of data files and any associated
documentation (the "Data Files") or software and any associated documentation (the "Software") to deal in the Data
Files or Software without restriction, including without limitation the rights to use, copy, modify, merge,
publish, distribute, and/or sell copies of the Data Files or Software, and to permit persons to whom the Data Files
or Software are furnished to do so, provided that either (a) this copyright and permission notice appear with all
copies of the Data Files or Software, or (b) this copyright and permission notice appear in associated
Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF THIRD PARTY
RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL
INDIRECT OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
PERFORMANCE OF THE DATA FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall not be used in advertising or otherwise
to promote the sale, use or other dealings in these Data Files or Software without prior written authorization of
the copyright holder.
