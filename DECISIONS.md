# DECISIONS

This is the single append-only accepted decision log.

Use this for non-secret accepted project decisions that should remain traceable.

Read this file only when the current task needs prior decisions, decision rationale, or supersession history.

Do not split decisions into current and old files. If a decision is superseded, append a new entry and mark the older entry as superseded or superseded-by.

Do not store credentials, private infrastructure details, personal data, private remote URLs, or private-only business context here. Put private decisions in the sibling private repository when one is used.

## 2026-09-07: Foundation on Pure C23 and Vendored proven_c_lib

- Status: Accepted
- Context: Rubraview requires high performance, predictable memory ownership, and minimal external library bloat. The workspace maintains `proven_c_lib` as the standard C23 base library.
- Decision: Base all dynamic memory, arena allocations, UTF-8 strings (`u8str`), and dynamic array collections on a vendored snapshot of `proven_c_lib` under `vendor/proven/`. Core modules will adhere to ISO C23 (`-std=c23`).
- Consequences: Complete avoidance of heap fragmentation; high predictability; no dependency on complex C++ runtimes or heavy external utility frameworks.
- Supersedes: None

## 2026-09-07: Direct2D and Windows Imaging Component (WIC) for Presentation and Image Codecs

- Status: Accepted
- Context: The application requires zero third-party image decoding dependencies and butter-smooth 60–144 FPS canvas manipulation on 4K/8K displays. Legacy GDI software rasterization (`StretchBlt`) causes high CPU load and frame drop.
- Decision: Use Direct2D (D2D1) / Direct3D 11 for hardware-accelerated viewport rendering, pan/zoom affine transforms, and real-time shader adjustment previews. Use the Windows Imaging Component (WIC) COM API for decoding and encoding JPEG, PNG, GIF, WebP, TIFF, BMP, and ICO.
- Consequences: Eliminates third-party image libraries (`libpng`, `libjpeg`, etc.); provides native GPU pan/zoom and real-time adjustment previews with zero external DLLs.
- Supersedes: None

## 2026-09-07: Dynamic FFmpeg C API PAL Bridge for Universal Video Playback

- Status: Accepted
- Context: Windows Media Foundation (WMF) lacks out-of-the-box support for widely used media formats (MKV, WebM, FLV, HEVC without MS Store extension). An image/media viewer must reliably open any dropped media file.
- Decision: Implement an isolated Platform Abstraction Layer (PAL) bridge around FFmpeg C APIs (`libavcodec`, `libavformat`, `libswscale`). The bridge uses dynamic library loading so Rubraview launches cleanly even if FFmpeg DLLs are absent, while unlocking universal playback, frame-accurate seeking, and frame capture when present.
- Consequences: Provides universal format compatibility and frame stepping; keeps video dependencies strictly isolated behind PAL interfaces.
- Supersedes: None

## 2026-09-07: Headless-First Dual Build Architecture

- Status: Accepted
- Context: Fast iteration requires automated unit testing on Linux developer workstations, while final delivery targets Windows x86_64 binaries.
- Decision: Decouple the Core Engine (pixel math, resampling, convolution, batch queue) from Win32 APIs. The test suite compiles and runs natively on Linux host (`make test`). Windows binaries cross-compile using MinGW-w64 on a Linux build host (`make win64`).
- Consequences: Enables continuous integration and AddressSanitizer testing directly on Linux; prevents regression in image processing algorithms.
- Supersedes: None

## 2026-09-08: Roadmap Decisions D-1..D-7 (RFC-0001 §11.4)

- Status: Accepted
- Context: RFC-0001 §11 was rewritten into milestones M0–M9 with a traceability table; seven choices could not be made by the plan itself.
- Decision:
  - D-1 Windows x86_64 only until 1.0; §8 multi-platform PAL stays as intent; PAL headers carry no Win32 types.
  - D-2 `deflate` for CBZ via vendored `miniz` (MIT).
  - D-3 CB7 via the vendored 7-Zip LZMA SDK (public domain); CBR is post-1.0.
  - D-4 No Windows Media Foundation fallback; FFmpeg is the only decode path.
  - D-5 Lossless JPEG rotation via vendored `libjpeg-turbo` coefficient transforms (BSD-3-Clause + IJG + zlib); WIC remains the only pixel codec.
  - D-6 Music player is post-1.0; 1.0 plays audio files with album art from the playlist (RV-084).
  - D-7 `-Werror` is added to the build now (RV-009).
  - Rule: a vendored C library is admitted when its licence is redistributable alongside MIT, it is wrapped in one `rubraview_` module, and it has a `docs/resources/` ledger entry (RFC-0001 §8.1).
- Consequences: three third-party sources will enter `vendor/` with licence texts shipped; one decode path for media; the 1.0 scope is a Windows image/comic viewer with video playback.
- Supersedes: None (refines 2026-09-07 "Direct2D and WIC" — WIC stays the only *pixel* codec; DCT-domain transforms are not pixel decoding).

## 2026-09-11: D-8 Media Foundation First, FFmpeg as a Replaceable Second Backend

- Status: Accepted
- Context: D-4 made FFmpeg the only decode path, and M5 stalled on it: FFmpeg's headers are LGPL and were not on the build machine. The owner reviewed the Windows built-in decoders instead. `rubraview-mfprobe` on Windows 11 (build 26200) found Media Foundation decoders for H.264, VP8, VP9, AV1, MPEG-1/2/4, H.263, DV, WMV3, VC-1 and Motion JPEG, and for AAC, MP3, WMA, FLAC, ALAC, Vorbis, Opus and AC-3. HEVC and Theora were absent; HEVC needs a paid ($0.99) Microsoft Store extension.
- Decision: Windows Media Foundation is the default decode path. FFmpeg is a second backend behind the same PAL interface, loaded dynamically at run time and replaceable; its headers may be vendored in the tree (owner, 2026-09-11). How a file reaches FFmpeg — a setting, an automatic fallback, or both — is settled in the M5 plan (`docs/plans/active/2026-09-11-m5-decoder.md`).
- Consequences: common formats play with no DLL beside the executable; formats Media Foundation lacks need FFmpeg DLLs or a codec extension. RV-016/054/055/056/062 are reworded around a backend-neutral PAL. Statements that FFmpeg is the only path (SPEC §5, the video requirement, RFC-0001 §5.2) are updated when the plan is confirmed.
- Supersedes: D-4 (2026-09-08). Refines 2026-09-07 "Dynamic FFmpeg C API PAL Bridge for Universal Video Playback", which remains true of the FFmpeg backend.

## 2026-09-11: D-9 How Media Reaches Each Backend (M5 plan answers)

- Status: Accepted
- Context: D-8 left the swap between Media Foundation and FFmpeg to the M5 plan; the plan put four questions to the owner.
- Decision:
  - A setting names the preferred backend, and a file the preferred backend cannot open is retried on the other one automatically.
  - A file neither backend can open is reported on screen and the viewer moves on to the next file.
  - For HEVC without the Store extension the message names both remedies: the $0.99 Microsoft Store extension, or FFmpeg DLLs beside the executable.
  - Test media are public sample files whose licence has been checked; they stay out of git and are recorded in the resource ledger.
- Consequences: the backend-selection policy lives in `src/core` and is host-tested; the OSD message table gains the "cannot open" and HEVC entries.
- Supersedes: None (completes D-8).

## 2026-09-13: D-10 What "track switching" covers in M5

- Status: Accepted
- Context: §3.16.2 and R135 ask for audio and subtitle track switching "without halting playback", and §3.16.1 also lists subtitle streams carried inside the container. Media Foundation does not decode text subtitle streams at all — it has no reader for SubRip or SubStation inside MKV or MP4 — and FFmpeg's subtitle side is a separate set of functions (`avcodec_decode_subtitle2` and its own packet path) from the audio and video ones already loaded. Listing a track nobody can display is worse than not listing it.
- Decision: M5 ships (a) the container's own track list from both backends, (b) switching between the file's sound tracks, (c) switching between the subtitle *files* beside the video, with "off" in the cycle. Subtitle streams carried inside the container are not listed and not shown; they become a later FFmpeg-only piece of work.
- Consequences: `rubraview_pal_media_tracks` and `rubraview_pal_media_select_audio_track` join the media PAL; the track list a reader sees mixes the container's sound tracks with the folder's subtitle files, which is what `rubraview_track_set_t` was already shaped for. A file whose only subtitles are embedded shows none, and says so.
- Supersedes: None (completes the track half of D-8's plan).

## 2026-09-13: D-11 Hardware decode is its own piece of work, and it will be zero-copy

- Status: Accepted (owner, 2026-09-13: "C→B")
- Context: M5's last slice was RV-062, hardware decode. Three shapes were put to the owner (`docs/plans/active/2026-09-13-m5-slice5-gpu.md`): (a) decode on the GPU but read the frame back to system memory — one file changes, no PAL boundary moves, and the read-back eats much of the gain; (b) zero copy — the renderer's D3D11 device is lent to the media backend and a decoded frame is drawn as it lies, which is the real feature and the largest single change M5 would make; (c) leave it out of M5 and do it when there is a machine to measure it on. The Win11 VM has no GPU: a build that accelerates and a build that quietly falls back to software are indistinguishable there, and "is it faster, does it still look right" cannot be answered at all.
- Decision: (c) now, (b) later. M5 closes without RV-062; when RV-062 is built it is the zero-copy path, not the read-back compromise.
- Consequences: M5 is complete as of 2026-09-13 except T058, which needs an audio device. RFC-0001 §11's M5 entry and the §11.3 row for §5.7 are amended to match. RV-062 needs a Windows machine with a GPU that can be reached the way the VM is reached, or the owner running T065 by hand; the plan file stays in `docs/plans/active/` as its specification.
- Supersedes: None.

## 2026-09-13: D-12 Text subtitle streams inside a file are shown after all (amends D-10)

- Status: Accepted
- Context: D-10 left container subtitle streams out of M5 because Media Foundation cannot decode them and avcodec's subtitle API looked like another symbol set to load. Measuring the packets showed the second half of that is not true for text formats: a Matroska `S_TEXT/UTF8` packet *is* the line, verbatim UTF-8, with the timing in the packet — `ffmpeg -map 0:s:0 -c copy -f data -` on the test file printed the words themselves. ASS wraps the line behind eight comma-separated fields and MP4 text behind a two-byte length; neither needs a decoder either.
- Decision: the FFmpeg backend lists a file's *text* subtitle streams as tracks and reads one on demand by walking the container a second time and writing the packets out as SubRip, which the core parser already reads. No subtitle decoder and no new FFmpeg symbols. Picture-based subtitle formats (DVD, Blu-ray PGS, DVB) stay unlisted — drawing them needs an image path that does not exist. Media Foundation still lists none.
- Consequences: RV-059 is complete. A file with subtitles inside it now shows them without a file beside it, and `C` cycles streams, then files, then off. The read happens on the caller's thread with its own format context, so the decode thread is untouched; a long film pauses for a moment and the OSD says why. RFC-0001 §11's M5 entry and §11.3's 3.16.1 row are amended.
- Supersedes: the "not listed, not shown" half of D-10. D-10's rule itself — do not offer a track nobody can display — is what keeps the picture-based formats out.

## 2026-09-13: D-13 The settings window: its own window, drawn from a document, saved in the INI ∩ TOML subset

- Status: Accepted (owner request 2026-09-13; answers "1a, 2a, 3a, 4a" to the plan's questions)
- Context: The settings "window" was a panel painted over the viewer's canvas, each tab built by C code walking a macro table in `settings.c`, and the files the viewer wrote used bare INI values (`decoder = ffmpeg`) and, for the reading history, file paths as keys — neither of which TOML accepts. The owner asked for a separate window; for the page to be described in an internal, script-like format so one interpreter renders it and reacts to changes; for previews and live data to show at once, in a look that may be plain (lists, tables, fixed-width text); and for settings to be saved in the smallest common subset of INI and TOML.
- Decision:
  - **Format.** Every configuration file the viewer writes (`settings.ini`, `layout.ini`, `history.ini`; `keymap.ini`'s built-in text) is in the lines a TOML 1.0 parser and a plain line-based INI reader both accept with the same meaning: UTF-8 without a BOM; whole-line `#` comments; `[section]` and `key = value` with names of `[a-z0-9_-]`, a key once per section and never above the first section; values `true`/`false`, `-?[0-9]+`, `-?[0-9]+.[0-9]+`, or a double-quoted string with exactly the escapes `\\` and `\"`. Reading stays tolerant of older files (a BOM, `;` comments, bare text, repeated keys, keys above the first section) so none stops loading. `scripts/check-conf-format.py` proves it with `tomllib` and `configparser` on files made by the real writers.
  - **One list.** The settings window's document (`src/core/default_settings_doc.c`) declares every setting — type, range, default, `wired` — where it places it; the C table is gone and `check-settings.py` reads the document (2a). The document stays internal (4a).
  - **The window.** A window owned by the viewer's, laid out on a grid of fixed-width cells by `ui_settings` from the document; changes apply to the viewer at once, the file is written when the window closes, and Revert returns to what the file held when it opened (1a).
  - **Keymap.** The built-in keymap quotes every value and puts its top-level actions under `[ui]`, which the parser reads as the old global context (3a).
- Consequences: §3.22.1's OK / Cancel / Apply bar becomes Revert / Defaults / Close. The General tab's keys moved under `[general]`; the reading history is one `[entry-N]` section per book. A new kind of line, `action`, keeps the shell-registration buttons. RFC-0001 §3.22.1, SPEC §29 and R148 are amended to match.
- Supersedes: the overlay settings panel described in main.c's earlier comment and T048's "drawn inside the viewer's own window".

## 2026-09-14: D-14 Keys are changed in the settings window, beside settings.ini, and a key another action holds is refused

- Status: Accepted (owner 2026-09-14: "①-1(a)" — change keys in the window; refuse a key that is taken and say who has it)
- Context: After D-13 the Keys page only listed the bindings. `keymap.ini` was read from the working folder alone and replaced the built-in bindings wholesale; nothing wrote it. `rubraview_keymap_conflicts` compared bindings within one context, and its test called a one-line keymap "the shipped default" — the real default had a clash nobody saw.
- Decision:
  - **In place.** Each Keys row takes the focus; `Enter` (or a click on the row in focus) waits for a key and adds it to that action, `Esc` leaves it; `Delete` takes the action's last key off. Revert and Defaults cover the keys as they cover the settings.
  - **Refuse, and name the holder.** A key another action already has where the two can meet is not added; the message names that action. Nothing is taken from anyone.
  - **Where two contexts meet** follows the dispatcher (`dispatch_key`): the same context always; `navigation`, the global section and `view` among themselves, because they are asked in turn and a key in two of them only ever reaches the first. `slideshow`, `animation` and `subpage` are asked first only while they are active, so a key they share with the rest keeps both meanings (`Space`). `rubraview_keymap_conflicts` uses the same rule, and the Keys page marks a clashing row `! also <action>`.
  - **Where the file lives.** `keymap.ini` is written when the window closes, only if a key changed, next to `settings.ini` — beside the program in portable mode, in AppData otherwise — in the INI ∩ TOML subset (D-13), and read from there; a `keymap.ini` in the working folder still counts when AppData has none.
- Consequences: the Windows key names gained F6–F9, `Semicolon`, `Slash`, `Backquote`, `Quote` and `Numpad0`–`Numpad9` — F7 pressed to rebind used to arrive as nothing. The shipped keymap had one clash, from RFC-0001 itself: `F2` for the toolbox (§3.7.2) and for rename (§3.18.2), and only the toolbox was reached. The owner gave it to rename, as in Explorer (2026-09-15: "f2면 이름바꾸기지요"); the toolbox keeps `T`, and the shipped keymap has no clash. A `keymap.ini` saved before that still holds `T, F2` and shows the clash on the Keys page until its F2 is taken off. §3.22.2's Export / Import is not built.

## 2026-09-15: D-15 The two boxes change with what is on screen, are drawn from a document, and never go below 30 %

- Status: Accepted (owner 2026-09-15, answers to RFC-0002 §8: "Q1-a Q2-a Q3-30% Q4-a Q5-재생버튼과 함께 Q6-미루지 말 것")
- Decision:
  - **Q1 ⓐ** The toolbox profiles and the menu tree are an internal document read by one interpreter, as D-13; a gate checks that every tile and menu item names a handled action.
  - **Q2 ⓐ** Each box has its own opacity: `[ui] menubox_opacity`, `[ui] toolbox_opacity`.
  - **Q3** Alt + wheel over a box steps it 5 % at a time between **30 %** and 100 %.
  - **Q4 ⓐ** Volume and mute are the Windows audio session's (`ISimpleAudioVolume`), persisted as `[audio] volume` and `[audio] mute`.
  - **Q5** The timeline strip ships with the playback tiles, not after them.
  - **Q6** Nothing is deferred: the detached toolbox window, pinning, A-B repeat and playback speed are part of this work.
- Consequences: RFC-0002 is accepted with these answers; its slices S1–S6 and the four Q6 items are delivered in order, each verified before the next.
  - A detached toolbox dropped over the viewer does **not** dock back (RFC-0001 §3.6.1 said it would): over a fullscreen viewer every drop would dock. It docks by its Dock half, `Ctrl+T`, `T`, or the titlebar's box button — the implementer's call, reported as such.

## 2026-09-15: D-16 Keys come from the keymap alone; arrows play, Ctrl+arrows size the window, Alt+arrows move it

- Status: Accepted (owner 2026-09-15, answers to RFC-0003 §7)
- Decision:
  - **Q1** While a video or music page is on screen, **Left / Right seek 5 s** and **Up / Down change the volume by 5 %**.
  - **Q2** **Space** plays and pauses; stop has no key of its own (it is a tile).
  - **Q3** **Ctrl + arrows resize the window** (Left/Right its width, Up/Down its height) and **Alt + arrows move it**, everywhere. The unhandled `pan_*` bindings are replaced by these.
  - **Q4** The `[animation]` context is renamed `[media]`; `[animation]` in a saved `keymap.ini` is still read.
  - **Q5** The key table in RFC-0001 §3.7.2 and the manual is generated from the keymap; rows never built move to a "not built" list.
  - **Q6** Ctrl + Left / Right no longer seek; seeking 30 s is left for later.
- Consequences: `up_to_folder` loses `Ctrl+Up` to window sizing and moves to **`Ctrl+Backspace`** — Backspace already means "back" (a page), and Ctrl widens it to the folder. That key is the implementer's pick, not the owner's, and is reported as such.


## 2026-09-15: D-17 Always on top, one tap away

- Status: Accepted (owner 2026-09-15: "특성상 항상 맨위에 옵션이 필요합니다. 메뉴에 추가 바랍니다. 쉽게 토글할 수 있는 위치여야 해요. 호버링으로 뜨는 타이틀바에 핀 모양 아이콘이나 Pin 텍스트 버튼으로 추가하는 것도 좋습니다.")
- Decision:
  - `[general] always_on_top` (default false) keeps the viewer above other programs' windows; it is on the General page of the settings window and saved.
  - It toggles from a **Pin** button on the hover titlebar (lit while on), from the menu box's **first entry**, "On top: on/off", at the top level, and with the action `toggle_always_on_top`.
- Consequences: the key `Ctrl+Shift+T`, the button's text form ("Pin", not an icon) and the menu placement are the implementer's picks. The boxes document grammar gains a top-level `item`.

## 2026-09-21: D-18 Menu grid of 16, Delete asks first, Order shows its way, the picker lists what opens

- Status: Accepted (owner 2026-09-21, answers to four questions asked in the conversation: grid "한도를 16칸으로 늘림", Delete "누를 때 확인 받기", Order "Order: L>R / R>L", picker "열 수 있는 것만")
- Decision:
  - A menu level holds up to **16 tiles** (4 x 4) instead of 12; the D-15 tree is not split. File and Playback had 11 items + Back.
  - The menu's **Delete asks first**: the first tap arms it (the tile reads `Delete?`, the OSD says to tap again), a second tap on it within 5 s acts; any other tap, or waiting, disarms it. The `Delete` key is unchanged.
  - The reading-order tile reads **`Order: L>R` / `Order: R>L`**, in the menu and in the toolbox.
  - The picker (Open folder) lists **folders and the files the viewer opens** (pictures, video, music, archives); the bottom bar says how many other files were left out. A folder with nothing openable is not entered; the OSD says so.
- Consequences: menu tiles say more about their action (D-15 polish, same day): submenu `>`, switch state, current choice edged, dimmed when useless. `ui_actions.c` holds the rules and the confirm; tested under T028; the picker filter under T030.

## 2026-09-22: D-19 Hardware decode ships behind a setting, off, until a real card has been measured

- Status: Accepted (owner 2026-09-22, "1·2단계 먼저 진행" on the three-step plan: safeguards, zero copy, then T065 on a machine with a GPU)
- Decision: `[video] hardware_decode` = `off` (default) | `on` (hand the renderer's device to Media Foundation where the card offers decoders) | `always` (diagnostic). Frames decoded on the card are copied into the film's texture on the card (zero copy, D-11 (b)); a reader that fails with the device is reopened without it. FFmpeg stays software (its D3D11VA output needs a colour conversion of its own).
- Consequences: the default is revisited after T065 on a real GPU. The texture path already runs on the VM (plan file, 2026-09-22), so a regression there is caught before any real card is at hand.

## 2026-10-10: D-86 Explorer's right-click menu, registered by the viewer itself, extension by extension; printing

- Status: Accepted (owner 2026-10-10: "탐색기 우클릭 메뉴 동작 넣어주세요. 우선 압축파일들에 대해 내부 파일 보기, 다른 미디어 파일들에 대해 단일 열기와 현재 재생목록에 넣기, 배치 변환 처리하기, 인쇄 등 넣어줘. 여러개 동시에 선택해도 처리 가능하게요."; then "설치패키지와 우클릭 컨텍스트 메뉴 구현은 별개네요. 그냥 해당 프로젝트 참고해서 우클릭 메뉴랑 확장자 선택하여 등록 추진 바랍니다." — no installer; Rubrapack is the model, not a build tool here).
- Context: measured first on the VM — an unsigned identity package registers for a plain folder from an elevated process with no MSI, and is refused without an administrator (0x80073D2B). So the classic menu needs no rights and Windows 11's own menu needs them once.
- Decision:
  - **The menu** is one "Rubraview" item with six under it (`rubraview_shell_menu_items`): Open (pictures, video, music, comics, archives), Open these only and Add to the list (pictures, video, music), Browse the archive (comics, archives; one file), Convert... and Print... (pictures). English and Korean texts.
  - **Classic menu**: `Software\Classes\SystemFileAssociations\.ext\shell\Rubraview` (`SubCommands` empty, the items under its `shell`, `MultiSelectModel` Player / Single), HKCU for this user, HKLM for every user. It shows whoever the type's default program is.
  - **Windows 11 menu**: `rubraview_menu.dll` (IExplorerCommand in a surrogate; Rubrapack's `rubrapack_menu.c` adapted — MIT) and `rubraview_menu.msix` (a manifest naming each extension, three logos; made by `scripts/make-menu-package.py` for the version, a plain stored ZIP with a block map) ship in the zip beside `rubraview.exe`. "For every user" stages and provisions the package with the program's folder as its external location (Rubrapack's `rp_appx.h`, vendored unmodified) and writes what the class shows under `HKLM\Software\Rubraview\Menu\{CLSID}`; the DLL hides an item when a selected file's extension is not in its `On` list. Never for one user alone: Windows refuses it without an administrator. Names in `include/rubraview/menu_identity.h`.
  - **Choosing**: Settings gets a page Explorer — two switches (file types, menu), a switch for each of 29 extensions (the five plain archives get the menu only and are never a file type of ours), Register / Remove for this user and for every user. Registering makes the registry match the switches (ours is taken off what is off); Remove takes everything of ours. D-80's four kind switches are gone (a `shell.pictures` line in an old settings.ini is ignored). Command line: `--types=` takes extensions, kind words and `all`; `--no-types` / `--no-menu` leave a part as it is, `--remove-types` / `--remove-menu` take it back.
  - **One selection, one act**: the classic menu starts the program once for every selected file, the Windows 11 menu once with all of them (`--whole`; a selection too long for a command line goes as `--paths-from` a temporary file). A launch hands a packed request (verb, paths) to the open window, waiting up to 8 s for a window still being made; the window gathers requests of one verb until 0.5 s pass with none (`rubraview_shellreq_*`), then acts once. A plain launch is not waited on. The command line now takes any number of paths (it took 32 arguments and opened `argv[1]` whatever it was).
  - **Add to the list** makes one set of the pages being read and the new files, stays on its page, and puts a film back where it was. The set keeps the list's order setting. **Convert...** opens the batch panel on the chosen files (a list file handed to `--batch --paths-from`; output beside the first file). **Print** (`Ctrl+P`, File menu, the menu's item): `PrintDlgEx`, each picture on a sheet of its own, fitted with its proportions and turned a quarter when that fills more (`rubraview_print_fit`), see-through laid on white; a file that cannot be read takes no sheet.
- Consequences: the folder now holds a DLL of ours beside the program — the program does not load it (Explorer's surrogate does), and the single-file download still works alone, with the classic menu only. Moving the folder breaks the package's location: register again. Windows 11 fills a package's items a few seconds after the menu opens. With the classic menu the files arrive in the order their launches do, not Explorer's. `--register-shell` now ends with 3 or 4 when all was written but the Windows 11 menu (its files missing, or the package refused). Not done: a page inside an archive is not printed; no margins or layout options; printing holds the window while it runs; archives cannot be added to a list. VM 2026-10-10 (T135, T136): both menus with one file and several, each kind of item, an extension left out hidden, removal leaving no package, key or verb; a PDF of four pictures with the wide one turned and the see-through one on white. Not measured: the administrator question from the settings window (the elevated run itself was made from an elevated shell), another user's sign-in after provisioning, a selection long enough for the list file through the DLL, a film's place after Add to the list, a real printer.

## 2026-10-10: D-85 FultaArc at `4fb7c06`: ALZ and EGG open again

- Status: Accepted (owner 2026-10-10, on "re-vendor FultaArc to turn ALZ and EGG back on, and start RV-090?": "둘다 지금 진행해 주시고").
- Decision: `vendor/fultaarc` is replaced by FultaArc's commit `4fb7c06` (its D-017: ALZ and EGG with EGG's own method, from its clean room; the edit routes of RV-090), unmodified, with `src/alz`, `src/egg`, `src/azo` and `vendor/bzip2_alz` now taken and built as its own Makefile builds them. `.alz` and `.egg` join the archive filter (the picker, the folder's list, the neighbours of a book); the page source says which it opened (`RUBRAVIEW_PAGE_SOURCE_ARCHIVE_ALZ` / `_EGG`, the information window's Kind). They are not added to the file types the viewer registers (D-74 took `.zip` and `.alz` out; unchanged).
- Consequences: FultaArc's `4fb7c06` was a local commit there when taken, so Rubraview's public tree shows that ALZ / EGG code before FultaArc's own does. Host: `test_archives` reads an ALZ, an EGG in deflate, one in EGG's own method and a solid EGG back by size and CRC-32 (FultaArc's fixtures); the decoders' tests are FultaArc's. VM 2026-10-10: an `.alz` and an `.egg` of three pictures made there with ALZip open as books and turn pages.

## 2026-10-09: D-84 APNG plays; an animation is as long as its file

- Status: Accepted (owner 2026-10-09: "apng 구현 바람. 프레임 전체 384MB 및 8192 프레임 제한 이상 길이의 파일도 지원 바람.").
- Decision:
  - APNG: Windows' PNG codec reads such a file as its one still picture, so the file is walked chunk by chunk in the core (`apng.c`, host-tested) and each frame is written out again as a PNG of its own — the file's IHDR with the frame's size, the chunks before the picture's data (palette, transparency, gamma, profile), the frame's `fdAT` as `IDAT`, checks recomputed — which the same codec then reads. No PNG decoder was added. Place, delay, dispose and blend map onto D-82's canvas (dispose "previous" on the first frame is "background"; a delay of 10 ms or less is 100 ms as for the others). The file's own picture is a frame only when a `fcTL` precedes its `IDAT`. `.apng` joins the picture extensions (the open filter, the pictures kind of D-80, saving as PNG).
  - Frames: the reader owns the list, as long as the file (`rubraview_pal_anim_open` hands it out); the fixed 8192 list is left to TIFF pages and ICO sizes.
  - Past 384 MB: the picture as it stands after every so-manieth frame is kept (`rubraview_frame_keep_stride`, `rubraview_frame_canvas_seed`), and any frame is drawn from the nearest kept one before it — never from the file's start. What is kept is the picture with its see-through (it was the flattened one, which nothing could be drawn onto); it is flattened onto the window's colour when shown. A frame that is to be taken back off (restore) is not a place to go on from and is not kept.
- Consequences: an APNG's own loop count is not followed (`viewer.animation_end` decides, as for the others). A file over 1 GiB is not opened as an animation (the image reader's limit for any picture). The WebP codec hands frames over whole and reaches a far frame by decoding those before it, so a first jump far into a long WebP still waits on the codec; GIF and APNG frames are reached directly. The stride and the choice to keep unflattened pictures are the implementer's picks. VM 2026-10-09: an APNG with mixed dispose and blend plays, alone and from a CBZ, its last frame equal to ffmpeg's (laid together locally, the three samples' frames equal ffmpeg's except where a nearly transparent frame pixel lies over a nearly transparent one — ffmpeg gives black there, the viewer the spec's "over"); a 9000-frame APNG and GIF reach frames 8996 and 8998 (3:00.000); a 1920x1080 APNG of 400 frames (3.3 GB of pictures) plays, seeks and steps backward at once with 510 MB in use, frames 2, 186 and 398 as drawn; an ordinary PNG opens as before.

## 2026-10-09: D-83 The seek buttons: a tap is 5 s, held they offer 5 s to 5 min; Ctrl+Enter shows the file in Explorer

- Status: Accepted (owner 2026-10-09: "툴바에서 영상 재생중일 때 앞으로 뒤로가 30초가 기본인건 너무 많아요. 5초로 줄여주시고 누르고 있으면 드래그로 5초 10초 30초 1분 5분 버튼들 띄워주세요", then "-30s +30s 버튼은 없애고 ... 기본 뒤로 앞으로 버튼에 프레스 홀드 기능을 추가"; and "Ctrl+Enter 를 하면 현재 보고 있는 파일(압축파일 내라면 압축파일 전체)을 선택한 상태의 탐색기 창을 열게 해 주세요").
- Decision:
  - The toolbox's −30 s and +30 s buttons are gone (video and music). Back and forward seek 5 s on a tap, decided when the button is let go. Held 0.4 s, a row of five buttons opens over the button — 5 s, 10 s, 30 s, 1 min, 5 min, mirrored for back — the pointer is dragged onto one and let go; let go elsewhere, nothing happens. The same in the detached toolbox, inside its own window. `rubraview_seekfan_*` in `ui_box.c`. `Shift`+arrows and the edge buttons' second step keep their 30 s.
  - `reveal_in_explorer`, `Ctrl+Enter`, File menu "Show in Explorer": `SHOpenFolderAndSelectItems` on the file on screen, or on the archive for a page inside one.
- Consequences: the row's place (over the button, under it when there is no room), the 0.4 s and the mirroring are the implementer's picks. VM: tap, hold-and-choose, hold-and-let-go-elsewhere in the docked toolbox; Explorer with the archive picked out. Not run: the detached toolbox's row, a finger.

## 2026-10-09: D-82 An animated GIF or WebP is played as a film is, and laid together frame by frame

- Status: Accepted (owner 2026-10-09: "애니메이티드 webp는 동영상처럼 처리하게 해 주세요. 재생 가능하고 구간반복 가능하고 등등."; "애니메이티드 gif 도 색이 조금 이상하게 보여요").
- Context: measured on the VM — an animated WebP did not play at all (only the GIF's delay was read, so its frames had none and it was taken for a multi-page file); a GIF's frames were shown as the container holds them, each often a rectangle of the picture with see-through pixels, so sizes and colours jumped; each frame reopened and re-read the file; a file opened straight onto an animation did not start until a page was turned.
- Decision:
  - `rubraview_pal_anim_open/read/close`: the decoder stays open. WebP's time comes from `/ANMF/FrameDuration` (the Windows codec hands each frame over whole); a GIF's place, disposal and the whole picture's size from its metadata. A delay of 10 ms or less is shown as 100 ms, as browsers do.
  - `rubraview_frame_canvas_*` (core, host-tested) lays frames over one another — keep, clear, restore — starting from the nearest frame that needs none before it. Every finished frame is kept while all fit in 384 MB; a longer animation is drawn again when it goes back.
  - It is played as a film: a place in seconds, the toolbox's seek bar (click), ±5 s (arrows, buttons, D-83), frame steps, Stop, A-B (`[`, `]`, `\`, the typed box), speed on the film's ladder 0.25x–4x (kept for the session), the time in the title when paused, stepped or sought. `media_repeat_cycle` (`Ctrl+R`, the At the end button) cycles the animation's own end — `viewer.animation_end`: `loop` (default), `once`, `next` — apart from a film's, so a folder of GIFs does not start turning its own pages.
  - A tick's left-over time goes to the next frame (it was dropped, so every animation ran slow by up to a tick a frame), and the loop draws when a frame is up rather than on every pass.
  - Applies to every animated GIF and WebP alike (one path). APNG is not animated by Windows' PNG codec and stays a still.
- Consequences: found on the way and fixed — D-81's two tile sets reset each other on every frame in a two-page layout (`tiles_reset` for both where one was meant). Not done: sound (none exists), an animation past 8192 frames (the rest is cut), going back in an animation too long to keep costs a decode from its start, colour profiles in animations. VM: T131.

## 2026-10-09: D-81 Enlarging is our own: Lanczos-3, echoes removed, sharpened inside the neighbours' range

- Status: Accepted (owner 2026-10-09: "저해상도 이미지를 고해상도로 리사이징 할 때 되도록 잘 보이게 리사이징 모듈을 잘 선택하고 다듬어 주세요. 뭔가 고화질 공개된 리사이징 라이브러리 있는지 살펴보시고 벤더링 ... 라이선스는 mit", then "자체구현으로도 충분하면 자체구현도 좋습니다")
- Decision:
  - Looked at: AMD FidelityFX FSR 1 (EASU + RCAS, MIT) and classic kernels. Measured on four pictures (a drawn comic page with text, lines and screentone; three photographs), each reduced 1.5x to 4x with Lanczos and enlarged back, against the original: FSR's EASU was below plain Lanczos-3 in PSNR and SSIM on every picture and factor (it is made for 1.3-2x of rendered frames); Lanczos-3 with its results kept inside the four surrounding pixels and RCAS was better than Lanczos-3; the same with an unsharp mask kept inside the 3x3 neighbours' range instead of RCAS was as good or better, at every factor. That last one is taken, written here (`rubraview_enlarge_region`, `resample.c`): no third-party code, nothing vendored. Neural enlargers (Real-ESRGAN, waifu2x, Anime4K) were not taken: models and a GPU runtime many times the size of the viewer, and they draw detail that is not in the picture.
  - On screen it comes through the tile thread (D-40), which now also makes enlarged tiles: levels -1, -2, -3 are 2x, 4x and 8x, the least that is at least as sharp as the screen; a tile's picture pixels are read with five around them and the middle kept, which gives the same bytes as enlarging the whole. Direct2D's cubic draws first and the tiles come over it. There are two tile sets, one for each page of a pair.
  - Settings › Viewer › Enlarging a small picture: `sharp` (default) or `smooth`. Not for pixel art (`N`), a nearest or bilinear scaling filter, a film or an animation, the webtoon strip, or past 8x.
- Consequences: host test T129 (against a true drawing at 2x, 4x and 8x the error is below cubic's and Lanczos-3's — 187 against 356 and 381 at 2x — nothing outside the drawing's tones, tiles equal to the whole byte for byte). On the VM a 640x376 page at 2x: 23.15 dB against the original with `sharp`, 22.43 dB with `smooth`. What it cannot do: bring back detail a small picture never had.

## 2026-10-09: D-80 File types: by kind, for this user or for every user, and given back on removal

- Status: Accepted (owner 2026-10-09: "확장자 연결 기능 설정 창에 넣어주세요. 현재 사용자만/관리자 전체 등 다양하게요")
- Decision:
  - Settings › General › File types opened with Rubraview: four kinds (`shell.pictures`, `shell.comics`, `shell.video`, `shell.music`, all on), and five rows — register for this user (HKCU), register for every user (HKLM), the two removals, and Windows' Default apps (`ms-settings:defaultapps`).
  - For every user the viewer runs itself again as an administrator (`runas`; Windows asks) with `--register-shell` / `--unregister-shell`, `--all-users` and `--types=`; it never writes HKLM from the reader's own process. Without an administrator's rights `--all-users` fails and says so.
  - Registering also adds the ProgID to the extension's `OpenWithProgids`, and keeps the default it replaces in a value beside it (`Rubraview.Was`). Removing puts that default back, removes only our values, and deletes the extension's key only when nothing is left in it. Before, removal deleted the whole key when it pointed at us — under HKLM that would have taken another program's entries with it (seen as a risk on the VM, where an elevated shell ran the all-users path).
  - Windows keeps a default chosen by hand (UserChoice) whatever is registered; the page says so and opens Default apps.
- Consequences: the kinds and their parsing are in `filemanage.c` and host-tested; registering, removing and restoring were measured on the VM for this user and, from an elevated shell, for every user (T128). Not measured: the administrator question itself (the `runas` path from the settings window).

## 2026-10-09: D-79 Five layouts, one setting: single, dual, book, webtoon, comic

- Status: Accepted (owner 2026-10-09: "2장보기 아이콘에서 누를 때마다 ... 순환", "아이콘만 1장-2장-북-웹툰 ... 웹툰 스타일은 그냥 세로로 길게 자연스럽게 이어지는 것 ... 폭을 똑같이", "설정의 한장 두장 책 웹툰 설정과 화면 보는 방식이 어긋나 있어요 ... 코믹 추가해서 가로로 긴 파일은 좌우로 반반 나눠서 보여주는 기존 방식 ... 보기 방식은 5종")
- Decision:
  - `viewer.layout` (single | dual | book | webtoon | comic) is the only place the layout lives. `toggle_layout` (`B`, the Layout tile), the menu's five items (`layout_single` ... `layout_comic`) and the settings window write it; applying the setting sets the mode. It was a "default layout" before, read once, and the key changed a copy — the mismatch the owner saw.
  - The Layout tile shows the layout in use (Segoe MDL2 Page, TwoPage, ReadingMode, ScrollUpDown, PreviewLink) and is in the picture toolbox as well as the archive one.
  - Webtoon is a strip: every page at one width (the width of the page it was entered on, no wider than the window, times the zoom), one under the other with no gap. The place is the page at the window's top and an offset into it (`rubraview_strip_scroll`); that page is the current one for the title, the page bar and the lists. The wheel moves it 120 px a notch, a drag or a touch pan moves it, `next_page` / `prev_page` move a window less a tenth and go on to the next archive at the end, `Home` / `End` go to the first page's top and the last page. A film, a song or an animation on the top page is shown the ordinary way.
  - Comic is single with a wide scan (width / height >= 1.15) shown as its two halves in reading order — what "Split wide spreads" did in every layout. That setting is removed: single, dual and book show a wide scan whole. A page the reader turned on its side is still never split (D-77).
- Consequences: host tests for the strip's scrolling and ends and for comic (T127); the strip, the cycle, the icons and the saved setting were measured on the VM. Not done in the strip: the crop overlay, the page-turn fade, the slide show's timing by page, sharper tiles for more than the page across the window's middle. A `spread_autosplit` line left in an old settings.ini is ignored.

## 2026-10-09: D-78 The picker leaves the top to the title bar

- Status: Accepted (owner 2026-10-09: "파일 및 폴더 열기 화면에서, 위에 창 타이틀 플로팅이 뜨지 않아 답답합니다. 여기에는 여백 또는 클릭 불가능한 정보 등이 들어가도록 하고 플로팅 타이틀바가 뜨게")
- Decision: with the frameless window, the picker starts with a band the title bar's height that says what the screen is ("Open a file or a folder" / "Pages of this book") and takes no click; the path, the places and the tiles sit under it. The floating title bar is drawn over the picker too and its buttons answer first; its caption is the folder's path. With Windows' own title bar there is no band. The icon's eye is white on the red square (owner, same day: the black lines were hard to see).
- Consequences: measured on the VM (the band, the bar over it, Minimise from it). The title bar's drawing and its clicks are functions of their own (`draw_titlebar`, `titlebar_click`).

## 2026-10-08: D-77 The reader's rotation with two pages; the information bar only when asked for

- Status: Accepted (owner 2026-10-08: "2장보기 모드에서 rotate 시켰을 때, 90도일 때와 180도일 때 화면이 이상하게 보입니다 … 돌린 이미지 기준으로 비율을 봐서 가로로 길면 1장씩, 세로로 길면 2장", and of the translucent bar with the picture's size: "이거 없앴으면 좋겠는데요")
- Decision:
  - Pairing goes by the page as turned (it already did): wide stands alone, tall pairs. A page that a quarter turn laid on its side is one page shown whole; "Split wide spreads" does not cut it in two. That was the fault at 90 degrees: the turned page was split, and a split half was drawn from the unturned picture.
  - A half turn turns each page where it stands; the pair keeps its sides. (0.0.35 made the two pages change places at a half turn, the implementer's reading of "이상하게" at 180 degrees. Withdrawn in 0.0.36 — owner 2026-10-09: "180도일 때 순서 바꾸는 동작 취소바람. 내가 270도를 잘못 쓴거야": the fault reported was at 90 and 270 degrees.)
  - A split half is drawn through the orientation, so a wide scan turned over or mirrored shows the right half the right way up.
  - Turning or mirroring keeps the page: of a pair, the earlier one. Before, the spread's number was kept while the spreads were made again, so the book jumped.
  - The information bar (the picture's size and the zoom, along the bottom) no longer comes up by itself at every page. `Shift+I` and Menu › View › Info still turn it on, and then it stays.
- Consequences: `rubraview_layout_opts_turned` and `rubraview_orientation_region` are host-tested (T125); the rest was measured on the VM. Not done: the crop overlay on a split half of a turned page; remembering the bar's state across runs (it starts off).

## 2026-10-08: D-76 The file list window (F3): the archive's files, a preview, in a window of its own

- Status: Accepted (owner 2026-10-08: "압축파일 내부 파일들 목록들을 볼 수 있고 거기서 이동도 가능하며 프리뷰도 보여주는 압축파일 내 파일목록창", then "위의 창은 모달리스여야 … 원래 창은 원래대로 계속 보여주고 있고 외부의 창으로 파일을 제어")
- Decision:
  - A separate window owned by the viewer ("Rubraview files"), like the information window and the mini player: its own renderer and message queue, resizable, its place remembered for the session, closed by `F3`, `Esc` or its close button. It is not the `P` list, which floats inside the viewer and stays as it was.
  - Left: the files of what is open — an archive, and also a folder or a playlist, since the list is the same thing — numbered, with their sizes (an archive's index gives them; a folder's files are not asked), the one on screen marked and kept in view. Right: a preview fitted to its room, with the name, the picture's pixels and its size.
  - Pointing at a row previews it after the pointer has rested 0.12 s; `Up` / `Down`, `PageUp` / `PageDown`, `Home` / `End` move a selection of the window's own and preview at once; a click or `Enter` turns the viewer to the file. Every other key pressed there goes to the viewer's own key handling.
  - The preview is decoded by that window's renderer from the same bytes the viewer reads (a texture belongs to one renderer). Not decoded for a glance: a film or a sound, and a page that costs more than 32 MB of decoding to reach inside a solid archive (the viewer's own threshold for a far read); neither while the viewer's far read is running.
  - Key `F3` (free; beside `F2` rename and `F4` filmstrip). Toolbox "Files" after "List" in the archive, image, multi-page and animation profiles; Menu › File.
- Consequences: geometry, the selection step and the preview fit are in `ui_listwin.c` (`rubraview_filewin_*`) and host-tested; the window itself is measured on the VM (T124). Not done: only the files the viewer shows are listed (pictures; an archive's other files are not), a search box, thumbnails in the rows, remembering the window's place across runs.

## 2026-10-08: D-75 Copy to a folder (F6) and move to a folder (F7)

- Status: Accepted (owner 2026-10-08: "현재 보고있는 파일을 미리 지정한 특정 폴더에 저장하거나, 혹은 옮기는 기능 … 두개 따로요. 압축파일 안의 이미지/영상인 경우에는 복사만 허용 … 겹치는 이름이 있을 경우에는 … 뒤에 -1 … -2")
- Decision:
  - Two actions, `copy_to_folder` and `move_to_folder`, with a folder each: `[curation] copy_dir` and `move_dir` (Settings › Files › The file on screen, to a folder). They are beside the number-key folders (§3.18.3), which keep working as they did.
  - Keys: `F6` copies, `F7` moves (both were free; `F5` beside them is the slide show, `F2` rename). Toolbox: "Copy to" and "Move to" after Export / Rename and before List in every profile, with Segoe MDL2's Copy and MoveToFolder icons; the archive profile has Copy to only, and the Move tile is dimmed wherever an archive page is on screen. Menu › File has both.
  - A page inside an archive is copied by writing its bytes as a file named after the page; moving it is refused with a notice. The archive is never changed (editing archives is R149).
  - A name already in the folder is never replaced: `name.ext`, then `name-1.ext`, `name-2.ext`, ... — the first free number, before the extension (`rubraview_filing_target`).
  - A move into the folder the file is already in does nothing and says so; with no folder set the notice says where to set it. Both are undone by `Ctrl+Z` like the number keys' moves and copies.
- Consequences: `test_filemanage` covers the naming and the two settings; VM measured (T123). Not done: choosing the folder at the moment of the key press when none is set; several preset folders per action (the number keys do that).

## 2026-10-08: D-74 Every archive is read and written by FultaArc

- Status: Accepted (owner 2026-10-08: "fultaarc 벤더링 해서 코드 고치고"; asked what becomes of ALZ and RAR 1.5: "FultaArc 범위만"; file associations: ".cbr·.cbz·.cb7만"). Carries out RV-100; supersedes D-68 (the writer here) and D-73 (the RAR decoder here) as to where the code lives.
- Decision:
  - `vendor/fultaarc` (FultaArc 0.1.0, commit `e3dcb85`, MIT; the library that was started from this project's archive work) is the only archive code: ZIP, 7z and RAR 2.0-7.0, solid, split and password-protected, and ZIP / 7z writing, through `fulta/arc.h`. `src/core/pagesource.c` is rewritten on it; the viewer's own readers and decoders (`archive.c`, `sevenzip.c`, `rar.c`, `rarcodec/`, `alz.c`, `archive_write.c`), their headers and tests, and `vendor/lzma`, `vendor/miniz`, `vendor/bzip2` leave the tree. FultaArc brings its own LZMA SDK, miniz, bzip2 (unmodified) and zstd, and is built on this project's `vendor/proven`, moved to the same snapshot (`981911b`).
  - What FultaArc does not ship yet is not read: ALZ, EGG and RAR 1.5 (FultaArc holds them until its clean rooms deliver). ALZ and RAR 1.5, read by 0.0.30-0.0.31, stop being read until then.
  - Names: a code page the reader chooses (`Shift+N`) is applied by FultaArc; with none chosen, names that are not Unicode are still read in the machine's code page, from the stored bytes, as before.
  - The format documents (`docs/specs/`) leave the public tree with the code they described; FultaArc publishes its own.
  - Explorer associations stay the picture, film, music and comic-book ones: `.zip` and `.alz` leave the list; `.cbz`, `.cb7`, `.cbr` stay.
- Consequences: gained with FultaArc — encrypted ZIP and 7z, more ZIP and 7z methods (bzip2, LZMA, PPMd, zstd, Deflate64, the old PKZIP ones), every page's checksum verified (a damaged page is refused rather than shown in part). Lost — ALZ, RAR 1.5, and a 7z's progress while it skips inside a solid block (the read still runs off the main thread and can be cancelled). `test_archives` reads the RAR fixtures' three manifests through the page source; the per-decoder tests went with the decoders. Backlog RV-092 to RV-099 (ALZ, EGG and AZO work here) are closed as FultaArc's.

## 2026-10-02: D-73 RAR is read by the project's own decoder

- Status: Accepted (owner 2026-10-01: "rar도 구현 바랍니다", plan `mit-archives`; the work of the `rar-spec` and `rar-decoder` clean rooms, collected 2026-10-02).
- Decision: `src/core/rar.c` (the header reader) and `src/core/rarcodec/` (RAR 2.0, 2.9/3.x with PPMd and the six standard RAR 3 filters, 5.0 and 7.0; AES, SHA-1/256, HMAC, PBKDF2, BLAKE2sp) are MIT, written by a session that never saw UnRAR, from `docs/specs/rar-decompression.md`, which another session wrote from BSD-licensed sources (libarchive 3.7.7, rardecode) and RARLAB's technote. The codec is registered at start; `rar_codec.h` is version 2. The header reader written beside UnRAR (D-63, D-65) and its tests are replaced.
- Consequences: CBR/RAR files that 0.0.26-0.0.29 read with UnRAR's code are read again, with no UnRAR code anywhere (D-70). RAR 1.5 compression waits for `rar15-blackbox` (D-72); a non-standard RAR 3 filter program is "not supported". The 4.5 GB fixtures are tested with `RUBRAVIEW_RAR_BIG_TESTS=1`.

## 2026-10-02: D-72 RAR 1.55 decoded from a black-box clean room; no general RAR 3 VM

- Status: Accepted (owner 2026-10-02, confirmed directly: "구현해보려 합니다. 맞습니다."). Supersedes D-71.
- Decision:
  - RAR 1.5 compression (unpack version 15) is worked out by a clean-room session of its own (`rar15-blackbox`) from the behaviour of RAR 1.55 for DOS, run in DOSBox on inputs the session chooses: output only, no disassembly, and no outside description of the format. Every test and inference is logged step by step in the copy, and the resulting spec (`docs/specs/rar15.md`) cites the log. The decoder is written from that spec, MIT.
  - The general RAR 3 virtual machine is not implemented: it would run programs carried by an archive, and RARLAB's programs write only the six standard filters. A file with any other filter program is "not supported".
- Done (2026-10-02): the spec (`docs/specs/rar15.md`) and `src/core/rarcodec/unpack15.c`, from the black-box clean room; wired into the codec in the rar-decoder session's second round (streamed, one state across a solid archive's files; a RAR 1.55 volume without an end block continues into the next). `expected-rar15.txt`: 74 files of 22 archives.
- Consequences: RAR 1.55 itself is used as a black box only and is never committed or redistributed. Limitation the owner accepted (2026-10-02, in the clean-room session, option (a)): the session is a language model whose training data very likely includes UnRAR and other descriptions of RAR 1.5, so the log cannot prove that the choice of hypotheses was free of that; every rule is still confirmed against RAR 1.55's own output, and every log line marks its hypothesis `src=obs` (from earlier observations) or `src=prior` (from general knowledge, possibly recall). Encryption of RAR 1.5 archives, the RAR 1.4 format and any compressor are out of scope.

## 2026-10-02: D-71 RAR 1.5 compression is not supported

- Status: Superseded by D-72 (same day); was Accepted (owner 2026-10-02: "지원 안 함으로 확정", asked whether RAR 1.5 decoding should be specified from The Unarchiver's LGPL code, worked out from DOS RAR 1.5x output alone, or left out).
- Decision: files compressed with RAR 1.5's algorithm (unpack version 15, archives made by RAR 1.5x in 1994-1996) are not decoded; the RAR reader lists them and says the method is not supported. No permissively licensed, independently written description or decoder of that algorithm was found: the known ones are UnRAR, code derived from it, 7-Zip's (under the unRAR restriction) and The Unarchiver's (LGPL).
- Consequences: the clean-room RAR decoder covers RAR 2.0, 2.9/3.x, 5.0 and 7.0 compression. The old RAR programs downloaded for test data are kept with the owner's Windows packages, outside the repository.

## 2026-10-01: D-70 No UnRAR code in the program

- Status: Accepted (owner 2026-10-01: "vendor/unrar_proprietary/ 이 자료는 ai-share/archive 밑으로 옮겨주세요. 우리는 unrar 안쓸거니까요"); supersedes D-66's module and D-63's use of UnRAR.
- Decision:
  - The C conversion of UnRAR leaves the repository (kept outside it, in the owner's archive). `unrar_proprietary.dll` is no longer built, shipped or loaded: the program's start-up lookup for it is removed, so a copy of the DLL beside the program is ignored.
  - `include/rubraview/rar_codec.h` stays as the table a RAR decoder fills; the decoder will be the project's own, written in a clean room from `docs/specs/rar-decompression.md` (plan `mit-archives`), and registered with `rubraview_rar_set_codec`.
  - Until then the RAR header reader opens a CBR / RAR whose pages are stored uncompressed and unencrypted; a compressed or password-protected one says that RAR decoding is not in this version.
- Consequences: the UnRAR notice and licence leave THIRD_PARTY_NOTICES, the F1 help and the release zip; the README and the manual say what opens. Releases from here until the decoder lands read fewer CBR files than 0.0.26–0.0.29 did. `src/core/rar.c` (the header reader) was written beside UnRAR and is to be replaced by the clean-room one.

## 2026-10-01: D-69 The public repository holds the sources, the manual and the specs

- Status: Accepted (owner 2026-10-01: "꼭 공개해야 하는 소스 코드와 매뉴얼, 스펙들 빼면 다 비공개 쪽으로 돌리고"; then: tests, tools and scripts private; the design RFCs and this file public; the history rewritten)
- Decision:
  - `.gitignore` is an allowlist: `README.md`, `README.ko.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `DECISIONS.md`, `Makefile`, `src/`, `include/`, `vendor/`, `resources/distribution/`, `docs/manual/`, `docs/specs/`, `docs/rfc/`, and the two packaging scripts (`scripts/package.sh`, `scripts/gen-notices.py`). A new file stays local until it is allowed on purpose.
  - Everything else (the working docs, plans, the change log, tests and their fixtures, tools, operating scripts) is kept in a separate private repository and is not published.
  - The history was rewritten to the same surface, so earlier commits do not carry the private files either; the release tags were moved to the rewritten commits.
- Consequences: the public repository builds the program (`make win64`) but does not carry the tests (`make test`). The licence notices point to each `vendor/<name>/VENDORED.md` for provenance. Before the split, the bootstrap kit's blocklist `.gitignore` had published `docs/`, `tests/`, `tools/`, `scripts/` and `CHANGELOG.md` since the first commit (2026-09-07).

## 2026-10-01: D-68 Writing ZIP and 7z, all of it ours or public domain

- Status: Accepted (owner 2026-10-01: "7z와 zip는 mit license로 만들 수 있다는 말이지요? ... 압축 지원은 7z와 zip까지"; plan `mit-archives`, step 5)
- Decision:
  - `src/core/archive_write.c` (MIT, written for this project) writes a list of entries held in memory as one archive, through a sink that appends and may rewrite bytes already written.
  - ZIP / CBZ from PKWARE's APPNOTE: local headers and central directory, deflate (miniz's `tdefl`, MIT) where it is smaller and stored otherwise, the UTF-8 name flag for names that are not ASCII, ZIP64 records when a size, an offset or the entry count needs them, MS-DOS time and Info-ZIP's extended timestamp (UTC).
  - 7z / CB7 from the LZMA SDK's `DOC/7zFormat.txt`: the start header, one solid folder of the non-empty files, LZMA (the SDK's `LzmaEnc`, public domain, added to `vendor/lzma`) or Copy at level 0, sizes and CRCs per file, empty files, UTF-16 names, modification times; the dictionary no larger than the data.
  - Names are refused when empty, absolute, with a `.` or `..` part, an empty part or a control character; `\` becomes `/`.
  - Nothing in the viewer uses it yet: it is for RV-090 / R149 (an edited book, a RAR converted to 7z or ZIP).
- Consequences: `test_archive_write` writes ZIP and 7z at levels 0-9, ZIP64 forced, archives of empty files only and empty archives, and reads every one back through the program's own readers byte for byte; it refuses bad names, stops on every write a sink refuses, and cancels. Outside check (manual, T118): the system's `7z t` ("Everything is Ok"), `unzip -t` ("No errors detected") and Python's `zipfile.testzip()` accept the ZIP, the ZIP64 ZIP and the 7z; `7z l` shows the LZMA method, the Korean name, the times and the CRCs.

## 2026-10-01: D-67 An archive's names read again in a code page chosen for it alone

- Status: Accepted (owner 2026-10-01: "shift-jis 나 중국, 대만에서 널리 사용되는 인코딩으로 압축파일 내 파일명을 해석할 방법 ... 전역 설정으로 매번 바꾸는게 아니라 특정 파일 열 때마다 일회성으로 ... 현재 열고있는 압축파일을 새로 파일명을 해석하는 기능")
- Decision:
  - File › Names in archive (Auto, UTF-8, Korean, Japanese (Shift-JIS), Chinese (GBK), Chinese (Big5), Western) and `Shift+N` (the next of them, round again) open the archive on screen again with its names read in that code page, the same page kept on screen, and say "names read as <code page>: <the page's name>". Settings › Files › Archive filenames is not touched: the choice belongs to that archive while it is open, and any other archive opens with the setting again.
  - It changes the names an archive stores without saying they are UTF-8: ZIP / CBZ without the UTF-8 flag and RAR 4 without Unicode names; 7z and RAR 5 names are Unicode already.
- Consequences: measured on the Windows 11 VM (Korean system code page) with three CBZs whose names are raw Shift-JIS, GBK and Big5 bytes: Auto showed `묉덇쁞/긻?긙01.jpg`; `Shift+N` to Japanese showed `第一話/ページ01.jpg`, to GBK `第一话/页面03.jpg` and to Big5 `第一話/頁面03.jpg` with page 3/3 kept; the previous archive opened with Auto again; settings.ini still said `archive_codepage = "auto"`. Host builds have no code-page tables, so this is measured on Windows only.

## 2026-10-01: D-66 The UnRAR code is a module of its own: unrar_proprietary.dll

- Status: Accepted (owner 2026-10-01: "unrar 모듈은 분리하도록 해요. 라이선스가 다르니까요. ... 따로 분리하거나 대체할 수 있게요", then "파일이름은 unrar_proprietary 이렇게 하고 동적으로 dll 연결하거나 해야지요" — plan `docs/plans/archive/2026-10-01-unrar-module.md`)
- Decision:
  - `vendor/unrar-c/` is now `vendor/unrar_proprietary/`: the UnRAR-licensed `rar_unpack.c` and `rar_crypt.c`, and `unrar_proprietary.c`, which exports one function, `unrar_proprietary_api(version)`. On Windows it builds `unrar_proprietary.dll`; `rubraview.exe` contains none of it and loads it at run time (`LoadLibraryExW`, from the program's own folder only, then `GetProcAddress`).
  - The boundary is `include/rubraview/rar_codec.h` (MIT, ours): a versioned table of functions — unpack, AES-CBC, RAR 3 and RAR 5 key derivation, the CRC MAC, SHA-256. `src/core/rar.c` (MIT, ours: the headers, volumes, passwords, CRCs) calls only through it. Any DLL of that name that answers version 1 with such a table can replace this one.
  - Without the DLL: the headers still read and a stored, unencrypted CBR opens; a compressed or encrypted one says "this CBR needs unrar_proprietary.dll beside rubraview.exe" (`RUBRAVIEW_RAR_ERR_NO_CODEC`, `needs_codec` on the page source), and its picker tile has no cover.
  - The zip carries the DLL and `licences/unrar_proprietary-LICENSE.txt`; the release offers the DLL as a download of its own beside `rubraview.exe`. The host tests link the module directly and register it.
- Consequences: `rubraview.exe` is 53 KB smaller; the DLL is 173 KB and exports only `unrar_proprietary_api`; the exe has no import of it. `test_rar` checks, with no module registered, that stored files read and compressed or header-encrypted ones are refused as such, that a table of another version is not taken, and everything else with it registered. Measured on the Windows 11 VM: the exe with the DLL beside it read a compressed CBR to page 20; the exe alone read a stored CBR to page 20, showed the stored one's cover and none for the compressed one in the picker, and opening the compressed one said the DLL was missing.

## 2026-10-01: D-64 The music features finished: lyrics in the file, a cue of any name, the equaliser window

- Status: Accepted (owner 2026-10-01: "하지 않은 것들 다 처리 바랍니다" — the items D-62 left open)
- Decision:
  - The words a music file carries are shown when no `.lrc` is beside it: ID3 `SYLT` (timed, millisecond stamps; MPEG-frame stamps are left out) first, then `USLT`, a Vorbis `LYRICS` / `UNSYNCEDLYRICS` comment or MP4's `©lyr`, read as LRC when they are LRC. Untimed words scroll with the song, none marked, and a click on them does not seek.
  - A `.cue` of another name beside a song is used when its `FILE` names the song (letter case ignored; another extension of the same name matches, for a record converted after its sheet was written); opening a `.cue` itself plays the audio it names. The picker lists `.cue` files.
  - The equaliser window (`EQ bands` in the toolbox, Playback › Sound › Equaliser window): a see-through panel over the picture with the nine presets (the eight and Custom) and ten upright sliders, ±12 dB in half-decibel steps; drag, turn the wheel over a band, right-click for 0 dB. Moving a band makes the equaliser Custom, starting from the curve the sliders showed; a named preset shows its own gains, and Custom comes back as it was left. The ten gains are settings (`audio.eq_band1..10`, on Settings › Audio too); the store holds 96 settings now (it held 64).
  - Fixed on the way: the `.lrc` `[offset:]` was added and taken off again, so it did nothing (D-62's drawing and click-to-seek); a folder typed or browsed in the settings window was kept as a pointer into the box's own buffer, so the next folder typed changed it (D-60, found on the VM today).
- Consequences: measured on the Windows 11 VM: an MP3 with a Korean `SYLT` paused at 10.15 s marked "둘째 줄" (7 s); an MP3 with `USLT` showed its four lines unmarked; a FLAC whose `LYRICS` comment is LRC marked its third line at 15.4 s; opening `Disc image.cue` played `album.wav` named "Low side — Rubraview, Cue by name no. 1/2", and `PageDown` went to "High side, no. 2/2" at 10.000 s; the equaliser window opened from its tile over the toolbox, the 1 kHz band dragged to +11.0 made it Custom, the wheel took 16 kHz to −0.5, Rock showed its gains and Custom came back as left, and settings.ini held `eq_band6 = 11.0`, `eq_band10 = -0.5`. Settings › Files over an RDP session with the Korean layout: the user folder's path and `\rb` typed, then 한글 in Hangul mode and `Enter` with 글 still composing kept the folder `rb한글` (U+D55C U+AE00, read back from the clipboard); `Ctrl+O` in Folder 2's box opened "Choose a folder", and the folder chosen there was in the box and kept; settings.ini held both. The VM's settings were put back afterwards. After the measurement, the search for a `.cue` of another name was made to list a folder once rather than on every track (the working arena is never given back); built, not measured again on the VM. Not measured by ear: the equaliser's sound (host-tested, `test_audio_chain`).

## 2026-10-01: D-65 Encrypted and split RAR archives; archives edited later are converted from RAR

- Status: Accepted (owner 2026-10-01: "하지 않은 것들 다 처리 바랍니다", and for editing inside archives, "rar이나 cbr은 사용자에게 어떤 압축형식으로 변환할지 묻고(7z/cb7과 zip/cbz 중 선택) 처리하게 해요" — plan `docs/plans/archive/2026-10-01-rar-passwords-volumes.md`)
- Decision:
  - RAR 3.x/4.x (AES-128, RAR's SHA-1 key derivation of 2^18 rounds) and RAR 5 (AES-256, PBKDF2-HMAC-SHA256, the stored password check, CRCs turned into MACs) are read, the files encrypted and the headers too. `vendor/unrar-c/rar_crypt.c` converts UnRAR 7.3.1's `crypt3.cpp`, `crypt5.cpp`, `rijndael.cpp` (the generic tables, no AES-NI), `sha1.cpp` (with RAR 2.9's variant, which writes the hashed words back into the password buffer) and `sha256.cpp`. RAR 1.5 / 2.0 encryption is refused as unsupported: nothing writes it any more to test it with.
  - A locked archive asks for its password in the viewer's text box (dots, a character each; the IME works, so a Hangul password can be typed; `Ctrl+C` / `Ctrl+X` do nothing there). A wrong one says so and asks again; `Esc` leaves the archive unopened. The passwords that opened something are tried first on the next locked archive, up to eight, and live in memory only: never the settings, a log or the clipboard, and wiped when the viewer closes. A locked book has no cover in the picker.
  - A set of volumes (`x.part1.rar`, `x.part01.rar`, ...; `x.rar, x.r00, ...`) opens as one book from any of its volumes, each mapped by the page source; an entry is a list of pieces and one CBC stream across them (as UnRAR reads it), with the whole file's CRC in its last piece. A file that runs into a missing volume says so; the others still read. The picker and next/previous archive show the first volume only; the information window says "Volumes: n, read as one" and the set's size.
  - Later, when files inside an archive can be deleted or changed: a RAR / CBR is never written as RAR (UnRAR's licence forbids a RAR-compatible archiver, and RAR's compression is proprietary). The user is asked which to convert it to — 7z / CB7 or ZIP / CBZ — and the edited book is written in that format (REQUIREMENTS R149, BACKLOGS).
- Consequences: `test_rar` checks AES-128/256 CBC (NIST SP 800-38A), SHA-1, SHA-256 and PBKDF2 vectors; 48 files of 16 archives made with RAR 7.12 and 6.24 (-p, -hp, solid, stored, a Hangul password, `.partNN.rar` and `.rar/.r00` volumes, encrypted volumes) and libarchive's solid RAR 5 set, byte for byte as UnRAR 7.3.1 built from its source extracted them; wrong passwords refused at open (headers) or by `rubraview_rar_set_password` (files); a missing volume; a set opened from its second volume or its `.r01` through the page source. Opening a 120-file header-encrypted RAR 4 takes about 50 ms (one key, the salt repeats). Measured on the Windows 11 VM: a RAR 4 CBR (RAR 6.24 -ma4) read to page 20 as "RAR 4 (CBR)"; `locked pass.cbr` asked, "xy" said "wrong password" and asked again, "pass" showed four dots and opened page 1 of 20; its pages had thumbnails in the picker, the locked books none, and the later volumes were hidden ("3 other files hidden"); `locked names rar4 pass.cbr` (-hp) then opened with the remembered password, "Encrypted: yes, names too (AES)"; `split comic.part2.rar` opened as the three-volume set, page 20 at `End`; `split locked.part1.rar` (RAR 4, solid, -hp) opened with its password; `locked hangul.cbr` opened with 비밀 번호 typed through the Korean IME over RDP, and "비빌 번호" (a slip) was refused. The data RAR 1.5/2.0 encryption, a RAR set of more than 999 volumes, and editing inside archives are not in this.

## 2026-10-01: D-63 CBR / RAR comics, read by UnRAR converted to C

- Status: Accepted (owner 2026-09-30: "2-B도 참고하고 D도 참고하되, C로 컨버젼 해서 진행. 단 unrar이 라이선스가 우리가 갖다 쓸 수 있는 경우에만. 그렇지 않으면 그냥 외부 dll 갖다 쓸 수 있게." — plan `docs/plans/archive/2026-09-30-rar-reader.md`)
- Decision:
  - UnRAR's licence (read in `unrarsrc-7.3.1.tar.gz`'s `license.txt`) lets its source be used and modified in any software that handles RAR archives, but not to make a RAR-compatible archiver, provided its paragraph goes with it. We only read, so the conversion went ahead; no DLL fallback is needed.
  - `vendor/unrar-c/rar_unpack.c` is UnRAR 7.3.1's decompression (RAR 1.5, 2.x with audio, 3.x/4.x with the standard filters recognised as UnRAR 7 does, 5.0/7.0 with its filters) converted from C++ to C, line for line, single-threaded, one window up to 1 GB. RAR 3.x's PPMd goes through the vendored LZMA SDK's public-domain `Ppmd7` with 7-Zip's `Ppmd7aDec.c` (added to `vendor/lzma`). The licence paragraph is in `THIRD_PARTY_NOTICES.md`, `licences/unrar-LICENSE.txt` in the zip, the F1 help's notices and the source headers.
  - `src/core/rar.c` reads RAR 4 and RAR 5 headers (written for this project from UnRAR's and libarchive's readers), lists files, and decodes one: stored or compressed, a solid archive from the start of its chain or on from where the last read stopped, checked by the CRC the archive carries. Encrypted archives and files, and files split across volumes, are refused as such. Cost, cancel and progress match the 7z reader's, so a far page of a solid CBR is read off the main thread (D-49).
  - `.cbr` and `.rar` open like `.cbz` and `.cb7` (detected by signature, not extension), step to the next archive, show page thumbnails in the picker and are registered with the other file types; RAR 4's non-Unicode names go through the code-page rules ZIP's do.
- Consequences: `test_rar` checks 47 entries of 19 libarchive test archives (RAR 4: stored, LZ, the x86 filter, PPMd switching with LZ, several LZ blocks, Unicode names; RAR 5: stored, compressed, solid, the ARM filter, BLAKE2-hashed) byte for byte against bsdtar 3.7.7's extraction, reads a solid archive in any order, refuses passwords and split files, and survives 575 reads of randomly damaged packed data under ASan/UBSan. Measured on the Windows 11 VM with two 20-page RAR 5 comics made with RAR 7.12 (solid and not): the solid one opened on page 1 and `End` showed page 20; the other turned pages and its information said "RAR 5 (CBR)"; `Ctrl+]` stepped from one to the other; the picker inside a CBR showed its pages. Not measured on Windows: a RAR 4 comic (RAR 7 no longer writes RAR 4; covered by the host tests), a very large solid CBR's progress.

## 2026-09-30: D-62 The music features are connected

- Status: Accepted (owner 2026-09-30: "3. 전부 연결이요." — the analyser, the equaliser and night mode, ReplayGain, `.lrc` and `.cue`, all tested in core since M8 and never reaching the screen or the sound)
- Decision:
  - `src/core/audio_chain.c` (new, `test_audio_chain`) is what happens between the decoder and the device: the ten-band equaliser with its own state on each channel, a gain, night mode's -24 dB 4:1 compressor riding a level that rises in about 5 ms and falls in about 200 ms (the old per-sample gain would have distorted), and a tap keeping the newest 2048 samples mixed to one channel. The WASAPI output's thread runs it after the speed resampler and fills the tap; `rubraview_pal_audio_set_chain` and `rubraview_pal_audio_tap_read` are the viewer's side.
  - ReplayGain is read by `tags.c` from Vorbis comments (FLAC, Ogg, Opus) and ID3v2 `TXXX` frames (`REPLAYGAIN_TRACK/ALBUM_GAIN/PEAK`); Settings › Audio › Volume levelling (off, track, album) turns it into the chain's gain for the song playing, the peak keeping it from clipping.
  - Settings › Audio › Sound: Equaliser (flat, rock, pop, jazz, classical, bass, vocal, acoustic), Night mode, Analyser (off, spectrum, scope; spectrum by default). Toolbox buttons EQ / Night / Viz (EQ and Night on a film's too) and Playback › Sound cycle them.
  - A song's page: the analyser in a strip above its words, redrawn about thirty times a second while it plays (the paced redraw's own four a second otherwise); a `.lrc` of the same name as seven lines near the top, the current one larger, a click seeking to its line; a `.cue` of the same name (two tracks or more) naming the track playing, and previous / next seeking track to track inside the file — back to the start of the track first when more than 3 s in — before they change file.
- Consequences: measured on the Windows 11 VM with `rbmusic`: a `.lrc` beside `01 low.wav` showed its four lines with "Second line" current at about 1.8 s; a `.cue` beside `02 high.wav` named the playing track "Second half — Rubraview, no. 2/2"; the analyser's bars rose around the tone's frequency, the low tone's further left. Not measured by ear: the equaliser, night mode and volume levelling (host-tested: `test_audio_chain`, `test_tags`). The equaliser also colours a film's sound when chosen, which is what a player does. The chain is one set-up for every output, so two tracks crossfading share it. Not in this: a separate equaliser window with ten sliders (the presets are what the settings hold), embedded `SYLT`/`USLT` lyrics (only the `.lrc` file), and a `.cue` that names a different audio file than its own.

## 2026-09-30: D-61 Every setting on the window does something

- Status: Accepted (owner 2026-09-30: "1-A" — all 27 settings that were shown and saved but never read, wired)
- Decision: `settings_apply_rest` in `main.c`, called from `settings_took_effect` at start and on every change, reads them all. Live: frameless (a new `rubraview_pal_window_set_frameless`; our hover title bar stays away with Windows' own), title-bar trigger and hide delay, gutter, zoom step, wide-spread splitting and portrait collapse (layout options), touch tile size (`tile_metrics` scales tiles, anchors and toolbox buttons), colour management (`rubraview_pal_image_set_color_management`, the pages decoded again), accent (`COLOR_TILE_CURRENT` is now a variable; crimson, cobalt, emerald, amber, teal, purple), audio latency (`rubraview_pal_audio_set_latency_ms`, for the next output opened), read-ahead and keep-behind, and use keymap.ini (keys loaded again). Defaults that the reader also changes by hand — fit, layout, pixel grid, strip metadata on export — are applied at start and when the setting itself changes. At the next open: archive filename code page, memory cap, ComicInfo. At their own moment: on startup (no file given: blank, last file, or the picker in the last folder), reading history and the resume offer (off: opened where it stopped, without asking), the A-B step (Left/Right in the A-B box move the point in hand), wheel zoom during video (a plain wheel over a film zooms). Volume levelling waits for the music features.
- Consequences: two visible defaults change to what the settings always said: the accent is crimson (it was drawn blue), and a start with no file opens the picker in the last folder read. The audio device buffer is the setting's 40 ms instead of a fixed 100 ms. Measured on the Windows 11 VM with `frameless = false`, `accent = "cobalt"`, `tile_base_px = "96"`, `layout = "dual"`, `gutter_px = 32`, `startup = "last_file"` and no file given: the window had Windows' title bar with the icon, the last page read was reopened, the anchors and menu tiles were half as large again, and the pin was drawn in cobalt; the VM's `settings.ini` was put back after. Not measured one by one: the others, which are host-checked by `check-settings` (every wired setting is read) and built for Windows.

## 2026-09-30: D-60 Folders typed in the settings window; favourites renamed and moved

- Status: Accepted (owner 2026-09-30: "경로 직접 입력 가능하게. 반대로 현재 경로를 편집 가능한 에디트 컨트롤에 넣어서 복사해갈 수도 있게. 즐겨찾기 이름 바꾸기와 순서 바꾸기도 구현.")
- Decision:
  - A path setting (the numbered folders) opens, on `Enter` or a click, a text box over its row with the path in it, all of it selected: typing replaces it, the editing keys and `Ctrl+A/C/X/V` work as in the rename box (the key code is now one `textbox_key` for both), `Ctrl+O` browses into the box, `Enter` keeps a folder that exists (quotes from Explorer's "Copy as path" are taken off; empty clears), `Esc` or a click elsewhere leaves the setting alone. The picker's path box already did this for the folder on screen (D-42).
  - Favourites carry an optional `name` in their `favorites.ini` section (`rubraview_favorites_title/rename/move`): a right-click on a favourite chip opens the rename box with its title; a left press opens it on release, or, dragged 6 px or more, moves it where it is let go, with a bar showing where.
- Consequences: measured on the Windows 11 VM: a favourite dragged from the third place to the first was written first; a right-click, `tunes`, `Enter` wrote `name = "tunes"` and the chip read `tunes`; in Settings › Files, Folder 1's path copied with `Ctrl+C`, pasted into Folder 2, edited to `rbinfo` and kept; a path that is not a folder said so and kept the box open. The VM's own `settings.ini` and `favorites.ini` were put back afterwards. Not measured: `Ctrl+O` in the box, typing Hangul there.

## 2026-09-30: D-59 A card that refuses a picture is simulated to run the halving

- Status: Accepted (owner 2026-09-30: "백로그 있나요. 안한 것 있으면 진행 바람." — the halving had been left open since D-39 because no machine here refuses a bitmap)
- Decision: `RUBRAVIEW_REFUSE_BITMAP_PIXELS=N` in the environment makes `pal_image_wic.c` treat any bitmap over N pixels as refused (`E_OUTOFMEMORY`, what a card short of memory returns), so the fall-back that halves a picture until the card takes it runs for real on the test VM. Unset, nothing changes; the variable is read once.
- Consequences: measured on the Windows 11 VM with N = 4 000 000: `a_photo.jpg` (4032 x 3024, 12.2 megapixels) was refused at full size and shown at 2016 x 1512, the information window saying "reduced to 2016 x 1512 (the graphics card's limit)". The variable was removed from the VM afterwards. What is still unmeasured is a real card refusing, which only the owner's machines can show.

## 2026-09-29: D-58 A settled screen is drawn when it changes, not every second

- Status: Accepted (owner 2026-09-29: "백로그 있나요. 안한 것 있으면 진행 바람." — found while measuring on the VM)
- Decision: after the 3 s grace that follows any input or activity, the main loop no longer draws a frame each second. It sums up what is on screen (`scene_signature`: window size, the spread and its pages' loaded state and texture, zoom and pan, the boxes', title bar's, OSD's, notice's, playlist window's and picker's state, the media page, its pause and its time to the second, the far-page reader) each pass and draws when that changes, and every 10 s regardless, as a safety net for anything the summary misses.
- Consequences: measured on the Windows 11 VM (WARP, no graphics card), a 4032x3024 photo at rest: 10.3 s of CPU in 30 s before, 1.38 s after; 0.0.17 had 4.1 s and 0.0.19 18.9 s. A page turn and a hover drew at once, as before. Something visible that changes without input and is not in the summary shows up to 10 s late; the list is the place to add it. Music playing under a picture costs nothing extra: it is held apart from the page (`bgm_media`), and only the mini player, a window of its own, shows its time (checked 2026-09-30; an earlier note here said otherwise).

## 2026-09-29: D-57 What happens when a film or a song ends

- Status: Accepted (owner 2026-09-29: "동영상/음악 재생이 끝나면 어떻게 할 것인가 옵션 추가. 정지 / 다음 파일 재생 선택지. 그리고 루프 종류도 다양하게. 현재 파일 재생 후 정지 / 현재 파일만 루프 / 현재 폴더 또는 재생 목록 전체 루프 / 셔플(하지만 한번씩은 거치게 ...) 루프는 툴바에 버튼이 있어야 겠네요.")
- Decision:
  - One setting, `audio.at_end` = `stop | next | one | all | shuffle` (default `next`), holds both of the owner's lists: "정지" and "현재 파일 재생 후 정지" are `stop`, "다음 파일 재생" is `next`. A toolbox button in the video and music profiles cycles it (captions Once / Next, icons RepeatOne / RepeatAll / Shuffle), as do `Ctrl+R` and Playback › At the end.
  - Only films and songs take part; pictures between them are passed over (`src/core/repeat.c`). `next` stops after the last, `all` goes round to the first, `one` and a lone file play again from the start. The page chosen for a file is decided once, so gapless and crossfaded music prepares the same track the end goes to; a slide show still decides for itself, and A-B repeat never reaches the end.
  - Shuffle: one flag a page (played in this round) and the page that played last. A round ends when every playing page has its flag; the flags clear and the next pick still avoids the last one, so none plays twice in a row. The owner's question — n or n+1 — is answered as n flags plus one index: a list of recently played files needs room for n (a round), and one more to carry the last across the round's end. A list of another length (files added or removed) starts a new shuffle.
- Consequences: a film that ends now goes on to the next film or song (it used to hold its last frame); `Once` gives that back. Measured on the Windows 11 VM with `rbmusic` (two 6 s WAVs), reading the window title each second: next — 01, 02, then 02 held at 00:06 paused; one — 01 from 00:05.4 back to 00:00.3, three times; all — 02, 01, 02, 01; shuffle — 01, 02, 01, 02; the toolbox button showed the shuffle icon. The title bar's Size (D-56) measured too: dragged 200 px left, the window narrowed by about 190 px from its right edge.

## 2026-09-29: D-56 A fuller, resizable toolbox; edge buttons; the playlist window; I for information; the title bar's Size; the icon

- Status: Accepted (owner 2026-09-29: "툴바에 대부분의 기능을 넣고, 툴바가 확장된 다음에 핀 아이콘 오른쪽에 크기조절 아이콘을 넣어서 ... 메뉴바도 드래그 가능하게 ... 창의 왼쪽에 세로가운데 그리고 오른쪽의 세로가운데에 ... 이전/10개전/맨처음 ... 이전5초/이전30초/이전파일 ... 재생목록(재생목록이 없으면 현재 폴더 파일들) 버튼과 재생목록 창 ... 반투명 플로팅 ... I 누르면 exif 정보나 해상도, 파일 크기, 생성일 수정일, GPS정보 ... 타이틀바 더블클릭하면 최대화/창크기 교대로 ... 핀과 최소화 버튼 사이에 Resize 버튼 ... #9b1b30 배경색 사각형에 검정색 선으로 눈이 그려진 아이콘")
- Decision:
  - Toolbox profiles hold 21 to 27 buttons (up to 40): pages one, ten and all the way, zoom and fits, turns and flips, slides, filmstrip, playlist, information, edit, export, rename, open, on top, settings, full screen; films add 30 s steps, A-B editing and the tracks. Delete stays in the menu, where it asks first.
  - Each open box has a grip, a square past its pin (`rubraview_box_grip_*`): sideways changes how many a row (toolbox 2–24, menu 1–8), away from the box or back changes their size (75–200 %, 5 % steps); "away" is the way the body grows. Kept as `ui.toolbox_columns/size`, `ui.menubox_columns/size`, also on Settings › Display. "메뉴바도 드래그 가능하게" is read as the menu box getting the same grip: it already moved by its anchor's left half (D-20).
  - Edge buttons (`ui_edgenav`): three a side at the vertical middle, shown with the pointer within 96 px of that side and near the middle, not over a box, the playlist window, the picker, settings or a panel, and gone when the pointer leaves the window (`WM_MOUSELEAVE`, a new window event). The right side's "10개전/맨처음" is read as ten on / last, mirroring the left. `media_seek_forward_long` / `_back_long` (30 s, `Shift` + arrows in the media context) are new actions.
  - The playlist window (`ui_listwin`, `P`, a toolbox button, File › Playlist): in the viewer's own window, see-through (three quarters of the toolbox's opacity), at the right; titled Playlist for a set of files, else In this folder / In this archive, with the position; the file on screen marked and followed.
  - `I` opens the information window (was the status line, now `Shift+I`); `Ctrl+I` still does. The EXIF reader adds time zone, lens maker, serial, description, digitised time, program, metering, white balance, exposure mode, scene, digital zoom, colour space, and from GPS the time, direction and speed; decimal coordinates are shown beside degrees and minutes.
  - Title bar: `Size` between the pin and minimise sizes the window from its bottom-right (`SC_SIZE`); a double press on the caption (0.5 s, 4 px) maximises or restores. Moving and sizing now wait for the pointer to move with the button held: started on the press, the system's loop swallowed the second click.
  - The icon is drawn by `scripts/make-icon.py` (16–256 px, a solid iris below 24 px), compiled in with `src/app/rubraview.rc` (windres), which also carries VERSIONINFO from `version.h`; the window class uses it.
- Consequences: measured on the Windows 11 VM the same day: the taskbar and the information window showed the eye; the left stack read `<`, `-10`, `|<` and the right one's buttons turned 1/6 to 2/6 and to 6/6, the left bottom back to 1/6; over a film the right stack read `+5s`, `+30s`, `>|`; `P` listed the folder's six files with `2 / 6` after a click on the second; `I` on `rbinfo\exif_photo.jpg` showed `Coordinates 37.566500, 126.978000`; the toolbox grip gave `10 a row, 150%` and the menu's `6 a row, 125%`, kept after release; a double click on the title bar of a smaller window filled the work area. A window resized from outside by `SetWindowPos` without activation got no pointer moves on the VM, in the release before it as well — a test-harness effect, not changed here.

## 2026-09-29: D-55 The download is rubraview.exe, in a zip and on its own

- Status: Accepted (owner 2026-09-29: "파일 배포판 패키징 할때, 압축파일 내 exe 파일에선 버젼 정보를 지우고, mfprove 파일은 이제 필요없지 않나요. 불필요한 파일은 제거하고, 그리고 zip 판 외에도 exe만 올려서 바로 받을 수 있게 하는 것도 좋을 듯 해요")
- Decision:
  - The exe in the release zip is `rubraview.exe`; the version stays in the zip's and the folder's name (`rubraview-v<version>`) and in the program's title.
  - The zip holds the program, the manual, CHANGELOG, LICENSE, THIRD_PARTY_NOTICES and `licences/` (now with proven_c_lib's, which was missing). `rubraview-mfprobe.exe`, `gpu-check.cmd`, `VERSION` and the import list leave the zip; `make mfprobe` and `tools/gpu-check.cmd` stay for developers, and the import list is written beside the zip.
  - The release also carries `rubraview.exe` alone. Because a lone exe comes without its licence files, every notice is compiled into the program (`scripts/gen-notices.py` → `src/core/notices_text.c`, checked by `project-check.sh`) and shown at the end of the F1 help.
  - `README` links `releases/latest/download/rubraview.exe`.
- Consequences: the zip and the lone exe are the same bytes. Measured on the Windows 11 VM: the lone exe opened a picture titled `a_photo.jpg (1/6)` with its version, and F1 then End showed the libjpeg-turbo notice last. The exe grew by the notice text.

## 2026-09-29: D-54 The seek bar is the toolbox's only; nothing the toolbox says is said again

- Status: Accepted (owner 2026-09-29: "현재 동영상 재생할 때, 툴바와 화면 아래에 동시에 재생막대가 뜹니다. 툴바에만 뜨게 해 주시고 나머지도 마찬가지로요.")
- Decision:
  - The timeline strip along the bottom (RFC-0002 §4.2) is gone, and with it its click and drag; the toolbox's seek bar (and page bar, D-44/D-46) is the one. What only the strip showed moves onto the toolbox's line under its bar, at the right as the page count is: the time and the length, the volume (or "muted"), the speed when it is not 1x, and "A-B" / "A-" while a repeat is set (`rubraview_media_status`).
  - The status line (`I`) no longer repeats the name and the position, which the toolbox's line carries; it keeps the picture's size, the zoom and "shown reduced" (`rubraview_osd_format` with no name and no count).
  - The subtitle box still sits, unplaced, above where the strip was.
- Consequences: with the toolbox closed, the film's time is not on screen (the window's title still carries it). Measured on the Windows 11 VM: a paused film showed no strip at the bottom; the toolbox read `e_clip.mp4   00:10 / 00:10   vol 100%`, the status line `640 x 360 | 100%`.

## 2026-09-29: D-53 Help text copied, covers for large archives, a folder's summary

- Status: Accepted (owner 2026-09-29: "세개 다 추가." — the three offered after D-52)
- Decision:
  - The F1 help window's text is marked with a drag and copied (`Ctrl+C`, `Ctrl+A`), as the settings and information windows are; its rows are laid out on the cells they are drawn on.
  - An archive's cover in the picker is read through a mapping (its index where it lies, the first page's bytes only), streaming a solid 7z block past 24 MB; a first page with more than 64 MB decoded before it is left without a cover. This replaces D-35's timed reads into a buffer committed at the archive's whole size, which a multi-GB book never finished within 1.5 s or could not even commit.
  - The information window ends with "This folder": pictures, films, songs, archives (each with its size), subfolders, other files, and all files — listed once per folder in memory of its own. For a book: its folders inside and its pages' unpacked size.
- Consequences: measured on the Windows 11 VM: a drag across a help row copied `Ctrl+I                          Information`; `big.cb7` (1.25 GB, one block) and `big.cbz` (5 GB) got covers where they had none; `rbtest`'s summary counted 5 pictures, 1 film and 1 folder, as PowerShell does.

## 2026-09-29: D-52 Inside a book: thumbnails, entering one unread, and a drive that goes away

- Status: Accepted (owner 2026-09-29: "다음작업들 추천 순서대로 진행해 주세요" — the backlog left by D-47, in the order recommended)
- Decision:
  - Pages inside a book get thumbnails in the picker: the main thread reads the page (three a pass, never a page far inside a streamed 7z block) and hands a copy of its bytes to the thumbnail thread, which decodes it small. The queue owns those bytes and frees them however a request goes (`rubraview_thumbq_push_bytes`).
  - A right-click on an archive in the picker, or Shift+Enter, opens the book and keeps the picker at its top, to choose where to start; a plain tap still opens it for reading.
  - A mapped file whose drive goes away (a network drive, a card pulled out) no longer takes the viewer down: a vectored exception handler watching only the mapped ranges swaps a view that raised an in-page error for reserved memory at the same addresses and commits a zero page wherever it is read; the page fails and the viewer says "the archive is no longer there".
- Consequences: measured on the Windows 11 VM: thumbnails appeared for `big.cbz`'s pages; a right-click on `big.cb7` showed its Vol 1-3 without reading. The drive going away could not be made to happen there: a loopback share removed under an open archive (sessions closed) did not stop reads — the build before this survived it as well — so the guard is built and harmless but not measured.

## 2026-09-29: D-51 The file's information in a window of its own, its text marked and copied

- Status: Accepted (owner 2026-09-29: "지금 재생중인 파일의 용량/픽셀단위크기/코덱/EXIF/기타 자세한 정보를 보여주는 기능도 만들어 주세요. 있으면 잘 다듬어 주시고요. 나와있는 정보는 드래그해서 텍스트로 원하는 부분만 복사해 갈 수있어야 해요." — there was none; the `I` status line was all)
- Decision:
  - `Ctrl+I`, or File › Information, opens a window beside the viewer: the file (name, folder, position, size in bytes and units, modified, created) or the archive page (its entry, stored or deflated, and the archive: kind, size, pages); a picture (format, pixels and megapixels, pixel format, dpi, frames, colour profile, "reduced to … on screen") and its EXIF (camera, lens, taken, exposure, aperture, ISO, focal length and its 35 mm figure, exposure bias, flash, orientation in words, location in degrees-minutes-seconds, altitude, software, artist, copyright); a film or a song (length, picture size and frame rate, picture codec, decoded on the card or in software, sample rate and channels, bitrate — the file's when it says, else size over length —, the backend, every track with its codec, channels, language and title, and a song's tags).
  - It follows the page on screen, a page arriving late included.
  - Its text is a grid of rows, the values in a column of their own: a drag marks a stream of it, `Ctrl+C` copies what is marked (everything when nothing is), `Ctrl+A` marks all — the settings window's selection (D-45).
  - EXIF is read by the viewer itself (`rubraview_exif_read`: JPEG APP1, TIFF, PNG `eXIf`, WebP `EXIF`, "Exif\0\0" near the start for HEIF), every offset checked, a sub-IFD followed one level and never back; the picture's format by WIC without decoding it.
- Consequences: measured on the Windows 11 VM: a photo with EXIF written by Pillow showed every tag as written; a drag across its location copied exactly `37°33'59.4"N 126°58'40.8"E`; a film, a CBZ page of the 5 GB archive and a WAV each showed their sections; turning a page updated the window. Media Foundation's own bitrate is not read (its attribute GUIDs are not in MinGW's headers), so for it the bitrate is the size over the length, and says so.

## 2026-09-29: D-50 What filled the working arena has memory of its own; a low arena goes on in a new block

- Status: Accepted (owner 2026-09-29: "다음작업들 추천 순서대로 진행해 주세요" — the first recommended: the 64 MB working arena that is never reset)
- Decision:
  - VobSub `.sub` and PGS `.sup` files are mapped (like archives, D-47) and let go with the film; the cap goes from 192 MB to 1 GB. Read into the working arena, anything over about 60 MB could never load.
  - The picker builds each listing in one of two arenas of its own (32 MB each), taking turns: the idle one is emptied and filled, and becomes the shown one only when the change succeeds. What outlives a listing is copied out: undo entries, a favourite, a path being opened.
  - As a last guard, a working arena with under 16 MB left goes on in a new 64 MB block; the full one is kept (what is in it is in use). The renderer's texture structs are the heap's, recycled as before.
- Consequences: measured on the Windows 11 VM: an 84 MB `.sup` beside a 10 s film — paused at 5.08 s, the build before shows no subtitle, this one the second subtitle's yellow `(255, 240, 0)` (T081's colour). A 3 000-file folder entered and left 60 times: the build before lost its `..` tile (the working arena was full and the allocation failed without a word); this one's listings stayed whole. Pages (D-49) and archives (D-47) already had memory of their own.

## 2026-09-29: D-49 A far page in a streamed 7z block is read on a thread of its own; archive pages no longer fill the working arena

- Status: Accepted (owner 2026-09-29: "추천대로 진행 바랍니다" on the plan `docs/plans/archive/2026-09-29-far-jump-off-main.md`: the previous page stays on screen with how far the reading has got)
- Decision:
  - A page that needs more than 32 MB decoded first (`rubraview_page_source_read_cost`) is read by a reader thread; the page before it stays on screen with "reading page N… P %". The source is read under one lock; a new jump, or closing the book, calls the read off between 1 MB chunks (`rubraview_sz_cancel`) and waits for it, and the stream stays where it got to. The look-ahead, the GIF check, the tiles copy and the edit preview never start a far read.
  - Every archive page is read into memory of its own, freed once it is a texture (`page_read_owned`). It went into the 64 MB working arena, which is never given back: in a CB7 of 2.7 MB pages, every page from the 16th on came up blank (a compressed CBZ fails the same way, later).
- Consequences: measured on the Windows 11 VM with `rblarge\big.cb7` (1.25 GB, one block): the build before this was blank from page 16 on; now pages 1-36 all drawn. `End`: the page before stayed on screen with "reading page 450… 99 %", then page 450. `End` then `Home` at once: page 1 in 69 ms, the window answering, 154 MB of the viewer's own memory. A far page in such a book gets no GIF frame check (it would be read twice).

## 2026-09-29: D-48 Pages are scaled with Direct2D's high-quality cubic; Scaling filter is read

- Status: Accepted (owner 2026-09-29: "확대축소 품질개선")
- Decision: every page was drawn with Direct2D's plain cubic whatever Settings › Viewer › Scaling filter said (it was shown, never read). Plain cubic takes a small neighbourhood and no more, so a page shrunk to fit keeps a fraction of its detail and aliases. The setting is now read: `bicubic` (the default) and `lanczos3` draw with `D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC`, which filters before it shrinks and is the same cubic when it enlarges; `bilinear` and `nearest` do what they say; the pixel-art toggle still wins.
- Consequences: measured on the Windows 11 VM with a 4000x5600 test page (a fan of 2-px lines, 6-px screentone, circles, text) at fit (0.134x), against an exact Lanczos-3 reduction of the same page: plain cubic 10.1 dB (the lines broke into dots, the screentone into a false pattern), high-quality cubic 23.8 dB, by eye indistinguishable from the reference. `lanczos3` has no path of its own: at this measurement it would not be visibly better; if a difference is found later, a settled-view resample (D-38's Lanczos) is the way.

## 2026-09-29: D-47 Comics of several gigabytes: mapped, ZIP64, streamed solid blocks, a picker inside the book

- Status: Accepted (owner 2026-09-28: "cbz cb7 같은 압축파일 내 파일들을 만화처럼 볼 때 빠르게 파일탐색하고 할 수 있게 해줘요. 파일과 경로가 복잡한 수기가짜리 만화책을 봐도 잘 동작하게요", then "위의 추천한 작업들도 같이 해 줘요" on the plan `docs/plans/archive/2026-09-28-large-archives.md` and its recommended answers)
- Decision:
  - An archive is mapped read-only (`rubraview_pal_fs_map`), not read into the 64 MB working arena: before, a CBZ over about 60 MB did not open, each one opened kept its bytes, and nothing over 2 GB was read (`ftell`). The mapping is let go with the source (`source_close`); the file stays free to rename and delete.
  - ZIP64 is read: the end record and its locator, the `0x0001` extra field, 64-bit sizes and offsets — in the thumbnail thread's tail-only lookup too.
  - A solid 7z block over the page-cache budget (512 MB) is streamed instead of refused: one LZMA/LZMA2/stored decoder kept where the reader is, so turning forwards goes on from there and going back starts again; its window is capped at 1 GB. A far jump in such a block takes as long as decoding up to it (accepted by the owner).
  - Pages inside an archive are ordered folder by folder, each part natural, a level's loose pages before its subfolders (so a cover at the top stays first; Explorer would list the folders first).
  - With a book open, `O` opens the picker inside it at the page's own folder, on the page; its path reads `…/Big.cbz/제 1 권`, `..` climbs through the book's folders and out to the real folder. A tapped page is gone to; the bottom bar's file actions refuse inside a book; no thumbnails there yet.
- Consequences: measured on the Windows 11 VM: a 5.05 GB stored ZIP64 CBZ (1 821 pages in Hangul-named nested folders) opened at once, three page turns within 5 ms, the last page in 91 ms, the process's own memory 194 MB; the picker went to `제 10 권 › Ch 01 › p005.jpg` and the viewer showed page 1206 of 1821, as counted. A 1.25 GB single-block LZMA2 CB7 (450 pages) opened at once and turned forwards at once; the last page took about 8-12 s, during which the window does not answer. The build before this opened neither. Left for later (BACKLOGS): the far jump off the main thread, thumbnails inside a book, entering an archive that is not open, the working arena that other readers (VobSub, PGS) still fill and that is never reset.

## 2026-09-28: D-46 Sort by's orders named for what they do; the picker follows them; the page bar drags

- Status: Accepted (owner 2026-09-28: "정렬에 그냥 문자열 순, 윈도 탐색기식 파일이름 순(숫자는 묶어서), modification time, 파일크기 순서 추가해 줘", then "위에 제안한 것도 이어서 해줘" on dragging the page bar)
- Decision:
  - Settings › Files › Sort by offers, in this order: `text` (the name as plain text), `explorer` (Explorer's order, digits grouped: 2 before 10; the default), `modified`, `size`, `created`. These are the orders that were there as `lexical`, `natural`, `date`, `size`; a settings.ini holding an old word is read as its new one and written back with it (`CHOICE_RENAMES` in settings.c).
  - The picker (`O`) lists in the same order, folders first, instead of always by name.
  - The toolbox's page bar (D-44) can be held and dragged: the page under the pointer is shown, at most ten a second, and the one under it on release; in the detached toolbox window too.
  - Held, it stays a page bar over every page, a film or a song included; where the drag or the click ends decides the bar: on a film or a song it is that page's own seek bar again (owner, same day: "드래그가 끝난 자리나 버튼이 떼어진 자리가 동영상이거나 음악이면 각자 자기 타입의 동작으로"). Measured on the VM: a drag ended on `e_clip.mp4` (5 of 6) — the film played and the bar showed its time.
- Consequences: a choice word renamed later needs its own line in `CHOICE_RENAMES`. Measured on the Windows 11 VM the same day: a stored `natural` showed as `explorer` and was written back as `explorer`; the picker by size listed `rbtest` in the order of the file sizes; a drag along the bar turned 1 → 3 → 4 → 6 and stopped at 6 of 6.

## 2026-09-28: D-45 Sort by is read; the settings window's text can be marked and copied

- Status: Accepted (owner 2026-09-28: "정렬방식은 설정에서 바꿀수 있고. 그리고 설정의 텍스트는 블럭설정 또는 복사 가능하게 해줘")
- Decision:
  - Settings › Files › Sort by and Ascending order a folder's pages and a picked set (they were shown but not read; now `wired`). A fifth choice, `created`, goes last so the file's old values keep their meaning. Changing either opens the folder on screen again in the new order, at the same picture. An archive keeps its natural order.
  - The settings window's text is marked as a terminal marks it: a drag from a line that is only text (a heading, a note, live information, the title or message line), or Shift and a drag anywhere on the page — a plain click on a setting still changes it. `Ctrl+A` marks the page; `Ctrl+C` copies what is marked, or the focused line when nothing is (`rubraview_grid_selection_*`: a wide character whole, trailing spaces dropped, CRLF between rows).
- Consequences: what is copied is the text as drawn, sliders and brackets included. The page list on the left is not marked. Measured on the Windows 11 VM the same day: a drag across the General page copied exactly its rows (read back with `Get-Clipboard`); Sort by size put `a_photo.jpg` at 5 of 6 as the sizes say, descending at 2 of 6, natural again at 1 of 6.

## 2026-09-28: D-44 The toolbox's seek bar is a page bar for still pictures

- Status: Accepted (owner 2026-09-28: "정지화상 볼때 툴바에 동영상재생막대랑 같은 모양으로 이번 폴더나 압축파일 내에서 몇번째 이미지 보는지 진행막대", then "진행막대를 누르면 그 위치의 이미지를 현재 목록 또는 폴더에서 볼 수 있어야 해")
- Decision: with a still picture on screen and more than one page in the folder, archive or playlist, the toolbox strip's seek bar shows the page's place — (page) / (count) filled, so the last page fills it — and the line under it ends with `page / count`. A click on the bar goes to the page whose share of the bar it landed in (`rubraview_pagebar_fraction`, `rubraview_pagebar_page`), in the same order the pages are turned. The detached toolbox window does the same.
- Consequences: a film keeps its seek bar. Dragging along the page bar is not in this (a click jumps). Measured on the Windows 11 VM the same day: six pictures, 1 / 6 filled a sixth, a click at the right end gave 6 / 6 and at the middle 4 / 6, as the window title said.

## 2026-09-28: D-43 The reader's own favourites on the places bar

- Status: Accepted (owner 2026-09-28: "추천대로 진행", on a star in the path bar and a file of its own)
- Decision: a star after the path (☆, ★ when starred) and `Ctrl+D` put the folder on screen into the favourites or take it out. Favourites come first on the places bar, in the order they were added, set a little apart from the fixed places, and are kept in `favorites.ini` beside `history.ini` (portable or AppData, §3.17.2): one `[favorite-N]` section with a quoted `path` each, D-13's INI and TOML subset (`check-conf-format` samples it). At most 32; the file is written at each change.
- Consequences: the label is the folder's own name, so two favourites with the same name look alike (the lit one is where you are). Renaming or reordering favourites is not in this. Measured on the Windows 11 VM the same day: starred by `Ctrl+D`, kept across a restart, opened by a tap, removed by a tap on ★.

## 2026-09-28: D-42 The picker's places bar and typed path

- Status: Accepted (owner 2026-09-28: "메뉴에서 파일을 열고자 했을 때, 루브라뷰 있는 곳 상위 폴더는 열 수가 없었습니다 ... 운영체제별로 자주 쓰는 위치 ... 즐겨찾기 같은 곳에 넣을 수는 없나요", then "경로를 직접 입력하는 기능도 당연히 필요해요")
- Decision:
  - Every folder the picker lists is made absolute first (`rubraview_pal_fs_absolute`): it held `.` when the viewer had been started with nothing, and `.` has no parent by name, so the folders above the viewer's own could not be reached.
  - Under the path, a places bar always shows the PC page's entries (Home, Desktop, Documents, Downloads, Pictures, Videos, Music and the drives); the one on screen is lit. Only the ones that fit the window's width are shown; the rest are on the PC page.
  - `Ctrl+L`, or a tap on the path bar past its chips, turns the bar into a text box holding the folder on screen, all of it selected. Enter shows a folder or opens a file; quotes and spaces around the path go, a bare `C:` is its root, and a name without a root is taken from the folder on screen (`rubraview_picker_typed_path`). A path that is not there is said, and the box stays open to be put right.
  - An open text box takes every key before anything else: a resume offer still on screen took the box's Enter (found on the VM).
- Consequences: the grid starts 40 px lower. Favourites the reader adds themselves are not in this (they need a file of their own; asked of the owner). `~` and `%USERPROFILE%` are not expanded. Measured on the Windows 11 VM the same day: the bar, a lit Home, `..` typed from an archive's folder, a typed folder name, a wrong name reported with the box kept open, Backspace in the box.

## 2026-09-28: D-41 The picker reaches the whole machine through a PC page

- Status: Accepted (owner 2026-09-28: "탐색할 때 현재 실행 폴더만 보게 하지 말고 시스템 전체 다 볼 수 있게 탐색하도록 해 주세요"; read by the implementer as the in-app picker, which with nothing open started in `.`, the folder the viewer was run from, and stopped at a drive's root)
- Decision:
  - A "PC" page (`RUBRAVIEW_PICKER_PLACES`, `rubraview_pal_fs_list_places`) lists the usual folders that exist (Home, Desktop, Documents, Downloads, Pictures, Videos, Music — asked of Windows, since they can be moved), then every drive, as `C: <label>`, `E: Removable`, `F: CD/DVD`, `Z: Network`. On the host build it is the home folders and `/`.
  - `..` at a root (`C:`, `C:/`, `/`, `//server/share`) opens the PC page (`rubraview_picker_parent`); the breadcrumb always starts with a `PC` chip; with nothing open the picker starts on the PC page.
  - Nothing on the PC page reads a drive: only a fixed disk is asked for its label, and its tiles get no thumbnail, so an empty reader or a lost network drive cannot hold the picker or the thumbnail thread. The viewer sets `SEM_FAILCRITICALERRORS`, so opening an empty drive shows an empty folder rather than Windows' "no disk" box.
- Consequences: SPEC §15's "quick drive chips" are this page rather than chips in the header. A network share that is not mapped to a letter is not listed (typing a path is backlog). Measured on the Windows 11 VM the same day with a mouse: started with no file, `O` opened the PC page (seven folders, `C:`, `D:`, `E: CD/DVD`); `E:` opened with `..` first; `..` came back; `C:` listed the root; the `PC` chip came back from a folder three levels below `C:`. Not measured: an empty optical or card-reader drive and a lost network drive (the VM has neither).

## 2026-09-25: D-40 Zooming into a reduced page decodes the part on screen again, in tiles

- Status: Accepted (owner 2026-09-25: "타일 디코딩으로 확대 선명하게 해 주세요", after D-39 named tiled decoding as the next step)
- Decision:
  - When a page shown reduced (D-39) is magnified on screen — its texture drawn more than 5 % larger than its own pixels — the part in view (plus half a tile around, for a pan) is decoded again from the file in 512-pixel tiles at the coarsest level still as sharp as the screen (level L = one output pixel per 2^L picture pixels), and drawn over the reduced texture (`src/core/tiles.c`, `rubraview_tiles_*`).
  - The tiles are made on a thread of its own (`pal_tiles_win32.c`, the thumbnail thread's pattern, D-35): its own COM and WIC factory; the page's file read once; one band per tile row — the rows above are decoded to reach it either way — clipped, scaled and converted the way the page itself is (EXIF turn, colour profile, then clipper → Fant scaler → premultiplied BGRA; `rubraview_wic_region_pbgra`). Only the newest request counts; a failed tile is reported so it is not asked for again.
  - The main thread keeps up to 96 tile textures (about 96 MB), the least recently drawn going first, and asks only when the list of missing tiles changes. Tiles go when the page changes, when pages are unloaded (a lost device included) and at exit; none are drawn during a page fade.
- Consequences: an archive page is not tiled yet (it has no file for the thread to read). A turned (EXIF 5-8) picture's tiles go through an uncached rotator and are slower. Only level 0 could be seen on the VM: with the 128 MP budget a reduced texture is magnified only above 0.6x, where level 0 is chosen; coarser levels begin with pictures several times larger and rest on the host tests.

## 2026-09-25: D-39 Two pages share one height; a picture too large for the card is shown reduced

- Status: Accepted (owner 2026-09-25: "초고해상도 처리를 위한 폴백 등도 있어야 한다고 봐요 그리고 2개씩 보기에서 왼쪽에 저해상도 오른쪽에 고해상도 이렇게 있을때에도 저해상도가 작게 보이는게 아니라 지능적으로 크기 리사이즈해서 보여줘요")
- Decision:
  - Two-page view brings both pages to the taller one's height before the pair is fitted (`rubraview_compose_spread`), so a low-resolution scan beside a high-resolution one is the same size on screen. Actual size is the exception: there each page keeps its own pixels, centred, as before. Each draw command carries its own scale (the pixel grid uses it).
  - A page's texture is at most the device's largest bitmap side (`GetMaximumBitmapSize`) and 128 megapixels (512 MB); a bigger picture is decoded through WIC's Fant scaler to what fits (`rubraview_fit_within_limits`). When the device refuses even that, the size is halved and tried again, down to 1024 pixels. The page keeps the picture's own size for layout, zoom, crop and the status line ("shown reduced"), and its texture is stretched to it.
  - The adjust panel's preview of such a page reads the picture through the scaler at the window's size (`rubraview_pal_image_read_pixels_within`), and so does any page whose full-size copy cannot be allocated. Save a copy still works at full size or says it could not (T093).
- Consequences: a picture over 128 MP that the card could have held whole is now held reduced, so zooming in past the reduced size is softer than it was there; pictures the card refused now open at all. Region (tiled) decoding for deep zoom would be the next step. The budget is the implementer's pick. The VM's software renderer accepted a 20000x12000 bitmap, so the halving step after a refusal was not seen to run.

## 2026-09-25: D-38 Bicubic and Lanczos resizes go to the graphics card, with the CPU's own arithmetic

- Status: Accepted (owner 2026-09-25: "gpu 가속으로 확대 축소 더 빨리 하는거 고민하고 처리해 주세요. 테스트는 못하겠지만요")
- Decision: on-screen zoom already runs on the card (Direct2D); the CPU work was export's and batch's resizes. Those now go to a D3D11 compute path when `[display] gpu_resize` allows it: two shaders (horizontal into a float intermediate, then vertical) fed the CPU's own weight tables, `precise` and IEEE-strict so they add in the CPU's order; the output bands keep the intermediate under 32 MB. The shaders are compiled at run time by Windows' `d3dcompiler_47.dll` (the build host has no HLSL compiler). `on` (default): real cards only, for resizes of a megapixel or more; `always`: also Windows' software adapters (for testing); `off`: never. Any failure — no compiler, no card, a source over 256 MB, a device lost mid-way — falls back to the CPU. A batch run also resizes on every core (RV-067's pool, byte-identical).
- Consequences: measured on the VM through the Basic Render Driver: identical bytes to the CPU on six resizes and on a whole batch; the speed on a real card is not measured (no card here) — the expected gain is on enlargements, and upload and readback limit it on small pictures, hence the megapixel threshold. Gray and 16-bit pictures stay on the CPU.

## 2026-09-25: D-37 Bicubic and Lanczos resample in two passes; output may move by one level

- Status: Accepted (owner 2026-09-25: "남은 백로그도 다 처리 바랍니다", which included the separable resampler left open by D-32 because it changes output)
- Decision: bicubic and Lanczos-3 filter source rows horizontally once (per 128-column block, a stack cache of float rows) and sum them vertically; when the image shrinks vertically by taps - 1 or more (3 for bicubic, 5 for Lanczos), the previous 2-D sum is used instead, being cheaper there. The intermediate stays float.
- Consequences: output may differ from 0.0.17's by one level in a few bytes (measured: at most 1, in at most 0.003 % of bytes); bilinear and nearest are unchanged. Enlarging is 3-13x faster, moderate shrinking 1.2-1.9x, large shrinking unchanged (`docs/benchmark/results/2026-09-25-resample-two-pass.md`). The previous implementation is kept as `tools/resample_reference.c` for `tools/resample_compare.c`.

## 2026-09-25: D-36 Dropped virtual files are copied to a temporary folder and opened from there

- Status: Accepted (implementer, carrying out RFC-0001 §3.19.2 / RV-073, which already called for an OLE `IDropTarget` taking drops from browsers and archive managers)
- Decision: the main window registers an OLE drop target (falling back to `DragAcceptFiles` when OLE cannot be had). CF_HDROP gives paths as before. A drop that offers only virtual files (FileGroupDescriptorW + FileContents) has each file written to `%TEMP%\rubraview-drop-<pid>\<n>\<name>`, the name cleaned by `rubraview_path_safe_name`, at most 16 files and 1 GB each, and the drop opens those copies. The folder is this process's and is removed when the window is destroyed. The effect offered back is copy (or link), never move.
- Consequences: a dropped picture is a copy — renaming or deleting it from the viewer acts on the temporary copy, not on anything in the source program. Links and plain text are refused (no download).

## 2026-09-25: D-35 Thumbnails are made on a thread of their own; archives too, within a time limit

- Status: Accepted (owner 2026-09-25: "썸네일은 다 읽고 파일 목록 보여주는게 아니라 동적으로, 일단 파일 목록 보여주고 입력 처리하면서 백그라운드로 동적으로 될 떄마다 추가하는 형식으로 항목에 표시하게 해줘요" and "압축파일도 썸네일 보여주게 해 주세요. 다만 제한시간 걸고 읽는 속도나 시간이 오래 걸릴 것 같으면 포기하는 식으로.")
- Decision: D-34's thumbnails move off the main thread. The list shows at once; the main thread only asks for the tiles on screen and turns finished pictures into textures, a result waking the loop. One worker thread (`src/pal/win32/pal_thumbs_win32.c`, below normal priority) owns its COM apartment, WIC factory and scratch arena and does the shell calls, folder listings and archive reading. Requests are taken newest first (`src/core/thumbq.c`), so after a scroll the tiles now on screen come first; a new listing is a new generation and late results are dropped. Archives: a ZIP (CBZ) is read in pieces — the directory at its end, then the first page's entry — into a buffer of the file's size, a megabyte at a time, and given up as soon as the rest could not be read within 1.5 s at the speed seen so far (`rubraview_read_budget_ok`); an entry over 24 MB, a file over 2 GB, or a 7z/CB7 over 24 MB (solid: its first page may need all of it) is not tried. The page is decoded small by WIC from memory.
- Consequences: supersedes D-34's "archives keep the plain tile" and "two per pass on the main thread". No memory-mapping: a mapped file on a network drive that goes away would fault inside the viewer; explicit reads fail instead.

## 2026-09-25: D-34 The picker's tiles show the item's picture, soft, with an outlined name

- Status: Accepted (owner 2026-09-25: "파일/폴더 선택할 때 썸네일이 박스 안에 그려지면 좋겠네요. 글자는 서로 다른 외곽선과 내부 색으로 표시하여 그림 위에서도 잘 보이게 하고, 썸네일은 선명하게가 아니라 약간 흐릿하게 처리하고, 폴더도 썸네일 보이게요.")
- Decision: each picker tile shows the picture Windows' shell has for the item (photos and films alike), cut to the tile's shape, made small (96 px wide) and stretched back, box-blurred by one pixel and darkened to 78 %; the name is drawn in a light cream with a black outline. A folder shows its first picture in natural order, or its first film when it holds none — its own files only, not its subfolders. Thumbnails are made two per pass of the loop, for the tiles on screen only, in a scratch arena emptied after each, and given back when the picker closes.
- Consequences: archives keep the plain tile (their first page would mean reading them whole). A file the shell has no thumbnail for keeps the plain tile. The shell's parser refuses '/' as a separator, which the listings use — `shell_thumbnail_bgra` turns it into a backslash (this also mends the shell cover of a sound file opened from a listing). Host-tested in `src/core/thumb.c` (T089).

## 2026-09-25: D-33 Text subtitles in a box the reader moves and sizes; the Sub tile toggles and chooses

- Status: Accepted (owner 2026-09-25: "자막 출력 부분을 떠다니는 반투명 창처럼 하면 좋을 것 같네요. 터치하면 창 외곽선이 굵게 보이고, 그 상태로 오른쪽 상단 위에 S(설정) M(이동) R(리사이즈) X(종료) 버튼이 뜨고, 이동이나 리사이즈는 버튼 위에서 드래그하게요. 툴박스에 sub 버튼이 있어서 그거 누르면 자막이 꺼지고 켜지고, 더블클릭이나 프레스 홀드 하면 여러 자막 중 원하는 언어 자막 열 수 있게 하고요.")
- Decision: text subtitles are drawn in a translucent box inside the viewer's window (not an OS window: it must sit over the film in fullscreen). A tap selects it — thick edge, S M R X above its top-right corner, answering before the rest of the chrome; a tap elsewhere deselects and does nothing else. M dragged moves it inside the window; R dragged holds the bottom-left corner and sets the width and the height, and the height *is* the subtitle size (`video.subtitle_size` is written, so the settings page and the box never disagree). S opens Settings › Video; X turns subtitles off. The box's shade is `video.subtitle_background` (0-100 %, default 35). An empty box draws nothing and takes no taps. Its place is kept in `layout.ini` `[subtitle_box]` as fractions of the window. The toolbox's Sub tile is `toggle_subtitles`: a tap turns subtitles off and back on to the track last shown; a second tap within 0.35 s or a press held 0.5 s opens a list (Off, then each track) above the tile — so this one tile acts on release. The menu's Subtitles gains On/off and Choose; `C` still cycles.
- Consequences (implementer's choices the owner can overrule): DVD and Blu-ray picture subtitles stay where the disc put them (D-22, D-27) and obey on/off; the list is a small popup of its own rather than a submenu. Logic is host-tested in `src/core/subbox.c` (T088). The window declines Windows' touch press-and-hold and flicks (`WM_TABLET_QUERYSYSTEMGESTURESTATUS`), so a finger's hold arrives as a held left press.

## 2026-09-25: D-32 proven_c_lib is used for what it already solves; u8str_t stays

- Status: Accepted (owner 2026-09-25: "rubraview의 코드들이 proven c lib 의 규약이나 방식을 쓰고 proven을 적극적으로 활용해서 작성되었는지 다시 한번 잘 검토해서 수정해 주세요. 안정적이고 퍼포먼스를 잘 살릴 수 있게요.")
- Decision: where proven already answers a problem the viewer solved by hand, proven's answer is used — checked size arithmetic (`PROVEN_CKD_MUL`, through `rubraview_arena_alloc_array`), number parsing (`proven_parse_double_ascii`, `proven_scan_i64`, through `number.h`), sorting (`proven_array_sort`, introsort). String comparisons are one set in `core.h` instead of a dozen private copies. Kept on purpose: `u8str_t` stays rubraview's own char-typed view (proven's is `{const unsigned char *ptr; size}`; renaming thousands of `.len` buys nothing at run time) and `rubraview_u8_view()` hands a view to proven; the PCM ring stays (single producer, single consumer, atomics — `proven_ring` has no thread safety); decoder threads keep `malloc` (LESSONS 2026-09-11: a decoding thread never touches the app arena); `snprintf` into fixed UI buffers stays.
- Consequences: three proven sources (`float_parse`, `float_decimal`, `scan`) join the build; on the host they are compiled as objects without `-pedantic` because `float_decimal.c` uses `unsigned __int128`, and the vendored sources are untouched. Every sort order is total now (ties go to the natural name, the name's bytes, then the listing). Found and fixed on the way: `rubraview_ini_get_int` overflowed on a long value, `nan`/`inf` were accepted as settings, two actions read a number past their view, `rubraview_pixbuf_create` multiplied a width in `int32_t` unchecked. Bicubic and Lanczos compute column weights once (byte-identical, 1.4-2.4x faster). Not done: a separable two-pass resampler would be faster still but changes output by rounding.

## 2026-09-24: D-31 The mini player is a window of its own, and drives whichever track is sounding

- Status: Accepted (owner 2026-09-24, RV-081's second half)
- Decision: `Shift+P` opens a small window (320x80 of client, on top, its own renderer and event pump — the F1 help window's shape) showing the cover, the track, who made it, the elapsed time and a strip, with three buttons: back a track, play or pause, on a track. It speaks to the background music when there is any and to the page's own track otherwise, so the reader never has to ask which one a button will move.
- Consequences: the cover is decoded a second time for that window, because a texture belongs to the renderer that draws it. Play or pause through the mini player counts as the listener's own pause (D-30), so it outranks the arbiter. The outer buttons move to the neighbouring *music* page in the folder: with the music on the page the viewer turns to it, and with it in the background the reader stays where they are while the music changes. With nothing playing the window says so rather than leaving the last track's place on the strip.

## 2026-09-24: D-30 Music outlives its page, and an arbiter says who gets the speakers

- Status: Accepted (owner 2026-09-24, RV-081's first half)
- Decision: a track that is still playing is not closed when its page leaves — the same player is handed to a background slot and goes on (§3.14.6). Coming back to its page hands it straight back, at the moment it had reached; nothing is opened twice. When a page with sound of its own is opened the music stands aside, and it comes back when that page ends or goes. The deciding is a state machine in `src/core/music.c` (`rubraview_bgm_event`) and is tested on the host.
- Consequences: **the listener's own pause outranks the arbiter** — music stopped by hand does not come back to life because a film ended, which is what the state machine remembers and what its test pins down. The hand-over lives inside `media_close`, so no path that closes a player can forget it. `Space` with no player on the page is the background music's. `audio.bgm_pause_on_video` is a live setting; with it off the two play together. A track handed to the background does not get gapless or a crossfade — a transition belongs to the page that is being read.

## 2026-09-24: D-29 The next track is opened early, and the two overlap on an equal-power curve

- Status: Accepted (owner 2026-09-24: "E도 진행해 주세요", RV-075 being the gapless and crossfade part of it)
- Decision: while a track plays, the next page is opened as a second player — two seconds before it is wanted, plus the crossfade — and takes over at the end without anything being opened at that moment. The overlap uses `cos`/`sin` of the same quarter turn rather than a straight line, because two sounds at half amplitude are not half as loud together and a linear fade dips audibly in the middle. The deciding is a pure function (`rubraview_track_plan`, `src/core/music.c`) and is tested on the host; the viewer only carries it out.
- Consequences: two players are alive at once, which needs a level per player — `rubraview_pal_media_set_gain`, applied where the WASAPI output fills the device buffer. The process-wide volume of D-15 is untouched. "The next track" is the next *page*, and only when it is a music file: a picture or a film is never slid into. A crossfade is never more than half of the track it is leaving, so a short one is still heard by itself. A file that does not say how long it is gets no transition at all, since one can only be timed against a known end. `audio.gapless` and `audio.crossfade_seconds` are now live settings.

## 2026-09-24: D-28 The A-B points are named by key and by number, and the two cross over

- Status: Accepted (owner 2026-09-24, relayed: "A B 반복을 수동으로 시간을 입력할 수 있으면 좋겠네요 ... 서로 교차해서 지정할 수 있게요")
- Decision: `[` and `]` keep setting A and B where the playhead is. `Shift+\` opens a box holding both points as text in the timeline's own spelling, and inside it `[` and `]` stamp the playhead into the field in hand while the keyboard types over it. `Enter` keeps what is written, `Esc` leaves the points as they were, `\` empties both fields, `Tab` swaps. So neither way of naming a moment is the primary one: a tapped point can be corrected to the millisecond, and a typed point can be re-tapped.
- Consequences: reading a time is core and tested (`rubraview_parse_timecode`, `test_playback`) — it accepts `83`, `1:23`, `1:23.5` and `1:02:03.500`, and refuses anything else rather than half-reading it, because a field is either a time or it is not. A field left empty unsets that point. While the box is open every other key is swallowed, the way the rename box swallows them. The box takes only digits, `:`, `.` and `,`.

## 2026-09-24: D-27 Blu-ray picture subtitles are read here too

- Status: Accepted (owner 2026-09-24: "D 구현 바랍니다", D being Blu-ray `.sup` subtitles)
- Decision: PGS (`movie.sup` beside the film) is supported the way VobSub is (D-22): `src/core/pgs.c` walks the segments, notes when each display set is shown and where it begins, and decodes one picture at a time — the palette from Y'CbCr, the picture from its run-length coding. No FFmpeg and no decoder, so it works with the Windows backend alone. A `.sup` appears among the subtitle tracks (its kind reads `sup`) and is chosen like any other; `Z`/`X` move it in time like text.
- Consequences: only the index of times and offsets is held, because a feature film's subtitles are hundreds of megabytes of pictures. A display set that only sends a new palette is a step of a fade and neither starts nor ends a subtitle. A set that composes two objects is drawn as its first one, and a composition that refers to a picture an earlier set sent is not drawn — both are written down in T081 rather than guessed at. A damaged subtitle costs that subtitle, not the file.

## 2026-09-24: D-26 FFmpeg is pinned to a release, and that release is 9.0

- Status: Accepted (owner 2026-09-24, after asking what to use: "9.0으로 올리고 0.0.17로 릴리즈 바랍니다"; the question before it was whether master would be better)
- Decision: the vendored headers follow the newest FFmpeg **release** — 9.0.2 today — and never `master`. The viewer reads FFmpeg's structures by the layout its headers describe and only checks the major version at run time, so a build whose major matches but whose layout has moved would be read wrongly. A release branch does not move that way; master does, daily.
- Consequences: the DLLs to fetch are now `avcodec-63`, `avformat-63`, `avutil-61`, `swscale-10`, `swresample-7`, and every place that names them was changed together (both readmes, the settings window's help, the vendored notes). A reader who already had 8.1's DLLs has to fetch 9.0's; the old ones are refused rather than misread. The next major will be the same small piece of work: swap the headers, change the names in those four places, measure on the VM.

## 2026-09-23: D-25 GPU decoding is on by default, and a file's languages are separate tracks

- Status: Accepted (owner 2026-09-23: "기본값 on 으로 바꾸고 릴리즈 바랍니다", and "smi나 srt 등의 다른 자막들도 멀티 언어인 경우가 있습니다 ... 선택한 언어 자막만 잘 보여줄 수 있게")
- Decision:
  - `[video] hardware_decode` ships `on`, which D-19 left to be decided once a real card had been measured. T065 measured two: AMD Radeon 196 pictures a second at 4K and Intel UHD 730 43, against 16-21 in software, the picture right on both. `always` stays as a diagnostic and the settings window now says so in as many words ("for testing only").
  - A subtitle file that holds several languages gives one track per language, as a DVD index already does. For SAMI that is its classes; the track is named after the class, and only that language's captions are shown.
- Consequences: the SAMI reader was wrong before this, not merely limited — it ended every caption at the next caption of any language, so a two-language file showed nothing at all. `rubraview_subtitle_languages` and the track's `shown_language` are the core of it, covered by `test_subtitle`.

## 2026-09-23: D-24 The help is a window of its own, and the keys in it are generated

- Status: Accepted (owner 2026-09-23: "모달리스 창으로 F1 도움말 넣어주세요 도움말의 가장 중요한건 단축키입니다", and "readme 에 단축키맵 항목 ... 한국어판 영어판 두개")
- Decision:
  - `F1` opens a help window that belongs to the viewer but does not stop it: the reader can try a key while the list is on screen. `F1` or `Esc` closes it, the wheel and the paging keys scroll it.
  - What it lists is built at run time from the keymap in force (`src/core/help.c`), not written by hand, so a key rebound on the settings window's Keys page shows its new binding. An action is named the way the menu or the toolbox names it; one with no such name is spelled out from its id.
  - `F1` stops being a second key for the menu box, which keeps `Tab`.
  - The same table goes into `README.md` and `README.ko.md` under "Keyboard shortcuts", generated by `scripts/check-actions.py --write` from the same keymap, with Korean wording kept beside the English in that script.
- Consequences: the help has no prose beyond two lines — the keys are the help (owner). `check-actions.py` now fails when a bound action has no description, in either language, which keeps the tables honest.

## 2026-09-23: D-23 Picking several files by tapping, and renaming the whole name

- Status: Accepted (owner 2026-09-23, six requests and four answers: modes stay on until turned off, a new extension is typed, the picked files can be renamed by extension / opened / recycled / moved / copied / sent to a new playlist, and changing an extension is not asked about)
- Decision:
  - The picker has three modes (`rubraview_picker_mode_t`): a tap opens, a tap picks one, or two taps invert a range. A mode stays on until its button is pressed again, because the viewer is used over Remote Desktop where holding Ctrl or Shift is awkward. A range inverts — what was picked inside it is unpicked.
  - Folders, `..` included, are opened, never picked.
  - `..` is the picker's first entry wherever there is a parent, so going up needs no keyboard.
  - The rename box holds the whole name; the extension may be changed and nothing is asked. The box draws a blinking caret.
  - One typed extension can be given to every picked file at once, each rename its own undo entry.
  - A picked set can be sent to a new playlist (`PlaylistNNNN.m3u8` beside the files, then opened — the owner preferred this to opening them loose), to the recycle bin (a second press confirms), or moved or copied to one of the numbered folders, chosen by pressing 1-9 after the button. Each file is its own undo entry.
- Consequences: the action bar is two rows and nine buttons. The picker now draws the OSD and the text box itself, having covered both. Two faults surfaced while measuring: the config files were found by name alone rather than beside the executable (so the numbered folders never worked at all), and a number key reached §3.18.3 while the picker was open.

## 2026-09-23: D-22 DVD picture subtitles are read here, not by a decoder

- Status: Accepted (owner 2026-09-23: "dvd그림자막도 지원하게 해 주세요", after asking which subtitle formats work)
- Decision: VobSub (`movie.idx` + `movie.sub`) is supported: the index gives the palette, the frame size, the languages and each subtitle's time and position in the `.sub`; the subpicture is demuxed out of the MPEG program stream and its run-length picture decoded in `src/core/vobsub.c` — no FFmpeg, no decoder, so it works with the Windows backend alone. A `.idx` appears among the subtitle tracks and is chosen like any other.
- Consequences: only the index is held; a picture is decoded when it is shown and uploaded as one small texture, because a feature film's subpictures would be hundreds of megabytes at once. The first language in the index is used (choosing among the languages inside one `.idx` is backlog). Blu-ray `.sup` (PGS) is a different format and is not read. A subtitle whose bytes are damaged is skipped, not the file.

## 2026-09-23: D-21 A film starts on the file's first sound track

- Status: Accepted (owner 2026-09-23, on the open question of which sound track opens when no language is preferred: "그냥 트랙 순서로 한다면?")
- Decision: with no preference, the sound track the file lists first plays, and it is #1 in the track list. The system's language does not count.
- Consequences: Media Foundation does not expose the file's order (its MP4 source numbered two_audio.mp4 kor, eng, video, identifiers included), so the viewer takes the stream Media Foundation selects by itself — which is the file's first sound track — and lists it first; the others follow in the reader's order. FFmpeg takes the first decodable sound stream in file order instead of `av_find_best_stream`.

## 2026-09-22: D-20 The toolbox becomes a strip; both boxes get a pin

- Status: Accepted (owner 2026-09-22: "박스의 왼쪽은 드래그로 ... 클릭하여 그 내부 박스를 열고 고정 ... 오른쪽은 호버링만 해도 창이 뜨는", "도구 박스는 가로로 긴 타입 ... 맨 위에 재생바 그 밑에 파일명 그 밑에 버튼들 ... 메뉴 버튼의 절반 길이, 면적은 1/4 ... 아이콘으로", "두 박스에는 각각 pin 기능 ... 왼쪽위에 핀 모양 아이콘이 작게", "ffmpeg를 어떻게 넣어야 하는지 ... 도움말을 설정화면에")
- Decision:
  - Anchor: the left half drags, and a click opens and pins; the right half opens on hover and nothing more. An opening box stays inside the window.
  - The toolbox is a strip (RFC-0002 §6.3): pin + seek bar, the file's name (or the hovered button's caption), then 32 px icon buttons, eight a row. Video and music start previous, next, −5 s, +5 s, play/pause, stop. Up to 24 buttons a profile.
  - Each box has a pin; pinned, it stays open when the pointer leaves. Amended the same day (owner: "팝업창이 뜰 때만 원래의 2x1 크기의 플로팅 박스 왼쪽 또는 오른쪽에 핀 아이콘이 생기는 쪽이 더 좋은 것 같아요. 팝업창이 사라지면 핀 아이콘도 사라지고"): the pin is not a row in the box but a third anchor-sized square beside the anchor — right of it, left when the window has no room — shown only while the box is open. The menu box has no header row; the toolbox's seek bar takes its top row alone.
  - Settings › Video ends with "Adding FFmpeg (optional)": DLLs, not the exe; the five names; beside rubraview.exe; version 8.1; BtbN's `ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip`. The settings document gains `note "text"`, a full-width help line.
- Consequences: "창 밖으로 나가면 ... 이전 위치로 복원" is read as "the pointer leaving an unpinned box folds it back to its anchor" (the implementer's reading). The icons are Segoe MDL2 Assets, with the old short captions where the font is missing; the icon choices, the eight-per-row width and the 9.x warning are the implementer's picks. BtbN's newest builds are 9.0 and master, which this build refuses, hence the exact file name.

## 2026-10-10: D-87 How a picture is printed is chosen in a panel before the system's dialog

- Status: Accepted (owner 2026-10-10: "인쇄 옵션을 인쇄시 고르게 하여 사용자가 회전 및 배율과 채우기 옵션을 다양하게 설정 가능하게 할것.").
- Decision:
  - `Ctrl+P` and Explorer's Print... open a panel of the viewer's own (the fourth beside Adjust, Export and Batch), not the system's dialog at once: Turn (auto / none / 90° right / 180° / 90° left), Size (fit / fill / stretch / actual size at 96 pixels an inch), Scale 10-400 % of that size, Place (centre, sides, corners), Margin 0-50 mm, 1 / 2 / 4 / 6 / 9 pictures a sheet. Its button leads to `PrintDlgExW` as before, where the printer, paper and copies stay.
  - The choices are settings (`print.*`, shown under Settings > Files > Printing), so they are kept and the next print starts from the last. The defaults print as D-86 did.
  - The arithmetic is the core's and host-tested: `rubraview_print_cell` (the sheet less the margin, cut into cells, the longer side taking the longer row) and `rubraview_print_place` (turn, size, scale, place; what would pass the cell is cut from the picture as a source rectangle, so nothing is drawn outside the cell). The Windows side turns the pixels (`turn_pixels`) and hands `StretchDIBits` the rows from the first printed one on, so a bitmap's row numbering is never in question.
- Alternatives: a page added to the system's dialog (`lphPropertyPages`) — a Win32 dialog template beside a program that draws everything itself, and not shown by every form of the system's dialog; options only in Settings — not "when printing".
- Consequences: the implementer's picks, not the owner's words: place, margin and pictures a sheet beside the three asked for; "actual size" as 96 pixels an inch (a file's own resolution is not read); the panel's choices step on a click, as the other panels' do. A page inside an archive is still not printed.

## 2026-10-10: D-88 A page inside an archive is deleted, renamed or saved by writing the archive again beside itself

- Status: Accepted (owner 2026-10-10, on the plan `2026-10-10-rv090-archive-edit`: "압축파일편집 시작. 휴지통에 넣게 하고 암호파일 거절하게 해서."; R149).
- Decision:
  - **What**: on a page inside an archive, `Delete` / `Shift+Delete` (asks `Y / N` — there is no bin inside an archive and no undo), `F2` (the page's name, in its folder there), and in the adjust panel "Save a copy" (a new entry `name_edit.ext` beside the page) and "Save over the page" (the entry replaced; another export format changes its extension). The scope question was not answered and was taken as recommended: all of them.
  - **Which way** (`rubraview_arcedit_route`): FultaArc's `fulta_arc_editable` says in place — a ZIP, a 7z with one file a folder — and the book keeps its format and name, untouched entries copied packed. Anything else (solid 7z, RAR, ALZ, EGG, a split set) is asked once per book and session, `Z` ZIP / `7` 7z, and written again whole; a comic's extension stays a comic's (`.cbr` -> `.cbz` / `.cb7`), a set's volume mark goes (`x.part1.rar` -> `x.zip`). An archive with any encrypted entry is refused, with its password or without.
  - **How** (`arcedit.c`, `rubraview_arcedit_run`, on a thread of its own): a second FultaArc handle on the file (the viewer's own keeps reading), the edit through `fulta_arc_edit_*`, written to `<archive>.rvnew` with `fulta_arc_edit_write_file`; then the new file is opened again and compared — the same files by name and size, checksums where both give one, the new bytes read back — and only then handed over. The main thread closes the book (Windows replaces nothing that is mapped), renames the new file over the old one (in place) or gives it its new name and sends every volume of the old one to the Recycle Bin (converted; a name already taken by another file becomes `name-1.ext`), and opens the book on the page. `Esc` stops the writing; a quit stops it too. While it runs no action but quit is taken and nothing is opened.
  - A converted archive stores Unicode names, so it takes each name as the viewer shows it (a ZIP's code-page names are read by the viewer, not by FultaArc); an in-place edit leaves stored names alone.
  - New PAL calls: `rubraview_pal_fs_replace` (`MoveFileExW` with replace) and `rubraview_pal_fs_free_bytes` (a 7z target needs about twice the unpacked size beside it: FultaArc spills every entry there first).
- Alternatives: writing in place inside the file (a failure half-way loses the book); deleting the converted original outright (the first wording of R149; the owner chose the bin); taking the password off an encrypted archive by writing it open (refused by the owner).
- Consequences: the implementer's picks, not the owner's words: level 1 for what is packed again (pictures do not pack further); `Shift+Delete` asks the same question as `Delete`; the last page of a book is not deleted; "Save over the page" and "Save a copy" both, because a loose file has only the copy. Found in FultaArc `4fb7c06` and worked round here, reported to it: a reader that says its file is 0 bytes long makes the ZIP writer free a buffer twice (the reader now says "unknown" for an empty file). Known and left: FultaArc writes a converted 7z as one solid run, so the next edit of that book converts it again (no question, but everything is packed again) — a ZIP is edited in place from then on. Undo does not reach into archives.

## 2026-10-10: D-89 What an archive becomes is chosen in a panel: format, method, level; an in-place edit can be taken back; archive pages print

- Status: Accepted (owner 2026-10-10: "7z 로 변환할 때 압축방식과 압축률 결정할 수 있는 화면이 있으면 좋겠네요 zip도 마찬가지", and of what 0.0.44 left undone: "안한 것도 같이 진행바람").
- Decision:
  - D-88's question "Z / 7 / Esc" is a panel (the fifth): Becomes (ZIP / 7z), Method (packed or stored), Level 1-9, a Write button (`Enter`). `Z` and `7` still pick the format. Closing it any way but by its button — `Esc`, a click outside, any other action — leaves the book. The choices are settings (`archive.convert_format`, `convert_method`, `convert_level`; Settings > Files), defaults ZIP, packed, 1 — what 0.0.44 did. The method and level also pack what an in-place edit writes anew.
  - The methods are the ones FultaArc writes: Store or Deflate in a ZIP, Copy or LZMA in a 7z (`fulta_arc_write_options_t.level`, 0 = stored). `rubraview_arcedit_job_t.level` carries it.
  - Undo: an in-place edit moves the old file to `<archive>.rvold` beside the book instead of replacing it; `Ctrl+Z` in that book puts it back. One step; the kept file is deleted at the next archive edit and when the program ends. A converted book is not undone (its original is in the Recycle Bin).
  - A page inside an archive is printed: laid in the temporary folder as a file for the print's duration, then removed.
- Alternatives: more methods (LZMA2, BZip2, PPMd, Deflate64) — FultaArc does not write them; undo by restoring from the Recycle Bin — Windows gives a program no way to (see `rubraview_pal_fs_restore_last_recycled`); keeping the old archive in the temporary folder — a copy across volumes for every edit of a large book.
- Consequences: while the kept file exists the book takes its size twice on disk; a program ended by force leaves the `.rvold` file (overwritten by the next edit of that book). The book the question is about is remembered, so an answer after another book was opened does nothing.

## 2026-10-11: D-90 An installer: an MSI made with rubrapack, the program registering itself

- Status: Accepted (owner 2026-10-11: "msi 또는 msix 로 설치 패키지도 만들어 주세요", after finding that Windows 11's menu needs the two files beside the program and an administrator). It adds to D-86, whose "no installer" it ends; the zip and the single executable stay.
- Decision:
  - `rubraview-v<version>.msi`, built by `scripts/package.sh` with rubrapack (the owner's tool; a released binary named by `RUBRAPACK` or on the PATH) from `resources/distribution/rubraview.toml` and the folder the zip is made of. Per machine, `Program Files\Rubraview`, a Start-menu shortcut, the folder page, English and Korean dialogs, "launch" on the last page. One upgrade code for good; a newer version replaces an older one, an older one is refused.
  - The registration is the program's own: the installer runs `rubraview.exe --register-shell --all-users --setup` after the files are in (and at repair), `--unregister-shell --all-users --setup` at removal. No `[menu.*]` or `[assoc.*]` table — two packages would answer for one menu. Settings > Explorer changes it afterwards as before.
  - `--setup` (`rubraview_shell_setup_exit`): an installer takes any exit code but 0 as failure and puts the files back, so a registration done without Windows 11's menu (3, 4) ends with 0, and a removal always does.
  - MSI, not MSIX: an MSIX of the program must be signed with a certificate whose subject is its publisher, and there is none. The menu's own small package stays unsigned, which Windows takes from an elevated installation.
- Consequences: an upgrade registers every extension again — what was switched off in Settings > Explorer for every user comes back (register again from there). What a user registered "for this user" is in that user's registry and is not removed with the program. The installer is not signed: SmartScreen says so. Without rubrapack `package.sh` makes the zip and the executable and says the `.msi` was not made. VM 2026-10-11 (T140): silent install, repair, upgrade 0.0.46 to 0.0.47, an older one refused (1603), removal leaving no folder, shortcut, package, key or verb; "Rubraview" in Windows 11's menu on a picture right after the install; the first dialog page in Korean. Not measured: the dialogs clicked through to the end, another user's sign-in, a Windows without the menu package.

## 2026-10-11: D-91 The reading order is part of the layout

- Status: Accepted (owner 2026-10-11: "레이아웃에 duel-r2l, book-r2l 모드 각자 duel과 book 뒤에 추가 ... comic 도 마찬가지 ... r2l 보다 좋은 접미어가 있으면 그걸 써 주세요", then "방향 따로 설정하는 아이콘 ... 위의 레이아웃 모드에 합치고 기존 설정은 없애주세요").
- Decision: `viewer.layout` has eight words — `single | dual | dual-rtl | book | book-rtl | webtoon | comic | comic-rtl` — and that order is the `B` round, the menu's and the settings choice's (`rubraview_layout_choice_t`; the engine keeps its five layouts and a direction, which the choice sets together). `rtl` is the suffix: it is what CSS, Unicode and ComicInfo's "RightToLeft" call it. Comic right to left shows a wide scan's right half first; clicks and swipes turn the other way in the three, as the order did. `toggle_reading_order`, its key `M`, its tile and its menu item are removed.
- Consequences: a settings.ini of 0.0.45 keeps its layout (the words are stored, not numbers) and loses a right-to-left order that was never stored. A keymap.ini or boxes.conf that names `toggle_reading_order` names an action that does nothing. One page and the webtoon strip have no right-to-left form. A ComicInfo `YesAndRightToLeft` still sets book and right to left for that book without changing the setting.

## 2026-10-11: D-92 The subtitle box holds its subtitle; its place and size are percents of the window

- Status: Accepted (owner 2026-10-11: "자막의 길이나 행이 많아져서 세로 높이가 늘어날 경우, 자막을 둘러싼 박스의 크기도 그에 맞게 늘어나서 자막 전체를 박스 안에 들어가게 ... 박스의 크기와 위치를 창 크기에 대한 퍼센트(박스의 중앙값 점이 창 전체의 몇퍼센트 위치에 있나)로 정할 수 있게 해서(그리고 추가로 왼쪽/가운데/오른쪽과 위/중간/가운데로 정렬로 위치 지정), 자막의 글꼴 크기가 자동조절되어서 박스안에 다 들어가게도"). It changes D-33, whose box was two lines tall whatever it held: a third line, or a line long enough to wrap, was drawn outside the pane.
- Decision:
  - `rubraview_subbox_layout` (pure, in `subbox.c`) lays the box out from a place (`video.subtitle_x`, `subtitle_y`: a point of the window in percents; `subtitle_align` left / center / right and `subtitle_valign` top / middle / bottom: which point of the box sits there, and how the text is aligned in it; `subtitle_width`, `subtitle_height`: percents) and the text's measured size (`rubraview_pal_render_measure_text_wrapped`: DirectWrite's layout at the box's inner width, so wrapped lines count).
  - Two ways to hold a subtitle that needs more than the box (`video.subtitle_fit`): `grow` (the default) — the box grows away from its anchored edge; `shrink` — the box keeps its size and the font comes down a twelfth at a time, to no less than ten points' worth, until the text fits. A font at its smallest that still does not fit grows the box after all. Either way the box stays inside the window and above the seek bar.
  - Defaults put the box where it was: centred, its bottom edge at 100 % (brought above the seek bar), 90 % wide, 12 % tall.
  - `M` and `R` on the box write these settings (whole percents). `R` no longer writes `subtitle_size`. A box placed before (layout.ini's `[subtitle_box]`) is turned into the settings once and the section is not written again.
- Alternatives: two position systems (a centre point, and separately an alignment) — one point with an alignment says both; the box always exactly as tall as its text — it would change height with every caption, so the configured height is the least; shrinking as the only answer — unreadable for a long caption in a small box.
- Consequences: the implementer's readings of the owner's words: "the centre point" is the anchor with centre / middle alignment, and the default down-alignment is bottom so that the box sits above the seek bar as before; the two "fit" answers are a choice, not both at once. Dragging moves in steps of one percent of the window. The outline of a shrunk font is thinned in proportion. The layout is kept until the caption, the window or a setting changes. VM 2026-10-11 (T144): five lines inside the box, a 240-character caption wrapped to five lines with the box grown, the same in a 10 % box shrunk to three smaller lines, a box at 5 % / 10 % anchored top-left with left-aligned text. Not measured: the M and R drags on screen (their arithmetic is tested), other DPI scales.

## 2026-10-11: D-93 The subtitle box may sit anywhere in the window; the 1:1 tile says the scale

- Status: Accepted (owner 2026-10-11: "자막이 영상 바깥으로 나갈 수 있게 해 주세요 ... 창의 위아래에 여백이 있을 거에요. 그쪽으로도 자막창이 이동할 수 있게", "화면에 배율 버튼 만들어 주세요. 현재 배율을 표시하고, 버튼을 누르면 100% 원래 크기에 화면 가운데 위치로 돌아오게요"). Supersedes the sentence of D-92 that kept the box above the seek bar.
- Decision:
  - The subtitle box's room is the whole window. The band along the bottom that it was kept out of was where the timeline strip had been (gone since D-54); only the filmstrip, while it is up, is still kept clear. The default place (bottom edge at 100 %) is now the window's own bottom edge.
  - The `actual_size` tile's caption is the scale of the picture on screen against its own pixels, in whole percents (`rubraview_scale_caption`; never under "1%"), for a picture, a film and the webtoon strip. A tap does what it did: actual size, zoom and pan put back, so the picture is at 100 % in the middle of the window. No new action.
  - The video toolbox gains that tile and Fit (the way back); the information line (`Shift+I`) gives the same figure, where it gave the zoom factor alone.
- Alternatives: a new `zoom_reset` action that puts the zoom factor back to 1 and shows that factor — it would read "100%" for a picture fitted to a quarter of its size; a new default of 94 % down to leave the box where it was — the owner asked for the margin.
- Consequences: the implementer's reading of "100% 원래 크기" is the picture's own pixels, not the fitted size (Fit, key `1`, is that). In the webtoon strip the tap leaves a page wider than the window at the window's width, so the tile may read under 100 % there. The subtitle box at its default place can lie under the open toolbox.

## 2026-10-11: D-94 A picture or a film can be looked at in another shape

- Status: Accepted (owner 2026-10-11: "비율조정 기능도 넣어주세요. 사용자 입력 비율로 재조정 혹은 ... 4:3이나 16:9 16:10 등 혹은 영화관 비율 등 ... A4 B4 US Letter 등 비율도").
- Decision:
  - View > Shape: Original, 4:3, 5:4, 3:2, 16:10, 16:9, 1.85:1, 21:9 (64:27), 2.39:1, 1:1, A4 / B4 (1 : root 2, every A and B sheet, upright), US Letter (8.5 : 11, upright), Custom (`viewer.aspect_width` : `viewer.aspect_height`, 235 : 100 as they come), and "On its side" which turns the chosen ratio over (9:16; paper, landscape). `Shift+A` (`aspect_cycle`) goes round them. One action a choice (`aspect_4_3` ...), so each can be given a key or a tile.
  - The file is not changed. The page's layout size is its own with the width made height x ratio (`rubraview_aspect_apply`; the height as seen is kept, turned a quarter or not), and the texture is drawn to the layout size by the per-axis scale a reduced texture already had. Layouts, fits, zoom, the strip and a film all follow from the layout size.
  - The choice holds for the session and for every file in it; it is not saved.
- Alternatives: a letterbox or a crop to the ratio — the owner asked for the size to be re-fitted ("크기를 재조정"), which is a stretch; keeping the width and changing the height — players keep the height; a text box for the ratio in the menu — the two numbers in Settings need no new control.
- Consequences: while the edit panel is open the picture is in its own shape (editing works in the file's pixels). The sharper tiles of a very large or enlarged picture (D-40, D-81) are not drawn while a shape is chosen. The scale the 1:1 button shows is against the stretched size. A DVD's or Blu-ray's picture subtitles stretch with the film.

## 2026-10-11: D-95 The information window says all a file tells of how it was made; a sound whose format changes while it is decoded is followed

- Status: Accepted (owner 2026-10-11: "최대한 자세히, 파일의 코덱이나 압축률, 각종 옵션이나 설정 등이 이미지 파일과 영상, 음성 파일 등에 대해 모두 가능한 한 모든 정보를 다 보여주게", "mkv 파일중에 음성이 제대로 제 속도로 나오지 않는 경우가 있었어요").
- Decision:
  - `rubraview_details_t` (core, `detail.c`): headings and label / value lines of fixed size. A media backend fills one while it opens the file (`rubraview_pal_media_details`): Media Foundation from the presentation's and each stream's native type (codec in words, profile and level, frame, pixel shape, frame rate, scan, bit rate, bits a pixel and the ratio against 8-bit 4:2:0, colour range / primaries / transfer / matrix, rotation; for sound the profile, framing, rate, channels with their speakers, bits, bit rate, the ratio against 16-bit PCM, block sizes), FFmpeg from the container and each stream (format, tags, profile, lossy or lossless, pixel and sample formats, field order, colour, delays, lengths, sizes, flags). Each stream also says what it was decoded as.
  - A picture's own account is read from its bytes (`rubraview_image_details`): JPEG (process, precision, chroma sampling, restart interval, JFIF, the blocks it carries, an estimate of the quality from its tables), PNG (depth, colour type, interlace, gamma, sRGB, chromaticities, pixel size, texts, animation, the deflate level and window), GIF (palette, frames, playing time, repeats), WebP (container flags, lossy or lossless, alpha, repeats) and BMP (header, compression, row order). Every picture gets the bits a pixel it is stored at and the ratio against its unpacked size.
  - A sound stream whose decoded format is not what the header said (HE-AAC written as its core rate, one channel that is two) is followed: Media Foundation's "media type changed" is read and the device opened again at the new rate and channels, in the state the old one was in; FFmpeg's resampler is rebuilt for the frame's own rate, channels and format.
- Alternatives: formatted values in the core with numbers passed across — the backends' tables are simple and each knows names the other does not; property-store metadata from Media Foundation — not done.
- Consequences: the sound fix is from reading the code, not from a file that showed it: no such file was at hand (see the test index). TIFF, HEIF, AVIF, JPEG XL and raw pictures get the ratio lines only. A list is at most 224 lines. After a format change the information's "Decoded as" line and the analyser keep the header's rate. The reopened device replaces the old one on the decode thread, as a track switch already did. Media Foundation's own figures are shown as given, right or not (it gives 12 frames a second for a 24 fps H.264 MKV).

## 2026-10-11: D-96 The two boxes start in opposite corners, stay inside the window, and keep their share of it

- Status: Accepted (owner 2026-10-11: "시작할 때 두 플로팅 박스가 하나는 왼쪽 위, 하나는 오른쪽 아래에 위치하게 하고, 이 두 플로팅 박스는 항상 윈도우 안에 ... 창 크기가 변해도 퍼센트 비율로 항상 창 내에서 같은 비율의 위치에", "Next를 두줄로 된 To Next로").
- Decision:
  - Each box's place is two shares, 0 to 1, of the room its anchor can move in (the window less the anchor less a margin of 8 px at each side): `rubraview_box_share_place` and `rubraview_box_share_of`. Every frame the anchors are put where the shares say, so a window of another size has them the same part of the way across and always whole inside. An anchor found somewhere else — dragged, docked, sent home — has its share taken, brought inside.
  - A new profile starts the menu box at (0, 0), the top-left corner, and the toolbox at (1, 1), the bottom-right. layout.ini keeps the shares (`toolbox_share_x` ...); the pixels an earlier version wrote are read once.
  - The toolbox while it is dragged, and while it is a window of its own, is left alone: dragging it past the edge is still how it becomes one.
  - The toolbox button for what the end of a file does reads "To" over "Next" when that is the next file ("Next" alone read as the next-file button). The menu's line and the on-screen message keep their words.
- Alternatives: percents of the window's whole width for the anchor's corner — a box at 100 % would be outside; clamping only on a resize — a share is what "the same part of the way" means.
- Consequences: a box dragged part of the way out is back inside when let go. The open grid was already shifted to stay inside (RFC-0002 §4).

## 2026-10-11: D-97 100 % is the size the fit option gives; real size is 0 %

- Status: Accepted (owner 2026-10-11: "피팅 옵션에 맞게 보여주는 것이 기준이 되는 크기 100% 입니다. 그리고 이와 별개로 0%는 real size를 뜻합니다. real size를 보여주는 버튼이나 기능이 있어야 합니다"; and again: "100%는 real size가 아니라 현재 fitting 옵션에 따라 현재 창에 배치한 그 크기가 기준 크기가 됩니다. real size는 0% 입니다"). Supersedes D-93's reading of the scale button.
- Decision:
  - The zoom is counted from the fitted picture: what the fit option in force (window, width, height, smart, stretch) shows in the window is 100 %. A new action `zoom_reset` puts the zoom back to that and the picture in the middle, the fit option kept; its toolbox tile's caption is the zoom now ("43%", "100%", "250%"). `Ctrl+0`, and View > "Zoom 100%".
  - Real size — one screen pixel a picture pixel, centred — is named 0 %: the `actual_size` button reads "0%" (View > Fit > "0% real size"; keys `0` and `4`), and while the picture is at real size the zoom tile reads "0%" too. Every toolbox with zoom buttons has both tiles, the video one too, with Fit.
  - The information line (`Shift+I`) gives the zoom, as it did before D-93.
- Alternatives: showing the scale against the file's pixels (D-93), or calling real size "1:1" or "100%" — the owner's words settle both.
- Consequences: `Ctrl+0` was a third key for real size and is now the zoom's. Zoomed from real size, the tile counts from it (110 %, 121 % ...), since real size is then what the fit option gives; only the unzoomed real size reads 0 %.

## 2026-10-11: D-98 A layout for looking at pictures leaves films, sounds and moving pictures out

- Status: Accepted (owner 2026-10-11: "dual계열, 책 계열, comic 계열, 웹툰계열 뷰와 같이 이미지를 보는 레이아웃 일 때는 음악이나 애니메이티드 이미지, 동영상은 화면에 보여주지 말고 그 다음 이미지를 보여주는 것으로 해 주세요. 화면에 두개의 동영상을 보여주거나 할 필요는 없으니까요").
- Decision:
  - In every layout but Single — dual, book, comic (each also right to left) and the webtoon strip — a page that is a film, a sound (by its extension) or a picture that moves is not laid out: `rubraview_page_info_t.skip`, which `rubraview_layout_compute` leaves out of the spreads, so the picture after it takes its place and pairs with the one before. A narrow window that shows a dual layout a page at a time leaves them out too. The strip keeps a place for every page, so there the page has no height, is not drawn and is stepped over.
  - A picture that moves is known when it is read: `rubraview_image_is_animated` looks at the bytes (a GIF's second frame, a WebP's animation flag, a PNG's `acTL` before its data), for `.gif`, `.webp`, `.png` and `.apng` only; the layout is made again when one is found.
  - The page the reader chose by name — opened, or picked in the file list, the playlist, the picker, the mini player or on the page bar — is shown whatever the layout, alone (`layout_exempt`), until another page is turned to. Otherwise opening a film while the layout is dual would show something else.
  - With nothing but such pages, all are shown. In Single nothing is left out.
- Alternatives: showing a moving picture's first frame as a still — the owner asked for the next picture; reading every GIF and PNG of a folder when it is opened to know beforehand — thousands of files read for nothing.
- Consequences: a moving picture may show for a frame before it is found and left out. The position in the title still counts every file ("3/40"). The next-file end of a film goes on to the next film as before, each being the chosen page in turn.

## 2026-10-11: D-99 Several viewers at once: a window each, and state files that survive it

- Status: Accepted (owner 2026-10-11: "한번에 여러개의 루브라뷰 프로그램이 뜰 수 있게 해 주시고, 설정파일 한꺼번에 접근하거나 하는 것을 방지하는 락이나 동기화 메커니즘 등을 갖춰주세요. 임시파일 같은 것도 겹치지 않게 조심해 주시고요").
- Decision:
  - `general.single_instance` ("Reuse the open window") is off as it comes: each launch is a window of its own. On, a launch hands its file to the open window as before. Explorer's right-click actions go to the open window either way (they act on a selection as one); `--new-instance` is a new window either way.
  - A state file is written to a file of the process's own beside it (`<name>.<pid>-<tick>.tmp`) and exchanged for the real one in one step (`rubraview_pal_fs_write_file_atomic`: `MoveFileEx` with replace, retried for 200 ms, then written in place as before): a reader sees the old file or the new one, never half. settings.ini, keymap.ini, layout.ini, history.ini and favorites.ini are written so.
  - One named mutex for the user (`Rubraview_Config_Mutex`, global, or local to the session where that is refused) is held while a viewer reads a state file, puts its changes in and writes it back (`rubraview_pal_config_lock`, 2 s; past that it writes anyway — the worst is one change lost).
  - What is put in: settings — only the keys this viewer changed since it loaded or last saved, over the file as it is now (`rubraview_settings_merge_changed`); the history — the file's entries and this viewer's together, each book at its newer place (`rubraview_history_merge`); a favourite added or removed — into the list as the file has it now. keymap.ini, layout.ini, and a favourites rename or reorder are the last writer's whole.
  - Temporary files were already named by process and moment (`rubraview-<what>-<pid>-<tick>-...` in the user's temporary folder; a drop's folder by process): nothing changed there.
- Alternatives: keeping one window as the default and leaving the switch to the reader — the owner asked for several at once; file locks (`LockFileEx`) on each file — a mutex with an exchanged file needs no lock a crash could leave; reloading other viewers' changes live — not asked, and a viewer's open settings window would change under the reader's hand.
- Consequences: a viewer does not see what another changed until it is started again. Several files opened together from Explorer with Enter are now a window each (the right-click "Open these only" is one window). The exchange replaces the file, so a link or special permissions on a state file are not kept. The start-up check reads the setting through the loader, so no settings file means a window each. It also reads the file the viewer itself uses (beside the executable when portable, under AppData otherwise): it had looked in the working folder, so an installed viewer was one window whatever the setting said.

## 2026-10-11: D-100 A file from Explorer joins the open window's list; a window of its own is asked for

- Context: owner, 2026-10-11: "탐색기에서 이미지를 열면 현재 재생목록 맨끝에 이미지가 추가되면서 새 파일로 열리게 합시다. 맨 처음 열릴때만 같은 폴더 파일들을 재생목록에 같이 넣고 열리게. 우클릭 매뉴에 새 창에서 열기를 넣고, 대신 여러 인스턴스로 실행은 가능하게 하자. 그리고 가능하다면 이런 동작들 세세하게 옵션 설정". D-99 had made every launch a window of its own.
- Decision:
  - `general.single_instance` ("Reuse the open window") is on as it comes again: a file opened from Explorer goes to the Rubraview window that is in front.
  - What that window does with it is `general.explorer_open`: `add` (as it comes) — with files being read, the file goes to the end of their list and is turned to; `folder` — opened in place of what was open, with its folder, as before D-100; `only` — opened in place of it, alone. A book, a folder or a playlist is never added to a list: it is opened in place.
  - The first file a window is given brings its folder (`general.first_with_folder`, on); off, it is alone and what comes after joins it.
  - `general.added_order`: `end` (as it comes) keeps the list as it stands and puts the file after it (`RUBRAVIEW_SORT_AS_GIVEN`); `sorted` sorts the whole list as Settings > Files says. `general.added_shows` (on): the added file is turned to; off, the reader stays on the page. Several files arriving within half a second (one launch a file, from Explorer) turn to the first only.
  - The right-click menu's "Add to the list" follows `added_order` too and stays on the page, as before. "Open" is the double click.
  - A window of its own: the menu's new "Open in a new window" (`--new-window`), `--new-instance`, or "Reuse the open window" switched off. Several can run; D-99's exchange and merging of the state files is what keeps them apart, and nothing new is shared.
- Alternatives: asking the window used last rather than the one in front — a record shared between viewers, for a difference seldom seen; gathering a double-clicked selection before acting — every double click would wait half a second.
- Consequences: a window that restored the last folder when it started has files open, so the next file from Explorer joins that list. A file already in the list is turned to, not added twice. A list that a file was added to is a set of files: it is no longer the folder (the list window says "Playlist"). With the classic menu, "Open in a new window" on several files is a window each; Windows 11's menu gives them to one. A viewer registered before this version shows the new item after Explorer is registered again (Settings > Explorer, or the installer).

## 2026-10-11: D-101 What RFC-0001 left for viewing: playlists opened, subfolders, filters, an order from the command line, a choice of transition, whole-step zoom

- Context: owner, 2026-10-11, on RFC-0004 §1 (what RFC-0001 describes and 0.0.51 did not do): build all six.
- Decision:
  - A playlist file (`.m3u8`, `.m3u`, `.rvlist`) opens as its files in its order (`open_playlist`); a path that is not whole is from the playlist's folder; a file that is not there is counted and left out. The picker lists playlist files.
  - `files.subfolders` (off), or `--recursive` without `--batch` for one run: a folder's files and those of the folders under it are one sequence, eight folders deep at most; by name they go folder by folder (`RUBRAVIEW_SORT_PATH_NATURAL`).
  - `files.show` (all | pictures | films | music) and `files.pattern` (name patterns, `;` between them) say what a folder lists. The file opened by name is listed whatever they say; when nothing passes, the whole folder is listed and the viewer says so. A set of files, a playlist and a book are not filtered.
  - `files.sort_mode` gains `random`: another order each time a folder is opened. `--sort=natural|lexical|modified|created|size|random` and `--descending` / `--ascending` set the order for one run, over the settings.
  - Changing the order, the filters or the subfolder switch lists the open folder again, on the same file.
  - `viewer.transition` (cut | fade | slide | zoom, fade as before): how a turned page arrives (`rubraview_transition_poses`). A slide comes from the right going forward, from the left going back. A slide show quicker than half a second cuts.
  - `viewer.whole_zoom` (off): a picture shown larger than it is takes a whole number of screen pixels a pixel — the next one down from what the fit and the zoom ask. A film is left alone; reducing is not changed.
- Alternatives: menu items and keys for the filters and the subfolder switch — they are settings a reader sets once, and every action costs a tile count in two documents; a seed kept for the random order so that going back retraces it — a folder listed again (after a delete) is shuffled again.
- Consequences: the title's count is of what is listed, so a filter changes it. With subfolders on, a folder with very many files under it takes as long to open as listing them all does (200,000 at most). The zoom button still shows the zoom asked for, not the whole step drawn. The slide and the zoom transitions were checked by their numbers, not caught on screen.

## 2026-10-11: D-102 What RFC-0001 left for input and settings

- Context: owner, 2026-10-11, on RFC-0004 §2: build all of it.
- Decision:
  - `media_seek_forward_fine` / `media_seek_back_fine` (`Ctrl+Shift+Right` / `Left`): one second, in a film, a song and an animation.
  - A pan gesture that ends having gone sideways (twice as far across as down, 64 px or more) over a fitted page turns the page, the way reading goes (`RUBRAVIEW_WINDOW_EVENT_GESTURE_END`, `rubraview_pointer_swipe`); the page is put back where it was. Not in the strip, not zoomed in, not in the picker.
  - `video.subtitle_font` (a family name, typed), `video.subtitle_color` (white, yellow, cyan, green, pink): `rubraview_pal_render_set_text_family` is set while a subtitle is measured and drawn and taken back after.
  - `video.audio_language`, `video.subtitle_language` (typed: `kor`, `eng`, `ko` ...): the track `rubraview_tracks_choose` finds in that language is the one a film opens with.
  - `viewer.background` (dark, black, grey, white): what is behind and between pages.
  - Settings > Cache: "In use now" says megabytes of the cap; "Clear the picker's thumbnails"; "Forget every reading place" (the history here and its file, under the lock).
  - `general.native_dialog`: `Ctrl+O` opens Windows' own dialog in place of the picker.
- Alternatives: a font picker — the settings window is text; a typed family is what it can hold. A colour picker likewise: five colours.
- Consequences: a setting typed in the Video and Files pages is text, not a folder (`settings_path_commit`). A family the machine lacks is drawn in DirectWrite's fallback, with no word about it. "Forget every reading place" does not reach a viewer that is open elsewhere: it writes its own places back when it closes. Whether Windows sends a one-finger sideways drag as a pan gesture (it may arrive as a mouse drag) was not seen: no touch screen.

## 2026-10-11: D-103 What RFC-0001 left for editing and export

- Context: owner, 2026-10-11, on RFC-0004 §3: build all of it (WebP is RV-109, apart: it brings third-party code).
- Decision:
  - The adjust panel has two pages — the tones; sharpness, cut and size — with a button to turn between them, so that it is never taller than a small window (`panel_build_edit`; the rows are made from the session as it stands).
  - Page two: Blur and its kind (Gaussian, box), Sharpen and its kind (unsharp mask with a radius and a threshold, or Laplacian: `rubraview_filter_laplacian_sharpen`), Crop ratio, "Trim plain margins" (`rubraview_filter_autotrim_rect` on the preview's copy: white margins, else black, marked as the cut for the reader to see before saving), Resize % (10 to 500, of what the cut leaves).
  - The preview is drawn again when a blur or a sharpening changes, with the radius scaled to the preview's size. It had followed the tones only.
  - Export: "PNG colours" (32, 24, 256 colours, grey) and "Progressive JPEG"; `--png-depth=rgba|rgb|palette|gray` and `--progressive` for `--batch`. Windows' JPEG writer has no progressive mode: the file it writes is rewritten by the vendored libjpeg-turbo, coefficients untouched (`rubraview_jpegtran_progressive`). The option had only changed the chroma sampling; that is gone.
  - `copy_frame` (`Ctrl+C`) and `save_frame` (`Ctrl+Shift+E`): the picture on screen of a film or an animation, to the clipboard or to `<name>_MM-SS-mmm.png` beside the file. A frame on the graphics card is read back (`rubraview_pal_texture_read_video`).
  - A panel's choice says its word (it showed a number in brackets).
- Found on the way: the Export panel began at quality 0 — `export_options` was never given its defaults. It is now.
- Alternatives: one long panel that scrolls — the panel has no scrolling and the curve box sits beside it; a cut made at once by Trim — the reader could not see what would go.
- Consequences: a frame in an archive can be copied, not saved (it has no folder). `--out=` still wants a folder that exists. The second page was seen on the VM with its values; a blur and a Laplacian sharpening were not looked at on a photograph.

## 2026-10-12: D-104 The recent files, and folders that are not written down

- Context: owner, 2026-10-12: "최근에 연 파일 목록과 그것의 초기화 기능을 File 메뉴에 ... 최근에 연 파일 목록에 저장하지 않을 폴더(그 폴더의 파일과 그 하위 폴더의 파일 전부는 저장되지 아니한다)들을 추가하거나 삭제". File > Recent existed and was made from the reading history, which is keyed by the folder a picture is in and holds a book only once a page of it was read: it showed folders' names, not the files opened.
- Decision:
  - `recent.ini`, beside the history: the path the reader opened by name (a file, a book, a folder, a playlist) and when. Thirty are kept; File > Recent shows the newest ten (`rubraview_recent_*` in `history.c`). Of a set of files, the one it opened on is the one written.
  - It is written at each open, under the lock every viewer takes, merged with what the file holds: every viewer's menu shows what any of them opened.
  - File > Recent > "Clear this list" asks first, as Delete does (a second tap within five seconds). An emptied list carries the time it was emptied (`[cleared] time`); an entry no newer is dropped wherever two lists are put together, so a viewer that still holds the old entries does not bring them back.
  - Settings > Files: "Keep the list" (`recent.keep`), and eight folders (`recent.skip_dir_1` .. `_8`) — a file in one, or anywhere under one, is not written to the recent list, and its reading place is not written to the history (`rubraview_path_is_within`: at a separator, letters' case ignored). Entries already there go at the next write. A folder is added by typing it in a free row and taken off with Delete.
- Alternatives: a list of any length in the settings window — it has no such row; the nine curation folders are the precedent. Leaving the reading place of a kept-out folder in the history — the same file would still be named in a file on disk.
- Consequences: the reading history no longer feeds the menu; "Forget every reading place" (Cache) and "Clear this list" are two things. With "Keep the list" off nothing new is written; what is listed stays until cleared.

## 2026-10-12: D-105 Every open viewer has the same settings, at once

- Context: owner, 2026-10-12: "여러 인스턴스가 떠 있을 때, 그들은 모두 동일 설정을 공유하고 하나의 루브라뷰의 설정이 변하면 다른 인스턴스에도 즉각적으로 영향이". Since D-99 the viewers shared the file safely, but one read it only when its settings window opened, and wrote it only as that window closed or the viewer quit.
- Decision:
  - A change is written 0.3 s after the last of a run of changes (`settings_share`), wherever it was made — the settings window, a key, the wheel on the volume — as D-99 writes: only what this viewer changed, over the file as it is, under the lock.
  - The writer posts a message to every other viewer's main window (`rubraview_pal_instance_tell_config_changed`: the windows of our class in other processes). A viewer told so reads the file, keeps on top of it what it changed itself and has not written yet, and lets what differs take effect (`settings_follow`). What it read becomes its baseline, so it writes nothing back: no echo.
  - Revert in the settings window goes back to the settings as they were when that window opened (`settings_opened`), with what other viewers changed since left in.
  - keymap.ini is still written as the settings window closes; the others are told and read it then, unless their own settings window is open.
- Alternatives: watching the folder — a message is immediate and needs no thread; a broadcast to every window on the desktop — only our own windows are sent it.
- Consequences: two viewers that use different files (one portable, one not) tell each other and find nothing changed. The boxes' places (layout.ini) stay each window's own until it closes. A setting changed in two viewers within the same 0.3 s: the later write wins for that setting. Each write a viewer follows is read into its working memory, which is not given back (a new block is taken when one fills): a long session beside a window whose volume is turned often grows by a few kilobytes a write. The keys are read again only when the keys were written. With settings written as they change, closing the settings window seldom says "settings saved" any more.

## 2026-10-12: D-106 WebP is written by the vendored libwebp, animations too

- Context: RV-109; owner, 2026-10-11 ("WebP는 libwebp 포함") and 2026-10-12 ("libwebp는 벤더링 바랍니다. 움직이는 webp 쓰기와 다른 소스, 예를 들면 애니메이티드 gif나 png 등으로부터의 변환도 ... 어렵다면 ffmpeg가 있을 때만"). Windows has no WebP encoder; for WebP the save path asked WIC for its JPEG XR container (what that wrote was not looked at before it was replaced).
- Decision:
  - libwebp 1.6.0 (the latest release; BSD-3-Clause with Google's patent grant; ledger R015) is vendored unmodified at `vendor/libwebp/`: libwebp, libwebpmux, libsharpyuv. Built by the Makefile into a static library with no `config.h` — C and SSE2, no threads.
  - `src/core/webp_write.c` is the one file that calls it: a still picture (`rubraview_webp_write`), or an animation a frame at a time (`rubraview_webp_anim_*`, over `WebPAnimEncoder`). Lossy with a quality, or lossless; effort 0..6. Premultiplied and RGBA buffers are taken as they are.
  - `rubraview_pal_image_save` writes WebP through it. `rubraview_pal_image_save_animation_webp` reads an animated GIF, WebP or PNG with the viewer's own reader and canvas (so every frame is the whole picture as it is shown) and writes an animated WebP with each frame's time. Export / Save a copy use it when the picture was not edited; `--batch --format=webp` when no turn, resize or adjustment was asked for. Otherwise one picture is written, as for every other format.
  - Export has "WebP lossless" and "WebP effort"; `--batch` has `--lossless` and `--effort=0..6`.
  - ffmpeg is not needed for any of it, so the fallback the owner allowed is not used.
- Found on the way: a frame saved with `Ctrl+Shift+E` (0.0.54) had red and blue exchanged — the writer took every buffer as RGBA whatever it was marked. It reads the mark now.
- Alternatives: the encoder alone — `anim_encode.c` calls the decoder, so the animation encoder cannot be had without it; ffmpeg's libwebp wrapper — only when the reader has put FFmpeg beside the program, and built with libwebp.
- Consequences: `rubraview.exe` grew from 4,032,676 to 4,683,005 bytes (about 650 KB; the estimate was 300 to 400 KB, made before the decoder was known to be needed). The viewer still reads WebP through Windows. A written animation loops for ever: the readers do not carry a source's loop count. An animation that is edited, resized or turned is written as one picture. A picture wider or taller than 16383 cannot be a WebP and is refused.

## 2026-10-12: D-109 One zoom tile that goes its round; zoom by tens; a click pauses a film and the wheel is its volume; a drag at any zoom

- Status: Accepted (owner, 2026-10-12: "배율 퍼센트 아이콘이 2개가 있어요. 1개로 줄여주세요. 동영상/음악 재생시에 화면 좌클릭은 일시정지/재생으로 처리해 주시고, 화면 위에서 스크롤 휠을 돌리면 소리 크기 조절하게 해 주세요. 화면100% 상태에서도 드래그로 화면 이동가능하게 해 주세요. 줌 버튼을 클릭하면 0%(realsize)->20% 40% ... 200% 다시 0%로... 순환되게 해 주세요. 줌 버튼 위에서 휠을 돌리면 10% 단위로 ... 화면 위에서 Ctrl+휠을 돌려도 그렇게")
- Decision:
  - The toolboxes have one percent tile, `zoom_cycle`, in place of `zoom_reset` and `actual_size`. Its caption is the zoom now ("0%" at real size); a tap goes 0 %, 20 %, .. 200 %, 0 %. From a zoom between, the next multiple of 20; past 200, real size. The actions `zoom_reset` (`Ctrl+0`, the menu) and `actual_size` (`0`, `4`, the menu) stay.
  - A zoom step is so many percent of the fitted size, to the next multiple (`viewer.zoom_step_percent`, 10 as it comes), not a factor: `Ctrl` + wheel, Zoom+ / Zoom- (tiles and keys), and the plain wheel over a zoom tile. The least is one step, the most 6400 %. Each says the percent it reached.
  - Real size is beside the scale (D-97), so a step taken in the real-size fit first goes back to the fit it was entered from (the window fit when that is not known), keeping the size on screen, and steps from there.
  - A left press on the picture is decided when it is let go: moved more than 4 px (by the display's scale) it was a drag and the picture followed, at any zoom; otherwise a click. A click over a film or music pauses and plays. Over a picture it is what it was (page zones, the boxes), and nothing on a picture larger than the window.
  - The plain wheel is the volume while a film or music plays, 5 a notch. The setting `video.video_wheel_zoom` is replaced by `video.wheel_volume` (on as it comes); off, the wheel zooms a film as it did. A new name, so that a settings file holding the old one does not keep the old behaviour.
  - 0.0.73 (owner, 2026-10-14, asking for the click again): two presses did not pause. One that moved more than 4 px before it was let go was a drag — seen in the VM with 8 px — so over a film the drag begins past 12 px, and over a song, which has nothing to drag, never. And a press on the band of a song's words was taken by it also where the words have no times; now only a timed line takes it (the song goes there, owner 2026-09-30).
- Alternatives: keeping the factor step — the owner asked for tens; a click acting on the press — then a drag at 100 % would turn the page first.
- Consequences: a click acts a moment later than it did (on release). Zoom+ / Zoom- changed with the wheel, though only the wheel was named: one kind of step. A drag can put the picture wholly outside the window (`Ctrl+0` brings it back). With "Enlarge by whole steps only" on, the steps are still rounded down to whole multiples when drawn. Seen on the VM with the pointer driven by a script (see T161); not seen: a touch screen's tap and drag, a step out of real size by the wheel, the setting turned off.

## 2026-10-12: D-108 JPEG XL is read through the user's FFmpeg; a picture in an archive takes the same road as one in a folder

- Status: Accepted (inside RV-110's confirmed plan; owner, 2026-10-12: "다음 진행" to the order proposed — the FFmpeg road first, a C decoder to be assessed and asked about afterwards)
- Context: D-107 left JPEG XL to a WIC codec that most Windows do not have. libjxl is C++ and is not to be in the build (the owner). The FFmpeg DLLs a user may put beside the program (D-8, D-26) are built by others, and the usual builds have libjxl in them.
- Decision:
  - When Windows' codecs refuse a file whose first bytes are JPEG XL's (`rubraview_image_is_jxl`: the bare codestream's FF 0A or the box container's signature), the FFmpeg beside the program reads it (`rubraview_pal_ffmpeg_jxl_decode`): from memory through a custom `AVIOContext`, never by a file name, so the file stays unlocked and an archive's page is read the same way; the first frame, as R, G, B, A of 8 bits, upright (libjxl applies the orientation itself). It is handed to WIC as the in-memory TIFF AVIF already uses (`tiff_room` / `tiff_decoder`, shared now).
  - Only for that signature. FFmpeg guesses at whatever it is given; a damaged file of another kind is not handed to that guess.
  - Order for a `.jxl`: Windows' codec, then FFmpeg. For an AVIF nothing changed (ours, then Windows'); AVIF is not sent to FFmpeg — the built-in decoder made that road pointless, so that part of the plan is dropped.
  - The FFmpeg loader is entered once whichever thread asks first (`InitOnceExecuteOnce`): pictures are read ahead on other threads than the film's.
  - The notice for a `.jxl` that stays empty says what is known: no decoder in Windows and no FFmpeg beside the program; an FFmpeg that has no JPEG XL decoder in it; or that the picture could not be read. `--probe-media` prints whether the FFmpeg found has the decoder.
  - A picture inside an archive is opened by the same function as one in a folder (`rubraview_pal_image_load_texture_from_memory` goes through `decoder_for_memory`). Until now an archive's page went to Windows' codecs alone, so an AVIF in a ZIP was shown by Windows' codec (which drops the alpha: D-107's measurement) and, by the code, would not have been shown on a Windows without it — that was not seen, the VM has the codec. Found on the VM while testing a JPEG XL in a ZIP; afterwards an AVIF in a ZIP was seen with its alpha.
- Alternatives: vendoring libjxl — C++; a C decoder (J40 is the one known, experimental by its own description) — not assessed yet, and to be put to the owner before any use; opening by file name — it would lock the file and leave archives out.
- Consequences: nothing of FFmpeg or libjxl is compiled or shipped; rubraview's build is still C alone. A `.jxl` opens only where the user has Windows' codec or FFmpeg's DLLs with libjxl. An animated JPEG XL is a still picture (its first frame). A JPEG XL's colour profile is not applied (as for AVIF), and one of more than 8 bits is shown as 8. Still asking Windows alone: thumbnails of archive pages and the tiles of a picture too large for the graphics card (each tile would decode the whole picture again through this road). Measured on the VM with BtbN's `ffmpeg-n9.0-latest-win64-lgpl-shared-9.0` DLLs: lossless 8-bit, 16-bit, boxed and alpha files equal to their sources pixel for pixel; a lossy one within 1 of 255 of libjxl on the host. Not seen: an animated JPEG XL, a turned one, an FFmpeg without libjxl.

## 2026-10-12: D-107 AVIF is read by a built-in decoder; JPEG XL is listed and left to Windows

- Context: RV-110; owner, 2026-10-12: "다음 프로젝트로 avif와 jxl 지원을 준비해 주세요", then on the plan's questions "다 추천대로 하지만 c++은 넣지 않습니다. nasm도요." Measured first on the VM (Windows 11 25H2; this VM has the Store's HEIF, AV1, VP9, WebP, HEVC and Web Media extensions installed — what another Windows has was not measured): AVIF opened through Windows — one picture of an animation, and (found by comparing with Pillow) with the alpha thrown away and the chroma's pixels doubled; JPEG XL did not open; neither was listed by the viewer at all.
- Decision:
  - `.avif` and `.jxl` are pictures everywhere: the folder list, the picker, `--batch`, Settings > Explorer (`shell.ext_avif` on, `shell.ext_jxl` off as it comes — it cannot be opened on most machines).
  - AVIF is read by vendored code: libavif 1.4.2 (R017) over dav1d 1.5.4 (R016), both unmodified, dav1d from its C code alone (no assembly: the owner's decision). `src/core/avif_read.c` is the one file that calls them: a still or a sequence, 8 to 12 bits given as 8, alpha, the container's rotation and mirroring as an Exif orientation.
  - The built-in decoder is tried first, Windows' codec only when ours refuses a file: ours keeps the alpha, agrees with Pillow within 4 of 255 where Windows' differed by up to 91 at edges, and took the same time on a 3840x2160 picture (about 2.0 s for the whole `--batch` run either way, on the VM). `RUBRAVIEW_AVIF_OWN=0` puts Windows first, for comparing.
  - In the Windows layer the decoded picture is handed to WIC as an uncompressed TIFF in memory (`decoder_from_avif`), so every road a picture takes — texture, export, batch, description — is the one it was; an animated AVIF goes through the animation reader like a GIF.
  - JPEG XL is read through a WIC codec for it where one is installed (Microsoft is said to offer a JPEG XL Image Extension; the VM has none and this was not seen). libjxl is C++ and is not vendored (the owner's decision). A page that could not be read now says so once ("this picture could not be read") instead of staying empty; for JPEG XL, that this Windows has no decoder for it.
  - Nothing new is written: no AVIF, no JPEG XL.
- Found on the way (the owner's "webm, flac, aac, tiff 등", measured without FFmpeg): FLAC (16 and 24 bit, 5.1), AAC (ADTS, M4A), Opus, Vorbis and WebM with VP8, VP9 and AV1 play; every TIFF kind tried opens except BigTIFF. **A 10-bit film was shown as garbage on the software path** (VP9 profile 2; HEVC and AV1 10-bit go the same way): the source reader's old video processor does not take P010. It is asked for the newer one now (`MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING` without a D3D manager too).
- Alternatives: Windows' codec first — it loses the alpha; libgav1 — C++; dav1d with assembly — needs nasm.
- Consequences: `rubraview.exe` grew from 4,683,517 to about 5.7 MB (+1.0 MB). Where the built-in road is not taken: thumbnails of AVIF pages inside archives and the tiles of a picture too large for the graphics card still ask Windows, so on a Windows without the codec those are missing. An HDR or wide-gamut AVIF is converted by its matrix alone, with no tone mapping, and its ICC profile is not applied. Not built yet (RV-110 stays open): JPEG XL and AVIF through FFmpeg when it is beside the program; a C decoder for JPEG XL, if one fit to read untrusted files exists, is to be put to the owner. A VP9 film in 4:4:4 RGB (profile 1), which Windows cannot decode, stays black and paused with no word.

## 2026-10-12: D-110 Everything of ours out of Explorer's menu; the picker as a details list; Hide; the speed button dragged; Settings at the menu's root

- Context: the owner, 2026-10-12, in two messages: Explorer's right-click menu shows several Rubraview entries where older versions were registered too, and wants one action that removes all of them; the status line at the bottom of the open-file screen is far too large; that screen should also be shown as Explorer's details view, chosen by the reader; a button that lets go of every picked file; Settings reachable from the menu at the top left, not only the toolbox; a Hide button on the title bar that puts the floating boxes away until the picture is clicked; and the speed button dragged up or down, or the wheel over it, changes the speed by 0.1x, a click going round as before.
- Decision:
  - **Wipe** (`rubraview_pal_shell_menu_wipe`, `--wipe-shell [--all-users]`, Settings > Explorer > "Remove everything, older versions' too"): first what Remove does (file types given back to whoever had them, the menu), then a sweep of both hives for what Remove never looks at — every verb under a `shell` key that is ours (`rubraview_shell_entry_is_ours`: its key name begins with "Rubraview", or its command starts a file named `rubraview*.exe`) on any `SystemFileAssociations` type, on `*`, `Directory`, `Directory\Background`, `Folder`, `Drive`, `AllFilesystemObjects` and the known extensions; `Rubraview.*` types, an extension still pointing at one going back to the type kept beside it (`Rubraview.Was`) as Remove gives one back; `Applications\rubraview*.exe`; `Software\Rubraview\Menu`; and every package of the menu's family (`GetPackagesByPackageFamily`), not only the one whose name was kept. The button does this user's hive in the viewer and every user's through the program run again as an administrator, in that order, because an administrator's process may be another account.
  - **The picker**: `files.picker_details` (Settings > Files, and the picker's own button "Details" / "Tiles") shows a row a file with a small picture, name, type, size and date under a line naming the columns. `picker_layout` puts the view and the window's size into the picker's geometry before it is drawn, pressed or moved by a key. "Clear" is now "Deselect all" (it was there; its name did not say so). The status line is 13 px (it was a third of the bar's height, 32 px) and the bar 76 px.
  - **Settings** is an item at the menu's root. It was the eighteenth item of File, and a level shows fifteen: Export, Batch, Settings and Quit could not be reached at all. File's five items about the file on screen went under "This file", and a test holds every level of the built-in menu to what the box shows.
  - **Hide** (`hide_boxes`; the title bar's first button, and Show > Hide all): the title bar and both boxes are not drawn and do not answer the pointer, the toolbox's own window is hidden; the next press of a mouse button in the window brings them back and is nothing else.
  - **Speed**: the speed tile is decided on release, as the subtitle and seek tiles are. Not moved, it goes round (1, 1.25, 1.5, 2, 0.5, 0.75; from a speed between, to 1x). Dragged, a tenth every twelve pixels, up for faster; the wheel over it a tenth a notch. Whole tenths from 0.3x to 4x.
- Alternatives: for the wipe, deleting only by key name — misses verbs an older build named otherwise; matching "rubraview" anywhere in a command — would take another program's verb that is merely given a rubraview file. For Hide, letting the click through to the picture — the reader would turn a page to get a menu back.
- Consequences: the wipe takes the file types too: after it Windows opens those types with what it had before, and Register puts back what is wanted. Windows' own per-user "Open with" memory (`Explorer\FileExts`, UserChoice) is not touched. Not done: sorting the details view by a click on a column (the order is Settings > Files > Sort by), a page's size inside an archive, a folder's size. The wheel over the speed tile does nothing in the detached toolbox, as with the zoom tile.

## 2026-10-12: D-111 The list window changes the list: rows checked, taken out, reordered, files dropped in, saved and loaded

- Context: the owner, 2026-10-12: in the list the toolbar's list button opens — an R button left of X that sizes the window when dragged; at the left of every row an X that takes it out of the list, up and down arrows, and a checkbox; the checked rows reordered by dragging; a Del button for the checked rows, Save and Load, files dragged in from outside landing at that place in the list, and an abs/rel button for how a saved list names its files.
- Decision: the playlist window (`P`) of a folder's files or a playlist is editable (`rubraview_listwin_t.editable`); a book's pages are not a list of files and stay as they were. Under the title a bar: **Del** (the checked rows leave the list; the files stay on the disk), **Save**, **Load**, **Rel / Abs**. Left of every row a checkbox, `x`, up and down. A row's name pressed is decided on release: not moved, the viewer goes to that file; carried, it moves — with every other checked row when it is checked itself — to the line shown between two rows. **R** in the title sizes the window from its top-left corner. Files let go over the window (`drop.has_point`, `x`, `y` from `DragQueryPoint` or the drop target's point) join at the row they are over; those already in the list, folders, and files the viewer does not open are left out. Every change builds the new sequence and opens it as a set in the order given (`list_apply` over `open_set_ordered`), the page being read kept on screen — the next one when it left — and a film going on from where it was. A list is saved as `.m3u8` or `.rvlist`, its files named from the list's own folder (`rubraview_path_relative`; `files.list_paths = relative`, the default) or by their whole paths (`absolute`); a file on another drive is whole either way.
- Alternatives: editing the pages in place without reopening the set — the page table, the cache and the read-ahead are all built by index, and "Add to the list" (D-100) already reopens; a new file format carrying the choice — both formats already take either kind of path when read.
- Consequences: a folder whose list is changed becomes a set of files ("Playlist" in the title), as with Add to the list: Settings > Files > Sort by no longer orders it. A list cannot be emptied (asked to take out every row, it takes out none and says so). A change reloads the picture on screen. Not done: several rows carried past the window's edge do not scroll it (the wheel does, while carrying); Del and the row's `x` cannot be undone with `Ctrl+Z`; a drop is at most sixteen files, as any drop is.

## 2026-10-12: D-112 RV-110's rest: J40 not built in; thumbnails and tiles by the built-in decoders; BigTIFF; a JPEG XL that moves; a film Windows cannot decode says so

- Context: the owner, 2026-10-12, twice "as recommended": first J40 assessed before anything is built, then — the assessment being against it — the item closed and the rest of RV-110 done. The assessment (the plan's "J40 assessed"): 28 of 61 files opened, two kinds shown wrongly without a word, no commit since 2022-12, three heap overflows reported in 2026 and unanswered; no other JPEG XL decoder in C is known.
- Decision: (1) J40 is not built in. JPEG XL stays with Windows' codec or the user's FFmpeg (D-108). (2) Every reader of a picture's bytes takes one road, `rubraview_wic_decoder_for_bytes` (Windows' codec, AVIF by ours first, JPEG XL by FFmpeg, a BigTIFF rewritten), with the caller's own factory: the thumbnails of an archive's pages and the tile thread had each called Windows' codec alone. A file the shell has no thumbnail for is read by ours when it is an AVIF or a JPEG XL of 64 MB or less. (3) The tile thread turns what ours reads into the uncompressed TIFF once per picture (`rubraview_wic_own_tiff`) and reads its bands from that, instead of decoding the whole picture for every band. (4) A BigTIFF under 4 GB is read by Windows' TIFF codec after its directories are written out again in the ordinary form behind the file's own bytes (`src/core/bigtiff.c`): nothing is decoded by us, the strips stay where they are, compressed as they are. (5) A JPEG XL that moves (the header's `have_animation` bit, read without decoding: `rubraview_image_is_animated`) is read whole by FFmpeg when it is opened, every picture already laid together, and played as any animation; 768 MB or 4096 pictures at most — past that the pictures that fit are played as the whole — and without FFmpeg it is its first picture as before. (6) A film whose picture Media Foundation names but never decodes (VP9 4:4:4) fails the open as a missing codec — FFmpeg is then tried, or the notice says so — where it used to play its sound over black.
- Alternatives: libtiff vendored for BigTIFF — a library and a ledger entry for what a hundred lines of directory rewriting give, since the strips are ones Windows already decodes; a second frame reader that seeks in a JPEG XL — FFmpeg gives a frame's time only by decoding it; sending a moving `.jxl` down the film path — the extension would have to be both a picture and a film.
- Consequences: a BigTIFF's sub-directories (EXIF, GPS, reduced pictures) are not carried into the rewritten directories, so its details show less than an ordinary TIFF's. A BigTIFF of 4 GB or more, or with a value past four bytes, is still refused. Thumbnails of AVIF pages decode the page at full size (AV1 has no reduced decode). A moving JPEG XL holds every picture in memory. The film check reads up to 200 samples before playback starts; only an error or the picture's end without a picture fails the open, a long run of sound first does not.

## 2026-10-12: D-113 FFmpeg DLLs of another version are said to be that, not "no FFmpeg"; RV-110 closed

- Context: measuring D-112 on the VM, a set of FFmpeg 8 DLLs beside the program (the build takes 9.0: `avcodec-63`) looked exactly like none: a `.jxl` said "no FFmpeg beside the program" and a film "FFmpeg DLLs beside rubraview would play it" — advice already followed. The owner, 2026-10-12: do both things proposed — say so, and close RV-110.
- Decision: `rubraview_pal_ffmpeg_refused` is true when FFmpeg did not load and an `avcodec*.dll` lies beside the program. The film's failure notice (`rubraview_media_failure_text_with`), the JPEG XL notice (`rubraview_jxl_failure_text`) and `--probe`'s first line then say the DLLs beside the program are not 9.0 (`avcodec-63`) and were not loaded. RV-110 is closed and its plan archived.
- Alternatives: carrying the reason out of the loader (which DLL, which version it reported) — more to say than a reader can use; "another version" with the one wanted is what tells them what to fetch.
- Consequences: a set of the right version that fails for another reason (a DLL missing from the five, a build without a function the program binds) is also called "not 9.0"; that has not been met. The version is written into the notices and has to follow the vendored headers when they change.

## 2026-10-13: D-114 FFmpeg 9.0 DLLs that would not load are not "another version"; what was left unmeasured of RV-110, measured

- Context: the owner, 2026-10-13: go on with what was left — the "not run" of T164 and T165. D-113 had named its own gap: a set of the right version with a DLL missing was also called "not 9.0 (avcodec-63)", with `avcodec-63.dll` lying there.
- Decision: `rubraview_pal_ffmpeg_refused` gives a kind (`rubraview_ffmpeg_refusal_t`): another version (an `avcodec*.dll` that is not this build's), or not whole (this build's `avcodec-63.dll` is there and the set did not load). The film notice, the JPEG XL notice and `--probe-media` say for the second that the FFmpeg 9.0 DLLs could not be loaded and all five are needed; `--probe-media` names the four fellows. Its "cannot open" line takes the same text as the notice on screen (it kept "FFmpeg DLLs beside rubraview would play it"). (D-113 wrote `--probe`; the option is `--probe-media`.)
- Alternatives: asking the loader which DLL failed — it tries five names and binds some hundred functions; "all five are needed" covers the case a reader can mend, and the diagnostic lists them.
- Consequences: a whole 9.0 set that fails for another reason (a 32-bit build, a function missing) is also told "could not be loaded (all five are needed)"; not met. Measured on the VM and recorded in T164 / T165: tiles of an AVIF and a JPEG XL are the read ones; a moving JPEG XL past 768 MB plays what fits (97 of 100 pictures) and says nothing of the rest; a film with 30 s of sound before its first picture opens without the "cannot decode" notice, and its position in the title is the shown picture's, as in 0.0.60 (RV-111). Left: an AVIF on a Windows without the HEIF and AV1 extensions (not taken off the shared VM; the path was run by the JPEG XL, for which the VM has no codec), a BigTIFF near 4 GB.

## 2026-10-13: D-115 A film is where its sound is when no picture belongs to now; a late first picture is read from the start, not rewound to (RV-111)

- Context: the owner, 2026-10-13: look at the backlog and go on. RV-111 stood first: on the VM a film with 30 s of sound before its first picture read 00:30.000 in the title throughout (MKV) or stopped at its last picture's time while the sound went on (MP4). Looking for why, a trace of Media Foundation's reads showed worse for the MKV, and since 0.0.61: `first_picture_arrives` (D-112, on the software path) read 200 samples of sound, found no picture and set the reader back to 0 — which for an MKV lands on its first picture. The sound then began at 29.93 s, the heard position counted from 0, the pictures waited for 30 s on a clock that ended at 6.1, and the film stood still for good. 0.0.60, by the code (no such check on the software path), read that file's sound from the start; it was not listened to.
- Decision:
  - `first_picture_arrives` rewinds only when the first picture came within a second of the start. A later one, or none within 200 samples that is not a refusal, has the reader released and opened again (card path and software path), so the file is read from its beginning by a reader that has read nothing.
  - The heard position starts where the first sound after opening or a seek really is: when that is more than 0.05 s from where it was asked for, `deliver_audio` restarts the output's position there (`rubraview_pal_audio_flush`, the ring being empty then).
  - `rubraview_media_position_running`: a running film's position is its picture's time while the clock is within half a second of that picture, and the clock (kept inside the file's length) otherwise. `media_tick` applies it after the frame loop; before the first picture since opening it is the clock when the sound is the master (`media_sought` keeps the place asked for after a seek until its picture lands).
  - A moving JPEG XL cut at the limits (768 MB, 4096 pictures) says "showing the first N pictures — the rest does not fit in memory" (`rubraview_pal_anim_cut`).
- Alternatives: always opening the reader twice instead of rewinding — a second parse of every film, slow over a network (RV-102's concern); showing nothing until the first picture is due — the picture ahead of its time does no harm and the position now tells the truth; counting the cut animation's pictures — it would mean reading them all.
- Consequences: subtitles, lyrics, the A-B repeat and the cue sheet follow the clock through a stretch without pictures. With the wall clock as master (no sound device) the first picture still moves the clock to its own time, so such a film starts at its first picture there: left as it was, not measured. FFmpeg's reader needed nothing but the position rule. A first picture between 1 s in and 200 samples of sound costs a second opening. Not exercised on the VM: the card path's second opening (no decoder on its card) and the restart of the heard position (after the second opening the sound began at 0).

## 2026-10-13: D-116 Where the Windows 11 menu package is registered, the registry's verb is not kept beside it (RV-104)

- Context: the owner, 2026-10-13: go on with the next. RV-104 was D-100's Explorer behaviour, never seen with a real pointer. Seen on the VM (Windows 11, build 26200, the MSI of 0.0.64 installed): under **Show more options** a picture's menu had "Rubraview" twice. With the registry's verb switched off (`LegacyDisable`) one was left, so the other is the package's: Windows 11 lists a package's items in the classic menu as well as in its own. D-86 wrote both for every user, taking the classic menu to be the registry's alone.
- Decision: when `rubraview_pal_shell_menu_register` has registered the package (the `BOTH` result) on Windows 11 (build 22000 or later, `RtlGetVersion`), it takes the classic verbs off every extension again, in HKLM and in this user's HKCU: the package carries both menus. Without the two files, or when Windows refuses the package, the registry's verbs stay as before. On Windows 10 both stay.
- Alternatives: keeping the registry's verb and hiding the package's item in the classic menu — an `IExplorerCommand` is not told which menu asks; leaving it — every MSI install shows the entry twice.
- Consequences: under **Show more options** the items now start the program once with the whole selection, as Windows 11's own menu does, where the registry's verbs started it once a file ("a window each" for "Open in a new window"). Another user's own HKCU registration, made before an administrator registered for every user, still shows twice for that user until they remove or re-register it; so does "Register for this user" made after it. That the package shows in the classic menu was seen on build 26200 only. Windows 10 with a registered package was not looked at.

## 2026-10-13: D-117 The information window says what the file holds, not what the codec handed over (RV-103)

- Context: the owner, 2026-10-13: go on with the next. RV-103 was what D-93..D-99 built and nobody had seen. On the VM (0.0.65, FFmpeg 9.0 DLLs beside it) four lines of the information window were wrong: a GIF's pixels read "8-bit grey"; a WebP with no profile in it read "Colour profile: embedded"; a Matroska film opened by FFmpeg read "Picture codec: 0x00000000"; and FFmpeg's streams had no "Decoded as" line, which D-95 promises for each.
- Decision:
  - A palette format (WIC's 1, 2, 4 and 8-bit indexed) is "indexed colour" whatever its channel count: WIC counts one channel for it, as for grey.
  - "Embedded" is said only when one of the frame's colour contexts is a profile with bytes in it (`frame_has_profile`). A context that only names a colour space, which Windows' WebP codec gives every file, is not a profile.
  - A stream whose container gives no four-letter code, or one that is not letters, is given one made of the codec's name (`rubraview_info_fourcc_or_name`: "h264" is H264, "vp9" VP9); a code that ends in blanks is written without them.
  - FFmpeg's played streams say "Decoded as": the frame's size as 32-bit BGRA, the header's rate and channels as 32-bit float, the words Media Foundation's block uses.
- Alternatives: the WebP profile read from the VP8X flag in the core — it is, in the WebP block below; the Picture block is the same for every format and asks the codec; the codec's long name in place of a code — the stream's block has it, this line is the short one.
- Consequences: any other picture for which Windows names a colour space without a profile reads "none" too (a JPEG with only EXIF's sRGB mark may be one: not looked at, in either build). As with Media Foundation, FFmpeg's "Decoded as" for sound is the header's format and does not follow a change found while decoding. Seen right on the VM and left as they are: a WebP decoded by Windows reads "32-bit colour with transparency" and 72 dpi whether or not it has an alpha channel (Windows' codec gives every WebP so); FFmpeg calls H.264 "lossy or lossless" (its own description of the codec).

## 2026-10-13: D-118 On FFmpeg a film's time starts where the file's does, and the sound is fed while pictures wait (RV-112)

- Context: the owner, 2026-10-13: make or fetch an HE-AAC MKV and see the sound fix through. Two public samples (HE-AAC with its core rate in the header, HE-AACv2) played right on both decoders. To meet a format that changes while decoding, a transport stream was made whose sound goes from 22050 Hz mono to 48000 Hz stereo after ten seconds. Windows' decoder played it; with FFmpeg chosen it stood still after a third of a second, and so did its first ten seconds alone, in 0.0.63 as in 0.0.66.
- Two causes, both in the FFmpeg backend and neither about the format:
  - A transport stream's time does not start at 0 (1.4 s as FFmpeg writes one, hours in a recording). The pictures kept the file's stamps while the sound device's clock began at 0, so the first picture waited for a time the clock reached only if the sound kept coming.
  - A transport stream holds a third of a second of pictures, then the sound for them. The decode thread decoded each packet as read: four picture slots filled, it waited on them (300 ms a picture, then dropped it), and the sound it had not yet read ran out — and with it the clock the pictures waited for.
- Decision:
  - A stream's stamp less the file's start (`AVFormatContext.start_time`) is the film's time (`stream_time`), for pictures, sound and the text subtitles read from the file; a seek adds it back.
  - Picture packets that cannot be decoded yet (no free slot) wait in a queue of 64 while reading goes on, as long as the sound waiting for the device is under a quarter of a second; with enough sound waiting, or while paused, nothing is read ahead. A full queue decodes as before (wait, then drop).
- Alternatives: more picture slots — each is a whole frame of memory, and a stream cut in larger blocks would need more again; a thread for the sound — a new thread for what an order of reading solves.
- Consequences: any file whose time starts elsewhere (TS, M2TS, a cut MKV) is shown from 0 on FFmpeg, as Media Foundation shows it. Up to 64 compressed pictures are held in memory. Not changed: when a file's sound begins later than its pictures, the device's clock still starts with the first sound (Media Foundation's backend restarts the heard position there since D-115; FFmpeg's does not). The sound fix of D-95 itself needed no change: see T170.

## 2026-10-13: D-119 A film's sound device is exchanged under a lock, and a switched track's device is as the old one was left (RV-112)

- Status: Accepted (owner, 2026-10-13: the plan `2026-10-13-RV-112-mf-audio-swap` approved, "계획대로 진행").
- Context: both media backends close the sound device and open another on the decode thread — Media Foundation's when the sound's format changes while decoding (D-95) or a track of another format is chosen, FFmpeg's on such a track switch — while the caller's thread asks the same device for its position, starts and stops it, sets its level and asks whether it has drained. Between the closing and the new pointer the caller could call into a device that was gone. Never seen to fail.
- Decision:
  - Each film has one `SRWLOCK` (`audio_lock`). The decode thread holds it exclusively for the whole exchange (close, free the ring, open, restore level and play state); the caller's thread holds it shared around every use of `audio`. The wish (playing, level) is written inside the shared hold, so a device opened meanwhile reads it afterwards. The device's own thread takes neither: no circle.
  - Reading the code for it showed a fault of FFmpeg's track switch: the device opened for a track of another rate or channel count was left as it is opened, silent and at full level, so that track was not heard and, the sound being the clock, the film stood. It is now set playing unless paused and given the level last asked (`audio_gain_millionths`, as Media Foundation's backend already kept).
- Alternatives: the exchange prepared outside the lock and only the pointers swapped inside — two devices open at once, and the ring is part of the film; an atomic pointer with the old device closed later — the caller's thread would still be inside it.
- Consequences: a call from the caller's thread waits while a device is being opened (once a change). The decode thread's own use between exchanges takes no lock (it is the only one that exchanges).

## 2026-10-13: D-120 The backlog's rest: every picture of a Matroska film, the first sound at its time, the format now played, three more detail blocks, stale temporary files

- Context: the owner, 2026-10-13: "백로그 다 진행". What RV-112 listed as known and left, and the two observations under Later.
- Found on the way, the largest of them: with Windows' decoder a Matroska film showed **every second picture only** (a film of 24 a second: 12). Windows' Matroska source names half the real rate in the stream's type; the reader's video processor, which D-107 switched on for software decoding in 0.0.56 (and the card's path always had), makes the pictures come at the named rate. 0.0.50 gave all 24 with the same source. MP4 and transport streams name their rate rightly and were whole.
- Decision:
  - The video processor is told to leave the rate alone (`MF_XVP_DISABLE_FRC` on the processor's attributes, reached through `IMFSourceReaderEx::GetTransformForStream`); the pictures keep the times the file gives them.
  - The rate shown, and the frame step that goes by it, is measured from the pictures' own times (`rubraview_rate_meter_add`: sixteen steps), and replaces the named one when they are more than a twentieth apart (`rubraview_media_rate_differs`); `picture_rate` in the backend's table, asked each tick.
  - FFmpeg's reader places the first sound after opening, a seek or a new device at that sound's own time (`audio_base`, `audio_begun`, as Media Foundation's does since D-115): a sound track that begins half a second after the pictures was heard half a second early.
  - `audio_format` in the backend's table gives the rate and channels played now; the information window's Sound line and the analyser go by it, each tick.
  - The information window has a block for TIFF and the camera files built on it (kind, directories, compression, predictor, colour, samples, layout, mosaic, camera, DNG version, what it carries), for AVIF / HEIF / Canon CR3 (brands, items, sequence, largest picture, AV1 or HEVC with profile, level, depth and chroma, transparency, colour, turned or mirrored) and for JPEG XL (bare or in boxes, size, depth, extra channels, animation, level, whether it holds a JPEG that can be had back). A picture read by our own AVIF or JPEG XL reader is named by its own format in the Picture block, not by the TIFF it is handed to Windows as.
  - Before a state file is written, the temporary files beside it of processes that no longer run are removed (`sweep_state_temps`, `rubraview_path_state_temp`); one whose process lives, this process's own, and any other `.tmp` are left.
- Alternatives: plain video processing first and the advanced one only for 10-bit films — the card's path needs the advanced one and would still lose pictures; doubling the named rate for Matroska — a guess; the stale files removed at start — they are found where they are written, and a write is when the folder is known.
- Consequences: the stream block still shows the rate the source names ("12.000 a second"); the Film block above it shows the measured one. Not seen: the card's path (the VM's card decodes nothing) — the same call is made there. A raw file's block describes its first directory, which is often its small preview. The first-key observation (a key right after a start ignored) did not show in ten starts with another window in front, and is closed.

## 2026-10-13: D-121 A review against D-32: numbers read by hand, sizes multiplied by hand, and comparisons written out go through proven or the one shared set

- Context: the owner, 2026-10-13: with the backlog empty, "코드 리뷰 및 proven 에 맞게 잘 짜여졌는지 확인". D-32 is the measure: proven for what it already solves (checked size arithmetic, number parsing, sorting), one set of string comparisons in `core.h`; `u8str_t`, the PCM ring, `malloc` on decoder threads and `snprintf` into fixed buffers stay.
- Found:
  - Nine places built a decimal number digit by digit with `value * 10 + digit` in a signed type: LRC time stamps and cue sheets (`lyrics.c`), VobSub time stamps and sizes (`vobsub.c`), the reading history (`history.c`), ComicInfo.xml (`comicinfo.c`). A long enough run of digits in such a file overflowed, which for a signed type is undefined. None went through `number.h`.
  - Thirty-five heap allocations multiplied a width, a height and a pixel size (or a count and an element size) inline, unchecked; the arena's side had `rubraview_arena_alloc_array` since D-32, the heap's had nothing.
  - `qsort` twice in `arcedit.c` where D-32 chose `proven_array_sort`; one private copy of the view comparison in `main.c`; twenty-three comparisons written as `len == N && memcmp(ptr, "literal", N) == 0`, each right, each with its length twice; `strcpy` eight times into one fixed buffer in `pal_gpu_resample_win32.c`.
- Decision:
  - `rubraview_digit_append` / `rubraview_digit_append_i32` (`number.h`): one more digit through `PROVEN_CKD_MUL` and `PROVEN_CKD_ADD`, staying at the type's largest value instead of overflowing. The nine places and D-120's own (`rubraview_path_state_temp`) use it.
  - `rubraview_malloc_product(a, b, c)` (`core.h`): the product through `PROVEN_CKD_MUL`, NULL when it does not fit. Every allocation whose size is a product uses it.
  - `proven_array_sort` in `arcedit.c`; `rubraview_u8_eq` and `rubraview_u8_eq_lit` for the comparisons; `snprintf` with the buffer's size for the eight copies.
- Kept, and why: seven arrays grown by hand with `realloc` (APNG frames, a job's volumes, a shell request's text, a folder listing, a moving JPEG XL's frames and one PNG buffer) — each lives on the heap across threads or past the frame, grows by doubling a count that memory bounds long before a size overflows, and a `proven_array` would want an allocator handed through code that has none; `strcmp` on C strings from the archive library; `memcpy`.
- Consequences: no behaviour changes for a well-formed file. A file with an absurd number in it reads as the type's largest value where it read as whatever the overflow left. Nothing was seen to fail before: the old loops were not run against such input.

## D-122: The Microsoft Store's Package, Built By Rubrapack (2026-10-14)

- Context: the owner registers as a publisher in the Microsoft Store and wants the viewer there; the package is to be built with rubrapack. Partner Center gives the product three values (identity name, publisher, publisher display name) which a package must carry exactly.
- Decision:
  - `resources/distribution/rubraview-store.toml`: one more rubrapack source, for an MSIX of the same folder the zip and the MSI are made of — the program, the manual, the notices and licences; a Start menu entry; the viewer's 26 file types as four kinds (picture, comic book, video, music). `scripts/package-store.sh` (`make store`, after `make package`) builds `dist/rubraview-v<version>-store.msix` and lints it.
  - The three values are not kept in the repository: the script reads them from the file `RUBRAVIEW_STORE_IDENTITY` names and passes them to rubrapack as definitions. They are not printed.
  - The Store refuses a version whose first part is 0 and keeps the fourth: the package's version is the program's with the first part one higher (0.0.70 is 1.0.70.0). The program's own version is not changed by this.
  - The package is not signed: the Store signs what it accepts. It is not uploaded to the GitHub release.
  - The file types are in the package's manifest because a packaged program's own registration (`--register-shell`) is written to the package's private registry, which Explorer does not read. `scripts/check-store.py` (in `project-check.sh`) fails when the source's list and `rubraview_shell_extensions()` differ.
- Not in this package (RV-113): Windows 11's own right-click menu (the menu DLL reads its items, with the program's full path, from a registry key the registration writes; a package needs them some other way, and a class id of its own beside the installed viewer's); the program does not know it is packaged, so Settings > Explorer still offers a registration that has no effect there; FFmpeg's DLLs.
- Consequences: three ways to get the viewer (zip or exe, MSI, Store). Whether Partner Center accepts the package is known only after an upload.

## D-123: The Slide Show's Stop And Delay In The Toolbox (2026-10-14)

- Context: the owner asked for a stop button while a slide show runs, and for the delay between slides to be set where a film's speed is, with the wheel over the button. The slide show's own tile was there ("Stop slides") but drew the slide-show sign, which does not say "stop"; the delay had keys only (`[`, `]`).
- Decision:
  - While the slide show runs its tile draws the stop sign (`rubraview_action_icon`).
  - A second tile in the `slideshow` profile, `interval_cycle`, whose face is the delay ("3 s", "2.5 s"). The wheel over it, or a drag up or down, moves the delay half a second a step, from half a second up; a tap goes round 1, 2, 3, 5 and 10 seconds (a delay that is none of them goes to 3 first). It is handled as the speed tile is (D-110): the tap is decided on release.
  - The profile's speed tile (`media_speed_cycle`) is left out while the slide show runs: the delay stands for it. A film's speed keys still work.
  - Every change of the delay, by key too, is said on screen ("slide delay 3.5 s").
- Consequences: the delay is still the session's (3 s at start), not a setting.

## D-124: The Toolbox Strip In Groups, The Name On Several Rows (2026-10-14)

- Context: the owner: the strip is to show its parts in order — the bar, the file's name on one row or several, then the icons a group a row, wrapped onto more rows where the strip is narrow. It was one run of up to forty buttons, eight a row, and a long name was cut.
- Decision:
  - A `group` line in the boxes document starts a new group in a toolbox profile; a tile carries its group. The built-in profiles are grouped: moving between files; playing; sound; size (zoom and fit); turning, layout and the slide show; files; the window. The slide show's two tiles are a group in front.
  - `rubraview_toolbox_layout_shaped`: each group starts a row and goes on to more rows when it is longer than the strip's columns (the grip's setting), with half a gutter more between two groups. The old `rubraview_toolbox_layout` is the same with one group.
  - The name takes one to three rows, measured as it is drawn (`strip_title_plan`, kept until the name, the width or the place's length changes). The place or the time stays at the right of the name's row when both fit; otherwise it has the last row to itself.
- Consequences: the strip is taller (a film's: six rows of buttons where it had four) and its buttons moved; within a group the order is the old one, but for the file group, which starts with Open and Info. A tile whose caption shows while pointed at keeps the name's rows, so the box does not jump.
- Not run: the detached toolbox window with a name of several rows (it uses the same layout and follows its size).
- 0.0.72: the place's row is one more than the name's three, never one of them — in 0.0.71 a name of three rows and a place shared the third row. A name longer than three rows is cut to the longest beginning that fits, with an ellipsis (the renderer has no clipping; the cut is found by measuring).
- 0.0.73 (owner, 2026-10-14): a film's and a song's first group is Play / Pause, Stop, five seconds back and forward, the file before and the file after, in that order; A-B, the speed and the repeat are the second group. The other profiles keep moving between files first.

## D-125: The Subtitle Window (2026-10-14)

- Context: the owner: a window that lists the subtitles one a row and goes to the one clicked, outside the viewer's window; several chosen and moved earlier or later by 0.1 s or by an amount typed; each edited; an embedded subtitle taken out as a file or one put into the film. Then: a check box before each row and one above for all or none; the buttons and the field for the seconds above the list. Planned as RV-115 in four stages; this is the first.
- Decision:
  - `toggle_subtitle_window` (`Shift+C`, a tile in the film's toolbox, Subtitles > List window): a window of its own owned by the viewer, as the file list window is. Rows are `ui_listwin`'s; what they hold and what a click does is `ui_subwin` (tested without a window).
  - A plain click on a row goes to the subtitle and leaves the boxes alone; the box, or `Ctrl` + click, switches one; `Shift` + click chooses a run; the box in the header, all or none. The row of the moment playing is the last subtitle begun, so the mark does not vanish between two.
  - Earlier / Later move the ticked cues by the seconds in the field (digits and one point; 0.1 as it comes), start and end together, not before the film's beginning; the track is kept in order of start, so a cue moved past its neighbour changes place and its tick goes with it. This is apart from `Z` / `X`, which move the whole track's offset.
  - The moved times are in memory only in this stage; the header says so. The owner's answers for the rest: saving patches the file in its own format with the styling kept and takes the subtitle's name, the file before renamed with a number beside it; a subtitle put into a film makes a new file of the film's own format; Matroska read and written by our own code.
- Consequences: a third list window in `main.c`. Picture subtitles (VobSub, PGS) are listed by time and can only be gone to. With a SAMI of several languages only the language on screen is listed and moved.
- Not run: touch; a list longer than the window scrolled by the wheel and left to follow again (the wheel in the VM test fell outside the window); picture subtitles in the list; a SAMI of two languages.

## D-126: A Subtitle Saved In Its Own Format, Only What Changed (2026-10-14)

- Context: RV-115 stage 2. The owner asked whether a subtitle could be saved in its own format with the styling kept and only the needed parts rewritten, and decided: the new file takes the subtitle's name, the one before is renamed and kept in the same folder, numbered so that no name is taken twice.
- Decision:
  - Each reader records where a cue stands in the file's text (`rubraview_subtitle_place_t`: the start time, the end time, the text with its markup): SubRip / WebVTT the two clocks of the arrow line and the lines under it; SubStation the Start, End and Text fields of a `Dialogue:` line; SAMI the number of its `<SYNC Start=>`, the number of the empty SYNC that closes it (none when the next caption closes it), and the words after its `<P ...>`. The track keeps the text read (`source`), its path and whether it was read in the machine's code page.
  - `rubraview_subtitle_patched` copies the source and replaces only the places of the cues marked `time_changed` or `text_changed`, times in the format's own writing; the same place asked for twice is written once, places that overlap refuse the save. With nothing changed the result is the source.
  - A text is edited as the file holds it, on one line, a line break shown and typed as `\N` in every format (`rubraview_subtitle_cue_typed` / `_retype`); written back it is the file's own line end (SubRip, WebVTT), `\N` (SubStation) or `<br>` (SAMI). The cue shows the result at once, read as the reader reads it. An edit that leaves nothing to show is refused.
  - Saving (`subs_save`): the file on disk must still be what was read (for a file not in UTF-8: the source encoded back must equal it), and the new text must be writable in that encoding; else nothing is written and it says why. Then the file is renamed `name.oldN.ext` (the first N free) and the new one written under its name; if writing fails the old one is put back. The track is read again from what was saved.
  - `name.oldN.ext` is not one of the film's subtitles (`rubraview_subtitle_discover`).
  - In the window: a second click on a row, `F2` or `Enter` edits; `Ctrl+S` or the Save button saves; a changed row is marked. `Enter` is no longer passed to the viewer from this window (there it turns to the next file, and the changes were gone — seen in the VM).
- Consequences: the subtitle cue and track structs are larger. A cue whose text is longer than the reader's 4096 bytes has no text place and cannot be edited. Unsaved changes are lost with the film or the track, said on screen but not asked.
- Not done (of the plan's stage 2): adding and removing a cue; editing a time as a number; writing the Z / X offset into the file; a SAMI cue moved past its neighbour is not moved in the file (it is read in order here; another player may want the file in order); the offer to save as UTF-8 when the encoding cannot hold a character.
- Not run: Korean typed through the IME into a row (keys were ASCII in the VM); WebVTT on the VM (unit test only); a file not readable back in its code page.

## D-127: Matroska Read By Our Own Code; A Film's Subtitles Taken Out (2026-10-14)

- Context: RV-115 stage 3. The owner: Matroska is read and written by our own code, and MP4 too (MIT, from the specifications); what is written is tried in other players (mpv or SMPlayer on the VM). And for the stage after: a film is changed only when approved, through a temporary copy compared with the original and checked, the original renamed and kept in its folder.
- Decision:
  - `matroska.c` / `matroska.h`, written from RFC 8794 (EBML) and RFC 9559 (Matroska) alone — no code of FFmpeg, libmatroska or GPAC was read. It takes bytes and a size (a mapping; a film is never copied into memory) and reads headers only. `rubraview_mkv_open`: the EBML head and DocType (`matroska`, `webm`), the first Segment, `TimestampScale`, the tracks (number, type, CodecID, CodecPrivate, Language / LanguageBCP47, Name, whether it has ContentEncodings). `rubraview_mkv_walk_next`: every block in the file's order — SimpleBlock, and BlockGroup with its BlockDuration — its track, time and bytes. Sizes written as unknown (a live recording's segment and clusters) are followed; an open cluster ends where a top-level element begins.
  - Every size in the file is checked against what is left (`PROVEN_CKD_ADD` / `_MUL`); a size past the end has what is left; a file cut short gives what was whole and then stops. The test cuts a file at every byte under ASan.
  - `S_TEXT/UTF8` is written as SubRip (numbered, a block without a length three seconds); `S_TEXT/ASS` / `SSA` as SubStation: the track's own header, then `Dialogue: Layer,Start,End,...` from each block's `ReadOrder,Layer,...`. Picture codecs, WebVTT and tracks with ContentEncodings are not taken out, and it says which.
  - `extract_subtitles` (the Take out button of the subtitle window, Subtitles > Take out of film): the film is mapped and walked eight milliseconds a frame with its share shown; the same action stops it; the files are written only when the walk is whole. Names: `film.<language>.srt|ass`, no language part for `und`, `.2` for a second of a language. A file of that name with the same bytes is left; another is renamed `.oldN` first (D-126). Then the film's subtitle list is made again and the first new file shown, unless a subtitle with unsaved changes is on.
  - mpv 0.41.0 (the project's own Windows build) is kept on the VM for trying files in another player.
- Consequences: a film's embedded text subtitles can be had without FFmpeg, as files. Playing an embedded track directly still goes through FFmpeg; that is not changed here. The walk reads the whole film once (there is no index of subtitle blocks), at the disk's speed.
- Not done: MP4; laced subtitle blocks and EBML-void-padded oddities beyond what the test builds; a second Segment in one file.
- Not run: a film of several gigabytes (the slices and Stop were seen only on a 4.5 MB film, which ends within a frame or two); a file made by mkvmerge (ffmpeg's muxer made the VM's film; unknown sizes were ffmpeg's `-live 1`, read on Linux only).

## D-128: A Subtitle Put Into A Matroska Film, Checked Before The Film Is Replaced (2026-10-14)

- Context: RV-115 stage 4. The owner: changing the film is dangerous — ask and get approval first; write a temporary copy, compare it with the original and make sure it is sound, then rename the original, give the temporary file the original's name, and keep the original where it was.
- Decision:
  - `rubraview_mkv_put_plan` lays the new file out as pieces, each a range of the film's bytes or of bytes made here: the EBML head, a new SeekHead, the film's Info, Chapters, Attachments and Tags as they were, its Tracks with one more TrackEntry (number after the last, a TrackUID, `S_TEXT/UTF8` or `S_TEXT/ASS` with the file's header as CodecPrivate, the language the file's name gives, the file's name as Name, not default), every cluster in its order, and new Cues at the end. The old SeekHead, Cues and Voids are left out. The size is known before a byte is written.
  - Each subtitle goes as a BlockGroup (Block and BlockDuration) inside the cluster its time falls in, before the first block not earlier than it; that cluster gets a new header and loses its CRC-32, its blocks are the film's bytes. A subtitle no cluster's 16-bit clock can carry, or one before the first cluster, gets a cluster of its own. The first layout put each subtitle in a cluster of its own between the film's: ffmpeg read it, but mpv landed two seconds late after a paused seek and showed no subtitle — inside the cluster, as a muxer puts it, both are right.
  - The Cues keep the film's points with their cluster positions moved and block positions moved where a cluster was rebuilt, and gain one point per subtitle with its block's place and duration (a player seeking into a subtitle finds it).
  - `rubraview_mkv_check_*` compares the new file with the film: its tracks are the film's and one more; every block of the film's tracks is there in the same order with the same time, length and bytes; the new track's blocks are the subtitles put in; the file is read to its end; every cue point leads to a cluster; the size is the planned one. The unit test changes one byte of a cluster and cuts one byte off: both are refused.
  - In the viewer: Put in film (the subtitle window) — the subtitle must be a SubRip or SubStation file with no unsaved change. The first press says what will happen and names the kept file; a second within six seconds goes on (Delete's idiom). The film is mapped; the new file is written as `film.mkv.rubraview-part` (not a film's extension, so no list shows it half written) with the platform's new piece-by-piece writer (`rubraview_pal_fs_writer_*`, `CREATE_NEW`: it never writes over a file), a slice a frame; then mapped and checked a slice a frame; then the film becomes `film.old1.mkv` (the first free number), the new file takes its name, and the folder is opened again on it. If the film cannot be renamed while playing it is closed and tried again; if the new file cannot take the name, the film is put back. Any failure, a stop, or closing the viewer removes the temporary file and leaves the film as it was. It needs free space for the new file and 64 MB.
  - WebM is refused (it holds only WebVTT subtitles); so are SAMI and WebVTT files for now.
- Consequences: the folder holds two films afterwards, and lists, players and the viewer's own page list show `film.old1.mkv` too — as the owner asked. Playing the embedded track in this viewer still needs FFmpeg (D-127); Take out or another player shows it without.
- Not run: a film of gigabytes (the slices, Stop and the progress on the button), a film made by mkvmerge, a film whose clusters carry CRC-32 (ffmpeg's default output had none here), a rename refused because the film is playing, a full disk.

## D-129: An MP4 Film's Subtitles Taken Out, By Our Own Code (2026-10-14)

- Context: RV-115, the MP4 half of taking out (the owner: MP4 by our own code as well, MIT, from the specifications).
- Decision:
  - `mp4.c` / `mp4.h`, written from ISO/IEC 14496-12 (boxes) and 3GPP TS 26.245 (timed text) alone. Boxes of 32-bit size, a 64-bit one (size 1) and "to the end" (size 0); only `moov/trak/mdia/minf/stbl` is descended. A track: `tkhd`'s id, `mdhd`'s timescale and language (both versions), `hdlr`'s handler, the first sample entry's format, and the tables `stts`, `stsc`, `stsz`, `stco` / `co64`, each count checked against its box. A `moof` or an `mvex` refuses the file (fragmented).
  - The samples of a track are walked through its chunks (`stsc` for how many a chunk holds, `stco` / `co64` for where, `stsz` for how long, `stts` for when). A `tx3g` sample is a 16-bit length, UTF-8 text and boxes of style: the text is written as a SubRip cue, its line ends as one; a sample of no text is a gap between subtitles and is passed over; UTF-16 text is not written. WebVTT, TTML, CEA-608 and QuickTime text are found and not taken out, and it says so.
  - Take out tries Matroska first, then MP4. An MP4's subtitle samples are few and their places known, so they are read at once rather than walked a slice a frame; the files are named and written as for Matroska (`film.kor.srt`), the same rule for a name already taken.
  - D-128's swap now opens the folder again on the film by its path, not its old place in the list (in date order the new film is the newest and the old one keeps its date). The Put in and Take out buttons answer whatever is on screen, so a press that cannot do anything says why (one of three VM runs of 0.0.77 started nothing, with no word: the film was likely not up yet).
- Consequences: the extracted SubRip equals FFmpeg's extraction from the same file. An edit list (`elst`) is not applied: FFmpeg's output starts its subtitle at zero and needs none; a file whose subtitle track is shifted by one would come out shifted.
- Not run: an MP4 made by another muxer than FFmpeg, one with an edit list on the subtitle, a QuickTime `.mov`.

## D-130: A Subtitle Put Into An MP4 Film, Nothing Of It Moved (2026-10-14)

- Context: RV-115, the last part: the owner's "the new film keeps its format" (an MP4 stays an MP4) and "MP4 by our own code"; D-128's rule (asked first, a checked temporary copy, the original renamed and kept) holds.
- Decision:
  - Nothing of the film moves, so no sample offset of any track has to be written again: the film's `moov` becomes a `free` box of the same size where it stands (its four letters are the only bytes that change); after the film's end come an `mdat` with the subtitle's samples and a new `moov` — the old one's boxes byte for byte (`mvhd`'s next track id raised past the new track), then a 3GPP text track as FFmpeg writes one: `tkhd` enabled, an edit list of the whole track, `mdhd` (1000 ticks a second, the language from the file name), `hdlr sbtl` named after the file, `nmhd`, a self-contained `dref`, a `tx3g` sample entry (centred at the bottom, white, Arial 16, its `ftab`), `stts` / `stsc` / `stsz` / `stco` (or `co64` past 4 GB) for one chunk.
  - The samples are the subtitle's words (any format the viewer reads, a SAMI's language on screen), a 16-bit length and UTF-8; a gap between two subtitles is an empty sample, so the track's time runs on; a subtitle that overlaps the next ends where the next begins. Markup does not go in (tx3g styles are boxes, not tags).
  - A film whose last box runs "to the end of the file" (size 0), a fragmented one, or one that does not end where its last box does, is refused.
  - `rubraview_mp4_check_*`: every byte of the film equal in the new file but the four letters `free` (compared a slice a frame); the new file read as an MP4 has the film's tracks with the same tables and one more; the new track's samples are where, when, how long and what the plan said; the size is the plan's.
  - In the viewer, Put in film tries Matroska and then MP4; the rest (two presses, the temporary file, the check, the swap) is D-128's.
- Consequences: the new MP4 is larger than the film by the old `moov` it keeps as `free` plus the new one (here 4.58 MB → 4.71 MB), and its head is at its end, so it does not start playing before it is all downloaded — the film's format is kept, its layout for streaming is not. Typing styles in SubRip (`<i>`) are lost in an MP4.
- Not run: an MP4 over 4 GB (`co64`), one with its `moov` at the start (moved there for streaming), one from another muxer, QuickTime `.mov`.

## D-131: The Subtitle Window's Leftovers — Changes Not Lost Unasked, Z / X Saved (2026-10-14)

- Context: RV-115's stage-2 leftovers. Changes not saved were dropped with a word on screen when the reader turned to another film or subtitle; the Z / X offset was kept for the film but never reached the file; a Matroska film with a SAMI or WebVTT on armed Put in film at the first press and refused only at the second.
- Decision:
  - `subs_may_leave`: with a cue moved or edited and not saved, whatever would drop it — `go_to_spread` to another page (so the keys, the tiles, the page bar and the next film after one ends), `open_path`, a set opened, a sibling archive, another subtitle (the list, the next-track key, CC, the subtitle box's X), Quit, the title bar's X and the system's close — is held once and said; the same within `RUBRAVIEW_CONFIRM_SECONDS` goes on. The idiom is the menu's two presses (`rubraview_confirm_t`), not a modal. The system's close is taken back by `rubraview_pal_window_keep_open`. The folder opened again after a delete or a swap is not held (the file is gone or changed already).
  - Save writes the offset in: `rubraview_subtitle_offset_folded` copies the cues moved by it (none before 0; a cue that would end before 0 ends at 0), marks them moved, and the patch writes every time; the offset is 0 after, the film's remembered one too. Save lights for an offset alone.
  - `putin_refusal` reads the film's name: `.webm` is refused, and `.mkv` / `.mk3d` with a subtitle that is not SubRip or SubStation is refused at the first press. The film's bytes still decide in `putin_begin`.
- Consequences: a film that ends with changes not saved stays on its last picture, saying so, instead of going on to the next. Shutting Windows down is not held.
- Not run: the window closed by Windows itself (log off), drag and drop of a file onto the viewer with changes not saved.
- Later the same day (0.0.81): the hold is a press's, and some goings are not presses. A film's end going on to the next and the slide show are held without arming (`subs_leave_unasked`): it stops there and says so, since nobody pressed and a second tick must not count as a second try. The page bar is held at its press, so the drag's steps after it do not count. A going let through passes the hold for a second (`subs_leave_through`), since one going can come by it twice. A subtitle inside the film is not offered Save in the words.

## D-132: The Boxes In One Order, Everything In The Menu, A Right-Click List (2026-10-14)

- Context: RV-116. The owner asked for the toolbox and the menu grouped and tidied, what the menu lacked put in, and a right click on the picture to offer what fits; then, while it was built: the slide show in the window as it is and its settings a right click away, slides skipped, the list window's R to follow the pointer, a check-all box on the playlist's bar, one Rotate button, hints on the floating boxes, and the titlebar's trigger band as tall as the bar.
- Decision:
  - The toolbox: every profile's groups in one order — going and playing, how it plays, sound, subtitles, view, turning, the file, the window. `Rot <` is gone from the strip (Rotate back stays in the menu, the right-click list and `Shift+R`).
  - The menu box by subject: On top, File (with Up a folder, Save a copy as, This file › Delete for good, Archive ›), Edit (Copy picture, Adjust picture, Save frame, Undo), Go (every turn of page), View (Zoom ›, Turn ›, Next layout, Next shape; the caption "0% real size" was wrong), Playback `when plays` (Seek › by 1, 5 and 30 s and frames; A-B by numbers; Mini player), Sound and Subtitles `when media`, Show (Slide show › with its delay, Toolbox ›), Help, Settings. `when plays` is new: a film, a song or an animation. The node limit is 256. The window nudges stay on their keys.
  - The boxes document gains `context <profile> ... end`: `item` and `group` lines, the toolbox's profile names. The right-click list (`ui_ctxmenu`) opens at the pointer, turned at the window's edges, a line between groups, grey rows by `rubraview_action_state`, Delete asked twice, arrows and `Enter`, `Esc` or a click away to close. A right click that is the subtitle box's, the curve's or the picker's keeps its meaning.
  - While the slide show runs, a right click opens its settings (`ui_slidepop`): the delay typed, or -/+ to the next half second; Cut / Fade / Slide / Zoom (Settings › Viewer › Turning a page); go round or stop on the last; pause, stop, full screen, close.
  - The slide show stays in the window as it is. It skipped: its spreads were counted once when the file opened and its place was its own, so a layout made again (a wide page found, a page left out) or a page turned by hand sent it past spreads; and a slide's time ran while its picture was still being read. Now it follows `layout.count` and the spread on screen (its delay and end kept), and a slide's time starts when its pages are drawn, failed or a film.
  - `copy_frame` (`Ctrl+C`) on a still picture copies the picture from its file at its own size, read in memory of its own.
  - `rubraview_box_hint`: after 0.6 s on a folded anchor's half, the pin, the grip or the seek bar, a line says what a click or a drag does. `Esc` folds an open, unpinned box before anything else (it closed the program).
  - The list window's R keeps the top-right corner under the pointer: the top and the right edge follow, the bottom and the left stay. The bar has a check-all box at its left, over the rows' boxes.
  - The titlebar comes when the pointer is anywhere in its own height: the trigger is never less than 36 px, whatever a settings file kept (they keep every value, so a new default alone would not reach anyone).
- Consequences: the menu is two levels for most things and fits the 4 x 4 box everywhere; a user's own boxes document without `context` lists gets none.
- Not run: a right click on a picture in an archive or a multipage file on the VM; the slide show with an animation or a film among its slides; the page bar's hints at more than one DPI.

## D-133: The Two File Lists Changed Alike, And A File's Own Right Click (2026-10-14)

- Context: RV-117. The owner: the window of its own (thumbnails) and the floating see-through list stay different in that, but take out, change, add and save alike; a right click on a file offers its whole path to the clipboard, Explorer with it selected, out of the list, and deleting it for real — warned and asked, to the recycle bin.
- Decision:
  - One editing path for both: the press, the drag of a row and its release, and the drawing of the bar and of a row's four buttons are shared; the file window's list is `own_window` (its frame moves, sizes and closes it). Both show the same list and the same checks.
  - The bar gains **Add** (both): files picked in the open dialog go to the end, by the rules of a drop (only what the viewer opens, nothing twice). The file window takes drops from Explorer as the floating list does.
  - `context listrow` in the boxes document: Open, Copy the whole path, Show in Explorer, Take out of the list, Delete the file... — for a folder's files or a playlist (not a book's pages). Delete asks in a Windows warning over the window it was asked from, No the default; yes moves the file to the recycle bin (a film playing from it is closed first) and the row leaves the list.
- Consequences: a folder's list changed by Add, Del, a take-out or a delete is from then on a playlist (D-111's rule). A delete from the list is not on `Ctrl+Z` (the file is in the recycle bin).
- Not run: a drop from Explorer onto the file window (no drag could be made on the VM); a delete of the film playing.

## D-134: Subtitles Added, Removed And Timed By Hand, Still Saved In Place (2026-10-14)

- Context: RV-115's leftovers the owner took as recommended: a cue added or taken out, and a time typed, in the subtitle window, saved by D-126's rule (the file copied, only what changed written).
- Decision:
  - The readers note each cue's whole block: a SubRip or WebVTT block through the blank line after it, a `Dialogue:` line with its line end, a SAMI caption from its SYNC to the next (the last one to `</BODY>`), and a SAMI caption's closing empty SYNC.
  - Removed: the cue is kept, unseen, marked; the save takes its block out (and a SAMI caption's closing SYNC). Added: a new cue, marked; the save writes it after the block of the nearest earlier cue of the file's own (or before the first), made from that block with its times and words in their places — its SubRip number, SubStation style, SAMI class, WebVTT settings come along; a last block with no blank line or no line end is set apart first. SubRip numbers are not counted again (only what changed is written; players do not read them). A SAMI caption made after one with a closing SYNC gets its own; one made before the first ends where the next caption starts.
  - A time typed: `start --> end`, read as the files write times (`1:02:03.45`, `02:03,5`, seconds); the end after the start; the cue moves to its place in order.
  - The window: `Insert` (a new subtitle at the film's moment, two seconds, its words typed at once), `Delete` (the ticked rows, or the row last clicked — the viewer's Delete, which deletes the film, does not reach it from here), `Ctrl+T` or a second click on the times.
  - Found on the way: a SAMI file's last caption had its words run on through `</BODY></SAMI>`, so editing that caption since 0.0.75 wrote over the file's closing tags. Its words and its block stop at `</BODY>` now.
- Later the same day, the last two leftovers:
  - SAMI is read in the order of its SYNCs: a caption whose new time puts it out of order with the captions that did not change is taken out where it was and written again; every SAMI piece written in (a caption, its closing empty SYNC, apart) goes before the first SYNC still in the file that starts later (a caption) or not earlier (a closing SYNC), so the SYNCs stay in order of time. Two captions made to overlap cannot both show in SAMI: the earlier one's closing SYNC ends the later one there.
  - A save whose file is in a code page that cannot hold a character typed is not refused outright: it says so and a second Save within six seconds writes the file as UTF-8 with its mark (`EF BB BF`); the file before is kept as always.
- Not run: SAMI with several languages added to on the VM; a WebVTT or SubStation file on the VM (unit tests only).

## D-135: The Arrow Keys Move A Zoomed Picture (2026-10-14)

- Context: the owner asked for the arrows to move the picture when it is zoomed. They had nothing on a picture since 2026-09-09 (taken off page turning on request); a film uses them for seeking and the volume.
- Decision: `[view]` binds Left, Right, Up and Down to `pan_left` / `pan_right` / `pan_up` / `pan_down`. A press shows what lies past the window's edge the arrow points to, a seventh of the window, never more than is hidden (`rubraview_pan_key_delta`); along an axis where the picture fits nothing moves, and nothing else happens (the arrows still turn no page). The picture's place is the spread's bounding box, turned as shown. In the webtoon strip Up and Down scroll it. A film's and an animation's arrows (`[media]`) are as they were.
- Not run: the webtoon strip and a two-page spread on the VM.

## D-136: At The First And Last, And What Came With It (2026-10-14)

- Context: the owner, one request after another while 0.0.85 was being finished: a setting for Next past the last page and Back before the first; the cursor gone over the settings window; the layout tile to say which layout it is; read ahead and keep behind up to 99; a choice in the settings that went backwards when clicked; two pages at 100 % cut at the edges; `.` and `,` for the next and previous file; the keys page to say what each action does.
- Decision:
  - **Settings › Files › At the first and last**: `say` (the default: "this is the last" / "this is the first", it stays), `next` (the next or previous archive beside it, or, for a folder, the next or previous folder beside it in natural order that holds a file the viewer opens; going back opens it at its last page), `round` (to the other end of what is open). An archive used to run into the next one silently, and a folder said nothing; both now follow the setting.
  - **The cursor**: it was hidden with `ShowCursor`, which hides it over every window of the program — the settings window too, where moving it brought nothing back; and the slide show hid it after 1.5 s even over its own settings or a list. Now `WM_SETCURSOR` hides it in the main window only, and not while the slide show's settings, a right-click list, the subtitle chooser, the settings, a panel, the list window or an open box is there.
  - **Layout**: its short names are the settings' (`single`, `dual`, `dual-rtl`, `book`, `book-rtl`, `webtoon`, `comic`, `comic-rtl`); the strip's name row says a hovered tile with its state ("Layout: book-rtl", "Crisp: on"); a change says "book-rtl: the cover alone, then two pages, right to left"; resting on the layout's tile says the same.
  - **Read ahead / keep behind**: up to 99 each (the memory cap up to 16 GB). Found on the way: every update of the ring set it back to 2 and 1, so the two settings never held; now the reader's numbers are kept and a fast slide show only widens them. The ring is cut to what the memory budget holds, nearest first, so no page is read only to be evicted.
  - **A choice clicked** goes on; only its `<` goes back (the left quarter of the row went back, and the word lay in it).
  - **Two pages at 100 % cut**: a frameless window maximized is made larger than the screen by its frame on each side, and the canvas ran off the screen; the client is the monitor's work area now (full screen is left as it is).
  - **`.` and `,`** are Next and Back too; in a multi-page file they turn its pages and go on past its ends; an animation's and a film's frames keep them.
  - **The keys page** says what a row's action does when the pointer rests on it, from `src/core/action_words.c`, generated from `check-actions.py`'s words (the same as the manual's key tables).
- Not run: `round` with more than one spread on the VM (the VM's layout was two pages); the strip's hint on a non-layout tile; a TIFF's pages with `.`.

## D-137: The Toolbox In Framed Groups; The Menu Box Below The Title Bar; 0 And 6 (2026-10-15)

- Context: the owner: the box button put the menu box where the title bar comes; the toolbox's groups each took a row of their own; "레이아웃이 바뀌어도 툴바 위치는 바뀌지 않도록"; the title bar's Size button sized from the bottom right while it sits top right; 4 is real size, so `Ctrl+0` can be `0`; Stretch from `Ctrl+1` to `6`.
- Decision:
  - **Groups wrap as words**: a group goes on the line while the line's buttons stay within `strip_columns` (8 as it comes; the grip changes it), else on the next; a group longer than a line has lines of its own. Each group sits in a rounded frame of its own colour (`COLOR_GROUP_FILL`, `COLOR_GROUP_BORDER`), `group_pad` inside it, `group_gap` between frames. The strip is as wide as its widest line, never narrower than one frame of `strip_columns`. The name's rows are measured on that width.
  - **An open box keeps its side**: `open_side` is decided once the grid is open (below the anchor when it fits, else above) and kept while it stays open; grown past the window's edge it is pulled inside instead of going to the other side. Folded or detached, it is forgotten.
  - **The menu box's home** is `gutter` below the title bar's height (`home_top`); a first start puts it there too (its share is taken from that place). Saved places are kept.
  - **Size** in the title bar is `SC_SIZE | WMSZ_TOPRIGHT`: the button stays under the pointer.
  - **Keys**: `0` → `zoom_reset`, `4` → `actual_size` only, `6` → `fit_stretch`; `Ctrl+0` and `Ctrl+1` are free. A keymap.ini of the reader's own keeps what it says.
- Consequences: the toolbox is shorter (an image's: five lines) and, with lines of two groups, a little wider than eight buttons. On the VM, changing the layout with `B` and with the layout tile did not move the toolbox in this build (nor did a saved place from an older test); the side kept is for what could still move it (a grid that grows past its side). Not seen: the reader's own case of it moving.

## D-138: The Menu From The Title Bar; A Slimmer Toolbox; Panels With An X; Export By Format; Size In Pixels (2026-10-15, RV-118)

- Context: the owner: two floating boxes are one too many — a three-line button at the title bar's left opens the menu under the bar, which stays; the unimportant toolbox buttons to the menu; the three zoom buttons one (real size, 20 % to 200 % by twenties; real size written on two rows); the fit buttons one going round, stretch with them; the toolbox's V draggable as T is, and both explained by a hint; Setup to the menu, the pin and full screen gone from the toolbox (the title bar has them); Export showing only its format's options; an X on Edit and every other panel; Edit's changes shown on the picture; Resize in pixels too. Answers (plan RV-118): the tiles as proposed, Smart in the fit round, one release.
- Decision:
  - **The menu**: with our title bar the menu box is headless: no anchor, pin or grip, no hover; `RUBRAVIEW_TITLEBAR_MENU` (three lines, the bar's left end, lit while open) and `Tab` open and fold it; its grid's top-left is (0, the bar's height); the bar is kept shown while it is open and shows the breadcrumb as its caption; a leaf chosen, `Esc`, or a click anywhere else folds it (that click does nothing more). With Windows' frame (Frameless off) there is no bar of ours, and the M box is as it was.
  - **The toolbox**: an image's: Prev, Next, First, Last | Zoom, Fit, Rotate | Layout, Slides | Open, List, Files, Info | Edit, Export — two lines of eight. The others likewise: Top, Setup and Full out of every profile; Zoom- / Zoom+ / Fit W / Fit H / Copy to / Move to / -10 / +10 / Strip / Flip out of those that had them (all in the menu, which also gains Next zoom and Next fit). `fit_cycle` goes window, width, height, smart, stretch, window; its tile names the fit in force. The zoom tile reads "Real\nsize" at 0 %. A caption longer than five letters is drawn smaller.
  - **Anchors**: either half of the toolbox's anchor is a handle (a press without a drag is the half's own click); the hints of T and v show open or folded.
  - **Panels**: an X a row tall at the title's right end closes any panel; the click outside and `Esc` still do.
  - **Export**: rows by `rubraview_export_rows(format, the file's name, lossless)` — JPEG: quality, progressive; PNG: level, colours; WebP: quality unless lossless, lossless, effort; privacy for JPEG, PNG, WebP, TIFF; GIF, BMP, ICO nothing; "as the file" is the file's own format. The panel is built again when the format or WebP's lossless changes.
  - **Adjust**: `Size: W x H px...` under Resize % opens a two-field box like A-B's; digits only, five at most; the other side follows the shape while the aspect lock is on (`rubraview_edit_resize_pair`); Enter sets the resize and rebuilds the panel. The preview, if not had at opening (a page job under way, the page not yet in), is asked for again every half second, twenty times at most; blur and sharpen are compared too.
- Consequences: the M box's place in layout.ini is still read and kept, for a frame of Windows'. The menu cannot be pinned open under the bar. The edit preview was seen working on the VM for a still JPEG and PNG (exposure, blur); what the owner saw not change was not reproduced, and the retry covers the one way found for it to be missing.

## 2026-10-15: D-139 No "On top" in the menu

- Status: Accepted (owner 2026-10-15: "메뉴에서 On top 항목을 지워주세요. 타이틀바에 이미 pin이 있어요")
- Decision: the menu's top-level "On top" entry (D-17) is removed; always on top toggles from the title bar's **Pin** and `Ctrl+Shift+T`.
- Also (owner, the same day: "그림 모드에서는 마우스 휠 버튼으로 이미지 다음/이전 장으로 넘어갈 수 있으면 좋겠네요"): the plain wheel turns pages on a picture or book page that fits (`wheel_turns_pages` in the pointer context: not media, not the strip), away from you the one before, reversing 2026-09-09. Fit Width still scrolls; a picture zoomed past the window takes nothing from the wheel, so one notch never nudges here and jumps there.
- Also ("Fit 버튼도 ... 현재 어떤 옵션인지 알려주게 ... 아이콘도 현재 옵션에 따라"): `fit_cycle`'s icon follows the fit (FitPage, Switch, Sort, LightningBolt, FullScreen; real size in words) over its short name; its hint is `rubraview_fit_tile_hint`, one string a fit.
- Consequences: the menu's top level starts with File. The same day (owner: "메뉴 버튼의 Information은 Info로 줄여주세요") `toggle_info` reads "Info" in the menu and in the right-click lists too, as on the toolbox.

## 2026-10-15: D-140 The crop typed; A-B's point just taken wins

- Status: Accepted (owner 2026-10-15: "크롭에 대해 좌표 입력해서 해당 위치를 자르거나, 그걸 이미지 위에서 지정할 수 있게 해 주세요"; "구간반복 시 뜨는 박스의 오른쪽 위에 취소를 위한 x 버튼 ... 현재 위치를 A 또는 B에 넣을 수 있어야 하고 ... 방금 입력한게 A 일때는 영상 마지막까지, 방금 입력한게 B일때는 영상 처음부터")
- Decision:
  - **Crop**: Adjust's second page has `Crop: x, y  W x H px...` under Crop ratio; it opens the pixel box with four fields (X, Y, W, H), `rubraview_edit_crop_set` takes them (the ratio becomes free; a corner outside or a size under 1 px is refused; a size past the edge is cut at it). The drag on the picture, which was there, now fills the box while it is open and the button says the cut.
  - **A-B**: `rubraview_ab_take(a, b, t, is_a, duration)`: a new A at or past B moves B to the end, 0.1 s short so the loop comes before the file ends (unset when the length is not known); a new B at or before A, or with no A, moves A to 0. It serves `[`, `]`, the A-B tile and the box. The box gains **A = now [** and **B = now ]**, a click on a half of it chooses that field, and an X at its top right; the pixel box has the X too.
- Consequences: "B must come after A" is no longer said for `]`; it remains for two typed numbers out of order, where neither was just taken.

## 2026-10-15: D-141 The wheel brings up the filmstrip

- Status: Accepted (owner 2026-10-15: "휠 돌려서 이미지 사이 이동할 때, 하단에 썸네일들이 좌우로 움직이면서 선택 가능하게 해 줘요")
- Decision:
  - A page turned by the wheel (D-139) shows the filmstrip over the foot of the picture for 2.5 s, then a 0.4 s fade; the pointer on it holds it. It does not move the picture up, as `F4`'s strip does.
  - It slides to keep the page in the middle (`rubraview_filmstrip_centre_offset`, `rubraview_filmstrip_glide`: most of the way in a fifth of a second); a short row sits in the middle (`rubraview_filmstrip_lead`).
  - Thumbnails come from a second thumbnail thread, the picker's kind (`strip_thumbs`, a generation per book or folder): a folder's file by its path, a page in a book by its bytes, three a pass and none far inside a streamed block; until one comes, the page itself if it is in memory, else its number.
  - A click on a thumbnail goes to its page (`rubraview_filmstrip_index_at`, `spread_for_chosen_page`); the wheel over the strip goes a page a notch. The toolbox drawn over it keeps its clicks.
  - `F4` keeps the strip up as before, now the same drawing, and kept across books (it was let go at each open).
- Consequences: the old strip drew only pages already decoded, stretched to the cell; thumbnails now keep their shape (the thread's are cut to a square, as the picker's are).

## 2026-10-15: D-142 A-B in hours, minutes and seconds; Crisp and Grid explained

- Status: Accepted (owner 2026-10-15: "구간반복 화면에서 시:분:초 각각 입력할 수도 있게 해 주세요"; "crisp와 grid에 대해 아이콘 위에 커서 올리면 툴팁으로 안내메시지 나오게 해 주세요")
- Decision:
  - The A-B box shows each point as three fields with their units: hours (whole), minutes (whole, past 59 adds up), seconds (up to three decimals). `rubraview_timecode_split` fills them (rounded to the millisecond); `rubraview_timecode_join` reads them (all empty: the point unset; a field not a number: refused, the box stays). `Tab` / `Shift+Tab` go through the six fields, `Up` / `Down` to the same field of the other point, `:` to the next field, a click to the field under it; a field just come to is replaced by the first digit. `[`, `]`, Left / Right, `\\` and the buttons work as before.
  - `rubraview_action_hint`: Crisp (`toggle_nearest`) and Grid (`toggle_pixel_grid`) say what they do when the pointer rests on them, in the menu or on a tile.
- Consequences: the box is taller (a title line clear of its X). One free-form timecode field is gone; `rubraview_parse_timecode` stays for the command line and the tests.

## 2026-10-16: D-143 The information bar says the name and the place

- Status: Accepted (owner 2026-10-16: "인포메이션 바에서 파일이름과, 현재 몇번째 파일인지 보이게 해 주세요. 좌측부터 파일 이름(너무 길면 처음부분부터 보여주다가 중간에 ...으로 그리고 마지막 10자 정도 보여주게.) 그리고 우측부터 현재 목록/폴더 안에 몇개의 파일이 있고 그중 몇번째인지, 해상도와 그밖의 주요 정보를 보여주게 해 주세요.")
- Decision: the bar's left is the page's name, whole when it fits, else the longest beginning that fits, "...", and its last ten characters (UTF-8 code points, `rubraview_middle_ellipsis`); its right is `rubraview_osd_right`: "3 / 120", width x height and zoom for a picture, the format in capitals from the name, the size ("2.4 MB"), "shown reduced". The size is read once a page. A film or a song shows its place, format and size.
- Consequences: this reverses 2026-09-29's "the name and the position are on the toolbox's line: not shown twice" for the bar, which is off until asked for.
- Amended (owner, the same day: "정보 막대에서 제일 오른쪽은 15/15의 순서고, 그 왼쪽이 해상도여야 할 것 같아요. 그리고 파일 형식은 불필요해서 정보막대에는요. 배율은 없애주세요."): the right half reads "shown reduced", the size, the resolution, and the place at the very right; the format and the zoom are left out.

## 2026-10-16: D-144 Subtitle sync by tenths, reset, and in sight

- Status: Accepted (owner 2026-10-16: "자막 싱크 보완 처리해 주세요", the three items offered: a reset, a finer step, the value in sight)
- Decision: `Shift+Z` / `Shift+X` (`subtitle_earlier_fine` / `subtitle_later_fine`) move the subtitles 0.1 s; `Alt+Z` (`subtitle_sync_reset`) sets the offset back to 0; Subtitles in the menu lists "Earlier 0.1 s", "Later 0.1 s", "Sync reset". The offset is kept to the millisecond (`rubraview_subtitle_shift`), so mixed steps come back to 0 exactly. The playback line under the toolbox's bar ends with "sub +0.6 s" while it is not 0; the OSD says "subtitles in the file's own time" at 0.
- Consequences: the keys are the implementer's picks (`Ctrl+Z` is Undo, so Alt+Z for the reset). The offset is still per film and written into the file only by the list window's Save (D-131).

## 2026-10-16: D-145 The open-file screen's details, sorting, Recent, and folders kept out without a limit (RV-119)

- Status: Accepted (owner 2026-10-16, the request and four answers: toggle "Select all" until all are picked; resolution and length read for rows on screen; Recent as a place on the open-file screen and in the menu; skip folders "무한히 넣을 수 있게 합시다. 고정이 아니라 더 많이요"). Plan `docs/plans/archive/2026-10-16-RV-119-picker-recent-details.md`.
- Decision:
  - **Toggle**: the action bar's last-but-one button reads "Select all" (picks every file, not folders, and turns Individual on) until every file is picked, then "Deselect all".
  - **Columns**: Name, Type (the extension), Size, Created, Modified, Resolution, Length. A narrow window lets Created go first, then Resolution, Length and Type, keeping 240 px for the name.
  - **Resolution, length**: carried back with each thumbnail (the thumbnail result gains the source's width, height and seconds); for a file, the shell's property store (image or video size, media duration); for a page in a book, WIC's frame size. Only rows asked for — those on screen — have them.
  - **Sorting**: a click on a column's name sorts by it rising, again falling (▲ / ▼ on the head); `..` and folders stay first; names break ties; a file whose resolution or length is not read yet goes last either way and does not move when it is read until the next click. Kept in `files.picker_sort` (as_folder | name | ... | length) and `files.picker_sort_desc`; `as_folder` is the folder's own order (Settings › Files › Sort by).
  - **Recent**: `::recent`, crumbs PC > Recent, `..` the PC page, a chip first after the favourites; File › Recent › "All recent files..." (`open_recent_list`). Thirty at most, newest first, each read from the disk; one gone is left out; no star.
  - **Folders kept out**: one hidden setting `recent.skip_dirs`, folders joined by '|'; a `table skip_dirs` on Files shows them and "+ add a folder" (Enter types or browses, Delete takes off). The settings document gains `hidden` (kept, saved, no row) and the window tables by name. A held path emptied is written empty, so the eight `skip_dir_N` moved into the list at start-up stay empty.
- Consequences: a stored sort applies to every folder and to Recent alike; "as_folder" in Settings goes back to the folder's order. The ▲ / ▼ glyphs need a font that has them (Segoe UI does).

## 2026-10-16: D-146 A copy or a move to any folder, made when new; the folders kept out taken off by mouse

- Status: Accepted (owner 2026-10-16, two answers: "다른 폴더 고르기 추가" and "줄 끝에 ✕ 추가"; the keys, the 0 and the second Enter are the implementer's picks).
- Context: the owner asked whether a new folder could be made right where files are copied or moved, and whether a folder kept out of Recent could be deleted; it could only be with Delete, and a copy or a move went only to the folders set in Settings.
- Decision:
  - **Another folder**: `copy_to_other_folder` (Shift+F6) and `move_to_other_folder` (Shift+F7), also Menu › File › This file and the picture's right-click list, and F6 / F7 while no folder is set for them, open the text box in the middle of the window holding the last folder used (`curation.other_dir`, hidden) or else the F6 / F7 folder. On the open-file screen, Move to / Copy to take `0` for it beside 1-9, and with no numbered folder set open it at once.
  - **New folders**: Enter on a folder that is there puts the files in it; on one that is not, it says so (`rubraview_target_folder_step` OFFER) and a second Enter on the same path makes it (MAKE); a file of that name is refused. Ctrl+O browses with the system's folder dialog.
  - **X**: each folder kept out has an X at its row's end; a click takes it off, as Delete does.
- Consequences: no folder is made by one stray Enter; a relative name is taken from the picker's folder or the file's own.

## 2026-10-16: D-147 Version 1.0.0; the Store's version is the program's

- Status: Accepted (owner 2026-10-16: "버젼도 이제 1.0.0 으로 올려주세요. MS Store 공개를 위해서요", and the answer "1.0.0.0, 그대로").
- Context: D-122 gave the Store package the program's version with the first number one higher, because the Store refuses a first number of 0 (0.0.70 was 1.0.70.0). At 1.0.0 that rule would give 2.0.0.0. RV-113's item (6) left this rule to be decided once the program reached 1.0.
- Decision: the program is 1.0.0. From 1.0 on, `scripts/package-store.sh` gives the Store package the program's own version plus a fourth number, 0 (1.0.0 is 1.0.0.0). A 0.x version keeps the old rule. The installer and the Store package are made with rubrapack 0.47.0, and `vendor/rubrapack/VENDORED.md` notes v0.47.0. Its files are the same as before.
- Consequences: the Store and the program show the same number. If a test package of 1.0.70.0 to 1.0.89.0 had been submitted to Partner Center, it would refuse 1.0.0.0 as lower; the owner says none was.

## 2026-10-16: D-148 The RFCs are private

- Status: Accepted (owner 2026-10-16: "readme에서 rfc 내용과, 공개된 rfc 등도 회수하고 삭제하고 비공개 폴더로 옮겨줘요", and "히스토리까지 지움").
- Context: D-69 made `docs/rfc` public with the source, the manual and the decisions.
- Decision: `docs/rfc` moves to the private repository; the READMEs no longer link to it; the allowlist no longer lets it in. The public history was rewritten without `docs/rfc` and pushed again, main and every tag; the releases stay on their tags.
- Consequences: every public commit hash changed; a clone made before 2026-10-16 still holds the RFCs. Comments in the source that name an RFC section stay, as references.

## 2026-10-16: D-149 Language packs: Korean, Japanese, Chinese and Persian

- Status: Accepted (owner 2026-10-16: "프로그램 자체의 한글팩 만들어 주시고 언어 바꾸는거 가능하게 해 주세요", "그리고 일본어 중국어 대만 등 주요 국가 번역도요", "번역에 페르시아어 추가해 주세요"; the plan's answers: files only, `auto`, the information window copies what is on screen, one release when all is done; the English text as the key is the implementer's pick).
- Context: every text the viewer showed was English; Korean existed only in Explorer's menu, the README and the installer (RV-114).
- Decision:
  - A pack is `lang/<code>.txt`, UTF-8, `"English" = "translation"` a line, `context "English" = ...` where one word needs two (`toolbox`, `menu`, `choice`, `unit`, `plural`). The English text is the key; a text not in the pack stays English (`rubraview_tr`, `T()`, `TU8()`, `TC()`, `N_()`).
  - A pack is data from outside: a line whose printf conversions differ from the English is refused, sizes are bounded, a broken line is skipped (`rubraview_lang_load`).
  - None is built in: `rubraview.exe` alone is English; the zip, the MSI and the Store package carry `lang\` beside it. The settings folder's `lang\` is read first.
  - `general.language` = `auto` (Windows' display language; `zh-TW/HK/MO` take Traditional, other Chinese Simplified) | `en` | `ko` | `ja` | `zh-hans` | `zh-hant` | `fa`, shown by each language's own name; a change applies at once (menus, the settings window, the title).
  - Wide characters take two cells of the settings grid (it already counted them so).
  - `scripts/check-lang.py` (in the project check) collects every marked text, the settings document's labels, choices and units, the boxes' captions and the actions' descriptions, and fails when a pack lacks one or holds one that is gone. 2018 texts at 1.1.0.
- Consequences: a text written later stays English until the packs get it (the check says so). Not translated: settings.ini and keymap.ini, command-line output and the diagnostics, file contents, format names, licence texts, the file dialogs' filter names. Persian is right-to-left; the windows are not mirrored, DirectWrite orders the letters. Explorer's own menu keeps its English and Korean.

## 2026-10-17: D-150 FFmpeg and language packs where the program's folder takes no files

- Status: Accepted (owner 2026-10-17: "개인적으로는 다른 위치의 파일들을 쓸 수 있게 하는게 좋을 듯 해요", "1. 외부 디렉토리 지정 2. rubraview 설치 디렉토리에다가 지정한 파일들 복사 이렇게 두가지 방식 다 쓸 수 있게 하면 좋겠어요. 언어팩도 마찬가지.", "언어팩은 그냥 import 만 가능하면 좋겠네요."; plan `2026-10-17-ffmpeg-folder`).
- Context: the Microsoft Store's package lives in a folder nobody can add to, and Program Files takes no files without an administrator; FFmpeg's DLLs and a user's language pack were found only beside `rubraview.exe`.
- Decision:
  - FFmpeg is looked for in three places, each taken whole (all five, loaded in the order they import one another, by full path, their own imports from that folder and System32) or not at all: beside the program, then the settings folder's `ffmpeg` (where Import puts them), then `video.ffmpeg_dir` (a folder the user names; quotes, spaces, trailing separators and `%VARIABLES%` taken off).
  - Settings › Video › **Import FFmpeg's DLLs...** asks for the folder (the zip's `bin`), checks the five of this build's version are there, and copies them beside the program, or into the settings folder's `ffmpeg` when that fails; each file is copied beside its target under another name and then takes its place.
  - Settings › General › **Import language packs...** copies chosen packs, only ones named as a language this build offers and that read, to `lang` beside the program or the settings folder's `lang` (already read first), and reloads the language. No folder setting for packs (the owner).
  - A failed FFmpeg load is no longer final for the run: the places are looked in again when they are given again (a setting changed, Import), so Import works without a restart while none is loaded. One that loaded holds for the run.
- Consequences: the user's own folder is trusted as the user's own settings file is. Messages about a missing FFmpeg point at Settings › Video › Import instead of "beside rubraview". A deny-write ACL on the program's own file stops the viewer opening at all (seen with 1.2.0 too); Program Files' ordinary permissions do not.

## 2026-10-17: D-151 Open with and the right-click menu chosen per extension; the Store's copy knows itself

- Status: Accepted (owner 2026-10-17: "다 추천대로 진행." — RFC-0005's answers, RV-113 (2)).
- Context: each extension had one switch for both parts (D-86), and the owner asked for Open with and the menu to be chosen apart (RFC-0005 §9). The Store's copy offered a registration that writes into its package's own registry, which Explorer never reads (D-122).
- Decision:
  - `shell.ext_<ext>` keeps meaning Open with; `shell.menu_<ext>` is new. A settings file without it starts the menu box as that extension's Open with box was. The two switches over all stay and take their column back when off; a column with nothing ticked is that part taken back.
  - The settings document's `pair` line puts a second toggle in the row before it (`pair shell.menu_jpg "Open with" "Right-click menu" = true wired`): a hidden setting the first one points at (`rubraview_setting_def_t.pair`). Left and right choose the box, Space ticks it, a click ticks the one under it; the box chosen stays from row to row.
  - Registration takes two lists: the file types for the Open with column, the classic menu and Windows 11's menu (its "On" list, already read by `rubraview_menu.dll`) for the menu column. As an administrator: `--menu-types=` beside `--types=`. The menu DLL is not changed.
  - `rubraview_pal_process_packaged` (GetCurrentPackageFamilyName): run from a package, Settings › Explorer shows **This copy** as the Store's, the Register / Remove / Remove everything rows say Windows has the types from the package instead of writing anything, and Settings › General shows the settings file in the package's LocalCache when it is there.
  - The settings store holds 224 values (was 160): 191 now.
- Consequences: RFC-0005 is accepted with every proposal (its §12); its text viewer (§1–§8, RV-121) is next. Windows 11's menu in the Store package (RV-113 (3)) needs no change in rubrapack, which has `[msix-extension] kind = "context-menu"`; it is still to do.

## 2026-10-17: D-152 The text viewer

- Status: Accepted (owner 2026-10-17: "텍스트뷰어부터 완전히 다 구현해 주세요" with the four ways of line breaks, the indents, auto-scroll whose speed changes while it runs, easy size and line spacing; "워드랩을 창 크기에 맞게 할 것인가 아닌가도 툴바에서 바로 조작할 수 있게요. 아이콘은 word wrap 으로 2줄로 표시"; RFC-0005 as proposed).
- Context: RFC-0005 §1–§8, accepted with D-151; the owner then gave the line breaks as four ways instead of the RFC's three.
- Decision:
  - `.txt`, `.log`, `.nfo`, `.md` are pages (`TEXT_FILTER`), in a folder and in an archive; a text page is read by `text_open` (main.c) when it comes on screen, as a film is, never by WIC.
  - `src/core/textenc.c`: the encodings of §2.1 and the guess of §2.2 — a mark, the 7-bit escapes, UTF-16 by its zeros, strict UTF-8, then CP949, Shift_JIS, EUC-JP, GBK, GB18030 and Big5 scored on the first 64 KB by where their characters fall (Hangul, kana, the hanzi rows each script uses most, their punctuation), a byte that is no character costing ten; within 5 % the reader's language wins; nothing scoring is CP1252 (CP437 for a `.nfo`). Decoding: UTF-8 and UTF-16 in core, the rest through `rubraview_pal_text_decode` (a code page). By hand (`E`) is kept per file in the history file (`path|encoding`).
  - `src/core/textview.c`: the breaks — `keep`, `one_line` (laid out in pieces of about 4 KB cut after a sentence), `no_blank`, `paragraphs` (a sentence's end and a run of breaks longer than the file's commonest; else a sentence's end before an indented line; else any sentence's end) — and `trim_lead`; a space joins lines unless either side is Han, kana or CJK punctuation. Each paragraph keeps where it began in the file, so the place survives a change of breaks and is what is kept for the next time.
  - Drawing: a paragraph is a DirectWrite layout (`rubraview_pal_text_block_*`), made when in view, freed past 400; heights are guessed until laid out; the view is held by its top paragraph and an offset, so heights found later do not move what is read.
  - Auto-scroll moves by the time since the last pass, in quarter pixels, its speed in lines a minute (`text.autoscroll_speed`, 2–600); `A` starts and stops it; while it runs `+`/`-`, the wheel and the arrows are its speed; a click stops it.
  - Keys in a `[text]` section consulted first on a text page; a `text` toolbox (Auto, Slower, Faster, A-, A+, Lines-, Lines+, Breaks, Indent, Word wrap, Find, Encoding) and right-click list; Settings › Text. Find reuses the typed box (`rename_is_find`).
  - The settings document holds 384 lines (was 256).
- Consequences: no editing; files over 64 MB refused; the HKSCS rows read as Big5; a heading line with no sentence's end is joined to the paragraph after it in `paragraphs` (as the owner put it: "only when").

## 2026-10-17: D-153 Windows 11's menu in the Store's package

- Status: Accepted (made by the rubrapack session at the owner's request; shipped in 1.5.0).
- Context: RV-113 (3), D-122: the Store's package had no Windows 11 right-click menu; the program's own menu DLL reads its items from a registry key the registration writes, which a package cannot use.
- Decision: `resources/distribution/rubraview-store.toml` declares seven top-level `[menu.*]` items, M1Open to M7Print, as `MENU_ITEMS` in `src/core/shellreq.c` has them, each `on` the extensions of its kinds (`SHELL_GROUPS`), each running `<flag> --whole %*` (Browse for one file only). rubrapack puts its own `rubrapack_menu.dll` into the package (`desktop4:FileExplorerContextMenus`, a `SurrogateServer` class per item); rubraview's code is unchanged. `scripts/check-store.py` compares each item with `MENU_ITEMS` and `SHELL_GROUPS`. IDs are letters and digits only (an "_" made Windows refuse the package, 0x80080204).
- Consequences: on the VM (Windows 11 26200, Korean, a test copy) each kind showed its own items in Korean under one entry, and Open on two pictures started one viewer with both. The real package's entry is "Rubraview", beside the MSI's own "Rubraview" sub-menu on a machine with both. Unlike rubraview's DLL, rubrapack's has no list-file fallback: a selection whose command line passes 32K characters does not start the viewer.

## 2026-10-17: D-154 Two copies on one machine

- Status: Accepted (owner 2026-10-17: "예 그렇게 해 주시고. 중복 설치 방지도 마찬가지로 루브라팩에도 요청해 주세요." — to tell the reader, and not to add a second Windows 11 menu).
- Context: the MSI's copy (with its own Windows 11 menu, D-116) and the Store's (with rubrapack's, D-153) can both be on one machine: two "Rubraview" entries in Windows 11's menu. A Store package runs nothing of ours when it is installed, so this is known only when a copy runs.
- Decision:
  - `rubraview_pal_shell_other_copies`: the MSI's copy by its UpgradeCode (`MsiEnumRelatedProducts`, msi.dll loaded by name); it is this copy when its registered menu (HKLM) runs this program, or, with nothing registered, when this program is under Program Files. The Store's copy: a package of the user's (`AppModel\Repository\Packages`) whose folder holds rubraview.exe, not the MSI's own menu package and not this one. No Store identity value is in the code.
  - Settings › Explorer › **Other copies** says which there are, and what follows. Where two Windows 11 menus show (the MSI's registered and a Store copy present), the reader is told once (`shell.told_twice`).
  - Registering for every user while a Store copy is there writes the classic menu and takes this copy's Windows 11 package off (`RUBRAVIEW_SHELL_MENU_CLASSIC_STORE`; exit code 5, which the installer's run counts as done): the Store's menu is the one.
  - rubrapack was asked (2026-10-17) for a list-file fallback in its menu DLL (the 32K limit of D-153) and for help at install time (a warning in the MSI, a menu item hidden by a marker); its answer decides what follows.
- Consequences: an MSI copy registered before a Store copy came keeps its Windows 11 menu until it is registered again or removed; the reader is told. A zip copy is not found by the others.

## 2026-10-17: D-155 Edit as steps; effects, colour, resize, information, batch, classify, settings explained

- Status: Accepted (owner 2026-10-17, plan `edit-selection` confirmed: rectangle and ellipse, a hard edge with an optional feather, the old file to the Recycle Bin, archives written again; then, the same day: resize, batch and colour after IrfanView's screens "그대로 배끼지 말고", effects "MIT로 구현하기 적절한 알고리즘", EXIF as far as IrfanView's page, image classification, settings tooltips and three Defaults, a font from Windows' own dialog — option A, the face only).
- Context: Edit was a set of sliders over the whole picture with one crop; the information window, the resize and the batch had less than IrfanView's; curation moved one file a key; some settings needed explaining.
- Decision:
  - Edit is a list of steps (`rubraview_edit_steps_t`), each on an area (all, a rectangle or an ellipse with a feather), applied in order for the preview (scaled) and the save (whole); undo / redo / reset until saved.
  - Effects, colour balance, automatic colour, the linear-light resampler and the batch's frames and watermark are our own code in core (MIT), tested on the host.
  - The batch window's choices are the run's command line (one option a token), so what is remembered, saved and run is one thing, read back by the same parser.
  - Classification sets files aside in memory and moves them at once on Copy all / Move all.
  - Settings help is text in the settings document (`help` lines), translated like the rest.
- Consequences: the preview of a pixel-sized effect or a feather is scaled to the preview's size; undo after a classification reaches the last 64 files; no text overlay in the batch (the PAL draws text on the screen only); DPI is not written into a resized file.

## 2026-10-17: D-156 Two copies, settled with rubrapack 0.48.0

- Status: Accepted (owner 2026-10-17: "둘 다 예" — the Store's identity in the public MSI, and Developer Mode on the VM to test the Store's package).
- Context: D-154 asked rubrapack for a list-file fallback and for help at install time; rubrapack 0.48.0 has `[menu.*] list`, `[menu.*] hide-when`, `[other-copy.ID]`.
- Decision:
  - The Store's seven items carry `list = "--paths-temp --paths-from=%L"` (a selection past 32K characters goes in a file the program reads and deletes) and `hide-when = "HKLM\\Software\\Rubraview\\Win11Menu\\Registered"`.
  - The program writes that value when its own Windows 11 menu package is registered (for every user) and deletes the key when it takes the package off; the MSI deletes the key at removal (`[registry.MenuMarkerGone] remove = true, on = "uninstall"`).
  - The MSI asks before a first install when the Store's copy is there (`[other-copy.Store]`, warn). The identity is given at build time from `RUBRAVIEW_STORE_IDENTITY` (`scripts/package.sh`, as `package-store.sh`); without it the table is left out and the build says so. The repository holds no identity.
- Consequences: one Windows 11 menu in every order seen on the VM (2026-10-17, Windows 11 26200, Korean, the Store package signed by a test certificate in its publisher's name): the MSI's registered first, then the Store's added — one entry, the MSI's; the MSI removed — the marker gone, the Store's entry shows; the MSI installed beside the Store's copy — the installer found it ("other copy Store is installed ... going on without a window" under `/qn`), and its registration, run as SYSTEM, cannot see a user's Store package, so it registers the MSI's menu and the marker hides the Store's: one entry again. From Settings, run as the user, D-154's step-aside still applies. The MSI built with the identity carries the Store's name and publisher.

## 2026-10-17: D-157 The text viewer's leftovers; words and a DPI written by the batch

- Status: Accepted (owner 2026-10-17: "RV134와 123 둘 다 진행 바랍니다").
- Decision:
  - RV-123: `text.autoscroll_mode` (smooth / pages) and `text.autoscroll_page_seconds` (a screen less one line, every N seconds; + / - change N); `text.headings` (off as it comes: the owner's rule as said joins a heading to the text after it) — a line of at most 30 columns, no sentence's end, a blank line before (or the file's start) and after; the information bar: the encoding and "% through"; `RUBRAVIEW_SHELL_TEXT` (`txt;log;nfo;md`) on Settings › Explorer (both columns off) and in the Store's package (Open and New window items, file types).
  - RV-134: the batch's text is drawn by GDI (grayscale antialiasing, white on black: one channel is the cover) into a GRAY8 mask, made a coloured layer with a soft shadow in core, and laid on as the watermark is but as wide as the picture allows; `rubraview_export_options_t.dpi` set on the WIC frame; a JPEG turned losslessly gets the DPI in its JFIF block, or is written the ordinary way when it has none.
- Consequences: seen on the VM — ISO-2022-KR, Johab, HZ and CP437 read (the first and the third guessed by themselves); headings alone; a screen every 2 s; "UTF-8, 27 % 읽음" on the bar; yellow words at the bottom right of each picture; 300, 200 and 150 dpi read back from JPEG and PNG. CNS 11643 not tried (no sample could be written). Text files in the picker and the strip are plain tiles with their names, no preview of their words. WebP has no DPI.

## 2026-10-17: D-158 Blue for what can be pressed; the recent files in a list window

- Status: Accepted (owner 2026-10-17: "설정에서 누를 수 있는 기능은 파란색 글씨와 밑줄로"; "recent files 가 너무 보기 안좋다... 목록창 띄워서... 전체삭제나 삭제(목록 상에서만)... 날짜나 용량, 위치" — the date is when it was opened).
- Decision:
  - Settings: an action line's `< ... >`, a button's `[ ... ]` and a path setting's `[...]` are drawn in `SETTINGS_LINK` with their words underlined (`settings_text_link`); the accent that headings used was blue, so headings are amber now (`SETTINGS_ACCENT`).
  - Recent: `open_recent_list` (now `Ctrl+Shift+R`) opens `recentwin`, a `rubraview_listwin_t` with its bar's Del and Save places as Remove and Clear all; each row its box, its X, the name, the time it was last opened, its size (read when the window opens; "gone" for a file no longer there, dimmed) and its folder. A removal is kept in `recent.ini` as `[removed-N]` (path, time): an entry no newer than its removal is dropped wherever lists are merged, so another viewer's copy does not bring it back; opening the file again makes it new; clearing forgets the removals.
- Consequences: seen on the VM — two ticked and removed, one by its X, the list as left after the viewer was started again, Clear all to nothing; the links under the settings' words. The open-file screen's Recent page is still there, as tiles.

## 2026-10-18: D-159 Text files' tiles; the toolbox's words in English

- Status: Accepted (owner 2026-10-18: "남은 것 진행"; "툴바 아이콘 위의 텍스트는 언제나 영어로 ... 툴팁이나 텍스트 메시지 등은 언어에 따라 맞춰서 하지만 아이콘 안의 텍스트만 영어로 해야 넘치지 않아요").
- Decision:
  - RV-135: the thumbnail worker makes a text file's tile itself (`text_page_small`): its first 4 KB, the encoding guessed as the viewer guesses it, wrapped by `rubraview_pal_text_mask_box` and drawn dark on light paper in the tile's own shape, kept sharp (no shrink to 96 px, no blur).
  - `toolbox_caption` runs with no language pack (`rubraview_lang_use(NULL)`, put back after): a tile's words, including the ones made for its state (Play / Pause, Wide alone, the fit's name), are English; the tooltip (`hint_with_keys`), the menus and the messages are translated as before.
  - Text (owner, 2026-10-18): `text_autoscroll` on `A, Space` (`text_screen_down` keeps `PageDown`); a click with no drag in the middle third of the window is auto-scroll (`text_release`), a drag a selection that stops it; the wheel moves the text while auto-scroll runs; `toggle_playlist` on the text toolbox; `,` `.` stay the general previous / next file.
- Consequences: seen on the VM (2026-10-18) — text tiles in the picker and the strip; the toolbox in English on Korean Windows with its tooltip in Korean; and, left from 1.6.0, the settings tooltip, the font dialog, and the Store's menu with 400 files whose paths are 36,800 characters: one command line of 210 characters with `--paths-temp --paths-from`, the viewer on "1/400", no list file left in TEMP. A Johab or CP437 file's tile is read as the guess reads it (the viewer's E or the setting chooses another).

## 2026-10-18: D-160 Edit's changes at once, onto the next picture, and to all

- Status: Accepted (owner 2026-10-18: "edit모드에서 뭔가 옵션값을 바꿨을 때 현재 선택영역(선택이 없으면 전체에)에 효과가 바로 적용 ... 다음 장으로 옮기면 ... undo 목록들이 그 바뀐 이미지에 그대로 적용되어 보이게 ... 파일에 효과가 적용되는건 아니고 보이는 것만 ... 재생목록 중 이미지 전체에 적용 버튼 ... 사용자가 지정한 접두사 아니면 접미사").
- Decision:
  - A live step: a slider (tones, balance, levels, blur, sharpen, the curve) or the effect is a step at once (`rubraview_edit_steps_set_last` while the kind and the area stay the same, a new step otherwise); Done (`Enter`), another kind, another selection, undo, a jump in the steps panel or reset close it, and the panel's values start again from nothing.
  - On a page turn the steps are rebased to the new picture's size (`rubraview_edit_steps_rebase`: areas, crops and resizes in proportion); shown only.
  - Edit to all (`RUBRAVIEW_LISTWIN_APPLY`): the rename box takes a pattern with one `*` (`edit.copy_name`, `*_edit` as it comes); a thread does the rebased steps to every picture of a folder or playlist and writes `<pattern>` beside each, in its format or PNG, never over a file (`rubraview_filing_target`). Not for an archive's pages.
  - With Edit open the floating list is placed left of the panel and under the curve box, and a press inside it is its own before the selection's.
- Consequences: seen on the VM (2026-10-18) — saturation grey at once; exposure after Enter a second step; `Ctrl+Z` took off only the exposure; the next picture shown grey; Edit to all wrote `photo1_edit.jpg`, `photo2_edit.jpg`, `small_edit.png` (mean saturation 0), originals unchanged, the list refreshed to six. The rename box is set left of the Edit panel while it is open.

## 2026-10-18: D-161 Recent files as a floating list; settings readable in every language; folders without thumbnails

- Status: Accepted (owner 2026-10-18: "파일 매뉴의 최근 파일들을 메뉴 박스에서 저렇게 보게 하지 말아주시고 ... P키 누르면 나오는 재생목록으로요"; "설정 화면에서 설명이 제대로 워드랩이 되지 않고 ... 클릭가능한 개체인데도 파란색 글씨와 밑줄이 적용이 안된 항목들"; "썸네일을 안보여주는 폴더도 최근 파일에 안보이는 폴더처럼"; "클릭하면 바뀌는 옵션들도 ... URL 링크처럼"; "다른 언어와 다른 글꼴로 표시할 때, 설정창 하단의 링크가 ... 잘리거나"; "메뉴의 항목들 ... 글자 크기가 자동으로 조절 ... 번역들은 특별히 짧게"; "하단에 나오는 버튼들은 상단으로").
- Decision:
  - File's `menu "Recent"` (the files, All recent files..., Clear this list) is one item, `open_recent_list` "Recent files...", which opens `recentwin` — the floating `rubraview_listwin_t` the playlist is.
  - Settings: a note is wrapped (`note_row`: at a space, or before / after a wide character; a word longer than a row cut) and its line is as many rows as that; the rows are `RUBRAVIEW_SETTINGS_TOP_ROWS` (the title, the buttons at `RUBRAVIEW_SETTINGS_BUTTON_ROW`, a blank row), then the page, then the message row; the cell's height is the tallest of Consolas and a Korean, Japanese, Chinese and Persian sample, and half a row is left under the last; a switch's and a pair's boxes, a choice's `< >`, a slider's bar, an extension table's boxes and the other pages are drawn as links.
  - `thumbs.skip_dirs` (hidden, `table thumb_dirs`): the folder-list code takes either list (`FOLDER_LISTS`); the picker and the filmstrip ask no thumbnail for a file in or under one, and the filmstrip does not show a page already read there.
  - A tile's caption is made smaller (to 55 %) until it fits, each word whole on its line (a Korean word held by word joiners; Chinese and Japanese break anywhere), sizes remembered; the long menu words shortened in the five packs.
  - Help (owner, 2026-10-18: "F1 키 도움말 맨 위에 현재 버젼과 언제 릴리즈 되었는지 ... 깃허브 프로젝트 링크도 클릭할 수 있게"): three rows above the keys — "Rubraview <version>, released <date>" (`RUBRAVIEW_RELEASE_DATE` in `version.h`, stamped by the release), `RUBRAVIEW_PROJECT_URL` drawn as a link that `rubraview_pal_shell_open_web` opens, a blank row.
  - RV-136 (one UI font, a font picker of our own) is next, a release of its own.
- Consequences: seen on the VM (2026-10-18) — the menu's File with Recent files... opening the floating list; the open-file screen and the filmstrip with plain tiles in the kept-out folder, pictures elsewhere; both folder lists added to and taken from, each with its message; Settings in Korean, Japanese and Persian with the buttons at the top, links, wrapped notes; the File menu's tiles in Korean, Japanese and Persian inside their boxes (Japanese breaks within words, as it may); the help window's first rows, and its link opening the browser.

## 2026-10-18: D-162 One UI font; a font picker of our own; View and Screen apart

- Status: Accepted (owner 2026-10-18: "글꼴 선택 시에 굵기와 꾸미기(이탤릭 등)등도 영향을 미치게 ... 효율적이고 용량 적은 글꼴 선택기를 우리 인터페이스에 어울리게 ... 화면에 떠있는 것들만 실시간으로 교체 ... 글꼴 제목 오른쪽에 한국어 영어 예시"; "프로그램 모든 ui에 쓰는 글꼴을 통일하여, 이를 general 에서 지정 ... 기본은 segoe ui"; "이름 오른쪽에 보여주는 글자는 알파벳 I i l a o O 숫자 1 0 이 들어가야 하고 현재 언어설정에 선택된 언어의 글자"; "파일 메뉴에서 보기 항목이 2개에요").
- Decision:
  - A font setting holds `Family[, Weight][, Italic]` (`fontspec.c`: read from the end, the nine named weights, `Italic` / `Oblique`); `rubraview_text_style_t` and the renderer's set font carry the weight and italic.
  - `general.ui_font` (path, wired, empty is Segoe UI) is each renderer's base face (`rubraview_pal_render_set_ui_font`), set on every window's renderer when made and when settings take effect; a face set for a while (subtitles) goes back to it. The settings and help windows draw their grid in Consolas and keep it.
  - The picker (`fontpick_*` in `main.c`), a window owned by the settings: `rubraview_pal_font_families` (DirectWrite's system collection, the user's language's name shown and the English one kept, `@` faces left out, sorted); the words typed filter by either name and choose the first that begins with them; the sample is `Iil1 aoO0 ` and `T("Abc")` (한글, かな漢字, 汉字, 漢字, فارسی); a row is drawn in its own face once seen, six new ones a frame, the rest in the program's face until then; weight `<` `>`, Italic, a preview, Default, OK, Cancel; Enter / a double click keeps, Esc leaves. Windows' `ChooseFont` is no longer called.
  - The root menu's "Show" is "Screen" (화면, 画面, 画面, 畫面, صفحه); "Show" stays the Toolbox's item.
- Consequences: seen on the VM (2026-10-18) — 132 families listed, their samples in their own faces; "mal" chose 맑은 고딕, Ctrl+B Bold, Enter kept "Malgun Gothic, Bold" and the menu turned to it; "Georgia, Bold, Italic" in the text viewer; the root menu 보기 and 화면. Not seen: the subtitles in a chosen weight, a machine with thousands of fonts.

## 2026-10-18: D-163 Edit in a window of its own; the change list

- Status: Accepted (owner 2026-10-18: "edit 창은 메인 창 내부가 아니라 설정창처럼 외부에 독립된 모달리스 창으로 ... 가로폭이 좁은 창과 넓은 창 둘 다에 따라 ... 가변적으로 최적화된 모양"; the plan's layouts and the preview in the viewer only ("3단계 배치", "메인 창에만"); "edit가 어떤 변화들의 중첩으로 ... 사본 만들기나 원본에 적용하기를 변화 목록에서 선택하면, 일괄적으로 재생목록의 모든 파일들에"; "각각의 '변화'들은 서로 순서가 바뀌거나 체크박스로 선택해서 삭제될 수 있으면"). Plan: `docs/plans/archive/2026-10-18-edit-window.md`.
- Decision:
  - `ui_panel`: a bare panel (no title or X) in up to four columns from rows the caller names, each column scrolled by itself; spacer rows of a given height for the caller to draw in.
  - The Edit window (`edit_window`, its renderer): Edit's rows built per width band (under 560, 560 to 939, 940 DIPs and over: one, two, three columns), with spacers for the curve, the selection's numbers and the change list; drawn by the viewer's own drawing code on its renderer; its presses, drags, wheel and keys from its own events, Esc closing Edit and other keys going to the viewer; the viewer's paths do not ask Edit's boxes while it is open; a value or a name typed for Edit is asked in it. Without the window (it could not be made) Edit is the panel in the viewer as before.
  - The change list: `rubraview_edit_steps_move` / `_remove` (the undone steps go first; each step's area, and a crop's rectangle, put in proportion to the size it is now made on); rows as the playlist's (box, x, arrows); a step named by what it moved.
  - Apply to every original: the D-160 job with `over`: each picture written beside itself, the original to the Recycle Bin, the new file in its place; two presses within five seconds; afterwards the steps are cleared, the pages and Edit's preview read again.
- Consequences: seen on the VM (2026-10-18) — the three layouts at 1020, 780 and 440 pixels; a slider dragged and a value typed in the Edit window changing the picture; two changes, the second moved up, the first ticked and removed, Ctrl+Z, Esc; copies made with `*_edit`; the originals written over with the picture read again. Making copies first and then applying to every original also applies to the copies, since the list then holds them. Not seen: the typing box's width in a narrow window, a picture inside an archive.

## 2026-10-18: D-164 An area chosen after its button; Edits; common filters by kind; keys on the tiles

- Status: Accepted (owner 2026-10-18: "edit 에 영역 선택 버튼을 보기 좋은 곳에 놓고 그걸 누른 다음에 이미지 보는 창에서 드래그 ... 선택 상태일 때는 커서 모양을 바꾸는"; "선택 영역 곧바로 잘라서 클립보드에 복사"; "선택 영역 고르는 버튼을 편집 창의 좌상단 최상위로 ... 그 다음이 변화 목록 ... 영어권 사용자 입장에서 적절한 어휘로"; "흑백 그레이스케일 디더링 색상감소(정해진 수의 색상만) 모자이크 같은 필터 ... 쉽게 구현할 수 있는 보편적인 필터"; "카테고리별로 묶어서 표시"; "모든 아이콘의 툴팁에 그리고 툴바에 표시되는 텍스트에 현재 설정된 단축키"; "선택영역 지정하는 버튼을 누르기 전에는 드래그로 영역 지정이 안되게"; and from the last report: copies left out of the list-wide jobs, a change dragged in the list).
- Decision:
  - `sel_mode` (the button `PANEL_SEL_MODE`, in the Edit window and in the panel alike): only then does a press on the picture start or change a selection; the viewer's pointer is a cross (`rubraview_pal_window_set_cursor_shape`); Esc in either window stops choosing first. Otherwise the viewer's drag and wheel are its own.
  - The Edit window's first rows are the area buttons, then the edits (the list's word "Edits": each item is an area with one change, reordered and removed, which "History" and "Layers" would misname), then the curve.
  - `edit_copy_area`: the page read at its own size, the steps in force applied, cut to the area (an ellipse's outside made clear), put on the clipboard as BGRA.
  - `rubraview_edit_steps_move_to` (neighbour by neighbour, areas kept in proportion) for a row dragged by its name; a press without a drag is the click it was.
  - `edit_is_copy_name`: a picture whose stem matches `edit.copy_name` (`*_edit` as it comes) is left out of Copies of every picture and Apply to every original.
  - Effects: threshold, Floyd-Steinberg dither, a median-cut palette of 2 to 256 (dithered or not), a pencil sketch (grey dodged by its blurred negative); five kinds (`rubraview_effect_group_*`) and two rows, the kind then its effects.
  - Keys: a toolbox tile's caption is its words over its first key (the fit tile, which has none of its own, the key of the fit it shows); the layout and fit tiles' tooltips, the boxes' anchors and the pin's say their keys.
  - RV-138 (filter plug-ins: `.8bf`, a C interface of our own, Paint.NET's weighed), RV-139 (saving JPEG XL and AVIF), RV-140 (more saving choices) recorded for later.
  - In Edit (owner, 2026-10-18: "에디트 상태에서 동작해야 할 버튼과 아닌 버튼을 구분하고, 작동 안하는건 에디트 상태에서는 안보이게 ... 파일 목록과 내보내기는 동작 ... 파일 이동하는 버튼도요. 단 이미지 사이에서만 ... 동영상에서는 정지 상태에서만 edit"): `edit_denies` (another view of the page, a show, another screen, the file changed or moved, a film's or a text's controls) hides those tiles and answers those keys with a message; turning goes to the next picture, passing films, sounds and texts; Export from Edit carries the steps (`export_from_edit`) and Edit opens again with them (`edit_kept`); E on a paused film saves the frame beside it (as Save frame does) and Edit opens on that picture once it is on screen.
- Consequences: seen on the VM (2026-10-18) — the choose button first, no area without it, two mosaic edits on two areas, the area (187 x 225) on the clipboard, an earlier `*_edit` copy left out (the new copy named `p0_edit-1`); the toolbox's keys under the words (First Home, Wide alone Shift+B, Fit 1) and in the anchors' tooltips; in Edit the rotate, layout, wide, slides and picker tiles gone, `.` from a.png to c.png past a film and to e.png past a text; Export from Edit wrote `e_edit.png` grey and Edit came back with its edit; E on a paused film saved `b_clip_00-01-208.png` and Edit opened on it, `.` then went on to c.png. The pointer's cross is not in the screenshots (Windows leaves the pointer out), so it was not seen; the dragged reorder was checked by its unit test (the two rows had the same words).

## 2026-10-18: D-165 Memory by use (RFC-0006, RV-141)

- Status: Accepted (owner 2026-10-18: "arena에 stack으로 만든 pool을 복합 적용하여, 각 타입들로 따로 pool을 두어 ... 어떤 한계가 넘으면 재시작을 권유 ... 아레나는 힙으로 할당 ... 기존 아레나를 새 아레나로 옮기는 기능 ... 용도에 따라 아레나 공간을 분할 ... RFC로 계획부터"; "힙이 필요하면 아레나에 집착말고 힙을 쓰세요").
- Decision:
  - `memory.c`:
    - regions of heap chunks that move on to a new arena and count what they hold;
    - type pools: proven's pool, a stack of freed items, over a region or the heap;
    - block pools; scratch blocks of 1, 4, 16 and 64 MB, larger ones malloc'd and freed;
    - `rubraview_mem_t` with `persist` (the app arena), `media`, `bgm`, `recent[2]`, `windows` and `scratch`;
    - pressure levels.
  - Moved off the session arena:
    - a song's head, tags, words and sheet → `media`, reset per track; background music takes the region whole (`media` and `bgm` swapped);
    - its next track → `bgm`;
    - `recent.ini` → the idle half, the list rehomed there;
    - a language pack read, the settings file read to merge → scratch;
    - eight windows that open and close → a 1 MB block each, given back after their renderer and window.
  - `app_keep` refuses (empty, `full` set) instead of handing back the text it was given.
  - `edit_copy_area` uses two lanes; buffer sizes through `rubraview_size_product`, `picture_bytes` and `bytes_scaled`, `SIZE_MAX` on overflow.
  - A restart offered once when `persist` passes 512 MB, or all held passes 1.5 GB (`debug.memory_restart_mb` for a test). Y writes the settings and starts `--new-instance <file on screen>`, then closes after `subs_may_leave`. Settings › Cache has the figures and the action.
- Consequences: seen on the VM (2026-10-18), all under full page heap (GlobalFlag 0x02000000, PageHeapFlags 3, removed after):
  - thirty 2.9 MB songs turned through: session 0 MB, a track 2 MB, 108 MB held, before and after. Before the swap it was 33 MB and 43 MB, which is how the swap was found.
  - Edit opened and closed twenty times: no window block left, 93 MB held.
  - the restart offered by the test setting, Y: a new process on the same file, the old one gone.
  - No break in Settings, music, Edit or the restart.
  - The review's claim that the arena filled and failed was wrong (`arena_refill` moved on); the fault was growth that was never given back.

## 2026-10-18: D-166 Memory left over from RFC-0006, SAMI entities, the restart's page, saving choices (RV-140)

- Status: Accepted (owner 2026-10-18: "하지 않은 것들과 다음 선택지 모두 한번에 처리하고, &nbsp;같은 html 이스케이프 문자가 smi에 있으면 잘 처리 바라요"; the choices were the restart's page, RFC-0006 §6, and RV-140).
- Decision:
  - Memory (RFC-0006 §6):
    - `rubraview_halves_t`, two regions in turn, for `settings` (settings.ini as written, and the curation folders read from it) and `subs`.
    - The film's subtitle: read, edited and timed in the half in use; Save writes and reads back into the other, then swaps. Both are emptied when the subtitle is put away (another chosen, the film closed). A generation number keeps the subtitle box's layout and the list's rows from taking a new track at an old address for the old one.
    - `tracks_prepare` lists the folder and looks into each subtitle file in scratch, keeping only the paths and languages' names.
    - What is kept from scratch is copied before the block is given back: proven's pool writes its links into a block it takes back. Found on the VM, where every subtitle was lost.
    - `settings_follow`'s own parse stays in `persist`: it runs only when another viewer writes.
  - SAMI: `strip_markup_as` in HTML mode reads entities: the five of HTML 4 (also without `;`), `&apos;`, `&#N;` / `&#xH;` (not 0, surrogates or past U+10FFFF), and a dozen typographic ones. `&nbsp;` is U+00A0, not folded with spaces, dropped at the start of a line and the end. A caption is a blank by its source (only `&nbsp;`, tags and white space), so a caption of `&amp;` is words. The edit box and the file keep the file's own text.
  - `--page=N` (1 the first), taken by the first thing opened, with no offer to resume, and only by a book: in a folder the file named is the page. `restart_now` adds it for a source that is not a folder and a page past the first.
  - Room asked of `subs` by the data: a cue added or the offset folded, the cues once more and 1 MB; a line typed, 256 KB; a save, eight times the file and twice that. `settings`' half, 4 MB.
  - RV-140, what WIC, jpegtran and libwebp take: see SPEC §10.
    - JPEG's optimised tables and restart markers are a second, lossless pass with progressive (`rubraview_jpegtran_rewrite`).
    - A palette is `IWICPalette_InitializeFromBitmap` of the size asked, with the converter's dither or none; a PNG takes the smallest indexed depth that holds it.
  - Not done, said so (the writers do not take them, or they are their own work): a target file size; keeping EXIF / ICC / comments one by one; 16-bit and grey-with-alpha PNG; a transparent colour; TIFF CMYK; WebP presets; the batch window's own rows for these (the command line has them). A JPEG exported with only Privacy clean is cut, not encoded again (§3.10's strip), so its tables and restart markers stay as they were.
  - `vendor/libjpeg-turbo/jconfigint.h` (our own hand-written file): `HAVE_BUILTIN_CTZL` only where `__SIZEOF_LONG__ == __SIZEOF_SIZE_T__`. On 64-bit Windows `__builtin_ctzl` cut jcphuff's 64-bit bitmaps to 32 bits, and every progressive JPEG failed ("DCT coefficient out of range"), since RV-108.
- Consequences: seen on the VM (2026-10-18), all under full page heap (removed after):
  - each new option written by `--batch` and read back from its bytes:
    - PNG: 16 colours → 4 bits, Adam7, palette of 16; 2 → 1 bit; 256 → 8 bits, palette of 256;
    - GIF: a local table of 32;
    - BMP: 8 bits with 64 used; 24; 32;
    - TIFF compression: 5, 8, 1;
    - JPEG: one component for grey; sampling 22/21/11; optimised 25,555 → 23,920 B; DRI 40 and 80; SOF2 for progressive, also with 4:4:4 and restarts;
    - WebP: lossless 35,070 B → near-lossless 40 23,116 B.
  - SAMI with entities drawn as their characters.
  - X ×3 and Save: `film.kor.old1.smi` kept, the times +1.5 s, the entities left as typed; the list made again.
  - Six turns between two films with C and the subtitle window, Settings twice: responding.
  - `--page=3` on page 3. The offered restart taken on page 4: a new process `--page=4` on page 4, the old one gone.

## 2026-10-18: D-167 A picture's details kept through a save; the rest of the saving choices

- Status: Accepted (owner 2026-10-18: "새 파일포맷으로 저장할 때 촬영정보나 주석 등의 파일 추가정보를 보존하여 담을 수 없다면 ... 결과 파일과 동일 이름의 txt 파일(이미 동일이름 파일이 있으면 뒤에 숫자 등을 늘려가면서 붙여서 새 파일로)로 정보를 보존하는 옵션 넣을것"; then "위의 작업 후 다른 남은 것들 다 추진 바람").
- Decision:
  - `src/core/keepinfo.c`, by bytes, host-tested. The writers write pixels only, so what the source carries is read and put in after the write:
    - read: JPEG APP1 Exif / APP1 XMP / APP13 / COM; PNG eXIf / iTXt / tEXt / zTXt (compressed text not read: named, and copied whole to a PNG); GIF comment extensions; WebP EXIF and XMP chunks; EXIF and IPTC in words through the information window's own wording.
    - put:
      - JPEG: blocks after JFIF, comments as COM (cut at 65533 between characters).
      - PNG: eXIf and iTXt after IHDR, CRCs made.
      - WebP: VP8X made from a VP8 / VP8L header or flagged, EXIF and XMP at the end, the RIFF size set.
      - GIF: a comment extension before the trailer.
      - What has no block of its own goes in words into the comment.
      - EXIF orientation set to 1: the pixels were turned upright before they were written.
  - `cache.keep_details` drop | in_file (as it comes) | or_txt. Export's and the batch window's row; `--details=`.
    - or_txt: what the file cannot hold, as `<name>.txt` beside the name it ends with (the original's, written over), `-1`, `-2`... when taken. UTF-8 with a BOM, CRLF.
    - No `.txt` for an archive's page; nothing at all with privacy clean.
  - In the file as it comes: re-encoding had dropped every photo's camera details without a word, against §3.10's own rule that metadata is not dropped unasked.
  - Plan: a JPEG to a JPEG, nothing changed, but progressive / optimised tables / restart markers asked: `RUBRAVIEW_EXPORT_JPEG_LOSSLESS`, jpegtran from the coefficients, markers kept unless privacy clean (`rubraview_jpegtran_rewrite(..., keep_markers)`). The other formats' own choices, and a JPEG's grey, subsampling or target size, re-encode instead of a copy that ignored them.
  - The rest of RV-140 that the writers take:
    - target size: JPEG halves the quality range, eight tries at most; lossy WebP uses libwebp's `target_size` with six passes;
    - WebP presets (`WebPConfigPreset`);
    - TIFF CMYK (`GUID_WICPixelFormat32bppCMYK`, no profile).
  - The batch window shows `export_more_rows` for its format and writes them as tokens. One function adds Export's rows and the batch window's, one applies them.
  - Not done, with the reason:
    - `settings_follow`'s parse stays in `persist`: `rubraview_settings_t` holds slices, and moving them means rehoming three copies at each turn. It is a few times settings.ini (tens of KB), only when another viewer writes.
    - 16-bit PNG would only pad 8-bit pixels. Grey with alpha and a transparent colour are not among WIC's PNG formats.
    - Keeping metadata kinds one by one: the three choices and privacy clean cover it for now.
    - RV-138 (plug-ins) and RV-139 (JXL / AVIF saving): the owner said later.
- Consequences: seen on the VM (2026-10-18):
  - a 3000x2000 photo with EXIF (Canon EOS R5, GPS), XMP, IPTC and a Korean comment, through `--batch` with `--details=txt`:
    - JPEG: APP0, APP1, APP1, APP13, COM;
    - PNG: IHDR, eXIf, iTXt;
    - WebP: VP8X, VP8, EXIF, XMP, the RIFF size right, and `photo.txt` for its comment and IPTC;
    - GIF: a comment extension;
    - BMP and TIFF into one folder: `photo.txt`, then `photo-1.txt`;
    - `--details=drop` and privacy clean: none.
  - Every file opens (System.Drawing). Read back with our reader: the JPEG's details equal the source's.
  - Target: 217 KB free; 200 → 192 KB; 100 → 100 KB; 50 → 49 KB. CMYK TIFF: photometric 5.
  - Export, the JPEG as a JPEG with Progressive ticked: SOF2, its APP1 / APP13 / COM kept, 105,816 → 42,759 B, decoded pixels identical.

## 2026-10-18: D-168 The details .txt read back; TOML with an identifier

- Status: Accepted (owner 2026-10-18: "그림파일 읽을 때, 옆에 동일한 이름이 있는 텍스트 파일이 있으면 읽어보고 루브라뷰가 만든 파일이면 읽어서 마치 파일 내부 정보인 것처럼 읽어들이고 표시 ... 텍스트파일 만들 때 아예 첫행에 뭔가 식별자 ... 루브라뷰와 버젼 번호 ... 형식은 toml 부분집합").
- Decision:
  - The .txt is TOML 1.0 in a subset that the writer and reader share. The first line, `# Rubraview <version> details`, is a TOML comment and the identifier. `file` names the picture it belongs to: a numbered `photo-1.txt` still says whose it is, and a stranger's `photo.txt` is not taken.
  - Tables are the information window's headings, quoted, because they are in the language the file was written in. Keys are its labels; a label that repeats becomes an array. `[comments] items` and `[xmp] packet` have fixed names, since they are read for their meaning, not only shown. The XMP is one basic string, with `\n` for its line ends: there are no multi-line strings to read.
  - Read: `photo.txt`, `photo-1.txt` ... `photo-20.txt`, the first whose identifier and `file` fit; up to 1 MB. Anything outside the subset makes the file not read: it is not shown in part.
  - Shown in the information window under "Kept beside it in <name>". Merged into the details a save carries (`rubraview_details_merge`: the tables, comments and XMP the picture's own lack). A save writes the picture's own .txt again (found by the same reading) instead of numbering a second.
  - No .txt is looked for in an archive.
- Consequences: host tests:
  - write, read and write again give the same bytes;
  - another picture's .txt and six malformed ones are refused;
  - a hand-written file with a BOM, LF line ends, bare keys, comments, escapes and an array reads.
  VM (2026-10-18):
  - a photo to BMP with `--details=txt` gives `photo.txt` starting `# Rubraview ... details`, `file = "photo.bmp"`; a second run writes it again (no `photo-1.txt`);
  - that BMP to PNG carries the .txt's XMP and words into the PNG's iTXt;
  - the BMP's information window shows "Kept beside it in photo.txt" and the camera and lens.

## 2026-10-18: D-169 Printer, paper and a preview in Rubraview's print panel

- Status: Accepted (owner 2026-10-18: "인쇄할 때 용지 선택 가능하게 하고 프리뷰로 어떻게 인쇄되는지 예상 그림 보여주세요. 프린터 선택도 가능해야 해요.").
- Decision:
  - The panel lists the printers (EnumPrinters level 4, local and connections, Windows' default chosen first) and the chosen printer's papers (DeviceCapabilities: numbers, names, sizes; its driver's current paper first chosen).
  - It also has the way the sheet lies (as the printer has it, portrait, landscape) and copies 1..99. All are kept (`print.printer`, `print.paper`, `print.orientation`, `print.copies`).
  - The sheet is asked of the printer itself: a DC made from its DEVMODE with those choices merged by DocumentProperties gives the paper, the printable part's offset and size, and the dots an inch. The preview needs no paper table of our own, and what it shows is what the driver will do.
  - The preview is drawn to the left of the panel, over a dimmed viewer:
    - the paper with a shadow, the printable part as a grey line, the cells when several go on a sheet;
    - each picture through the same `rubraview_print_cell` / `rubraview_print_place` the printing uses, from the picture's real size. A texture of at most 720 px stands for it, turned by the matrix of the placement's quarter turns, its source cut as the print cuts it.
    - One sheet at a time, "Preview of" choosing which. "sheet n of N, W x H mm" above it.
  - Print goes to that DC with no dialog (`rubraview_pal_print_pictures_on`, the same loop as before: `print_on_dc`). "With Windows' print dialog..." keeps the old way. With no printer the panel has no printer rows and Print is the dialog, as before.
- Consequences: VM (2026-10-18), with Microsoft Print to PDF:
  - a 1600x900 picture on A4 portrait is turned a quarter, as Auto says; landscape lays it flat; A5 landscape reads 210 x 148 mm;
  - Print gave a one-page PDF whose MediaBox is 595.32 x 419.52 pt, A5 landscape, with no Windows print dialog (only the PDF driver's own Save As).
  - Host: the preview's fit and the sheets a list takes.

## 2026-10-18: D-170 Thumbnails kept off folders only; the title bar's Open; the toolbox's last group; Help and About on a right click

- Status: Accepted (owner 2026-10-18):
  - "썸네일 보이지 않게 하는 폴더는, 바깥에서 폴더에만 그렇게 하고 ... 그 폴더로 들어가면 그 안의 파일들은 썸네일이 보이게";
  - "파일 열기 아이콘을 툴바에 하나 추가";
  - "설정 아이콘을 툴바에 넣어주시고, 툴바에 상단 타이틀바 자체를 고정하는 pin ... Shift+I의 인포메이션 바 아이콘도 밑에 ... 타이틀바 좌측 상단의 메뉴는 완전히 없앱시다. 대신에 Help와 About는 우클릭 컨텍스트 메뉴에".
- Decision:
  - `rubraview_thumb_folder_kept_out(path, is_directory, ...)`: a folder's tile within a listed folder only. A book in it and the filmstrip's pages show theirs; the check on the strip and on a page already read is gone.
  - Every toolbox already had Open (`open_picker`), so the "toolbar" taken for the first ask was the title bar: Open is its button at the left end, a folder drawn, its tooltip with its keys. With the second ask the menu button is gone; Open has the left end.
  - `toggle_titlebar_pin`, new: `general.titlebar_pinned`, lit on its tile like the other toggles.
  - Every toolbox but the slide show's ends in a group of Settings, Bar pin and Info bar (`toggle_osd`, Shift+I), the information bar last ("밑에"). The rule of 2026-10-15 that the toolbox not hold Settings gives way to this ask.
  - Help (`toggle_help`) and About before Menu... in every context menu but the list rows'.
  - The settings store holds 256 (it was full at 224).
- Consequences: VM (2026-10-18):
  - a listed folder's tile has no thumbnail and another's has; inside it, its files show theirs and its inner folder's tile has none;
  - the title bar's folder, its tooltip "Open a file (O, Ctrl+O)", and the picker it opens;
  - the toolbox's new group; Help and About on a right click;
  - Bar pin keeps the bar while the pointer is away, and lets it go when pressed again.

## 2026-10-19: D-171 The menu folded into the right click

- Status: Accepted (owner 2026-10-18):
  - "우클릭 컨텍스트 메뉴의 '메뉴' 항목과 그 자체를 다 없애주세요. 혹시라도 그 메뉴 안의 하위 항목들 중에 다른 경로로 접근 불가능한 기능이 있다면 화면 위의 우클릭 컨텍스트 메뉴 쪽으로 옮겨 주세요";
  - "우클릭 메뉴에서, 툴바 버튼으로 호출 가능한 기능들은 빼 주세요".
- Decision:
  - 79 of the menu's 144 items were on no tile and no right click, among them the archive names' code pages, four layouts, the screen shapes, playback speeds, the boxes' opacity and Change keys. Rather than pick some, the menu's whole tree, its `when` conditions kept, is the right click's second column. Each section opens in place, as the menu's did, and nothing is lost.
  - Two columns, because a single one ran past a 900-pixel window.
  - Left out of a right click: any action the toolbox on screen has a tile for, and a section with nothing left in it. The file list's row menu keeps its items.
  - Gone: the menu box (now always headless, never drawn), `toggle_menu` and its `Tab`, Menu... in every context list, `menu_from_bar`. The menu's tree stays as data (`rubraview_boxes_menu`).
- Consequences: VM (2026-10-19):
  - a picture's right click: Copy picture, Fit to window, Real size, Rotate back, the file's own items, Help, About. Adjust, Rotate, Slide show and Info are on the toolbox and not there.
  - Beside it File, Edit, Go, View, Screen, Help. View opens in place (◂ View, Layout, Fit, Zoom, Shape, Turn, Crisp, Grid), and ◂ goes back.

## 2026-10-19: D-172 The open-file screen's own work; the wheel's strip on or off

- Status: Accepted (owner 2026-10-19):
  - "재생목록의 위에 추가 버튼에 대해, 현재 열린 파일의 위치에서 자체 파일 탐색기로 열게 하고, ... 이미지, 동영상, 음악, 텍스트 파일만 해당 폴더 위치에서 모두 선택할 수 있는 버튼 ... (누를 때마다 토글) ... 필터 기능(... 선택 또는 해제된 파일들은 필터 해제하고 모두 봐도 그대로 유지)";
  - "자체 파일 탐색기에서 Ctrl+A로 모두 선택 ... 폴더도 선택 ... 우클릭하면 컨텍스트 메뉴 ... 손가락 오래 누르는건 우클릭 ... 하나 골랐거나 고르지 않았을 때의 우클릭 동작과, 여러개 골랐을 때의 우클릭 컨텍스트 메뉴는 서로 달라야 ... 좌상단에 체크박스";
  - "마우스 휠로 이미지 파일 사이를 이동할 때 하단에 보이는 썸네일에 대해서, 툴바 및 설정 페이지 옵션으로 끄고 킬 수 있게".
- Decision:
  - The filter works on a copy of the rows, so the picker and its thumbnails need no change. The folder's rows stay as read with their own picks; the rows shown map back to them; picks go back on every change. Sorting under a filter sorts the folder, then filters again.
  - A tap on a tile now happens on release. A press held 0.55 s without moving 10 px is a right click: a long press by touch arrives as a held left press. Right clicking an archive entered it before; that is now "Look inside" in its list.
  - One thing (or nothing) picked: the tile right-clicked becomes the one picked and its list acts on it. It is among several picked: the list for the many. Recycling from either list asks with a second click, as Delete does.
  - Folders picked: Move and Recycle take them as they are; Copy copies the tree (SHFileOperation, never over something there); Add to the list brings their media; Make a playlist leaves them out.
  - Add mode is left by any other way of opening the picker.
  - `viewer.wheel_strip` (on as it comes) and its tile on the picture, book and many-page toolboxes.
- Consequences: VM (2026-10-19):
  - check boxes on a folder and a file;
  - the many list on a picked tile, the one list on another (it alone picked);
  - Ctrl+A 5 picked; Media 4 (the PNGs and the text, not the folder);
  - a 1.3 s press gave the list;
  - "pl" showed apple and plum picked; Esc showed all six, the four still picked;
  - the list's Add opened at `sub` in add mode; two picked and added: 1/3;
  - the wheel's strip came up on, and not off.

## 2026-10-19: D-173 No menu sections on the right click; the open-file screen's Rename, Open, heads and undo

- Status: Accepted (owner 2026-10-19):
  - "탐색기 우클릭 메뉴에 \"이름 바꾸기\" 추가", "폴더 복사도 되돌리기가 되게 하기";
  - "우클릭 컨텍스트 메뉴에서 일괄처리와 인쇄만 기존 컨텍스트 메뉴에 추가하고, 메뉴에서 넘어온 파일부터 도움말까지 하위메뉴 있는 것들은 다 제거해도 될 것 같아요. 다 별개의 호출경로가 있잖아요", "최근 파일도", "파일 열기도";
  - "단축키 바꾸기는 설정창에서 바꾸는게 올바른 방향";
  - "자체 파일 탐색기에서 열기 버튼이 없어요 ... 테이블의 헤드 역할을 하는 행 ... 체크박스가 있어서 전체 선택 및 해제 ... 누르면 그 열의 데이터 기준으로 오름차순 내림차순 정렬".
- Decision:
  - The built-in boxes document has no `menu` sections. The right click is its `context` list alone, less what the toolbox has a tile for; Open file stays though the toolbox has it (the owner's word is the later one). Open file, Recent files..., Batch go in every page's list, Print in the picture, book, many-page and animation lists.
  - 34 actions had only the menu. `extract_subtitles`, `media_speed_down`, `media_speed_up` went into the film's list; the rest are INTERNAL in `scripts/check-actions.py`, each with its other way in: archive name code pages by Shift+N, shapes by Shift+A, the right-to-left and comic layouts by Settings and B, box opacity by Settings, `hide_boxes` by the title bar, `open_keys` by the Settings window's Keys page. They stay handled for keymap.ini.
  - The menu's parser and the headless menu box stay for a boxes file of one's own; the F1 help, which named actions by their menu labels, uses the action descriptions.
  - Picker Rename: the rename box over the one right-clicked (a folder too); never over a name already there. Open: one picked or the focus as a tap; several, their files as one set. The heads line is in both views; its box picks all (not `..`) or none, a dash when some are.
  - Undo: actions carry a batch number; one undo goes through a batch. The picker's moves, copies, recycles and extension changes had popped their last entry right after pushing (a bug since they were written); that is gone. A copied folder is undone by deleting its copy for good (`rubraview_pal_fs_delete_tree`), as a copied file is. `Ctrl+Z` works in the picker.
- Consequences: VM (2026-10-19):
  - a right click on a picture: one column, Open file / Recent files... / Batch / Print... above Help, no File▸ to Help▸;
  - the picker's heads in the tiles view; the box picked 4 (not `..`); Size sorted, again falling;
  - pear.png renamed pear2.png by its right click, back by Ctrl+Z;
  - `sub` and apple.png copied to a numbered folder, both gone after one Ctrl+Z, the originals there;
  - Open with two picked: "(1/2)"; F1 help in descriptions.

## 2026-10-19: D-174 One-of-many choices open a list; the open-file screen's bars; favourites of files; buttons on every typed box

- Status: Accepted (owner 2026-10-19):
  - "여러개 중에 하나를 선택해야 되는 기능이라면 누를 때마다 하나씩 옮겨가는 것이 아니라 추가로 하위요소 팝업창이 떠서 그 안에서 선택 ... 설정 창에서는 텍스트 목록 ... 툴바 쪽에서는 손가락으로 누르기 편해야";
  - "상단에 뒤로가기/위로가기/앞으로가기 버튼 ... Alt+좌우화살표 ... 바로가기 버튼들의 가로폭과 여유공간을 줄일 것 ... 하단의 버튼을 열기/재생목록에 추가/휴지통으로/이동/복사 로 줄이고 상단에 ... 체크박스 / 하나씩 / 범위 / 같은형식 / 미디어 / 정렬 옵션 / 정렬 순서";
  - "확장자 바꾸기는 선택된 파일들의 확장자들에 대해 각각"; "타일 모드 ... 화면 좌우 폭에 따라"; "탐색기 모드에서는 타이틀바가 고정 ... Rubraview - 폴더이름 ... 쉬프트키 클릭으로 범위 ... Ctrl+클릭으로 개별";
  - "상단 타이틀바에 설정(Set) 버튼"; "Rubraview 정보 항목을 없애주시고 해당 기능은 완전히 없애 ... 설정 항목도 우클릭 메뉴에";
  - "파일이나 폴더의 즐겨찾기 ... 재생목록이나 최근 파일 창이랑 비슷하게";
  - "다른 폴더로 복사 또는 이동에서, Ctrl+O ... 화면 버튼으로도 ... 다른 텍스트 입력 상황에서도 ... 버튼으로"; "모든 슬라이드 컨트롤은 텍스트로 직접 입력".
- Decision:
  - `ui_chooser` (core) places the list under what was pressed, over it when there is no room, scrolls a long one with the choice in force in view. A tile, a panel choice and a setting report "choose" (`RUBRAVIEW_PANEL_CHOOSE`, `RUBRAVIEW_SEVENT_CHOOSE`); the viewer fills the words and does the pick. The keys that step (B, Shift+A, E ...) still step: a key has no list to point at.
  - Picker history: 24 folders back and forward, kept by the viewer, a folder a step; a navigation from history does not push. The tool row replaces the bottom's modes; Change ext and Make a playlist moved to the right click; the head row's all box moved into the tool row. Tiles a row: the width over 230 px a tile, 2 to 12.
  - Change extensions: up to 16 extensions, compared without case; an extension typed with or without its dot; the same one (or empty) leaves its files; no file is renamed over another.
  - `about` removed (action, items, descriptions); `open_settings` stays on the right click though the toolbox has it, as `open_picker` does.
  - Favourites may be files: the PC page and the places bar open a file in the viewer. The window's rows come from `favorites.ini` as it is; reordering writes it at once.
  - Typed boxes draw their buttons under them and keep their rectangles for the click; the settings window's box draws them on the row under it.
  - A setting's slider: a click on its number (not its bar) or Enter types it; values are kept in range by the settings store.
- Consequences: VM (2026-10-19):
  - Fit tile: a list of five; the right click with Favourites, Batch, Print, Help, Settings, no About;
  - the open-file screen: ◀ ▲ ▶, the tool row, five bottom buttons, five tiles a row at 1100 px, title "Rubraview - f"; Ctrl+click and Shift+click picks; Sort by list; back, forward, Alt+Left by the window's title;
  - Change extensions on .png, .nfo, .txt: .png left, .nfo → .inf, .txt → .text, one Ctrl+Z back;
  - settings: a choice's text list, a number's box with OK / Cancel; print: Turn's list, Scale typed 250;
  - the copy box with OK / Browse... / Cancel; the favourites window with a file added from the right click.

## 2026-10-20: D-175 The Floating Widget, the title bar's ☰, clicks by side, list tools, per-place faces, file-type icons

- Status: Accepted (owner 2026-10-20, one release for the whole list):
  - "파일 열기 아이콘을 없애고 대신 가로줄 3줄짜리 메뉴 아이콘"; "플로팅 바를 우측 하단으로, 하단 Information bar가 있을 경우 그 위에"; "F 아이콘 클릭해도 Pin 상태가 되지 않게";
  - "아이콘에는 단축키를 표시하지 말고 툴팁이나 ... 에만"; "툴바의 진행막대 위에서 휠을 돌리면 파일이름/안내메시지 글꼴 크기";
  - "휠을 돌리면 ... 줌 동작을 하게"; "제자리에서 오래 누르고 있을 때도 우클릭과 동일한 동작"; right middle next and left middle previous in any layout, rtl included; the middle does nothing;
  - "재생목록 위에 커서를 대면 해당 파일의 썸네일이 보이게"; "필터 에디트 박스(버튼 포함), 목록 정렬 ..., 목록 내 특정 확장자 파일만 보기"; a `.ext` button as Explorer has;
  - "우하단에 취소와 열기(또는 맥락에 따라서는 확인) 버튼"; "각 열의 너비를 드래그로 ... 열 사이의 순서도 드래그로"; "하나씩 혹은 범위버튼을 눌렀을 때 ... 선택과 범위 지정의 역할만";
  - "UI에 쓰이는 여러 글꼴의 종류와 크기 등을 설정"; "가로 세로 스크롤바가 생기거나"; "텍스트 뷰어를 사용할지 안할지 ... 텍스트 파일을 목록 등에서도 받지 않고 보여주지도 않음";
  - "문단의 맨 처음은 띄우게 ... 문단의 끝에서 개행. 빈 줄이 들어가는건 아님"; "한줄로 ... 전체가 다 개행이 안되게"; "Shift+B의 펼침면 설정이 자꾸 풀림";
  - the Floating Widget's wheel by the anchors' old names: over F the buttons a row (Alt: opacity), over T their size.
- Decision:
  - Anchors F (the widget) and T (its Toolbar), P and R; `rubraview_box_click_open` opens unpinned; T dragged steps files every 36 px down or up and folders or archives every 110 px sideways.
  - Title bar: MENU at the left, NAME measured by the viewer (`name_width`), BARPIN, SETTINGS; OPEN and SNAP_BOXES keep their values but have no rectangle. The ☰ list is the viewer's TMENU table; `check-actions.py` reads it as "Title bar ☰".
  - Clicks: the zones ignore the reading order; a click on a single picture is nothing; a double click is `CENTER_PICTURE`; the plain wheel zooms a still picture (a film and a song keep theirs); a still press of 0.6 s opens the right-click list.
  - Lists: rows are a view of the pages (`list_map`) — names holding the filter, extensions not let go. A filtered list's rows are not carried or moved; Sort reorders the list itself through `list_apply` (stat for size and dates). The files window types its filter in its own row; the viewer's window uses the typed box. The row under the pointer shows the page's texture or its strip thumbnail.
  - The chooser has a fourth home, the files window; `.ext` stays open while boxes are ticked.
  - Faces per place (`general.font_*`, `size_*`), `settings_spacing`; `ui.widget_opacity`, `titlebar_opacity`, `strip_opacity`; `display.name_scale`; `text.viewer`, `text.editor`, `text.color_*`; `files.picker_columns` keeps widths and order.
  - A page read for the first time, or in a shape the layout did not assume, lays the pages out again; a page put out of memory keeps `seen_w`/`seen_h`.
  - Paragraph mode: an indent marks a paragraph when only some lines are indented, also where blank lines are sometimes used.
  - Icons 2–5 in `rubraview.rc` (film, text, picture, book), drawn by `scripts/make-icon.py --types`; DefaultIcon names them by resource ID by extension.
- Consequences: VM (2026-10-20):
  - the logo; ☰ and its list; the whole name; Set P H T F _ [] R X; tooltips wrapped inside the window;
  - F opens and folds without P; T rested and dragged (a file down); the wheel over F and T, over the bar (names 120 %), over a choice;
  - left and right clicks in single and two-page right-to-left; double click, wheel zoom, long press, right click without the moved items;
  - list tools in both windows: .ext boxes, filter typed (in the files window too), sort by name and extension (text kept), thumbnail of the row pointed at;
  - the open-file screen in an archive, Cancel/Open, a column widened and moved, Individual tap;
  - settings pages (faces, opacities, text), the rename box; text: paragraphs, one run, auto-scroll, Edit in Notepad, the wheel on UTF8;
  - a wide page alone in two pages on the first pass and after leaving memory; the exe holds five icons.

## 2026-10-21: D-176 The sound counted against its times; the way to the screen in the information window

- Status: Accepted (owner 2026-10-20):
  - "소리가 무슨 망가진 비디오 테이프처럼 음성 소리가 고음으로 빠른 속도 재생인 것처럼 들리는데" — an MP4 of AAC-LC 22050 Hz mono (FFmpeg: 1024 samples a frame, no SBR) shown as "Decoded as 44100 Hz, 2 channels" on the owner's PC;
  - "ffmpeg로 백엔드를 바꾸면 소프트웨어로 재생하네요. 하드웨어 가속 가능하게" (RV-149, a T3 plan waiting for the owner);
  - "i키 눌렀을 때 나오는 정보에서 현재 어떤 백엔드나 다이렉트x 같은거 어떻게 하여 화면에 출력해 주는지도 자세한 정보".
- Decision:
  - Media Foundation's sound: the floats of the first second after opening, a seek or a format change are counted against the samples' times (`audio_count_check`). `rubraview_audio_count_fix` (core, tested) corrects only a factor of 2 or 4 — a rate or a channel count doubled — to the header's format when it fits, else the same channels at the counted rate; anything else (a gap) is left alone. The device is reopened and flushed at that sample's time.
  - FFmpeg: `thread_count` 0 (a thread a core), frame and slice threads; the swscale context kept while width, height and format stay.
  - `rubraview_media_info_t` carries the backend's own words for the decoder, the colour conversion, the handover and why a film is decoded in software (`N_` literals, translated where shown), and the decoder's threads; `rubraview_pal_render_facts` gives the adapter, its dedicated memory, WARP, feature level, the swap chain and the decode device's profiles.
- Consequences: VM (2026-10-20, no graphics card, Windows decoding that file as 22050 Hz mono): 24 s of film in 22.5 s of wall clock, the count left it alone; the Display block shown for Media Foundation. Not seen: the correction itself (only the owner's PC decodes it as 44100 Hz stereo) and FFmpeg's block (the VM has FFmpeg 8's DLLs, the program takes 9's).

## 2026-10-21: D-177 The end nobody announces

- Status: Accepted (owner 2026-10-21): "mp4에서, 연속으로 재생이 안되고 마지막에 끊기는 일이 가끔 있습니다 ... 음성과 영상이 길이가 안맞아서 둘중 하나가 끊겨도 남은 것이 있어 다음으로 안넘어가는게 아닌가".
- Decision: besides the backend's "finished" (no picture waiting, the decoder at its end, the device drained), a film ends when its position is within 1.5 s of its length (or past it) and nothing new has come for 3 s — the last shown picture's time plus the heard sound's position unchanged (`rubraview_media_end_overdue`, core, tested). The mark is reset on every open and seek and held while paused. No clock-past-the-length rule: a film longer than its header would be cut.
- Consequences: not reproduced on the VM (the owner's AAC film and a 1 s clip went on with both decoders, before and after); a safety net, not a found cause. VM: the 1 s clip went on, a film paused 3 s before its end stayed, resumed it went on, both decoders.

## 2026-10-21: D-178 FFmpeg on the graphics card (RV-149)

- Status: Accepted (owner 2026-10-21: "다 추천대로 진행" — RV-149 as planned, HDR on the processor, FFmpeg 9.0's DLLs on the VM). Plan: `docs/plans/archive/2026-10-20-RV-149-ffmpeg-d3d11va.md`.
- Decision:
  - The renderer's decode device (the one Media Foundation gets) is AddRef'd and handed to FFmpeg as an `AVD3D11VADeviceContext` (its immediate context too); `hw_device_ctx` and `get_format` (`AV_PIX_FMT_D3D11` when offered, else FFmpeg's own choice) are set before `avcodec_open2`, with one decoder thread. The hardware calls are bound optionally; any of them missing, an init or an open that fails, means the processor for that film — never a failed file.
  - `rubraview_ffmpeg_hw_refusal` (core, tested) gives the reason: setting off, no device, no decoders (mode `on`), HDR (PQ or HLG), DLLs without the calls.
  - A picture of the card's is turned by `ID3D11VideoProcessor` (BT.601 / BT.709 and the range from the frame, full-range RGB out, auto processing off) into the slot's BGRA texture, shared with the renderer under a keyed mutex as Media Foundation's are, so the renderer did not change. Input views are cached by (texture, slice), 48 at most; the processor is made again when the picture size changes; FFmpeg's device lock is held around it. A blit that fails brings the picture back (`av_hwframe_transfer_data`) through swscale.
  - Everything of the card's is released on the decode thread after the decoder: views, processor, enumerator, then the device context reference.
- Consequences: VM (2026-10-21, FFmpeg 9.0, Microsoft Basic Render, no decoders): `on` played on the processor saying "no video decoders"; `always` tried the card, was refused, played on the processor saying so; FFmpeg's three threads shown. Not seen: the card path itself — only the owner's PC (Intel UHD 730) has decoders.

## 2026-10-21: D-179 The flip model

- Status: Accepted (owner 2026-10-21: "A와 B를 진행합시다" — A: the flip model; B: the film layer drawn by our own D3D11 shader for HDR tone mapping, a T3 plan of its own). Review asked for: "다른 렌더러를 도입할 필요가 있는지 검토"; answer given: no new renderer (libplacebo, D3D12, Vulkan, OpenGL rejected), the Direct3D 11 + Direct2D renderer kept and improved in place.
- Decision: the swap chain is made with `DXGI_SWAP_EFFECT_FLIP_DISCARD`, then `FLIP_SEQUENTIAL`, then the old `DISCARD` (copy) when one is refused; a window with `WS_EX_LAYERED` (the floating widget's own window, its opacity) is given the copy model only, since layered alpha works on the redirection surface a flip chain does not use. Every frame is drawn whole from a clear, so a discarded back buffer loses nothing; buffer 0 still names the current back buffer under D3D11. `rubraview_render_facts_t.present_model` reports it, shown on the information window's Presented.
- Consequences: VM (2026-10-21, Microsoft Basic Render): picture, resize, maximise, minimise and restore, a film, the information window and the floating widget out of the window (see-through) drawn; Presented says "flip model (flip discard)"; the viewer used less of the processor than 1.26.0 (a picture shown for 10 s: 1.58 s of CPU against 2.53 s; minimised: 1.0 against 1.5). Not seen: independent flip and the latency on a real card.

## 2026-10-21: D-180 HDR tone mapped by our own shader (RV-150)

- Status: Accepted (owner 2026-10-21: "추천대로 진행" on the plan's four questions: phase 1 only — HDR decoded on the processor, tone mapped on the card; an HDR film Windows' decoder opens is handed to FFmpeg; `[video] hdr_tone_mapping` = `bt2390` (default) | `off`; the owner's own HDR films to be tried on their PC). Plan: `docs/plans/archive/2026-10-21-RV-150-hdr-tone-mapping.md`.
- Decision:
  - `src/core/tonemap.c` (tested): PQ (ST 2084) and HLG (ARIB STD-B67, its OOTF at 1000 nits, system gamma 1.2) to nits; BT.2390's EETF in PQ's signal on the brightest channel, the others kept in proportion; BT.2020 to BT.709 primaries, clipped; sRGB's curve. The screen's white stands for 203 nits (BT.2408). The film's peak is MaxCLL, else the mastering display's, else 1000, within 100..10000; read from the stream's side data, else from the first picture's.
  - `pal_hdr_d3d11.c`: the same arithmetic as a pixel shader (vs_4_0 / ps_4_0, compiled at run time by `d3dcompiler_47.dll`) reading the decoder's 10- or 12-bit planes (4:2:0, 4:2:2, 4:4:4) uploaded as they are into `R16_UNORM` textures, drawing a full-screen triangle into the film's shared keyed-mutex BGRA slot texture — the one RV-149's card path writes — under the decode device's multithread lock. The renderer did not change; the page's texture is a video texture for a tone-mapped film too (and the film is reopened after a lost device).
  - The decode device is offered as `shader_device` whenever tone mapping is on, GPU decoding or not. Anything missing (no compiler, no device, another pixel format, a shader that would not build) leaves the film on swscale as before, and Display's HDR line says why; one picture the pass refuses goes through swscale.
  - Media Foundation names a played picture's transfer (`MF_MT_TRANSFER_FUNCTION` 15 / 16); such a film is opened again with FFmpeg when tone mapping is on and FFmpeg is here, and kept with Windows when FFmpeg cannot tone map it.
- Consequences: VM (2026-10-21, Microsoft Basic Render, FFmpeg 9.0): three lossless test films made with libx265 / libvpx-vp9 (PQ with mastering metadata and MaxCLL 1000, HLG, VP9 PQ without metadata): every patch on screen equal to `tonemap.c`'s value (worst difference 0 of 255), the ramps rising without a drop; off shows the old grey picture; the HEVC PQ film opened by Windows' decoder handed to FFmpeg. Not done: VP9 HDR opened by Windows (it names no transfer), HDR decoded on the card (phase 2), HDR sent to an HDR screen (phase 3); a real HDR film on a real card (the owner's PC).

## 2026-10-21: D-181 HDR decoded on the card and tone mapped there (RV-151)

- Status: Accepted (owner 2026-10-21: "2단계도 추천대로 진행", phase 2 of D-180, the recommended shape taken without further questions). Lifts D-178's "HDR stays on the processor" while tone mapping is on. Plan: `docs/plans/archive/2026-10-21-RV-151-hdr-on-card.md`.
- Decision:
  - `rubraview_ffmpeg_hw_refusal` takes `RUBRAVIEW_HW_SDR` / `_HDR_TONED` / `_HDR_UNTONED`: an HDR film our shader tone maps goes to the card as any other; one not tone mapped (the setting off, no shader) stays on the processor, since the card's video processor has no PQ input. Only 10-bit 4:2:0 (the card's P010) goes; other HDR formats stay on the processor. The tone mapping is set up before the decoder is chosen.
  - The decoder's P010 slice is copied on the card (`CopySubresourceRegion`, the decoder's padding left behind) into the pass's own P010 texture, read through two views (`R16_UNORM` Y', `R16G16_UNORM` Cb Cr) by a second pixel shader entry (`ps_p010`) that shares the arithmetic with the planar one; the samples scaled by `rubraview_tonemap_sample_scale` (65535 / 64: P010 keeps its ten bits high). FFmpeg's frame pool is not touched. FFmpeg's D3D11VA lock is held around the copy and the draw.
  - A card that cannot sample P010 (`CheckFormatSupport`), or a picture of another layout, is brought back by `av_hwframe_transfer_data` and its two P010 planes uploaded (`R16_UNORM`, `R16G16_UNORM`): still tone mapped. The video processor is never used for an HDR picture.
  - `RUBRAVIEW_HDR_P010=1` (a hidden check for a machine without decoders) packs the software decoder's planes as P010 into slice 1 of a padded two-slice texture and runs the card's way; `=2` packs them in memory and runs the brought-back way. The information window's Into the window says so.
- Consequences: VM (2026-10-21, Microsoft Basic Render, no decoders, FFmpeg 9.0): with the check on, the PQ, HLG and VP9 PQ test films and the HEVC PQ film Windows hands over, through the texture array and through memory, equal `tonemap.c` on every patch (worst difference 0); the planar way unchanged (0); off unchanged. Not run: a real decoder's P010 (the owner's PC: the Decoder line says D3D11VA, CPU low on 4K HDR).

## 2026-10-21: D-182 VP9 and AV1 films Windows names nothing for, looked at by FFmpeg (RV-152)

- Status: Accepted (owner 2026-10-21: "다음 진행 바랍니다" after 1.28.0; the open item of D-180 that needed no question).
- Decision: a film Windows' decoder opened goes to FFmpeg's look when Windows named its transfer PQ or HLG (as before), or named none and the codec is VP9 or AV1 (`rubraview_media_hdr_ask_ffmpeg`); FFmpeg reads the stream's own colour tags and takes the film only when it tone maps it (and not when the sound would be lost), otherwise Windows keeps it. Handed over says which: "Windows' decoder found it HDR" or "names no transfer for this codec; FFmpeg found it HDR".
- Consequences: a VP9 or AV1 film opened with Windows' decoder and tone mapping on is opened by FFmpeg once more to be looked at. VM (2026-10-21): VP9 PQ in MP4 now handed over (Windows names nothing there), VP9 PQ in WebM was already (Windows reads WebM's Colour), every patch equal to `tonemap.c` (difference 0); an SDR VP9 film stays with Windows; HEVC PQ as before; tone mapping off keeps Windows. AV1 not tried (no AV1 test film there).

## 2026-10-21: D-183 HDR films sent to an HDR screen as HDR (RV-153)

- Status: Accepted (owner 2026-10-21: "다음 진행. 3단계 HDR 모니터 출력. PC에서는 잘 동작합니다." — phase 3 of D-180, the recommended shape taken without further questions). Plan: `docs/plans/archive/2026-10-21-RV-153-hdr-output.md`.
- Decision:
  - `[video] hdr_output` = `off` | `auto` (default) | `always` (any screen, for testing). Under `auto` it engages for a screen whose colour space is `G2084_NONE_P2020` (`IDXGIOutput6::GetDesc1`, every card's outputs matched to `MonitorFromWindow`) and an HDR film FFmpeg tone maps; the screen's peak is `MaxLuminance` (1000 when 0), the SDR white `DisplayConfigGetDeviceInfo(GET_SDR_WHITE_LEVEL)` (80 when unknown).
  - The window's swap chain goes FP16 in scRGB (`G10_NONE_P709`; flip model only; the colour space asked once the chain is FP16, a BGRA chain refusing it) while that film's page is shown, and back to BGRA after. Direct2D draws into an FP16 scene; `pal_hdr_d3d11.c`'s present pass decodes it (sRGB's curve, mirrored below 0) and scales it by the SDR white / 80 into the back buffer. Direct2D cannot take effects in C (MinGW has no `ID2D1Effect` vtable), hence our pass. Seen on the VM: Direct2D does not linearise on a float target, so the scene holds sRGB-encoded values; decoded, the window equals the BGRA one (difference 0–2; text grayscale instead of ClearType on the float target).
  - The film's shader writes the same unit into FP16 slot and page textures (`rubraview_tonemap_pixel_hdr`): BT.2390 to the screen's peak, BT.2020 to BT.709 unclipped, nits / SDR white, sRGB-encoded extended. PQ stays absolute: 203 nits are shown at 203 nits whatever the SDR slider.
  - The screen is looked at once a second while such a film plays (`auto`): another screen, Windows' HDR switched or the SDR white moved opens the film again where it was. A window that cannot go FP16 opens the film again for SDR and says why. Frames read back from an FP16 texture are clipped at SDR white.
- Consequences: VM (2026-10-21, an SDR screen, WARP, `always`): PQ, HLG and the P010 way patch by patch equal `tonemap.c`'s HDR pixel for a peak and white of 80 as DWM shows scRGB on an SDR screen (worst difference 1); `auto` on an SDR screen and `off` unchanged (difference 0) and say why; an SDR film unchanged. The window's clock keeps time; on WARP the FP16 window costs about 60 % more processor while the film plays. Not run: a real HDR screen (the owner's PC).

## 2026-10-21: D-184 AVIF and JPEG XL written by the user's FFmpeg (RV-139)

- Status: Accepted (owner 2026-10-21: "RV139는 ffmpeg로 대체" — the encoders the user's FFmpeg carries instead of a vendored libjxl (C++) or an AV1 encoder of our own).
- Decision:
  - `RUBRAVIEW_EXPORT_AVIF` and `_JXL` in Export, Edit's saves and the batch (`--format=avif|jxl`); `.avif` / `.jxl` sources save "as the file" in their own format; Edit's copies of all fall back to PNG when FFmpeg cannot write theirs.
  - JPEG XL: `libjxl`, `distance` from the quality by libjxl's own mapping (`rubraview_export_jxl_distance`; 100 is lossless), effort 7, RGB24 or RGBA as the picture has transparency; the encoder's codestream is the file.
  - AVIF: the first of `libaom-av1`, `libsvtav1`, `librav1e`; `crf` = (100 − quality) × 63 / 99 (`rubraview_export_av1_crf`), a still picture (libaom `still-picture`, quick presets); 4:2:0 through swscale, BT.601 limited range said so in the file with sRGB's primaries and curve; transparency laid over white; FFmpeg's `avif` muxer into a memory buffer, written by our file layer.
  - All the calls are bound optionally; Settings › Video › FFmpeg names the encoders found; a save that cannot be made says why ("this FFmpeg has no JPEG XL encoder (libjxl)", "it is written by FFmpeg, which is not set up").
- Consequences: VM (2026-10-21, BtbN's FFmpeg 9.0, the batch): JPEG XL at 100 decodes to the source exactly (RGBA, alpha too); at 90 37.6 dB; AVIF at 80 / 100 41.9 / 43.2 dB on a synthetic pattern (4:2:0 bounds it), transparency over white as computed. Not done: AVIF 4:4:4, 10-bit or with alpha; metadata in either; animated AVIF / JPEG XL.

## 2026-10-22: D-185 AVIF and JPEG XL with all they hold (RV-139 completed)

- Status: Accepted (owner 2026-10-21: "AVIF 4:4:4·10비트·투명도, 메타데이터, 움직이는 AVIF·JXL ... 이것도 해 주세요").
- Decision:
  - AVIF: `avif_chroma` 4:2:0 | 4:4:4 and `avif_bits` 8 | 10 (Export's rows, `--avif-chroma`, `--avif-bits`); libaom is taken for 4:4:4 or transparency (SVT-AV1 writes 4:2:0 only). Transparency: a second, grey AV1 picture (8 or 10 bits, full range) in FFmpeg's avif muxer as its alpha; with another encoder it is laid over white.
  - Details: `keepinfo.c` writes EXIF and XMP into both. JPEG XL: the bare codestream put in the ISO/IEC 18181-2 container (signature, `ftyp`, `Exif` with a zero offset, `xml `, `jxlc`), or boxes added after an existing container's `ftyp`. AVIF: an `Exif` item and an XMP item (`mime`, application/rdf+xml) in `iinf`, `cdsc` references to the primary item, their bytes in an `mdat` at the end; `iloc` written again with every file offset past the meta box moved by what it grew, and a moving AVIF's `stco` / `co64` moved alike. Both are read back by `rubraview_details_read` (and so kept from an AVIF or JPEG XL source).
  - Animations (GIF, APNG, WebP, a moving JPEG XL) saved as AVIF or JPEG XL stay moving, every picture at its time (`rubraview_pal_ffmpeg_pictures_encode`; `libjxl_anim` for JPEG XL, without which the first picture is written still). A new AVFrame each picture (an encoder may keep the last one: reusing its buffer had every JPEG XL picture the same); each packet given its picture's duration (AVIF's last one was 1 ms).
- Consequences: VM (2026-10-22, BtbN FFmpeg 9.0, the batch): AVIF 4:4:4 10-bit `yuv444p10le` 45.1 dB; AVIF with alpha a grey second stream, alpha 70.3 dB; EXIF (Make, Model) and XMP read back from AVIF by Pillow's libavif and FFmpeg decodes it; JPEG XL's Exif and xml boxes, FFmpeg decodes it; a 6-picture APNG as AVIF and as JPEG XL, every picture the same scene, AVIF's times exact (100/100/150/100/100/200 ms); JPEG XL lossless still exact. Known: a moving JPEG XL's last picture takes the one before's time (FFmpeg 9.0's libjxl_anim does not take the frame's own duration).

## 2026-10-22: D-186 Plug-in filters, phase 1 of RFC-0007 (RV-138)

- Status: Accepted (owner 2026-10-21: "나머지는 다 추천대로 해 주세요" — RFC-0007's four questions answered as recommended: phase 1 first, off by default, `%LOCALAPPDATA%\Rubraview\plugins` by default, always in a child process). `.8bf` is RFC-0008, a plan only. Plan: `docs/plans/archive/2026-10-22-RV-138-plugins-phase1.md`.
- Decision:
  - The interface is `include/rubraview/plugin_filter.h` (MIT): `rvf_describe()` (ABI 1, name, author, version, licence, up to 8 parameters: int, float, bool, choice) and `rvf_apply(in, out, params, progress, context)` over straight BGRA. The selection is the host's: a plug-in gets the area's piece and the result is blended by the area as the built-in effects are (RFC-0007's mask left out).
  - `[edit] plugins` (off) and `[edit] plugin_folder`; Settings › Display › Plug-ins lists what is found (`*.rvf.dll`, 64-bit by the PE header, SHA-256 of the file, its description) and why one is refused.
  - Every describe and run is `rubraview.exe --filter-host <mapping> <dll>`: one inherited file mapping (only it, by `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`) holding `rubraview_plugin_shared_t` and the two pictures; a job object (kill on close, die on unhandled exception); describe limited to 10 s; Cancel (Esc) asks, and 5 s later the child is ended; a crash is caught in the child and said. Nothing of a plug-in is loaded in the viewer.
  - `RUBRAVIEW_STEP_PLUGIN`: the file's name, its SHA-256 when made (a changed plug-in is refused for that step) and the values; run through `rubraview_edit_set_plugin_runner`; the viewer keeps the last four results (plug-in, values and picture's FNV-1a), so redrawing does not start it again. A step that cannot run is left out of the preview with the reason said, and fails a save with it.
  - Batch: `--plugin=NAME[:V1,...]`, `--plugin-folder=`; written on the command line, it needs no setting.
  - The sample, `docs/manual/plugins/posterise.c`, ships as source.
- Consequences: host tests (SHA-256 against FIPS 180-4, the shared block, descriptions and values, `--plugin`, the step and its runner). VM (2026-10-22): the sample in the batch equal to the computed posterisation; a crashing plug-in said "it crashed" with no Windows error box; a hanging one ended 5 s after Esc; a 32-bit DLL refused; an unknown name said; Settings' table and Edit's rows, run as a step with the preview changed. Not done: `.8bf` (RFC-0008); a plug-in's own windows.

## 2026-10-22: D-187 Outside tools on one page, each where the user puts it (RFC-0009 A, RV-155)

- Status: Accepted (owner 2026-10-22: "브라우저를 열 수 있는 링크만 제공해요 ... import 보다는 위치 지정 방법으로 통일하는 것이 가장 깔끔해 보여요. 각 플러그인이나 외부 라이브러리 별로 각자 따로 설정할 수 있게요", then "모두 추천대로 해 주세요"). RFC-0009; plan `docs/plans/active/2026-10-22-RV-155-external-tools.md`.
- Decision:
  - Settings › **External** (a page of its own, `RUBRAVIEW_TAB_TOOLS`) holds every outside tool, one section each: what was found, a **Get it** link that only opens the makers' page in the browser, which file to take, and where it is. Rubraview ships, mirrors and copies none of them; each one's licence is its own (RFC-0009 §1).
  - FFmpeg moves there from Video, the Rubraview plug-ins from Display. The keys stay (`video.ffmpeg_dir`, `edit.plugins`, `edit.plugin_folder`): no settings file changes.
  - FFmpeg's **Import** is gone. FFmpeg is looked for in the folder named, then beside the program, then in the settings folder's `ffmpeg` that an Import of an older version filled (still read, never written); the status line names which.
  - One release with D-188 (RFC-0009's order put the hostile-input checks first; both were ready together).
- Consequences: `test_settings_doc` (the page, no `ffmpeg.import`, room for the tools to come), `test_ui_settings` (the FFmpeg notes on the page), `test_settings` (eleven pages). VM: the page, and FFmpeg found from each of the three places.

## 2026-10-22: D-188 Hostile input: our own fuzzer in every gate (RV-156)

- Status: Accepted (owner 2026-10-22: "파일을 읽거나 처리할 때, 잘못된 데이터를 일부러 집어넣어 공격하는 것에 대한 검증 시스템을 넣어주세요", with "모두 추천대로"). Plan `docs/plans/active/2026-10-22-RV-156-hostile-input.md`.
- Decision:
  - No libFuzzer on the build host (clang's sanitizer runtime is not installed), so a small coverage-guided fuzzer of our own: the core built with `-fsanitize-coverage=trace-pc` and ASan + UBSan (`halt_on_error`); `tests/fuzz/driver.c` keeps inputs that reach new edges and mutates them (bits, bytes, boundary values in both byte orders, length fields, cuts, insertions, repeats, splices, text separators); an input that runs past 2 s is a finding; every finding is written to `build/fuzz/found/` with the command that replays it.
  - Each input sits in a buffer of exactly its size; arena allocations are wrapped at link time (`--wrap=proven_arena_alloc_aligned`, `..._realloc_aligned`) so the arena's unused bytes stay poisoned and a read past an arena allocation is caught too.
  - 29 targets: every reader of outside bytes in `src/core` (EXIF / IPTC / privacy strip, the details reader and writers, the details .txt, AVIF, APNG, BigTIFF, jpegtran, Matroska, MP4, PGS, VobSub, subtitles, music tags, lyrics and cue sheets, ComicInfo, INI, settings, language packs, text encodings, the text view, archive names, playlists, history, favourites, keymaps, toolboxes, a plug-in child's answer, the command line). Seeds in `tests/fuzz/corpus/`, made by `tests/fuzz/make-seeds.py` and the unit tests' builders; a fixed finding stays there as a seed.
  - `make test` ends with `fuzz-smoke` (every target, seed 1, 1000 runs or 1 s each, about 12 s); `scripts/fuzz.sh <target|all> <seconds>` runs long.
  - What it cannot reach: Windows' codecs (WIC, Media Foundation), the user's FFmpeg, and a plug-in DLL, which is code — for those the child process, its job object and plug-ins off by default are the defence.
  - Found and fixed in the first runs: a WebP whose first chunk said VP8X with fewer than ten bytes (a copy of minus one byte); an AVIF whose iinf, pitm or iref box was shorter than its fields (a copy of minus six); libjpeg's memory destination freeing the buffer it had handed back once it grew it, so a damaged JPEG that failed after that was freed twice (now our own destination).
- Consequences: test index T232–T233; LESSONS check on counts and sizes read from a file.

## 2026-10-22: D-189 frei0r is not built in (RFC-0009 B withdrawn, RV-155)

- Status: Accepted (owner 2026-10-22, while B was being verified: "frei0r 이거는 GPL 이니까 우리가 연결해서 쓰면 안되지 않을까? 독립 exe 형식일 때 연결해서 쓰는게 아니라면 말이지. 잘 생각해 보고, 웬만하면 넣지 말자").
- Decision:
  - frei0r's filters are DLLs that a host loads and calls, sharing its structures: even in our child process that is our program linked with GPL code, which the FSF counts as one combined program. Rubraview stays out of that: no frei0r host, no frei0r section, no `--frei0r`. The work done (a folder described by one child, parameter rows, padding to eight) was verified on the VM and is not shipped; it is kept as a patch outside the trees, not in them.
  - The line for RFC-0009's other tools: a tool run as a program of its own and talked to through files and its command line (G'MIC's `gmic.exe`) is fine; a library loaded into our process is fine only under a licence that allows it (FFmpeg's LGPL build, as now).
  - Kept from B: the child's error text is read only within its field (`%.*s`), so a plug-in child that leaves it unterminated cannot make the viewer read past it.
  - Learned on the way, for whoever looks again: frei0r's own 3.6.0 win64 zip is a debug build (every filter imports `vcruntime140d.dll`), so it runs only where Visual Studio is installed.
- Consequences: RFC-0009 §3 withdrawn; C (G'MIC) and D (FFmpeg's filters) go on.

## 2026-10-22: D-190 Internet radio in playlists (RV-157)

- Status: Accepted (owner 2026-10-22: "mms 라디오 재생 기능도 포함시켜 주세요. mms 주소가 적힌 플레이리스트를 재생할 수 있게 ... 주소에 대해 제목을 따로 지정할 수 있는 목록 형식"; the shape is the recommendation, approved in advance by the standing "다 추천대로 진행").
- Decision:
  - A playlist entry that is an address (`http`, `https`, `mms`, `mmsh`, `mmst`; `stream.h`) is a station: a media page whose path is the address and whose name is the title the list gives it (else host and path, without a user, password or query). The list format with titles is Extended M3U (`#EXTINF:-1,Title`), already read and written; `.pls` (`FileN=`/`TitleN=`) and `.asx` / `.wax` / `.wvx` (each entry's first `<ref href>` and its `<title>`) are read. A list not in UTF-8 is read in its guessed code page. Save the list keeps addresses and titles.
  - FFmpeg alone plays a station (Media Foundation refuses addresses in `rubraview_pal_media_open`): `protocol_whitelist` `http,https,tcp,tls,crypto,mmsh,mmst` (no `file`, `pipe`, `concat`, `subfile`, whatever a redirect names), 8 s to answer, `rw_timeout` 10 s, HTTP reconnects, an interrupt callback on the player's quit flag; `mms://` is tried as `mmsh://` then `mmst://` (FFmpeg has no `mms`). A station is live: no length, no seeking, nothing opened ahead of it, no tags, words or subtitles read, no second connection for subtitles.
  - It is connected to off the main thread (`station_job_*`): the title says "connecting...", turning away lets the job go and its thread closes whatever it opens.
  - Nothing on the disk or in the shell is asked about a station: thumbnails, the shell's picture and Explorer's reveal refuse addresses in the PAL.
  - The FFmpeg messages that still named Settings › Video › Import (gone in 1.33.0) name Settings › External.
- Consequences: `test_playlist` (stations in the three formats, the scheme rules, mms's pair), `test_pagesource` (stations kept in order by title), fuzz targets `pls` and `asx`. Seen on the VM with a live MP3 on the loopback: plays with "live" in the title, the window never hung while a refused mms and a black-holed address were tried, a redirect to a playable local MP3 was refused. MMS itself could not be tried against a server (none can be run here).

## 2026-10-22: D-191 One string view, proven's (RV-159; supersedes D-32's "u8str_t stays")

- Status: Accepted (owner 2026-10-22, after the proven_c_lib session relayed "proven c lib 기반 타입으로 재작성하라고 안내해 줘요": "다른 세션에서 온 요청을 참고하여, proven c lib 의 문자열 스타일을 적극적으로 도입하여 활용하고, 중복된 유사한 구현은 proven 쪽으로 합쳐 하나로 만들어 줘").
- Decision:
  - `u8str_t` (`const char *ptr`, `len`) is gone; every view is `proven_u8str_view_t` (`const proven_byte_t *ptr`, `size`), every literal `PROVEN_LIT`, about 3,200 places in the headers, the core, the PAL, the app, the tests and `tools/conf_samples.c`. Bytes meet `char` only at the CRT and Win32 (`strcmp`, `MultiByteToWideChar`, `%.*s` with a pointer chosen by `?:`), with one cast there. `rubraview_u8(ptr, size)` makes a view from either character type.
  - Done by the compiler: each "no member `len`" and each pointer-sign error was fixed where gcc and mingw reported it (a script in the scratchpad), then what was left by hand; the bytes now being unsigned changes nothing found (every ordered comparison of a view's byte is with an ASCII character, or was already cast).
  - One implementation, proven's: `rubraview_u8_eq` / `_eq_lit` / `_starts_with` → `proven_u8str_view_eq` / `_starts_with` (580 places); eight local trims (`ini`, `keymap`, `playlist`, `comicinfo`, `subtitle`, `lyrics`, `fontspec`, `matroska`) → `proven_u8str_view_trim` (it also trims `\n \v \f \r`); three arena byte buffers (`batch`, `ini`, `playlist`) → `proven_u8str_t` with `proven_u8str_append_grow` on `proven_arena_as_allocator` (`rubraview_text_append`, `rubraview_text_view`); `utf8.c`'s decoding and validation and `textenc.c`'s UTF-8 step → `proven_utf8_decode_next`; `textenc.c`'s encoder → `rubraview_utf8_encode`.
  - Kept, asked of proven_c_lib on 2026-10-22 (its owner decides): ASCII case-blind equality and prefix (`rubraview_u8_eq_lit_ci`, `_starts_with_ci`), one code point to UTF-8 (`rubraview_utf8_encode`), a whole-view UTF-8 check, a view from `(const void *, size)`.
  - proven's empty view has no pointer (`{NULL, 0}`): a byte function is not handed it (found by the fuzzer in `.asx` titles on the first run).
  - Found on the way: the open-file screen's crumbs "PC" and "Recent" were given fixed lengths 2 and 6, wrong for a translation; they take the translation's length.
- Consequences: `scripts/check-actions.py` (handlers by `proven_u8str_view_eq(action, PROVEN_LIT(...))`; `action_words.c` regenerated), `check-settings.py`, `check-store.py`, `make-menu-package.py` read `PROVEN_LIT("...")`; `check-conf-format.py` builds proven's `u8str`, `utf`, `u16str` and `buffer`. A fuzz finding kept as `tests/fuzz/corpus/asx/found-125d9658496e302c`.

## 2026-10-22: D-192 G'MIC's filters, by the user's own gmic.exe (RFC-0009 C, RV-155)

- Status: Accepted (RFC-0009, owner 2026-10-22 "모두 추천대로 해 주세요", the filter lists in its scope; again "남은 필터들도 구현해 주시고"). D-189's line holds: G'MIC is a program of its own, given files and a command line, never loaded into ours.
- Decision:
  - Settings › External › G'MIC: `[gmic] path` (gmic.exe or its folder), a link to gmic.eu/download.html, a status line, and **Make the filter list**: `gmic up` (G'MIC fetches its filter definitions from gmic.eu itself) and then `gmic -v -1 parse_gui json ot <file>`, off the main thread (about three minutes on the VM), kept beside the settings as `gmic-filters.json` and read at start.
  - `gmic.c` reads the list (JSON in a scratch arena given back afterwards: about ten times the text; too large, nested past 32, out of room are each said so) into categories, filters and their parameters by place (`int float bool choice color point text file folder value button`; markup taken out of names; a command that is not one word is refused, so a list from elsewhere cannot slip in a second command) and builds a filter's arguments: numbers clamped, a choice's index, colour and point numbers only, text quoted with `\ " $ { }` escaped (what is typed stays text, never a substitution).
  - Edit: G'MIC (a category), its filter, up to 24 parameter rows (sliders, toggles, choices; text, colour, point, file and folder typed in the box), **Run G'MIC: a step**, and **Type a G'MIC command...** for any command. A step (`RUBRAVIEW_STEP_GMIC`, the command in `gmic[1024]`, which every filter's defaults but one fits) is run by the plug-in runner's path: the picture as an 8-bit PNG in the temporary folder (an ASCII or short name), `gmic in.png <command> -o out.png`, read back; no window, its handles only, a job that ends it and all it started, 10 minutes, Esc; its last line said when it fails. On the whole picture a filter may change the size. The change list names a step by its filter. The last four results are kept, so the preview does not run it again.
  - Batch: `--gmic="<command>" --gmic-exe=<gmic.exe or its folder>`.
  - The Edit window's rows: at most 128 (`RUBRAVIEW_PANEL_MAX_ROWS`).
- Consequences: `test_gmic`, `test_edit` (a G'MIC step, its size changing), `test_batchrun`, `test_settings_doc`; fuzz target `gmic`. Seen on the VM with G'MIC 4.0.6's command-line zip: the list made by the button (1237 filters in 54 categories), Arrays & Tiles › Array [Mirrored] with Expand Size run and saved at 240 x 160 from 120 x 80, `negate` typed, an unknown command refused with G'MIC's own words, `--gmic="mirror x"` in the batch, nothing left in the temporary folder. Found on the way: a list read in too little room was called "not G'MIC's JSON"; it is now read in room of its own.

## 2026-10-22: D-193 FFmpeg's filters, by avfilter of the user's FFmpeg, inside the program (RFC-0009 D, RV-155)

- Status: Accepted (RFC-0009 §5, owner 2026-10-22 "모두 추천대로 해 주세요"; again "남은 필터들도 구현해 주시고"). It follows D-8's line, not D-189's: avfilter is LGPL, a part of the FFmpeg the user already names, and FFmpeg's decoders run inside the program already; the GPL-only ones are not in the LGPL build the settings recommend, and FFmpeg's own doors to other code are refused (below).
- Decision:
  - `avfilter-12.dll` is a sixth, optional DLL: loaded only from the folder FFmpeg's avutil was loaded from, its major version checked; without it FFmpeg plays and reads as before and only the filters are missing. libavfilter 9.0.2's five public headers are vendored beside the other five libraries' (R005).
  - The list (`pal_ffilter_win32.c`): `av_filter_iterate`, the filters with one video input and one video output that change the picture (no dynamic pads, no graphics card's, no metadata-only), their options from AVOptions as rows: an int, a float and a bool with a usable range as sliders and toggles, an option with named constants as a choice by name, anything else (sizes, colours, expressions, flags, arrays, numbers too wide) typed; deprecated, read-only and alias options left out; at most 32 shown. Grouped by first letter into about 24 a group ("a – c"). FFmpeg 9.0's LGPL build lists 158.
  - `ffilter.c` builds a filter's graph from its rows: only the options changed from their defaults, clamped, a choice by its constant's name, typed text escaped twice (`\` before `\ ' :` for the filter's options, then `\ ' [ ] , ;` for the graph; checked by reading it back with FFmpeg's own rules).
  - Refused before FFmpeg sees a graph (a typed one, a built one, `--ffmpeg-filter`): `movie`, `amovie` (open files or addresses while the graph is built), `zmq`, `azmq` (a network port), `frei0r`, `frei0r_src`, `ladspa`, `lv2` (load other code into the program; D-189) — any word of the graph that is such a name, with `'` and `\` taken out as FFmpeg would.
  - A run: the picture in as BGRA to `buffer`, the graph, `buffersink` constrained to BGRA (`pixel_formats`), one frame and then the end; the result any size. FFmpeg's first error line (thread-local, through a process-wide log callback that passes other threads' messages on) is the step's message. It runs in the program: no time limit and no Esc (said on the settings page and in the manual).
  - Edit: FFmpeg filters (a group), its filter (with what it does), up to 24 option rows, **Run the FFmpeg filter: a step**, **Type an FFmpeg filter graph...**. A step is `RUBRAVIEW_STEP_FFMPEG`, the graph in the step's `command[1024]` (G'MIC's field, renamed); run by the plug-in runner's path; the last four results kept. Settings › External › FFmpeg: a **Filters** status line (how many, or why none). Batch: `--ffmpeg-filter="<graph>"`.
  - The Edit window's rows: at most 192 (`RUBRAVIEW_PANEL_MAX_ROWS`), room for G'MIC's and FFmpeg's together.
- Consequences: `test_ffilter` (graph, escaping read back, refused names, groups), `test_edit` (an FFmpeg step, its size changing), `test_batchrun` (`--ffmpeg-filter`, a refused one), `test_settings_doc` (the Filters row, both download links); fuzz target `ffgraph`. Seen on the VM with FFmpeg 9.0's LGPL build: `hflip` and `negate` pixel for pixel; `unsharp=5:5:1.0`, `hue=s=0`, `colorlevels`, `pad` identical to `ffmpeg.exe -vf "format=bgra,<graph>"` on every pixel compared; `scale=iw/2:ih/2` and `transpose=1` change the size; `No such filter: 'eq'` (GPL-only, not in the LGPL build: the examples use `unsharp`) and `No option name near '2'` shown as FFmpeg says them; a refused graph is a bad value on the command line; without the DLL the step says where it belongs; in Edit the groups, a filter's rows, a run and a typed `hflip` as steps; the status line said 158 filters.

## 2026-10-22: D-194 proven_c_lib v0.76.0, and our five copies gone (RV-160)

- Status: Accepted (owner 2026-10-22 "하지 않은 것들 다 진행 바랍니다", after the proven_c_lib session's note that v0.76.0 holds the helpers D-191 asked for, RFC-0022: "Re-vendor proven when you next take it, then delete yours").
- Decision:
  - `vendor/proven` is `v0.76.0` (`2e5a35f`), every file as the tag has it; FultaArc is built on it too (its own upstream still names `981911b`; every FultaArc source compiles against v0.76.0 unchanged, and the gate's archive tests read and write with it).
  - Surveyed first: every core, host PAL, test, fuzz and FultaArc source compiled against v0.76.0 with no error or warning; of proven's Changed and Removed entries from 0.7 to 0.76, only `proven_fs_remove` and `proven_fs_rename`'s refusal codes touch a call made here (FultaArc ignores the first and tests the second for success only).
  - Ours gone for proven's: `rubraview_u8_eq_lit_ci` → `proven_u8str_view_eq_ascii_ci`, `rubraview_u8_starts_with_ci` → `proven_u8str_view_starts_with_ascii_ci` (a literal by `PROVEN_LIT`, a C string by `proven_u8str_view_from_cstr`), `rubraview_u8` → `proven_u8str_view_from_bytes`, `rubraview_utf8_validate` → `proven_utf8_validate(view, NULL) == PROVEN_OK`, `rubraview_utf8_encode` → `proven_utf8_encode_one` (four bytes; each caller checks its own room). `rubraview_ascii_lower` stays (one letter, for sorting).
- Consequences: `test_utf8` checks proven's encoder by length and refusal, and that validation names the first bad byte; the other tests unchanged.

## 2026-10-22: D-195 Radio, next: the playing title, fall-backs, lists that addresses name, an address typed (RV-158)

- Status: Accepted (owner 2026-10-22 "하지 않은 것들 다 진행 바랍니다"; RV-158 from RV-157's plan).
- Decision:
  - The playing title: FFmpeg's HTTP asks for ICY metadata (`icy` on by default); the decode thread reads `icy_metadata_packet` once a second and `rubraview_stream_icy_title` takes `StreamTitle` from it (to the `';` before `StreamUrl=`, else the last `';`: stations do not escape a `'` or `;` in a title; control bytes become spaces; Latin-1 becomes UTF-8; cut on a character). The title bar shows `station — song`.
  - Fall-backs: `rubraview_playlist_parse_asx` keeps an entry's other `<ref>`s (`alternates`, at most 7); opening a list notes them by address for the run; the station job tries the address, then those.
  - A list an address names: `rubraview_stream_is_list_address` (`.pls`, `.m3u`, `.asx`, `.wax`, `.wvx` before any `?`; not `.m3u8`, which is HLS) is fetched by `rubraview_pal_ffmpeg_fetch` (FFmpeg's avio, the station whitelist, 8 s, 64 KB, http and https only), decoded as a list file is, and its stations join the tries; an address that will not play is fetched once and read the same way (a list served without an extension). A list named by a fetched list is not followed (said on screen). At most 8 tries a station.
  - The list window's bar: **URL** beside Add; `address title` typed (`rubraview_stream_split_typed`) joins the list at its end and plays. Adding with "sorted" kept no station before (they cannot be `stat`ed); they are kept now.
- Consequences: `test_playlist` (alternates, list addresses, ICY titles, the typed split), `test_ui_listwin` (seven buttons); fuzz target `icy`. Seen on the VM with the loopback server: `listen.pls` read and its stream played with the ICY title changing every five seconds; a list served as `/bare` read after the open failed; `nest.pls` stopped at the second list; an `.asx` whose first ref is a closed port played its second; an address typed with its title joined the list and played; a public Icecast station (SomaFM Groove Salad) showed its song in the title.

## 2026-10-23: D-196 Tests by area, the changed areas run on their own; objects built once (RV-161, RV-162)

- Status: Accepted (owner 2026-10-23: "대소문자 비교 코드를 proven 쪽으로 옮기고 테스트 목록 문서도 분할 및 정리합시다";
  "테스트는 종류에 따라 나누면 좋겠네요 ... 코드 변경된 영역만 새로 수행하게"). Plan `docs/plans/archive/2026-10-23-RV-162-test-areas.md`.
- Decision:
  - Case-blind comparisons (RV-161, after D-194): every ASCII equality or prefix that ignores case is proven's
    `proven_u8str_view_eq_ascii_ci` / `_starts_with_ascii_ci`, about thirty places in twenty files. What stays ours:
    - ordering (`sort.c`, font names);
    - wildcards (`glob.c`);
    - folding that also folds separators (`rubraview_path_same`, the picker's archive paths);
    - Unicode folding (the text viewer's find);
    - `rubraview_ascii_lower` for writing lower case.
  - Six test areas in `tests/areas.mk`: base, image, files, media, text, ui. Every test and every core module is in
    exactly one area. `scripts/test-changed.sh --check` says so.
  - The core and the host PAL are compiled once into `build/host/` with header dependencies (`-MMD -MP`). Each test links
    those objects; before, each test compiled all hundred sources itself, and no header was a dependency.
  - `make test-area AREA=...` runs the tests of some areas.
  - `scripts/test-changed.sh` picks the areas and tests from the changed files:
    - a module's area;
    - the tests whose dependency files name its header;
    - everything for `core.h`, the host PAL, `vendor/`, the Makefile or the areas.
  - `make test`, and so the gate and every release, still runs every test. Area runs are the working loop, not the proof.
  - The test catalog is split the same way: `docs/tests/index/<area>.md`, plus `vm.md` for checks that are not a host unit
    test and `retired.md` for superseded ones. `docs/tests/test-index.md` keeps the rules and the routing. Every row has
    six cells again (95 had lost the Detail cell). The tests that had no row got one (T238 `test_pgs`, T239 `test_music`,
    T240 `test_classify`). The two rows for removed archive tests are retired.
  - Next (RV-163): `src/app/main.c` split by the same areas, one area a release, media first.
- Consequences:
  - The run after one changed core file: 297 s before, 90 s after with every test.
  - The media area alone: 5 s.
  - A cold `make test`: 134 s.
  - The pass count is unchanged: 91 test programs and the fuzz smoke.

## 2026-10-23: D-197 The program's files by area: app.h shared, media.c the first (RV-163)

- Status: Accepted (owner 2026-10-23: "다음 진행 바랍니다", RV-163 as recommended after D-196). Plan
  `docs/plans/archive/2026-10-23-RV-163-app-media.md`.
- Decision:
  - `src/app/main.c` stops being one translation unit:
    - `src/app/app.h` holds what every file of the program shares: its first 1,300 lines as they were (includes,
      macros, page and job types, `app_state_t`), its sixteen file-scope variables declared `extern` (defined in
      `main.c`), its small helpers `static inline`, and the prototypes of the 51 functions called across files.
    - `src/app/media.c` holds the first media run, moved as it was: video and sound pages, music that outlives its page,
      stations, what plays after an end, a track into the next.
    - The rest stays in `main.c` until its area moves.
  - A move is pure. The only edits allowed are:
    - `static` dropped on a function another file calls;
    - a definition two files need moved into `app.h` (two macros and the `FRAME_*` enum here).
    - An audit rebuilds the old file from the new ones and names every other difference.
  - The next runs move one area a release: the rest of media (the Sub tile, playlist window, equaliser, A-B, mini
    player, subtitle windows), then edit, the picker, settings.
  - `scripts/check-actions.py` and `check-settings.py` read every `src/app/*.c`.
  - Four scripts had become unlinked copies in the public tree, newer than the private ones and in no history:
    - `check-actions.py`, `check-conf-format.py`, `make-icon.py` and `scripts/README.md`;
    - each copy was taken into the private tree and its link put back.
- Consequences:
  - `main.c` went from 31,217 to 28,333 lines. `media.c` is 1,619 lines and `app.h` 1,359.
  - Audit: 73 lines with `static` dropped and 5 lines moved to `app.h`; the only other differences are two blank
    lines at the ends of files.
  - The Windows build is clean under `-Werror`, and gate t2 passes.
  - On the VM:
    - a film played, paused, sought and stopped at its end;
    - a song handed on to the next (2/3 to 3/3), and the last one stopped, as 1.39.0 does;
    - a `.pls` station's ICY title changed;
    - an `.asx` fell back to its second ref.

## 2026-10-24: D-198 `wWinMain` cut into its start, its loop and its end, by a named list of edits (RV-163)

- Status: Accepted (owner 2026-10-24: "Q1 받아들이고 진행", then "Q2-A, Q3-B"). Plan
  `docs/plans/archive/2026-10-24-RV-163-wwinmain.md`.
- Context: after 1.39.18, `main.c` is its globals and `wWinMain` (1,351 lines). D-197's pure move cannot take a part
  of one function out: every line names the local `app` as `app.x` or `&app`, and inside a function that takes
  `app_state_t *app` each becomes `app->x` or `app`.
- Decision:
  - Five parts, one a release: the end (`shutdown.c`), the loop's pass (`frame.c`), the event switch (`events.c`),
    the command line (`cmdline.c`) and the start (`appstart.c`). The `while` stays in `wWinMain`, which keeps
    `app_state_t app` and `static rubraview_mem_t mem`.
  - Allowed edits, applied in this order to the old lines:
    - moved left to a function body's depth;
    - `app.` becomes `app->` and `&app` (not before `->`) becomes `app`;
    - in the event switch, `event.` becomes `event->` and `&event` becomes `event`;
    - where the memory is passed, `mem.` becomes `mem->` and `&mem` becomes `mem`;
    - each function's header and closing brace, and the call that takes the part's place;
    - only the lines named here.
  - Named here:
    - `app_end` takes `arena` again from `app->arena` (one line).
    - The loop's five `last_*` locals become a `frame_clock_t` in `wWinMain`, passed by pointer (Q2-A), so only the
      loop sees them, as now.
    - The command line's nine early exits each lose their `rubraview_mem_release(&mem); CoUninitialize();` and say
      "ended, with this code". `wWinMain`, which set both up, releases them once (Q3-B). The start's two failure
      exits are not alike (one destroys the window first), so they keep their own.
  - The audit rebuilds `main.c` from the new one with each call put back to the old lines, and puts the old lines
    through these edits to compare with the new body. Every other difference is named.
  - Not taken:
    - `app` as a file-scope global, so lines keep `app.`: every function has a parameter `app` that would hide it,
      and it would move RFC-0006's state out of `wWinMain`'s frame.
    - Cutting the event switch into a function a case: a case's `break` would become `return`.
- Consequences:
  - 1.39.19: `shutdown.c` (`app_end`, 60 lines moved; 42 changed by the `app` edit alone, one line added).
  - The VM smoke for the end, against 1.39.18: a book left at a page, closed with Esc (exit 0), opened again at that
    page. The settings folder's files were alike in name and size.
  - 1.39.21: `frame.c`. `frame_fit_boxes` takes 17 lines (13 changed by the named edits) and `frame_tick` 165 (111
    changed). In `wWinMain` the five `last_*` declarations became one `frame_clock_t frame_clock` initialiser; the
    comment of `last_scene_signature` went with its field into `app.h`. The VM smoke against 1.39.20 compared turning
    pages, the files window, a GIF played, paused and stepped, a film to its end, a song into the next, and the CPU
    time in each. Each pair was within the spread between the two runs of the same build.
  - 1.39.25: `events.c` (`frame_event`, the whole switch: 749 lines moved, 422 changed by the `app` and `event` edits
    alone, nothing else). It takes the event as `const`, and it built so: no case writes it. Of `wWinMain`'s locals
    only `app` reaches it; its 27 `dpi` are its own (a local of one case and `event->dpi`), there being no `dpi` at
    file scope. The VM smoke against 1.39.24: turning pages and Home/End, rotating, zooming out, the wheel, a click on
    the page, the toolbox, the open-file screen and a click in it, the files window and the information window, each
    the same title and window in both, and the same screen apart from the window's 1-pixel frame. A file dropped from
    Explorer was not tried: the drop helper could not find the file in Explorer with either build.
  - 1.39.26: `cmdline.c` (`run_command_line(arena, &exit_code)`: 178 lines moved, none changed by a rule; the nine
    early ends, each `rubraview_mem_release(&mem); CoUninitialize(); return N;`, became `*exit_code = N; return
    true;`, and `return false;` closes it). The out parameter is `exit_code`, not `code`: five of the blocks have an
    `int code` of their own. Every `return` in it is `true` or the last `false`. `wWinMain` releases the memory and
    COM once when it returns true, in the old order. The VM smoke against 1.39.25: a bad argument (2 and its line),
    `--version`, `--diag` on a photo, `--batch` (the two PNGs alike byte for byte), `--register-shell --types=wmv`
    and `--unregister-shell`, a second launch handing its file to the open window (exit 0, one process) and
    `--open-only` to it: the same codes, lines and windows in both.
  - 1.39.27: `appstart.c` (`app_start(&app, &mem)`, the last part: 111 lines moved, 61 changed by the `app` and
    `mem` edits alone). Added: `arena` taken again as `&mem->persist.arena`, as in `shutdown.c`, and the closing
    `return true;`. The two failures (no window; no renderer, after its report and the window let go) each lost
    `rubraview_mem_release(mem); CoUninitialize();` and return false; `wWinMain` releases the memory and COM and
    returns 1, in the old order. `win_w`, `win_h` and `dpi` went with it: nothing after it read them. The loop's
    clock stays in `wWinMain`. `wWinMain` is now 86 lines, not the plan's 40: the error mode, the plug-in child and
    the loop keep their comments. The VM smoke against 1.39.26: a plain launch, a picture, a film, a book, the book
    at `--page=3` (3/4) and `--page=99` (1/4), and the book opened again where `--page=3` left it. Each gave the same
    title and exit 0 on close in both, and the same settings files by name and size. The screens were the same
    apart from the taskbar's clock and the film's frame. On the very first launch the release build's title bar
    was hidden; three launches more of each showed it in both, alike pixel for pixel. The two failures were not
    provoked.

## 2026-10-25: D-199 A settled page drawn from a copy of the window on a software adapter (RV-166)

- Status: Accepted (owner 2026-10-25: "A 화면 크기 사본 (권장)", then "모두 추천대로 해 주세요": only on a software
  adapter, the plan as written). Plan `docs/plans/archive/2026-10-25-RV-166-screen-copy.md`.
- Context: at rest the loop sleeps and the process uses no CPU. In the 3 s after an input (`IDLE_REDRAW_GRACE`) every
  pass draws, and without a graphics card Direct2D's high-quality cubic reduction of a 12-megapixel photo cost about
  a core (1.8 s of CPU a second after a pointer move on the VM; 0.01 with the page not drawn, 0 drawn bilinear).
- Decision:
  - Only on a software adapter: WARP, or the hardware path landing on Microsoft's Basic Render Driver (DXGI vendor
    0x1414). Elsewhere nothing changes.
  - A page draw is keyed by its texture, the texture's content generation (bumped on every upload and video copy),
    the exact transform, the whole source, the filter and the target's size. Eligible only at full opacity, with a
    smoothing filter, for a reduction, never a film's texture or an HDR target.
  - Drawn with the same key in two frames running, it is drawn once more into a bitmap the size of the target, at
    its own place, and from then on the page's rectangle of that bitmap is copied 1:1 (nearest). Two slots, one per
    page of a spread.
  - Copies go when not drawn in the frame before, when the texture is destroyed or uploaded again, and with the
    back buffer (resize, HDR switch, device loss, close). A pan or a zoom changes the key; a copy is made again once
    it stops.
  - The decision is `src/core/screencopy.c` (host-tested); the drawing is the Direct2D backend's. The information
    window says "Settled pages: drawn from a copy at screen size" when it is on.
- Not taken:
  - A copy the size of the page's place on screen, moved by whole pixels: high-quality cubic came out up to 2 levels
    off on some 30 000 pixels (T246). The copy of the whole target is identical.
  - (B) drawing in the 3 s only when something changed: the hover, the boxes', title bar's fades and the pointer
    hiding are not in the scene summary; (C) keeping it as designed.
- Consequences: up to two window-sized bitmaps more in memory on a software adapter (3.3 MB each at 1100x760).
  On the VM, the 3 s after a pointer move on the photo went from 1.7 s of CPU a second to 0.03; settled screens are
  identical to 1.39.21's.

## 2026-10-25: D-200 A picture opened on its own brings only its folder's pictures (RV-168)

- Status: Accepted (owner 2026-10-25: "이미지 파일 열을 때 같은 폴더 사진들 자동으로 같이 목록에 추가해서 열게",
  "단, 이미지만요", then "처음 열 때 이미지만").
- Context: a file opened by name lists its folder through Settings › Files › Show, "all" as it comes, so a photo
  brought the folder's films and songs into the list too. A file sent to a window already open joins its list on its
  own (D-100); that stays.
- Decision: when the file opened is a picture and Show is "all", the folder is listed with "pictures"
  (`rubraview_folder_show_for`). The choice holds while that folder is listed again (a sort, a file removed or
  added). A film, a song, a folder, an archive or a playlist opened lists as before; a Show the reader chose is
  kept. The file opened is always in the list.
- Not taken: a setting of its own. The owner asked for this behaviour, and opening a film, a song or the folder still
  gives the mixed list.

## 2026-10-25: D-201 A file opened brings its own kind, a folder everything; a setting decides (RV-169)

- Status: Accepted (owner 2026-10-25: "폴더를 열 때는 폴더 안의 등록된 미디어 다 추가, 음악이나 영상도 음악이면 같은 폴더 내
  음악만, 동영상도 같은 폴더 내 영상만, 움직이는 그림은 그림취급으로 처리. 그리고 설정옵션으로 조절 가능하게."). Widens D-200.
- Decision:
  - A file opened on its own lists its folder with its own kind: a picture the pictures (an animated GIF, APNG or
    WebP is a picture: its extension is among the pictures'), a film the films, a song the songs. A folder opened
    lists every kind Show lets in. An archive or a playlist is unchanged.
  - Settings › Files › "A file opened brings its own kind" (`files.same_kind`, on as it comes). Off, Show alone
    decides, as before 1.39.23. A Show the reader chose (pictures, films, music) is kept either way. A change lists
    the open folder again.
  - `rubraview_folder_show_for(show, opened_kind, same_kind)` decides; the kind is kept while that folder is listed
    again.

## 2026-10-25: D-202 `.8bf` filters are not built (RFC-0008 withdrawn, RV-138 closed)

- Status: Accepted (owner 2026-10-25: ".8bf는 구현하지 않습니다.").
- Decision: Rubraview hosts no Photoshop-compatible `.8bf` plug-ins. RFC-0008's clean-room host is not built, and its
  three questions are moot. Filters from outside stay what RFC-0007 phase 1 (D-186), G'MIC (D-192) and FFmpeg's
  filters (D-193) give.
- Consequences: RFC-0008 is withdrawn; its licence research stays in it for whoever looks again. RV-138 is closed
  with phase 1 as its result.

## 2026-10-25: D-203 A list's scroll bar moves it; its two buttons together at its foot (RV-170)

- Status: Accepted (owner 2026-10-25: "재생목록이나 각종 창에서, 스크롤바로도 이동할 수 있게 해 주세요. 클릭을 하거나
  스크롤바를 드래그해도 목록에서 이동 가능하게 해 주세요."; asked, "막대 있는 곳 + 열기 화면·정보 창 (권장)" and
  "한 화면씩 이동"; then "스크롤바에서 위아래 이동 버튼은 아래쪽에 한곳에 몰아서 표시해 주세요.").
- Decision:
  - Every list that showed a thin bar (the playlist, the files window, recent files, favourites, the subtitle
    window, the settings page, the font list, a list of choices) and the open-file screen and the information
    window have a bar 12 px (at 100 %) wide at the list's right edge: the track, then ▲ over ▼ at its foot.
  - The thumb dragged moves the list with the pointer (also when the pointer leaves the bar sideways). A press on
    the track beside the thumb moves a screenful toward it; held, it goes on after 0.4 s every 0.05 s until the
    thumb reaches the pointer. A button moves a row (a row of tiles on the open-file screen); held, likewise, while
    the pointer stays on it.
  - `rubraview_scrollbar_*` (`ui_scrollbar.c`) holds the arithmetic and is tested on the host (T252);
    `scrollbars.c` holds the press, the drag, the held part (`sb_which`, kept awake by the loop while held) and the
    look for all; each list says where its bar is and how it is moved.
  - The bar's strip is taken from the rows under it: a press there no longer reaches a row (1.39.27 started a
    row's drag there, which could reorder the list).
- Consequences: the settings page's own track press (1.25.0, a jump to the place pressed) is the screenful now, as
  everywhere. VM against 1.39.27 (T253), every one of the ten lists (the subtitle window, recent, favourites,
  the font list and a list of choices on a second pass the same day). Edit's panels and a text file's page have no
  bar yet.

## 2026-10-25: D-204 The wheel over F turns the files; over R, the buttons a row (RV-171)

- Status: Accepted (owner 2026-10-25: "F 버튼 위에서 휠을 돌리면 아래에 미리보기 막대바가 옵션에 따라 보이거나
  안보이거나 하면서 파일목록에서 앞뒤로 움직이게 해 주세요. 툴바 크기 조정은 R 위에서의 드래그나 휠 조작으로
  옮겨갔으니까요.").
- Decision: the plain wheel over F goes to the file before (up) or after (down), as the wheel over a picture does,
  and brings up the thumbnail strip only while Settings › Viewer › Wheel strip is on. The buttons a row, which the
  wheel over F set since 1.25.0, are set by the wheel over R (R had only its drag). Alt + wheel over F (see-through)
  and the wheel over T (the buttons' size) stay. The hints of F and R, the settings page's note and the manual say
  so, in the five language packs too.
- Consequences: VM against 1.39.27 (T254).

## 2026-10-26: D-205 Panels and a text page have the lists' scroll bar, from one path (RV-172)

- Status: Accepted (owner 2026-10-26: "Edit 패널과 텍스트 보기에도 스크롤바 넣어 주세요. 공통된 gui 코드로 처리하도록
  하여 코드의 중복을 줄이고 효과적으로 돌아가게 해 주세요.").
- Decision:
  - The panel model says where a panel's bars are: `rubraview_panel_scrollbar(panel, column)` (pixels; for a bare
    panel one to each column, at its right edge; for a panel with a title, under it) and
    `rubraview_panel_scroll_to`. A column (or panel) with more rows than room narrows its rows by the bar's width
    (`bar_width`, 12 px at 100 %) and a half padding, so no row, slider or button is under the bar (T255).
  - `scrollbars.c` has one panel path: `scrollbar_press_panel` and `draw_panel_scrollbars` take any panel, so
    every panel gets the bar where it is pressed and drawn (`panel_handle_press`, `edit_side_press`,
    `classify_press`, `draw_panel_of`): Edit's (in its window or in the viewer), its selection box, the steps,
    Classify, and `app->panel` as Export, Print, Batch or Write the archive again. The bar's window follows Edit's.
  - Edit's list of edits is a list like the others (`list_bar`), its words clear of the bar. The text page's thin
    place bar is the full bar, on a dark strip that shows on any paper; its end is where scrolling stops, a step
    is a line, and moving it leaves auto-scroll running, as the wheel does. The text column keeps clear of it.
  - Moving a bar of Edit's window marks it to be drawn again (it is drawn only when told or when what it shows
    changes); one in the viewer notes activity, as the lists did.
- Consequences: D-203's "Edit's panels and a text file's page have no bar yet" is done. VM against 1.39.28 (T256);
  Edit's list of edits not on the VM (it needs more than eight edits).

## 2026-10-26: D-206 RFC-0004 §4 ruled; the RFCs' states brought up to date

- Status: Accepted (owner 2026-10-26: "다음 진행. 백로그 및 RFC 탐색, 안된 것들 처리 바람"; asked which of RFC-0004
  §4 to build: "기본 앱 목록 등록 (권장), FFmpeg 하드웨어 디코딩, FFmpeg를 별도 프로세스로"; RV-113 (5): "설명·형식 이름만
  한국어 (권장)").
- Decision:
  - Built next: Default apps (RV-174) and FFmpeg in a process of its own (RV-176, T3: a plan first). FFmpeg on the
    card was already built (1.26.0, D-178); §4's line had not been struck, and the question offered it again.
  - Linux and macOS back ends and `nob.c` stay unscheduled.
  - RV-113 (5): the Store package's description in Korean (`description-ko`); its display name stays "Rubraview",
    the name reserved in Partner Center. A package naming Korean is one more language in its manifest, so Partner
    Center may ask for a Korean Store listing with the next submission. The types' names wait for rubrapack.
  - RFC-0005, RFC-0006 and RFC-0009 are marked implemented; RFC-0007's "outside program" row points at RFC-0009 C.
- Consequences: BACKLOGS RV-173, RV-174, RV-176. RV-174 in 1.39.30: each registered type also under
  `Software\Rubraview\Capabilities\FileAssociations` and the program in `RegisteredApplications`, both gone with the
  last type (R222; VM T257 against 1.39.29). RV-176's plan: `docs/plans/archive/2026-10-26-RV-176-ffmpeg-process.md`.

## 2026-10-26: D-207 A product design document, pointing rather than copying (RV-173)

- Status: Accepted (owner 2026-10-26: "제품 설계서를 지금이라도 만드는 것이 좋을 듯 함. 널리 사용되는 형식이나 산업
  표준, 각종 문서등을 참조해서 제품 설계서 작성 바람.").
- Decision:
  - `docs/design/rubraview-product-design.md` (PDD-RUBRAVIEW-001): an ISO/IEC/IEEE 42010:2022 architecture
    description in arc42's twelve sections, C4-model views drawn as plain text, ISO/IEC 25010:2023 quality goals as
    scenarios, use cases traced to requirements (ISO/IEC/IEEE 29148:2018); Appendix A maps each standard (IEEE
    1016-2009's viewpoints too) to its sections.
  - It owns only what no other file holds: stakeholders and concerns, vision, personas, use cases, quality goals,
    the context, container, component, runtime and deployment views, cross-cutting concepts as a whole, the risk
    register. Behaviour stays in SPEC, requirements in REQUIREMENTS, rationale in DECISIONS; it cites them by ID.
  - Kept current in the commit that changes a fact it states (a container, a thread, a layer rule, a state file,
    an outside tool, a quality goal); AGENTS routes to it on those triggers. It lives with SPEC and the RFCs
    among the working documents (not published); publishing it is the owner's call.
- Consequences: written against the code, it records what SPEC does not say: the application includes
  `windows.h` and calls Windows directly in places (RK-8), the read-ahead decodes on the UI thread a page a pass,
  and the speed goals have no automated measurement (RK-9).

## 2026-10-26: D-208 FFmpeg in a process of its own: every use, on as it comes (RV-176)

- Status: Accepted (owner 2026-10-26, the plan's four questions: "모든 용도 한 번에", "기본으로 켬 (권장)",
  "Windows 디코더로 다시 열기 (권장)", "SDR 다음 릴리스로 (권장)"). Plan
  `docs/plans/archive/2026-10-26-RV-176-ffmpeg-process.md`.
- Decision:
  - FFmpeg's DLLs are loaded only by `rubraview.exe --media-host`, children in a job object: one per film or
    station, and one long-lived service child for the one-shot uses, so a bad picture cannot end a film. Each shares
    one file mapping with the viewer, as the plug-in host does: a control block the viewer writes (wanted: pause,
    seek, gain, track, quit) and the child writes (observed: position, end, rates, titles), the decoder's frame ring
    and slot pictures inside it, and a mailbox with two events for the few real requests (open, close, a
    subtitle stream, a one-shot job). Pictures on the card cross as the slot textures' shared handles. The child
    plays the sound itself. The viewer reads all the child wrote as hostile: every count, offset, index and length
    checked by a core module that is unit-tested and fuzzed.
  - Every use goes through it in the first release: playback, stations, JPEG XL read, AVIF / JPEG XL written,
    filter graphs, lists fetched, encoder lists.
  - `video.ffmpeg_isolated`, on as it comes; off loads FFmpeg into the viewer as before.
  - A child that dies or does not answer in time ends; the film is reopened with Media Foundation at its place
    when it can play it, else the page says FFmpeg stopped on it.
  - HDR output (FP16 to an HDR screen) through the child follows in its own release; until then such a film is
    decoded in the viewer as before.
- Consequences: built in 1.39.31 as decided (`media_host.c`, `pal_media_host.c`, the FFmpeg module's `_host_` and
  `_local_` functions, the filter module's likewise). On the VM against 1.39.30 (T259): the viewer holds no FFmpeg,
  the children do; pictures, subtitles, HDR and the batch's files as before; a crash and a hang go on with Windows'
  decoder. A stop is judged before the film's end (a crashed child had first read as "finished", which left the
  reopened film paused at its end). Not seen on the VM: the card's own decoders and a station.
- After review, before release: the viewer's process-wide sound settings (speed, volume and mute, the device's
  latency, the equaliser, night mode, the gain) are written into each film child's block and applied there, and
  the analyser reads the newest film child's own sound (`rubraview_mhost_audio_take`, `_tap_take`, checked like the
  rest); a service failure's words outlive the calling thread; the probe's answer is read without waiting on a job
  the service runs; a slot texture with no shared handle is never shown as one. Known costs, kept: a child per film
  (about 0.2 s at its start, none reused), the service's jobs one at a time (JPEG XL thumbnails in turn, a moving
  JPEG XL read whole before the viewer takes its pictures), a child whose loop stands 5 s ended. `--batch` runs
  FFmpeg apart always; `--diag` and `--probe-media` read `video.ffmpeg_isolated`. The Store's copy starting
  `--media-host` from its package is not checked yet (RV-113).

## 2026-10-26: D-209 The product design is part of SPEC; SPEC follows every requirement (supersedes D-207's file)

- Status: Accepted (owner 2026-10-26: "spec 문서가 이미 있었나요? 그렇다면 설계서는 기존 spec에 통합하고, 앞으로도 계속
  요구사항이 생기면 spec를 갱신하고 추가하게 해 주세요."; also "store는 그대로 유지. rubrapack에 요청할 것은 없습니다.").
- Decision:
  - D-207's document is SPEC's last part, Product and Architecture: its sections numbered §D1–§D18 (D7 points to
    SPEC's Constraints, which took its table), its references to the Functional Specification by §1–§29. The
    separate file is gone; AGENTS routes those triggers to SPEC.
  - AGENTS' hard rules: a requirement added or changed updates SPEC in the same commit — the behaviour, and Product
    and Architecture where it touches it.
  - The Store package keeps its Korean description (RV-113 (5)); nothing is asked of rubrapack.
- Consequences: one place for behaviour and design; the standards' structure (42010, arc42, C4, 25010, 29148) kept
  inside SPEC.

## 2026-10-26: D-210 HDR output in FFmpeg's child, and a film's child kept for the next (RV-177)

- Status: Accepted (owner 2026-10-26: "rv177 진행 바람"; RV-177 from D-208's known costs).
- Decision:
  - A film for an HDR screen in HDR output goes to a child as every other: the handshake carries the screen's peak
    and SDR white, the child tone maps into FP16 slot textures, the viewer takes an FP16 texture for such a film.
  - A film's child whose film closed cleanly is kept (one), its film's state reset at the next open; it is taken for
    the next film or song when the card, the hardware decoding, the tone mapping and the screen's numbers are the
    same; the viewer ends it past 25 s, the child itself past 30 s with nothing open. Its card device is kept with it.
- Consequences: a playlist pays the child's start once; the in-process path is now only isolation off. On the VM,
  HDR output on a screen that is not HDR (`always`) passed this film by in 1.39.30 and 1.39.31 and plays in the
  child (T260); why the in-process path refused it there was not looked into.

## 2026-10-26: D-211 The wheel over R sizes the Floating Widget itself (RV-178; changes D-204)

- Status: Accepted (owner 2026-10-26: "플로팅 박스의 R버튼 위에서 휠을 돌리면, 플로팅 박스 버튼 자체가 크기가 변하게 해 주세요.
  이것도 설정으로 조절 가능하고 또 설정파일에 저장해서 관리할 수 있게 해 주세요.").
- Decision: `ui.widget_size` (Settings › Display › Floating Widget size, 50–250 %, 10 % steps, 100 as it comes)
  scales F, T, P and R; the wheel over R steps it and it is written to settings.ini at once. The buttons a row,
  D-204's wheel over R, stay R's drag and the setting; the Toolbar's button size stays the wheel over T.
- Consequences: R's hint, the settings note, the manual and the five language packs say so; T261 (host), T262 (VM).

## 2026-10-26: D-212 The folder or archive beside: right icons, a fourth edge button, Ctrl+PageUp/PageDown (RV-179)

- Status: Accepted (owner 2026-10-26: "만화보기 화면에서 툴바의 다음 압축파일/이전 압축파일 아이콘이 이상합니다 ... 다음/이전
  압축파일 또는 폴더 버튼을 페이지 양 옆 호버링되는 이동 버튼에 추가하여 4개의 버튼으로 ... 컨트롤 버튼 더하기 PgUp PgDn
  단축키를 다음/이전 폴더 또는 압축파일 단축키로").
- Decision:
  - `prev_archive` / `next_archive` take Segoe MDL2's EB9E / EB9D (◁◁ ▷▷); E8AC is Rename's and E8AD an arrow up
    and right. Chosen from the font drawn on the VM beside the page buttons (E892 / E893).
  - The two actions step the folder beside when no archive is read and the files are a folder's, the rule T's
    drag and `files.at_ends` = next already follow; they are enabled for either.
  - The edge buttons are four a side; the fourth is these two for pictures, books and films alike.
  - `Ctrl+PageDown` / `Ctrl+PageUp` move from `skip_forward` / `skip_backward` (which keep `Shift+Right` / `Left`)
    to `next_archive` / `prev_archive`; the actions' words are "Next / Previous folder or archive".
- Consequences: a keymap.ini that bound Ctrl+PageDown to skipping by hand keeps it. T263 (host), T264 (VM).

## 2026-10-27: D-213 Pages ◁◁ ▷▷, the folder or archive |◁ ▷| beside them; Ctrl+PageUp/PageDown skip again (RV-180; changes D-212)

- Status: Accepted (owner 2026-10-27: "페이지 이동 아이콘과 압축파일/폴더 이동 아이콘을 모양을 서로 바꿔야 말이 될 듯합니다.
  그리고 압축파일/폴더 아이콘도 툴바에서 이동 관련 아이콘 쪽으로 같이 묶여야"; then "Ctrl+PgUp PgDn은 10장 건너뛰기가
  맞는 것 같아요. Ctrl+[ 또는 ] 가 폴더 또는 압축파일 이동이 맞는 듯").
- Decision:
  - `prev_page` / `next_page` take EB9E / EB9D (◁◁ ▷▷), `prev_archive` / `next_archive` E892 / E893 (|◁ ▷|); the edge
    buttons likewise (the third, first / last or the file before / after, ◁◁ ▷▷; the fourth |◁ ▷|). The 5 s seeks,
    which had ◁◁ ▷▷, are shown by their words ("-5 s" / "+5 s") so a film's Toolbar has no two alike.
  - `prev_archive` / `next_archive` follow the page tiles in the first group of every toolbox profile (image,
    multipage, animation, video, music, text, as the archive's had them), since they step the folder too (D-212).
  - `Ctrl+PageDown` / `Ctrl+PageUp` are skipping's again; the folder or archive is `Ctrl+]` / `Ctrl+[`.
- Consequences: T263, T265 (host), T266 (VM).

## 2026-10-27: D-214 The Floating Widget and the title bar draw icons, not letters (RV-181)

- Status: Accepted (owner 2026-10-27: "특히 현재 F, T 등으로 알파벳으로 표기된 아이콘들이 좀 개선이 되면 좋겠네요.
  플로팅 바나 타이틀 바의 아이콘들이요"; "타이틀바의 설정 아이콘도 톱니바퀴로 변경하면 좋겠어요").
- Decision:
  - The title bar draws Segoe MDL2 icons: settings E713 (a gear), keep shown E840, hide ED1A, always on top E81E,
    full screen E740, minimise E921, maximise / restore E922 / E923, resize E744, close E8BB. The Floating Widget's
    anchors: the Toolbar E80A (the menu's E700), move E7C2, pin E840, resize E744; the subtitle box, the panels and
    the lists' close, move and resize buttons the same (`RUBRAVIEW_ICON_*`, `draw_sign`).
  - The letter stays as the fallback where the font is missing; the tooltips and hints name the button instead of
    the letter, in every language pack.
- Consequences: T267 (host, the hints), T268 (VM).

## 2026-10-27: D-215 The plain brackets step the folder or archive; Ctrl takes the rest (RV-183; changes D-213)

- Status: Accepted (owner 2026-10-27: "단축키 중 [, ]와 Ctrl+[ Ctrl+] 을 서로 기능을 바꿔줘요. [와 ]를 더 자주 쓰는
  네비게이션 쪽으로 옮기는게 좋겠어요").
- Decision: `[` / `]` are `prev_archive` / `next_archive`; `Ctrl+[` / `Ctrl+]` take what the plain ones did — the
  slideshow's interval, a film's repeat A / B, a text's line spacing — and a film's or an animation's speed moves to
  the plain brackets, as the media context wins there. The Shift variants are unchanged. The A-B edit box takes the
  brackets with or without Ctrl.
- Consequences: T267 (host, `test_default_keymap`), T268 (VM).

## 2026-10-27: D-216 A box's buttons fit and centre their words (RV-182)

- Status: Accepted (owner 2026-10-27: "확인, 취소, 찾아보기 버튼들이 글자가 버튼 중앙에 오지 않고 오른쪽으로 밀려
  있어요. 다른 비슷한 디렉토리 또는 문자열 입력하는 창에서도 버튼들 모양 다듬어 주세요").
- Decision: settings' path boxes measure each word (`rubraview_pal_render_measure_text`), make the button the word
  plus four characters (ten at least) and draw it centred; the rename box's buttons are the longest word plus a margin.
- Consequences: T268 (VM).

## 2026-10-29: D-217 The External page: Rubraview's folder, a button to open each folder, the G'MIC download named (RV-185)

- Status: Accepted (owner 2026-10-29: "g'mic 설정 화면에서, 어떤 종류의 파일을 받아야 하는지 명확히 알려줘요";
  "현재 설정된 위치의 폴더를 여는 버튼도 각 폴더 위치 설정 항목 근처에"; "맨 위에 현재 rubraview 위치를 보여주고,
  그 위치 폴더를 여는 버튼과 그 경로를 텍스트 복사하는 버튼도").
- Decision:
  - The page opens with "Rubraview is in" (the program's folder), "Open its folder" and "Copy the path".
  - Each folder setting has an action row under it: FFmpeg's opens the folder in use (`rubraview_pal_ffmpeg_place`:
    beside the program, the old import, the chosen one; none yet: the chosen, else the program's); G'MIC's shows
    gmic.exe picked out, or the folder named; the plug-ins' is made when missing, since files are to be put there.
  - `rubraview_pal_shell_open_folder` opens a folder (a file is shown, never run).
  - The note names gmic.eu's row (Other interfaces › Command-line interface (CLI) › .zip, `gmic_<version>_cli_win64.zip`)
    and the downloads that hold no gmic.exe; a folder with gmic_qt.exe is said to be G'MIC-Qt's.
- Consequences: T271 (VM).

## 2026-10-29: D-218 G'MIC's list followed while made and seen when made (RV-186)

- Status: Accepted (owner 2026-10-29: "g'mic가 필터 목록 만들 때, 그 만든 목록 확인할 수 있는 기능도 설정 페이지에";
  "퍼센트로나 몇 단계가 남았는지 등을 gmic 필터 목록 만들 때 사용자가 알 수 있게").
- Decision:
  - G'MIC says nothing while it works, so the line gives the step (1 of 2 fetching, 2 of 2 listing) and the time,
    the viewer woken once a second; the percentage is reckoned from the last run's two times, kept as
    `gmic.took_fetch` / `gmic.took_list` (hidden), never 100 while it runs and not shown before a first run
    (`rubraview_gmic_list_percent`).
  - The list is shown on the page a row a category (`table gmic_filters`), and whole as `gmic-filters.txt` beside the
    settings, opened in a viewer of its own (`new_window_open`), where it can be searched.
- Consequences: T270 (host), T271 (VM).

## 2026-10-29: D-219 Key contexts by kind of file; one key, one family (RV-184; changes D-215)

- Status: Accepted (owner 2026-10-29: "하나의 단축키는 서로 다른 모드에서 같거나 혹은 비슷하기라도 한 기능을
  지원했으면"; "context를 더 잘 세분화해서 나눠주세요. common 이라거나 text, video, file, audio"; "키->기능 화면도";
  then the plan's four questions answered as recommended: the ten contexts; tempo on `Ctrl+[` / `Ctrl+]`, A-B on
  `Shift+[` / `Shift+]`, `[` `]` the folder in a film too; find next `Ctrl+G`; by key in the Keys page and F1).
- Decision:
  - Contexts: common ([common], once [ui], kept as ""), file, navigation, image, multipage, slideshow, playback,
    video, audio, text. `rubraview_keymap_mode_chain` is the one table: picture image; multipage multipage, image;
    animation playback, image; film video, playback, image; music audio, playback; text text; then navigation,
    file, common; the slide show first while one runs, else last. Dispatch, the clash rule (common, file,
    navigation and image are the layer under every kind), the Keys page and the tests read it.
  - Families: `]` / `[` the folder or archive everywhere; `Ctrl+]` faster / `Ctrl+[` slower (a film's speed, the
    slide show's delay — `interval_down` on `Ctrl+]` —, a text's auto-scroll), `Ctrl+Shift` the slide show's fine
    step; `Shift+[` / `Shift+]` a repeat's A / B; `+` / `-` bigger and smaller (a text's letters too), spacing with
    Alt; `Shift+N` the next code page (a text's encoding too); `Ctrl+G` / `Ctrl+Shift+G` find next and before
    (the find box takes F3 as well); `E` Edit and `F3` the file list on a text page too. Frame copy and save are
    the file context's (Ctrl+C on a picture copies it; a text's Ctrl+C is its selection).
  - A key bound in two contexts of one mode must hide only a like action: T269 names every such pair.
  - An older keymap.ini is read by action into the new contexts (`rubraview_keymap_place_by_action`); an action
    this build does not bind keeps its section, renamed (view → image, media and animation → playback, subpage →
    multipage). Action names are unchanged.
  - The Keys page groups the keys under each context's heading with when it is asked, and "Show by key / by
    function" lists each key once with what it does where (to read; changes are made by function). F1 ends with
    the same list.
  - Home / End in a film were not changed (not asked; they stay the first and last file).
- Consequences: T269 (host), T272 (VM).

## 2026-10-29: D-220 Batch runs Edit's steps; a size is pixels or a ratio (RV-187; changes D-160)

- Status: Accepted (owner 2026-10-29: "일괄처리(배치처리)에 편집(각종 필터 적용 등)을 넣어야 좋을 듯 합니다 ...
  일괄처리가 편집을 잘 활용할 수 있게"; "편집에서 픽셀단위 크기나 범위 지정 뿐만 아니라 비율로도 ... 고정소수점이나
  부동소수점으로 더 작은 범위 비율로도"; the plan's questions answered as recommended: both the steps in Edit and a
  file; Batch's own crop, effect, plug-in, G'MIC and FFmpeg rows leave the panel; a px / ratio switch beside each
  size; a pixel step stays pixels).
- Decision:
  - A step carries which of its sizes are ratios (`ratio`, `frac[6]`: x, y, w, h of the area or crop; the resize's
    width and height). `rubraview_edit_step_fit` works a step out for a picture: a ratio the same part of it, a pixel
    size those pixels held inside it; `rubraview_edit_steps_rebase` and the list's reordering fit each step on the
    size the steps before it leave. A soft edge and an effect's pixel amounts stay pixels.
  - The plan said a pixel area is rebased as before and the owner's answer that pixels stay pixels: tightened to one
    rule — pixels stay pixels; an area drawn or moved on the picture, and a resize by percent, are ratios (the gesture
    means "this part"), so D-160's "the same parts of the next picture" holds for them; a number typed takes its
    field's unit (the size box opens in pixels, the crop box in the selection's units).
  - `.rvsteps`: the INI and TOML subset (D-13), `[steps]` (version 1, the picture's size, the count) and a
    `[step-N]` a step with every value it has, numbers written to read back the same. The reader is bounded (64
    steps, 1 KiB a command, 95 bytes a plug-in's name), passes over unknown keys, holds values to their ranges, and
    is fuzzed (`rvsteps`). A file's G'MIC, plug-in and FFmpeg steps are named when it is loaded and when a run reads
    it: they run with the user's rights, as typed ones do.
  - Batch: `--steps=FILE` runs the steps on each picture after it is turned and before Batch's resize, frame, canvas,
    watermark, text and format; a run with steps never takes the lossless JPEG path; its memory is reckoned from the
    largest size a step reaches. The panel's first row is Edit's steps (none, the steps in Edit now — written to
    `batch-steps.rvsteps` beside the settings —, a file) and passes `--gmic-exe=` and `--plugin-folder=` as the viewer
    has them. The crop and effect rows leave the panel; saved choices that hold them keep them, shown by a row that
    drops them.
- Consequences: T273 (host), T274 (VM).

## 2026-10-29: D-221 The Edit window in tabs, its parts named (RV-188; changes D-163's three-column order)

- Status: Accepted (owner 2026-10-29: "편집 화면 좀 예쁘게 다듬어 주는걸 ... 각 항목들의 구분이 화면 공간을 효과적으로
  쓰면서도 가독성이 좋고 단순하면서도 기능적으로 편리해야"; of three layouts offered — three columns by the order of
  work, tabs, the layout kept and tidied — the owner chose tabs).
- Decision:
  - Four tabs: Adjust (Where, Light, Colour, Levels and curve, Blur and sharpness), Effects (Where, Effects,
    Plug-ins, G'MIC, FFmpeg filters), Size (Area with the selection's box, Crop, Resize), Edits (the list, Many
    pictures: copies, originals, the steps saved and loaded). The tab kept while the program runs.
  - The bar: the tabs at the left (the one in hand underlined in the accent colour, Edits with its count), Undo,
    Redo, Save a copy and Save at the right — Segoe MDL2 icons when the words do not fit beside the tabs.
  - A section is a heading row (`RUBRAVIEW_ROW_HEADING`, in the headings' colour with a rule, never pressed) over its
    rows; a section with nothing in it is left out, and a column is not begun after an empty one.
  - The label column is measured: the longest name and the number box beside it ("Sharpen after", "DPI (cm, in)"
    no longer under their boxes); the "Done" button's words shortened.
  - The viewer's docked panel (no window) keeps its one column as before.
- Consequences: T275 (host), T276 (VM).

## 2026-10-30: D-222 An icon for each kind of file, music added, the eye kept where it fits (RV-189)

- Status: Accepted (owner 2026-10-29: "각 미디어 파일 종류에 따라 4종의 아이콘을 ... 적색 배경에 흰색으로 ... 눈알도
  살리면 좋겠지만 크기상 그건 어렵겠지요?"; 2026-10-30: "모두 추천대로 진행해 주세요" — the designs as shown, a request
  to rubrapack for the Store's copy, the blank `.jxl` and `.nfo` icons to the backlog).
- Decision:
  - Five type icons drawn by `scripts/make-icon.py --types`, white on the program's red: picture (a landscape; at 48 px
    and larger its sun is the eye), video (a strip of film, as before), music (two beamed eighth notes, new, resource 6),
    text (a written page), comics (an open book, as before). At 48 px and larger music and text carry a small eye at
    the bottom right on a red patch; at 16 and 32 px the eye would be a dot, so it is left out there.
  - `icon_for_ext` gives the music extensions resource 6 and `.apng` the picture's; `DefaultIcon` is `rubraview.exe,-N`.
  - Windows shows a type's icon from the program it opens with: a type whose default is another app (Media Player for
    MP4, MP3 and WAV on a fresh Windows 11) keeps that app's icon until the user makes Rubraview its default in Default
    apps. The program does not set that choice (Windows protects it).
  - The Store's copy: rubrapack's MSIX writes no logo per type (`icon` is unused there), so its types show the
    program's logo; a request to rubrapack for a `uap:Logo` per `[assoc]` (RV-190).
- Consequences: T277 (VM). RV-191: `.jxl` and `.nfo`, registered, show a blank icon (1.39.40 too).

## 2026-10-30: D-223 Picking by shape (RV-192)

- Status: Accepted (owner 2026-10-30: "파일 브라우저, 재생목록 등에서 가로로 긴 파일, 세로로 긴 파일, 정사각형 비율
  파일 등만 선택하거나 해제할 수 있게 해줘요"; of three questions, the owner chose a Shape button with its list, square
  only when exactly equal (over 2 % or 5 % tolerances), and pictures and films (over pictures only)).
- Decision:
  - `PICKER_TOOL_SHAPE` after Media in the open-file screen's tool row and `RUBRAVIEW_LISTWIN_SHAPE` after .ext in the
    lists' tools row (the floating list and the files window); each opens a list (`CHOOSE_SHAPE`): Wide, Tall,
    Square with `picked / total`, and "Size not known (n)" when some could not be read. A choice is
    `rubraview_shape_toggle`: all of that shape picked, or let go when all were, the others untouched; the list stays
    open with its counts new. In the open-file screen a pick from Single turns Individual on, as Same type does.
  - `rubraview_shape_of`: wider than tall, taller than wide, else square — to the pixel.
  - The rows: the open-file screen's pictures and films (by `IMAGE_FILTER` and `VIDEO_FILTER`); a list's rows shown
    (after its filter and hidden extensions), as its box for all. Folders, music, text and stations are no row.
  - The sizes: `rubraview_pal_sizes_*`, a thread of its own reading each file's size as shown — WIC's frame size turned
    by its EXIF orientation (`rubraview_pal_image_shown_size`), else the shell's property store (films; pictures WIC
    has no codec for). The shell's own orientation property was not given on the VM for a JPEG turned by EXIF, so WIC
    reads it. Each pass says "reading the sizes: n of m" every quarter second; the choice opens when all are read; a
    folder or list changed meanwhile drops the reading.
  - Kept (`rubraview_shape_cache_t`, 65 536 at most, then started over) — the open-file screen's by path and modified
    time, a list's by path (its pages carry no time) — so another press, another order or the other list reads nothing
    again. The thread ends its own WIC factory (`rubraview_pal_image_thread_end`).
- Consequences: T278 (host), T279 (VM).

## 2026-10-30: D-224 The Store's copy shows each kind's icon (RV-190)

- Status: Accepted (owner 2026-10-30: "모두 추천대로 진행해 주세요" — the request to rubrapack and, once it had it,
  one logo per group in `rubraview-store.toml`; rubrapack 0.51.0 released it 2026-10-30).
- Decision:
  - `scripts/make-icon.py --store` draws the five kinds of D-222 as PNG files in `resources/distribution/menu/types/`:
    `<kind>.png` (256 px, the logo the source names) and `<kind>.targetsize-16/24/32/48/256.png` with their
    `_altform-unplated` twins (the same pixels: the red square is its own plate; without them Explorer drew a grey
    plate around the program's logo). Kinds: picture, video, music, text, comic.
  - Every `[assoc.*]` names its group's logo (`logo = "menu/types/<kind>.png"`); rubrapack packs it once per prog-id
    as `Assets\Types\<prog-id>.png` with the sizes through resources.pri.
  - `scripts/check-store.py` (run by `scripts/project-check.sh`) refuses a type without a logo, two logos in one
    prog-id, a missing size, a picture not square or not N x N.
  - The Store build needs rubrapack 0.51.0; 0.48.0 refuses `logo`.
- Consequences: T280 (VM). Music and video were not seen on the VM (Media Player is their chosen app there); their
  types name their own logos. RK-10 closed.

## 2026-10-30: D-225 The Keys page by key, in order (RV-193)

- Status: Accepted (owner 2026-10-30: "키별 보기로 할 때는 키를 오름차순으로 ... A 계열 단축키 다 보여주고 ... qwert 순서대로
  보여주거나 혹은 abcde 순서대로 ... 선택할 수 있으면"; "모드에 따라 서로 다른 기능이 주어질 수 있으니 그런 것들을 다 같이
  볼 수 있게").
- Decision:
  - `rubraview_key_combo_order(a, b, order)` in the keymap: the key's place, then the modifiers in the order of their
    mask (none, Shift, Ctrl, Ctrl+Shift, Alt, Shift+Alt, Ctrl+Alt, all three). Keyboard order: Esc, F1–F24, the
    number row (Backquote, 1–9, 0, Minus, Plus, Backspace), Tab and Q–P with the brackets and Backslash, A–L with
    Semicolon, Quote and Enter, Z–M with Comma, Period and Slash, Space, the editing keys, the arrows, the number
    pad. Abc order: A–Z, 0–9, F1–F24, then Escape and the rest in the keyboard's order. A name neither knows comes
    last, by name.
  - Keys › "By key, in the order of" (`keys.key_order`: keyboard, the default, as the owner named it first; abc).
  - By key, every binding's every key is a row, sorted by that order, then by the context's place among the
    headings: a key doing something in several contexts has a row each, the key written on the first only. The
    rows say the key, the context and what it does, the context's column measured in the grid's cells
    (`rubraview_settings_text_cells`), so Korean headings keep the column.
- Consequences: T281 (host), T282 (VM). F1's own list by key is unchanged.

## 2026-10-30: D-226 Nothing under a pinned title bar (RV-195)

- Status: Accepted (owner 2026-10-30: "제목 표시줄이 고정일 때는 영상이나 기타 보여지는 내용들이 제목 표시줄 밑에 투명으로
  보이는 것이 아니라 그 아래 영역에만 보이게 하도록 합시다").
- Decision:
  - `content_top(app)`: the bar's height while our own title bar is pinned (frameless, not hidden), else 0.
  - `compose_view` fits the spread in the window less that band and moves it down by it, so the picture, the film,
    Edit's preview and the crop's overlay (all through `spread_composition`) sit below the bar; a strip starts there.
  - After the page is drawn the band is filled with the canvas colour, so nothing scrolled or sliding (a strip, a
    transition) shows under the bar's translucent background. A text page keeps its own top margin and paper there.
  - Unpinned, the bar comes and goes over the picture as before.
- Consequences: T284 (VM).

## 2026-10-30: D-227 Actions made after a saved keymap.ini get their keys (RV-196)

- Status: Accepted (owner 2026-10-30: "툴바 아이콘의 목록 과 파일 은 왜 툴팁에 단축키 설정이 나오지 않나요? ... 현재의
  설정에 따라 무슨 단축키인지 안내하게"; on the VM the tooltips said "(P)" and "(F3)" with the built-in keys, so the
  missing keys were the file's).
- Decision:
  - The tooltips already name the keys of the keymap in use. A keymap.ini is the whole keymap: one saved before an
    action existed gives it no key, and its key does nothing either.
  - `rubraview_keymap_add_missing` at start, after `place_by_action`: each action the built-in keymap has and the
    file names nowhere is added in its built-in context with its built-in keys, a key left out where a binding of a
    meeting context already holds it. The file writes every action it knows (a cleared one as ""), so a cleared
    action is never given its key back. Saved again, the file holds the new actions.
- Consequences: T283 (host), T284 (VM).

## 2026-10-30: D-228 Batch in its own window, on the list's pictures, its names in another (RV-194)

- Status: Accepted (owner 2026-10-30: "일괄 처리에서 편집 단계 라는 항목이 사용자가 사용법을 알아차리기가 힘들어요. 그리고
  어떤 파일들에 적용되는지도 알기 어려워요" — a modeless window; the playlist's pictures said at the top with a button to
  the list; Edit's effects applied in order said next with a button to Edit; names in a window of their own; plan
  `2026-10-30-rv194-batch-window.md`, its questions answered "지금 목록의 그림 (추천)" and "계획대로 (추천)").
- Decision:
  - The window (`batch_window`) keeps its own panel; while it is handled or drawn the panel stands in `app->panel`
    (`owned_panel_in` / `_out`), so the panel's code serves it unchanged and Edit's or Export's panel is put back.
    What a button opens elsewhere (the files window, Edit, the names window, closing) waits until then
    (`batch_after`). Without a window (none could be made) the panel opens in the viewer as before.
  - The input is the list now open as it shows (`list_page`: its filter and order), its pictures only; an archive's
    pages are none. "Folders inside too" leaves the window (the command line keeps `--recursive`). The list button
    opens the files window (F3), the same list in a window of its own: the floating list (P) is drawn in the viewer,
    under Batch's window on a small screen.
  - Names: the names window's parts make the pattern (`rubraview_batch_compose_pattern`); a pattern typed whole is
    kept until a part changes. New in the run: `{taken}` / `{taken:FORMAT}` (EXIF's DateTimeOriginal, else the
    file's local time, read only when asked), `--n-step=`, `--case=` (the extension kept), `--no-spaces`, up to
    eight `--replace=`. `{w}` and `{h}` (written 0 before) are filled once the file is made: written under a name of
    its own, then renamed under the exists rule.
  - The preview and the run share `rubraview_batch_output_name`; "Try the names" is gone.
  - Parts are not saved with the choices (the pattern is): loaded, the pattern shows as typed.
- Consequences: T285 (host), T286 (VM). Known: with `{w}`/`{h}` in the name, a details `.txt` written beside the file
  (`keep_details` = or_txt) keeps the temporary name, and a rename that fails (other than "leave it") leaves the
  file under its temporary name `rubraview-sizing-N` in the output folder.

## 2026-10-30: D-229 The floating windows maximize (RV-197)

- Status: Accepted (owner 2026-10-30: "창 내의 창에 대해 최대화/해제 버튼도 타이틀바에 달아주세요. 지금은 X와 R만
  있을거에요. 창 내의 파일목록 같은 곳에요").
- Decision:
  - `rubraview_listwin_t` gains `maximized`, the place to go back to, and `view_top`; the button
    (`RUBRAVIEW_LISTWIN_MAXIMIZE`, `rubraview_listwin_maximize_rect`) is left of R, of Close without R, none in a
    window of its own (the files window, Edit's changes). It is the floating list's, the recent files' and the
    favourites'. The panels (Edit, Export, ...) and the subtitle box are not list windows and are left as they are.
  - Maximized fills the view below `view_top`; the viewer sets it to its own title bar's height whenever it has one,
    pinned or not: that bar is drawn over the floating windows while the lists take the press first, so a list's
    title under it would be hidden yet answer. The same floor holds for a window placed, dragged or sized.
  - A drag by the title of a maximized window restores its size, the title held at the same fraction under the
    pointer (as Windows does); R starts from the whole view. Not saved: a new session opens it as before.
- Consequences: T287 (host), T288 (VM).

## 2026-10-30: D-230 Rubrapack 0.51.0 vendored, and packaging with it

- Status: Accepted (owner 2026-10-30: "rubrapack이 업그레이드 되었습니다. 앞으로의 패키징은 새 벤더링으로 해 주세요").
- Decision: `vendor/rubrapack/rp_appx.h` is taken again from `d85da48` (v0.51.0), unmodified; its only change lets
  `external` be NULL, which Rubraview does not pass. The installer and the Store package are made with rubrapack
  0.51.0 (`RUBRAPACK`), the version `make store` already needs for the file types' logos (D-224). Upstream's menu
  DLL gained `List` and `HideWhen`; Rubraview's adapted menu keeps its own list file and takes neither.
- Consequences: the Windows build compiles with it (the release's); nothing in the program's behaviour changes.

## 2026-10-30: D-231 R in every floating list (RV-198)

- Status: Accepted (owner 2026-10-30: "R이 없는 창(책의 쪽 목록) ... 여기에도 R로 크기조절 버튼이 있어야 하지 않나요").
- Decision: `rubraview_listwin_resize_rect` no longer asks `editable` (D-111 gave R only to a list that could be
  changed): sizing is not changing the list. Every list window not in a window of its own has R, maximize left of it
  (D-229 put maximize left of Close without R; that case is gone).
- Consequences: T289 (host), T290 (VM).

## 2026-10-31: D-232 Batch's sized names: details after the name, nothing left behind (RV-199)

- Status: Accepted (owner 2026-10-31: "나머지도 처리 바람"; D-228's known gaps).
- Decision: with `{w}`/`{h}` in the name, `batch_process` keeps the details for after `batch_name_sized` (`details_later`,
  `details_format`), so the `.txt` is found and named from the final name; `batch_sizing_fails` removes the file under
  its sizing name whenever it cannot be named (size unread, no name made, the move refused), and says so.
- Consequences: T291 (VM, A/B).

## 2026-10-31: D-233 An extension's own icon for a type no default holds (RV-191)

- Status: Accepted (owner 2026-10-31: "RV-191 처리 바람").
- Decision: the cause, seen on the VM: `.jxl` is also offered by Photos (`OpenWithProgids` under the extension) and
  `.nfo` by System Information (Explorer's `FileExts` list); with no UserChoice Explorer takes no program's icon and
  `AssocQueryString(DEFAULTICON)` gives shell32's blank page, and the type's name is our ProgID's. Registering writes
  the kind's icon on `Software\Classes\.ext\DefaultIcon` with a `Rubraview.Ours` value, unless another program's is
  there; Explorer falls back to it then. A UserChoice still wins (`.png` with Photos kept Photos' icon). Removal deletes
  it only when it carries `Rubraview.Ours`. The type's name stays the ProgID's in that case (a FriendlyTypeName did
  not change it).
- Consequences: T292 (VM).

## 2026-10-31: D-234 Values typed in Batch's windows (RV-200)

- Status: Accepted (owner 2026-10-31: "RV-200 확인 바람"; found while checking).
- Decision: `owned_press` asks `panel_type_value_at` (the viewer panels' `edit_type_value_at` on the panel standing in)
  before the press; `batch_typing` is `BATCH_TYPING_VALUE` or `NAMES_TYPING_VALUE` so the window's keys, text and
  box are the box's, and `rename_commit` sends a value typed for Batch to `batch_typed`, which puts that window's panel
  in place before `edit_value_typed`. Seen with it: Explorer's Convert... (its command once a file) gives one Batch
  window "The 2 files chosen in Explorer"; a filtered list's ten pictures; `{taken:...}` from EXIF; Recent files,
  Favourites and the list with Edit open maximized and back; the Store's copy (an unsigned test package of 1.39.42)
  starting its `--media-host` child from the package.
- Consequences: T293 (VM).

## 2026-10-31: D-235 Hide at the Toolbar's end (RV-203)

- Status: Accepted (owner 2026-10-31: "툴바 맨 마지막에 플로팅 박스 숨기는 아이콘 넣어주세요").
- Decision: read as the title bar's H (`hide_boxes`: the title bar and the boxes away until the picture is clicked);
  every profile but `slideshow` (put in front, not at the end) ends with `tile hide_boxes "Hide"`, icon E-D1A as H's.
- Consequences: T294, T299.

## 2026-10-31: D-236 The title bar's ☰ in two columns with the right click's items (RV-205)

- Status: Accepted (owner 2026-10-31: "화면 우클릭 컨텍스트 메뉴의 모든 항목들이 타이틀바 좌측의 메뉴에도 ... 2열로").
- Decision: "all" taken as the whole `context` list of the screen's profile, the items the right click leaves out for
  being on the Toolbar included; TMENU's own rows first, and an item whose action TMENU has is not repeated. Groups
  start lines of their own (`rubraview_gridmenu_*` in core, host-tested); the grid is made narrower and lower to stay in
  the window. The rows keep the right click's marks, grey and Delete-twice.
- Consequences: T295, T299.

## 2026-10-31: D-237 Films' sizes and lengths from their own heads; sort by length (RV-202)

- Status: Accepted (owner 2026-10-31: "목록에서 가로로 긴파일 세로로 긴 파일 정사각형 고르는게 안되어요. 동영상들에
  대해서도 똑같이 적용되게 해 주세요. 그리고 각종 파일 목록이나 브라우저에서 재생길이 순으로 정렬").
- Decision: seen on the VM with 1.39.49: Shape worked for pictures, but Windows' shell gives no size for MKV / WebM and
  the stored size for a phone's upright MP4 (its matrix turns it). The size reader and the thumbnails map the file and
  ask our MP4 and Matroska readers first (`rubraview_mp4_frame`, `rubraview_mkv_frame`), the shell after. The reader
  returns lengths too; the cache keeps them beside the shape; the lists' Sort gains Length, and Length in the lists
  and the open-file screen waits for the lengths to be read. The P list's maximize button the owner did not see is
  drawn by 1.39.47 and later (seen on the VM with 1.39.49: maximize, R, X); no change.
- Consequences: T296, T297, T299.

## 2026-10-31: D-238 Pick by extension in the open-file screen (RV-204)

- Status: Accepted (owner 2026-10-31: "파일 브라우저 창에서 확장자별로 선택하는 기능 ... 맨 왼쪽 열에").
- Decision: "as the list has it" taken as the list's `.ext ▾` look, picking rather than hiding (the open-file screen
  picks, it has Filter for hiding): `.ext ▾` first in the tool row, picked / total per extension, a choice taking or
  letting go them all, as Shape does.
- Consequences: T299.

## 2026-10-31: D-239 The edge buttons as a tall column after a stay (RV-206)

- Status: Accepted (owner 2026-10-31: "세로로 길게 호버링되어 나열 ... 호버링 뜨기 전에 클릭하면 그냥 이전/다음";
  the owner chose first / last for the third and 0.4 s).
- Decision: the column (seven tenths of the height, four buttons) shows 0.4 s after the pointer reaches a side; a press
  before is `prev_page` / `next_page`. A film's 30 s button becomes 5 % (`media_seek_*_percent`, 5 s when the length is
  not known); 30 s stays on `Shift+Left/Right`.
- Consequences: T298, T299.

## 2026-10-31: D-240 The Sources Of Truth map (W-20261031-0955)

- Status: Accepted (owner 2026-10-31: "SoT 지도 만들고 그에 기반해서 프로젝트 전체를 잘 다듬어주세요").
- Decision: `docs/agents/state.md` gets the map the rules already pointed to (Sources Of Truth: each kind of fact, its
  source, its copies, what keeps them), Registered Values for `sot-check.sh` (the vendored snapshots), and the request
  blocks' format. Aligned by it: `CONTEXT.md` no longer copies the release history (the release step replaces its
  line instead of growing it), its stale FultaArc snapshot, test count and next step; `check-actions.py`'s names of
  files that moved.
- Consequences: `sot-check.sh` reports 0; the context is about half its budget.

## 2026-10-31: D-241 Media facts by our own parsers, read ahead and kept on disk (W-20261031-1300)

- Status: Accepted (owner 2026-10-31: "외부 파서에 기대지 말고 내부 자체 파서로 빠르게 처리할 수 있도록 하고 계획서를
  써 주세요"; "이번에 디스크캐시 넣고 뒤에서 미리 읽어요"; plan `docs/plans/archive/2026-10-31-RV-210-media-heads.md`).
- Context: Shape and Sort by Length read each file through WIC first, which reads the whole file (up to 1 GB) before it
  finds no codec for a film or a song; then the shell's property store, tens of ms a file; on one thread; results kept
  only when all were read, and only in memory. 700 films were hundreds of GB of reading.
- Decision: `media_head` (core) parses every kind the viewer lists from a source that holds three windows of the file
  (the first 64 KB kept; 128 KB or what was asked after) and reads through the caller's function, four reads and 16 MB
  at most; parsers ask for bytes at an offset and keep nothing. Reading and parsing are apart in the code, not in time:
  a parse takes microseconds and decides the next read (an MP4's `moov` at its end, an MP3 past its ID3 tag). One first
  read for every kind, not a size per extension: a read of 64 KB costs what one of 4 KB does. The kind by its bytes.
  The PAL's readers: four threads on a fixed drive that says it has no seek penalty, else one; a ready flag a file.
  Read ahead at the lowest CPU priority, not Windows' background mode: on the VM its disk priority held 388 heads back
  past 4 s behind a playing film, where they take 0.45 s. The facts kept in `media-facts.txt` (text, newest 20 000)
  under the state files' lock, merged, not written when Recent keeps nothing, kept-out folders left out. The cache is
  one slot a path (case and either slash alike: the open-file screen and a list name one file both ways); a list's
  page has no time of its own, so one taken from disk is checked against the file's time
  (one stat) before it stands. `rubraview_pal_image_shown_size` and the shell's property store are no longer used for
  facts.
- Consequences: on the VM the facts of 388 films take 0.45 s to read and 0.02 s from the file; the release before took
  10.8 s and read 4 GB for the same sort. A kind not parsed is not known (RK-11). Pictures' resolution in the
  open-file screen is now as shown (EXIF turned), where the shell's was as stored.

## 2026-10-31: D-242 No function keys by default (W-20261031-1600)

- Status: Accepted (owner 2026-10-31: "그리고 펑션키 F1~F12 쓰는 단축키는 다른 키로 옮겨주세요").
- Decision: every default on a function key moves: those with another key already lose the function key (settings
  `Ctrl+,`, the whole screen `F` / `Alt+Enter`, the slide show `S`); the rest go where the like programs and this
  one's families put them — help `?` (Shift+/), rename `Ctrl+M` (a modifier: it changes a file), the file list `Ctrl+L`,
  the filmstrip `Shift+F` (beside `F`), copy / move to the set folder `Ctrl+Shift+C` / `Ctrl+Shift+M`, to another
  `Alt+C` / `Alt+M`; the find box's next `Ctrl+G` as in a text. Keys typed in code follow (the help window, the
  subtitle window, the find box) and the nine texts naming a key, in every language. A keymap.ini (on by default,
  written whole by the Keys page) would keep the old keys, so a binding equal to an old default
  (`rubraview_default_keymap_retired`) takes the new one at load (`rubraview_keymap_retire`); any other is the reader's.
- Consequences: nothing needs Fn on a laptop; the function keys are free for the reader's own bindings.

## 2026-10-31: D-243 Delete inside an archive: the page, the whole archive, or neither (W-20261031-1700)

- Status: Accepted (owner 2026-10-31: "압축파일 내에서 del 키를 누르면 해당 파일만 지울지 압축파일 전체를 지울지 묻게 해 주세요.
  물론 여기엔 취소도 있고요").
- Decision: one question with three buttons (`arc_delete_ask`, `arc_ask_press`); the page goes as D-88 took it out;
  the whole archive is let go (the source closed, nothing left open) and recycled, or deleted for good with
  Shift+Delete, and an edit of it kept for Ctrl+Z (D-89) dropped; then the archive beside it, or its folder and the
  open-file screen. Every archive delete request goes through the question. A split set's parts are not found from
  the open source, so the whole set is left to Explorer.
- Consequences: the earlier Y / N question and its texts are gone; a fault found on the VM (the open-file screen
  opened with the closed book's spreads still naming a page) is closed by resetting the open state.

## 2026-10-31: D-244 Two quick taps open in the open-file screen (W-20261031-1710)

- Status: Accepted (owner 2026-10-31: "더블클릭하면 해당 파일 열기 또는 폴더 열기 가능하게 해 주세요").
- Decision: the tap's release (`MOUSE_UP`) counts a second one on the same item, same listing, within 0.45 s as
  opening it in any mode, the first tap's pick undone; a quick tap right after one that entered a folder is dropped.
  Folders already have check boxes there (1.22.0; seen on the VM).

## 2026-10-31: D-245 The arrows: page and volume; Shift moves the picture (W-20261031-1800)

- Status: Accepted (owner 2026-10-31: "쉬프트 화살표키를 동영상, 이미지 둘 다에서 화면 위에서 이동하는 키로 하지요. 그리고 좌우키는
  시간 이동이나 다음이전 페이지로 넘기는 기능으로 하고, 위아래는 동영상과 이미지 둘 다 볼륨조절로 하지요").
- Decision: `pan_*` on Shift + the arrows in `[image]` (asked for a film too); `next_page` / `prev_page` take
  `Right` / `Left` (undoing 2026-09-09's choice, on the owner's word), a film's seek asked first; the volume moves to
  `[common]` on Up / Down, a text's lines asked first; what Shift + the arrows did moves: ten files to Ctrl+PageDown /
  PageUp alone, a film's 30 s to Shift+PageDown / PageUp. The old arrows join `rubraview_default_keymap_retired`. The
  film's Toolbar gets Centre (`center_picture`), which only the pictures' had since 1.25.0.
- Consequences: T269's like pairs name seek over paging and a text's lines over the volume.

## 2026-10-31: D-246 Measure the stutter first; the timer at 1 ms while anything moves (W-20261031-1810)

- Status: Accepted (owner 2026-10-31: "재생중 끊김인거 같은데요. ffmpeg도 별도 프로세스가 아니라 통합해 버리는게 좋을까요? 뭔가
  어디선가 병목이나 부하가 걸리는 듯한 느낌인데... 심지어 이미지 볼때도 그래요").
- Context: nothing raised Windows' timer, so every short wait (the loop's 4 ms, the decoders' 2 and 5 ms, the FFmpeg
  child's 4 ms) lasted a 15.6 ms tick. A stutter in pictures too points at what both share, not at FFmpeg's process.
  On the VM (no graphics card) a 720p30 film showed 10 of its 30 frames a second: drawing took under 1 ms, taking each
  picture in 85–110 ms (its upload into Direct2D on the software device). Two textures in turn and a cheaper filter
  changed nothing there, so neither was kept; the VM's software device is not the owner's card.
- Decision: the timer at 1 ms while anything moves (`rubraview_pal_time_fine`, winmm loaded when wanted; the FFmpeg child
  for its life; `RUBRAVIEW_TIMER_DEFAULT` set leaves it, to compare); frame timings on `Ctrl+Shift+F` in the title.
  FFmpeg stays in its own process until the owner's timings say the hand-over is the cost (it keeps a crash in a
  decoder from taking the viewer down, D-208).
- Consequences: the next step is the owner's numbers from the film and the picture that stutter.

## 2026-10-31: D-247 Frame timings in the information bar, not the title (W-20261031-1810)

- Status: Accepted (owner 2026-10-31: "제목 표시줄에 아무것도 나오지 않습니다 .그리고 이런건 차라리 Shift I 로 나오는 하단 창에
  표시하는게 더 낫지 않을까요").
- Context: D-246 put the timings in Windows' window title, which Rubraview's own title bar does not show (it draws the
  file's name); they were seen only on the taskbar.
- Decision: a row above the information bar's name; `Ctrl+Shift+F` brings the bar up, `Shift+I` closing the bar ends
  the timings. The settled screen is drawn again when the row changes, once a second. The title no longer carries them.
- Consequences: the owner reads the numbers on the picture itself, in full screen too.

## 2026-10-31: D-248 Live measurements at the information window's top, always; no key of their own (W-20261031-1810)

- Status: Accepted (owner 2026-10-31: "측정값은 I 누르면 나오는 정보창 맨 상단에 실시간 데이터 항목을 넣고 거기에 실시간
  데이터들(지연시간이나 실시간 bps 뭐 그런거) 몰아넣으면 복사하기도 쉽고 보기도 쉽고"; "Ctrl Shift F 말고 그냥 I 정보창에
  공식으로 통합하죠"; "항상 나오는 것으로"). Replaces D-247's row in the information bar.
- Context: the owner's first numbers (a 2160 x 2180 H.264 film by Media Foundation on a network drive): 60 frames a
  second, the slowest gap 100–200 ms, 17 dropped, taking a picture 0.2 ms, "drawing" 15 ms. The drawing time held
  Present's wait for the screen, and nothing said how fast the file came; the film needs about 200 Mbit/s and the
  drive gives about 100.
- Decision: the information window's first rows, made each second while it is open: frames and the slowest gap,
  drawing apart from the wait for the screen, a film's pictures shown, dropped, decoded ahead and late, the bytes read
  a second against the film's own rate, the timer. `toggle_frame_stats` (Ctrl+Shift+F) and the bar's row are gone.
- Consequences: a stutter from a slow drive reads as "Reading" below "the film needs"; a cache for films on network
  drives is planned (RV-216, `docs/plans/active/2026-10-31-RV-216-film-cache.md`).

## 2026-10-31: D-249 Network films read through a local copy that fills as they play (W-20261031-2050)

- Status: Accepted (owner 2026-10-31: "승인합니다 진행 바랍니다", on `docs/plans/archive/2026-10-31-RV-216-film-cache.md`
  with its defaults: 20 GB, fetching ahead off, `%LOCALAPPDATA%\rubraview\film-cache`).
- Context: a 200 Mbit/s film on a 100 Mbit/s network drive stutters every time; Windows' cache keeps little of a file
  that size and may not cache a network file at all.
- Decision: the backends read a network film through Rubraview: Media Foundation an `IStream` wrapped by
  `MFCreateMFByteStreamOnStream`, FFmpeg its own I/O callbacks; a read is served from a sparse copy where its 256 KB
  blocks are there, else the block is fetched, written and marked in a text map. The copy is the source's while its
  size and modified time are; one process writes it. A thread fetches the rest when asked. The settings go to the
  FFmpeg child with each open; its counts come back in the shared block for the Live rows.
- Consequences: the second play of a network film reads the local disk; a film first played on a slow link plays
  smoothly once enough is fetched (with Fetch the rest on). Files under 16 MB and local files are read as before.

## 2026-10-31: D-250 The keyboard in Settings › Keys: a dot a kind of binding, in a fixed place (W-20261031-2200)

- Status: Accepted (owner 2026-10-31, relayed by another session with the colours: alone red, Shift yellow, Ctrl blue,
  Alt green, two or more purple; to this session: "다른 세션에서 온 키 배치 보여주는 기능 넣어주세요").
- Decision: a third way to show the Keys table, "Show the keyboard": a US QWERTY keyboard drawn over the table's rows
  (sixteen of them), the editing keys, the arrows and the number pad included; each kind of binding a dot in its own
  place along the key's foot, so a kind is told by place as well as colour; Caps, Shift, Ctrl, Alt, Win and Menu drawn
  dim and never marked. A click on a key says what it does under the page. Keys bound that the keyboard does not show
  are named in a row under it.
- Consequences: the keys free on a keyboard are seen at a glance; changing a key stays in the view by function.

## 2026-10-31: D-251 Title bar buttons in Windows' order (W-20261031-2230)

- Status: Accepted (owner 2026-10-31: "윈도 기본 창 타이틀바 버튼 순서를 따라서 사용자가 익숙한 느낌으로 쓸 수 있게").
- Decision: the main title bar's row, left to right: settings, keep shown, hide, always on top, resize, full screen,
  minimise, maximise / restore, close (was ... full screen, minimise, maximise, resize, close). A floating list's title:
  resize, maximise, close (was maximise, resize, close). The subtitle box, the equaliser, the panel and the popups
  already ended with close; windows of their own have Windows' frame.
- Consequences: the three buttons every Windows user reaches for are where Windows puts them.

## 2026-10-31: D-252 Extract and compress from the open-file screen's right click (W-20261031-1120)

- Status: Accepted (owner 2026-10-31, the plan's answers; "모두 진행 바랍니다").
- Decision: the open-file screen's right click carries Extract into a folder of its name, Extract here (smart),
  Extract to..., Compress to a ZIP and Compress...; the Compress box is the rename box's: the new archive's path (its
  ending says ZIP or 7z), a ZIP / 7z button and a level button, then the password box (empty: none). The work runs on
  a thread (`archwork.c`) over the core's `archive_job.c`; FultaArc is re-vendored at `e620e6f` for its encrypted,
  streamed edit and convert writes. A folder of the archive's name there already is never mixed into: name-1.
- Consequences: Explorer's "Rubraview" submenu, `--extract` / `--compress` and the archive shown as a tree in the
  screen are the next steps of RV-207.

## 2026-11-01: D-253 Extracting and compressing from Explorer's Rubraview submenu (W-20261031-1120)

- Status: Accepted (owner 2026-10-31, the plan's answers: "탐색기 우클릭 메뉴는 Rubraview 하위 메뉴 하나에 넣어주세요";
  2026-11-01 "남은 단계 처리").
- Decision: five verbs join the menu table (`MENU_ITEMS`): `--extract`, `--extract-here`, `--extract-to` on archives
  and comics, `--compress-zip`, `--compress` on any file and folder (new kinds `RUBRAVIEW_SHELL_ANY_FILE`,
  `RUBRAVIEW_SHELL_FOLDERS`, no extension list). They reach `archwork.c` as path lists (`archwork_extract_paths`,
  `archwork_compress_paths`); the new archive is offered beside the first file. The classic menu: measured on the VM
  (build 26200), a verb named Rubraview under `SystemFileAssociations\.txt` and one under `*` show once, the type's; so
  a chosen type's submenu holds compressing too, and `*` and `Directory` get a submenu of compressing alone. The
  Windows 11 package declares the class on `*` and `Directory` instead of each extension; the root loses its `On` and
  each item keeps its own (none for compressing). Explorer needs a restart to show a re-registered package's class.
- Rejected: `--files` and a Start-menu "Rubraview Files" (the owner: no separate entry point now); a second
  "Rubraview" item for compressing (two of one name in one menu).
- Consequences: the Store's package gains five `[menu.*]` rows and needs a new upload; Rubraview is in the menu of
  every file and folder once registered.

## 2026-11-01: D-254 An archive's tree in the open-file screen; Extract and Compress on its bar (W-20261031-1120)

- Status: Accepted (owner 2026-11-01: "남은 단계 처리", "모두 추천대로 진행"; the plan's step).
- Decision: an archive is listed as its whole tree, not only its pages, when it is looked into (right click Look
  inside (an archive), Shift+Enter) or opened with nothing the viewer shows; Enter on a book still reads it. The tree
  comes from FultaArc's entries (`rubraview_archive_index_read`, a level at a time), its paths the archive's path
  joined with the inner name, so `..`, the path bar and history work unchanged. What is listed there is no file of
  the disk: `picker_picked_entries` gives nothing, and Copy, Move, Rename, Recycle, the list and Compress say to
  extract first. A page picked there opens the book at it once the book opens (`open_wanted_entry`), a password asked
  between. The bar gains Extract (Settings › Files › Extracting, folder or smart; the right click and Explorer keep
  both) and Compress.
- Rejected: Enter on any archive showing the tree (a comic is read by Enter); thumbnails inside the tree (later).
- Consequences: the plan's last step, the file manager's side, is proposed to the owner as a list.

## 2026-11-02: D-255 File types named in English only; RV-201 withdrawn (W-20261102-0900)

- Status: Accepted (owner 2026-11-02: "RV-201의 파일 형식 이름을 한국어로 바꾸는걸 철회합니다. 파일 형식은 철저하게 영어로
  해 주세요.").
- Decision: every name Rubraview gives a file type is English and never translated, in every language Windows runs
  in. The Store package's `[assoc.*]` descriptions stay as they are (Picture, Comic book, Video, Music, Text). The
  classic registration, which wrote no name and so let Windows make one in its own language ("JPG 파일"), now names
  each `Rubraview.<ext>` type "<EXT> <kind>" ("JPG Picture", "ZIP Archive"), as its key's default and its
  `FriendlyTypeName` (`rubraview_shell_type_name`), its kind from the list of types that can be registered
  (`SHELL_GROUPS`, `rubraview_shell_kind_of`) in the Store's words; one not in it is "<EXT> File". The package's Korean description (D-206, RV-113 (5)) is not a type's name and
  stays.
- Rejected: Korean type names in the Store package (RV-201, waiting on rubrapack): withdrawn; nothing is asked of
  rubrapack.
- Consequences: RV-201 closed as withdrawn; D-206's "the types' names wait for rubrapack" no longer holds. A type
  registered by an older version keeps Windows' name until it is registered again (Settings › Explorer). A type
  whose default the reader gave another program (Default apps, `UserChoice`) shows that program's name, which is
  not ours to set (VM T329: .jpg with Photos stays "JPG 파일"; .cbz, ours, "CBZ Comic book").

## 2026-11-02: D-256 A comic opens as a book, any other archive as its tree (W-20261102-1500)

- Status: Accepted (owner 2026-11-02: "압축파일에 대해서는 열기를 했을 때 파일 브라우저에서 열게 해 주세요. 그러니까 cbz cb7
  cbr 같은건 만화보기로, zip 7z rar 같은건 압축파일 보기로요").
- Decision: in the open-file screen, opening an archive (Enter, a double click, Open) goes by its kind in the list of
  types that can be registered (`SHELL_GROUPS`, `rubraview_shell_kind_of`): a comic (CBZ, CB7, CBR) opens as a book,
  its tree only when it holds nothing the viewer shows (D-254); any other archive (ZIP, 7z, RAR, ALZ, EGG, and what
  else FultaArc reads) lists its tree, where a picture opens the book at that page. One whose tree cannot be read
  (its names locked) opens as a book, which asks the password.
- Rejected: D-254's rule for every archive (a book unless it holds nothing to show): a ZIP of pictures opened as a
  book where the owner wants an archiver's view.
- Consequences: a ZIP of a comic is read by picking a picture in its tree (or renaming it .cbz). Opening an archive
  from elsewhere (Explorer, a drop, the Open box, Recent, the next archive) is unchanged: a book.

## 2026-11-02: D-257 An archive opened from anywhere lists its tree; the next archive stays a book (W-20261102-1600)

- Status: Accepted (owner 2026-11-02: "위에 것들도 다 압축파일로 읽도록 합시다. 다만 다음 압축파일은 만화로 여는게 맞습니다.
  최근 파일 목록은 그냥 압축파일로 여는게 맞아요.").
- Decision: D-256's rule holds wherever the reader opens an archive: Explorer (a double click, Open, Open only), a
  drop on the window, the Open box, Recent (the File menu and the list), a favourite and a path typed in the
  open-file screen all go through `open_path_or_tree`: an archive that is not a comic (ZIP, 7z, RAR, ALZ, EGG ...)
  lists its tree in the open-file screen, a comic opens as a book. The next and previous archive (`next_archive`,
  `prev_archive`, the ends of a book) open the book beside, a comic or not.
- Kept a book: the start's last file (General › On startup: last_file), a book reopened after its password, and
  Explorer's Browse verb, which opens the book and its pages' screen.
- Consequences: a ZIP read as a book is opened from its tree (a picture in it) or reached by the next-archive keys.
  Supersedes D-256's "opening an archive from elsewhere is unchanged".

## 2026-11-02: D-258 The open-file screen lists every file; Every file / Viewer's files on its tool row (W-20261102-1700)

- Status: Accepted (owner 2026-11-02: "현재 파일 브라우저에서는 미디어 파일 또는 압축 파일만 보이는데, 모든 파일이 다 보이게 해야
  할 것 같아요. 압축파일 내에서도 모든 파일이 다 보이게요."; to the questions asked: a file the viewer does not show
  "Windows 기본 앱으로 (권장)", a RAR set's later volumes "모두 보이기 (권장)"; "파일 브라우저에서 연결파일만 보여주는 것과
  전체 파일 다 보여주는걸 상단 버튼에서 선택 가능하면 좋겠네요").
- Decision: the open-file screen lists every file of a folder, a RAR set's later volumes too, and in the book being
  read what its archive holds that is no page (`book_listing_whole`, from the archive's names; its names locked, the
  pages alone). The tool row's last chip, **Every file** / **Viewer's files**, switches to the old listing (folders,
  what the viewer opens, a RAR set by its first volume) and back; Settings › Files › "Open-file screen shows every
  file" (`files.picker_all`, on by default) keeps it. A file the viewer does not show, opened there (Enter, a double
  click, Open, a typed path), goes to the program Windows opens it with (`rubraview_pal_shell_open_file`, as
  Explorer's double click; none, Windows' Open with); one that runs a program (`rubraview_shell_runs_program`: exe,
  bat, cmd, msi, lnk, ps1, js, and the scripts an installed interpreter runs: py, rb, pl, php, ahk ...) is not
  opened and the screen says so, nor is a type Windows itself calls dangerous (`AssocIsDangerous`, asked before it
  is opened). A later RAR volume opens the book from the
  first. In a book, a file that is no page says to look inside the archive to extract it. Add to the list and
  opening several picked at once take only what the viewer shows. The status line's "N other files hidden" is gone.
- Rejected: running programs as Explorer does (asked: the default app, programs refused); the old filter kept as the
  only listing (2026-09-21, D-18).
- Consequences: `rubraview_picker_keep_openable` and its test are gone; the three texts that said files were hidden
  or nothing could be opened are out of the language packs.

## 2026-11-02: D-259 Shape shows how far its reading is, in a small window under the button (W-20261102-1700)

- Status: Accepted (owner 2026-11-02: "파일 브라우저에서 비율 버튼이 동작을 안해요 ... 최소한 검색중이면 검색중이라고 퍼센트나
  진행/전체 파일 수 등과 같이 표시는 해 주어야 해요. 버튼 누르면 작은 창으로 알려주고, 다 끝났으면 버튼 눌렀을 떄 그 하위
  메뉴가 보이게").
- Cause: nothing was broken: a folder of 700 files, 388 of them films, takes tens of seconds to read the first time
  (VM, cold), and the only sign was the passing line at the top ("reading the sizes: 71 of 700").
- Decision: while Shape (or a sort by Resolution or Length) waits for the sizes, a small window under the button
  (`draw_reading`, from `shape_waiting`; in the middle when nothing was pressed) says "Reading the sizes: N / M (P%)"
  with a bar and "Esc stops it; the choices open when it is done"; when it is done the choices open there as before.
  Pressed again while it reads (its own or a sort's), nothing starts over; `Esc` stops it (`shape_stop`, what was
  read kept) and leaves the screen open; a text box open keeps its own `Esc`. The passing line is gone.

## 2026-11-02: D-260 The open-file screen's foot shows what fits; Compress... is a window of choices (W-20261102-2000)

- Status: Accepted (owner 2026-11-02: "파일 브라우저 하단에 압축하기와 압축풀기 등의 버튼들을 상황에 맞게 표시해 주세요. 그리고 압축할 때
  옵션 창 만들어 주세요. 압축포맷 압축률 압축코덱 분할압축 등..."; asked, "아무것도 고르지 않았을 때": "완전히 숨기기"; split:
  "fultaarc쪽에 구현요청하고 여기는 껍데기만 만들어두고 구현되면 마무리").
- Decision: the foot's buttons are chosen by `rubraview_picker_bottom_shows` from the place and the picks: nothing
  picked on disk, Cancel and Open alone; Add to the list for something the viewer opens, Extract for an archive,
  Compress, Recycle, Move to and Copy to for anything; inside an archive Extract alone; in a book or picking for the
  list none. The slots keep their width, Cancel and Open at the right; the drawing and the click read the same list
  (`picker_bottom_list`). Compress... keeps its name box and gains rows over it: Format (the ending), Level in six
  steps (0 / 1 / 3 / 5 / 7 / 9), Codec by format, Solid or File by file for 7z, Split. The choices last the session.
- FultaArc writes no volumes, and its ZIP convert route (the one Rubraview streams through) takes no codec but its
  default: those chips are shown greyed and say so, and the job refuses them too
  (`rubraview_pack_split_supported`, `rubraview_pack_method_ready`). Asked of FultaArc (RV-219); a 7z's codecs and
  File by file are written now, each read back before it is kept.
- Rejected: splitting the finished archive ourselves (a raw `.zip.001` neither Windows nor FultaArc reads; the
  owner chose FultaArc); dimmed buttons for nothing picked (the owner chose hidden); keeping the choices in the
  settings (not asked; the level was per session before).

## 2026-11-02: D-261 The Compress window takes the password itself, and offers a 7z's names hidden (W-20261102-2130)

- Status: Accepted (owner 2026-11-02: "압축에 암호 거는 것도 있어야지요"; "파일명 암호화 옵션도 필요함").
- Decision: the password, asked after Enter in a box of its own since RV-207, is two fields in the Compress window,
  Password and Again: `Tab` (Shift+Tab back) or a click moves the one box between the name and them, a password field
  shown as dots and never copied out; what is typed is held in memory only and wiped when the window closes. Enter
  compresses: two that differ say so and go back to Again; both empty, no password. Names: Readable, or Hidden by the
  password for a 7z (7-Zip's `-mhe`); FultaArc writes no encrypted header yet, so it is greyed and the job refuses it
  (`rubraview_pack_names_hidden_supported`); asked of FultaArc with the other writes (RV-219). ZIP has no standard way
  to hide names, so it is greyed there for good.
- Rejected: the password box after Enter (the owner looked for the password in the window); a show-the-password
  switch (two fields catch a typing slip instead).

## 2026-11-02: D-262 A new archive's password in plain letters; the unpacking box's eye takes any (W-20261102-2300)

- Status: Accepted (owner 2026-11-02: "한글 암호는 금지합니다"; asked how far: "압축할 때는 영문 숫자 기호만 가능하고, 압축을
  풀 때는 버튼을 넣어서 그냥 보이는 그대로 입력할 수도 있게 합시다 예를 들어 눈알 버튼을 달아서 그걸로 보면서 입력할 때는
  다른 문자도 입력 가능한 것으로. 물론 압축 해제시에만 가능한 이야기 입니다.").
- Decision: a new archive's password is `!` to `~` (no space): the Compress window's password fields type without
  the IME (`rubraview_pal_window_text_ime`), text that arrives otherwise (a paste) loses the other characters and
  the screen says so, and the job refuses a password with any (`rubraview_pack_password_plain`). The box that asks an
  archive's password (opening or extracting) types the same way while hidden; the eye at its right end shows it as
  typed and attaches the IME, so a Hangul password another program made can be typed; it hides again with the eye
  and resets when the box closes.
- Why plain: archivers store a non-ASCII password's bytes differently (UTF-8, a code page), so such an archive may
  not open elsewhere; and dots hide what an IME composed.

## 2026-11-02: D-263 FultaArc 1bc526c: split sets, ZIP's codecs and a 7z's hidden names written (W-20261102-2359)

- Status: Accepted (owner 2026-11-02, for split: "fultaarc쪽에 구현요청하고 여기는 껍데기만 만들어두고 구현되면
  마무리"; the same done for ZIP's codecs and hidden names, D-260, D-261). FultaArc's session wrote them on request
  (RV-219) and said so: `9537a00` (ZIP codecs on the edit and convert routes), `1bc526c` (split output, 7z header
  encryption).
- Decision: `vendor/fultaarc` resynced to `1bc526c`, unmodified. The Compress window's chips are on: every codec in
  both formats; Split passes `volume_size` (10 / 100 / 700 MiB, 4 GB as 4095 MiB), the set given a free name as a
  whole (its name or its first volume there: the next number), read back from its first volume (`fulta_arc_open_file`
  finds the others) and deleted whole if the check fails; `FULTA_ARC_ERR_EXISTS` (an older set's later volume where
  the new one would end) says to move it away, nothing deleted; Hidden by the password sets `encrypt_names` (7z with
  a password; Enter with none asks for one). The viewer reads the sets it makes: `*.7z.0??` are archives, a later
  `x.7z.NNN` and a split ZIP's `x.zNN` open the set from `x.7z.001` / `x.zip` (`rubraview_page_source_is_later_volume`;
  `.zNN` was taken for RAR's old numbering before and sent to a `.rar` that is not there).
- Rejected: waiting for FultaArc's next snapshot (proven v0.107.x, announced): the owner asked to finish once it was
  written; that one is resynced when it comes.

## 2026-11-03: D-264 proven_c_lib v0.108.0 vendored (W-20261103-0100)

- Status: Accepted (owner 2026-11-03: "proven c lib 재벤더링").
- Decision: `vendor/proven` resynced from v0.76.0 (`2e5a35f`) to the newest tag, v0.108.0 (`1d9989c4`), unmodified
  (`git archive v0.108.0 include src platform LICENSE THIRD_PARTY_NOTICES.md`). The viewer's code and FultaArc
  (`1bc526c`, built on this copy) compile against it unchanged: no source of ours needed a change for the 36
  tags between (their removals, `proven_loop_io_t` among them, touch nothing here). Every host test passes under
  ASan and UBSan, the Windows build too, and the VM smoke compares it with the 1.39.76 release (T341). Its notices gained the Brotli static dictionary's (RFC 7932 tables, the IETF Trust's
  BSD-style text): `notices_text.c` regenerated (`scripts/gen-notices.py`), so the program's licence page carries it.
- Not done: FultaArc's own move to proven v0.107.x and its allocators (asked of it by the owner; it waits on the
  owner's decisions there); its next snapshot is resynced when it comes. LZMA SDK 26.05 (FultaArc `3ca96f0`) not
  taken with it: the owner had not decided (the higher levels' memory).

## 2026-11-03: D-265 FultaArc ad1a532: LZMA SDK 26.05 and 7-Zip's memory at the high levels, said (W-20261103-0200)

- Status: Accepted (owner 2026-11-03, asked how the higher levels' memory goes: "7-Zip과 같게 + 안내").
- Decision: `vendor/fultaarc` resynced to `ad1a532`, unmodified: the LZMA SDK 26.05 (dictionaries per level as 7-Zip
  24.09 and later: Normal 32 MiB, Maximum 128 MiB, Ultra 256 MiB, never more than the input needs), every allocation
  through proven's allocator, ARM-Thumb and RISC-V filters, Deflate decoding about 1.9 times faster. Its one break,
  `fulta_arc_extract_alloc` freed by `fulta_arc_free`, touches nothing here (not called). Its `vendor/proven` is
  v0.108.0, the copy Rubraview vendors (D-264), on which it is built. The Compress window keeps 7-Zip's levels and
  says, with LZMA or LZMA2 at Maximum or Ultra, that a large file may take about 1.5 GB / 3 GB of memory to pack.
- The LZMA SDK's files keep their CRLF lines as upstream ships them; `.gitattributes` turns git's whitespace check off
  under `vendor/` (the gate's `git diff --check` took them for trailing spaces).
- Rejected: lowering the level when memory is short, and keeping the old dictionaries (the owner chose 7-Zip's).

## 2026-11-03: D-266 The Compress window's choices kept across starts (W-20261103-0300)

- Status: Accepted (owner 2026-11-03, picked from the list offered: "압축 선택 기억").
- Decision: six rows in Settings › Files › Compressing (`archive.pack_format` zip | 7z, `pack_level` store ... ultra,
  `pack_method` first | deflate | bzip2 | lzma | lzma2 | ppmd | zstd, `pack_solid` solid | file, `pack_split` none |
  10mb | 100mb | 700mb | 4gb, `pack_names` readable | encrypted), read when the window opens (the format gives the
  offered name's ending) and written at each chip and at Enter. The password is never kept. Explorer's Compress to
  a ZIP stays ZIP at the normal level. (`hidden` is the settings language's own word, so the names row says
  `encrypted`.)

## 2026-11-03: D-267 An older split set's parts in the way: offered to the Recycle Bin (W-20261103-0300)

- Status: Accepted (owner 2026-11-03: "예전 분할 조각 지우기 제안").
- Decision: when FultaArc refuses a split set because a later volume of an older set of that name is there
  (`FULTA_ARC_ERR_EXISTS`), the job says so (`older_parts`, `set_name`) and the work is kept; a question over the
  screen (the open-file screen too) names the set and how many of its parts are there
  (`rubraview_pack_set_parts`: every existing volume name of the set, gaps included), with "Recycle them and
  compress" (Enter) and Cancel (Esc). Yes sends them all to the Recycle Bin and runs the same work again; one that
  will not go stops it.

## 2026-11-03: D-268 Several picked files the viewer does not show open in their Windows programs (W-20261103-0300)

- Status: Accepted (owner 2026-11-03: ".ext 메뉴 정리", offered as: picked by extension, a document's files opened
  said "pick some files first").
- Decision: Open with several picked opens the files the viewer shows together, as before, and each other file in
  the program Windows opens it with (as one opened alone, D-258): twenty at most, a program, script or type Windows
  calls dangerous never; the line says how many went where and how many were not opened.

## 2026-11-03: D-269 Frames begun when the screen can take them (RV-215 step 1) (W-20261103-0400)

- Status: Accepted (owner 2026-11-03, from the list offered: "RV-215 영상 끊김 재개"; the plan
  `docs/plans/active/2026-10-31-RV-215-frame-pacing.md`, its first step).
- Decision: a flip swap chain is made with `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` and
  `SetMaximumFrameLatency(1)`; `rubraview_pal_render_begin` waits on its object (100 ms at most, a minimised window's
  never signalling) before drawing, so Present returns at once and at most one frame waits to be shown. The flags go
  to every `ResizeBuffers` (HDR's FP16 and back too). The wait is counted with Present's in the Live rows' "waiting
  for the screen". The copy model (a layered window) keeps the old way, and `RUBRAVIEW_PACING_OLD` (any value) does
  too, to compare. The busy loop's `Sleep(4)` became a 4 ms wait that a message ends.
- Evidence: on the VM (WARP, no graphics card) the new way is on (720p30: waiting 17-21 ms before each frame where it
  was 0.1 ms) and nothing is worse against the 1.39.79 release and the old way in the same build (frames a second,
  slowest gap, 33 pictures a second turned); the VM's software decode caps films at 10-12 frames a second, so it
  cannot show the gain. The owner's film on the owner's PC decides step 2 (the picture chosen for when it is seen).

## 2026-11-03: D-270 A film's picture chosen for when it is seen (RV-215 step 2) (W-20261103-0500)

- Status: Accepted (owner 2026-11-03, asked whether mpv's GPU renderer would do better: "A가 좋겠네요" — mpv's
  timing done in Rubraview's own way rather than libplacebo or libmpv).
- Decision: while a film plays on a waitable chain (D-269), the loop waits for the screen's free buffer before the
  picture is chosen (`rubraview_pal_render_wait_frame`, a refresh and 4 ms at most, a key or a click ending it), then
  chooses with `rubraview_media_schedule_at` for the time until the next refresh (`rubraview_pal_render_seen_in_seconds`
  from when the buffer freed and `DwmGetCompositionTimingInfo`'s period); the frame then begun does not wait again.
  The wait is counted as waiting for the screen, outside the drawing time. The old chain (`RUBRAVIEW_PACING_OLD`)
  chooses for now as before.
- Evidence: a simulation of the loop's choice gives 3:2 for 24 frames on 60 Hz, 2 for 30, 1 for 60, 6 for 24 on
  144 Hz, 1-2 for 50, none dropped, with 1-2 ms of wobble (`test_mediaclock`); the VM (software decode at 10-12
  frames a second) no worse than 1.39.80, pause, resume and a seek included (T345). A film whose frames start
  exactly on refreshes still wobbles at the edge: step 3 (display-resample) is what holds that, to be weighed with
  the owner's numbers.

## 2026-11-03: D-271 A film's speed matched to the screen (display-resample, RV-215 step 3) (W-20261103-0600)

- Status: Accepted (owner 2026-11-03: "진행 바랍니다", after being told its reach: 29.97 / 59.94 on 60 Hz and
  23.976 on 24 / 120 / 144 Hz gain, 24 on 60 Hz does not).
- Decision: `rubraview_media_display_resample` finds the whole number of refreshes nearest a frame's length and
  the speed that makes it exact; within 1 % it is used, rounded to a thousandth (the sound's step, so the clock and
  the sound go alike), else 1. The film plays at the speed asked times that (`media_rate`: the clock's rate, the
  sound's speed, the sound's position extrapolated), the speed shown stays the one asked. It is followed each tick
  from the pictures' measured rate and the screen's refresh (`DwmGetCompositionTimingInfo`, read again every 2 s),
  and reset when a film opens. Settings › Video › Match a film to the screen (`video.display_resample`, on) turns
  it off. The Live rows say "Matched to the screen: 1.001x for 60 Hz (the sound too)" or "as it is: 29.970 frames
  a second on 32 Hz".
- Evidence: the speeds and the cadence they give (`test_mediaclock`), the row (`test_fileinfo`); on the VM, whose
  remote display runs at 32 Hz, a 31.968 film matched 1.001x, a 29.97 one left as it is, nothing with the setting
  off, no worse than 1.39.81 (T346). The owner's screen and films decide whether it is seen.
- Not done: interpolation (frames blended for 24 on 60 Hz); offered when the numbers ask for it.

## 2026-11-03: D-273 proven_c_lib v0.110.0 vendored (W-20261103-0700)

- Status: Accepted (owner 2026-11-03: "proven c lib 최신 버젼인지 확인하고 아니면 재벤더링하고 ...").
- Decision: `vendor/proven` resynced from v0.108.0 to the newest tag, v0.110.0 (`cbbaf08d`), unmodified. The
  viewer and FultaArc build against it unchanged; every host test passes under ASan and UBSan, the Windows build
  too; the licence notices are unchanged; the VM smoke matches the 1.39.82 release (T347). Its `proven_fmt_to`
  (snprintf's shape over `{}` formats) and the `{:.N}` precision on views are what the conversion the owner asked
  for next would use; that conversion is planned on its own (T3), not done here.

## 2026-11-04: D-274 A film, a sound or a text never pairs in a two-page layout (W-20261104-0100)

- Status: Accepted (owner 2026-11-04: "재생목록에서 파일을 2개씩 이동하는 버그가 있어요. 1개씩 움직이게 해 주세요";
  "아마 이미지 2개씩 보는 모드의 영향을 받은 것 같아요").
- Cause: D-98 leaves films, sounds, texts and moving pictures out of a layout for pictures and, when there is
  nothing else, shows them all; those were then laid out as pictures, two to a spread, and the next or the previous
  spread went two files on (on the VM, PageUp from the fifth film went to the third).
- Decision: such a page is `force_standalone` in every layout (`navigate.c`): alone in its spread, so a list of
  films goes one at a time; a mixed list keeps D-98 (they are skipped among pictures).

## 2026-11-04: D-272 Frames blended for a film that does not fit the refresh (W-20261104-0200)

- Status: Accepted (owner 2026-11-03: "프레임 섞기"; 2026-11-04: "모두 다 proven 방식으로 바꿔주시고, 배포는 1번만 몰아서
  마지막에 해 주세요. 프레임 섞이도 진행해 주세요"). RV-215 step 4, mpv's interpolation (oversample).
- Decision: Settings › Video › Blend frames (`video.blend_frames`, off by default; not with HDR output). With it on, a
  film's frame is shown as soon as it starts within the refresh it is seen at (`rubraview_media_schedule_blend`), and
  the frame before it is kept in a second texture and drawn under it, the new one covering it by the share of that
  refresh that is its own; the next refresh shows the new frame alone, and a paused film its frame alone. 24 frames
  on 60 Hz then stray 0.42 of a refresh from time instead of 0.71 in 3:2, none dropped (`test_mediaclock`).
- The second texture is dropped with the film, after a lost device and when the setting goes off.
- Verified on the VM (T351): with it on, shots of a slowed film show two frames mixed, with it off none, and a paused
  film one frame; the evenness itself cannot be judged there (its software adapter, 17 frames a second at 32 Hz):
  the owner's screen decides whether it is worth keeping on. After a seek the first frame is not blended with one
  from before it.

## 2026-11-04: D-275 Our own sources on proven's ways (W-20261104-0200)

- Status: Accepted (owner 2026-11-03: "proven c lib의 메모리 할당과 문자열 방식을 제대로 잘 쓰는지 확인 ... 메모리 슬라이스
  또는 문자열 슬라이스 적극적으로 사용하도록 확인하고 고칠 것. 출력 함수들도 proven c lib 쪽으로 변경할 것"; 2026-11-04: "모두
  다 proven 방식으로 바꿔주시고, 배포는 1번만 몰아서 마지막에"). RV-220.
- Allocation: one heap, `rubraview_heap()`, a `proven_allocator_t` over the C runtime's malloc family, and
  `rubraview_alloc` / `_alloc_zero` / `_realloc` / `_free` / `_strdup` over it. Not proven's own heap: on Windows it
  is `_aligned_malloc`, which must never be freed by `free`, and Windows and the libraries hand back malloc'd blocks.
- Text: printf's family is gone from our sources; `rubraview_fmt` is `proven_fmt_to` (`{}` formats, `PROVEN_ARG`
  with each argument cast to the type its old conversion named), `rubraview_g_text` writes what `%g` wrote (330
  numbers checked against printf), wide text goes through `rubraview_wfmt` (UTF-8 formatted, then
  `proven_utf8_to_utf16`). The 315 translated formats of each language pack moved to `{}` with them; the language
  check compares placeholders by argument and spec, so a translation may reorder them with `{N}`.
- Memory and strings: `proven_sys_mem_*` for block copies, `proven_cstr_len` and views for lengths and searches,
  bounded wide copies (`pal_wide.h`, an array's size taken from the array). A pointer and its length passed together
  are one slice: 253 of our functions take a `proven_u8str_view_t`, `proven_mem_view_t` or `proven_mem_mut_t`
  instead of the two (callbacks whose address is taken keep their shape).
- Output: the console's lines through `proven_print`.
- Kept: `src/menu` (the Explorer DLL, its own small runtime), FFmpeg's log callback (`vsnprintf` on its `va_list`),
  and the tests' own printf. `scripts/check-proven-ways.py` (in the project check) refuses the C runtime's calls
  anywhere else. Wide comparisons that ignored case now fold ASCII letters only (extensions, switches, drive letters).
- Verified: every host test under ASan and UBSan, the Windows build, and on the VM the Korean information window of
  a picture, a film and a CBZ, the zoom display, the compress window and a 7z with a password, `--version` and a
  batch run's console line: the same text as 1.39.84 (T351).

## 2026-11-05: D-276 The Explorer menu DLL on proven's ways too (W-20261105-2300)

- Status: Accepted (owner 2026-11-05: "탐색기 메뉴 dll도 proven으로"). RV-221; D-275 kept it out.
- `rubraview_menu.dll` links proven_c_lib's static library. Its blocks come from a `proven_allocator_t` of its own
  over the process heap (zeroed; they never leave the DLL, so it is not `rubraview_heap`, which is in the viewer's
  core); copies through `proven_sys_mem_copy`; wide text with `pal_wide.h`'s bounded copies, appends, searches and
  comparisons; the command line grows from `proven_u16str_view_t` slices; the log's number and the list file's name
  through `proven_fmt_to`, then `proven_utf8_to_utf16`; the list file's lines through `proven_utf16_to_utf8` (a name
  that is not valid UTF-16 is left out, as one the program could not open). No new DLL is imported; the file grew
  from 105 KB to 205 KB.
- `scripts/check-proven-ways.py` now covers `src/menu`; what it allows is FFmpeg's log callback and
  `rubraview_heap` itself.
- Verified: `tests/win/menu_probe.c` (`make menu-probe`) drives the DLL as Explorer does, through
  `DllGetClassObject`, over a test item of five sub-items (Text.ko, Icon, `%1`, `%*`, none, Multi each / one /
  single, On) and six selections (a picture, a Korean name, a folder with a space, two pictures, a picture and a
  text, 400 long names going through a list file); on the VM 1.39.85's DLL and the new one printed the same 121
  lines (T352). Windows 11's own menu was not opened with the new DLL.

## 2026-11-05: D-277 The plain archives as file types, when chosen (W-20261105-2330)

- Status: Accepted (owner 2026-11-05: "압축파일에 대해 확장자 등록 가능하게 해 주세요. 현재는 설정창에서 막혀있다고 나오고
  실제로 확장자 등록이 되지 않습니다"). RV-222. Changes D-86's "the five plain archives get the menu only and are never a file
  type of ours".
- Settings › Explorer › Archives (no longer "right-click menu only"): ZIP, 7z, RAR, ALZ and EGG each have a working Open with
  box, off as they come (`shell.ext_zip` ... default false, was true and ignored), so a reader who registers again is not
  moved off their archiver without ticking it; a note under the section says what it does. Ticked and registered, the
  type is `Rubraview.zip` ("ZIP Archive", the book icon) and a double click lists the archive's tree (D-257; a comic
  archive opens as a book).
- Registration: the file types are chosen from `RUBRAVIEW_SHELL_FILE_TYPES` (every kind with the archives); what is taken
  off first, and what Remove takes, is every extension with the archives (`rubraview_shell_extensions_all`), so an
  archive switched off loses ours. `--register-shell` without `--types` (the MSI's `--setup` run) keeps the file types
  to `rubraview_shell_extensions()` (no archives) and gives the menu every extension, as before; `--types=zip` or
  `archives` (what Settings sends for every user) makes them types.
- Not changed: the Store's package (its `[assoc]` list, D-255) declares no archive type.

## 2026-11-06: D-278 Dragged and copied out of the open-file screen (W-20261106-0100)

- Status: Accepted (owner 2026-11-06: "압축파일 내부를 브라우징할 때, 드래그 앤 드롭으로 윈도 탐색기 창이나 다른 곳에 선택된
  파일들만을 좌클릭 드래그로 복사하거나 우클릭 드래그로 컨텍스트 메뉴를 불러 적절한 동작을 지정할 수 있으면 좋겠네요. 그리고
  Ctrl+C나 Ctrl+X로 복사 혹은 잘라내기를 하면 클립보드로 가서 다른 윈도 탐색기나 기타 앱에 붙일 수 있으면 좋겠네요"; the plan's
  four questions answered as recommended: files on disk too, written out when the target asks, a move out of a ZIP or a 7z
  takes them out once arrived, the clipboard emptied at the close). RV-223, plan archived.
- Measured first (VM, `tests/win/dragout_probe.c`, T354): Explorer asks a drag's data object for CF_HDROP while the button
  is still held (drag enter and over) and the clipboard's at once and at every right click, so "when the target asks" is
  "when the button is let go over a target" for a drag — the files named from the start, written in
  `QueryContinueDrag` before the drop — and "when Ctrl+C / Ctrl+X is pressed" for the clipboard (told to the owner).
  Explorer says what it did with "Performed DropEffect" (1 copy, 2 move; an optimised move returns 0 from DoDragDrop);
  "Paste Succeeded" did not come. "Preferred DropEffect" copy makes a same-drive left drag copy.
- A move is taken out of the archive only for the tiles whose files left our folder (checked for ten seconds, as
  Explorer may still be moving), in one writing (`arcedit`'s DELETE of several entries), the old archive kept as
  `.rvold` for Ctrl+Z (D-89); never on DoDragDrop's word alone. RAR, ALZ, EGG, split sets and locked files only copy.
- A left drag offers the copy alone, on disk too: with a move allowed, Explorer moved files on the same drive although
  the preferred effect said copy (VM). A right drag offers copy, move and link on disk, copy and move out of an archive.
- The gestures: a left press that moves 10 px drags (the long press keeps its distance); a right press waits for its
  release to open our list, and moved it is a right drag. Our own window takes no drop of our drag.
- Not done: files offered as virtual streams (FileGroupDescriptor) — every target takes CF_HDROP; a picture on screen
  dragged out of the viewer. Known: a move told within the ten seconds before the viewer closes leaves those entries in
  the archive (a copy too many, nothing lost); the viewer waits in the drag while the target takes what was dropped
  (Explorer copies before DoDragDrop returns, and its question about a name already there holds it) — an
  asynchronous drop (IDataObjectAsyncCapability) would free it, not built.

## 2026-11-06: D-279 Two pages paired from the page chosen (W-20261106-0200)

- Status: Accepted (owner 2026-11-06: "레이아웃에 따른 페이징이 골치아파요. 2장씩 보여주는데 어떤 파일들은 가로로 길기 때문에
  1장씩 보인다면, 페이징을 어떻게 해야 할까요. book과 2장씩 보기를 구분하지 말고 꿀뷰처럼 그냥 2장씩 보기만 집어넣을까요?
  ... 목록에서 어떤 파일을 선택하냐에 따라 어떤 2장을 보여줄지를 결정하게 할까요?" — "현재 파일 기준"; the shift on
  Shift+PageDown / Shift+PageUp, the first page alone off as it comes; then "레이아웃에 이어 딱 한장만 이동하는 버튼이 2장보기
  모드에서 새로 생기면 좋겠군요" and "그 버튼(강제 1장 다음 보기)에 단축키도 들어가야 되겠지요"). RV-224, plan archived.
- Two pages pair from an anchor: forward from it as before, backward from the page before it down to the first page; a
  page that stands alone (wide, a cover, a film, the first page alone) breaks a run and what is left at a run's start
  stands alone. The table keeps its shape, so the page bar, the slide show, the read-ahead and the fade are unchanged.
- The anchor: a page chosen by name, Home and a resumed page re-anchor at it (always, in two pages: a page left alone at
  a run's start is the first of its spread yet would pair from itself — VM, Home showed page 1 alone). Next and Back walk
  the table and never re-anchor, so Back retraces Next. Every relayout anchors at the first page on screen, or, for a
  page alone with a pair after it, at that pair, so the spread on screen stays; only pages away from it can move.
- One page over: `page_over_next` / `page_over_back` on Shift+PageDown / Shift+PageUp in `[navigation]`; a film's
  `[playback]` 30 s seek is asked first and stays. The tile `+1 page` (Forward) follows Layout in the image and archive
  toolboxes and is left out of the toolbox outside two pages; in another layout the keys are Next and Back. Only the
  forward tile: the back shift is the key and a book's right-click list's (One page back; with First page alone; a
  folder of pictures has no layout items there, and a tile's action is left out of the list).
- The book layout is gone as a choice: `viewer.layout` is single | dual | dual-rtl | webtoon | comic | comic-rtl and
  `viewer.first_page_alone` (off) makes a book. A file's `book` / `book-rtl` reads as dual / dual-rtl with the first page
  alone unless the file names it; `layout_book*` actions stay for a keymap or boxes file of before. ComicInfo's manga
  gives two pages right to left with the first page alone. A file written now read by an older version shows two pages
  without the cover alone.
- Known: two readers of one book can see different pairs (it depends where they started) — One page over is the answer.
  Round again (Settings › Files › At the first and last) landed on the first spread as it was paired, which could be
  the first page alone: fixed in D-281.

## 2026-11-06: D-280 RV-215 closed with its defaults (W-20261106-0300)

- Status: Accepted (owner 2026-11-06: "1번 해 주세요. 문제가 생기면 차후에 다시 처리하겠습니다", of three: keep the
  defaults and close, judge on the owner's screen first, blend by default).
- Decision: RV-215 is done as shipped (D-269 to D-272): Settings › Video › Match a film to the screen stays on and
  Blend frames off as they come. Why: the stutter first measured was the network drive's (RV-216); a local film then
  dropped no frame; display-resample changes the speed by under 1 %; blending can leave a ghost on fast motion and was
  never seen on a real graphics card. A stutter reported later opens it again.

## 2026-11-06: D-281 Round again pairs from the first page (W-20261106-0400)

- Status: Accepted (owner 2026-11-06: "1번 2번 진행해 주세요" — 1, D-279's known limit). RV-225.
- Decision: Settings › Files › At the first and last = round, going on past the last page, goes to the first picture
  as Home does (`spread_for_first_page`: two pages paired from it), not to the first spread as it was paired, which
  with the pairs anchored on an odd page was the first page alone. Going back past the first still lands on the last
  spread as paired.
- Evidence: VM, against 1.39.89 (T356): two pages, opened at p04, End, Next — p01 + p02 (1.39.89: p01 alone), Next
  p03 (1.39.89: p02).

## 2026-11-06: D-282 Baskets in the open-file screen (W-20261106-0600)

- Status: Accepted (owner 2026-11-06: "파일 복사/잘라내기 이후 붙이기를 할 때, 여러개 중 하나의 장바구니에 담는 기능을
  넣으면 좋겠네요. 파일 관리자 우측 상단에 장바구니 버튼(그리고 그 아래에 추가 열기를 위한 아래 화살표)을 넣고 ... 들어간
  파일들은 일단 위치만 저장되며 ... 옮기기/복사 중 어느 쪽인지는 장바구니 고르는 목록 위쪽에 옵션을 두어 고르게"; the plan's
  answers: five baskets by number, a copy keeps the basket, for this run only, Copy here each time the list opens). RV-227,
  plan archived.
- Decision: `src/core/basket.c` keeps five baskets of UTF-8 paths in memory (a path once, as `rubraview_path_same`
  compares); the open-file screen's Basket button (two parts: put in, the arrow to put here) opens a list in the
  chooser (`CHOOSE_BASKET`): to put in, the five baskets; to put here, Copy here / Move here above them (a row that flips
  and keeps the list open) and Empty basket N below. Putting here is the paste we had, made one function
  (`paste_paths`, also Ctrl+V's): free names, folders into themselves skipped, one undo. A move takes out of the basket
  exactly what arrived.
- A drag onto the button: our window takes its own drag (RV-223 refused it) only over a zone the app names
  (`rubraview_pal_window_set_own_drop`), shows Copy there, and on the drop does nothing to the files but notes it; the
  app then opens the list for what was dragged. Only files on disk (an archive's entries have no path to keep: the
  button says to extract first).
- Not done: the plan's Show (a basket's paths listed one by one) — the row names how many and the first; a basket kept
  past a restart (the owner's answer).

## 2026-11-06: D-283 The viewer free while a target takes a drop (W-20261106-0700)

- Status: Accepted (owner 2026-11-06: "1번 2번 진행해 주세요" — 2: D-278's known limit, the viewer waiting while
  Explorer takes a drop; the plan's probe first, confirmed). RV-226, plan archived.
- Measured first (VM, `tests/win/dragout_probe.c drag-async`, T357): with the data object answering
  `IDataObjectAsyncCapability`, Explorer asks for it, reads GetAsyncMode, calls StartOperation and DoDragDrop returns at
  once (60 ms after the button is let go; a move returns 0); it copies or moves on its own and sets "Performed
  DropEffect" (1, 2) about 250 ms later; it never called EndOperation, nor let the object go, in 90 s.
- Decision: the drag's data object answers the capability (asynchronous as it comes); a drop the target took that way
  returns `RUBRAVIEW_DROP_PENDING` and its object is kept; it is over when "Performed DropEffect" is set after
  StartOperation or EndOperation is called (`rubraview_dragout_async_result`), which `dragout_poll` reads each pass and
  then does what a drag did before (a move out of an archive taken out once arrived). One such drop at a time: a drag
  while one is taken offers the capability off and goes the old way. Unheard for 30 min, it is let go, nothing taken out
  of an archive. The clipboard's object is not offered it (a paste goes as before).
- A viewer closed while a target still takes a drop leaves our temporary folders (the target may still copy from them;
  `dragout_sweep` takes them after a day) and the archive as it is. The plan's few seconds' wait at the close was not
  built: nothing to wait for that the target would tell.
- Evidence: VM against 1.39.89 (T359): with Explorer's question about data1.bin up, Backspace in the viewer went to the
  folder above at once (1.39.89: nothing until the question was answered); Move here out of a ZIP took data1 out once
  it arrived and Ctrl+Z brought it back; a left drag copied, the archive as it was — the same in both.
- Known: a question answered by Esc (nothing copied) may leave the drop unheard until the 30 min pass; meanwhile drags
  go the old way.

## 2026-11-06: D-284 A folder moved to another drive comes back with Ctrl+Z (RV-228)

- Status: Accepted (owner 2026-11-06: "다음 해야 할 것 뭐가 있을까요. 진행 바랍니다." — T358's checks not run, run
  on 1.39.90; a fault they found, fixed as SPEC already says). RV-228.
- Found (VM, T360): a folder and a file put in a basket, or cut with Ctrl+X, then moved into a folder on another drive
  arrive whole (`paste_paths`: the folder copied whole, the one left recycled); Ctrl+Z brought the file back and left
  the folder on the other drive, saying "undone" — the undo moved it back with `rubraview_pal_fs_move`, which Windows
  refuses for a folder across drives, and stopped there, the folder's step left in the undo list.
- Decision: Ctrl+Z of a move whose way back fails, when what is there is a folder, copies it back whole
  (`rubraview_pal_fs_copy_tree`, never over a name there) and sends the one there to the recycle bin, as the move did
  the other way (`triage_undo`). The copy recycled by the move stays in the recycle bin.
- Evidence: VM against 1.39.90 (T360): the basket's Move here and Ctrl+X / Ctrl+V into a folder on D:, then Ctrl+Z —
  new: the folder and the file back, the folder on D: empty; 1.39.90: the file back, the folder left on D:.

## 2026-11-07: D-285 The path's chips in a narrow open-file screen (RV-229)

- Status: Accepted (owner 2026-11-07: "다음 진행할거 하고 그다음에 릴리즈 합니다." — of what T360 left: the Filter chip
  over the path's chips in a narrow window, as in 1.39.89, pushed further by the Basket button). RV-229.
- Decision: the path's chips that do not fit between the arrows and the filter's chip give way from the left: the
  last ones are kept after a `…` chip (a tap goes to the folder above the first shown); the star is left out when the
  last chip would not fit beside it (`Ctrl+D` still stars); the filter's chip, unfiltered, says only "Filter" when its
  whole words would leave the path under 160 px. `rubraview_picker_crumbs_first` (core, `test_ui_browse`) counts them;
  `picker_crumbs_first` lays them out for both the drawing and the taps. The title bar's name is not drawn in under
  48 px (in a 420 px window its letters stood one under another).
- Evidence: VM against 1.39.90 (T361): at 700, 560 and 420 px the chips and the filter's chip no longer overlap
  (1.39.90: the filter's chip over rv228, Users, C:); `…` at 560 px went to rv228, at 420 px to bx; 1100 px as before.

## 2026-11-07: D-286 One click picks, two open; the details in plain text; the basket's icons in the tool row (RV-230)

- Status: Accepted (owner 2026-11-07: "파일브라우저에서 확장자나 날짜 등이 흐린 글씨로 나오면 안되죠. 장바구니가 플로팅으로 떠서 다른 버튼을 가리니, 정식으로 잘 다듬어 주시고, 장바구니와 그 화살표는 가로로 나열된 그림 아이콘으로 만들어 주세요. 그리고 장바구니 버튼에서 누르면 그 안의 파일들 목록을 볼 수 있는 기능도 들어가야 합니다. 그리고 지금은 클릭 한번에 폴더나 파일이 바로 열리는데, 더블클릭해야 열리게 해야 합니다."; answers: the shortcut kept as it is (O, Ctrl+O), one click picks that one
  alone, the icons at the tool row's right end, a basket's files seen and taken out one by one). RV-230.
- Decision: in the open-file screen, with no picking mode on, a click on a tile picks it alone (the others let go, as
  Explorer; `..` only takes the focus) and a double click or `Enter` opens the file or enters the folder (RV-213's two
  taps, now the only way a click opens); a book's page opens on the second click too. Individual, Range, the check
  boxes, `Ctrl` and `Shift` pick as before. The details view's cells and heads are drawn in the text's colour. The
  basket button that stood over the path's and the places' rows is two icons at the tool row's right end, as high as
  its chips (Segoe MDL2's cart with the count on its corner, and an arrow down); the tool row's chips stop before
  them, the filter and Favourites chips go back to the right end. The basket with nothing picked lists the baskets to
  see one's files; Show basket N's files in both lists; the files list shows each name and the folder it is in, a
  click takes one out and the list stays open.
- Evidence: VM against 1.39.90 (T362): one click on a2.png — new: picked, the screen stays ("Rubraview - A"); 1.39.90:
  a2.png opened. One click on F picks it, a double click enters it, on a2.png opens it; in a book's pages one click
  stays, a double click opens p02. Details: Type, dates and Resolution white (1.39.90 grey). The icons in the tool row,
  covering nothing; a1 put in Basket 1, F dragged onto the icon into Basket 2, nothing picked → the baskets, Basket 1
  → a1.png · A and a2.png · A, a click took a1.png out ("taken out of basket 1: a1.png", one left); the arrow's list,
  Copy here into an empty folder: a1.png there.
- Seen meanwhile, not changed: the screen sometimes drawn seconds late after a click (the state right, the picture
  behind until the next input or the ten-second frame) — in 1.39.90 too (T362: Sort by's list missing 2 s after the
  click, there at 6 s). Backlog.

## 2026-11-07: D-287 F1 opens the help again, beside ? (RV-231)

- Status: Accepted (owner 2026-11-07: "F1키는 예외적으로 허용해서, 도움말 키에 추가해 주세요"). RV-231.
- Decision: D-242's rule keeps every other default off the function keys; `toggle_help` is `?` (Shift+/) and `F1`,
  and the help window closes on `?`, `F1` or Esc (its head and foot say so in every language). A keymap.ini whose help is
  still `?` alone, as RV-211 left it, takes `F1` beside it at load (`rubraview_default_keymap_retired` holds that
  binding too, matched by action); one the reader changed stays.
- Consequences: T303 allows F1 for the help only; `test_keymap` holds the move; T363 on the VM.

## 2026-11-07: D-288 Where the file goes, from every kind of file's menu and the Toolbar (RV-232)

- Status: Accepted (owner 2026-11-07: "동영상 모드 그리고 다른 파일 열때 해당 파일을 어디로 보낼지 결정하는 기능을 각종 메뉴나 툴바 등에서 찾을 수가 없어요."). RV-232.
- Decision: the right-click list of a picture had the file's group (rename, copy and move to the folder set or
  another, Classify, Show in Explorer, Delete); every other kind's had only Show in Explorer, and no Toolbar had any
  of it. Now every kind's list holds the group (an archive's page: Rename, the two copies, Show in Explorer, Delete —
  a page is copied out, not moved or set aside), so the title bar's ☰ has it too; and a Send tile (`send_file`,
  E724) after Info in every profile but the slide show's lists the five ways over itself, naming the folders set
  ("choose it" when none is), each row running the action it names. One tile rather than five keeps the Toolbar's
  size; the wheel over it does nothing (a wheel step would copy or move). Measured on the VM: a playing film and a
  playing song are moved as they play (Media Foundation shares the file for deleting), so nothing is closed first.
- Consequences: T364; `test_boxes_doc` holds the group in every kind and the tile in every profile.

## 2026-11-07: D-289 Menu words a reader knows; no Settings tile (RV-233)

- Status: Accepted (owner 2026-11-07: "메뉴의 동영상에서 꺼내기는 뭔지 어려우니 자막 추출이 더 적당해 보여요. 오디오트랙 근처의 느리게 빠르게도 마찬가지. 툴바의 설정 버튼은 메뉴의 설정이 있으니 없애도 됩니다."). RV-233.
- Decision: a film's right click says Extract subtitles (was Take out of film), Play slower, Play faster and Normal
  play speed (were Slower, Faster, Normal speed). The Settings tile (back on the Toolbar since 2026-10-18) leaves
  every profile: the title bar's gear and ☰ have Settings.
- Consequences: T364.

## 2026-11-07: D-290 The title bar: maximise on Shift+Enter, the name only shown, its icons; always on top to the Toolbar (RV-234)

- Status: Accepted (owner 2026-11-07: "타이틀바 우상단의 최대화 또는 창모드에 단축키 지정해 주세요"; "크기조절 아이콘은 대각선으로
  양방향 화살표가 있는, 윈도에서 창 드래그할 때 쓰는 그 아이콘이 더 낫겠어요"; "타이틀바의 전체 창 모드 아이콘이야말로 큰 사각형
  테두리 안에 왼쪽 아래에 작은 꽉찬 사각형을 그리는 아이콘을 쓰도록 하죠"; "타이틀바의 파일명을 눌러도 파일 관리자 모드로 들어가지
  않도록 합시다"; "항상 위 아이콘을 툴바의 설정 아이콘 있는 그룹에 보내요", asked and answered: out of the title bar). RV-234.
- Decision: `toggle_maximize` on `Shift+Enter` (beside `Alt+Enter`'s full screen; free in every context) does what
  the □ button does, and the button's tooltip names the key. The title bar's name is only drawn: a press there is the
  caption's (moves the window, a double press maximises), no longer the open-file screen (`O`, `Ctrl+O` and ☰ open
  it). Full screen takes E744 (a frame with a filled corner, the glyph resize had) and resize E740 (arrows out to two
  corners: the diagonal two-headed arrow; U+2921 was tried and Segoe MDL2 Assets has no glyph for it), wherever the
  resize icon is (the title bar, the Toolbar's grip, the small boxes, the lists). Always on top leaves the title
  bar's row for the Toolbar's last group (On top, E81E, lit while on), where Settings stood.
- Consequences: `test_ui_chrome`; T364. The owner also said the title bar's icons show no tooltip after a rest: on
  the VM 1.39.91 shows one 0.6 s after the pointer stops on each (gear, always on top, resize, maximise), so nothing
  was changed for it; asked when it does not.

## 2026-11-07: D-291 Sending in the title bar's menu (RV-235)

- Status: Accepted (owner 2026-11-07: "특정 폴더로 복사/이동 항목을 타이틀바 왼쪽 메인메뉴에 항목으로 넣어주세요."). RV-235.
- Decision: TMENU's own rows gain Copy to folder, Move to folder, Copy to another folder..., Move to another folder...
  after Print..., so they stand in the same place whatever is on screen (a row with no file to act on is grey).
- Consequences: T365.

## 2026-11-07: D-292 The wheel over F sizes the Floating Widget; the speed out of the menus (RV-236)

- Status: Accepted (owner 2026-11-07: "플로팅 위젯 왼쪽 버튼 위에서 휠을 돌리면 플로팅 버튼 크기가 변하게 해 주세요. 이 동작 중에는 현재 마우스 커서 위치에 왼쪽 버튼의 중앙이 오게 해 주세요. 동작 끝나면 화면 가장자리 바깥에 벗어나지 못하게 재조정됨."; "메인메뉴의 느리게 빠르게 보통속도는 여기에 불필요한 항목 같아요. 툴바에서 해결해야죠."). RV-236.
- Decision: the plain wheel over F steps `ui.widget_size` (as over R) and sets the anchor so F's centre is under the
  pointer; `boxes_place` skips the Toolbar's anchor until 0.8 s after the last notch, then takes its share, which
  brings it inside the window. D-204's file before or after on F goes (the picture's wheel does it). A film's
  context list loses Play slower / Play faster / Normal play speed; `media_speed_up` / `_down` become INTERNAL
  (`Ctrl+]` / `Ctrl+[` are the slide show's and a text's in their contexts; the film's keys are the speed tile's list).
- Consequences: T365.

## 2026-11-07: D-293 The volume's own group: a bar, typed percent, wheel; the sound output (RV-237)

- Status: Accepted (owner 2026-11-07: "툴바에서, 음량 조절 및 음소거 버튼 3개는 독립되어야 해요. 네비 그룹 바로 다음에 음량 버튼과 음소거 버튼, 출력 장치 선택을 넣은 그룹을 달고, 이걸 누르면 가로 슬라이드 팝업 막대가 현재 버튼 근처에 떠야 해요. ... 팝업 슬라이드 막대의 우측 또는 아래 끝에는 음량 퍼센트가 있어야 하고 이걸 누르면 텍스트로 직접 음량 퍼센트를 입력 가능해야 해요. 음량 버튼 위에서 휠을 돌리면 음량 조절이 바로 되어야 해요. 이때는 퍼센트만 버튼 근처에 텍스트로 바로 보여줘요. 음량 위에 호버링하면 현재 음량 퍼센트로 보여줘요. 출력 장치 선택 버튼을 누르면 어떤 장치에 출력할지 정할 수 있어요. 윈도 전체 설정을 바꾸게 하는게 기본이고, 만약 가능하다면 이 앱의 출력만 따로 다른 장치에 보낼 수 있으면 좋겠네요."; asked: the output list in two groups, the video, music and picture
  Toolbars, a horizontal bar — all three as recommended). RV-237.
- Decision: Volume, Mute and Output follow the going group in those three Toolbars; Vol - / Vol + leave the
  Toolbars. The bar is drawn by the viewer from `rubraview_volpop_*` (core, tested on the host). `audio.volume` steps
  by 1 (a typed 42 had been held at 40). Windows' default for every app is set through IPolicyConfig — the interface
  Windows' own sound settings use, not in the SDK, stable from Windows 7 to 11 — on the console, multimedia and
  communications roles. This app's own device is `audio.output_device` (hidden, an endpoint id): each WASAPI output
  opens it when it is there and active, else the default; a generation counter makes playing outputs reopen at
  once on a new choice; an output following the default checks it once a second and moves. The FFmpeg child gets
  the choice through the environment it inherits (`RUBRAVIEW_AUDIO_DEVICE`, set by `use_device`), so the media host's
  messages are unchanged; a film already playing through FFmpeg keeps its device until reopened.
- Consequences: `test_ui_slidepop`, `test_boxes_doc`, `test_settings_doc`; T365. Not measured: two devices (the VM
  has only its remote-audio endpoint), the every-app switch.

## 2026-11-07: D-294 Typed names and texts in a card (RV-238)

- Status: Accepted (owner 2026-11-07: "뭔가 파일이름이나 텍스트를 입력받을 때 모양이 조금 성의가 없어요. 잘 다듬어진 팝업창을 띄우거나 해서 좀 다듬어 주세요."). RV-238.
- Decision: one look for every typed name or text but the open-file screen's address bar and filter (they are its
  path bar's) and Compress (its own window): the window dimmed, a card with a shadow, a bold title, the keys on a line
  under it, the field (dark, accent edge, text from the left) and the buttons along the foot at the right, OK first in
  the accent. The labels that floated over the field (target, password, Find, the playlist filter, extensions) are
  the card's title and line now. Find and the playlist's filter are not dimmed and sit near the top. A press outside
  a dimmed card is spent, as a dialog's.
- Consequences: T366.

## 2026-11-07: D-295 Archive names in the machine's code page everywhere (RV-239)

- Status: Accepted (owner 2026-11-07: "압축파일을 윈도 탐색기에서 클릭해서 루브라뷰에서 열면 파일 이름이 깨져보여요. 여기에 뭔가 잘못된 메모리 참조 같은 에러가 있을 듯하니 잘 확인바랍닌다."). RV-239.
- Decision: the garbled names were not a dangling reference. A ZIP whose names are stored in CP949 without the
  Unicode flag was read by FultaArc in ZIP's default CP437; only the book's page names were read again in the
  machine's code page (`ps_display_name`), so the open-file screen's archive tree — what Explorer's click opens —
  and every extraction wrote CP437 mojibake. FultaArc's `auto_codepage` option now carries the machine's code page
  (`GetACP` mapped to FultaArc's) into every open, so one reading serves the tree, the book, extraction and edits.
  An LHA archive (FultaArc's default CP932) is read in the machine's code page too; a reader's Shift+N choice still
  wins.
- Consequences: `test_archive_job`; T367.

## 2026-11-07: D-296 Extracting asks where, and offers the folder after (RV-240)

- Status: Accepted (owner 2026-11-07: "그리고 압축 풀기 버튼을 누르면 바로 그 압축 파일이 풀리는데 원래 이런 동작이면 안됩니다. 어디 저장할지 묻고, 저장하고 나면 그 폴더를 열거나, 외부 윈도 기본 탐색기에서 그 폴더를 열거나 하는 동작이 있어야 겠지요."). RV-240.
- Decision: the open-file screen's Extract and Extract to... ask into which folder in the RV-238 card (the archive's
  folder offered, Browse... for Windows' folder dialog, a new folder made); the context list's two that name the
  place (a folder of its name, here) stay at once. Any extraction that wrote files ends in a card: Open it here
  (Enter), Show in Explorer, Close (Esc).
- Consequences: T367.

## 2026-11-07: D-297 The title bar without Settings and Hide; the menus without fit, real size and turning (RV-241)

- Status: Accepted (owner 2026-11-07: "타이틀바에 플로팅 박스 숨기기랑 설정 아이콘 없애주세요."; "메인메뉴에 창에 맞춤 회전 반대로회전 실제크기 항목 없애주세요. 이건 툴바에서 해야 할 일입니다."; "R키가 현재 회전인데, Shift+R은 반시계 회전으로 해 주세요. R은 시계방향으로."). RV-241.
- Decision: the title bar keeps P, resize, full screen and Windows' three; Settings stays in ☰ and on `Ctrl+,`, Hide
  on the Toolbar and `H`. The context lists drop Fit to window, Real size, Rotate and Rotate back. `R` / `Shift+R`
  were already clockwise / counterclockwise (measured on the VM in 1.39.92), so the keys are unchanged.
- Consequences: `test_ui_chrome`; T367.

## 2026-11-07: D-298 The Toolbar fits its window (RV-243)

- Status: Accepted (owner 2026-11-07: "툴바의 가로폭은 창 가로크기를 넘지 못하게 하고, 그거에 맞춰서 그리는 방식 재조정되게 해 줘요."; "창 크기가 변하면 툴바 크기랑 가로폭이랑 그에 맞춰 세로폭도 변하게요"). RV-243.
- Decision: the fit lives in `rubraview_box_metrics`, which every layout, hit test and drawing of the Toolbar goes
  through, so they agree: fewer buttons a row until the strip is no wider than the window, then, while it is taller
  than the window, buttons 10 % smaller (to 55 %). Nothing the reader set is changed; the fit is worked out again
  from it each time.
- Consequences: `test_ui_box`.

## 2026-11-07: D-299 The keyboard narrower, its dots to click (RV-244)

- Status: Accepted (owner 2026-11-07: "키 배치 보기에서 각 색깔의 원 크기를 좀 더 크게 키워서 클릭할 수 있게 해 줘요. 키보드 배치에서 키패드랑 이동키 등은 메인 키보드 영역 아래로 배치해서 더 좁은 폭에서 스크롤하며 볼 수 있게 해줘요. 대신 키보드 버튼 크기를 조금만 늘리죠."). RV-244.
- Decision: the keyboard's caps keep their names and shapes; the editing keys, arrows and pad move under the main
  block (15 × 12.5 units, the Keys page's rows 33 for it); a unit is at most 2.3 rows; dots 0.2 of a unit; a click
  within a dot (its radius and a little more) lists only that kind.
- Consequences: `test_keyboard`.

## 2026-11-07: D-300 Esc minimises and mutes; Ctrl+Q quits (RV-245)

- Status: Accepted (owner 2026-11-07: "그리고 ESC 대신에 Ctrl+Q로 종료하게 해 줘요. ESC는 그냥 최소화+Mute 까지만 합시다."; "최소화+mute(즉각적으로 반응하게) 기능도 따로 넣어야 되겠네요. 이건 그냥 단축키하고 기능만 넣읍시다."; "버튼이나 메뉴는 불필요함."). RV-245.
- Decision: Esc's closing what is open first stays (it was `quit`'s); its last step is now the mute and the minimise,
  the mute applied to the audio session before the setting is stored, so the sound stops before the window moves.
  `quit` on `Ctrl+Q` (free in every context). A keymap.ini still holding `quit = Escape` takes the new keys.
- Consequences: `test_default_keymap`, `test_keymap`.

## 2026-11-07: D-301 ☰ without Full screen and the title bar's pin; Quit last; keys shown (RV-246)

- Status: Accepted (owner 2026-11-07: "메인메뉴에서 전체화면 끔이랑 제목표시줄고정 끔은 없애고 대신 맨 마지막에 종료 항목 넣어줘요. 그리고 각 항목 옆에 작은 글씨로 단축키 넣어줘요."). RV-246.
- Decision: the pin row leaves TMENU (the P button stays), Full screen leaves the film's context list (the title bar's
  button, `F`, `Alt+Enter`), Quit is appended last; each row draws its first key at the right in 72 % of the row's size.
- Consequences: `test_boxes_doc`.

## 2026-11-07: D-302 The web site on GitHub Pages (RV-242)

- Status: Accepted (owner 2026-11-07: "그리고 rubraview 에도 깃허브 페이지스 페이지 만들자. 그리고 여기에 제대로 된, 스크린샷 가득하고 각 기능에 각 이미지 추가해서 자세한 안내 소개 홍보 페이지를 만들어 줘요. https://rubidus-api.github.io/rubraview/ko 랑 en 으로. 영어판 한국어판."). RV-242.
- Decision: GitHub Pages from main:/docs, as the workspace's other projects do; `docs/en/` and `docs/ko/` generated by
  one script from one set of words, the screenshots WebP (2 MB for 44). The shots are the program's windows alone
  (`PrintWindow` composited), taken in a portable copy under a neutral folder, so no desktop, no activation notice and
  no user's path shows; the samples are made by a program. No version is written into the pages (release.sh would
  have to rewrite them); the download links name the latest release. The public `.gitignore` allows `docs/index.html`,
  `docs/en/`, `docs/ko/`, `docs/assets/`.
- Consequences: the site appears once main is pushed and Pages is set to main:/docs; rubidus-api.github.io's entry for
  Rubraview can then point its title at it (that site's own change).

## D-303: A File From Explorer Opens A Window Of Its Own (RV-247)

- Date: 2026-11-07
- Context: the owner: "파일 탐색기에서 파일을 열면 항상 새 창에서 루브라뷰가 관련 파일을 열게 해 주세요." Asked, the owner chose "기본값을 새 창으로" (keep the setting, off as it comes, settings saved on turned to a new window once) and kept the right-click actions as they are.
- Decision: the setting is `general.reuse_window` ("Reuse the open window"), off as it comes; it replaces `general.single_instance` (on since D-100), which is no longer read, so a file that saved it on opens new windows as well. Explorer's right-click Rubraview actions still go to the open window; `--new-instance` and "Open in a new window" make a new one.
- Consequences: each double-click in Explorer is a window; who wants one window turns Reuse the open window on in General. The old key stays in old files unread.

## D-304: The Open-File Screen Is The Window's Own Screen (RV-251)

- Date: 2026-11-07
- Context: the owner: "파일 열기 모드에서는 배경에 반투명으로 보이지 않게 해줘요. 무엇보다 근본적으로, 파일 열기 모드는 다른 윈도우 위에 깔린게 아니라 윈도에 직접적으로 들어가 있는 메인 윈도우 혹은 가장 베이스 레이어 중의 하나로 취급되게 해 줘요." The screen was drawn over the page at 94 % and a key it did not take went on to the page's own (PgDn turned the page, Delete recycled the picture behind it).
- Decision: while it is open the page is not drawn and the ground is opaque; a key it does not take resolves only in the common context and, of the file context, open_picker, open_folder and open_recent_list (`rubraview_keymap_resolve_picker`). A film or a song behind keeps playing; Esc still goes back to it.
- Consequences: the file keys (Delete, F2/Ctrl+M, copy and move to folders ...) do nothing there until the screen gets its own; its right-click menu and buttons do that work.

## D-305: The Compress Window Flows In Its Width; Its Split A Size Typed (RV-248)

- Date: 2026-11-07
- Context: the owner: "그리고 탐색기에서 파일 선택하고 루브라뷰에서 압축 을 하면 압축 창이 가로가 좁은 윈도우에서는 좌우가 잘리는데, 이 압축 팝업창을 공간 효율적으로 그리고 좌우 폭에 상관없이 잘 레이아웃이 변할 수 있도록 디자인해서 처리해 주세요. html에서 inline 요소들 처리하듯이 가로가 좁으면 다음 줄로 밀리게요. 그리고 분할은 1000000 10,000,000 10G 5m 4k 7Kb 이런 식으로 대소문자 상관 없이, kmgtp 접두사 사용해서, 중간 쉼표는 무시해서 용량 텍스트로 입력할 수 있게 해 주세요."
- Decision: the rows are laid out for the width there is (`pack_window_pass`, measured first and then drawn): a row's chips and field flow as inline words (`rubraview_flow_inline`), the row's name beside them from 470 px inside and on its own line over them below, the notes wrapped; the window and the line over the name box are never wider than the viewer's window, that line's words shrinking to 10 pt before they are cut. Split is a field (Tab's fourth stop) read by `rubraview_pack_split_parse`: K, M, G, T, P count by 1024, as the chips did (10 MB was 10 MiB) and as 7-Zip's sizes do; a decimal point is allowed; B or iB after is ignored. Under 64K (FultaArc's least part) Enter says so and goes back to the field rather than making it larger unasked. The setting `archive.pack_split` (a chip's place) becomes `archive.pack_split_bytes`; an old choice is not carried over.
- Consequences: the split chips are shortcuts: 4 GB writes 4095M (FAT32's largest file), so a typed 4G (4096M) lights none.

## D-306: The Keys Page's Dots As A W (RV-252)

- Date: 2026-11-07
- Context: the owner: "키 배치 보기에서 꼭 하단에 색깔 점이 한줄 가로로 있을 필요는 없다. 반투명 좀 더 큰 원으로 3, 2 모양으로 w 모양으로 원을 배치하자. 그래서 마우스로 호버링하기 편하게 하자." RV-244's dots were 0.2 unit in one line along the key's foot.
- Decision: 0.24 unit circles at 63 % opacity in the key's lower half: alone (red), Ctrl (blue) and two or more (purple) on the top line 0.3 unit apart, Shift (yellow) and Alt (green) between them 0.19 unit lower, the W's order left to right; none overlaps another. Under the pointer one is drawn full with a white ring; the nearest within 1.2 radii is the one hovered and clicked. The geometry is in core (`rubraview_keyboard_dot_place`, `rubraview_keyboard_dot_at`) so the drawing and the click share it.
- Consequences: each kind keeps its place on every key, as before; only the places changed.

## D-307: Texts Bring Texts; Playlists A File Type Of Ours, Asked About In The Open-File Screen (RV-253..RV-255)

- Date: 2026-11-08
- Context: the owner: "기본적으로 파일을 새로 열 때, 그 재생목록에는 같은 유형의 타입(이미지면 이미지, 동영상이면 동영상)인 파일들만 같은 폴더 내에 있는 것들로 자동으로 재생목록이 만들어지게 하자. 그 예외는 압축파일(그냥 파일을 열음), 재생목록(재생목록을 열음)으로 하자. 그리고 재생목록도 파일 열기 연결 되게 해놨지요?" and "자체 탐색기에서 재생목록 파일을 열려고 하면, 텍스트 에디터로 열기 / 현재 재생목록에 추가하기 / 이 재생목록으로 교체 이렇게 선택하도록 하자." A file's own kind was already what it brought (D-201, `files.same_kind` on as it comes) for pictures, films and music; a text brought everything. Playlists opened as their list but were no file type of ours.
- Decision: a text is kind 4 for `rubraview_folder_show_for` and brings `TEXT_FILTER`'s files. `RUBRAVIEW_SHELL_PLAYLISTS` (`m3u8;m3u;pls;rvlist`) joins the file types, on as they come, in the installer's list and the Store package (`Rubraview.Playlist`, the music icon), with Open and Open in a new window; who registered before gets them by registering again (Settings › Explorer). In the open-file screen a playlist opens a card: Edit it as text (the type's Edit verb, Notepad when it has none), Add to the current list (its files after those being read; stations cannot be added), Open in place of the list (Enter); Esc leaves it. From Explorer a playlist still opens in place of the list, unasked.
- Consequences: the Explorer page has a Playlists section; the settings' extension words grew past 256 bytes, so their buffers are 512.

## D-308: Requests Wait While The Window Asks; A Log Of Each Window (RV-256)

- Date: 2026-11-08
- Context: the owner: "그리고 뭔가 모달이나 모달레스 박스가 떠있을 때 파일 탐색기 동작 등으로 현재 실행창에 파일이 들어오면 그대로 열리곤 하는데, 모달로 처리하는 창은 대체로 모달레스로 메인 프로세스의 흐름이 끊기지 않게 만들고 뭔가 다른 입력을 받고 있거나 할 때 이렇게 메인 쓰레드에 작업이 오면 잠시 스택 같은데 쌓이면서 보류하고 현재 작업 마무리 다음에 차근차근 처리할 수 있게 하자." "그리고 내부 로그 창도 있으면 좋겠어요. 동작의 로그들을 차근차근 저장하고, 필요하면 창으로 보여주고, 버튼 누르면 텍스트 파일로 저장할 수 있고. 이건 따로 저장하지는 않고 매 창(실행 인스턴스)마다 그때그때 저장만 합니다. 로그 크기 상한은 기본 1MB로 하되 필요하면 설정에서 조절할 수 있도록 하고, 이건 다른 메모리랑 별개로 힙에서 추가 할당받아서 따로 관리하게 합시다." Asked, the owner chose first in first out, leaving Windows' Print and Open dialogs as they are, and Ctrl+Shift+L with ☰ › Log. The plan: `docs/plans/active/2026-11-08-RV-256-held-requests-and-log.md`.
- Decision: `window_taking_input` names what holds requests (a typed box or card, ☰, a chooser, the volume typed, an archive being written; not the open-file screen alone, D-304). Explorer's and other launches' requests and drops go into `rubraview_heldq` (FIFO, heap, paths capped at 4 MB) and are acted on one a pass once the window is free; "N waiting" is said. The list's delete question becomes a card. `rubraview_log` is one heap ring of whole lines ("seconds kind text"), its size `general.log_limit_mb` (1 MB as it comes), resized at once with the newest kept; it logs start, opens, actions, the OSD's words, Explorer requests, drops, holds and releases, never a password. `logwin.c` shows it like the information window, with Save as text..., Copy all and Clear.
- Consequences: a card left open keeps requests waiting (said, and logged); the log's lines cost one formatted copy each. The log window has no scroll bar yet (the wheel, the arrows and the page keys scroll it).

## D-309: The Title Bar's Window Buttons Act On Release (RV-257)

- Date: 2026-11-08
- Context: the owner: "타이틀바의 X를 눌러 종료하면, 그 클릭이 그 밑의 화면에 전달되어 그 다음 앱까지 같이 닫힘. 이렇게 동작하는지 확인하고 처리 바람." X, minimise, maximise and full screen acted on the press: the window went (or moved) before the button was let go. On the VM (T370) neither a quick nor a 350 ms press of 1.39.96's X closed Notepad, another Rubraview or an Explorer window under it, so the window that closed for the owner was not found; the press-to-act design was the one way a release could reach another window. Then the owner: "타이틀바 X버튼으로 종료할 때 그 밑에 눌리는 문제는, 오른쪽 절반에서는 잘 안되고 왼쪽 절반으로 Win+left arrow 로 옮겼을 때 잘되는 것 같아요. 왼쪽 절반 창 2개 겹쳐서 놓고 위에 rubraview를 왼쪽 절반에 놓고 재현해 봐요." T371 did: Notepad, an Explorer window and the viewer each snapped to the left half (Win+Left), X (at 494,14) pressed for 80 and 350 ms: with 1.39.96 the Explorer window under it closed too, with the new build it stayed.
- Decision: those four buttons are armed by the press and carried out by the release over the same button, as Windows' own; the release is the window's (it holds the mouse from the press). The other title bar buttons act on the press as before (none of them takes the window away).
- Consequences: a press on X slid off before it is let go no longer closes the window.

## D-310: Copies And Moves As Items, Names Checked First, Clashes Asked Together (RV-258)

- Date: 2026-11-08
- Context: the owner: "압축파일 내에서 오건 어디서 오건 파일 관리자에서 동일한 이름의 파일이 있고 그걸 덮어씌우려 할 때, 그 파일은 일단 킵해놓고 일괄적으로 묻게 해 줘요. 그러니까 아예 처음에 한꺼번에 이름을 확인하는 절차를 제일 먼저 하고, 안겹치는 파일들을 복사 또는 이동하면서, 모달레스로 겹치는 파일 어떻게 할지 작업 큐에 쌓아가면서 사용자에게 묻고 처리하게 해요." and, for the design: "hgbinder 였나... 예전에 만들다 만 파일관리자가 있는데, 거기서 파일 처리 동작들 상당수를 많이 연구했었습니다. 파일 복사 및 이동 동작을 그쪽 프로젝트 동작방식 확인해서 참고하고 검토하여 우리 쪽의 동작과 구현을 다듬어 주세요." The plan `docs/plans/active/2026-11-08-RV-258-name-clashes-asked-together.md` took rubraview's own file manager begun before (`../rubraman`, its `spec-04-fs-safety.md`, `rubraman_fs_op.h`, its owner decisions Q1–Q6) as the model. Asked: a copy's same file — the user chooses to leave or recycle the source; a folder there — merged; `_2` everywhere; the window closed — the questions kept.
- Decision: `rubraview_fileop` (core) is the operation: items with states (pending, parked, done, skipped, failed, merged), every name checked by `prepare` before anything is done, a taken name parked with nothing at the destination touched, `step` carrying out the pending ones, answers putting parked ones back. A file is copied under `.rubraview-tmp-N-name` beside its destination and renamed in (never over a name); an overwrite is a swap (`replace`: the replaced one recycled); a move on one volume a rename, to another a copy compared byte for byte and flushed before the source is recycled; a copy onto itself is kept beside it; a folder into itself and a move into its own folder are nothing; links are not followed; a name taken after the check is asked. Every name kept beside another is `_2`, `_3`: `rubraview_archive_free_name` and its folder twin, `rubraview_filing_target` (it was `-1`, `-2`). The file system reaches the engine through `rubraview_fileop_fs_t`, so its rules are tested on one of memory.
- Consequences: Paste, classify's and the number folders, extracting and the batch's `--exists=number` name `_2` now. The app side (`filejob.c`, `pal_fileop_win32.c`): one worker steps the jobs, the main thread sees copies of the parked rows; Paste, Move to / Copy to and the baskets go through it, so a large copy no longer holds the window. The viewer's own Copy / Move to folder of the picture on screen still names `_2` without asking (one file, a key press). Still to come in RV-258: extracting from an archive through the same check.

## D-311: "name (2).ext" Everywhere; The Viewer's Copy And Move Through The Clash Check (RV-259)

- Date: 2026-11-08
- Context: the owner, after 1.39.97: "겹칠때 이름을 윈도 스타일로 (2) (3) ... (10) (11) 이렇게 하는게 더 좋아보여요" and "화면의 그림 하나를 \"폴더로 복사/이동\"하는 뷰어 자체 기능은 단일 파일·단축키 동작이라 묻지 않고 _2로 둡니다. 이것도 묻게 하려면 말씀해 주세요. <- 이것도 묻고 처리하게 해 주세요"
- Decision: `rubraview_fileop_suffix_name`, `rubraview_archive_free_name` and its folder twin, and `rubraview_filing_target` write " (n)" from 2 before the extension (a folder: at its end), as Windows does — it replaces D-310's `_2`. `filing_put_to` (Ctrl+Shift+C / Ctrl+Shift+M, the number keys' folders for the page on screen) starts a job with `filejob_start_viewer`: the page's file, or for a page inside an archive the page written to `%TEMP%\rubraview-page-…\name` and copied from there (removed when the job ends); a name there is asked in the clashes window; when the job ends the name it got is said, and a move that took the page's file away takes the page out of the list.
- Consequences: no `_2` name is made any more; files named `_2` by 1.39.97 stay as they are.

## D-312: Files Into The Archive The Open-File Screen Shows (RV-260)

- Date: 2026-11-08
- Context: the owner: "zip나 7z 같은 압축이 우리가 가능한 압축파일을 루브라뷰 탐색기에서 열고 그 안의 폴더를 보여주고 있을 때, 클립보드 붙이기나 드래그 앤 드롭으로 외부 파일이 들어가면 파일 추가 가능하게 해 주세요." Asked, the owner chose: a name already there asked in the clashes window (D-310's); a cut moves, a copy and a drop copy; RAR, ALZ, EGG and the like asked to become a ZIP or a 7z.
- Decision: `rubraview_arcedit_add_files` (core) writes an archive again with files from the disk added under their full names — each pulled through FultaArc's file source as it is written, never held whole — and the entries the overwritten ones were taken out in the same writing; it is converted and checked as the other edits are (every entry kept, every add with its size, nothing else). `rubraview_arcedit_entry_same` compares an entry with a file byte by byte as it is unpacked. `arcadd.c` (app) gathers the paths (folders walked), checks every name against the archive, writes the clear ones at once and parks the rest in the clashes window (`FJ_ARCADD` rows answered on the main thread), then writes the answered ones; each writing keeps the old archive as `.rvold` for Ctrl+Z, as D-89's edits do.
- Consequences: one writing into an archive at a time ("still being written" otherwise). A drop is a copy. Ctrl+Z brings back the archive before the last writing, not before the first.

## D-313: A Seek's Keyframe First, The Next Film Opened Ahead, A Film Read Into Memory (RV-261)

- Date: 2026-11-08
- Context: the owner: "동영상에서 다음 파일로 넘어갈 때랑 파일 내에서 이동할때 묘하게 버벅거리고 빨리 나오지가 않는데요, 이게 적절한 버퍼링이 되어야 하지 않을까요. 처음은 앞부분만 읽고 재생시작하면서 그 다음은 되는대로 계속 읽어서 끝까지 다 메모리에 채워야지요. 이건 아레나로 할당해서는 안되고 힙으로 할당받았다가 해제하는게 맞겠지요." Measured first (`RUBRAVIEW_MEDIA_LOG`, the VM, 1080p H.264, Media Foundation on the processor): a seek with keyframes 10 s apart took 0.9–1.3 s, of which the reader's move 0.01 s and the rest 155–230 pictures decoded and passed over; the next film 0.4–0.9 s with the window held (the open on the UI thread: the film before closed, the reader opened, its first picture), 1.5 s for a file not in Windows' cache. Asked, the owner chose: "둘 다 + 설정" (the keyframe shown at once and the exact frame after, and a setting for keyframe seeks on the arrows); the next film opened ahead "적절하게 안정적인 타이밍에", its head "속도를 빠르게 할 수 있는 유의미한 크기로"; the memory "설정+자동상한이지만, 일정 이상은 반드시 확보할 수 있어야 하고, 남은 메모리가 전체의 20% 이하가 되지 않게".
- Decision: the decoders mark the first picture short of a seek's target as a preview, which the viewer draws without moving the position or the clock; `rubraview_seek_mode_t` adds keyframe seeks (forward at or after, back before) for Left / Right and the long seeks when Settings › Video › Arrows seek to keyframes is on (off as it comes). At 3 s of steady playing the next page, a film, is opened on a thread (`film_ahead`), silent and paused, and taken when its page comes; a film left is closed on a thread. The film cache's stream (D-249) gains a memory layer for every film of 16 MB or more, local or not: blocks of 256 KB on the heap, filled by a thread of its own from the block played on, the budget `rubraview_filmbuf_budget` (Settings › Cache › Read into memory, up to: 2048 MB; never past 20 % free; never under 64 MB), the fill held back while 20 % or less is free; a film opened ahead fills its head (20 s of bitrate, 16–128 MB) until told all. The setting and the head flag cross to FFmpeg's child in the open request, the read limit in the wanted block.
- Consequences: on the VM the next film's first picture came 1–6 ms after the key (was 400–900 ms); a seek's keyframe 0.1–0.26 s after the key (the exact frame as before, decode-bound); keyframe seeks 0.2–0.5 s; a 143 MB film in memory in 3–8 s, given back on close. Memory: a film and the next one's commit (about 290 MB more for two 145 MB films). The exact seek is still the decode's time; only a graphics card or keyframe seeks shorten it. The ahead film costs a decoder and its frames while it waits.

## D-314: The UCRT Toolchain, Its Threads Linked In (owner, 2026-11-08)

- Date: 2026-11-08
- Context: the build host's `x86_64-w64-mingw32-gcc` was gone, `x86_64-w64-mingw32ucrt-gcc` (GCC 14, posix threads) in its place. Asked, the owner: "어느 쪽이 더 좋은지 판단해서 진행해 줘요. 하지만 나는 ucrt 의존 빌드가 더 바람직해 보이는데 어떤가요?" The released 1.39.98 already imported the UCRT (`api-ms-win-crt-*`), so the runtime does not change; the new compiler alone made the program need `libwinpthread-1.dll`.
- Decision: the Makefile names its tools by `MINGW_PREFIX` (`x86_64-w64-mingw32ucrt-` as it comes); the executable links `-static` (libgcc and winpthread inside, Windows' DLLs as before), and `make win64` fails when it imports any `lib*.dll`; `scripts/package.sh` lists imports with the same prefix's objdump.
- Consequences: the executable's imports are 1.39.98's to the letter. Windows 7 SP1 needs the UCRT update (KB2999226), as it already did.

## D-315: The Main Window Drawn Only When Something Changed, After An Input Too (RV-262)

- Date: 2026-11-08
- Context: RV-166 (D-199) found that a picture at rest costs nothing once settled, but in the 3 s after an input (`IDLE_REDRAW_GRACE`) every pass drew, whether anything changed or not; three ways were left for the owner. The owner: "화면 다시 그리기는 바뀐 것이 있을때만 다시 그리기로 하고" (B).
- Decision: in the grace the main window draws on the pass of an input and the one after it, and otherwise only when the scene's summary changed, something moves by itself (`others_moving`, a transition) or a film picture is new. The summary gains what lit or moved only because every pass drew: the pointer's place, a caret's blink phase while a box takes text, the widget's size shown after the wheel, a menu's armed "Delete?", a transition running.
- Consequences: a change the summary does not name still shows, because the input's own pass draws; a change that comes later from a timer and is not named shows at the next ten-second frame — the risk B carries, watched with T362 (a frame seconds late), still in Later. On the VM five Shift taps cost 0 ms of CPU against 16 ms (the clock's resolution is 15.6 ms, so the measure is coarse).

## D-316: The File Keys On The Open-File Screen's Own Picks (RV-263)

- Date: 2026-11-08
- Context: since D-304 (RV-251) the open-file screen let no key reach the picture behind it, so Delete, rename and copy / move to a folder did nothing there (BACKLOGS, the D-304 follow-up); the owner: "나머지도 다 계속 진행 바랍니다".
- Decision: `rubraview_keymap_resolve_picker` also lets through delete_file, rename_file, copy_to_folder and move_to_folder; `picker_file_key` turns them on the screen's picks, or on the tile with the focus (picked for it): Delete as the Recycle button, pressed twice; rename the rename box; copy / move as their buttons (a number folder, or 0 and the folder box).
- Consequences: the keys follow keymap.ini's rebinding; nothing acts behind the screen still. Delete asks "press Recycle again", in the button's words.

## D-317: Extracting Through The Clash Check (RV-258's Last Step)

- Date: 2026-11-08
- Context: the RV-258 plan (D-310), step 4: "Extracting into a folder lists the entries first and goes through the same check. The clashes are asked in the same window."
- Decision: the extraction parks an entry whose name is taken (`RUBRAVIEW_EXISTS_PARK`) and writes the rest; the parked entries are rows of the clashes window; the answered ones of an archive and folder are written out again by a rule each (`rules`): overwrite (the one there recycled first), keep both, only the same ones (`RUBRAVIEW_EXISTS_SAME`: written aside, compared, the same left), skip.
- Consequences: an extraction no longer numbers a taken name unasked; "Extract into a folder of its name" still makes a new folder when that one is there (nothing to ask). The rows wait while the window is closed and come back with Ctrl+Shift+K, as the copies' do. Seen on the VM: a ZIP's time shown 9 h off in the window (BACKLOGS).

## D-318: The Log Window Scrolled And Marked As The Information Window (RV-264)

- Date: 2026-11-08
- Context: the D-308 follow-up in BACKLOGS: "The log window's scroll bar (RV-170's), and marking part of it to copy as the information window does."
- Decision: the log window takes RV-170's scroll bar (`RVSB_LOG`) and the grid marking of the information window: a drag marks, Ctrl+C copies the marked cells or everything, Ctrl+A marks all.
- Consequences: the Copy all button keeps copying everything; marking stops the window following the newest line until End or the foot is reached again.

## D-319: An Archive's DOS Time Read In The Machine's Zone (FultaArc Asked For The Mark)

- Date: 2026-11-09
- Context: BACKLOGS (seen 2026-11-08, T379): the clashes window showed a ZIP entry 9 h later than the file it was made from (a ZIP by PowerShell's `Compress-Archive`, DOS times only). FultaArc's `fulta_arc_entry_t.mtime` is UTC, or the archive's local wall clock counted as if UTC when the format stores local time (ZIP's DOS field without its UTC field `0x5455`, ALZ, RAR 4, EGG, LHA), and the entry does not say which. Rubraview took every value as UTC: the window showed such a time shifted by the zone (+9 h in Korea) and an extraction set the written file's time shifted the same way. Treating every ZIP as local would move the ZIPs that carry `0x5455` (Info-ZIP, FultaArc's own) the other way. FultaArc's writer also puts the UTC value into the DOS field, so a ZIP it writes would show the reverse shift in a reader of DOS times only (read from the code, not seen), and its reader skips NTFS's exact times (`0x000a`, 7-Zip's).
- Decision: a DOS time is the machine's local wall clock, read as Windows reads it (`TzSpecificLocalTimeToSystemTime`; the zone's rule for summer time). Rubraview asks FultaArc for a per-entry mark (`FULTA_ARC_ENTRY_MTIME_LOCAL`), NTFS times read and DOS fields written in local time (`docs/messages/20261109-0331-fultaarc-dos-time.md`, private). Rubraview's side is ready: `rubraview_pal_local_civil_to_utc` (PAL, both platforms) and `entry_seconds` in `archive_job.c` for the three places that took an entry's time (the archive's index, a parked entry, the written file), the mark tested with `#ifdef` until the next FultaArc snapshot.
- Consequences: nothing a user sees changes until FultaArc gives the mark and is vendored again; then the clashes window and extracted files show the time the file had. `test_pal_fs` (T380) checks the conversion in two zones, summer and winter.
## D-320: proven_c_lib v0.112.4 And FultaArc's Local Times Vendored; DOS Times Read As They Were

- Date: 2026-11-10
- Context: FultaArc answered D-319 (its D-040, commit `8f35f5c`, recorded in `f41b3a0`); the owner: "PROVEN_C_LIB 재벤더링하고 풀터아크도 재벤더링해서 처리 바랍니다". FultaArc's note: `FULTA_ARC_ENTRY_MTIME_LOCAL` (0x0400) and the write options `dos_time` / `dos_utc_offset` (0 = the DOS field in local time); memory from `fulta_arc_extract_alloc` is freed with `fulta_arc_free` (its D-038); RAR 2-4, CAB and ARJ give no entry time, so D-319's "RAR 4" is RAR 1.5 only.
- Decision: `vendor/proven` is v0.112.4 (`f4002aca`, `include src platform` as before; `net/`, where v0.111 moved the network code, not taken: Rubraview uses none), `vendor/fultaarc` is `f41b3a0`, both unmodified. `entry_seconds` uses the mark without `#ifdef`. Rubraview's write options are designated initialisers, so every ZIP it writes or edits takes `FULTA_ARC_DOS_TIME_LOCAL`. Rubraview never calls `fulta_arc_extract_alloc`. The root notices name LZMA SDK 26.05, as FultaArc's own do since D-265 (they said 24.08).
- Consequences: a ZIP with DOS times only (PowerShell's `Compress-Archive`, Explorer's), an ALZ, EGG, RAR 1.5 or LHA 0/1 entry shows in the clashes window and extracts with the time its file had; a ZIP Rubraview writes shows its files' times in a reader of the DOS field alone. FultaArc writes the DOS field with the machine's offset now while Rubraview reads one with the zone's rule for that date (as Windows does): in a zone with summer time an entry from the other season reads an hour off, as in Explorer; Korea has none. `test_archive_job` (T381); on the VM not yet.
## D-321: Edit Turns And Mirrors As Steps, Shows The Picture As It Saves, And Says What A Button Adds (RV-265)

- Date: 2026-11-10
- Context: the owner, 2026-11-10: Edit lacks rotate and mirror; a 2000 x 2000 picture resized to 200 x 200 looks coarser on screen than the file saved; then "효과 목록에 추가되는 버튼의 경우에는 추가: (효과설명) 이렇게 텍스트를 구성해서, 확실하게 추가됨을 알려주세요 ... 좌우 반전 시라던가 여러 상황에서 화면에 보이는게 이상하게 보여요"; plan RV-265 accepted as recommended ("추천대로": fixed turns only, the resize preview first, the input card in a later release). Found: the preview replays the steps on a copy at the screen's scale and made a resize `size x scale` pixels (`edit.c`), so a reduction was shown from fewer pixels than it saves; and Edit draws its preview, selection and crop in the picture's own pixels while the page under it kept the view's turn or mirror (`page_screen_rect` read a mirrored page's width as negative and drew no preview; a quarter turn put it on its side), and saving ignores the view's turn.
- Decision: (1) a resize in the preview makes the size asked whenever the copy holds that many pixels, the copy's scale only past it, and the steps after it go on at the new scale. (2) `RUBRAVIEW_STEP_ROTATE` (`effect` quarter turns clockwise, 1-3) and `RUBRAVIEW_STEP_FLIP` (0 left to right, 1 upside down), whole picture, through `rubraview_pixbuf_orient`; `[steps]` writes `kind = rotate` / `turns`, `kind = flip` / `axis` (1.39.99 and older refuse such a file, as any kind they have not). The Edit panel's crop rows gain five Add buttons; the view's turn and mirror keys, refused in Edit until now, add these steps there. (3) While Edit is open the view's orientation is set aside (`view_orientation()`, read wherever `app->orientation` was but in the turn keys), the layout made again once when Edit opens or closes, a line said; it comes back on close. (4) Every Edit button that adds a step reads "Add: <what>": the adjustments in force, the effect, the plug-in, the G'MIC or FFmpeg filter, crop, resize with its size, automatic colour, each turn.
- Consequences: what Edit shows is what it saves. `test_edit` (T383). The modeless input card (plan steps 3-4) is the next release.

## D-322: An Edit Copy Over A Name Already There Is Numbered With "_2", "_3" (RV-266)

- Date: 2026-11-10
- Context: the owner, 2026-11-10: "img1.jpg를 다시 편집하고 사본 저장을 선택하면, img1_edit.jpg가 이미 있기 때문에 작업이 되지 않아요. 이럴 때 이미 파일이 있습니다. 라고 알려주고 img1_edit_2.jpg 식으로 이름을 변경하면 좋겠어요 ... 빈 숫자가 나올 때까지". Found: `panel_write_current` (`pagesave.c`) always named the copy `{name}_edit.{ext}` and the save refused a name that was there. The copies of Apply to the list's pictures were numbered `name_edit (2).ext` by D-311's rule, and such a copy no longer matched `*_edit`, so it was taken for an original.
- Decision: Edit's copies take the first free of `name_edit.ext`, `name_edit_2.ext`, `_3` ... (`rubraview_filing_target_underscore`, the same walk as `rubraview_filing_target` with `_N` for ` (N)`), Save a copy saying "img1_edit.jpg is already there: saving the copy as img1_edit_2.jpg"; Apply to the list's copies the same. `edit_is_copy_name` takes a stem matching the copies' pattern with `_digits` after it as a copy too. Every other name kept beside another stays D-311's `name (2).ext`.
- Consequences: a second Save a copy no longer fails. `test_filemanage` (T386).

## D-323: Every Typed Value In One Modeless Card, Moved And Sized Inside Its Window (RV-265)

- Date: 2026-11-10
- Context: the owner, 2026-11-10: "크기 설정하는 버튼 누르면, 확인 또는 취소가 버튼이 있어야 하는데 그게 보이지 않아요. 그리고 입력창이 위치가 이동 가능해야 하고 창 내부에 온전히 다 표시되어야 하는데 그렇지 않아요 ... 모든 어떤 입력창들이 공통 위젯을 쓰게 하고, 그 위젯은 윈도 내부에서 이동과 크기조절, 확인과 취소가 가능한 그런 공통 루틴으로 돌아가게 해 줘요. 물론 모달레스여야 해요"; plan RV-265 steps 3-5, accepted as recommended (the window usable under the card, the card naming its file; the open-file screen's path bar and filter and Compress left out). Found: D-294's card was placed by fixed rules, dimmed the window and spent a press outside it (`rename_card_modal`); Edit's size and area box was a plain box with an X and no OK or Cancel.
- Decision: `rubraview_card_t` in core (`ui_card.h`: geometry and focus only; the text stays the host's) with `test_ui_card`; the text box and Edit's numbers box each a card drawn by one routine (`draw_card_frame`, `draw_card_buttons`) in the window that asks. Moved by its title, sized by its edges and corner within its content's floor and the window, fitted each time it is drawn; no dimming; a press outside gives the window the keys, a press on it takes them back; `Esc` with the window holding the keys closes the card. Places kept per kind in `layout.ini` `[cards]` as shares of the window. A plain rename keeps its file (`card_for`) and renames it at OK whatever is on screen; the cards bound to what is on screen (an archive's page, a name in the open-file screen, Change extensions, Copy / Move to) close with a line when the window moves on; the others need nothing (their work was captured when they opened: an extraction's archive, a password's file). Edit's numbers box gets OK and Cancel; Cancel puts a crop's selection back. D-308's hold stays on `rename_active`: a request from Explorer waits while any card is open.
- Consequences: `test_ui_card` (T385); VM T387. Not yet in a card, left for a later item (BACKLOGS RV-267): the A-B repeat box, the volume typed and the slide delay typed.

## D-324: A Long Job's Progress In A Card Of The Main Window (RV-268)

- Date: 2026-11-10
- Context: the owner, 2026-11-10: "진행할 때 메인 창 안에 진행정도를 표시해주는 카드 창 만들면 좋을 것 같아요. 예를 들어 파일 탐색기에서 압축 풀기를 선택해서 루브라뷰가 실행되었을 떄 지금은 위에 메시지로만 뜨는데, 사실 이게 보기 좋은 모습은 아니에요 ... 용량기준 진행률이나 진행숫자(파일기준) 그리고 예상 남은시간 같은 것도 보여주고요". Found: archive work, an archive's rewrite and the copy / move jobs said their progress as an OSD line each pass (a percent, or "files: N of M done"); the extraction counted bytes and the files written, not the files in all; the compression its bytes only.
- Decision: one card for whichever of them runs (`progress_view_t`, `progress_show` / `progress_end`, `draw_progress_card`), drawn by the input card's routine (D-323) and moved like it, with the bytes and percent, the file of how many, the time left (`rubraview_progress_t` in core, tested) and Stop where Esc stops the job. The extraction gains `files_total` / `files_at`, the compression `files_total` / `files_done` (a file counted once, on the read that reaches its end). The copy / move jobs keep counting files only; bytes there are a later item.
- Consequences: `test_progress` (T390), `test_archive_job` (T391), VM T392. The OSD progress lines and their translations go.

## D-325: FultaArc v0.1.0 Vendored

- Date: 2026-11-10
- Context: the owner, 2026-11-10: "fultaarc 의 재벤더링 요청합니다". FultaArc tagged `v0.1.0` (`24cd434`) after its security review (its D-041): double frees and a heap over-read fixed, header injection and unsafe names refused, one memory budget, exclusive random temporaries, first-use tables built once across threads, CBMC proofs; the API unchanged, one header added (`src/core/fa_once.h`), no source file added, its notices unchanged.
- Decision: `vendor/fultaarc` taken whole again from `24cd434` (the same paths as D-320), unmodified; built on Rubraview's `vendor/proven` (v0.112.4) as before. FultaArc now reads a name's "a:" as a drive (Windows' "a:b" is drive-relative) and leaves it off: T-case 9 of `test_archive_job` expects `b_.txt` for `a:b?.txt` where it had `a_b_.txt`.
- Consequences: `test_archive_job`, `test_archives` and the gate pass on it; `vendor/fultaarc/VENDORED.md` names the snapshot.

## D-326: Copying And Moving Show Their Bytes In The Progress Card (RV-269)

- Date: 2026-11-10
- Context: the owner, 2026-11-10: "복사 이동도 용량 기준으로도 표시해 주세요". The copy / move jobs (D-310) counted their items only; D-324 showed them in the card by files.
- Decision: `rubraview_fileop_bytes` (core, tested) gives a job's bytes, in all and ended; the Windows fs copy takes, as its `ctx`, an `_Atomic uint64_t` its `CopyFileExW` progress routine keeps at the bytes of the file in hand (each job's own copy of the fs struct carries its counter); `filejob` publishes the jobs' bytes under its lock and the main thread adds the counters in flight. The card shows the bytes and percent, the files of how many, the time left and the speed, as for an extraction.
- Consequences: `test_fileop` (T393). Not seen on the VM: its disk copied 2.8 GB in about a second, before a pass drew the card.

## D-327: The A-B Repeat, The Volume And The Slide Show's Delay In The Input Card (RV-267)

- Date: 2026-11-11
- Context: RV-265's rest (owner, 2026-11-10: "모든 어떤 입력창들이 공통 위젯을 쓰게"): D-323 left the A-B repeat box (a fixed box with an X), and the volume bar's and the slide show popup's number fields, typed in place.
- Decision: the A-B box becomes a card of the size card's kind (moved, sized, kept, OK and Cancel, modeless; Esc with the window holding the keys closes it); the volume's percent and the delay, pressed, open the text card with the number chosen, kept by OK or Enter, a bad one said and the card left open. The in-place typing (`volpop_typing`, `slidepop_typing` and their buffers) goes.
- Consequences: VM 2026-11-11: the A-B card moved, A = now and B = now, OK repeating 43.360 - 45.760 s; the volume card from the bar's field, 40 and Enter, the Toolbar saying vol 40%. The delay card not seen on the VM (the same path as the volume's).

## D-328: proven_c_lib v0.113.0 Vendored With proven_crypto; FultaArc Given sha2.h By The Build

- Date: 2026-11-11
- Context: proven_c_lib's session, on the owner's instruction to every project that vendors it: re-vendor to v0.113.0 (`bd93f44d`). That release moves SHA-2, HMAC, AES, AEAD, key exchange, signing, DER and X.509 to proven_crypto (`crypto/`) and DEFLATE, Zstandard and Brotli to proven_codec (`codec/`); SHA-256/384/512 leave `proven/hash.h` for `proven/sha2.h`. Its migration guide's step 1 over this tree: Rubraview's own sources use proven_base only; FultaArc v0.1.0 uses `proven_sha256` through `hash.h` alone; nothing uses codec or net. FultaArc upstream still vendors v0.112.3.
- Decision: `vendor/proven` is emptied and taken again from the tag with `crypto/` (`include src platform crypto LICENSE THIRD_PARTY_NOTICES.md`), not `codec/` or `net/`. `crypto/src` and `crypto/platform` are built into `build/libproven*.a` with `-Ivendor/proven/crypto/include -Ivendor/proven/crypto/platform` (`PROVEN_INCLUDES`). FultaArc stays unmodified: its C23 files are compiled with `-include proven/sha2.h` (`FULTA_SHA2`), as its LHA files already take `lhadec_shim.h`; the flag goes when FultaArc's own tree includes `sha2.h`. Rubraview's own `CFLAGS` gain nothing, so `proven.h` does not pull in `proven_crypto.h` there. The notices built in are regenerated (Brotli's dictionary path in proven's notices moved).
- Consequences: no behaviour of Rubraview changes (no algorithm or output changed upstream; the one behaviour change, `SSL_CERT_FILE` not taken when not UTF-8, is in the system trust store, which nothing here calls). Builds from clean on the host and for Windows; the gate's archive tests (ZIP and 7z with AES, which use SHA-256) pass on it. FultaArc's maintainer is told about the include through the owner (`docs/messages`).

## D-329: FultaArc 0dccf16 Vendored, Its Own sha2.h Taken; The Viewer's SHA-256 And CRC-32 Are proven's

- Date: 2026-11-11
- Context: the owner: "proven c lib 와 fultaarc 버젼 비교해서 새 버젼 있으면 벤더링하고 소스코드 다듬어 주세요. 그 다음에 릴리즈 바랍니다". proven_c_lib's newest is v0.113.0, already vendored (D-328). FultaArc has one commit past v0.1.0, `0dccf16` (untagged): proven v0.113.0 vendored, `src/core/internal.h` including `proven/sha2.h` (Rubraview's message of D-328), and a Zip64 end record with disk number 0xFFFFFFFF no longer wrapping the disk count and reading past the table (its D-043). Its working tree has uncommitted changes (`include/fulta/arc.h`), not taken. Rubraview kept its own SHA-256 (`plugin.c`, for a plug-in's identity) and CRC-32 (`keepinfo.c`, PNG chunks; a table built on first use without a guard) from before proven had them in reach.
- Decision: `vendor/fultaarc` is `0dccf16`, unmodified, the same paths as before; D-328's `-include proven/sha2.h` goes. `crypto/include` joins the viewer's include path (`CFLAGS`, the win64 line; not the menu DLL, which needs none). `rubraview_sha256` calls `proven_sha256`; a PNG chunk's CRC is `proven_crc32_update` over its type and data. Tests keep their own CRC and FIPS 180-4 digests as the independent reference.
- Consequences: the same bytes as before (test_plugin's FIPS 180-4 digests, test_keepinfo's PNG CRCs checked against the test's own CRC); 65 lines of hand-written hashing gone, and the CRC table no longer raced between threads. A Zip64 archive with a bad disk number is refused as corrupt instead of read out of bounds.

## D-330: A Film's Picture Adjusted On The Graphics Card, With An Upscaler

- Date: 2026-11-11
- Status: Accepted (owner 2026-11-11: plan `2026-11-11-RV-270-film-adjust.md` confirmed, "진행 바랍니다"; the upscaler in this step, "업스케일러까지 한번에"; E on a paused film as before, "정지 중엔 지금처럼"; the values kept; HDR included)
- Context: the owner: "동영상에 대해 색상 명도 채도 색온도 밝기곡선 같은 것 조절해서 볼 수 있게 해 주세요. 혹은 간단한 샤픈이나 블러, 해상도 업 같은 필터를 걸 수 있게 하던가요. 여기서는 이미지의 e와 마찬가지로 이펙트의 e가 적합해 보이네요. 아이콘도 동영상 모드에서 넣어 주고요." A film's frames arrive on the card (Media Foundation, D3D11VA) or in memory (FFmpeg's child) at up to 60 a second; Edit's CPU commit is far too slow for that, and Direct2D's effects have no C interface here (`pal_render_d2d.c`).
- Decision: `vgrade.h` holds fourteen values (exposure, brightness, contrast, saturation, temperature, tint, midtone gamma, the brightness curve's shadows, midtones and highlights, blur, sharpen and its radius, upscale), kept as hidden `[video] adjust_*` settings. They become an Edit session; Edit's own commit arithmetic, factored out (`rubraview_edit_tone_tables`: its 8-bit maps, then `rubraview_color_adjust_table`, which `rubraview_color_adjust` now also looks up), gives three tables and a saturation, and the Gaussian blur's kernel (`rubraview_filter_gaussian_kernel`, which the blur now builds with) the blur and unsharp weights; the card only looks up, mixes, multiplies and adds. `pal_vgrade_d3d11.c` compiles five pixel shaders at run time (tone, a separable blur, the unsharp mix, the upscale, its sharpening) on the renderer's device and runs them on the UI thread outside Direct2D's drawing. A frame with any of them on goes into a raw texture and is drawn adjusted into the page's (a film decoded in memory gets a card texture for it), so everything that reads the page reads the adjusted frame, and a paused film is graded again without decoding. The upscaler is this project's own, written from the published idea of edge-directed resampling and contrast-limited sharpening, not from anyone's code: a Lanczos-2 window stretched along the edge and narrowed across it, held inside the four nearest pixels, then each pixel pushed from its neighbours' mean by its headroom and never past them; it makes a picture of the size on screen before the frame is drawn, which the canvas draws 1:1. E on a playing film and the video Toolbar's Adjust tile (Segoe MDL2's palette) open the panel, a box of its own over the window; E paused stays Edit's frame.
- Consequences: an adjusted frame and the same values committed in Edit are byte for byte the same (T396); every value neutral costs nothing. A frame copied or saved, and Edit's frame, carry the adjustment, not the upscaler. HDR output grades sRGB-coded FP16 values, the highlights past the white scaled with it. The upscaler stands aside while Blend frames is on (a blended refresh draws the page's own texture: the two would alternate). The brightness curve is three sliders, not Edit's curve box (that box is bound to Edit's session). Costs a pass per frame or more (RK-13); a card that cannot run them is said once and the film shown as it is. Seen on the VM: T397. Found there: E on a paused film crashed 1.40.1 (`frame_take` opened the folder again inside the film's frame loop, closing the film the loop then took the frame from; and the folder, opened from a film, lists films, so the saved frame was never on screen for Edit); the saved frame is now opened as a file (`open_path`) after the loop.

## D-331: The Film's Adjustment On Shift+E; E Stays Edit

- Status: Accepted (owner 2026-11-11: "E를 기존의 동작으로 그대로 유지하고, 새로 생긴 필터 기능은 다른 단축키로 돌리고 싶어요. 적절하게 비어있는 단축키 찾아주세요")
- Context: D-330 gave a playing film's E to the Adjust film panel, E on a paused film editing its frame.
- Decision: `film_adjust` is bound to `Shift+E` in `[video]`, a chord bound nowhere before, beside E (Edit), Ctrl+E (quick export) and Ctrl+Shift+E (save the frame). E does what it did in 1.40.1: a playing film says to pause first, a paused one edits its frame. Still free in a film then: D, J, M, Q, U, W (a text's), Y.
- Consequences: `open_edit`'s words are "Adjust the picture" again; the panel closes by its X or Shift+E; `test_default_keymap` holds E as Edit and Shift+E as the adjustment in a film. A keymap.ini of before has no `film_adjust` row and takes the default.

## D-332: A Recycled Texture Starts From Nothing; The Adjustment's Refusal Is The Film's

- Status: Accepted (owner 2026-11-12: "릴리즈 후에 해야 할 것 진행 바랍니다": the D-330 follow-ups)
- Context: on the VM, under `hdr_output = always`, the film after an HLG film (both 480 x 270, FFmpeg) was drawn as vertical stripes in 1.40.1 and 1.40.2, and with the adjustment on it said the card could not run it, for the rest of the run. The media log showed the SDR film's page texture made by `rubraview_pal_texture_create_bgra` yet `fp16`: `rubraview_d2d_texture_wrap` takes a struct off the renderer's free list and set its fields one by one, `fp16` not among them, so the HLG page's struct came back FP16. `rubraview_pal_texture_upload_bgra` then wrote halves into a BGRA bitmap, and `rubraview_pal_render_vgrade` refused a source and target of different kinds.
- Decision: `rubraview_d2d_texture_wrap` zeroes the whole struct before filling it. `film_grade_refused` and `film_up_refused` are reset when a film's page texture is made: a refusal is said once for the film and tried again for the next. The media log (`RUBRAVIEW_MEDIA_LOG`) says the page texture's kind with `hdr_output`, hardware decoding and tone mapping, the first three frames of each film (on the card or in memory, stride), and why the adjustment was refused.
- Consequences: T398 on the VM: the SDR film after the HLG one whole, and graded; the HLG page FP16 with the adjustment drawn. Any field added to the texture later starts at zero on reuse.

## D-333: The Film Opened Ahead In Its Head's Room; The Memory Counts Per Film; The 30 s Condition

- Status: Accepted (owner 2026-11-12: "다음 진행 바랍니다": the D-313 follow-ups in BACKLOGS)
- Context: D-313 left three things open. A film opened ahead allocated its whole budget (2 GB as it comes) to fill a head of 16 to 128 MB; the Live row's "Film in memory" came from one pair of globals over both open films; and the film ahead waited only for 3 s of steady play, not for the plan's third condition, the film that plays held 30 s past where it plays.
- Decision: a film opened ahead gets room for `rubraview_filmbuf_ahead_budget` (the largest head, 128 MB, within its budget). When its page comes (`read_limit` to the end), its reading thread works out the budget the memory allows then, copies the held blocks into a larger allocation and swaps it in under the lock (`rubraview_filmbuf_grow`: a block keeps its place when its slot is the same in the larger room, else it is dropped); the thread is the only writer, so readers see the old room or the new. Each stream keeps its own held, room and run ahead (`rubraview_filmbuf_run`, UINT64_MAX on to the end); the stats give the playing film's (`g_mem_playing`, set at a full open or when a film ahead's page comes, cleared when it closes), and a child passes its run ahead in `cache_memory_ahead`. `film_ahead_poll` asks the stats twice a second and opens the next film when the playing one is held 30 s ahead at its bitrate (32 MB per 20 s unknown), at most three quarters of its room, or to its end; a film not in memory waits for nothing more.
- Consequences: two open films commit their budget plus 128 MB, not two budgets. Growing copies at most 128 MB once, off the UI thread. Under the 20 % rule a film held back short of 30 s opens nothing ahead. T399 on the VM; the hold back itself is still not seen there.

## D-334: A Film Drawn With Its Own Filter, Bilinear

- Status: Accepted (owner 2026-11-12: "재생할 때 mpv 처럼 가볍고 날씬한 느낌이 아닙니다 ... 병목현상 같은거 찾아보고 시스템 부하를 줄일 방법 고려 바람"; on the measurement, "영상 전용 설정 추가")
- Context: measured per thread on the VM (no graphics card: Direct2D on the processor) with a 1080p H.264 film in a 1280-pixel window. The UI thread took 0.3 to 1 % of a core, FFmpeg's child 8 to 19 % (decoding and turning the picture into BGRA), Windows' H.264 decoder about 31 %; three of Windows' pool threads took about 42 % each. Those were Direct2D drawing the film with the pictures' filter: `viewer.interpolation` bicubic is `D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC`, which filters first when it shrinks, once for a picture but for a film every frame. A build drawing films alone with another filter, through FFmpeg: high-quality cubic about 154 % (viewer and child), plain cubic about 123 %, multi-sample linear about 130 %, linear 8 to 20 %; through Windows' decoder 157 % against 43 %. On a graphics card that work is the card's, not the processor's, so the processor gains less there.
- Decision: a setting of its own, `video.scaling` "Film scaling filter", nearest | bilinear | bicubic, bilinear by default (bicubic the pictures' high-quality cubic, for whoever wants it). `film_interpolation` reads it; `page_draw_interpolation` gives it to the page that is the playing film and `viewer.interpolation` to every other page, in the spread and the strip, the blended refresh included. Pixel art's nearest wins for both. Not done now (BACKLOGS): the viewer and FFmpeg's child each wake every 4 ms while a film plays (and a child kept for the next film for up to 30 s), under a 1 ms timer; FFmpeg's pictures decoded on the processor are turned into BGRA there and sent four bytes a pixel, where they could go to the card as planes and be turned there.
- Consequences: a film made smaller is a little less smooth with bilinear (from 1080p to a 1280-pixel window it is not told apart; past half its size it can alias), and bicubic gives the old picture and the old cost back. The settings document's node room grew to 480. T400 on the VM; the effect on a graphics card is not measured.

## D-335: Explorer's Extract In A Window Of Its Own; What Follows By A Setting

- Status: Accepted (owner 2026-11-12: "압축파일을 루브라뷰로 바로 풀어버릴 때, 메인 창 없이 카드만 보이게(카드는 외부 창으로 독립시키는게 맞을 듯 합니다) 하고 압축 푸는 것이 끝나면 (창에 바로 종료 체크박스가 있으며, 기존 설정을 기억하고, 설정창에서도 옵션 설정 가능) 옵션에 따라 바로 꺼지던가 아니면 미리 지정한 동작(바로 끄기, 카드 상태로 대기하기, 압축 푼 폴더 열기)을 수행"; asked, "카드로 대기", "탐색기로 혹은 루브라뷰로 볼 수 있게 선택 가능.", "따로 카드 창"; plan `RV-272-extract-card-window` confirmed: "계속 진행 바랍니다")
- Context: Explorer's Extract opened the viewer's whole window (empty, or over the film being watched) to show a card inside it, then asked what next with RV-240's card. For an extraction that is the whole of what was wanted, the window was in the way.
- Decision: the three Extract verbs go to `extractwin.c`, a top-level window of its own drawn on the UI thread like the log and clashes windows (the card helpers draw with `app->renderer`, swapped for its renderer while it draws). A launch for them alone makes the viewer's window hidden and ends with the extraction's window; a viewer already open is untouched and stays. The password is asked in the window (its own field, D-262's rules), Extract to... by Windows' folder picker. `archive.after_extract` close | stay | explorer | rubraview (stay) decides the end through `rubraview_extract_after` (core, tested); the window's "Close when done" box is its switch (`rubraview_extract_after_box`, the choice before close kept in `archive.after_extract_open`). A failure, a stop and names left for the clashes window always stay.
- Consequences: the viewer's window may exist without being shown; every way to the end checks `extractwin_check_end`. Compressing from Explorer still uses the viewer's window. Requests queued behind a running extraction are kept in the window's own list (eight), not the held queue, so a picture asked meanwhile is not held back.

## D-336: proven_c_lib v0.114.0 Vendored (printf's %g in the formatter)

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13: "네 올리세요", on proven_c_lib's session's request to take v0.114.0)
- Context: v0.114.0 (`5236974e`, RFC-0046) gives the formatter printf's %g: `{:g}` becomes %g (six significant digits, `{:.Ng}` N of them), the shortest round-trip form it was before moves to `{:r}`; `{:G}`, `{:E}` and `#` on f/e/g are new, and the scanner reads a double under f, e, E, g and G. Eight files changed upstream in what is taken (fmt, scan, float_format, alias_xcv, version); none added or removed.
- Decision: `vendor/proven` taken again from the tag as D-328 did (`include src platform crypto LICENSE THIRD_PARTY_NOTICES.md` into an emptied copy, every file the tag's). No call site changes: Rubraview writes no `{:g}` and keeps its own `rubraview_g_text` for %.Ng (core.h's note says `{:.Ng}` is now the same).
- Consequences: no behaviour of Rubraview changes. FultaArc builds on the same copy. `rubraview_g_text` is now proven's `{:.Ng}` itself (its hand-made %g gone; the name kept, its callers are translated lines); `test_number` checks it against printf.

## D-337: A Film Wakes The Loop And FFmpeg's Child Only When Something Is Due

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-12: "재생할 때 mpv 처럼 가볍고 날씬한 느낌이 아닙니다 ... 시스템 부하를 줄일 방법 고려 바람"; plan `RV-273-film-wakeups` confirmed 2026-11-13: "계속 진행 바랍니다")
- Context: D-334's follow-up. While a film played, the viewer's pass ended in a 4 ms wait and FFmpeg's child looped every 4 ms (a child kept for the next film too), both with the system's timer at 1 ms; nothing they did needed 4 ms. The position goes to the viewer with its wall time and is extrapolated there; seek, pause, rate and tracks are written by the viewer, which can say so.
- Decision: with a film alone on screen the pass waits `rubraview_media_next_wait` (core, tested against the frame schedule): until a refresh before the next waiting frame could be shown with that refresh ahead, at most 20 ms (a refresh with Blend frames) and the seek bar's quarter second, 4 ms with no frame waiting. The wait is on a high-resolution waitable timer (`rubraview_pal_window_wait_seconds`), so `rubraview_pal_time_fine` no longer sets the system's timer to 1 ms where Windows has one (Windows 10 1803 on); elsewhere it does as before. FFmpeg's child sleeps by `rubraview_mhost_child_wait` (15 ms while the analyser takes its samples, counted in the new `wanted.tap_asked`; 50 playing; 250 paused or idle) and the viewer signals the child's existing request event with every want, so no handle or command line changes; the block's version is 2. The information window's Timer row says "high-resolution waits", and a Wake-ups row counts the loop's passes; `RUBRAVIEW_WAIT_OLD` keeps the 4 ms yield to compare. The planned "frame ready" event was not made: on the VM a frame was waiting at every wake.
- Consequences: on the VM (T404) a 15 fps film's loop woke 69 times a second instead of 176, FFmpeg's two children switched 435 times a second instead of 1139, and the processes asked for no 1 ms timer (Windows' sound engine still does while sound plays). The decoders' short sleeps for room now last a Windows tick; FFmpeg's wait for a slot is counted on the clock so its 300 ms still means 300 ms. On the VM the main thread's own switches did not fall, being drawing on the processor; a graphics card's machine is not measured.

## D-338: The Viewer Keeps The 1 ms Timer While Something Moves; The Decoders Wait For Room Finely

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13: "나머지는 다 추천대로로 적용하여 진행해 주세요", the checks D-337 left NOT RUN)
- Context: T405 on the VM after D-337. With the system's timer left at its tick, the decoders' short sleeps for room (`Sleep(2)`, `Sleep(5)`) lasted 15.6 ms: a slow decoder at 60 fps got one picture a tick, fell behind and caught up by dropping, its pictures 2.8 s behind the clock and the processor doubled (Media Foundation, 1280 x 720, 60 fps). Holding the 1 ms timer again or not, the high-resolution timer or not, the new wait or the old: the remaining runs of a 60 fps film scattered alike for 1.41.0 and the new build (pictures 22 to 377 ms late), the VM's 32 Hz screen and decoding being past their limit, so nothing finer could be told there.
- Decision: the decoders' waits for room go through `rubraview_pal_time_sleep_ms`, which sleeps under 16 ms on the high-resolution timer. The viewer sets the system's timer to 1 ms again while something moves, as before D-337 (mpv does the same while it plays), and then uses the plain waits as before; the high-resolution timer is used where the 1 ms timer is not held: FFmpeg's child (which no longer asks for it) and `RUBRAVIEW_TIMER_NO_PERIOD`, kept to compare. The pass's wait by the next frame (D-337), the child sleeping until asked, and the Wake-ups row stay. A wait of part of a millisecond waits the whole millisecond.
- Consequences: the Timer row says 1 ms while a film plays, as in 1.41.0. The fewer wake-ups of D-337 stand (T404); the decoders' polls are as frequent as before D-337 until RV-274 (an event for room, planned) replaces them.

## D-339: A Box For The Plain Archives, The Book For Comics

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13: "cbz 류의 책과 zip류의 압축파일 아이콘을 다르게 해줘요. 압축파일은 상자 모양이 맞겠지요.")
- Context: since 1.25.0 (D-175, R234) every archive Rubraview registers showed the open book in Explorer, a ZIP of documents as much as a comic.
- Decision: a seventh icon resource, `rubraview-archive.ico`, drawn by `scripts/make-icon.py` in the same white on the program's red: a box, its lid and a handle. `icon_for_ext` gives it to `.zip .rar .7z .tar .alz .egg .azo`; `.cbz .cbr .cb7 .cbt .epub .pdf` keep the book (5). The Store package associates only the comic types, so it keeps its five logos.
- Consequences: a reader who registered the archives sees the box after Rubraview registers them again (Settings › Explorer, the installer, or `--register-shell`); Explorer's icon cache may show the book until it refreshes.

## D-340: Esc Quits Again, Backquote Hides, The Wheel Turns Pictures, A List Empties

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13, RV-276 first part; the key and the wheel's reach asked and answered)
- Context: RV-245 (2026-11-07) made Esc minimise and mute; the owner now wants Esc to quit and the hiding on a key seldom used. The wheel zoomed a picture since 2026-10-20; the owner wants it to turn files on pictures and comics, the volume staying on films and music. A list could not be emptied.
- Decision: `close_or_quit` on Escape (RV-245's chain of closing first, then the program's end); `minimize_mute` on Backquote, at once; the retired list moves a keymap.ini's `minimize_mute = Escape`. The wheel's `wheel_turns` gives the previous page away from you and the next towards you; a picture zoomed in scrolls up and down instead (our choice: a turn while zoomed would lose the place), Ctrl+wheel zooms. Removing every row empties the list (`list_empty`).
- Consequences: the README's and the manual's key tables regenerated (`` ` `` in a code span); R276 points to R303. The rest of RV-276 (a folder pasted, comics in a list read as one book, a ZIP's way asked) waits for the owner's choice of design.

## D-341: Books As Rows Of The List, Read In Their Place

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13: "(나)가 좋겠네요. (가는 일단 써보고 결정하죠."; a ZIP asked when it is reached; the wheel's way a setting)
- Context: the owner wants comics in the list with pictures, read on "as one book", folders pasted with everything under them, and the wheel's way chosen. A source is one folder's files or one archive, and about 100 places lean on that; one run of pages across books (a) was the exact ask but 2-3 times RV-272; a list above the sources (b) costs the joins: each book's page counter and filmstrip, no spread across a join.
- Decision: (b). The list keeps a book as a row; turned to, the book opens in the row's place with the rows kept (`book_list`); past its ends the list is opened again on the next or previous row, whose book opens in turn. Opening and leaving are looked at once a pass (`book_pump`), never inside a turn. A book that does not open is passed over the way the reader went, and a row with nothing past it is held until another page is turned to, so a failing book can never loop. A plain archive asks when reached (a card, Settings > Files > An archive in the list), so a folder of many ZIPs asks once as it is read, not once per ZIP when pasted. `path_is_listed_kind` stays as it was: Explorer's double click on a comic opens the book, not a row. Ctrl+V (a new action, `list_paste`) and a drop on the list window walk folders. The wheel's way is three choices (`viewer.wheel_next`, `viewer.wheel_zoom`, `video.wheel_louder`), not keymap entries: the wheel never passes through the keymap.
- Consequences: the list window shows a book's pages while it is read (the rows come back past its ends); the next book is not read ahead (a CBZ opens in tens of milliseconds); each join builds the list's page table again in the working arena, as a reorder does. (a) stays open if the joins are felt (BACKLOGS).

## D-342: The Decoders Wait For Room On An Event

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13: "버퍼 자리를 확인하는 것을 이벤트로 바꾸는 것이 더 유리한가요? 나머지는 다 추천대로로 적용하여 진행해 주세요."; RV-274's plan, confirmed with "모두 추천대로 진행 바랍니다")
- Context: after D-337 and D-338 the decoding threads looked for room every 2 to 5 ms on the high-resolution timer: a paused film with full rings, or a film opened ahead, still woke hundreds of times a second, and a freed slot was seen up to 5 ms late.
- Decision: one auto-reset event a film; the thread waits on it where it slept (50 ms at most for room, 100 ms at its end); whoever makes room or changes the wish sets it (the picture taken, the sound read, seek, pause, track, quit). The sound thread finds it in the PCM ring (`rubraview_pcm_ring_t.room`, opaque to the core). FFmpeg's child gets it as a fourth inherited handle, `RUBRAVIEW_MHOST_VERSION` 3; a pooled child keeps it. The fall-backs keep a lost signal to a short stall; `RUBRAVIEW_ROOM_SLEEP` keeps D-338's sleeps to compare.
- Consequences: a paused film's decoder wakes at most 10 to 20 times a second (the fall-back), less with the event; a slot taken is filled at once. The sound thread sets the event once a period it reads (10 ms), so while sound plays the decoder still wakes that often, as the sound engine does.

## D-343: A Navigator At The Pointer In The Middle Of The Window

- Date: 2026-11-13
- Status: Accepted (owner 2026-11-13, RV-277's request; 2026-11-14 the X: "가운데 이동 상자의 X는 상자만 닫는 것으로 합시다.")
- Context: the edge columns (RV-206) are at the window's sides; the owner wants the moves at hand in the middle of the window, at the pointer, with a page bar, left before and right after whatever the reading direction.
- Decision: a core module (`ui_navbox`) for the middle, the box's place and parts, the actions and when it shows (a rest of 0.3 s, gone 0.8 s after), tested on the host; the viewer draws it after the edge columns and gives it presses before the Toolbar's bar. The buttons run the actions there are (a picture is `page_over_*`, RV-224's step); the bar is the Toolbar's (`pagebar_press`). It never shows over a film, a text, a zoomed picture or while a press is held, so dragging and double clicks in the middle act as before. A setting turns it off.
- Consequences: the box hides with the pointer (Windows' idle hiding of the cursor puts it away too). The X closes the box only, and it stays closed until the pointer leaves the middle (built first as the program's end, changed on the owner's word the next day).

## D-344: Explorer's Extract Here, Into A Folder Of Its Name, Smart, And Elsewhere

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14, RV-278: "윈도 탐색기에서 파일 하나만 선택하고 우클릭 했을 때 루브라뷰 메뉴에서, 이곳에 풀기와 파일 이름 폴더에 풀기 그리고 영리하게 풀기(내부에 폴더 하나로 있으면 여기에, 아니면 파일 이름대로 폴더 만들어서. )")
- Context: Explorer's submenu had three ways, "Extract here (smart)" being the smart one; the owner wants a plain Extract here, the folder of its name, and a smart one under its own name.
- Decision: four items in this order: Extract here (`--extract-here`, now everything straight into the archive's folder), Extract into a folder of its name (`--extract`), Smart extract (`--extract-smart`, a new verb numbered after the others: one top folder or a single file here, else a folder of its name) and Extract to... (kept). Korean labels in the owner's words. `rubraview_shell_extract_mode` is the one map from a verb to its way.
- Consequences: `--extract-here` changes meaning; a script that relied on its smart way uses `--extract-smart`. The classic menu's keys are written again at each registration (the old tree removed first), and the Store package's rows follow the table (`check-store.py`). A single file in the archive counts as one top item for Smart extract, as before.

## D-345: Explorer's Menu Inside Rubraview, The Registry In The Viewer And Windows' Menus In A Child

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14: "레지스트리 직접 해석하여 구현하는 쪽이 의존성이나 안정성 속도 같은게 좋지 않을까요." "기본은 레지스트리 읽어서 보여주기, 그리고 탐색기 메뉴(윈11)와 구 탐색기 메뉴(윈10이전) 을 하위항목으로" "레지스트리 쪽은 우클릭 메뉴에서 바로 보이고, 그리고 공식api쪽은 별개프로세스로"; RV-279's plan confirmed "추천대로 구현 시작")
- Context: Explorer's menu has two halves: static verbs in the registry, which anyone can read, and shell extensions (IContextMenu handlers, Windows 11's package IExplorerCommand objects), which run other people's code in the process that asks. Hooking Explorer was set aside; loading extensions in the viewer would let any of them crash or hang it.
- Decision: the viewer reads the registry only (a core module, tested with a table; the ProgID by the user's choice, Explorer's keys in its order and the rules it shows them by, kept to the simple forms where Explorer evaluates more) and shows the verbs in its own right-click list after its own rows; a verb with a command line it can fill runs as that command line, any other runs in a child by its name through ShellExecuteEx. Explorer menu and Classic Explorer menu start `rubraview.exe --shell-menu-host`, which builds Windows' IContextMenu for the files and tracks Windows' own popup menu at the click; for Windows 11's it first adds the package commands each installed package declares for the type (read from its manifest), created by their CLSID. The child's window is owned by no one, so its input queue is never joined to the viewer's. Shift with the right click opens the classic menu at once with its extended verbs; no default key, because function keys are not default keys (RV-211).
- Consequences: the list shows the registry's verbs only; 7-Zip, Bandizip, Send to, Open with and the rest are in the two menus. Explorer's AppliesTo queries beyond the simple forms and CommandStateHandler verbs are left out of the list (they are in the menus). Windows 11's own menu is Explorer's XAML and is not shown: its package items are drawn in Windows' classic popup with the classic items under them; on the VM the four packages that have items for a PNG (Clipchamp, Paint, Photos, Notepad) were created in a quarter of a second each and Notepad's, Photos' and Paint's ran outside Explorer; created one after the other they once took 11.5 s, so each is made on a thread of its own and one not made in 2.5 s is left out. The child stays while a command's work holds its process reference or it shows a window (a Properties sheet), then ends.

## D-346: Rubraview's Own Properties Window, Its Details From The Child, Enter For Full Screen

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14: "Alt+Enter가 파일의 속성 보기 메뉴입니다 ... Rubraview 자체 구현 속성창 ... 윈도 기본 속성창 보기 버튼"; RV-281's plan answered "Alt+Enter 대신에 다른 키가 전체 화면 키가 되었으면 좋겠어요. 좀 쉬운 단축키로요. 2. 감사는 별도 프로세스에서 관리자 권한 획득하여 자체 구현한 동작을 수행하는 것으로. 3. 탐색기 메뉴처럼 별도 프로세스로 읽게 해주세요. 나머지는 추천대로.")
- Context: Windows' properties window is Explorer's; the owner wants Rubraview's own with every tab, Windows' a button away, on Alt+Enter, which was full screen.
- Decision: a window of the viewer's own (drawn as its other windows), its model a core module tested on the host. What only Windows' system calls touch (attributes, sizes, dates, compression, encryption, the download mark) is done in the viewer; what loads other programs' code (property handlers, Windows' own dialogs) is done by `--shell-menu-host`, which now also answers: the viewer writes a request beside the list file and looks for `<list>.out` each pass, never waiting on it. Built in phases: General and Details first; Security (auditing by a child elevated through UAC) and Digital Signatures next; Previous Versions after a check on the VM. Full screen moves to Enter, beside F: Honeyview's key, one key; Enter leaves the next page, which keeps Space, PageDown, Period and Right.
- Consequences: Enter no longer turns a page; a keymap.ini with the old defaults is moved along. The Details tab shows a moment after the window (the child's start, a fraction of a second). Rename is the viewer's card, as Rename is elsewhere, not a field in the window. A list row's window has no Rename.

## D-347: Two Pages Pair From The First Page, Before The Page Chosen As After It

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14: "첫 페이지가 무조건 1장씩 보이는게 조금 그렇네요. 2장씩 보기는 첫 페이지부터 2장씩 보이는 것으로 해 주세요." "물론 가로로 넓으면 1장씩 보이는 것도 마찬가지로 해야지요." "이미 첫 쪽은 한 쪽으로 옵션이 있네요. 이걸 툴바 쪽에 어떻게 설정으로는 못 넣을까요?"). Amends D-279.
- Context: D-279 pairs two pages from the page chosen, forward as turned and backward from it down to the first page, so an odd count before the page chosen left the first page alone; a comic's ComicInfo also made its cover, and a manga's first page, stand alone.
- Decision: the pages before the page chosen pair from the first page forward; one left over stands alone just before the page chosen, which stays the first page shown. The last page chosen (reached going back from the next book, End) pairs the whole from the first page. Only the reader's own choice (Settings › Viewer › Two pages: the first page alone, the book's layout) or a wide scan leaves a page alone: ComicInfo's tags no longer do. The choice gets a Toolbar tile, First alone, beside +1 page, shown in two pages only.
- Consequences: a book opened at its start shows pages 1 and 2 side by side even when its ComicInfo tags a cover; going back from the page chosen, the single page comes just before it rather than at the book's start.

## D-348: Rubrapack 0.59.0 Vendored, And Packaging With It

- Date: 2026-11-14
- Status: Accepted (the owner's request, passed on by the Rubrapack session on 2026-11-14: re-vendor rubrapack 0.59.0 and build Rubraview's installer with it). Follows D-230.
- Context: the 1.43.0 installer was built with rubrapack 0.51.0: its ready page did not name the choices made and its status line was 10 units high, its bottom cut.
- Decision: `vendor/rubrapack/rp_appx.h` is taken again from `a16048b` (v0.59.0), unmodified, with the `rp_wstr.h` it now includes (wide strings on proven_c_lib's u16 views, from `vendor/proven/`). The installer is made with rubrapack 0.59.0 (`RUBRAPACK`). Upstream's menu DLL only moved its wide-string calls to `rp_wstr.h`; Rubraview's adapted menu keeps its own.
- Consequences: the next release's installer names the install folder and "for everyone / for you only" on its ready page, has a 14-unit status line and lists what was done on its finished page. A package being registered is waited for up to an hour, then cancelled.

## D-349: Rubrapack Always At Its Newest Release, Checked

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14: "루브라팩 항상 최신 버젼으로 벤더링되게 해 주세요"). Follows D-348.
- Context: each Rubrapack release was taken in only when someone asked (0.39.0, 0.47.0, 0.51.0, 0.59.0), and the release script named the program's path by hand, so the installer was built with an old Rubrapack for weeks.
- Decision: `scripts/rubrapack-latest.sh` names the newest release (the highest `dist/vX.Y.Z` with its Linux program in the Rubrapack checkout beside this one). project-check runs its `check` (VENDORED.md's and THIRD_PARTY_NOTICES' version, no network) and fails when it is older; the release runs `verify` (the files byte for byte against the release's tag, read from the public repository when the tag is not local: amended 2026-11-29, the checkout has no remote and its releases are tagged in the public repository only) before it changes anything; `make package` and `make store` default RUBRAPACK to that program. `update` copies the files; VENDORED.md's words and a re-diff of the adapted menu DLL stay by hand.
- Consequences: a Rubrapack release stops the next gate here until it is taken in. Without the checkout (a clone of the public repository) the check says so and passes, and packaging uses the PATH's rubrapack.

## D-350: The Window's Places: The Middle, The Sides, The Rest

- Date: 2026-11-14
- Status: Accepted (owner 2026-11-14: "화면 중앙에 위치한 가로 세로 1/4 부분에 호버링하면 투명한 플로팅 박스가 떠서 클릭 영역임을 알립니다. 그리고 클릭하면 각 모드에 맞는 네비 바가 뜹니다. 다른 곳을 클릭하면 기본 클릭 동작이 수행됩니다 ... 창의 양쪽 끝 가로 10% ... 그냥 누르면 최소 이동(5초 이동 혹은 한페이지 넘김)이 있고 호버링 후에 누르거나 손가락으로 누른 채 드래그하면 버튼을 골라 선택할 수 있습니다." "용어 통일. 페이지 넘김은 한장 또는 두장씩 모드에 맞게 넘기는 것이고, 파일 넘김은 파일 단위로 딱 하나씩만 정확하게 넘기는 겁니다." RV-285's plan answered: "그림과 책에서 가운데와 양쪽 10% 밖을 클릭하면 아무것도 하지 않습니다. 동영상 음악 네비 바에서는 추천대로, 클릭으로 연 네비 바가 닫히는 때도 네가지 전부 다, 용어도 그렇게 추천대로"). Amends 1.25.0's click zones, D-239 (RV-206: a press at a side before its column) and D-343 (RV-277: the navigator by resting).
- Context: a book's click turned pages in its left and right 30 %, the edge column reached 96 px in and acted on the press, the navigator came up by resting over a picture only, and a film's click anywhere paused it; "page" named both a spread and a file.
- Decision: three places. The middle (a quarter of the width and the height) shows a see-through hint while the pointer is over it, and a click there opens the navigator of what is on screen — a film's or a song's new set: play / pause, a time bar, 5 s, 5 %, the file, the folder or archive; it closes by X, Esc, a click outside it (that click does nothing else) or the pointer away 2 s; for 0.35 s after it opens a press on it runs nothing (a double click's second). The sides are 10 % of the width (80 px at least by DPI); a press there is decided on release: plain, the smallest move (a page turn; 5 s for a film or music); with the column up, or dragged along it (the mouse held, or one finger's pan gesture), the button let go on. Elsewhere a click plays or pauses a film or music and does nothing on a picture or a book. Words: a page turn ("페이지 넘김") is one spread; a file turn ("파일 넘김") is exactly one file — "File", "+1 file", "One file back", "Page back" / "Page on".
- Consequences: a click in the middle of a film no longer pauses it (it opens the navigator, whose play / pause does), and a double click in the middle no longer centres the picture. A finger's sideways swipe that starts at a side chooses from the column instead of turning the page; a swipe across the middle still turns it.

## D-351: Clicks In A Row At A Side Keep Stepping

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "추천대로 해 주시고 계속 진행해 주세요", to the question whether clicks in a row at a side should keep going 5 s). Amends D-350.
- Context: on the VM two clicks at a film's side 0.8 s apart went 5 s once: by the second the column was up and the press fell between two buttons.
- Decision: a press at the side of the last plain press, within 1 s of its release, is plain again, whatever the column shows; past a second, or at the other side, a press with the column up chooses a button as before.
- Consequences: to choose a button just after a plain click at that side, wait a second.

## D-352: The Properties Window's Signatures And Security, Built In

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-14, RV-281's plan: "디지털서명, 보안 ... 모든 기능들을 자체 구현"; "감사는 별도 프로세스에서 관리자 권한 획득하여 자체 구현한 동작을 수행하는 것으로"; 2026-11-15: "계속 진행해 주세요"). Phase 2 of D-346.
- Context: Windows' Digital Signatures and Security tabs, with their Edit and Advanced windows, are Explorer's; the owner wants them Rubraview's own, the auditing done by an elevated process of Rubraview's.
- Decision: both tabs read and write through Windows' own system calls in the viewer (crypt32 and wintrust for the signatures, offline; advapi32 and authz for the permissions), the model in core (`fileprops.h`: rights from a mask, Windows' click rules, the ACEs merged by SID and written back Deny first with unchanged principals' ACEs as they were). The Edit window is folded into the tab (boxes clickable there) and Advanced is a second view of it. The audit entries, and a permission change Windows refused, go to `--shell-menu-host` started elevated (`runas`; Windows asks each time) with tab-separated lines; the viewer never runs elevated. View Certificate is Windows' own window, from the child.
- Consequences: the advanced view's per-entry editing (applies to, special rights one by one) is not built: Special shows, and is changed in Windows' own window (Windows properties); the object picker is a typed name; catalogue-signed files have no tab, as in Windows.

## D-353: A Drag Onto A Folder Of The Open-File Screen Moves, A Right Drag Asks

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "내부 파일 관리자에서, 선택된 파일들을 폴더로 드래그하면 옮겨가게 하고, 우클릭 드래그하면 이동 또는 복사를 선택할 수 있는 컨텍스트 메뉴가 뜨게 해 줘요").
- Context: a drag out of the open-file screen (D-278) runs Windows' own drag (OLE), which the viewer's window refused for its own files, but on the basket button (D-282).
- Decision: the same drag is taken by the viewer's window over a folder tile or `..` that may take the files (core `rubraview_fileop_drop_check`); the drop itself does nothing and only notes the point, and the viewer then moves (Ctrl copies) through the file job (D-310: names checked first, clashes asked, one undo), or for a right drag shows its own menu, Move here / Copy here / Cancel, as Explorer does at a right drag's drop. A move, even to another drive, as Explorer does inside one window list.
- Consequences: the folder under the pointer is not lit while dragging (Windows' cursor shows Move or nothing); a drag inside an archive or a book is not taken by folders.

## D-354: The Title Bar's Menu Laid As Inline Buttons, Wrapped At The Right

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "좌상단 메뉴에서 ... 지금의 창 모양과 크기에 맞게 디스플레이 되고, 만약 창 크기가 부족하면 스크롤되게 ... html의 inline 요소처럼 가로로 길게 나열 ... 오른쪽 끝에서 워드랩 ... 슬라이드 쇼와 그림 보정은 불필요한 항목이고, 탐색기 메뉴와 구 탐색기 메뉴 항목은 파일관리 모드에서 우클릭해서 떠야 할 항목이니 사라지게 ... 폴더로복사 폴더로이동 분류 항목은 하나로 묶여야").
- Context: D-236's grid had two columns of 250 px buttons, made narrower and lower to stay inside the window; a wide window had empty room at the right, a low one squeezed its buttons, a narrow one cut their words.
- Decision: core `rubraview_flowmenu_*` (host-tested, T450) lays buttons of given widths left to right and wraps at the window's width; groups are kept apart by a wider room on one line rather than each on lines of its own, and a group that would break over a line's end goes whole to the next line when it fits on one (a group longer than a line breaks button by button). A button's width is its words (also its "Delete?" when it asks twice) and its key, measured in the menus' face. A window lower than the lines shows the whole lines that fit and scrolls by whole lines, since the renderer has no clip: a button partly out of view is not drawn. TMENU gains groups and Classify; the right click's Slide show, Adjust picture, Explorer menu and Classic Explorer menu are left out of ☰ only — the right click keeps them, as the owner named only this menu.
- Alternatives: each group on lines of its own (D-236's rule) — a wide window would again leave most lines short; a clip in the renderer for smooth pixel scrolling — a PAL change for one menu.
- Consequences: T295 retired (the grid's), T450; VM T451. `rubraview_gridmenu_*` is gone.

## D-355: The Shuffle Remembers Its Way, Pictures Included

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "랜덤하게 볼 때, 뒤로가기 앞으로가기가 어느정도까지는 재생순서를 따라갈 수가 있어야"; "셔플 작업은 모두 추천대로 하고 그림과 동영상 음악 모두 넣고 기록 길이는 재생목록 길이만큼 늘려도 됩니다").
- Context: D-121's shuffle picked the next film or song when one ended and remembered only the flags of a round; Previous went to the list's neighbour, and pictures had no shuffle.
- Decision: a browser's history of the pages shown (core, host-tested), as long as the list; every way of moving in the shuffle goes along it (Next / Previous by any key, button or side, the end of a film or a song, the slide show), Forward past its end picks among all pages; the page on screen is noted once a pass, so a page reached otherwise (the list, the open-file screen) is a jump. The shuffle stays the one setting `audio.at_end`; pictures get a Shuffle toggle in their right click rather than the five-way end button, whose other four modes mean nothing to a picture. A file taken out by the viewer keeps the history (its index removed); a list sorted at random and opened again is a new shuffle.
- Alternatives: a permutation made at the start of each round (gone with every change of the list, and a round's end is a seam); a history of 256 (the owner chose the list's length).
- Consequences: T452; VM T453.

## D-356: A Copy Or A Move Runs In A Process Of Its Own

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "이것들은 어떤 독립된 프로세스로 따로 처리하는 것이 바람직하지 않을까요? 메인 창이 죽거나 해도 그대로 이어서 진행되고, 반대로 이 프로세스가 죽어도 메인 창이 죽지 않게요. 둘 다 외부 창으로"; answers: "창을 끄면 겹치는 남은 파일들에 대해서는 건너뛰고 안겹치는 파일들은 계속 ... 작업마다 프로세스 ... 3, 4 추천대로"; plan `docs/plans/active/2026-11-15-RV-289-file-job-process.md`).
- Context: D-310's jobs ran on a worker thread of the viewer; the progress was a card in the viewer, the questions an owned window; the window closed unanswered left the card standing with its questions (the owner saw it as stuck).
- Decision: one process per job (the owner's choice over one shared process), the same exe with `--file-job <pipe>`; the protocol is a core module (`jobwire`, length-framed typed fields, host-tested); the viewer's end of the pipe never waits (`PIPE_NOWAIT`), the job's writes go through a thread of their own; the pipe is the owner's and SYSTEM's only, one instance, local; the job is started out of the viewer's job object when Windows allows (on the VM a job started under a test task that then ended was cut off between its copy and its rename, which left a staging file). The job's process takes the viewer's language pack and face from START rather than reading the settings. The clash window becomes `clashui.c` (no viewer state, no owner window), used by the job and — until phase E — by the viewer for an extraction's and an archive's questions. Closing it unanswered skips the clashes left and those found later; the rest goes on. A viewer gone loses the job's undo and summary; a job gone loses its items (the viewer says so and lists the folder).
- Alternatives: one shared process queuing every viewer's jobs (the owner chose a process a job); the job reading the settings file itself (two readers of one file, and the viewer's choice of language already made).
- Consequences: T454; VM T455. Phase C (2026-11-15): the progress window in the job; its close stops between items rather than cancelling the file in hand (CopyFileEx could cancel mid-file, but the item would end as failed and a 2 GB file's half is no help), so the window goes at once and the process ends after that file; the viewer's card for copies is gone; T456, VM T457. Phase D (2026-11-15): the clash list's scroll bar and both files' pictures (the picker's thumbnail thread, its last-in-first-out queue fed far rows first so the screen's come first), VM T458. Phase E (an extraction's and an archive's clashes through a job) follows.

## D-357: Extraction And Archive Writing Apart, And A Note Each Job Leaves Until It Ends

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15, of the three ways reviewed — as it is, only the questions apart, the whole work apart: "c로 해 주시고 프로세스 시작할 때 어떤 로그를 남기고 끝날 때 그걸 지우도록 해서 만약 제대로 끝나지 않았다면 메인 로그에서 그걸 알 수 있게 해줘요"; plan `docs/plans/active/2026-11-15-RV-292-archive-jobs-apart.md`).
- Context: D-356 put copies and moves apart; an extraction and an archive's writing still ran on the viewer's threads, their readers of untrusted archives inside the viewer, a viewer gone leaving `.rvpart` files or an archive between its two renames.
- Decision: phase J first, for every job's process: a note written when it starts and deleted when it ends as it should; the viewer, not the job, says a note left behind (the job cannot say its own death), at start, when a pipe breaks and once a minute, by the process's id and start time so a reused id is not taken for the job. The owner likened it to a journaling file system: it is the journal's first half — what was begun is known — without replaying or undoing it. A staging file a killed copy leaves is named in the log, not deleted (another job may be writing one there). Then X1 (extraction) and X2 (archive writing, the swap made one `ReplaceFileW` with its backup) as copies are.
- Consequences: T459; VM T460. X1-X3 (2026-11-16): the asking stays in the viewer (it has the screens and the cards; a dead viewer has nobody to ask anyway) and only the work moves — which is what takes long, reads untrusted archives and must not be cut off; an archive open as a book is closed before its writing and opened again after, so the job can replace the file; ReplaceFileW keeps the old one as name.rvold in the same step. Explorer's extraction keeps its window in the hidden viewer and runs its job quiet. VM T464.

## D-358: One Edit Control For Every Field

- Date: 2026-11-15
- Status: Accepted (owner 2026-11-15: "에디트 컨트롤을 정식으로 만들어 주세요 ... 많은 곳에서 같이 쓰도록 ... 그 자리에서 바로 고칠 수 있게요"; answers: all the listed troubles and Shift selection; lines in the subtitles editor only; rename where the name is shown; plan `docs/plans/active/2026-11-15-RV-293-edit-control.md`).
- Context: a one-line `textedit` and `textbox_key` shared by some fields; fifteen files drawing and keying their own; no pointer, words, undo or menu anywhere.
- Decision: the logic in core (`editctl`, host-tested) over `textedit`, the app's part one file (`editbox.c`) any field calls; undo keeps whole states (fields are short), not differences. Found on the VM: the window drew a field's change only when something else redrew it (the scene signature did not hold the field), so a selection made with Shift and the arrows showed nothing — the trouble the owner named; the signature now holds the field's text, caret, selection and the IME's syllable. Phases: E1 the input card and the open-file screen's path and filter (main window); E2 every other field and the subtitles' lines; E3 in place. E2/E3 (2026-11-16): the settings window's field is on a character grid, so it keeps its grid drawing and gets the control underneath (keys, words, undo, double click, drag); the subtitles' lines are typed as breaks and stored as `\N` as before; in place covers the page (the title bar) and the tile, the list's rows having no rename; F2 is rename again (RV-211 had moved it to Ctrl+M, which stays).
- Consequences: T461; VM T462, T463.

## D-359: The Compress Window Belongs To The Compression's Process

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16: "압축을 실행하는 분리된 프로세스에서 별개의 창으로 ... 스크롤이 가능해야 ... 공간효율적으로"; RV-294).
- Context: since D-357 a compression runs in a job process, but its choices were still asked in a card over the viewer (D-260, D-261, RV-248), which had no scroll and was cut off in a short window.
- Decision: the viewer sends ARCHIVE COMPRESS with `mode` 1 (ask), the offered name, the sources' folder as `dest` and the kept choices (the level as its step); `jobproc.c` opens `packwin` (`packwin.c`: its fields on `editctl` / `editbox`, chips laid by `rubraview_flow_inline`, a row's name beside its chips from 400 px inside, the rows scrolled by the wheel, a bar or the focused field, a one-line guide in the room the buttons leave), checks what Enter in the old card checked (the passwords the same, hidden names need one, the split size reads and is 64K at least; D-262 plain letters), sends PACK_CHOICES for the viewer to keep (D-266), then shows its progress window and packs. Cancel sends ARCHIVE_DONE cancelled. D-267's question moves into the job's progress window (the password is there): a second button recycles the older parts and packs again. The viewer's card, its chips and fields (`rename_is_pack`, `pack_*` rects, `archwork_pack_*`) are removed; "Compress to <name>.zip" still starts at once.
- Consequences: R321; VM T465.

## D-360: A Drag Out Of An Archive Let Go On A Folder Is Ours, Not Explorer's

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16: "별도의 프로세스와 그 위의 별개 외부창으로 실행이 되어야 한다"; RV-295).
- Context: D-278 wrote the entries out while the drag was held (the viewer's UI thread in `DoDragDrop`, a bare Win32 wait window over it), because Explorer reads CF_HDROP at the drop; the viewer could not be used until it ended.
- Decision: when the button is let go, the window under the pointer is asked whether it is a shell view (`IShellWindows`, the desktop by `SWC_DESKTOP`, each view's `IShellBrowser` / `IFolderView` folder, the view window containing the point); the item there is read by UI Automation (a list item's name: a folder is gone into, a file or anything unknown is not ours). On such a folder the OLE drop is given up (`DRAGDROP_S_CANCEL`) and `archwork_extract_then` runs the extraction into our temporary folder in a job (its ARCHIVE marked `step`: its window closes itself when it ended well), then `filejob_start` copies (a left drag) or moves (a right drag's Move here, our own `TrackPopupMenuEx` menu in place of Explorer's) into the folder in a job of its own; a move is taken out of the archive once that job is over (`pending_poll` waits on `filejob_busy`). Elsewhere (another program, the navigation pane, a file) D-278's way stays. Job progress windows show without taking the keyboard. Also: maximized, the client is the proposed rectangle cut to the work area of the monitor that rectangle is on (`MonitorFromRect`), not the one the window was leaving — the cause of the empty window snapped onto another monitor.
- Consequences: R322; VM T466.

## D-361: G Opens The Folders Card

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16: "기본 단축키는 g ... cc는 기본 폴더로 복사, mm은 기본 폴더로 이동 ... c1은 1번 폴더로 복사"; RV-296).
- Context: the curation folders 1 to 9 and the copy and move folders were set only in Settings › Files; copying to them took Ctrl+Shift+C / M or the classify window.
- Decision: `foldercard.c`, `folder_card` on G in the image context (the pixel grid to Shift+G): the default folder is Settings' "Copy to" (`curation.copy_dir`), used by CC and MM both — "Move to" (`curation.move_dir`) stays Ctrl+Shift+M's —, rows 1..9 `curation.dir_N`; a path is edited on the one edit control (D-358), kept in settings at once; C or M then C / M / a digit puts the file through `filing_put_to` (the file job, D-311's names, the page taken out of the list when a move ends); a folder not set is edited instead. The list emptied by the last move shows nothing and the plain caption.
- Consequences: R323; T467 on the VM, `test_default_keymap`.

## D-362: The Folders Card On Every File, The Grid On J, The Viewer's Own Copies Quiet

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16: "동영상이나 음악, 텍스트파일에도 ... 그 이전 g의 기본 동작은 j로", "단축키 설정에 g로 폴더에 이동 혹은 복사가 안되어요", "창이 아예 안뜨고 메인 창에서 잠시 메시지만"; RV-297).
- Context: D-361 put `folder_card` in [image]; a keymap.ini saved before (the grid on G) was given the card with no key by `rubraview_keymap_add_missing`, so G kept the grid and the card had no key to change; each copy of the file on screen opened a progress window that stayed with its summary.
- Decision: `folder_card = "G"` in [file] (asked in every mode); `toggle_pixel_grid = "J"`; retired: the grid's `G` and `Shift+G`, so such a file has the grid on J; a card with no key is never given one (owner, same day: "진짜 일부러 비워둘 수 있잖아요" — an empty key may be the reader's choice), it is set in Settings › Keys by function, where keyless actions are listed; a file without the card gets G from `add_missing`. START carries `quiet` (bit 1 of moving's byte) for a job of the file on screen (`viewer_page` ≥ 0): the job opens its window only after 1.5 s, or when it ended badly; ended well it closes it; the clash window comes as before; the viewer says "copied: name" / "moved: name".
- Consequences: R324; `test_keymap`, `test_default_keymap`, VM T468.

## D-363: A Job's Windows Are Shown, Not Activated

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16: "포커스는 여전히 메인 창에 유지", "압축 풀거나 할 때도 마찬가지로요"; RV-298).
- Context: RV-296 (D-361) showed the progress windows with `no_activate`; the clash window ("names already there", `clashui.c`, in a job and in the viewer for an extraction's names) still took the foreground.
- Decision: `clashui_show` makes its window with `no_activate` too; every job window is now shown without activation and takes the keys only when clicked. `packwin` (Compress) keeps activating: it is asked for and typed in at once. Explorer's extraction window (`extractwin`, the viewer hidden) is the only window then and keeps its way.
- Consequences: R325; VM T469.

## D-364: The Navigator Under A Pinned Title Bar, Its Copy And Move, A Timer For Job Windows

- Date: 2026-11-16
- Status: Accepted (owner 2026-11-16, RV-299, quoted in R326).
- Context: `navbox_allowed` refused while `titlebar.shown`, which a pinned title bar always is; copying to the default folder took G C C; a job's window stayed with its summary until closed.
- Decision: only a title bar shown and not pinned (`general.titlebar_pinned`) keeps the navigator away. Core `ui_navbox` gains RUBRAVIEW_NAVBOX_COPY and _MOVE, a row of two halves under the pairs' words (the box taller by 0.8 of a button); `navbox_press` closes the box and calls `foldercard_put_default` (D-361's default folder, `curation.copy_dir`; not set: the card opens on it). `jobs.close_after_s` (0..3600, 0 never) goes in START and ARCHIVE (`close_after`); the job closes its progress window that many seconds after its work ended, not while it asks something (an older split's parts).
- Consequences: R326; `test_ui_navbox`, `test_settings_doc`, `test_ui_settings`; VM T470.

## D-365: Window, Widget, Notice

- Date: 2026-11-18
- Status: Accepted (owner 2026-11-18: "우리 용어를 좀 정리합시다. 프로그램 외부에 뜨는건 창, 내부에 뜨는 카드나 창은 위젯, 잠시 표시했다가 사라지는건 안내notice로요").
- Context: "window", "card", "box" and "message" were used loosely in requests, the docs and the program's words: a job's progress window, the Classify "window" drawn inside the viewer, the input card, the words shown a moment.
- Decision: a **window** (창) is outside the program's window — a top-level window of Windows'; a **widget** (위젯) is a card or a box drawn inside it; a **notice** (안내) is shown a moment and goes by itself. The glossary (SPEC §D17) holds them; new requirements, decisions, docs and words use them.
- Consequences: the program's words, the manual and the language packs still say "window" or "card" for some widgets — RV-300.

## D-366: The Terms' Kinds, The Floating Icon Group, And Where They Are Used

- Date: 2026-11-18
- Status: Accepted (owner 2026-11-18: "추천대로 하시고 위젯 안의 버튼 모임은 버튼 그룹이나 아이콘 그룹으로 합니다").
- Context: D-365 named window, widget and notice; the proposal asked for kinds under them, a rule between notice and widget, the "Floating Widget" name now clashing with the kind, and how far the words go.
- Decision: a thing is classed by where it is now (the Toolbar docked a widget, detached a window). Windows: the main window and job windows. Widgets: card, panel, bar, menu, tooltip; buttons kept together inside one are a button group or an icon group. A notice takes no input; anything with a button is a widget. The Floating Widget is the Floating Icon Group (플로팅 아이콘 그룹; ja フローティングアイコングループ, zh 浮动图标组 / 浮動圖示組, fa گروه نمادهای شناور). The docs and our talk use the terms; the program's words name each thing ("the folders card", "the navigator") and only where they called a widget a window are they changed (the equaliser's bands, Classify, the recent files and favourites lists, the navigator's help); names in the code stay, their comments follow.
- Consequences: SPEC §D17; the language packs, README, manual and site; RV-300.

## D-367: RFC-0010's Keys: WASD As The Arrows, Q Closes, C / X / Z For The File On Screen

- Date: 2026-11-18
- Status: Accepted (owner 2026-11-18: "추천대로 진행. 4번은 굳이 그런거 넣지 말고 새 키 기준으로 해요. 기존 설정을 강제로 덮어쓰거나 고치거나 할 필요는 없고, 설정파일에서 없어지거나 변경된 것들은 기존 것들 없애고 새 걸로 바꾸고, 그대로 유지된 것은 기존 값 그대로.")
- Context: RFC-0010 r3 proposed a new default layout: the left hand's WASD / Q / E kept clear, one key to copy, move and undo the file on screen, and the letters those took moved elsewhere; it asked whether a "new / old layout" choice was wanted.
- Decision: the new keys are the defaults; no choice of layouts. `close_widget` (Q, new) closes the widget on top through Esc's chain and never ends the program; a field being typed in keeps its Q. `copy_to_default` / `move_to_default` (C / X, new) are G C C / G M M (`foldercard_put_default`: the folders card's default folder; none set, the card opens); a page inside an archive is not moved (said). `undo` gains Z; a held key (Windows' auto-repeat, the PAL's new `key.repeat`) copies, moves or undoes once, and Z waits while a copy or move job runs. A / D are Left / Right (pages; a film's seek first; a text's screen), W / S Up / Down (the volume; a text's lines). Moved: zoom R / V, turn Y / Shift+Y, mirror B / Shift+B, layout N, the first page alone Shift+N, fit lock Shift+L, the file list L, help H, the slide show U, mute M; a film's sound track R, subtitle B / Shift+B (its list), subtitle sync U / Shift+U (Ctrl+U / Ctrl+Shift+U a tenth, Alt+U reset); a text's autoscroll Space, wrap U, encoding N, reload Ctrl+R. Actions with no button or menu row keep a chord: the shape Ctrl+Shift+A, nearest pixels Shift+J, the archive's names Alt+N; the spreads' switch (on the Toolbar) has no key. E stays Edit (D-331), J the grid (D-362), Esc quits (D-340), F2 / Ctrl+M rename.
- Consequences: 1.48's defaults go into `rubraview_default_keymap_retired`, so a keymap.ini row still holding one takes the new keys and a row the user changed stays; new actions come in on keys the old rows gave up (`add_missing`); Settings › Keys' defaults put everything back as shipped. The default keymap is two literals joined once (past C's 4095). test_default_keymap, test_keymap; the manual; the 5 language packs; RFC-0010 phases 3 and 4 still to come.

## D-368: The Keys By Keyboard Row Filtered And Searched; Ctrl+R On A Picture Turns The Shuffle

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19: "셋다 진행 바랍니다", on the three next steps proposed: RV-281, RV-290, the keys view's modifier filter and search).
- Context: R328 left RFC-0010 §4.8's modifier filter and search out; RV-290: Ctrl+R (`media_repeat_cycle`, in `[playback]`) did nothing on a picture, whose only order setting is the shuffle (RV-288).
- Decision: `rubraview_keyrows_filter` (keyboard.c) filters `rubraview_keymap_rows`'s lines in place: modifiers by `rubraview_keymods_pass` (all, alone, Shift, Ctrl, Alt, combined: two or more), a search by the host's `keep` (settingswin.c: the combination's name, the action's words translated or English, its name; `rubraview_text_has`, ASCII letters folded). The headings stay under a modifier filter with `left_out` (bound combinations taken away; a key with nothing on it is no combination); under a search a row with nothing found goes. The two are settings (`keys.row_mods` choice, `keys.row_find` typed as a path is, but no folder looked for, no Browse). Ctrl+R in `[image]` is `toggle_shuffle`; a film's and an animation's chains ask `[playback]` first, so they keep the cycle; the default keymap's shadow test names the pair.
- Consequences: R329, R330; `test_keyboard`, `test_default_keymap`, `test_settings_doc`, `test_ui_settings` (T478); VM T479. The flowing columns of §4.8 stay out (a line a combination).

## D-369: The Open-File Screen Runs Programs And Opens Documents Apart From Rubraview

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, RV-304, quoted in R331). Replaces D-258's and D-268's refusal of programs ("a program is not run from here").
- Context: D-258 sent a file the viewer does not show to Windows' default verb but refused programs, scripts and the types Windows calls dangerous; the owner wants them run, as Explorer's double click does, outside archives, each living on when Rubraview ends.
- Decision: `rubraview_shell_launch_kind` (filemanage.c) picks how: exe and com `CreateProcessW` (`CREATE_BREAKAWAY_FROM_JOB`, again without it when the job refuses; a new process group, no handles inherited, the file's folder current); ps1 `powershell.exe -NoLogo -Command` with the command of Explorer's "Run with PowerShell" (`SystemFileAssociations\.ps1\Shell\0`: the policy left alone when AllSigned, else Bypass for that process; the path in single quotes, each doubled), started as a program is (VM T481: the VM's .ps1 opens in Notepad's app and has no PowerShellScript class, so the verb `0` was not found); a downloaded ps1 (a `Zone.Identifier` stream) is not run that way but opened as Windows opens it; everything else (bat, cmd, msi, msix, lnk, docx ...) `ShellExecuteExW` with the default verb and the file's folder. A program refused by CreateProcess (one asking to be administrator) and any file with a `Zone.Identifier` stream go through ShellExecuteEx, so UAC asks and Windows' warning for a downloaded file shows. Nothing is waited on. Several opened at once run their programs too, twenty at most as before. Files inside archives have no path to run and keep their "look inside the archive" line. `AssocIsDangerous` is no longer asked.
- Consequences: R331; `test_filemanage` (T480); VM T481. ShellExecuteEx's children cannot leave a job Rubraview may be in (only CreateProcess can); Rubraview makes no job of its own, so they outlive it.

## D-370: Previous Versions From The Shadow Copies' Devices (RV-281 Phase 3)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-14, RV-281's plan, phase 3 after its spike; the owner, 2026-11-19: "셋다 진행 바랍니다").
- Context: the spike on the VM (2026-11-19, a shadow made by `Win32_ShadowCopy.Create`): `FSCTL_SRV_ENUMERATE_SNAPSHOTS` on `\\localhost\C$` and `\\127.0.0.1\C$` failed with ERROR_INVALID_FUNCTION even elevated, and `@GMT-` paths were not found; the volume's `IOCTL_VOLSNAP_QUERY_NAMES_OF_SNAPSHOTS` answered an administrator only (5 for the user); reading `\\?\GLOBALROOT\Device\HarddiskVolumeShadowCopyN\Users\...` gave the old content to the user, not elevated.
- Decision: the tab, for one file, finds the versions by opening the file in shadow devices 1, 2, ... (a device present without the file counts as found; stop 256 past the last found, at 2048, or after 1.5 s), keeping those on the file's volume (the serial); listed newest first, one of each time and size, none the same as the file now, with the time the file was last changed in it and its size (Explorer's columns). Open copies the version to `%TEMP%\\rubraview-versions\\N` and shows the copy (the viewer could not show the device path itself, VM T483); Copy... (a folder picked) and Restore... (the file's own folder) go through the copy job, whose question comes before a file is replaced and whose replace recycles the old one. A folder's versions and File History's copies are left to Windows' own window (none on the VM to test).
- Consequences: R309 phase 3; `test_fileprops` T482; VM T483. Rubraview needs no administrator rights for the tab; a shadow device numbered past 2048, or more than 256 apart from the one before, is missed.

## D-371: proven_c_lib v0.119.0 Vendored (RV-291)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19: "프로븐 씨 라이브러리 다시 벤더링 바람."; RV-291 asked for v0.115.0 at the next update).
- Context: `vendor/proven` held v0.114.0 (D-336). Upstream's latest tag is v0.119.0 (`eb852acf`); between them, in the parts taken (base, platform, crypto): the ChaCha generator's key erasure and fork reseed, `proven_random_fast_bytes`, `proven_random_fork_generation`, the AES-CTR generator, the decimal reader's exponent; the WebSocket change RV-291 named and the DEFLATE / Zstandard / Brotli work are in `net/` and `codec/`, which are not taken.
- Decision: the copy is replaced as D-336 did: the directory emptied but `VENDORED.md`, `git archive v0.119.0 include src platform crypto LICENSE THIRD_PARTY_NOTICES.md` unpacked, every file checked against the tag (`diff -r`: identical); eleven files changed. No source of Rubraview's or FultaArc's changes: neither seeds a generator nor calls the new functions.
- Consequences: the gate's host tests (FultaArc's archive tests with this copy) and `make win64` stand for it; VENDORED.md names the snapshot.

## D-372: One Notice A Job: The Job's Window, Not A Card Beside It (RV-305)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, quoted in R332).
- Context: since RV-289 / RV-292 the copies, moves, extractions and compressions run in processes that show their own windows, but the main window still drew RV-268's progress card for an extraction or a compression and said a copy's start and end at the top.
- Decision: `draw_progress_card` skips `PROGRESS_ARCHWORK` (an Explorer request was skipped already); the archive work's end line and the copy job's start and end lines go to the log (`app_log`) unless the job is the file on screen's quiet copy (`viewer_page >= 0`), which has no window and is said as before; Esc still stops the work; the archive written again here (`PROGRESS_ARCEDIT`, a thread of the viewer's) keeps the card; RV-240's what-next card after an extraction stays (a question the job's window does not ask).
- Consequences: R332; VM T485.

## D-373: The Registry's Default Verb Started By Rubraview; Windows 11's Explorer Menu Out Of The Lists (RV-306)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, quoted in R333).
- Context: D-369 opened a document with ShellExecuteEx's default verb; RV-279 (D-345) already reads a file's verbs from the registry for the right-click list and runs their command lines itself. The Explorer menu row (Windows 11's) can only show Windows' items in a Win32 popup, not Windows 11's own menu.
- Decision: `rubraview_pal_shell_open_file`, for the shell kind and a file with no `Zone.Identifier`, lists the verbs (`rubraview_pal_shellverbs_list`, one file) and runs the default one (`is_default`) when it has a command line (`rubraview_pal_shellverbs_run`); `run_line` now starts it out of Rubraview's job (`CREATE_BREAKAWAY_FROM_JOB`, again without it when refused) in a new process group; otherwise ShellExecuteEx as before (no association: Windows' Open with). The boxes document's ten `explorer_menu` rows are removed; `explorer_menu` stays an action (check-actions' INTERNAL) for keymap.ini and one's own boxes file; `explorer_menu_classic` and Shift's right click stay.
- Consequences: R333; `test_boxes_doc`; VM T486.

## D-374: The Apps' Windows 11 Items Read By The Child, Drawn In Rubraview's List (RV-308)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, quoted in R334).
- Context: D-373 took out the Explorer menu row, whose child drew Windows 11's package items above the classic menu in a Win32 popup. The owner wants them back, in Rubraview's own drawing, and the slow COM part apart from the quick registry part.
- Decision: the child gains `pkg-list` (the packages' `FileExplorerContextMenus` commands for the files, each class made on its own thread within PACKAGE_WAIT_MS as before, their state and title asked; a subcommand one level down as "Parent › Child"; lines `A<TAB>key<TAB>e|d<TAB>title`, key "{CLSID}" or "{CLSID}/k", `rubraview_pkgcmd_line` / `rubraview_pkgcmds_read`) and `pkg-run:<key>` (that class made again alone, the command or its k-th subcommand invoked on the files, the process held as the menu's was). The boxes document's lists of a file get `explorer_apps` (Apps' items (Windows 11)) before Classic Explorer menu; chosen, the list stays open in `ctx_pkg_mode` and shows a note while `rubraview_pal_shellhost_ask("pkg-list")` is answered (polled each pass, `explorer_apps_poll`; 20 s at most), then the items (`CTX_PKG_BASE + i`), a disabled one dimmed; read once a type (extension, or a folder) a run. The registry's verbs stay in the list as they were.
- Consequences: R334; `test_shellverbs`, `test_boxes_doc` (T487); VM T488. The first read of a type waits for the apps' COM objects (seconds on the VM); the items are the first file's, for all the files, as Explorer's.

## D-375: A Batch Result Keeps Its Own Name (RV-309)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, from an outside review: "AI의 다음 평가를 보고 수정해 줘요").
- Context: `rubraview_batch_run` resets its arena before each file (§3.11, what bounds a run's memory), and the `output_name` it put in `out_results` pointed into that arena: read after the run, the first of two names ("one_small.png") had become "four_small.pn". The tests read the names as each file was processed, not after; the CLI asks for no results, so no output name it uses was touched.
- Decision: `rubraview_batch_item_result_t` holds the name (`name[RUBRAVIEW_BATCH_NAME_MAX]`, 1024 bytes; a longer one cut on a character's start) and `output_name` points there; `result_keep` copies each result. The arena stays reset per file.
- Consequences: `test_batchrun` reads both names after the run returned and after the arena is used again (T489). A results array costs 1 KB a file more.

## D-376: The Plain Flip Chain By Default, The Waitable One By RUBRAVIEW_PACING_WAITABLE (The Late Frames)

- Date: 2026-11-19
- Status: Accepted (the owner, 2026-11-19: "일단 RV307만 보류하고 다른 것 처리하고 진행"; the backlog's late frames, seen since 2026-11-07).
- Context: T479 showed Ctrl+R's notice a press behind. VM T490 (media log: the notice said and its first frame presented within 2 ms; shots every 0.1-0.2 s): on the waitable chain (D-269) the 2nd and 3rd notices reached the screen about 1.5 s after their frame was presented; on the plain flip chain (`RUBRAVIEW_PACING_OLD`) every notice was on screen at the first shot. Variants on the waitable chain: no wait before the frame showed the frame presented before the last one; a latency of 2 was worse; presenting the last change three times more helped once (0 to 0.3 s) and not the next run. The plain chain measured again on a busier VM: 0.3 to 0.5 s, Present itself waiting 120 ms for the refresh. D-269 / D-270's gain for films was never measured on a real PC.
- Decision: the swap chain is the plain flip chain unless `RUBRAVIEW_PACING_WAITABLE` is set (it was the waitable one unless `RUBRAVIEW_PACING_OLD`); on the waitable chain the last change is presented three more times a refresh apart. D-270's picture chosen for when it is seen applies on the waitable chain only, as before. The media log says when a notice is said and when its first frame is drawn and presented.
- Consequences: VM T490. To decide again on a PC with a graphics card: the notice's delay and a film's dropped frames, both chains.

## D-377: A Text Setting's Kind In The Document, Its Ways In One Table (RV-311)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, the plan `docs/plans/active/2026-11-19-RV-311-settings-kinds.md` confirmed with its answers: the rows' look kept and made the same, the kinds first; quoted in R335).
- Context: `path` stood for folders, free text, a pattern, fonts and a search; the window told them apart by section and key names in six places, and missed some: the places' faces (Title bar's name, menus, names, lists, buttons, this window) were checked as folders, and G'MIC's "gmic.exe or its folder" as a folder only.
- Decision: the document's six words; `TEXT_WAYS` (browse, must be there, folder only, the five sentences) the only place a kind's behaviour is written; every `font` opens the picker; a `file` is browsed as a file and kept when a file or a folder is there; quotes and outer spaces are trimmed from what must be on the disk only (a command or a colour keeps them); `search` applies as typed. `check-settings` and `check-lang` know the words.
- Consequences: R335; `test_settings_doc`; VM T490. Next in the plan: applying by table, the files apart (RV-310).

## D-378: Typed Numbers By One Function, The Settings Applied By Table (RV-311)

- Date: 2026-11-19
- Status: Accepted (owner 2026-11-19, the RV-311 plan; "정수값과 실수값 같은 것도"; quoted in R336).
- Context: a typed number was read in the window (a comma, `strtod`) and cut to its range without a word; an int took a fraction. `settings_apply_rest` held about 200 lines, each change found by a `static last_` value of its own, written one way here and another there.
- Decision: core `rubraview_setting_number_typed` (`RUBRAVIEW_NUMBER_OK`, `_CLAMPED`, `_NOT`) and `rubraview_settings_print` (a fingerprint of the values of the settings named, "section.key ..."); the window's typed number uses the first and says a clamp. `settings_apply_rest` is `ap_every_pass` (copied every pass) and the table `APPLY` of thirteen rows (`ap_fit`, `ap_layout`, `ap_spreads`, `ap_listing`, ...), each called the first time and when its fingerprint changes. A fingerprint, not the per-value revisions: Revert and another window's file change values without them. `check-settings` checks the table's names.
- Consequences: R336; `test_settings` (T492); VM T491. Adding a setting that acts on a change is a function and a row.

## D-379: Ints And Floats Apart: A Float Is Fixed-Point At Its Step's Decimals (RV-311)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20: "정수형과 실수형(고정소수점)을 구분해야 하지 않을까요").
- Context: every float was shown with one decimal whatever its step: the film adjustment's exposure (step 0.05) and gamma (step 0.01) were shown cut ("1.07" as "1.1"), the step-1 floats as "3.0"; a typed or stepped float could be kept as 0.30000000000000004; the number box typed two decimals for all.
- Decision: `rubraview_setting_decimals` (an int 0, a float the decimals of its step: 0.01 → 2, 0.05 → 2, 0.1 and 0.5 → 1, 1 and 5 → 0); `clamp_to` keeps a float rounded to them after its step (every set and every read from the file); `rubraview_setting_number_text` writes a value with them, and the slider's value, its room, the number box and the range said use it.
- Consequences: R336's numbers; `test_settings` (T492).

## D-380: settingswin.c Taken Apart; Rubrapack 0.60.0 (RV-310, RV-311)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20: "남은 단계를 처리 바랍니다. 각 파일들을 분리해 주세요."; RV-311's plan, step "files apart"; an outside review's RV-310).
- Context: `settingswin.c` held about 4,060 lines: the window, the font picker, the one-of-many list used far beyond Settings with the lists' sorting, and Settings › Keys (its tables, the keys by row, the keyboard picture).
- Decision: moved as they were, nothing else changed: `fontpick.c` (417 lines), `chooser.c` (845; `settings_event` no longer static, declared in app.h), `settings_keys.c` (386; its table text as `keys_table_row`, what the window uses of it in `settings_keys.h`: the four view flags, the rows, `keymap_row_binding`, the keyboard's click, dot and drawing), `settingslook.h` (the window's colours); `settingswin.c` is 2,428 lines. Checked by the old file's lines sorted against the new files' (only the dropped `static`s, the headers and `keys_table_row`'s head differ), the gate and the VM (T493). The gate on the day also asked for Rubrapack 0.60.0 (R314): its vendored files are unchanged since 0.59.0; VENDORED.md, THIRD_PARTY_NOTICES and the built-in notices name it.
- Consequences: RV-310 done; RV-311's plan done (the kinds, the numbers, applying by table, the files).

## D-381: proven_c_lib v0.119.1 Vendored

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20: "proven c lib 벤더링하고, 릴리즈 부탁드립니다.").
- Context: `vendor/proven` held v0.119.0 (D-371); upstream's newest release is v0.119.1 (`bbabaf2a`), the one Rubrapack 0.60.0 takes: two fixes found by Rubrapack's review (the ChaCha counter at the wrap with the reseed every MiB on AVX2, the `%e`/`%g` digits' room check) and the vector keystream wiped with a barrier.
- Decision: replaced as D-336 did (the directory emptied but VENDORED.md, `git archive v0.119.1 ...` unpacked, `diff -r` against the tag: identical); five files changed; nothing of Rubraview's or FultaArc's changes.
- Consequences: the gate's host tests, `make win64`; released in 1.51.0.

## D-382: What Follows A Job Is The Job's Window's (RV-312)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20, quoted in R337).
- Context: after RV-305 an in-viewer extraction still raised RV-240's card (Open it here, Show in Explorer, Close) that held every key until answered, a locked archive's password field in the main window, and D-267's card for an older split's parts when the job's window was closed.
- Decision: jobproc's window keeps where the work went (`dest`, and `dest_file` for a new archive) and, ended, draws Open it here and Show in Explorer left of Close (`pw_where_went`: `rubraview.exe --browse <folder>` started apart, handed over to the viewer; `rubraview_pal_shell_reveal` / `_open_folder`); a password stop of a non-quiet extraction keeps the job: the window shows a hidden edit field (`editbox`, the window's text input on) and Extract, which restarts the worker at the archive it stopped at (`A.at`), Close sends the end as before; an older split's question shows the window first. archwork no longer sets `extract_done` and, for a non-windowed job, logs "is locked: not extracted" instead of asking. `--browse` of a folder opens the open-file screen there (out of an archive's tree first). Windows made by a helper process (`rubraview_pal_window_helper_process`, called by jobproc_main) carry a property, and a hand-over (`rubraview_pal_instance_send_request`, `_hand_over`) takes the first window of the class without it: on the VM the job's window on top took the --browse of its own button.
- Consequences: R337; VM T494. RV-240's card's drawing is left unused; Explorer's own extractions keep extractwin (D-335); the file on screen's quick copy keeps its short notice (RV-297).

## D-383: Column Boxes, Deleting For Good, Sliding Rows, The Folder Window's Start (RV-313)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20, quoted in R338).
- Context: the clash window had only per-row ticks; anything a job removed went to the Recycle Bin; the open-file screen's two top rows cut off what did not fit; the folder dialog opened where Windows last was.
- Decision: `rubraview_fileop_ticks_of` / `_ticks_pressed` decide a column box's look and what a press makes it (all ticked unticks, otherwise ticks all); clashui draws the boxes under the column words with a line under the head. `rubraview_fileop_t.deletes_for_good` sends removals through `discard` (fs `remove`) and an overwrite through the new fs `replace_deleting` (ReplaceFileW without a backup); a same file's source deleted is `DID_DELETE_SOURCE`; items carry `gone_for_good` over the job wire; the viewer pushes no undo for a deleted source and logs that replaced files were deleted. The switch is the job's window's (`for_good_set`), per job, off at each start; the window's answers now wrap downward in two rows. The rows slide by `picker_places_scroll` / `picker_tools_scroll`, clamped by `rubraview_scrollbar_clamp` to what each holds (`picker_strip_scroll`); a left press there begins `strip_press` and acts on release unless moved 6 px; the wheel over them slides 80 px a notch. `browse_start_dir` gives the dialog's `default_dir` (IFileDialog SetFolder) when the folder in hand is a real folder.
- Consequences: R338; VM T495. Deleting for good is not remembered, so it is chosen on purpose each time.

## D-384: The Choosing Window Is Rubraview Itself, In A Process Of Its Own (RV-314)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20: the plan, then approach B over A).
- Context: 19 places asked Windows' dialogs. Approach A (the open-file screen's state split out of `app_state_t` into a `pickview_t`) measured at 29 files and the shared edit box's 419 uses; approach B reuses the screen whole.
- Decision: `choose_ask` writes a `rubraview_choose_request_t` (mode, id, the window answered to and the one opened over, title, start folder, name, up to 16 kinds) as a jobwire message, in hex on the command line of `rubraview.exe --choose`, started apart; the process takes it in wWinMain (`choose_mode_take`), skips the command line's launch and hand-over, the job notes, settings, layout and history writes, marks its windows helpers (RV-312), and opens the screen at the start folder, sized 980 x 700 over the asker (`rubraview_pal_window_place_over`). The screen's listing keeps folders and the kind's files (`rubraview_choose_shows`); its bottom row is Windows' window, Cancel, Choose / Open / Save at the right, the kind and the save name at the left (an editbox); a file activated answers (or fills the name). The answer (`rubraview_choose_put_answer`, Windows' separators) goes to the asker's main window by WM_COPYDATA (`IPC_CHOOSE`), queued and taken by `choose_pump` once a pass, which calls the asker's callback; the callers moved their after-dialog code into callbacks that check what asked is still there. Settings › General's Windows' dialog for Open keeps Windows' Open.
- Consequences: R339; VM T496. Its size is not remembered (it writes no layout). A chooser killed without answering leaves its asker waiting until the next ask.

## D-385: A Choice Sent Only To An Asker Still There (RV-314)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20: "원래 창은 그냥 모달리스 상태로 키보드 입력이 가능한 것으로 하고, 메시지가 오면 그걸 입력창에서 받아서 그걸로 값을 대체 ... 확인을 누르면 원래 어머니 프로세스가 살아있는지 확인하고 경로명을 메시지로 보내는 것으로. 취소일 때에는 취소 메시지 전송").
- Context: D-384 already left the asker modeless and put the answer into its box; a choice for an asker that had closed was sent into nothing and the chooser closed.
- Decision: before a choice is sent, `rubraview_pal_window_alive` (the window there, and answering WM_NULL within 2 s); not alive, or the send failing, the chooser stays and says so (Cancel closes); a cancel is sent as before.
- Consequences: R339 amended; VM T498.

## D-386: Windows At The Screen's Scale; A Page That Scrolls And Buttons That Wrap (RV-315)

- Date: 2026-11-20
- Status: Accepted (owner 2026-11-20, quoted in R340).
- Context: windows were created at their pixel size whatever the screen's scale (a 600 x 230 job window at 150% held text 1.5 times as large, so it overlapped); the job and extraction windows put their buttons at fixed places from the bottom.
- Decision: `rubraview_pal_window_create` resizes a new window (not a tool window) by GetDpiForWindow / 96, within the monitor's work area. `dlgpage.c` gives small windows a page: `dlgpage_width` (less the bar), `dlgpage_end` (the content's height: a bar drawn as the clash window's, the scroll kept within), wheel, press, held and release on the core scrollbar; `dlgpage_buttons` lays buttons by the core `rubraview_flow_inline` (RV-248) with each row moved against the right. The job window (jobproc), the extraction window (extractwin: "Close when done" on its own row above the buttons) lay out from the top with the foot at the window's foot when there is room, else after the rest; the Compress window's foot grows with its rows; the clash window's foot from the rows its answers make.
- Consequences: R340; VM T500. The other windows (settings, properties, information, log, Batch, Edit, lists, subtitles) get the scale at creation; their own narrow layouts are left to RV-316.

## D-387: The Remaining Outer Windows Scroll, Wrap And Fit When Small (RV-316)

- Date: 2026-11-21
- Status: Accepted (owner 2026-11-20, quoted in R340).
- Context: after D-386, the other outer windows still cut off rows, buttons, or footers when resized narrow or short on the VM, and proportional labels truncated early because `files_fit_text` estimated widths with a fixed-pitch factor (`width / (size * 0.56)`).
- Decision: `dlgpage_end_in` places a page scrollbar in arbitrary sub-rectangles (with `dlgpage_end` delegating to `(0, 0, w, h)`), while `scrollbars.c` adds `RVSB_HELP` and marks `batch_dirty` and `names_dirty` during scrollbar drags. Information (`infowin.c`: `info_foot_height` via `rubraview_pal_render_measure_text_wrapped`, dynamic `info_visible_rows`) and Keys help scroll with their footers wrapped; Properties, Edit, Batch, Names, Subtitles, Log, and Font picker scroll and wrap their tabs, toolbars, or action rows cleanly; Files fits its bar and tool controls; Settings (`settingswin.c`, `settings_keys.c`, `chooser.c`) compacts and wraps its top action buttons (`bh = ch`, `settings_content_top`), updates `avail_px` and `chooser_open_setting` via `settings_row_y`, clears its tooltip and re-converges `content_col` on resize, wraps the keyboard keymark legend with `rubraview_flow_inline`, and keeps valid panes and scroll when narrowed/shortened (`test_ui_settings`: `28x6` and `26x5`). For proportional UI controls across `fontpick`, `propswin`/`propsec`/`propsver`, `logwin`, `popups`, `fileswin`, `editwin`, `panel`, `batchwin`, `subtitles`, and `settingswin`, `fit_text_measured` (`lists.c`, `app.h`) truncates via `rubraview_pal_render_measure_text` UTF-8 binary search instead of monospace estimates.
- Consequences: R340; T502, VM T501. A screen scaled above 100% still awaits verification on a hiDPI display (the VM runs at 100%).

## D-388: Mobile-RDP Two-Row Open-File Top Bar & Two-Column Favourites Popup (RV-317)

- Date: 2026-11-21
- Status: Accepted (owner 2026-11-21, quoted in R341: single `★ Favourites ▾` button integrating Places in a full-window 2-column popup, `Select ▾` highlights active `Individual`/`Range`, star toggle at top of left column in popup, complete before D-334).
- Context: the open-file screen (`picker`) and `--choose` top chrome used three dense rows (126 px at 100%), truncated ancestor breadcrumbs with a middle `…` chip when narrow, packed secondary selectors inline into a single strip without explicit scroll arrows, and kept a separate `Places` row. On mobile RDP screens with touch input this consumed vertical space, made horizontal panning and full path copying awkward, and presented too many small top-level targets.
- Decision:
  - **Two-row `48 + 48 px` header (`PICKER_CRUMB_HEIGHT`, `PICKER_TOOL_HEIGHT`)** with minimum touch chip width `44 px` (`picker_chip_width`).
  - **Core pure layout helpers (`include/rubraview/picker.h`, `src/core/picker.c`)**: `rubraview_hstrip_layout`, `rubraview_hstrip_step`, `rubraview_hstrip_hit_arrow` compute clamped horizontal strip offsets and left/right overflow arrow boxes (`PICKER_STRIP_ARROW_W = 38.0`); `rubraview_favpop_place` and `rubraview_favpop_hit` lay out and hit-test the full-window two-column popup below Row 2 (header with `Manage...` and `✕`, left column with sticky `☆ Add current folder` / `★ Remove current folder` toggle + scrolling favourites, right column with scrolling `Recent`, `PC`, special folders and drives).
  - **PAL D2D clip primitives (`pal_render.h`, `pal_render_d2d.c`)**: `rubraview_pal_render_push_clip` and `rubraview_pal_render_pop_clip` (`PushAxisAlignedClip` / `PopAxisAlignedClip` with non-negative rect clamping) prevent overflowing strip chips from painting over `‹` / `›` arrows, navigation buttons, `✎`, or Basket icons.
  - **Row 1 (path bar)**: Left-fixed `◀ ▲ ▶` (`44 px`); middle scrollable breadcrumb strip holding **every** hierarchy segment from `PC` to the current folder (auto-scrolled rightmost on `picker_navigate_to`); right-fixed always-visible `✎` Edit Path button (`46 px`, `0xE70F`) opening full-width inline path edit (`rename_is_path`) with `OK`, `Copy` (`RENAME_BTN_COPY` copies full path + OSD), and `Cancel` over an opaque bar (`0xFF101010` backdrop + `0xFF242424` idle buttons, clamped for narrow widths such as `520 px`).
  - **Row 2 (toolbar + Basket)**: Six compact items (`★ Favourites ▾`, `☐ All`, `Select ▾`, `<Sort> ▲/▼ ▾`, `View ▾`, `Filter` — `Filter` omitted inside a book) + right-fixed Basket icons. `Select ▾` (`CHOOSE_PICKER_SELECT`) unifies `Individual`, `Range`, `Same type`, `Media`, `By extension...`, `By shape...` and highlights with the active mode name (`Individual ▾`/`Range ▾`); `<Sort> ▲/▼ ▾` (`CHOOSE_SORT`) unifies `Rising ▲` / `Falling ▼` with all sort columns; `View ▾` (`CHOOSE_PICKER_VIEW`) unifies `Tiles`, `Details`, `Viewer's files`, `Every file`; `Filter: <text> ×` has a `34 px` right-edge touch clear zone (`picker_filter_clear_rect`).
  - **Full-window popup (`favpop_*`, `RVSB_FAVPOP_LEFT` / `_RIGHT`, `draw_favpop`)**: independent scrollbars, mouse wheel per half, vertical touch drag (`favpop_drag_x0`/`y0`), and keyboard `Esc` close.
  - All five language packs (`ko`, `ja`, `zh-Hans`, `zh-Hant`, `fa`) updated for the 12 new UI strings and 4 removed stale strings (`check-lang.py` PASS).
- Consequences: R341; T506 (host `test_ui_browse`), VM T507 (wide/narrow mobile widths, `‹` / `›` arrows, ancestor breadcrumb navigation, inline Edit Path + Copy + opaque bar at 520 px, 2-col Favourites popup, `Select`/`Sort`/`View`, `Filter: <text> ×`, Korean UI, `--choose`). Note: `rubraview_picker_crumbs_first` remains in `picker.h` with existing unit coverage alongside the new full-hierarchy strip helpers.

## D-389: SDR 8-bit Planar YUV GPU Offload (D-334 follow-up)

- Date: 2026-11-21
- Status: Accepted (owner 2026-11-21, quoted in R342: skip GPU SDR shader on WARP software adapters by default with `RUBRAVIEW_SDR_GPU=0|1` override; support 8-bit `4:2:0`, `4:2:2`, and `4:4:4` planar YUV; automatic activation with no new Settings toggle).
- Context: when FFmpeg decodes SDR video on the CPU (software-only codec or GPU decoding off), `sws_scale` converts planar YUV to BGRA on the processor and uploads 4 bytes per pixel every frame, whereas D3D11 already has a shared keyed-mutex texture pipeline and HLSL pass for HDR tone mapping (`pal_hdr_d3d11.c`). On a software WARP adapter (like the VM's Microsoft Basic Render Driver), running a pixel shader in software CPU emulation is heavier than SIMD `sws_scale` (VM measurement on 1080p: `15.156 s / 189.5%` single-core CPU with shader forced vs `3.062 s / 38.3%` with `sws_scale`), so software adapters must stay on `sws_scale` by default while hardware GPUs offload to D3D11.
- Decision:
  - **Core YUV reference math & activation policy (`include/rubraview/tonemap.h`, `src/core/tonemap.c`)**: `rubraview_yuv_matrix_t` (BT.601, BT.709, BT.2020), `rubraview_sdr_yuv_coeffs`, `rubraview_sdr_yuv_pixel` (limited and full range with clamping), `rubraview_sdr_gpu_env` (`0` / `1` override), and `rubraview_sdr_gpu_want` (returns true on non-software adapters when override is unset, false on software/WARP adapters by default, and respects `RUBRAVIEW_SDR_GPU=0|1`). No Settings toggle is added.
  - **D3D11 shader pass (`include/rubraview/pal/pal_hdr.h`, `src/pal/win32/pal_hdr_d3d11.c`)**: add HLSL pixel shader `ps_sdr8` and `rubraview_pal_hdr_pass_run_sdr8` uploading three `R8_UNORM` planes (`Y`, `U`, `V`) and drawing through the existing shared keyed-mutex BGRA texture; extract shared `draw_params` helper and extend `plane_ready` with `DXGI_FORMAT` tracking (`R16_UNORM` vs `R8_UNORM`); add `rubraview_pal_hdr_device_is_software` (`DXGI_ADAPTER_FLAG_SOFTWARE || VendorId == 0x1414u`).
  - **Host / Child / FFmpeg integration (`pal_media.h`, `media_host.h`, `media_host.c`, `media.c`, `view.c`, `pal_media_host.c`, `pal_media_ffmpeg.c`)**: replace `rubraview_mhost_info_t.pad` with `sdr_gpu` (`rubraview_media_info_t.sdr_gpu`), initialize `cp->device` in `child_open` whenever `adapter_luid != 0`, set `gpu->shader_device` in `film_open_make` when `rubraview_sdr_gpu_want` holds, reopen `sdr_gpu` films on device reset in `media_reopen_on_new_device`, handle `AV_PIX_FMT_YUV420P`/`YUVJ420P`/`YUV422P`/`YUVJ422P`/`YUV444P`/`YUVJ444P` in `ff_sdr_setup` and `ff_sdr_blit` with seamless `sws_scale` fallback on failure, and apply exact BT.601/BT.709/BT.2020 + range coefficients matching the stream metadata.
  - **Diagnostics & localization (`resources/distribution/lang/{ko,ja,zh-Hans,zh-Hant,fa}.txt`)**: Information › Display reports `our shader on the graphics card (Direct3D 11), 8-bit YUV to BGRA` translated in all five language packs alongside the shared-texture `Into the window` description.
- Consequences: R342; T508 (host `test_tonemap`, `test_media_host`), VM `T509` (default WARP skip, `RUBRAVIEW_SDR_GPU=1` across all 5 planar YUV formats within `1/255` of true RGB, Info window, Seek/Pause/Video Adjust, 8s WARP CPU comparison). Real hardware-GPU CPU savings remain pending measurement on a machine with a physical GPU.

## D-390: Desktop Startup Default and Merged Special Desktop Place (`::desktop`)

- Date: 2026-11-23
- Status: Accepted (owner 2026-11-23, R343: launch into the file browser showing Desktop when started without a file; treat Desktop as a special merged view including Public Desktop and other Desktop filesystem folders while absolute-path navigation shows only that folder; target User Desktop for write operations).
- Context: previously, `general.startup` defaulted to `last_folder` and did nothing when `history.ini` was empty (leaving a blank canvas), and opening Desktop from Places showed only `FOLDERID_Desktop`, omitting shared shortcuts/files in Public Desktop or other shell-visible Desktop folders. Because Rubraview's picker already supports virtual locations (`::pc`, `::recent`) whose entries each carry their real disk `path`, adding a virtual `::desktop` location solves both cleanly without breaking per-file actions or direct directory browsing.
- Decision:
  - **Core virtual place (`include/rubraview/picker.h`, `src/core/picker.c`)**: add `RUBRAVIEW_PICKER_DESKTOP` (`"::desktop"`) and `rubraview_picker_is_desktop`. `rubraview_picker_parent` returns `RUBRAVIEW_PICKER_PLACES`; `rubraview_picker_breadcrumbs` returns `PC > Desktop`; `rubraview_picker_typed_path` treats `::desktop` like `::pc` / `::recent` (never prepending `"::desktop/"`).
  - **Settings & localization (`src/core/default_settings_doc.c`, `resources/distribution/lang/*.txt`)**: extend `general.startup` choices to `blank | last_file | last_folder | file_screen | desktop` with `desktop` as default, and translate `choice "desktop"` in all five language packs.
  - **Startup behavior (`src/app/startup.c`)**: `startup_without_file` opens `::desktop` for `mode == 4` (`desktop`) and also falls back to `::desktop` when `mode` is `last_file` or `last_folder` with empty or stale history.
  - **PAL enumeration & merge (`include/rubraview/pal/pal_fs.h`, `src/pal/pal_fs_common.c`, `src/pal/win32/pal_fs_win32.c`, `src/pal/host/pal_fs_posix.c`)**: add `rubraview_pal_fs_desktop_dir`, `rubraview_pal_fs_list_desktop`, `rubraview_fs_is_desktop_ini`, and `rubraview_fs_merge_listings`. On Windows, `rubraview_pal_fs_list_desktop` enumerates `SHGetDesktopFolder()` (`SHCONTF_FOLDERS | SHCONTF_NONFOLDERS`), filtering to `SFGAO_FILESYSTEM` items whose `SHGDN_FORPARSING` path resolves on disk via `GetFileAttributesExW` (so `.zip` archives flagged `SFGAO_FOLDER` remain files, virtual CLSIDs are excluded, and `desktop.ini` files are omitted), deduplicating by `rubraview_path_same`, and falling back to merging `FOLDERID_Desktop` + `FOLDERID_PublicDesktop`. `rubraview_pal_fs_list_places` links the `Desktop` place to `::desktop`.
  - **App routing & writes (`src/app/pickernav.c`, `pickerwin.c`, `opening.c`, `navigate.c`, `chrome.c`, `filework.c`, `choose.c`, `dragout.c`)**: display `Desktop` in window/floating title bars, exclude `::desktop` from starring, persist `::desktop` in `layout.ini` (`[picker] last_dir`), and route directory write/base operations (`picker_write_dir` for `Ctrl+Shift+N`, `Ctrl+V`, playlist creation, basket paste/drop, `Ctrl+L` path edit prefill/base, `target_commit`, `browse_start_dir`, `--choose`) to `rubraview_pal_fs_desktop_dir` (`FOLDERID_Desktop`), while navigating to a real absolute path continues to list only that directory.
- Consequences: R343; T510 (host unit tests `test_ui_browse`, `test_pal_fs`, `test_settings_doc`, `test_ui_settings`), live Windows 11 VM `T511`.

## D-391: Explicit Video Decoder Modes (`windows_ffmpeg` Fallback), FFmpeg `bin` Auto-Resolution, and Failure Diagnostics

- Date: 2026-11-23
- Status: Accepted (owner 2026-11-23, R344: diagnose HEVC `.mp4` playback failure with FFmpeg selected, explain inspection options, and provide a mode that uses the Windows decoder first and falls back to FFmpeg only when Windows cannot decode the file).
- Context: previously, `video.decoder` exposed only `windows | ffmpeg` (where both fell back silently when FFmpeg 9.0 DLLs were available, and `ffmpeg` silently fell back to Media Foundation when FFmpeg DLLs were missing/unloaded — causing HEVC failures to show the Media Foundation Store-extension message even when the user chose `ffmpeg`), `--probe-media` read `"settings.ini"` from the current working directory instead of the resolved `%APPDATA%` / portable config path, `video.ffmpeg_dir` required pointing directly at the `\bin` folder rather than an extracted FFmpeg root, `pal_media_ffmpeg.c` used ANSI `GetFileAttributesA` and unfiltered `avg_frame_rate` across `--media-host`, and runtime video open errors were not logged in the in-app Log window (`Ctrl+Shift+L`).
- Decision:
  - **Four explicit decoder modes (`mediaclock.h`, `mediaclock.c`, `default_settings_doc.c`, `settings.c`)**: replace `windows | ffmpeg` with `windows_ffmpeg | windows_only | ffmpeg | ffmpeg_only` (default `windows_ffmpeg`, migrating `"windows"` -> `"windows_ffmpeg"` via `CHOICE_RENAMES`), backed by `rubraview_decoder_mode_t`, `rubraview_decoder_mode_from_name`, `rubraview_decoder_mode_name`, `rubraview_media_decoder_order`, and `RUBRAVIEW_MEDIA_FAIL_FFMPEG_MISSING` (appended after existing failure codes to preserve wire compatibility).
  - **FFmpeg `\bin` auto-resolution & child/metadata fixes (`pal_media_ffmpeg.c`, `pal_media_host.c`)**: resolve `<video.ffmpeg_dir>` or `<video.ffmpeg_dir>\bin` cleanly for both loading and refusal reporting; switch `GetFileAttributesA` to UTF-16 `GetFileAttributesW`; clamp non-finite / `> 1000 fps` `avg_frame_rate` to `r_frame_rate` or `0.0`; record `folders_serial` in pooled children so changing `video.ffmpeg_dir` invalidates stale children; log last FFmpeg open error into `b->log` inside `child_open`.
  - **End-to-end failure diagnostics (`pal_media.h`, `pal_media_mf.c`, `pal_media_win32.c`, `media.c`, `view.c`, `settingswin.c`, `diagnostics.c`)**: surface per-backend open error strings (`SetCurrentMediaType` `HRESULT` + FOURCC, `avformat`/`avcodec` error, service child probe error) via `rubraview_pal_media_last_error` and `rubraview_pal_media_host_probe_why`, write structured `"media"` entries to the Log window (`Ctrl+Shift+L`), refine Settings › External `{media.ffmpeg}` refusal wording across all 5 language packs, immediately retry a failed media page on `APPLY[]` changes to `video.decoder` / `video.ffmpeg_dir` / `video.ffmpeg_isolated`, and fix `--probe-media` (`diagnostics.c`) to read the resolved settings file path and print the decoder mode and exact technical failure details.
- Consequences: R344; T512 (host unit tests `test_mediaclock`, `test_settings_doc`), live Windows 11 VM `T513`.

## D-392: Breadcrumb Click Reliability, Standalone `Edit path` Button, and Crumb Context Menu

- Date: 2026-11-24
- Status: Accepted (owner 2026-11-24, R345: make clicking each breadcrumb folder segment navigate reliably including drive roots, add a right-click context menu on breadcrumb chips, and separate path editing into its own button instead of clicking empty space along the path row).
- Context: under RV-317 (`R341`), clicking a breadcrumb chip had three defects: (1) Windows drive-root chips (`C:`) stored `"C:"` without a separator (`GetFullPathNameW` resolves bare `"C:"` to process CWD instead of `"C:\"`), (2) non-overflowing breadcrumb strips still armed a horizontal drag at `6 px` pointer jitter and released without navigating, (3) clicking empty Row 1 space beside chips opened the path editor (`picker_path_begin`), and breadcrumb chips had no right-click menu.
- Decision:
  - **Drive-root prefixes & pointer state (`src/core/picker.c`, `src/pal/win32/pal_fs_win32.c`, `src/app/events.c`, `pickerwin.c`)**: retain the separator on Windows drive-root breadcrumb prefixes (`"C:/"`, `"D:\\"`) and normalize bare `"X:"` in `rubraview_pal_fs_absolute`; slide a header strip on pointer drag only when `overflow` is true (`>= 8 px` scaled), validate hits via `picker_crumb_at` (with vertical tolerance on release), and remove empty-area Row 1 click-to-edit along with the `"tap here or Ctrl+L to type a path"` ghost prompt.
  - **Standalone `Edit path` button (`src/app/pickerwin.c`, `render.c`, `timers.c`)**: widen the Row 1 Edit Path button to show icon + `"Edit path"` (`picker_path_edit_labeled` when width `>= 540 px` scaled), keep compact `✎` below `540 px`, and show `"Edit path (Ctrl+L)"` hover tooltip.
  - **Breadcrumb context menu (`default_boxes_doc.c`, `action_words.c`, `ui_ctxmenu.c`, `explorermenu.c`, `popups.c`, `headless.c`, `actions.c`)**: add `context pickercrumb` (`picker_crumb_open`, `picker_crumb_new_window` spawning `--new-instance --browse`, `picker_crumb_copy_path`, `picker_crumb_reveal` opening Explorer on that folder, `file_properties` via `PROPS_FROM_NONE`, `picker_crumb_favorite`, plus Explorer registry/Win11/Classic entries), resolving `::desktop` disk actions to `FOLDERID_Desktop` and disabling disk-only rows on `PC`/`Recent`.
- Consequences: R345; T514 (host unit tests `test_ui_browse`, `test_boxes_doc`), live Windows 11 VM `T515`.

## D-393: Vendor FultaArc v0.1.4 and proven_c_lib v0.119.3

- Date: 2026-11-24
- Status: Accepted (owner 2026-11-24: vendor latest `fultaarc_c_lib v0.1.4` and `proven_c_lib v0.119.3` before packaging and releasing `v1.56.0`).
- Context: Rubraview previously vendored `fultaarc_c_lib` at commit `0dccf16` (2026-11-11) and `proven_c_lib` at `v0.119.1` (`bbabaf2a`, 2026-11-20). Upstream `fultaarc_c_lib v0.1.4` (`e1af87da`) added RAR 1.5 password decryption (`src/rar/rar15_enc/rar15_cipher.c`), CAB LZX block look-ahead and RAR 2-5/CAB mtime support (`v0.1.2`), entry-name control-character sanitization, LZH/Deflate/AZO/AES-NI/ISO/UDF speedups, security and memory-bounds hardening (`d0d0664d`: `fa_wipe`, constant-time comparisons, `max_memory` and overflow guards), and aligned with `proven_c_lib v0.119.3`. Upstream `proven_c_lib v0.119.3` (`47b6ec70`) added overlapping-buffer rejection and bounded lossy writes in fixed-buffer UTF converters (`v0.119.2`, B-046) alongside `codec/` speedups (`v0.119.3`).
- Decision: Replace `vendor/proven/` with clean `git archive v0.119.3` (`47b6ec70`) and `vendor/fultaarc/` with clean `git archive v0.1.4` (`e1af87da`), add `$(FULTA)/src/rar/rar15_enc/*.c` to `FULTA_OWN_SRCS` in `Makefile`, update `VENDORED.md`, `THIRD_PARTY_NOTICES.md`, `ops/resources/resource-index.md`, and `public.manifest` (`fultaarc-cleanroom-rar15-enc3` under `[privacy_allow]`), and regenerate `src/core/notices_text.c` via `scripts/gen-notices.py`.
- Consequences: Verified by host `ops/scripts/gate.sh t2` (ASan/UBSan + fuzz-smoke) and `make win64 -j8` (`objdump` static import check).

## D-394: Open-File Sort Toggles (`Folders first`/`Files first` & `▲`/`▼`), Single-Boundary Column Resize & Drag-to-Reorder

- Date: 2026-11-24
- Status: Accepted (owner 2026-11-24, R346: add a `Folders first`/`Files first` toggle and dedicated `▲`/`▼` sort-direction toggle on the open-file top bar, fix Details column divider resize so only the dragged vertical boundary moves, and fix header drag-to-reorder).
- Context: under RV-317 (`R341`), sort direction (`Rising ▲` / `Falling ▼`) lived inside the Sort dropdown and folders were hardcoded before files in both `rubraview_picker_sort_order` and `picker_navigate_to`'s default `as_folder` pass. Meanwhile, `picker_columns_motion` (`render.c`) resized only `g_col_w[edge]` while columns laid out right-to-left (shifting every column left of the divider and triggering `DROP[]` at `Name < 240`), `events.c:193` gated column motion behind `picker_details(app)` (leaving header drags dead in Tiles view), left-button checks were missing, and `picker_columns_release` aborted whenever the pointer released outside `[c->x[k], c->x[k] + c->w[k])` or without edge clamping, with no live drag/drop visual indicator or immediate settings flush.
- Decision:
  - **Core sort & column geometry (`include/rubraview/picker.h`, `src/core/picker.c`)**: add `rubraview_picker_sort_order_ex(..., bool folders_first, ...)` and stable `rubraview_picker_partition_order` (always keeping `..` at index 0), plus pure testable helpers `rubraview_picker_cols_layout`, `rubraview_picker_cols_left_of`, `rubraview_picker_cols_resize` (constant-sum adjacent boundary resize for `left_col > 0`, `240 px` `DROP[]` guard when `left_col == 0` with droppables visible), `rubraview_picker_cols_drop_slot`, and `rubraview_picker_cols_reorder` (direction-aware target slot, out-of-bounds clamping, auto-dropped hidden column preservation).
  - **Top bar & settings (`default_settings_doc.c`, `settingswin.c`, `app.h`, `pickerwin.c`, `pickernav.c`, `chooser.c`)**: add wired boolean `files.picker_folders_first = true`; split `PICKER_TOOL_SORT` (`<Key> ▾`, columns only in `chooser_open_sort`), `PICKER_TOOL_SORT_DIR` (`▲`/`▼` single-click toggle), and `PICKER_TOOL_FOLDERS_FIRST` (`Folders first`/`Files first` single-click toggle), applying immediately in both `as_folder` and explicit column sorts and localizing the OSD feedback via `T("Rising")` / `T("Falling")`.
  - **Column rendering & input (`render.c`, `events.c`)**: run `picker_columns_motion` whenever `app->picker_open`, gate header press/release on `RUBRAVIEW_MOUSE_LEFT`, draw header divider handles and active drag/accent drop-line indicators, hash column widths/order/drag state in `scene_signature`, and persist via `settings_write_if_changed(app, false)`.
- Consequences: R346; T516 (`test_ui_browse`, `test_settings_doc` under ASan/UBSan), `check-lang.py`, `check-settings.py`, `gate.sh t2`, `make win64`, and live Windows 11 VM `T517`.

## D-395: Unified Movable/Resizable Inline & Titled Edit Controls (`ui_card` + `editbar`)

- Date: 2026-11-25
- Status: Accepted (owner 2026-11-24, R347: unify titled and titleless text-input widgets with inline rectangular `[ ✓ ]`/`[ ✕ ]` buttons, move grip on titleless bars, text clipping, and in-window move/resize including Settings).
- Context: previously, text inputs in the open-file address/filter bar (`rename_is_path`, `rename_is_filter`) and titled modal/modeless cards (`draw_rename_box`) placed hanging rectangular buttons underneath the edit field or floating over empty backdrop space, Settings (`spath_active` in `settingswin.c`) drew a fixed non-movable monospace overlay with bottom buttons that obscured lower rows, in-place renames (`rename_inplace`) lacked drag/resize handles, long text could overflow into right-hand controls, and Settings lacked cursor/right-click edit-menu parity.
- Decision:
  - **Core card grip & edit-bar layout (`include/rubraview/ui_card.h`, `src/core/ui_card.c`)**: add optional `grip_width` to `rubraview_card_t` (checked after `edge` resize precedence in `rubraview_card_hit` for titleless bars), add `rubraview_card_open_at` for anchored placement inside a host window, and add `rubraview_editbar_layout` (`RUBRAVIEW_EDITBAR_MAX_BTNS`) to partition grip + clipped text field + right-aligned icon buttons without overlap even when shrunk narrow.
  - **Icons, cursor shapes & text clipping (`ui_actions.h`, `pal_window.h`, `pal_window_win32.c`, `editbox.c`)**: add `RUBRAVIEW_ICON_CHECK`/`_COPY`/`_BROWSE`/`_UP`; add `RUBRAVIEW_CURSOR_SIZE_NS`/`_NWSE`/`_NESW`/`_MOVE` mapped to Win32 resize/move cursors; clip `editbox_draw` text/selection/IME/caret inside the field via `rubraview_pal_render_push_clip`/`_pop_clip`.
  - **Unified `draw_rename_box` & host cursor wiring (`app.h`, `popups.c`, `filework.c`, `actions.c`, `render.c`, `events.c`, `pickernav.c`, `editwin.c`, `batchwin.c`)**: render both titleless inline bars (`rename_is_path`, `rename_is_filter`, `rename_inplace` with left `⋮⋮` grip) and compact titled cards (`draw_card_box`, `2.0 * dpi` radius) with right-side inline rectangular buttons ending in `[ ✓ ][ ✕ ]`, track `rename_scroll`, draw `titlebar` before `draw_rename_box` in `draw_picker`, auto-close path/filter bars on `picker_navigate_to`, and apply move/resize cursor feedback across main, Edit, Batch, and Names hosts.
  - **Settings movable `spath_card` (`chooser.c`, `settingswin.c`)**: replace the static Settings path overlay with movable/resizable `spath_card` (`editbox_draw` + `rubraview_editbar_layout` inline `[ ⋮⋮ | field ][ 📂 ][ ✓ ][ ✕ ]`), add `chooser_open_editmenu_in` for Settings right-click edit menus, and track 0.5 s caret blink (`spath_blink_on`) in `settings_pump`.
- Consequences: R347; T518 (`test_ui_card` under ASan/UBSan), `check-lang.py`, `check-proven-ways.py`, `gate.sh t2`, `make win64`, and live Windows 11 VM `T519`.

## D-396: Outer Mixed Playlist View & Live Editing While Reading A Book (`RV-276`)

- Date: 2026-11-25
- Status: Accepted (R304.1, RV-276 follow-up: show and edit the outer mixed playlist by default in both list windows while reading a book row, with a header toggle for its internal pages).
- Context: under D-341 (`RV-276`), opening a comic/archive row of a mixed playlist saved the outer `book_list` on `app_state_t` while calling `open_archive`, which replaced `app->source.pages` with the archive's internal pages and made both list windows (`P` floating playlist and `L` `Rubraview files`) drop all playlist editing controls and show only the book's internal pages; as a result the user could not see their mixed playlist position, reorder upcoming books/files, remove/recycle/drop items, or jump across books from the list window while reading inside a book.
- Decision:
  - **Core toggle button & index tracking (`include/rubraview/ui_listwin.h`, `src/core/ui_listwin.c`)**: add `RUBRAVIEW_LISTWIN_VIEW`, `has_view_toggle`, `view_toggle_width`, `rubraview_listwin_view_rect`, `rubraview_listwin_title_text_right` room reservation, and `rubraview_list_track_index` to track where a live `book_row` lands after an insert/reorder/sort/removal edit (`*stayed = true/false`, or fallback surviving row when removed).
  - **Book transition & outer-list accessors (`src/app/app.h`, `src/app/listbook.c`, `src/app/lists.c`)**: add `app->book_list_pages` (default `false` in `book_enter`/`book_forget`), `app->files_book_page` (`FILES_PREVIEW_BOOK`), `list_showing_outer`, `list_has_book_switch`, `list_item_count`/`_identity`/`_path`/`_name`, `list_current_item`, `list_toggle_book_view`, `book_jump`, and `book_restore_entries`; populate `.size_bytes` on `book_enter`/`book_add_paths`; handle `RUBRAVIEW_LISTWIN_VIEW` in both `rubraview_listwin_hit` and `list_hit`'s `files_wrapped_bar` path.
  - **In-place edits, self-removal & preview safety (`src/app/lists.c`, `src/app/fileswin.c`, `src/app/popups.c`, `src/app/actions.c`, `src/app/explorermenu.c`, `src/app/chooser.c`, `src/app/shapes.c`, `src/app/filework.c`, `src/app/pickerwin.c`, `src/app/editwin.c`, `src/app/render.c`)**: route both `P` and `L` (list rendering, hover tooltips, `files_preview_step`, filter/sort/ext/shape/apply-all/context menus, drops, `list_apply`, `list_remove`, `list_empty`, `list_move`, `list_insert_paths`) through the outer-aware `list_item_*` surface when `list_showing_outer(app)` is true; keep the open book uninterrupted when edits preserve `book_row`, call `book_restore_entries` (closing open archive handles first in `list_delete_answer` before `rubraview_pal_fs_recycle` and restoring on failure) when `book_row` leaves, and add `"Book pages"` + `"a book or archive: Enter or a click opens it"` across all 5 language packs (`resources/distribution/lang/`).
- Consequences: R304.1; T520 (`test_ui_listwin` under ASan/UBSan), `check-lang.py`, `check-proven-ways.py`, `check-actions.py`, `gate.sh t2`, `make win64`, and live Windows 11 VM `T521`. (`RV-276 (a)` single-stream book concatenation remains deferred in `BACKLOGS.md` per owner note.)

## D-397: An Undecodable Song's Sound Handed To FFmpeg; No Sound Named As The Decoder Or The Device (`RV-318`)

- Date: 2026-11-25
- Status: Accepted (R348; owner: "예 그렇게 진행해 주세요").
- Context: a recorder's WAV (IMA ADPCM, tag `0x0011`, 16 kHz stereo) said "no sound: the device would not open". Media Foundation opened the container but `mf_negotiate_audio` could not get float from it; the open still succeeded (a song plays silently on the wall clock), so D-9's fallback to FFmpeg never ran, and `media_adopt` said every unheard sound was the device's.
- Decision:
  - `rubraview_media_info_t` gains `audio_undecodable` and `audio_codec` (words from `mf_codec_words`, or the format tag); `pal_media_mf.c` sets them when the sound has no decoder. FFmpeg's backends leave them clear, and the child's wire does not carry them.
  - `rubraview_media_sound_ask_ffmpeg` (core, tested): a Media Foundation song with no picture, sound, none heard, undecodable → `film_open_run` opens it by FFmpeg after the HDR hand-over (D-182), unless the decoder mode is Windows only or FFmpeg is not here, and keeps FFmpeg's only when its sound is heard. A film is not handed over: it keeps the picture Windows plays, and its silent sound is said as the decoder's.
  - `rubraview_media_no_sound` (core, tested) chooses the notice: the decoder's (naming FFmpeg's DLLs, or that FFmpeg could not either) or the device's; two new texts in all five language packs.
- Consequences: R348; T522 (`test_mediaclock`), `check-lang.py`, `gate.sh t2`, `make win64`, VM T523. Recorder WAVs play when FFmpeg's DLLs are beside the program; without them the notice names the cause. Our own ADPCM decoder (to play them without FFmpeg) is left to the WAV work in `BACKLOGS.md`.

## D-398: One Table Of The Sound Files' Extensions (`RV-319`)

- Date: 2026-11-26
- Status: Accepted (R349; owner: "다음 진행", the first step of RV-319 as recommended on 2026-11-25).
- Context: the sound files' extensions were six lists that disagreed: `AUDIO_FILTER` (nine), `rubraview_tags_is_music_name` (fourteen, with `.aiff`/`.ape`/`.alac`/`.ra` but no `.wv`/`.mka`), the music icon (fifteen, with `.wv`/`.mka`), `cue_audio_path` (nine, with `.tta`), and the file types (six, in the shell groups, the settings document, `settingswin.c` and the Store manifest).
- Decision:
  - `include/rubraview/audio_exts.h` is the table, an X-macro so the compile-time strings (`AUDIO_FILTER` inside `MEDIA_FILTER`, the icon's wide list) are made from it; a row carries opens, a file type of ours, lossless. Its rows are the union of the old lists.
  - What opens and what is associated stays as it was: adding `.aac`/`.wma`/`.oga` as file types (new settings, Store and MSI claims on users' types) and opening the by-name-only rows (they need FFmpeg and its notice) are the later steps of RV-319.
  - The copies that cannot include a C header (`SHELL_GROUPS`, `rubraview_shell_extensions` and `_all`, the settings document, the Store manifest) stay written out, and `T524` compares them with the table; `settingswin.c` keeps a literal read per key because `check-settings.py` finds the wired keys by those reads.
  - The cue sheet's sibling order becomes every row, the lossless first (was `.flac .wav .ape .wv .mp3 .m4a .ogg .opus .tta`).
- Consequences: R349; T524 (`test_shellreq`), `gate.sh t2`, `make win64`. `rubraview_tags_is_music_name` also takes `.wv`, `.tta`, `.mka`, which changes nothing seen (every caller first asks whether the file opens); the music icon's list also has `.tta`, `.alac`, `.ra` (only registered types wear it); a cue sheet's audio file is also found as `.aiff`, `.aif`, `.alac`, `.aac`, `.wma`, `.oga`, `.mka`, `.ra`. SPEC §11's format line had claimed RA, RAM, AIFF and APE played; it now says what opens.

## D-399: AAC, WMA And OGA Songs Are File Types Of Ours (`RV-319`)

- Date: 2026-11-26
- Status: Accepted (R350; owner: "예 그렇게 해 주세요" to default-on file types for `.aac`, `.wma`, `.oga`).
- Context: after D-398 the table showed three extensions that open but were not ours in Explorer: double-clicking an `.aac`, `.wma` or `.oga` never reached Rubraview, and the right-click menu did not offer it.
- Decision:
  - Their rows in `audio_exts.h` are file types. The written-out copies follow: `SHELL_GROUPS` "music" and `rubraview_shell_extensions`/`_all` (`src/core/filemanage.c`), `shell.ext_*`/`shell.menu_*` in the settings document, on by default like the other songs (the Music part is its own piece of `PARTS`, the old one having passed C's 4095-byte string), their reads in `settingswin.c`, the Store manifest's `[assoc.Music_aac|wma|oga]` and its four menus, the five language packs' `.aac`/`.wma`/`.oga` labels, the settings fuzz corpus.
  - The installer runs `--register-shell --all-users --setup`, which registers `rubraview_shell_extensions_for` the chosen kinds: an install or an upgrade claims the three types as it claims `.mp3`, and Settings › Explorer can switch each off.
- Consequences: R350; T524/T525 (`test_shellreq`), `test_filemanage`, `test_settings_doc`, `test_ui_settings`, `check-store.py`, `check-settings.py`, `check-lang.py`, `gate.sh t2`, `make win64`. Windows' own choice of default app for a type is not taken over: as for the others, Windows asks or keeps the user's choice.

## D-400: A Bare AAC And A WMA Read By Their Own Headers (`RV-319`)

- Date: 2026-11-26
- Status: Accepted (R351; found in the VM check the owner asked for: "VM에서 확인해 주세요").
- Context: `rubraview_tags_read` knew FLAC, Ogg, MP4 and WAV by their first bytes and sent everything else to the MP3 frame scan, which names its answer "MP3" and takes the first bytes that look like an MPEG frame. An ADTS `.aac` (sync `0xFFF`, layer 0, which the scan skips) and an ASF `.wma` fell there and showed made-up numbers. It mattered more once `.aac`/`.wma` became our file types (D-399).
- Decision:
  - ASF by its header object's GUID: codec `WMA`; File Properties gives the length (play duration less preroll), the first audio Stream Properties' `WAVEFORMATEX` gives the channels, rate and bitrate.
  - ADTS, at the start or after an ID3v2 tag: a stream when at least two frame headers chain or one fills the head; codec `AAC`, the header's rate and channels, the bitrate from the frames' mean length (1024 samples each). A pair of sync bytes with no frame is not a stream, and the MP3 scan reads it as before.
  - WMA's own tags (the Content Description object) are left for later.
- Consequences: R351; T527 (`test_tags`), `gate.sh t2`, `make win64`, VM T526.

## D-401: Picked Entries Into A Chosen Folder Go Straight In (`RV-320`)

- Date: 2026-11-26
- Status: Accepted (R352; owner: "그냥 파일이 풀리게 할 수 없을까요", via the open-file screen's Extract button).
- Context: the bar's Extract inside an archive runs `archive.extract_mode` (a folder of the archive's name by default, or smart) and asks where. The picked entries were already named from the folder they were picked in (`inner`, D-254), but the mode's own folder was made around them: `root1.zip`'s `root1/sub1/` files picked and extracted to `D:\out` came out as `D:\out\root1\…` (and the `sub1` folder picked as `D:\out\root1\sub1\…`), which reads as the archive's tree made again.
- Decision:
  - `rubraview_extract_mode_for_pick(mode, picked, folder_chosen)` (core, tested): a pick into a folder the reader chose runs as-is; anything else keeps the mode. `archwork_extract_inside` applies it: the bar's Extract and Extract to... with a pick write it straight into the chosen folder; nothing picked (the whole archive), Extract into a folder of its name and Extract here (beside the archive) are as they were.
  - The folder box's hint says what this extraction will do (`archwork_dest_wait_mode`), not the setting: "What was picked goes straight into it" (five packs) for a pick; the archive's folder for the rest. It had followed `archive.extract_mode` alone, so Explorer's Extract to... in smart mode said smart.
  - Names already in the folder go through the questions of RV-258, as an as-is extraction's do.
  - Baskets taking an archive's entries (the owner's "장바구니에 넣을 때도 마찬가지로", a feature asked for: they refuse them today) are a separate change to the basket and the job's data, planned apart (RV-320; done as D-402).
- Consequences: R352; T528 (`test_archive_job`), `check-lang.py`, `gate.sh t2`, `make win64`, VM T529 PASS. Extracting the whole archive in the default mode (a folder of its name) still doubles a top folder of the same name (`root1.zip` → `root1\root1\…`); the smart mode avoids it.

## D-402: Baskets Take An Archive's Entries; Move Here Takes Them Out After A Warning (`RV-320`)

- Date: 2026-11-26
- Status: Accepted (R353; owner on plan `archive/plans/2026-11-26-RV-320-basket-archive.md`: Move here "(나)로 하되 경고와 확인을 거칩시다" — taken out of the archive, after a warning and a confirmation; picks of several folders flat "예").
- Context: `basket_add_picked` refused an archive's entries ("extract first"); the owner asked that they go in, and out into a folder as plainly as D-401's extraction.
- Decision:
  - `rubraview_basket_t` keeps `entries` beside `paths`: NULL for a file on disk, the name inside the archive for an entry (`paths` then the archive). `rubraview_basket_add_entries`, `_entry`, `_entry_folder` and `rubraview_basket_groups` (by archive, then the folder an entry sits in, each in the order first met) are core and tested; remove and keep-unmoved keep both in step.
  - Put in: the basket button inside an archive (the picked tiles' names in it) and a drag of them let go on the basket button (its pick's archive and names).
  - Copy here (`basket_put_here`): the files on disk through the file job as before; the entries through `basketarc.c`, one as-is extraction a group (`archwork_extract_into`, `inner` the group's folder, `only` the entries under each pick), one after another; `archwork_t` gains `told` (from `work_free`, once a started work ends for good) with its result, counts and the names it sent to the clashes window.
  - Move here with entries asks first (`basket_move_ask`, drawn over everything; Enter, Esc, or its two buttons). Confirmed, a group counts as arrived when it ended DONE with nothing failed, skipped or asked; after an archive's last group its arrived entries go out of it by `dragout_take_out` (the drag's cut, `rubraview_arcedit_run` DELETE, the archive replaced and the old one kept as `.rvold` for Ctrl+Z) and, when it was replaced, out of the basket. Anything else stays in the archive and the basket.
  - The file job's end takes moved files out of the basket by their paths, not their places, since a basket now mixes kinds.
- Consequences: R353; T530 (`test_basket`), `check-lang.py` (8 new texts; the old refusal's removed), `gate.sh t2`, `make win64`, VM T531 PASS. A name already in the folder leaves that entry in its archive until moved again; Ctrl+Z restores only the last archive written again.

## D-403: Folders First / Files First Goes Into The View Menu (`R354`)

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "파일 브라우저의 파일 먼저/폴더 먼저 버튼은 그 옆의 보기 버튼 밑에 통합해 주세요.")
- Context: R346 (D-394) gave folders-or-files ordering its own toggle chip on the open-file screen's tool row, beside `View ▾`; the row is crowded on a narrow window.
- Decision: the chip (`PICKER_TOOL_FOLDERS_FIRST`) is removed; `chooser_open_picker_view` adds `Folders first` (value 4) and `Files first` (value 5), ticked as `files.picker_folders_first` is, and a choice of the other calls `picker_toggle_folders_first`. The rows show inside a book too, where the file rows do not.
- Consequences: R354; `check-lang.py` (no new texts), `gate.sh t2`, `make win64`, VM T532.

## D-404: The Owner's UI Batch Of 2026-11-26: Menu, Info Counts, Favourites, Navigator Volume, Start Guide (`R355`-`R360`)

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26, six requests quoted in R355-R360)
- Context: the requests came while R354 was being checked; each is small, and all touch the screens a reader meets first.
- Decision:
  - R355: `toggle_info` is in `RUBRAVIEW_MENUCAT_FILES`; `toggle_shuffle` joins `TMENU_NOT` (the right click and the Toolbar keep it).
  - R356: the Info window's counts through `T("{} items, {} in all")` and `T("{} items")`.
  - R357: the menu's and the file browser's favourites were already one store in a window (seen on the VM); what was added is reading `favorites.ini` again when the ★ popup or the list window opens, so two windows agree. A zero-byte file clears the list; an unreadable one keeps what is held.
  - R358: the volume row only over a film or music (a picture has no sound); the bar's value 0-100 by `rubraview_navbox_volume_at`, set by `volume_set` (which unmutes, as the volume's own bar does).
  - R359: folders above files is an order kept in the list itself (grouped when a list of them opens, on adding and on moving, not at startup, where a favourite on an offline share could hold the window; a move across the kinds refused), so every view of it agrees without index mapping. One that cannot be reached is a folder when its name has no extension. A file chosen in the ★ popup is shown picked in its folder; the ☰ list window still opens it.
  - R360: the guide is drawn as a base layer with the logo (under the boxes, the ☰ menu and the list windows), not a window: it needs no closing and goes when anything opens. Arrows are glyphs (▲ ▶ ◀; no line primitive was added). Each label is dropped when its target is off screen or it would cover the card.
- Consequences: R355-R360; `test_ui_ctxmenu`, `test_ui_navbox` (T533), `test_favorites` (T534), `test_ui_browse`; `check-lang.py` (10 new texts); `gate.sh t2`, `make win64`; VM T532, T535.

## D-405: The Project Site Prepared As A gh-pages Branch Of One Commit

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "다 하고 나면 커밋 푸쉬 릴리즈 하고, 내가 브랜치를 gh-pages로 변경할 수 있게 준비해 주세요")
- Context: Pages serves the public repository's main `/docs` (the live page is byte for byte `docs/index.html`). The workspace's other projects (rubrapack, lowent_lang) publish Pages from a `gh-pages` branch of one commit.
- Decision: `ops/scripts/pages-publish.sh` makes one commit whose tree is HEAD's `docs/` (refused while `docs/` has uncommitted changes), checks every file for private paths, names and tokens, and with `--push` force-pushes it as `gh-pages` to `public.manifest`'s repository. No `.nojekyll`: GitHub keeps building the site as it does from `/docs`, so the manual's `.md` pages keep their `.html` addresses. `docs/` stays on main: the Store's privacy policy links to `main/docs/manual/privacy-policy.md`. The owner switches Settings › Pages to `gh-pages`, `/ (root)`; after each release the script is run again.
- Consequences: one more step after a release (`sh ops/scripts/pages-publish.sh --push`) until a publisher command does it.

## D-406: The Site Served From gh-pages, Its Words Kept With Each Release

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "지침대로 홈페이지도 gh-pages로 옮기고 있나요", "방금전에 gh-pages로 브랜치 옮겼습니다", "스크린샷은 나중에 할당받으면 진행하고 나머지 먼저 처리합시다")
- Context: the owner set Settings › Pages to `gh-pages` (the workspace's publishing rule: every project's Pages from a `gh-pages` branch of one commit); GitHub built it at 12:52 UTC. The site's words had not changed since 2026-11-07 (R273) while twenty releases went out, and `make-site.py`, moved under `ops/scripts/`, wrote to `ops/docs/` and its words had drifted from the committed pages (the Floating Icon Group's caption).
- Decision: the words in `ops/scripts/make-site.py` follow each release's user-visible changes (a check in `LESSONS.md`); `pages-publish.sh` makes the pages again before anything else and stops when they differ from those committed, so what goes out is what the generator says. The 44 screenshots are taken again on the VM when it is free (RV-322); until then the pages show the 2026-11-07 shots.
- Consequences: a release runs `make-site.py`, commits `docs/`, pushes, then `sh ops/scripts/pages-publish.sh --push`.

## D-407: Audiobooks: .m4b As A File Type, Chapters As A Cue Sheet's Tracks, Tags From The File Mapped (`R362`)

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "RV319 진행 바랍니다"; RV-319's next step was `.m4b`)
- Context: Windows 11's Media Foundation lists byte-stream handlers for `.m4a`, `.mp4` and `audio/mp4` but none for `.m4b` (read on the VM). An audiobook's use is its chapters. `music_load` read a song whole into memory and gave up past 4 MB (`rubraview_pal_fs_read_file`'s bound), so every song over 4 MB had no tags, cover or words: seen on the VM with v1.61.0 and a 6.4 MB MP3. An audiobook's `moov` is often after its sound (FFmpeg's default), past any head.
- Decision: `.m4b` joins the extension table as a file type of ours, like `.aac` (D-399). The MF reader's byte stream carries `MF_BYTESTREAM_CONTENT_TYPE` `audio/mp4` for it (`rubraview_media_mf_content_type`, in the core for its test). The chapters are read in `tags.c` (`chpl` first, as FFmpeg reads it; else the QuickTime chapter track by `tref`/`chap`) as cue tracks; `music_load` uses them as `music_cue` when no `.cue` cuts the file, so the page keys, the title shown and "n/N" work as for a sheet, with no new window. `music_tags_of` maps the file: the first 4 MB stay the head (the ADTS and MP3 scans stay bounded), the whole mapping is offered as `whole` and read only for an MPEG-4 file's boxes (walked by their sizes) and chapter samples; the cover is copied and the file unmapped at once, so the song playing can still be moved or deleted. ID3v1 is still not read (its bytes are a code page's).
- Options not taken: a ranged read in the PAL (more code for the same reads); chapters in a window of their own (the cue sheet's keys and words already exist).
- Consequences: a network file is mapped for the tag read; a page lost there while mapped faults as with an archive (existing risk). The rest of RV-319 (WAV tags after `data`, W64, ADPCM, the FFmpeg formats) can read past the head with `whole`.

## D-408: The Site Follows The Workspace UI Guide; Its Version Written, Not Asked Of GitHub

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "홈페이지 디자인을 요청대로 해 주시고"; a request from another project of the workspace)
- Context: the author decided that the landing and every project's home page follow the workspace's UI guide (projects outside the documentation kit's plan included). The site had its own dark colours, red accents, rounded corners, shadows and gradients, and asked GitHub's API for the latest version (an outside request, against N-P3).
- Decision: `ops/scripts/make-site.py` writes the pages and `docs/assets/site.css` as the landing does: palette inanis in light and dark, system by default (N-C1, N-C2), its values read from the guide's colour file (left as committed without that checkout); the menu bar fixed at the top with ☰, back (to the landing, or the page before), where the reader is (the app's name in `honey-text`), the sections, and the download at the right end (N-L1, N-W2); the ☰ menu with the language (the other page), theme, text width (960 or the window) and layout (auto, wide, narrow) (N-W4, N-W1), kept in the browser's localStorage only; square corners with brackets on the menu and the cards (N-D6); no shadows, blurs or gradient faces (N-D7); the focus ring in `accent2` (N-I6); background changes only, none under reduced motion (N-M1); system fonts (N-T1); window widths 900 and 600 (N-L3). The download buttons name the version from `version.h`, written when the site is made (each release makes it again, D-406); the page asks no other site anything.
- Rules not followed, with why (N-P0): the language page at the root (`docs/index.html`) has no menu bar or ☰ menu (N-L1, N-W4): it sends the browser on at once. The cards' brackets are not resize handles (N-D6): a card on a web page has no size to change. The brackets are drawn as solid `linear-gradient` backgrounds, as on the landing (N-D7 forbids gradient faces; these are lines). The section headings are 1.3 rem and the title 2 rem (N-P7 keeps size out of prom2): they are a document's headings, not emphasis inside a UI. Each language is its own page, not two columns (the landing's "both"). No user information or log-in (N-W3): the site has no accounts. Screenshots are pictures of the program, not decoration (N-D7).
- Consequences: the site looks like the landing in both themes; a change of the guide's colours reaches the site when `make-site.py` runs (as `pages-publish.sh` does first).

## D-409: No Lyrics From Online Services

- Date: 2026-11-26
- Status: Accepted (owner, 2026-11-26: "알송 가사 서버에서 가져오는건 하지 말아주세요")
- Context: the owner asked how ALSong's lyrics feature works (an MD5 of the audio data sent to ALSong's lyrics server, timed lyrics back). Rubraview says it never connects to the internet and collects nothing (the site, the Store's privacy policy).
- Decision: Rubraview does not fetch lyrics from ALSong's server or any other online service. Its words stay those of a `.lrc` beside the song and those the file carries (ID3 USLT/SYLT, Vorbis LYRICS, MP4 ©lyr, WMA WM/Lyrics).
- Consequences: no network code for lyrics; not proposed again unless the owner asks. (Replaced for LRCLIB by D-411, 2026-11-27; ALSong stays out.)

## D-410: On The Open-File Screen The Check Boxes And The Focus Are Apart; The Edit Path Button A Pen Before The Path

- Date: 2026-11-27
- Status: Accepted (owner, 2026-11-27: "파일관리 모드에서 상단의 경로편집 버튼을 경로 표시(각 폴더 단계별로 나뉜 곳) 왼쪽으로 당기고, 아이콘도 그냥 펜 모양으로 변경해 주세요. 그리고 체크박스 표시가 되어 있을 때, 다른 파일 선택해도 체크박스가 다 꺼지지 않게 해 주세요. 즉 파일/폴더 포커싱과 체크박스는 서로 별개, 체크박스를 다 끄고 싶으면 상단의 전체선택/해제를 누르면 되니까요.")
- Context: D-286 made one click pick a tile alone, as Explorer does, and the pick was the check box: ticking several and then clicking another file let all the ticks go. The Edit path button stood at the path bar's right end as "✎ Edit path" (R345).
- Decision: a click moves the focus only. The ticks change only by the check boxes, `Ctrl`/`Shift`+click (a range joins), the Select menu, Media, `Ctrl+A` and All/None. One rule says what the actions act on (`rubraview_picker_operand`): the item a right click or a drag started on when it is not ticked, for that menu's items (and a card they open) and that drag only — the bottom row, the keys and the Select menu forget it first (so a menu never acts on ticked items the pointer was not on, and Esc on the menu leaves the ticked as what the buttons act on); else the ticked; else the focus, if a click or a key chose it in this folder (a folder just read shows Cancel and Open only, as before); `..` never. A file key with nothing ticked acts on the focus, as RV-263 did. The same folder read again (a file job done, a refresh) keeps its ticks, by name (`rubraview_picker_carry_ticks`), so a menu's Recycle on one item leaves the others ticked. The focus is drawn as the strong fill (details) or the accent border (tiles); a ticked item has its tick and a faint blue tint. The Edit path button is the pen icon alone, right after Back / Up / Forward, its words the hover hint; the path's chips follow it to the bar's right end.
- Consequences: D-286's "the others let go" and R345's place and label of the button are replaced (R364). Every reader of the picks for an action goes through `picker_operand`; drawing, the All/None chip, the counts and the Select menu still read the ticks.
- Evidence: Windows 11 VM (T544).

## D-411: Lyrics From And To LRCLIB, On By Default; The Viewer Goes Online For Them

- Date: 2026-11-27
- Status: Accepted (owner, 2026-11-27: "https://github.com/jacquesh/foo_openlyrics <- 이 프로젝트 참고해서, 노래 가사 받아오는 기능을 넣어줘요. mp3나 기타 음악 포맷일 때, 제목이나 ID정보 등으로 지능적으로 가수와 제목을 추측해서 얻어오는 것으로. 필요하다면 목록에서 고르게 하는 것도 가능하고, 현재 파일 옆에 똑같은 이름으로 (하지만 확장자는 다르게) 가사파일 받아오게 하게도 하고, ..."; answers: on by default, LRCLIB only, STT and Google search left out; then "https://lrclib.net/ <- 여기에 가사를 올리거나, 혹은 내려받은 가사를 편집하고, 그걸 다시 올리거나 할 수 있는 기능도 추가해 주세요. 올릴 때 아이디 필요한가요?")
- Context: D-409 (2026-11-26) kept lyrics offline and the privacy policy, the site and the Store listing said Rubraview does not connect to the internet. The owner now asks for lyrics found online, picked from a list, kept beside the song, edited and uploaded; asked, the owner chose the service on by default, LRCLIB as its only source, and no speech recognition or Google search (Windows' recognizer is made for speech, not singing over music; Google has no free search API and its pages may not be scraped).
- Decision: D-409 is replaced for LRCLIB only (ALSong stays out). LRCLIB (an open database with an API made for players, no key, synced lyrics, an anonymous publish with a proof of work) is asked through WinHTTP: for a song without words when it opens (Settings › Audio switch, on), for a search typed in the menu's box, and to publish the song's `.lrc` when the user confirms. What is sent: artist, title, album, length, the words typed, and on upload the lyrics; never the file or its sound. The privacy policy, the site's words and the Store listing say so. Found words are kept as `<song>.lrc` beside it (never overwriting one, except a record picked from the list); editing is Notepad's, read again when saved.
- Consequences: R369, R370; the program imports winhttp.dll; a network request now happens without a click (the default), said in the policy; foo_openlyrics' many scraped sources are not followed.

## D-412: Edit's Box, Words And Mosaic First In Adjust; The History A Sidebar When Wide

- Date: 2026-11-27
- Status: Accepted (owner, 2026-11-27: "편집 메뉴에서 가장 중요한게 박스(속이 찬거/테두리만 있는거), 글자(텍스트박스), 모자이크입니다. 이걸 보정 탭에 넣고, 편집목록은 옆에 사이드바 형식으로 넣는게 맞지 않을까요. 폭이 넓을땐 사이드바, 폭이 좁을땐 별개의 탭. 그리고 편집목록보다는 더 쉬운 단어가 없을까요. ..."; "메모리는 신경쓰지 말고, 편집 화면 개편 바랍니다."; "모자이크는 원형으로도 가능하게 해 주세요"; the name and the scope were recommended and taken)
- Context: a box, words and a mosaic are what the owner uses Edit for most. Boxes and words were not there at all; a mosaic was one effect among many on the Effects tab, its shape the selection box's. The list of edits was a tab of its own named "Edits" (ko "편집 목록").
- Decision: two step kinds, BOX and TEXT, drawn by the core (a box by sub-samples; words from a coverage mask the viewer supplies, the platform's text mask, so the core stays pure C and testable with a stand-in); the `.rvsteps` version stays 1 (new kinds and keys; an older Rubraview refuses the file with "a step of a kind this version has not"). Adjust's first section puts them, and a mosaic on a rectangle or an ellipse, on the chosen area. The list is "History" ("작업 내역"); in the widest band it is the last column of every tab and its tab is hidden; narrower it stays a tab. A line break in the words is typed `//` (the card's box is one line).
- Consequences: R371, R372, R373; RV-324's plan; colours and fonts are short fixed lists for now; the words are placed by the area's corner, not dragged after they are put (undo and put them again).

## D-413: Network Places By Path, Signed Into Through Windows' Own Sign-In

- Date: 2026-11-27
- Status: Accepted (owner, 2026-11-27: "\\smb_server 와 같이 smb 서버 주소가 입력되면, 열수 있으면 열고 로그인 필요하면 로그인하게 (시스템 전역으로) 처리 바랍니다."; RV-326, D-413)
- Context: the open-file screen took a typed "\\server\share" only when Windows could already open it, and "\\server" not at all; a share needing a login failed as "no such folder or file". "시스템 전역으로" asks the login to hold for the whole system, as Explorer's does.
- Decision: no credentials of our own: Windows' `WNetAddConnection3` with an interactive prompt makes the logon session's connection (every program's) and its Credential Manager keeps a remembered one; a server alone lists its disk shares by `NetShareEnum`. Asked only when a network place refuses (never for a drive path); blocking on the UI thread as Explorer's own sign-in is.
- Consequences: R375; the program imports mpr.dll and netapi32.dll; nothing about the login is stored by Rubraview.

## D-414: Windows' Literal Path Form For The Viewer's Own File Calls, As 7-Zip Does

- Date: 2026-11-27
- Status: Accepted (owner, 2026-11-27: "windows에서는 경로명 길이 제한이 있는데 이걸 \\?\ 접두어로 해제할 수 있다고 들었습니다. 우리의 루브라뷰가 뭔가 단단하게 경로명을 잘 처리할 수 있도록 할 수 있을까요. 그리고 7-zip의 파일 탐색기가 무척 강력하고 안정적이며 일반적으로 접근 못하는 경로에도 접근이 된다고 들은 것 같은데 ... 우리가 그것을 흉내내어 매우 단단하고 안정적인 파일 브라우징 기능을 제공할 수 있을지 모색하여 구현해 주세요."; RV-328, D-414)
- Context: Windows' usual path form stops at 260 characters (MAX_PATH; a manifest's longPathAware lifts it only with a registry switch most machines lack) and silently strips a name's ending dots and spaces and refuses device names, so such files, made by other systems or archives, could not be opened, listed or moved. 7-Zip's file manager reaches them by "\\?\" paths (its `GetSuperPath`), retried when the usual form fails.
- Decision: the core says when a path needs the literal form and writes it (tidied, since Windows no longer resolves "." and ".." in it); the platform layer's kernel32 file calls and the picture reader use it then, and the usual form otherwise (so a path's meaning never changes for what worked before). The shell's own operations, which refuse "\\?\", are left. No manifest is added (the program has none; adding one would change more than paths).
- Consequences: R377; paths up to about 4,095 characters in those calls; the Recycle Bin, Explorer's menus and a folder copied whole still fail on such paths (the shell's limit).

## D-415: Recycle And A Folder Copied Whole At Any Path; Windows Asks Before A Delete It Cannot Recycle

- Date: 2026-11-28
- Status: Accepted (owner, 2026-11-28: "휴지통 보내기와 폴더 통째 복사 반영해 주세요"; RV-329)
- Context: D-414 left the Recycle Bin and a folder copied whole to the shell (`SHFileOperation`), which stops at MAX_PATH and at names ending in a dot or a space. With `FOF_NOCONFIRMATION` it also deleted for good, without a word, what it could not recycle (a network folder, a file too big for the bin), and the viewer said "moved to the recycle bin".
- Decision:
  - A folder copied whole, a copy undone and a temporary folder cleared go by the viewer's own walk through kernel32, in the literal form. The walk never writes over what is there and never copies a folder into itself. It follows a link to a folder once, as Explorer does; one that leads back up is refused. On a failure it removes what it made. When it deletes, it removes a link itself and never walks through it.
  - The file operations' own calls (copy, move, paste) take the literal form too.
  - Recycling a path the shell cannot take works on a local drive. Rubraview first tries the path's 8.3 form. Failing that, it renames the file within its own volume to the nearest folder above it that the shell can take, then recycles it from there; the Recycle Bin then shows that folder as the original location. A rename made is put back if recycling fails. It is never deleted instead.
  - Where there is no Recycle Bin (a network folder, a mapped or removable drive; a fixed drive's only has one), the shell's recycle runs without `FOF_NOCONFIRMATION`, so Windows asks its own "permanently delete?", owned by the viewer's window so it is in front (owner, 2026-11-28: "Windows의 영구 삭제 질문 앞에 뜨게 해 주세요"). On the VM `FOF_WANTNUKEWARNING` alone asked nothing and the file on a share was deleted silently. A yes is said as "deleted for good" and kept as a delete in the undo list.
- Consequences: R379; a network share's path past MAX_PATH still cannot be recycled (no bin there); restoring a file recycled from the folder above puts it in that folder.

## D-416: Edit's Words Take Their Font From The Program's Own Font Picker

- Date: 2026-11-28
- Status: Accepted (owner, 2026-11-28: "글꼴은 사용자가 글꼴 선택기로 선택할 수 있게 해 주세요. 이탤릭, 굵기 등도 선택할 수 있게요. 거기에 추가로 외곽선, 안티앨리어싱 같은 기능도 체크박스로"; RV-330)
- Context: the words had a choice of eight fonts and a bold switch. The program already has a font picker (RV-136, the settings' fonts): every family, found by typing, each shown in its own face, with the weight and italic. Windows' ChooseFont dialog would add a size in points and a colour that mean nothing for words measured in picture pixels.
- Decision:
  - The settings' picker is opened for the words, over the Edit window, and the family, weight and italic it gives go to the step.
  - Bold, Italic, Outline (its width and colour) and Smooth edges are checkboxes in the rows.
  - The steps file gains `weight`, `italic`, `smooth`, `outline` and `line_ink`. Each is written only when it is not how words were before, and a missing key reads as before, so files from 1.64.0 and earlier mean what they meant.
  - The outline is drawn by the core: the words' cover widened by a disc.
- Consequences: R378; the text runner is given a style (weight, italic, smooth) instead of bold.

## D-417: RFC-0011's Phases As The Owner Chose Them

- Date: 2026-11-28
- Status: Accepted (owner, 2026-11-28, RFC-0011 §4, quoted there whole: "일단 결정사항을 기록해 주고 이번 작업 끝나면 처리 바랍니다.")
- Context: RFC-0011 listed 15 candidate features taken from another viewer's published feature list, with questions.
- Decision:
  - Taken:
    - A2: a colour picker on the floating toolbox, from the picture, zoomed or not, and from films; HEX, RGB, HSL, HSV and OKLCH, each copied or dragged.
    - A3: ratings by keys, kept in XMP sidecars (`xmp:Rating`), the picture never changed; a rating inside the file edited in the Information window, apart from ours.
    - A4: Set as wallpaper in the right-click menu.
    - A5 with B3: a selection button on the toolbox, and an icon box inside the selection (copy, save, lossless crop, OCR, web image search asked every time), each with a key.
    - A6: OCR with a text layer.
    - A7: date and GPS editing in the Information window.
    - B1: our own readers where we can do them well; Windows' codecs where ours would be poor, with a better decoder kept for later.
    - B2: Explorer thumbnails for every kind we read, a heavy kind held.
  - Documented only: A8 (a slide show with music playing).
  - Held: A9 (to be reviewed for a reason); B5 as a separate modeless tree window; C1 more language packs.
  - Sent to FultaArc: B4.
  - Dropped: A1 (our zoom) and B6 (the edge bar: our menus, right-click menu and floating boxes serve it).
- Consequences: the backlog's RFC-0011 lines; each item gets its own requirement when it is begun, with T3 plans for A3's sidecar format, A7's metadata writing and B2's shell extension.

## D-418: FFmpeg Fetched From Its Builder's Releases, LGPL Shared Only, Off In The Store Edition

- Date: 2026-11-28
- Status: Accepted; built as R384 (2026-11-28, VM T584) (owner, 2026-11-28: "루브라뷰에다가 ffmpeg나 기타 플러그인들을 홈페이지에서 직접 받아다가 깔고 등록하는 기능을 넣어도 되려나? ... 제작자나 깃허브 에서 말이에요", then "네 shared lgpl 버젼으로 받습니다. microsoft store 판에서는 해당 기능을 끕니다."); plan `ops/archive/plans/2026-11-28-RV-341-fetch-plugins.md` (T3).
- Context: today Settings names the download pages (BtbN's FFmpeg builds, gmic.eu) and the user unpacks the files and names the folder. BtbN's builds moved to `github.com/FFmpeg-Builds/FFmpeg-Builds`; its rolling `latest` release carries `ffmpeg-nX.Y-latest-win64-lgpl-shared-X.Y.zip` (9.0: about 78 MB) and `checksums.sha256`, and GitHub's release API gives each asset's SHA-256 (seen 2026-11-28).
- Decision:
  - The viewer may fetch FFmpeg itself, only from its builder's GitHub releases, only the LGPL shared Windows 64-bit build of a release branch (never GPL, never master), checked against the release's SHA-256 before it is unpacked, asked every time.
  - Nothing of FFmpeg is shipped or mirrored by us: the user's copy comes from its builder, as now.
  - The Microsoft Store edition has no such button (the Store's rules on code fetched at run time).
- Consequences: other plug-ins (G'MIC) follow only where the plan finds a source with a checksum or the owner accepts HTTPS alone.
- Amended 2026-11-28 (owner: "계획대로 진행 바랍니다.", R384): the question is the program's press-again form (as LRCLIB's upload and the right-click list's confirmations), the words in the status line under the page, a second press counted after 1.5 s and within 60 s, not a card with Yes and No as the plan had it; the owner is asked whether that stands. The Store's copy has neither row. Not built: a separate Check button (the same press says when the newest is installed), the notices line, a test switch to damage a download.
- Amended 2026-11-29 (owner: "store 판에서도 켜고 7z도 같이 지원하고, 여러 빌드 중 하나를 선택하게 합시다. 어차피 깃허브 일테니 깃허브 릴리즈 latest 주소만 입력하면 자동으로 파일명 url 패턴 검색해서 받을 수 있지 않을까요", "lgpl만 지원하고 나머지는 권장대로"; RV-342, R385): the source is any GitHub release page the user names (default FFmpeg-Builds'), its LGPL shared builds with a GitHub digest listed and one picked: the pick is the answer, so the press-again question no longer arises. An archive (.zip, .7z) the user has is installed the same way, also in the Store's copy, which still fetches nothing itself (Store Policy 10.2.2: a file the user brings is the user's). Only LGPL builds are installed, checked by the build's own `avcodec_license()` in the probe child; the FFmpeg folder row, naming a folder the user filled, stays open to any build. The Store's copy keeps its builds in the package's own storage. Never master.
- Confirmed 2026-11-29 (owner: "1번은 넣지마시고 2번은 우리가 막을 수 있는게 아니니 무시"): master builds stay out of the list; the FFmpeg folder row stays open to any build, since what a user puts in a folder of their own is not ours to stop.

## D-419: The Site's Home Is The Kit's DS-G11 Page; The Tour Stays Beside It

- Date: 2026-11-29
- Status: Accepted (owner, 2026-11-29: "홈페이지 키트 지침대로 수정"; the publishing kit's request of 2026-11-29, RV-343, R273.1)
- Context: the owner asked every public project's Pages home to follow the workspace doc-standard's DS-G11 order, written by the publishing kit's `home.py`; the kit sent this project a draft. The site's root was a page that sent the browser to `en/` or `ko/`.
- Decision:
  - The root is the kit's page (`docs/index.html` English, `docs/ko.html`), its words `[home]` in `ops/doc-src/doc.toml`, the kit taken as a vendored copy (never edited here). The language redirect is retired.
  - The kit's draft is kept with these changes: `{version}` from `version.h` (the source make-site.py and the release use) instead of the CHANGELOG's heading; the FFmpeg note says what Settings now does (an LGPL 9.x build from its maker's GitHub release or a .zip or .7z, or a folder), and the online note adds an FFmpeg build the user asks for (R384, R385); "Every feature" links the tour.
  - `en/` and `ko/` stay as the detailed tour (twelve sections), their back arrow now to the project's home. The screenshots' source moves to `ops/doc-src/shots/<lang>/` (the kit's default), which `home.py` copies to `docs/shots/` for both pages, so the site holds them once.
  - `ops/scripts/build-home.sh` runs make-site.py, then home.py, then checks every link inside the site; `pages-publish.sh` runs it first and requires the new files.
- Amended 2026-11-29 (owner: "다 고쳐서 지금 게시"): published now, so the FFmpeg and online notes say what 1.64.0 does (as the kit's draft had them) until the next release (RV-345). `build-home.sh` undid three faults of the kit's copy (the PDF button with no PDF, the panel's script stopping at colour inputs a home page has not, fonts asked for that the site does not hold); the kit fixed them (its 2b49938) and the corrections are gone (RV-352). The tour's ☰ panel is DS-G6b's (button rows Language, Text width, Layout Auto/PC/Mobile, Theme, the note), its settings one record with the home's (`doc-read`); this replaces D-408's words and order. The published tree also holds the pictures at their old addresses. The privacy policy says which versions fetch FFmpeg, and what is sent (RV-344).

## D-420: The Tour Is Retired Into The Home; Its Addresses Send There

- Date: 2026-11-29
- Status: Accepted (owner, 2026-11-29: "페이지스 홈페이지를 스크립토르 지침에 맞춰 만들고 배포 바랍니다"; RV-347, R273.3); replaces D-419's part that keeps the tour
- Context: the root site and other links go to `en/` and `ko/`, the tour with its own look, so a reader coming from there did not see the kit's page.
- Decision: the home's features are the tour's eleven, with their words and all 22 screenshots a language; `make-site.py` and `site.css` are removed. `docs/en/index.html` and `docs/ko/index.html`, written by `build-home.sh`, send the reader to `/` and `/ko.html` (script, else meta refresh), so every older link keeps working. The "at a glance" cards (a summary of the features) and the social-preview tags are gone: the kit's page has neither.

## D-421: Duplicate Files: Whole Contents Decide, And One That Stays Is Held While The Other Goes

- Date: 2026-11-29
- Status: Accepted (owner, 2026-11-29: "권장대로요."; the plan RV-351, R388)
- Decision: this folder only with a box for subfolders; every file whatever View shows; the newest ticked at the start; the list's box on. Hidden and system files are left out (a folder's own desktop.ini is the same in many folders, and removing it breaks them). The window is the viewer's own, its worker a thread; only the recycling is on the main thread, where Windows' question has its owner.

## D-422: The Waiting Plans Are Approved With Their Recommended Answers

- Date: 2026-11-30
- Status: Accepted (owner, 2026-11-30: "T3계획들 모두 승인할테니 진행 바랍니다.")
- Decision: RV-333 ratings (`photo.xmp`; Alt+0..5, Alt+Minus; the picture stays, a setting moves on), RV-336 date and GPS (the modified time kept, the backup 24 hours, no modified time from the date taken), RV-339 Explorer thumbnails (on for the kinds Windows lacks; the portable copy by a press in Settings), RV-346 the manual as the web edition. RV-336's and RV-339's questions with no recommendation written were answered by their plans' proposals: the owner may change either.

## D-423: A Rating Is One Field Of The Sidecar, And The Sidecar Follows Its Picture Unasked

- Date: 2026-11-30
- Status: Accepted (the plan RV-333 approved by D-422; R389)
- Decision: a small reader of our own finds and changes the one value and keeps every other byte: an XML library would write another program's file anew. A DOCTYPE, another encoding, or tags that do not match are refused whole. A sidecar does what its picture did and is never asked about; where its name is taken it stays, and the log says so. A name is shared only with another picture (raw kinds too), never with any file of that stem. A text filter's leading "★3+" is the rating's filter, so the Filter button shows it and clears it. The Rating column is last in number and first to go, so that older settings and the other columns are as they were.

## D-424: EXIF Is Changed In Place Or Added After Its End, Never Laid Out Anew

- Date: 2026-11-30
- Status: Accepted (the plan RV-336 approved by D-422; R390)
- Decision: maker notes hold offsets nobody outside the maker knows, so nothing moves: the plan's refusal of an edit that would move one is not needed. A value two entries share is never written in place. Cleared bytes are zeroed, so a removed position is not left in the file. The values are typed in the viewer's input box (its own card), opened from the Information window, instead of a second form there. Backups keep the old position for a day: that is the plan's price for Undo, and the manual says so.

## D-425: The Manual's Web Edition Is Made At Publishing, From The One Markdown File

- Date: 2026-11-30
- Status: Accepted (the plan RV-346 approved by D-422)
- Decision: the source stays `docs/manual/rubraview-manual.md` (the bundle, README, the Store and check-actions use it); its chapters are cut at the "## " headings and built by the kit when the site is published, so no generated page is committed and none can be older than its source. A check of every chapter's words and every link stops the publishing. The home links to `manual/en/`; `manual/rubraview-manual.html` and the Markdown's addresses stay. There is no Korean manual: its language button goes to the Korean home.

## D-426: Explorer's Thumbnails Use Windows' Built-In Decoders By Class Id, In Windows' Thumbnail Process

- Date: 2026-11-30
- Status: Accepted (owner: "가 로 해주세요."; RV-339, R391)
- Decision: the plan's "no WIC" becomes "only Windows' built-in JPEG, PNG, GIF, BMP and TIFF decoders, each made by its own class id": D-5 stands, and no codec another program installed runs when a folder is looked at. Registered in the registry (HKLM by the installer, HKCU by a press) under SystemFileAssociations, not in the sparse package: the same registration serves both, needs no administrator for one user, and yields to a handler on the type or the extension. The archive is read through the stream, so the plan's 64 MB for the whole file became 64 MB for a page. The EXE and the DLLs are not signed. The Store's copy waits for its package tool.

## D-427: A Thumbnail Is Made By A Program Of Its Own, The DLL Only Passes It On

- Date: 2026-11-30
- Status: Accepted (owner: "딱 그것만 할 수 있도록 독립적으로 해 주세요."; R391.5)
- Decision: Windows takes a thumbnail handler only as a DLL: a class with a program alone is refused, with or without DisableProcessIsolation; an AppID with a surrogate of our own still lands in Windows' shared host, and with DisableProcessIsolation the DLL comes into the caller (measured on Windows 11, six ways). So the DLL is a small go-between and `rubraview_thumbs.exe` does the work, one process a thumbnail, with low integrity, one privilege, and a job with limits; a process that stays was not chosen, since the owner wants it ended at once. The cost is a process start for each thumbnail. The shared host keeps the DLL's file for about four seconds after the last one: RV-354's other half is Rubrapack's preflight.

## D-428: A Favourite Keeps Its Kind, A Network Place Its Provider, In The Files That List Them

- Date: 2026-12-02
- Status: Accepted (owner: "네, 로컬도 저장하고 그대로 진행해 주세요"; plan RV-365, R402.2)
- Decision: favorites.ini gains `kind` ("folder" or "file") for every favourite and `net` for one on a "\\server\..." place; recent.ini gains `net` for such a file. The provider is "smb" or "webdav" by Windows' provider type, not by its name, which Windows translates; another provider is kept by its name. The order is the owner's: the kept fact, then the name, then the standard way. A missing or unknown value reads as not known, so every file written before reads as it did, and an older viewer ignores the keys (and drops them when it writes; they come back at the next open). A network drive keeps no provider: Windows reconnects it by its own record. A place asked of its kept provider and refused is asked the standard way, so a stale value costs one try and never an opening.
- Consequences (measured the same day, T619, Windows 11 VM with WebClient running, five runs each): a share reached the standard way in 2 ms, by the SMB provider named in 22 ms; a server not there 2.5 s either way (its name lookup); a wrong provider (WebDAV for an SMB share) answers 53, as a missing server does, after 4.5 to 5.6 s, so the second try would double the wait. The provider part was then taken out (owner: "제공자 코드는 지우고"): no `net` is read or written, and one an earlier build wrote is dropped at the next write. The kind stands.

## D-429: The Store's Copy Gives Explorer's Thumbnails From Its Package, AVIF Left To Windows

- Date: 2026-12-03
- Status: Accepted (owner: "예 1번으로"; plan RV-355, R391.6)
- Decision: the Store's package carries `rubraview_thumbs.dll` and `rubraview_thumbs.exe`, the class as a `com:SurrogateServer`, and a `desktop2:ThumbnailHandler` on its Comic file type (`.cbz`, `.cb7`, `.cbr`) and on a type of `.qoi` alone. Rubrapack puts a handler on a whole file type (RP1613), and AVIF is in the Picture type with JPEG and PNG, so AVIF is left out: Windows' own handler made it on the VM even when AVIF was given a type of its own. The DLL and the program are the installer's, unchanged: from the package's surrogate the program starts as it is, at low integrity, with one privilege, in a job (T620).
- Consequences: unlike the installer's copy (R391.4), the package's handler sits on its own file type, which Windows asks before the extension and SystemFileAssociations: while the Store's copy is a type's program, its thumbnails come before another handler, and the `shell.thumb_<ext>` settings do not apply. One class ID serves both copies; with both installed the package's answers. Removing the package while the shared host holds the DLL waited about 101 s in one run (T620), then Windows ended the host. On a Windows without its own AVIF handler, the Store's copy shows no AVIF thumbnail where the installer's does.

## D-430: Window Size Presets Keep A Place As Shares, Live In Their Own File, Open From Maximise's Right Click

- Date: 2026-12-03
- Status: Accepted (owner: the request of R403; answers 2026-12-03: a place kept with a preset, the defaults centred; a preset too large dimmed and not applied; "네, 진행"; plan RV-367)
- Decision: a preset is a size in the window's pixels and a place as thousandths of the room the work area leaves (0 left or top, 500 centred, 1000 right or bottom), so it fits another monitor or another size; the presets are `windowsizes.ini`, a file of their own beside `favorites.ini`, not `settings.ini`'s; the card is inside the main window, an input card, opened by a right press on Maximise / Restore and by `Ctrl+Shift+Enter`. Tiles are the work area in miniature with the window drawn where the mode would put it.
- Consequences: one monitor, the window's, is drawn and used; a preset does not move the window to another monitor. The numbers are the window's frame, which is all the window (its title bar is Rubraview's). The action is not in the ☰ menu (as Maximise is not); the plan's "in ☰ under View" is left out. Two presets of one size with different places show the same numbers under different miniatures.

## D-431: Lyrics Are A Subtitle Format Saved Whole, Shown In A Box Of Their Own

- Date: 2026-12-03
- Status: Accepted (owner: the request of R404 and the answers of 2026-12-03; plan RV-369)
- Decision: `.lrc` joins the subtitle formats so the subtitle editor edits a song's words; unlike SRT, SAMI, WebVTT and ASS, which are patched in place, an LRC track is written whole by its own writer (the "encoder swapped in"): the tag lines kept, `[offset:]` folded into the times, a line with several times kept as one line whose words its times share. Words without times become a track spread over the song, to be timed with "set to now". Notepad is no longer used. The words are drawn in a box of their own inside the window with an icon bar, as the subtitle box is a widget of the film.
- Consequences: a saved `.lrc` loses its `[offset:]` (the times hold it), lines that held no time (comments, blank lines) and the order of lines that were out of time order; a `.lrc` beside a film is now found as one of its subtitles too. Lines that begin with words in brackets (`[Chorus]`) are not lines with times and are dropped on save.


## D-432: A Job's Window Takes The Keys

- Date: 2026-12-03
- Status: Accepted (owner: the request of R408; supersedes the keyboard part of RV-296 and RV-298, 1.48.0)
- Decision: the windows of a copy, a move, an extraction or a compression, and the names-already-there window, come up in front and take the keys, as other programs' progress windows do. The viewer calls `AllowSetForegroundWindow` for each process it starts apart, so Windows lets the job's window come to the front. While the window is being made, the viewer shows a notice. The job's first message to the viewer takes the notice away.
- Consequences: typing in the viewer while a job starts now goes to the job's window. A job that shows no window (the page on screen copied or moved, RV-297) still leaves the keys with the viewer.

## D-433: A Job's Rounds Are Told To The Viewer Once

- Date: 2026-12-03
- Status: Accepted (Claude, 2026-12-03, inside the owner's answered plan RV-370; the plan said the viewer hears each round, this tells it once: to be confirmed by the owner)
- Decision: a copy, a move or an extraction that ends with failures keeps its process and window, and asks there: Try again, Write elsewhere... (the failures' folders below the job's own kept), Give up. Each round is a new run of only what failed. The viewer is told when the job ends for good, once: every round's items, as one job. This means the wire between them does not change, and one Ctrl+Z takes back the whole job. A failure's Windows error is kept by the platform layer (the file system interface's `error`) and turned into a likely cause in core (`rubraview_fileop_cause_of`).
- Consequences: the viewer's log and undo wait for the last round. Folders made by Write elsewhere above the files are not undone. An extraction's failures carry their reason, not Windows' error.

## D-434: A Theme Names Roles; Dark Keeps The Numbers

- Date: 2026-12-03
- Status: Accepted (owner: the request of R405 and the answers of 2026-12-03; plan RV-368)
- Decision: the drawing code keeps its colour numbers and names a role beside each (`THEMED(ROLE, number)`). The built-in Dark returns the number, so it stays today's look to the pixel by construction (checked against 1.71.0 on the VM). Any other theme returns the role's colour with the number's alpha. 137 colours become 19 roles: what a colour is for decides its role, and what is drawn over the picture has roles of its own that stay light on dark in every theme. A theme is an INI file (`.rvtheme`); a skin is a ZIP holding one (`.rvskin`); both are read, never run. Fonts travel in the theme and are applied when it is chosen. A job's process reads the theme from the settings file itself, so the wire to it does not change.
- Consequences: a user theme based on Dark draws its roles, not Dark's 137 numbers, so its greys are fewer than Dark's. A new drawing colour must name a role or `check-colours.py` fails the gate.

## D-435: One Undo History Of File Operations; The Recycle Bin Read Through Its Own Files

- Date: 2026-12-03
- Status: Accepted (owner: the request of R411 and the answers of 2026-12-03 — one history per window for its session, a panel in the main window, Edit's undo stays in Edit, file operations only; plan RV-376)
- Context: three undo paths shared Ctrl+Z (an archive's one `.rvold`, a cut out of an archive, a stack of 64 file actions); there was no redo and no list; a recycled file could not be brought back (D-89 had "Windows gives a program no way to"); a delete for good stopped every later Ctrl+Z.
- Decision: core `fhistory`: entries of steps and a cursor; a step remembers the identity of what it left (volume and file number, or size and time where the file system's numbers may change) and is undone only while that is still there; a place taken since gets "name (2)". An entry that cannot be undone is said and passed, the press used up (the owner's rule); one partly undone says how many. A copy is undone to the Recycle Bin (no longer deleted for good), and redone from it. An archive written again keeps its earlier file as `name.rvold.<n>`, swapped back and forth, within 2 GB and a tenth of the drive's free space. A recycled file is found in its drive's `$Recycle.Bin\<SID>` by the newest `$I` record of its path since it was recycled, and restored by moving its `$R` back and deleting the `$I`. Measured first on the VM (`tests/win/bin_probe.c`, T643): a file, a folder with a file, the same name recycled twice (the newer, then the older) all came back whole this way; enumerating the shell's Recycle Bin folder found the folder but not the files by their shown names, so the shell's route was not taken.
- Alternatives: the shell's Recycle Bin items with `IFileOperation` (did not find files by name, T643); a holding folder of our own instead of the bin (not needed: the bin's files worked); the history kept across restarts (the owner chose a session); the history in a window of its own (the owner chose a panel).
- Consequences: D-89's single `.rvold` is gone; Ctrl+Z after an archive edit is one entry among the others, not tied to the archive being shown. The bin's file layout is not a documented API (RK-14): if Windows changes it, Ctrl+Z of a delete says the bin no longer has it and nothing is lost. Undoing a large move runs on the main thread, as before. The archives' kept files take disk space while the program runs and are left beside the archives by a crash. A recycled file whose record cannot be found (another program emptied or restored it) cannot be undone.

## D-436: Ctrl+X In An Archive Copies; A Paste Is Named From Where It Was Picked

- Date: 2026-12-03
- Status: Accepted (owner, 2026-12-03: "Ctrl+X(압축파일 내에서는 그냥 복사로 작용)" and "그 선택된 폴더와 파일들이 있던 폴더 기준으로"; plan RV-376/RV-377)
- Decision: Ctrl+X in an archive puts the files on the clipboard to copy and says so; a paste never takes them out of the archive. This ends D-278's cut by the clipboard; a right drag's Move out of an archive stays. A file pasted into a ZIP or a 7z is named from the folder shown, the picked item's name and what is under it (`rubraview_paste_entry_name`); a file written out of an archive leaves the folder it was picked in off (`inner`), as before. A paste into an archive is one entry of the history.
- Consequences: to move files out of an archive by keys, copy and then delete them in the archive.

## D-437: An Extraction Asks Its Own Names; A Drag Onto A Folder Extracts Straight In

- Date: 2026-12-04
- Status: Accepted (owner, 2026-12-04, plan RV-380: "한 프로세스·한 창", "대상에 바로 풀기")
- Context: an extraction parked the names taken, the viewer asked them in its own clashes window and started a second job; a drag out of an archive onto a folder was written into a temporary folder by one job and copied by another (three windows, two processes, large files written twice). Measured on the VM: the viewer was what held the work (R413).
- Decision: the extraction's process keeps its parked names, asks them in its own clashes window in place of its progress window, writes the answered ones in a second round and reports once; the viewer holds none of it. A drag let go on a folder is extracted straight into it by one extraction (names asked there), a Move then taking out of the archive what arrived whole. Explorer's paste and a drop on another program keep the temporary folder: Windows asks for files on disk.
- Consequences: closing the viewer while names are asked loses nothing (VM: answered and written after the viewer was killed). An extraction from Explorer's own menu (the viewer's extract window) still asks in the viewer. The questions are a separate window shown in place of the progress window, one at a time, not a page inside it.

## D-438: Extractions And Compressions In The Undo History; A Large Undo In A Job's Process; Kept Files Swept After A Crash

- Date: 2026-12-07
- Status: Accepted (owner, 2026-12-07: "계획서 승인합니다. 설계 후 구현 바랍니다." on the plan `2026-12-07-RV-378-undo-rest`; the choices below confirmed 2026-12-08: "D-438 확인했습니다")
- Context: R411 left three things: an extraction's and a compression's files could not be taken back (the job reported counts, not files); a large entry was undone on the window's thread, which then stopped answering; an archive's earlier files (`name.rvold.<n>`) were left on disk when a viewer was ended by force.
- Decision: the job reports what it did as rows (each folder level made, each file placed, each one recycled or written over), recorded as a copy's steps (a folder a new folder, removed only while empty). An entry of more than 200 steps with no archive among them is undone by a job process with no window of its own: the press is used up at once, the main window's progress card shows how far, undo waits for it, the result is taken back by the entry's serial. Each viewer keeping such files writes `jobs\<pid>-<started>.kept`; the next viewer removes the `.rvold.<digits>` files a record of a gone process lists, none a live viewer lists.
- Alternatives: the undo on a thread of the viewer (the viewer gone or hung would leave it halfway; a process matches the copy's jobs, D-356); a window for the undo job (the card is enough for a job that asks nothing); an extraction's folder removed whole (would take away files put into it since).
- Consequences: an undo job is never stopped halfway (no Stop); its process lost, every step of the entry is marked as not done and the folders are the truth. A compression's split set is named on success too, so each part is a step. The `.kept` record is a new per-process state file beside the jobs' notes (§D13.6).

## D-439: RFC-0013's First Answers: WASD Released, F The File Root, The Browser Keys First With S To Filter

- Date: 2026-12-16
- Status: Accepted (owner, 2026-12-16: Q3 "F = 파일 뿌리", Q4 "단축키 우선", then "빠른 탐색의 경우에는 차라리 필터링 키->문자열 입력해서 그에 맞는거 실시간으로 파일 탐색기 목록에 보여줌", then "S 키 좋아요, WASD 해제로 가고 단계 1 진행해 주세요"; RV-391).
- Context: RFC-0013 proposes a keys window and keys of one to three strokes under fixed mnemonic roots; Q1 asked whether D-367's WASD should be released (all four only repeat the arrows), Q3 whether F becomes the File root, Q4 what the browser's letters do. The owner asked for a look at prov's `ijkl` (RFC-0013 §5.5) before answering Q1.
- Decision: W, A, S and D are no longer kept for moving (option A; `ijkl` not taken); F is the File root, full screen staying on Enter and getting F F and W F; in the file browser letters are shortcuts like elsewhere, the jump to a first letter goes, and quick finding is the live filter, opened by S (Ctrl+F kept). Phase 1 (the engine, no visible change) proceeds under the plan `2026-12-16-RV-391-key-sequences-engine`.
- Alternatives: `ijkl` for moving (the right hand leaves the mouse; six keys of their own move, D-362 with them); WASD kept (the W, A and S roots impossible); the browser's first-letter jump kept (its letters would follow other rules than every other mode's).
- Consequences: D-367's WASD part is replaced when phase 5 changes the defaults (an unchanged keymap.ini follows through the retired table, a changed line stays the reader's). RFC-0013 Q2 and Q5-Q10 are still open; each later phase is its own plan.

## D-440: The G Group Takes In The Folders Card; Phase 2 Brings The G And F Groups Forward

- Date: 2026-12-16
- Status: Accepted (owner, 2026-12-16: "로컬 커밋만 하고 2단계 진행" on the proposal of phase 2 as dispatch, the guide card, part of G/F in the defaults with WASD released and S in the browser; then "G C/G M 묶음 (Recommended)"; RV-391).
- Context: RFC-0013 §10 put new defaults in phase 5; the owner took the G and F groups and the WASD release into phase 2. The folders card (RV-296) was G, then C / M and C / M or a digit, with its own prefix state and the folders' paths edited in place; RFC-0013 §5.2 named G C / G M groups but no action for a numbered folder and no key for the card.
- Decision: G C "Copy to a folder" and G M "Move to a folder" are groups of the keymap: C / M the default folder, 1-9 the numbered folders through 18 new actions (`copy_to_1`..`copy_to_9`, `move_to_1`..`move_to_9`; a folder not set opens the card on its row), O another folder, S the set folder; the guide card shows them. The folders card, for editing the paths, is G D (Directories). The rest of G and all of F follow §5.2 with every older key kept; the browser gets its own `browser` context with only the filter (S, Ctrl+F) for now. Q5 (the card at once) and Q6 (conventional aliases kept) are taken as recommended.
- Alternatives: G kept as the folders card until phase 5 (G would wait for the trees); G C as a leaf that opens the folders card (two ways to the same folders, G M lost).
- Consequences: the folders card's own C / M prefix keys stay inside it for the reader who opens it; its card text still says CC / MM until phase 3 revisits it. The browser's other hard-coded keys (F5, Ctrl+L/D/A/C/X/V/Z/Y/H, Alt+arrows) move to `[browser]` with the keys window (phase 3). RFC-0013 §10 is amended.

## D-441: RFC-0013 Phase 3 Answers: Keys Out Of Settings, A Swap Button, Window Keys Shown, 3a First, Release After 3a

- Date: 2026-12-17
- Status: Accepted (owner, 2026-12-17: "전부 추천대로 진행해 주세요" on the report giving each choice with its background, outcome and recommendation; RV-391).
- Context: phase 3 (the keys window) needed RFC-0013 Q7-Q10 and an order; the report also asked how to check DPI 150/200 %, when to re-vendor `proven_c_lib` (v0.119.3 vendored, v0.139.0 upstream with RFC-0077's NUL-less strings and RFC-0078's `proven_fs` answering RV-390), and when to release 1.77.0.
- Decision: (Q7) the Settings window loses its Keys page and keeps one line that opens the keys window (`W K`); Settings' Revert and Defaults touch no key, the keys window's no setting. (Q8) a key held by another action is still refused with its holder named (D-14), and a Swap button the reader presses exchanges the two. (Q9) the helper windows' own keys are listed read-only in the keys window; the two copies of keymap keys (the information window's `I`, the log window's `Ctrl+Shift+L`) follow the keymap. (Order) 3a (the window, the Keys page moved unchanged, `keys.use_keymap_file` -> `keymap.ini [keymap] use`), 3b (views), 3c (edits), 3d (the browser's hard-coded keys), each checked on the VM and committed; 3a in two commits (the settings window's state made instantiable with no visible change, then the second instance). (Q10) RFC-0012 is marked superseded by RFC-0013. `W K` is the one new default key of phase 3 (the W group, "Window", RFC-0013 §5.2), so the Settings line can name it. DPI 150/200 % of R432 waits for a scaled session (the owner's PC or RV-322's screenshots), no accounts made on the shared VM for it. `proven_c_lib` is re-vendored after 1.77.0 as its own T3 plan together with RV-390 phase 3. 1.77.0 is released after 3a (CHANGELOG and manual prose first; the tag and push confirmed by the owner in one line).
- Alternatives: the Keys page kept with the window inside it (keys and settings tied again); refusal only (a swap takes two steps); every helper window its own editable context (much larger, Windows' own Enter / Esc at risk); 3d first (the browser's input path changed twice in a row); a DPI check by temporary accounts now; re-vendoring now (stops phase 3) or later still (the gap grows); a release now (no place yet to see changed keys) or after all of phase 3 (late).
- Consequences: R433 (phase 3a) and the plan `2026-12-17-RV-391-keys-window.md` started; RFC-0012 superseded; backlog lines for the DPI check, the re-vendor and the release.

## D-442: The Open-File Screen's Keys Are Exactly Their Bindings; Ctrl+Shift+L Opens The Log There

- Date: 2026-12-18
- Status: Accepted by the agent under D-441 ("전부 추천대로"); the owner may reverse it (RV-391, R436).
- Context: phase 3d moved the browser's hard-coded keys into `[browser]`. The code had tested them loosely (`modifiers & CTRL`), so a held extra modifier also worked: Ctrl+Shift+L and Ctrl+Alt+L typed a path, Ctrl+Shift+D / Ctrl+Alt+D starred the folder, Ctrl+Shift+A picked all, Alt+Shift+Up went up, and so on. The plan's stop list names "any browser key that worked in v1.76.0 not working after 3d".
- Decision: a binding is the key bound, as everywhere else. The documented keys (F5, Ctrl+L / D / A / C / X / V / Z / Y / H, Ctrl+Shift+N, Ctrl+Shift+Z, Alt+Left / Right / Up) all work as before; the accidental variants do nothing, except Ctrl+Shift+L, which reaches the common `open_log` it was always bound to (the browser had hidden it). Checked by resolving every variant on the built-in keymap: only Ctrl+Shift+L (open_log) and Ctrl+Shift+C (copy_to_folder, unchanged: the code never took it) resolve.
- Alternatives: bind the variants too (fourteen actions with doubled keys no one asked for, shown in every view); keep a loose match for browser_* (a second matching rule only for one screen).
- Consequences: R436.2 says so; CHANGELOG names Ctrl+Shift+L; the owner hears of it in the 3d report.

## D-443: Slow Readings: The Card At Once, Archives Listed In The Job Process, The Old Folder Usable While A New One Is Read

- Date: 2026-12-18
- Status: Accepted (owner, 2026-12-18, answers to RV-392's Q1-Q3: "항상 즉시", "별도 프로세스 (Recommended)", "이전 목록 사용 가능 (Recommended)").
- Context: the owner asked (2026-12-17) that no folder, archive, network place or list freeze the window: an "opening" card first, the work off the UI thread or in a process of its own, Cancel back to where the reader was. The audit (plan `2026-12-18-RV-392-slow-listings.md`) found eleven readings on the UI thread.
- Decision: (Q1) the card is shown the moment a reading starts, not after a grace period, even if it then only flashes. (Q2) an archive's listing runs in the job process R414 already has, so a crash on a bad archive leaves the viewer; folders, lists and network probes run in a worker thread. (Q3) while a folder is read the folder on screen stays usable (scroll, pick); entering anything there cancels the reading and opens what was entered.
- Alternatives: the card after a 300 ms grace (no flash, the agent's recommendation); archives in a thread (simpler, a crash takes the viewer); the browser blocked under the card.
- Consequences: RV-392 P1-P4 as planned; the card never waits for a timer.

## D-444: After RV-392 P1e, Release 1.78.0; Then Re-vendor proven_c_lib Before P3/P4; Screenshots With 1.78.0; The Sign-in's Cancel Left Unrun

- Date: 2026-12-19
- Status: Accepted (owner, 2026-12-19: "1.A 2.A 3.A 4.B").
- Context: after RV-392 P1d the agent laid out four choices: the order of work and 1.78.0's timing, when to re-vendor `proven_c_lib` (v0.119.3 -> v0.142: RFC-0076, RFC-0077, RFC-0078), when to retake the site's screenshots (RV-322; the VM's Windows is activated now), and whether the Windows sign-in's Cancel and password paths (not drivable by injected input) must be checked by hand.
- Decision: (1) finish RV-392 P1e (A14: a typed path, a favourite from the favourites box or window, a recent file opened, a network favourite shown as a file, off the UI thread), then release 1.78.0 (the owner's one-line yes before tag and push, as always), then P3 and P4. (2) the `proven_c_lib` re-vendor comes right after 1.78.0 and before P3/P4, under its own T3 plan shown to the owner first. (3) RV-322's screenshots are retaken with 1.78.0, as part of its release. (4) the sign-in dialog's Cancel and password stay NOT RUN (T696); nothing waits on them.
- Alternatives: release now; finish P4 first; the toolbar requests or the playlist video lag first; re-vendor after RV-392 or later; screenshots now with 1.77.0 or later; the owner checking the sign-in by hand.
- Consequences: the order is P1e -> 1.78.0 (with RV-322's shots and the README icon request) -> re-vendor plan -> P3 -> P4; the toolbar requests and the video lag after that unless the owner moves them.

## D-445: The 24 Findings Of The 1.78.0 Review Are Recorded As RFC-0015 And All Fixed; Embedded Subtitles On A Network Drive Are Read When Chosen

- Date: 2026-12-22
- Status: Accepted (owner, 2026-12-22: "위에 찾은거 일단 rfc 문서로 남겨 주시고, 모두 처리해서 고쳐 주세요"); the point on embedded subtitles was the agent's choice, confirmed by the owner on 2026-12-23.
- Context: a review of 1.78.0 found 24 defects (F1-F24), some in concurrency (decode pool, I/O governor). Choosing an embedded subtitle by itself reads the whole container on the UI thread; over a share that freezes the window.
- Decision: all are fixed under RV-395 / R442. On a network drive a film's embedded subtitle is not turned on by itself: a notice says it is there, and the reader chooses it.
- Alternatives: fix the severe ones only; turn the embedded track on and wait for it; read it off the UI thread (a longer change to the media host).
- Consequences: choosing an embedded subtitle on a share still waits as before; reading it off the UI thread stays open in `BACKLOGS.md`.

## D-446: proven_c_lib v0.142.0 Alone, Without proven_fs Or A Release Of Its Own; The NUL Is Ours

- Date: 2026-12-23
- Status: Accepted (owner, 2026-12-23: "추천대로 다 진행해 주세요" on the RV-396 plan's Q1-Q3).
- Context: D-444 put the re-vendor before RV-392 P3/P4. Upstream has reached v0.147.0. Since v0.137.0 proven's strings and formatted text end in no NUL (its RFC-0077); about 1,480 uses of `rubraview_fmt` read theirs as C strings, and nothing warns: with the NUL lost, 21 of 138 host tests failed in a trial.
- Decision: (Q1) v0.142.0, the version decided and tried; what we take of v0.143-v0.147 only adds functions we do not call and a fix of a call we do not make. (Q2) rvfb moves to `proven_fs` (RV-390 phase 3) under a plan of its own, which changes D-441's "together". (Q3) no release for this alone; it goes with the next. Our wrappers add the NUL, so callers keep their contract, and `check-proven-ways.py` refuses proven's own calls elsewhere.
- Alternatives: v0.147.0 (the trial's tests again for nothing used); every caller rewritten to views and lengths (about 1,480 places, no gain seen); rvfb in the same change (two possible causes for one fault); 1.78.2 at once.
- Consequences: R443, T702, T703; a new function that formats takes `RUBRAVIEW_FMT_ARGS` and calls `rubraview_fmt_args`; RV-390 phase 3 stays in `BACKLOGS.md`.

## D-447: proven_c_lib v0.148.0; Copying Many And Links Are Asked Of proven_fs, And rvfb Waits For It

- Date: 2026-12-24
- Status: Accepted (owner, 2026-12-24: "프로븐 새로 벤더링하고 q2와 q3는 proven 쪽에 요청해서 처리하게 해 주세요 인박스로요", on the RV-390 phase 3 plan's Q1-Q3).
- Context: the plan proposed to stay on v0.142.0, to give rvfb's file calls a clash policy and an error that says why (Q2: rvfb's overwrite deletes what is there before it copies), and to copy links as links (Q3).
- Decision: (Q1) `vendor/proven` goes to v0.148.0 now (RV-397). (Q2, Q3) solved in `proven_fs`, not in rvfb: asked of proven_c_lib's inbox (2026-12-24): many items copied or moved into a folder with a result for each, and a link policy for Windows without the right to make links; with them a listing that goes on past a name that is not text.
- Alternatives: rvfb's own loop with the policies (every program with a file list would write it again); v0.142.0 kept.
- Consequences: RV-390 phase 3 waits for proven_c_lib's answer and is planned again on the version that carries it; until then rvfb's overwrite keeps its fault, which Rubraview does not reach (it calls only `rvfb_ops_mkdir`).

## D-448: rvfb Stands On The Public proven_fs v0.149.0; Many Items Go By One Optional Call; Links Are Copied Or Left Out And Counted

- Date: 2026-12-24
- Status: Accepted (owner, 2026-12-24: "proven c lib 쪽은 처리가 끝났으니 새 릴리즈로 벤더링해서 기존 코드 다듬어 주세요").
- Context: proven_c_lib v0.149.0 answered D-447's request: `proven_fs_copy_each` / `_move_each`, `PROVEN_FS_LINKS_COPY_OR_SKIP`, `PROVEN_FS_DIR_OPT_SKIP_BAD_NAMES`.
- Decision: `src/fb/fb_fs_proven.c` calls only the public `proven_fs`, and `check-proven-ways.py` refuses its private layer in rvfb. In place of the plan's slice B (a clash policy in `copy_file`, `copy_tree` and `move`) the vtable gets one optional call, `transfer`, for many items into one folder: a backend that has none keeps its calls as they are, and there an overwrite sets the old file aside until the new one is whole, and refuses folders. Links are copied where the system lets them be made, else left out and counted.
- Alternatives: the clash policy in three calls (every backend changed, the loop written again in rvfb); links refused.
- Consequences: a move no longer replaces a taken name; read-only files are refused, not replaced or removed. On Windows names that differ only in case are one name for relative paths too.

## D-449: The Toolbar's Bar Is The Same Box Without Its Anchor; Archives Have A Sort Of Their Own

- Date: 2026-12-24
- Status: Accepted (owner, 2026-12-18 and 2026-12-24, the requests in R449 and R450); the details below are the agent's choice.
- Context: the owner asked for the Toolbar as a bar at the bottom or as the floating box, with a button on it, and for the order of files and archive pages to be chosen from the Toolbar and the playlist.
- Decision: the bar is a state of the box (`rubraview_box_set_bar`), not a second toolbar: same buttons, groups and pin. Chosen, it is pinned; its pin off, it folds and opens at the window's bottom edge. The archive order (`files.archive_sort`) is kept apart from the folder's (`files.sort_mode`), and the page on screen stays when the order changes; the place in a book is remembered by name order, so another order does not lose it. Choosing an order ends the shuffle.
- Alternatives: a bar of its own with fewer buttons; one order for folders and archives.
- Consequences: a new Toolbar feature works in both without more code; `Tile` and `Type` have no meaning in an archive and are not offered there.

## D-450: A Film's Sound Waits For Its Picture

- Date: 2026-12-24
- Status: Accepted (owner, 2026-12-17 and 2026-12-24, the request in R452); the details are the agent's choice.
- Context: the sound is the clock (D-120), and both decoders started it as the file opened. On the VM the first picture of a 1080p60 film not opened ahead came with the sound 0.28-0.57 s on; the pictures then hurried after it. Under the shuffle no film was ever opened ahead, as only the next in the list was.
- Decision: hold sound and clock until the first picture is shown and one more is decoded, 3 s at most; open ahead the page the film's end leads to.
- Alternatives: moving the clock back to the picture (the sound heard would no longer match it); dropping pictures until caught up (what was seen before).
- Consequences: a film starts its sound later by what its first picture takes, 10-60 ms when opened ahead. A file whose pictures begin more than about 2 s after its sound can stand still for 3 s with FFmpeg, whose sound buffer is then full.

## D-451: The Duplicates Of A Share Are Compared First And Asked About Together

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-17: one question for several files, T681; 2026-12-25: the backlog); the details are the agent's choice.
- Context: the duplicates window removes each file the moment it was compared with the one that stays, that one held open. Where there is no Recycle Bin Windows asked at each.
- Decision: there, the files compared wait, at most 1000, each with the handle of the one that stays; those whose size or time changed since are left; then one question for all.
- Alternatives: a question of our own and a silent delete (a delete for good never goes without Windows' question, RV-329); all of them in one lot (thousands of files open on a server).
- Consequences: Stop before the question removes nothing. A file to go that is changed while the question is up is not noticed, as in Explorer.

## D-452: Leaving A Film Does Not Wait For Its Copy To Reach The Disk

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: the backlog in the recommended order); the details are the agent's choice.
- Context: closing a film on a share flushed its disk copy before the map was saved. On the VM that took over 3 s now and then; the viewer then ended the film's process, and the last part of the map was lost. The map saved every 16 MB while a film plays was never preceded by a flush.
- Decision: no flush at the close; the map is saved at once and Windows writes the copy out in its own time.
- Alternatives: the flush on a thread of its own (the copy stays held, so the same film opened again at once is read without it); a longer wait.
- Consequences: a power cut within seconds of leaving a film can leave a copy whose map names blocks not written, as it could already while the film played. Clearing the cache mends it.

## D-453: SubRip For Films, LRC For Songs; A Conversion Says What It Loses

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "가사 기능 추천대로 진행해 주세요"; SubRip for films: "1 확정").
- Context: lyrics and subtitles can be made from nothing (RV-406), so each needs a format to be written in.
- Decision: a new film subtitle is SubRip (`.srt`), UTF-8 with a BOM; new lyrics are LRC. SubRip is read by nearly every player, television and editor, can be put into MKV and MP4 films as it is, holds both times of a line, and is plain text. SAMI has no end time of its own and few players outside Korea read it; SubStation is for placed and styled words, which the editor does not make; WebVTT is the web's. LRC is what LRCLIB takes and gives.
- Decision: a conversion writes the whole file anew and never touches the one it came from. What the other format cannot hold is said before it is written.
- Alternatives: Lyricsfile (LRCLIB's YAML with word times), left until its makers call it settled; ASS for films, for its styles.
- Consequences: SubStation styles are lost in the other four. The words can be made only by hand: speech to text stays out (D-411).

## D-454: Rubraview Downloads No Program: The Browser Does, And The User's File Is Installed

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "gmic와 ffmpeg 둘 다 파일을 링크로 바로 내려받고, 그 파일을 파일 선택기로 선택하게 하여 자동 설치하는 방향으로 갑시다", "위의 것 처리하고 ... 릴리즈 1.81.0 바랍니다"); amends D-418.
- Context: FFmpeg was fetched by the viewer (not in the Store's copy), G'MIC unpacked and named by hand. A fixed address of the newest file does not last: FFmpeg 9.0's was gone once 9.1 was out, G'MIC's holds its version. The Store's policies (7.20): 10.2.2 forbids changing or extending the described functionality through code included dynamically, 10.2.3 offering to install secondary software that does not enhance the product, 10.1.5 allows, with consent, acquiring extensions that enhance it.
- Decision: in every copy, the maker is asked for the newest file's address, the browser downloads it, and the file the user picks is unpacked, tried and named. The default folder is the user's own Local AppData, `tools.folder` another.
- Alternatives: the viewer's own download kept outside the Store (two ways to explain and test); ProgramData as the default (every user may write there, so one user could put a DLL into another's viewer); Program Files as the default (needs an administrator each time).
- Consequences: one step more than before outside the Store. The browser's file is not compared with the release's SHA-256 before it is unpacked, only said when it is the same; HTTPS, the unpack's rules, the licence and the try in a process of its own remain. Certification is decided by Microsoft's reviewers: these rules make a refusal unlikely, not impossible.

## D-455: Checks First, Then The Selection Area; Formats Held; The Keys To Phase 5

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "1가 2가 3가 4다 5나 6가 7가 8 가" on the report giving each choice with its background, outcome and recommendation).
- Context: v1.82.0 is out; eleven fixes of the 1.78.0 review were built but never seen working on Windows, and three plans waited for an answer.
- Decision: (1) the checks not run are run on Windows before new features. (2) RV-334 in all three slices; the web search puts the area on the clipboard and opens the site's page, Rubraview sending nothing; the site is a setting, Google as it comes. (3) RV-335: only the probe of Windows' recogniser, its results shown to the owner. (4) RV-338 is held. (5) RFC-0013 phases 4 and 5 both. (6) The lyric upload is checked up to the request, nothing sent (T558's 201 stays not run). (7) The kit notice 0.21.0 applied (0.21.1 installed, the kit's version that day). (8) The Store gets a version after the checks and with its listing brought up to date.
- Alternatives: new features first (a fault then has two possible causes); phase 4 alone, which was recommended, since phase 5 changes keys people know.
- Consequences: phase 5 asks RFC-0013's Q2 again, with the whole list of changed keys, before it is put in.

## D-456: 1.83.0; Text Recognised In A Selected Area Only; Key Suggestions Begun

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "네, 이해한 내용대로 계속 진행해 주세요" on three questions, each with its recommendation).
- Context: the Windows checks found two defects in released versions (RV-410); the OCR probe read Korean and English across and Japanese down well, Korean down not at all.
- Decision: (1) RV-334 and RV-410 merged and released as 1.83.0. (2) RV-335 begins with the selected area only: its text recognised by Windows and copied; no text layer over whole pages. (3) RFC-0013 phase 4 as its plan says; the built-in keys do not move.
- Alternatives: a text layer over the whole page (much more work, its quality on scans unknown); OCR held.
- Consequences: the area's text button can be judged on real comics before more is built. Phase 5 is still asked about with the whole list of changed keys.

## D-457: 1.84.0; The Groups P, S And A; R And V No Longer Zoom

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "1. 릴리즈 2. 가. R확대 v 축소도 해제해요 축소 해제는 다른 인접한 키를 찾아봅시다. []라거니 <>라거나 아님 어떤 키에 대해 대문자 소문자로 하거나요."); the zoom's new pair is open.
- Context: RFC-0013's Q2 asked again with the keys that change: `P` (the playlist, to `P P`) and `V` (zoom out). The other old keys stay beside the groups' own.
- Decision: (1) R461 and R462 merged and released as 1.84.0. (2) Phase 5 adds the groups `P`, and `S` and `A` for films and music; `V` is not made a group. (3) `R` and `V` stop zooming (they were D-367's); a pair of neighbouring keys, or one key with and without Shift, takes their place, chosen by the owner. `Plus` and `Minus` stay.
- Alternatives: `V` a group too (the RFC's own); the keys left as they are.
- Consequences: `V` was kept out of the groups for its zoom, so its reason is gone: asked again with the zoom's pair.

## D-458: The Zoom On > And <; V The View Group

- Date: 2026-12-25
- Status: Accepted (owner, 2026-12-25: "1. 가 2. 가").
- Context: D-457 left two things open: the zoom's new pair of keys, and whether `V`, free once it stopped zooming, opens a group after all.
- Decision: (1) `>` zooms in and `<` out (`Shift+Period`, `Shift+Comma`), a text's letters too; `Plus` and `Minus` stay. (2) `V` is the View group, as RFC-0013 §5 has it. A film's `R` stays the next sound track, `A A` beside it. A text's `N` stays its encoding; RFC-0013 §5.3's `N` for the next find, and `Shift+Z` for redo, are not put in.
- Alternatives: `D` / `Shift+D` (free, one hand, no meaning); `]` / `[` (the folder's keys moved to two strokes); `V` left empty.
- Consequences: three keys stop doing what they did: `P` alone, `R` and `V`.

## D-460: Culling And Classify Through A Queue Of File Jobs

- Date: 2026-12-26
- Status: Accepted (the owner's word to go on with RV-415; the choices below are the implementer's).
- Context: a number key's copy or move and Classify's Copy all / Move all ran on the window's thread: 1 GB to another drive held it for five seconds on the test VM, a large film on a slow disk for minutes.
- Decision: (1) one queue, one job at a time: pressing on through a folder neither starts a process a key at once nor meets the limit of 16 jobs, and one disk is not asked for several files together. (2) A move within one volume stays a rename on the window's thread. (3) The file leaves the pages at the press, not at the job's end, so that culling goes on and the film watched by then is not opened again; what did not go comes back. (4) A number key asks about a name taken, as the other copies do. Classify still numbers it unasked, as D-155 says.
- Alternatives: a job for each press (processes and disks fighting, a limit met in seconds); a thread in the viewer (a crash or an exit would end it; D-356's reasons for a process stand).
- Consequences: a question left unanswered holds those after it. A film that is moved is closed first, as before. In a list (not a folder) only the last 64 files that went can come back by themselves.

## D-459: An Archive Is Made Whole Or Not; What The Second Review Left

- Date: 2026-12-26
- Status: Accepted (the owner asked for the review, the plan and the fixes in one; the choices below are the reviewer's, RFC-0020).
- Context: RV-414. Compressing skipped what it could not read and ended as done, so a user who deleted the originals lost it.
- Decision: (1) what a compression was asked for and cannot read ends it as failed, naming the path; no archive is left. (2) A junction is followed as before, to 64 levels, and fails past them. (3) Two folders of one name are joined; files take D-311's "name (2).ext". (4) Not fixed and written down: subtitle files made to be slow (G-20), a volume number of dozens of digits (G-32), the copies of culling and classifying on the UI thread (G-44, RV-415).
- Alternatives: done with a warning (a warning passes unread, and the originals are gone); a question for each file (an unattended job would wait).
- Consequences: a folder with one unreadable subfolder can no longer be compressed as it is: the user leaves it out.

## D-461: Checks, Then FultaArc 0.2.2, Then RV-381; The Store After FultaArc; Books Stay Rows

- Date: 2026-12-27
- Status: Accepted (owner, 2026-12-27: "1가->나->다 2가 3 다 4. 가 5. 가" on the report giving each choice with its background, outcome and recommendation).
- Context: 1.85.3 was out, its packaged program not yet started on Windows; FultaArc 0.2.2 had moved its folders and rewritten its ALZ reader; a Store package of 1.85.3 waited to be submitted.
- Decision: (1) RV-416's checks, then FultaArc 0.2.2 (RV-353), then RV-381. (2) FultaArc after the checks, so that a fault has one possible cause. (3) The Store gets the version that carries FultaArc 0.2.2; 1.85.3 is not submitted. (4) RV-276 is closed as it is: books are rows, no one run of pages across them; opened again if the joins are felt. (5) The site's web fonts (inbox `20261220-023000`) go in with the next release.
- Alternatives: 1.85.3 to the Store after a start on Windows (recommended): its users would have had the archive fixes sooner.
- Consequences: the Store's users wait for the archive fixes of 1.85.3 until the next release.

## D-462: A Share Is Never Asked On The Window's Thread By Culling, Classify Or Copy / Move To; A Film Plays On As Its Folder Changes

- Date: 2026-12-27
- Status: Accepted (the agent's, within D-461 (1); RV-416).
- Context: 1.85.3 beside a share that had stopped answering: one number key held the window for more than thirty seconds, since the folder was made and a rename tried there first. A film being watched began again when another file came back to the list. Of 98 files of a list that could not be moved, 64 came back.
- Decision: (1) a path on a share goes to the job at once, a rename within one share too. (2) The pages change around a film or a song that stays. (3) Every row that went from a list is kept, not the last 64. (4) A rename refused as another device's becomes a copy.
- Alternatives: a time limit on the window's thread (a call to a share cannot be given up safely); the film opened again at its place (its tracks, speed and A-B points lost).
- Consequences: a move within one share starts a process where it was a rename at once. Where the folder has to be listed again (several files back at once in a folder ordered by date or size) the film still begins again. Deleting a file on a share still waits for the share.

## D-463: The Clipboard Is Emptied While Files Are Written Out Of An Archive

- Date: 2026-12-27
- Status: Accepted (the agent's, within D-461 (1); RV-381).
- Context: files copied in an archive reach the clipboard when they are written out, 7.5 s for 92 MB; until then Explorer pasted what had been copied before them.
- Decision: the clipboard is emptied when the writing out starts.
- Alternatives: a data object giving virtual files, or the files only when asked for: Explorer asks for the clipboard's data at once and at every right click (seen 2026-11-06), so it would wait on the extraction, in its own window, each time.
- Consequences: a writing out that is stopped leaves the clipboard empty; what was there before is not put back.

## D-464: The Manual As A PDF, A Release Asset, In English

- Date: 2026-12-27
- Status: Accepted (owner, 2026-12-27: "pdf 매뉴얼도 다른 프로젝트들처럼 똑같은 관례로 만들어 주세요").
- Context: the manual was one Markdown file and a web edition; the other projects' releases also carry it as a PDF and as a ZIP of its pages (doc-standard DS-G5b, DS-M7).
- Decision: `build-manual-pdf.sh` makes both from the same source by the vendored kit, from v1.85.4; they are release assets, linked from the READMEs, the homes and the web manual, and are neither committed nor on the site.
- Alternatives: a Korean edition too, as the others have: there is no Korean manual, and translating one is a work of its own.
- Consequences: two more files a release (five in all); a release needs Typst and the workspace's fonts.

## D-465: The Manual In Korean, Kept Beside The English One

- Date: 2026-12-27
- Status: Accepted (owner, 2026-12-27: "네 그렇게 추천대로 해 주세요", to a Korean manual as its own work for the next release).
- Context: D-464 left the manual in English only; the other projects have both (doc-standard DS-R3, DS-G5b).
- Decision: `docs/manual/rubraview-manual.ko.md`, in plain form (DS-R4), the names on screen those of `lang/ko.txt`. English stays the original. The chapters keep the English file names, so a page has one address in each language; the build compares headings, tables, lists and code of the two and stops at a difference. The release has seven files, the package `manual.ko.md`.
- Alternatives: the Korean manual made from the program's words by a tool: only the key tables can be (they are).
- Consequences: a change of the manual is written twice; what the comparison cannot see is a sentence changed in one only.
