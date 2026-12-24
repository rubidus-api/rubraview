# Vendored proven_c_lib

This directory is a copied vendor snapshot of proven_c_lib.

- Upstream source: `proven_c_lib`
- Snapshot commit: `e3037e1e` (tag `v0.149.0`), taken with
  `git archive v0.149.0 include src platform crypto io fmt float fs LICENSE THIRD_PARTY_NOTICES.md` into an emptied copy; every
  file matches the tag (D-336, D-371, D-381, D-393, D-446, D-447, D-448)
- Snapshot date: `2026-12-24`
- v0.149.0 (RV-390 phase 3), our request of 2026-12-24 (D-447): `proven_fs_copy_each` / `_move_each`,
  `PROVEN_FS_LINKS_COPY_OR_SKIP`, `PROVEN_FS_DIR_OPT_SKIP_BAD_NAMES`. Three public structures grew: compile all again.
  rvfb's default backend (`src/fb/fb_fs_proven.c`) is built on the public `proven_fs`.
- v0.143.0 to v0.148.0 in the parts taken (RV-397): additions Rubraview does not call (`spsc.h`, a stable sort, the local time zone,
  `proven_array_pop_sized`; in `crypto/` PKCS #12, streaming AEAD, SHA-3, ML-KEM; in `fs/` a folder watch) and one fix:
  `proven_fs_rename` of a folder on Windows. The author's address in `LICENSE` is written "rubidus [at] gmail.com".
  `proc/` (child processes, v0.143.0) is not taken.
- v0.120.0 to v0.142.0 in the parts taken (RV-396):
  - v0.137.0 (RFC-0076): `io/`, `fmt/` and `float/` split off the base, `fs/` a library of its own since v0.138; each has its
    `include` and `src`. The `#include` lines of ours and FultaArc's are unchanged.
  - v0.137.0 (RFC-0077): formatted text and growing strings end in no NUL. Rubraview's wrappers add it
    (`rubraview_fmt_args`, `rubraview_text_done`, `rvfb_fmt_args`); `scripts/check-proven-ways.py` refuses the direct calls.
  - v0.138.0 to v0.142.0 (RFC-0078): the public `proven_fs`. Called by rvfb since v0.149.0 (R448).
  - CRC-32 by carry-less multiplication where the CPU has it; a SHA-2 state is wiped when it is finished.
- v0.119.3 (`73fd567b`, `47b6ec70`): Zstandard and Brotli decoder speed optimizations in `codec/` (not taken here) and `version.h` bump.
- v0.119.2 (`5aac3ef8`, B-046): reject overlapping input/output buffers in fixed-buffer UTF converters and bound lossy writes (`include/proven/utf.h`, `src/proven/utf.c`, `version.h`).
- v0.119.1 (`bbabaf2a`, five files): the ChaCha generator's counter stepped once at its low word's wrap with the reseed every MiB
  on eight lanes, the `%e`/`%g` digits' room check one byte larger, the vector keystream's state wiped as
  `secure_zero` does. Rubraview seeds no generator; its formatting calls `{:g}` nowhere (its own %g is
  `rubraview_g_text`).
- v0.115.0 to v0.119.0 in the parts taken: `proven_chacha_rng_t` erases its key every 1 KiB (from byte 960 the same
  seed gives other bytes; `PROVEN_CHACHA_RNG_NO_ERASURE` the old stream) and reseeds in a forked child (POSIX);
  `proven_random_fast_bytes`, `proven_random_fork_generation` (0 on Windows); `proven_aes_rng_t` in proven_crypto; the
  decimal reader's exponent found in one step. Rubraview seeds no generator and calls none of them; FultaArc's AES
  and SHA-256 calls are unchanged. The rest (WebSocket, DEFLATE, Zstandard, Brotli) is in `net/` and `codec/`, not
  taken.
- v0.114.0 adds printf's %g to the formatter (RFC-0046): `{:g}` is now %g (six significant digits, `{:.Ng}` N), the
  shortest round-trip form moved to `{:r}`; `{:G}`, `{:E}`, `#` on f/e/g; the scanner reads a double under f/e/E/g/G.
  Rubraview calls no `{:g}` (its own %g is `rubraview_g_text`).
- v0.113.0 moved cryptography and certificates to proven_crypto (`crypto/`) and compression to proven_codec
  (`codec/`). `crypto/` is taken for SHA-256 (`proven/sha2.h` since v0.113.0: FultaArc's 7z and AES keys, the
  viewer's plug-in check, D-329) and built into the same static library as the base (`PROVEN_SRCS`,
  `PROVEN_INCLUDES` in the Makefile); `crypto/include` is on the viewer's include path.
- Not taken: `codec/` (DEFLATE, Zstandard, Brotli; FultaArc has its own decoders and Rubraview calls none), `net/`
  (event loop, TLS, QUIC, HTTP, WebSocket), `math/`, `locale/` and `regex/`; Rubraview calls none of them. The notices file is
  upstream's whole, so it names parts not taken (CORE-MATH in `math/`, Brotli's dictionary in `codec/`, nob.h).
- FultaArc (`vendor/fultaarc`, `v0.1.4`, `e1af87da`) is built on this copy too: one copy for both. Its own upstream vendored
  v0.119.3 at that tag (v0.121.0 since) and includes `proven/sha2.h` itself; it is compiled with
  `-Ivendor/proven/crypto/include`, its sources unchanged, and the gate's archive tests read and write with it.
- Previous snapshots: `49ca5cfa` (`v0.148.0`, 2026-12-24, D-447); `b49b1562` (`v0.142.0`, 2026-12-23, D-446); `47b6ec70` (`v0.119.3`, 2026-11-24, D-393); `bbabaf2a` (`v0.119.1`, 2026-11-20, D-381); `eb852acf` (`v0.119.0`, 2026-11-19, D-371); `5236974e` (`v0.114.0`, 2026-11-13, D-336); `bd93f44d` (`v0.113.0`, 2026-11-11, D-328); `f4002aca` (`v0.112.4`, 2026-11-10, D-320); `cbbaf08d` (`v0.110.0`, 2026-11-03, D-273); `1d9989c4` (`v0.108.0`, 2026-11-03, D-264); `2e5a35f` (`v0.76.0`, 2026-10-22, RV-160, D-194); `981911b` (`v0.6.0` + 3, 2026-10-08); `v0.6.0` (`e62cee2`, 2026-10-01); `v0.1.1` (2026-09-22)
- Upstream license: MIT (see LICENSE)

Do not modify the original sibling checkout from this project. If a proven defect is
found, report it upstream and resync after the source project is fixed.
