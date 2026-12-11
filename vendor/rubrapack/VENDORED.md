# Rubrapack (part)

- Source: Rubrapack, https://github.com/rubidus-api/rubrapack — MIT (see `LICENSE` here).
- Taken at: commit `c6ec102` (v0.69.0), 2026-12-11 (R314: the newest release; `rp_appx.h`, `rp_wstr.h`, `LICENSE` and
  `src/menu/rubrapack_menu.c` unchanged since v0.68.0: 0.69.0 hardened its package reading). Before:
  commit `750d329` (v0.68.0), 2026-12-07 (unchanged since v0.67.0: 0.68.0 gave `rubrapack.exe` an icon). Before:
  commit `ce7415f` (v0.67.0), 2026-12-03 (unchanged since v0.66.1: 0.67.0 changed its installer's helper and details box). Before:
  commit `a5e440f` (v0.66.1), 2026-12-01 (the files are 0.66.0's, byte for byte). Before:
  commit `365237b` (v0.66.0), 2026-12-01 (`rp_appx.h`, `rp_wstr.h` and `LICENSE`
  unchanged; its `surrogate-host` is used by the MSI, RV-354). Before: commit `c701ff6` (v0.65.0), 2026-11-30 (`rp_appx.h` and `rp_wstr.h` unchanged,
  `LICENSE`'s copyright line names rubidus). Before: commit `ff62d0b` (v0.64.0), 2026-11-29 (`rp_appx.h`, `rp_wstr.h`, `LICENSE` and
  all of `src/` unchanged since v0.63.0: 0.64.0 changed its manual's PDFs and its home page). Before: commit `9df5020` (v0.63.0), 2026-11-28 (`rp_appx.h`, `rp_wstr.h`, `LICENSE` and
  `src/menu/rubrapack_menu.c` unchanged since v0.62.0, byte for byte the release commit's: 0.63.0 added a project page
  and retook its manual's pictures). Before: commit `2d94756` (v0.62.0), 2026-11-27 (`rp_appx.h`, `rp_wstr.h` and
  `LICENSE` unchanged since v0.61.0: 0.62.0 polished its installer's pages). Before that: commit
  `28a2008` (v0.61.0, its tag), 2026-11-26 (`rp_appx.h`, `rp_wstr.h` and `LICENSE` unchanged since v0.60.0: 0.61.0's
  Browse opens Windows' own folder picker and its manual has a new web edition). Before that: commit `e922794` (v0.60.0, its tag), 2026-11-20 (`rp_appx.h`, `rp_wstr.h`,
  `LICENSE` and `src/menu/rubrapack_menu.c` unchanged since v0.59.0: 0.60.0 made its Linux program smaller and took
  proven_c_lib v0.119.1). Before that: commit `2f97d43` (v0.59.0, its tag), 2026-11-14 (vendored again at the owner's request, passed on by the
  Rubrapack session: the installer is built with 0.59.0, whose ready page names the folder and "for everyone / for
  you only" and whose status line is no longer cut). `rp_appx.h` changed since `d85da48` (v0.51.0): its strings go
  through `rp_wstr.h` (proven_c_lib's u16 views, from `vendor/proven/`) instead of `wcslen`, it waits up to an
  hour for a package and then cancels it. `LICENSE` is unchanged. Upstream's `src/menu/rubrapack_menu.c` moved its
  wide-string calls to `rp_wstr.h` since `d85da48` (no change in what it does); Rubraview's adapted copy keeps its
  own and does not take that.
- Files, unmodified:
  - `rp_appx.h` — from `src/ca/rp_appx.h`: registering and removing a package with an external
    location through Windows' PackageManager, in C.
  - `rp_wstr.h` — from `src/ca/rp_wstr.h`: the wide strings `rp_appx.h` uses, on proven_c_lib's u16 views.
- Adapted, not here: `src/menu/rubraview_menu.c` is Rubrapack's `src/menu/rubrapack_menu.c` changed
  for Rubraview (its own registry key, the `On` value, a list file for a long selection); the file's
  head says so.
- Used by: `src/pal/win32/pal_shellmenu_win32.c` (D-86).
- To update: copy the files again from a newer commit and note the commit here. Do not edit them in place.
