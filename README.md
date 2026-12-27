[한국어](README.ko.md) | **English** — **Rubraview v1.85.5** — [ZIP(x64)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-v1.85.5.zip) · [MSI(x64)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-v1.85.5.msi) · [EXE](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview.exe) · [PDF(en)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-manual-1.85.5-en.pdf) · [PDF(ko)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-manual-1.85.5-ko.pdf) · [HTML(en)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-manual-1.85.5-en-html.zip) · [HTML(ko)](https://github.com/rubidus-api/rubraview/releases/download/v1.85.5/rubraview-manual-1.85.5-ko-html.zip) · [Pages](https://rubidus-api.github.io/rubraview/) · [Microsoft Store v1.39.43](https://apps.microsoft.com/detail/9n99b2x63k7x) · [EXE only](https://github.com/rubidus-api/rubraview/releases/latest/download/rubraview.exe)

# Rubraview

<img src="docs/assets/icon.png" alt="Rubraview icon" width="128" height="128" align="right"> **Web site: <https://rubidus-api.github.io/rubraview/en/>** — every feature with its screenshots.

Lightweight, high-performance Windows desktop multimedia viewer, video player, and batch image processor built with pure C23 and WinAPI.

Unzip and run `rubraview.exe` — or download `rubraview.exe` alone and run it: nothing needs installing. Or get it from the [Microsoft Store](https://apps.microsoft.com/detail/9n99b2x63k7x), which installs it and keeps it up to date. The MSI is for those who want it installed: Program Files, the Start menu, and Explorer's right-click menus (Windows 11's own among them) registered for every user. FFmpeg's DLLs are optional, beside it, only for the formats Media Foundation cannot open. Comic archives — CBZ / ZIP, CB7 / 7z and CBR / RAR (RAR 2.0 to 7.0), solid, split or password-protected — are read by FultaArc (MIT, no UnRAR code), which Rubraview carries in its source. A page inside an archive can be deleted (`Delete`), renamed (`Ctrl+M`) or saved after an edit: a ZIP / CBZ or a 7z / CB7 keeps its format, anything else (a solid 7z, RAR / CBR, ALZ, EGG, a split set) is written again as a ZIP or a 7z of your choice and the old file goes to the Recycle Bin. Encrypted archives are not changed.

> This English README is the canonical version; the Korean one is its translation.

## Background

Lightweight, high-performance Windows desktop multimedia viewer, video player, and batch image processor built with pure C23 and WinAPI. Runs as a single portable executable, via Microsoft Store, or via MSI installer.

## Screenshots

|  |  |
|---|---|
| <img src="docs/manual/images/screenshot-1-picture.png" alt="A picture and the filmstrip" width="420"> | <img src="docs/manual/images/screenshot-2-comic.png" alt="A comic, two pages" width="420"> |
| A picture and the filmstrip | A comic, two pages |
| <img src="docs/manual/images/screenshot-3-video.png" alt="A film with subtitles" width="420"> | <img src="docs/manual/images/screenshot-4-picker.png" alt="The open-file screen" width="420"> |
| A film with subtitles | The open-file screen |
| <img src="docs/manual/images/screenshot-5-info.png" alt="The information window" width="420"> | <img src="docs/manual/images/screenshot-6-settings.png" alt="Settings" width="420"> |
| The information window | Settings |
| <img src="docs/manual/images/screenshot-7-extract.png" alt="Extracting from Explorer, in a window of its own" width="420"> | |
| Extracting from Explorer, in a window of its own | |

The pictures, the comic and the film in these screenshots were generated for them.

## Overview

Rubraview is designed as a fast, bloat-free desktop tool that combines responsive media viewing with flexible non-destructive image adjustments and high-throughput batch operations.

- **GPU-Accelerated Canvas**: Butter-smooth 60–144 FPS pan and sub-pixel zoom powered by Direct2D (D2D1) and Direct3D 11.
- **Zero-Dependency Native Image Decoding**: Decodes JPEG, PNG, GIF, WebP, TIFF, BMP, and ICO out of the box using the native Windows Imaging Component (WIC).
- **AVIF Without A Codec To Install**: a built-in decoder (libavif + dav1d) reads AVIF stills and animations with their transparency; JPEG XL opens where Windows has a codec for it, or with FFmpeg's DLLs beside the program (a moving one plays through FFmpeg). BigTIFF under 4 GB opens as any TIFF.
- **WebP Written Without A Codec To Install**: Export and `--batch --format=webp` write lossy or lossless WebP with the built-in libwebp; an animated GIF, PNG or WebP becomes an animated WebP.
- **Universal Multimedia Playback**: Smooth video decoding, frame-by-frame stepping, and still frame capture via a decoupled FFmpeg (`libavcodec`/`libavformat`) Platform Abstraction Layer.
- **Internet Radio From A Playlist**: station addresses (`http`, `https`, `mms`) in an `.m3u8` / `.m3u` with a title each (`#EXTINF:-1,Title`), or in a `.pls` or `.asx`, listed in the playlist (`P`) and played by FFmpeg, which may reach only the network for them.
- **Comics In The List**: comics and archives are rows of the playlist beside pictures, films and music; a book opens in its row's place and the list reads on past its last page; `Ctrl+V` puts in the files and folders copied in Explorer, everything under a folder.
- **G'MIC's Filters In Edit**: with G'MIC's own command-line program named in Settings › External, about a thousand filters by category with their own settings, or any G'MIC command typed; run as G'MIC's program, never inside ours.
- **FFmpeg's Filters In Edit**: with `avfilter-12.dll` in the FFmpeg folder, about 160 FFmpeg video filters by name with their own options, or any filter graph typed; `--ffmpeg-filter` in the batch.
- **Edit As Steps On A Selection**: a rectangle or an ellipse (with a soft edge) dragged, sized and typed; tones, colour balance, automatic colour, 21 effects, crop and resize as steps on it, undone and redone until saved; save over the original (to the Recycle Bin) or a copy.
- **Resize Your Way**: percent, pixels, or a length in cm, mm or inches at a DPI; HD to 8K, long side, megapixels; in linear light; sharpen after (Nearest, Bilinear, Bicubic, Lanczos-3).
- **Batch Processing Engine**: multi-threaded, from a window or the command line: sizes, crop, cut borders, automatic colour, any effect, canvas, border, watermark, names with counters and replacing, dates kept; the choices tried, remembered, saved and loaded.
- **Classify**: the nine sorting folders in a window; set pictures aside, then copy or move them all at once.
- **Everything About A Picture**: EXIF in full and IPTC, aspect ratio, print size, unique colours, decode time.
- **Text Files, For Reading**: `.txt`, `.log`, `.nfo` and `.md` open as text, in Korean, Japanese and Chinese encodings guessed or chosen; line breaks as they are, all in one run, blank lines dropped, or joined into paragraphs; indents kept or removed; auto-scroll whose speed changes while it runs; the size and the line spacing a key or a wheel away; find, select and copy.
- **In Your Language**: English, Korean, Japanese, Chinese (simplified and traditional) and Persian, following Windows or chosen in Settings › General › Language; a language is a text file in the `lang` folder beside the program, so one can be corrected or added without building anything.
- **Pure C23 Architecture**: Built upon vendored `proven_c_lib` arenas, string slices, and dynamic arrays with zero heap fragmentation.

## Keyboard shortcuts

`?` or `F1` opens this same list in a window of its own, which stays open while
you read. Every key here can be changed on the settings window's Keys
page (`Ctrl+,`), and the table below is generated from the keys the viewer
ships with, so it cannot drift from them.

<!-- keys:begin — generated from src/core/default_keymap.c by scripts/check-actions.py --write; do not edit -->

**Everywhere**

| Keys | What it does |
|---|---|
| `Enter`, `F F`, `W F` | Full screen |
| `Alt+Enter`, `F I` | Rubraview's own properties window of the file (General, Digital Signatures, Security, Details, Previous Versions; Windows' own a button away) |
| `T` | Open or close the Toolbar |
| `Shift+T`, `W P` | Pin the Toolbar open |
| `Ctrl+T`, `W D` | Give the Toolbar a window of its own, or dock it |
| `Ctrl+Shift+T`, `W T` | Always on top of other windows |
| `Shift+Enter`, `W W` | Maximise the window, or back to a window |
| `Ctrl+Shift+Enter`, `W Z` | Window size presets: size and place, size only or place only |
| `Shift+I`, `W O` | Information bar |
| `Ctrl+N`, `W N` | A new window: the viewer once more, nothing open |
| `Ctrl+,`, `W S` | Settings |
| `W K` | The keys window: every key, changed and kept in keymap.ini |
| `H`, `Shift+/`, `F1`, `W H` | This help, in a window of its own |
| `I`, `Ctrl+I` | The file's information (size, pixels, codec, EXIF), text you can mark and copy |
| `Ctrl+Shift+L`, `W L` | This window's log: what it did, kept in memory; save it as text from its window |
| `Ctrl+Shift+K`, `W C` | The names already there that a copy or a move waits on: tick which to keep, or answer all at once |
| `Shift+P`, `P M` | Mini player |
| `Ctrl+Q`, `W X` | Quit |
| `Esc` | Esc: closes what is open; with nothing open, ends the program |
| `Q` | Close the card, menu or panel on top, as Esc does; with none open, nothing (never the program) |
| `` ` ``, `W M` | The sound off and the window down at once |
| `Ctrl+Left` | Window narrower |
| `Ctrl+Right` | Window wider |
| `Ctrl+Up` | Window shorter |
| `Ctrl+Down` | Window taller |
| `Alt+Left` | Move the window left |
| `Alt+Right` | Move the window right |
| `Alt+Up` | Move the window up |
| `Alt+Down` | Move the window down |
| `Up` | Volume up 5% |
| `Down` | Volume down 5% |
| `Esc` | Quit |
| `Esc` | The sound off and the window down at once |
| `F`, `F11`, `Alt+Enter` | Full screen |
| `F`, `Alt+Enter` | Full screen |
| `F10`, `Ctrl+,` | Settings |
| `F1` | This help, in a window of its own |
| `Shift+/`, `F1` | This help, in a window of its own |
| `Up` | Volume up 5% |
| `Down` | Volume down 5% |
| `F`, `Enter` | Full screen |
| `Alt+Enter` | Rubraview's own properties window of the file (General, Digital Signatures, Security, Details, Previous Versions; Windows' own a button away) |
| `W`, `Up` | Volume up 5% |
| `S`, `Down` | Volume down 5% |
| `Enter`, `F F` | Full screen |
| `Shift+T` | Pin the Toolbar open |
| `Ctrl+T` | Give the Toolbar a window of its own, or dock it |
| `Ctrl+Shift+T` | Always on top of other windows |
| `Shift+Enter` | Maximise the window, or back to a window |
| `Ctrl+Shift+Enter` | Window size presets: size and place, size only or place only |
| `Shift+I` | Information bar |
| `Ctrl+N` | A new window: the viewer once more, nothing open |
| `Ctrl+,` | Settings |
| `H`, `Shift+/`, `F1` | This help, in a window of its own |
| `Ctrl+Shift+L` | This window's log: what it did, kept in memory; save it as text from its window |
| `Ctrl+Shift+K` | The names already there that a copy or a move waits on: tick which to keep, or answer all at once |
| `Shift+P` | Mini player |
| `Ctrl+Q` | Quit |
| `` ` `` | The sound off and the window down at once |

**Files (always)**

| Keys | What it does |
|---|---|
| `O`, `Ctrl+O`, `F O` | Open a file |
| `Ctrl+Shift+O`, `G O` | Open a folder |
| `Ctrl+Shift+R`, `F R` | The recent files in a list widget: when each was opened, its size and folder; take files off the list |
| `E` | Adjust the picture |
| `Shift+K` | Colour picker: the colour under the pointer in HEX, RGB, HSL, HSV and OKLCH, copied or dragged |
| `Shift+S`, `F A A` | Select an area of the picture or the film's frame: copy it, save it, cut a JPEG to it or search the web for it |
| `F A C` | Copy the area selected |
| `F A T` | Copy the text in the area selected (read by Windows, on this computer) |
| `F A S` | Save the area selected as a picture |
| `F A X` | Cut the JPEG to the area selected without writing its pixels again, as a new file |
| `F A W` | Search the web for the area selected (asks first; copies it and opens the page) |
| `Ctrl+E`, `F E` | Export |
| `Ctrl+Shift+S`, `F S` | Save a copy as |
| `Ctrl+B`, `F B` | Convert many files |
| `Delete`, `F D` | To the recycle bin; inside an archive it asks: this page, or the whole archive |
| `Shift+Delete`, `F Shift+D` | Delete for good (asks first) |
| `Z`, `Ctrl+Z` | Undo the last file operation (a delete, move, copy, rename, archive change); one that cannot be is said and passed |
| `Ctrl+Y`, `Ctrl+Shift+Z` | Redo what was undone |
| `Ctrl+H`, `F H` | The undo history: every file operation, a click goes back or forward to it |
| `Ctrl+M`, `F2`, `F N` | Rename, keeping the extension; a page inside an archive too |
| `Ctrl+Enter`, `G R` | An Explorer window with this file picked out (the archive, for a page inside one) |
| `Ctrl+P`, `F P` | Print the picture on screen: a panel for the turn, size, scale, place, margin and pictures a sheet, then the system's dialog |
| `F W` | The picture as the desktop's wallpaper: filled, fitted, stretched, centred, tiled or spanned; or only the monitor this window is on |
| `G F` | The favourites, files and folders, in a list widget: open, reorder, remove |
| `Ctrl+Shift+C`, `G C S` | Copy the file on screen to the folder set for it (a page inside an archive too) |
| `Ctrl+Shift+M`, `G M S` | Move the file on screen to the folder set for it |
| `Alt+C`, `G C O` | Copy the file on screen to a folder typed or browsed; one not there yet is made |
| `Alt+M`, `G M O` | Move the file on screen to a folder typed or browsed; one not there yet is made |
| `K` | Classify: the nine folders in a panel; set pictures aside for them, then copy or move them all at once |
| `G D` | Folders card (G D): the default folder and folders 1 to 9, their paths edited or browsed; G C / G M then C / M or a digit copy / move the file there |
| `C`, `G C C` | Copy the file on screen to the folders card's default folder at once (G C C) |
| `X`, `G M M` | Move the file on screen to the folders card's default folder at once (G M M); the next one is shown |
| `G C 1` | Copy the file on screen to the folders card's folder 1 (G C 1) |
| `G C 2` | Copy the file on screen to the folders card's folder 2 (G C 2) |
| `G C 3` | Copy the file on screen to the folders card's folder 3 (G C 3) |
| `G C 4` | Copy the file on screen to the folders card's folder 4 (G C 4) |
| `G C 5` | Copy the file on screen to the folders card's folder 5 (G C 5) |
| `G C 6` | Copy the file on screen to the folders card's folder 6 (G C 6) |
| `G C 7` | Copy the file on screen to the folders card's folder 7 (G C 7) |
| `G C 8` | Copy the file on screen to the folders card's folder 8 (G C 8) |
| `G C 9` | Copy the file on screen to the folders card's folder 9 (G C 9) |
| `G M 1` | Move the file on screen to the folders card's folder 1 (G M 1); the next one is shown |
| `G M 2` | Move the file on screen to the folders card's folder 2 (G M 2); the next one is shown |
| `G M 3` | Move the file on screen to the folders card's folder 3 (G M 3); the next one is shown |
| `G M 4` | Move the file on screen to the folders card's folder 4 (G M 4); the next one is shown |
| `G M 5` | Move the file on screen to the folders card's folder 5 (G M 5); the next one is shown |
| `G M 6` | Move the file on screen to the folders card's folder 6 (G M 6); the next one is shown |
| `G M 7` | Move the file on screen to the folders card's folder 7 (G M 7); the next one is shown |
| `G M 8` | Move the file on screen to the folders card's folder 8 (G M 8); the next one is shown |
| `G M 9` | Move the file on screen to the folders card's folder 9 (G M 9); the next one is shown |
| `Ctrl+C` | Copy the frame on screen (a film, an animation), or the picture itself |
| `Ctrl+Shift+E`, `F Shift+E` | Save the frame on screen as a PNG beside the file |
| `F2` | Rename, keeping the extension; a page inside an archive too |
| `F6` | Copy the file on screen to the folder set for it (a page inside an archive too) |
| `F7` | Move the file on screen to the folder set for it |
| `Shift+F6` | Copy the file on screen to a folder typed or browsed; one not there yet is made |
| `Shift+F7` | Move the file on screen to a folder typed or browsed; one not there yet is made |
| `Ctrl+Z` | Undo the last file operation (a delete, move, copy, rename, archive change); one that cannot be is said and passed |
| `O`, `Ctrl+O` | Open a file |
| `Ctrl+Shift+O` | Open a folder |
| `Ctrl+Shift+R` | The recent files in a list widget: when each was opened, its size and folder; take files off the list |
| `Ctrl+E` | Export |
| `Ctrl+Shift+S` | Save a copy as |
| `Ctrl+B` | Convert many files |
| `Delete` | To the recycle bin; inside an archive it asks: this page, or the whole archive |
| `Shift+Delete` | Delete for good (asks first) |
| `Ctrl+H` | The undo history: every file operation, a click goes back or forward to it |
| `Ctrl+M`, `F2` | Rename, keeping the extension; a page inside an archive too |
| `Ctrl+Enter` | An Explorer window with this file picked out (the archive, for a page inside one) |
| `Ctrl+P` | Print the picture on screen: a panel for the turn, size, scale, place, margin and pictures a sheet, then the system's dialog |
| `Ctrl+Shift+C` | Copy the file on screen to the folder set for it (a page inside an archive too) |
| `Ctrl+Shift+M` | Move the file on screen to the folder set for it |
| `Alt+C` | Copy the file on screen to a folder typed or browsed; one not there yet is made |
| `Alt+M` | Move the file on screen to a folder typed or browsed; one not there yet is made |
| `G` | Folders card (G D): the default folder and folders 1 to 9, their paths edited or browsed; G C / G M then C / M or a digit copy / move the file there |
| `C` | Copy the file on screen to the folders card's default folder at once (G C C) |
| `X` | Move the file on screen to the folders card's default folder at once (G M M); the next one is shown |
| `Ctrl+Shift+E` | Save the frame on screen as a PNG beside the file |

**Moving about (always)**

| Keys | What it does |
|---|---|
| `PageDown`, `Space`, `.`, `Right` | A page turn on: the next page, or the next two in two pages (over a film or music: the next file) |
| `PageUp`, `Backspace`, `Shift+Space`, `,`, `Left` | A page turn back: the page before, or the two before in two pages (over a film or music: the file before) |
| `Home`, `Ctrl+Home`, `G G` | First page |
| `End`, `Ctrl+End`, `G E` | Last page |
| `Ctrl+PageDown`, `G T` | Ten pages on |
| `Shift+PageDown`, `G S` | A file turn: exactly one file on, in any layout (in two pages the pairs move by one page, so the facing pages come right) |
| `Shift+PageUp`, `G Shift+S` | A file turn: exactly one file back, in any layout (in two pages the pairs move by one page) |
| `Ctrl+PageUp`, `G Shift+T` | Ten pages back |
| `Ctrl+Backspace`, `G U` | Up to the folder |
| `]`, `G N` | Next folder or archive |
| `[`, `G P` | Previous folder or archive |
| `L`, `Ctrl+L` | The files in the archive (or the folder) in a window of their own, with a preview; a click or Enter goes to one |
| `Shift+F` | Filmstrip |
| `P P` | The playlist, or this folder's files, floating over the picture |
| `Ctrl+V` | Files and folders copied in Explorer join the list (what is under a folder, its subfolders too) |
| `Alt+N`, `V E` | Read the open archive's file names in the next code page (Shift-JIS, GBK, Big5, ...), for that archive only |
| `F3` | The files in the archive (or the folder) in a window of their own, with a preview; a click or Enter goes to one |
| `F4` | Filmstrip |
| `Shift+/` | This help, in a window of its own |
| `PageDown`, `Space`, `Enter`, `.` | A page turn on: the next page, or the next two in two pages (over a film or music: the next file) |
| `PageDown`, `Space`, `Enter`, `.`, `Right` | A page turn on: the next page, or the next two in two pages (over a film or music: the next file) |
| `PageUp`, `Backspace`, `Shift+Space`, `,` | A page turn back: the page before, or the two before in two pages (over a film or music: the file before) |
| `Shift+Right`, `Ctrl+PageDown` | Ten pages on |
| `Shift+Left`, `Ctrl+PageUp` | Ten pages back |
| `PageDown`, `Space`, `.`, `Right` | A page turn on: the next page, or the next two in two pages (over a film or music: the next file) |
| `PageUp`, `Backspace`, `Shift+Space`, `,`, `Left` | A page turn back: the page before, or the two before in two pages (over a film or music: the file before) |
| `Ctrl+L` | The files in the archive (or the folder) in a window of their own, with a preview; a click or Enter goes to one |
| `Shift+N` | Read the open archive's file names in the next code page (Shift-JIS, GBK, Big5, ...), for that archive only |
| `D`, `PageDown`, `Space`, `.`, `Right` | A page turn on: the next page, or the next two in two pages (over a film or music: the next file) |
| `A`, `PageUp`, `Backspace`, `Shift+Space`, `,`, `Left` | A page turn back: the page before, or the two before in two pages (over a film or music: the file before) |
| `Home`, `Ctrl+Home` | First page |
| `End`, `Ctrl+End` | Last page |
| `Ctrl+PageDown` | Ten pages on |
| `Shift+PageDown` | A file turn: exactly one file on, in any layout (in two pages the pairs move by one page, so the facing pages come right) |
| `Shift+PageUp` | A file turn: exactly one file back, in any layout (in two pages the pairs move by one page) |
| `Ctrl+PageUp` | Ten pages back |
| `Ctrl+Backspace` | Up to the folder |
| `]` | Next folder or archive |
| `[` | Previous folder or archive |
| `P` | The playlist, or this folder's files, floating over the picture |
| `Alt+N` | Read the open archive's file names in the next code page (Shift-JIS, GBK, Big5, ...), for that archive only |

**Pictures (a picture, a comic's page, an animation, a film)**

| Keys | What it does |
|---|---|
| `Alt+0`, `F 0` | Rating: none |
| `Alt+1`, `F 1` | Rating: 1 star, kept in a .xmp file beside the picture |
| `Alt+2`, `F 2` | Rating: 2 stars, kept in a .xmp file beside the picture |
| `Alt+3`, `F 3` | Rating: 3 stars, kept in a .xmp file beside the picture |
| `Alt+4`, `F 4` | Rating: 4 stars, kept in a .xmp file beside the picture |
| `Alt+5`, `F 5` | Rating: 5 stars, kept in a .xmp file beside the picture |
| `Alt+-`, `F X` | Rating: rejected |
| `1` | Fit to the window |
| `2` | Fit to the width |
| `3` | Fit to the height |
| `4` | Actual size (1:1) |
| `0` | Zoom back to 100%: the size the fit option gives, centred |
| `5` | Smart fit (shrink only) |
| `6` | Stretch to fill |
| `Ctrl+Shift+A`, `V A` | Shape shown in: the file's own, 4:3, 16:9, cinema, paper ... (round) |
| `Shift+L`, `V L` | Keep the fit for the next files |
| `+`, `Shift+.` | Zoom in |
| `-`, `Shift+,` | Zoom out |
| `Shift+Left` | A zoomed picture: see further left |
| `Shift+Right` | A zoomed picture: see further right |
| `Shift+Up` | A zoomed picture: see further up (the webtoon strip scrolls) |
| `Shift+Down` | A zoomed picture: see further down (the webtoon strip scrolls) |
| `Y` | Rotate clockwise |
| `Shift+Y` | Rotate anticlockwise |
| `B`, `V H` | Flip left-right |
| `Shift+B`, `V V` | Flip upside down |
| `Shift+J`, `V N` | Crisp scaling for pixel art |
| `J`, `V J` | Pixel grid past 400% |
| `N` | Layout: one page, two pages, webtoon (one long strip), comic (wide scans in halves) — the next of them; two pages and comic are each followed by the same read right to left; a tap on its button lists them to choose from |
| `Ctrl+R`, `P H` | Shuffle on or off: Next picks at random among pictures, films and songs, Previous goes back the way it came |
| `Shift+N`, `V B` | First page alone: in the two-page view, as a book's cover |
| `V C` | The picture's middle on the window's, its size as it is (a double click does it too) |
| `V Z` | Zoom round: real size (0%), 20%, 40% ... 200%, real size again; a tap on its button lists them to choose from |
| `V F` | Fit round: window, width, height, smart, stretch, window again; a tap on its button lists them to choose from |
| `G` | Pixel grid past 400% |
| `Shift+G` | Pixel grid past 400% |
| `Left` | A zoomed picture: see further left |
| `Right` | A zoomed picture: see further right |
| `Up` | A zoomed picture: see further up (the webtoon strip scrolls) |
| `Down` | A zoomed picture: see further down (the webtoon strip scrolls) |
| `Shift+A` | Shape shown in: the file's own, 4:3, 16:9, cinema, paper ... (round) |
| `L` | Keep the fit for the next files |
| `+` | Zoom in |
| `-` | Zoom out |
| `R` | Rotate clockwise |
| `Shift+R` | Rotate anticlockwise |
| `H` | Flip left-right |
| `V` | Flip upside down |
| `N` | Crisp scaling for pixel art |
| `B` | Layout: one page, two pages, webtoon (one long strip), comic (wide scans in halves) — the next of them; two pages and comic are each followed by the same read right to left; a tap on its button lists them to choose from |
| `Shift+B` | Detect two-page spreads |
| `Alt+0` | Rating: none |
| `Alt+1` | Rating: 1 star, kept in a .xmp file beside the picture |
| `Alt+2` | Rating: 2 stars, kept in a .xmp file beside the picture |
| `Alt+3` | Rating: 3 stars, kept in a .xmp file beside the picture |
| `Alt+4` | Rating: 4 stars, kept in a .xmp file beside the picture |
| `Alt+5` | Rating: 5 stars, kept in a .xmp file beside the picture |
| `Alt+-` | Rating: rejected |
| `Ctrl+Shift+A` | Shape shown in: the file's own, 4:3, 16:9, cinema, paper ... (round) |
| `Shift+L` | Keep the fit for the next files |
| `R`, `+` | Zoom in |
| `V`, `-` | Zoom out |
| `B` | Flip left-right |
| `Shift+B` | Flip upside down |
| `Shift+J` | Crisp scaling for pixel art |
| `J` | Pixel grid past 400% |
| `Ctrl+R` | Shuffle on or off: Next picks at random among pictures, films and songs, Previous goes back the way it came |
| `Shift+N` | First page alone: in the two-page view, as a book's cover |

**Pages inside one file (a TIFF or an ICO of several pages)**

| Keys | What it does |
|---|---|
| `.`, `G I` | Next page of the file |
| `,`, `G Shift+I` | Previous page of the file |
| `.` | Next page of the file |
| `,` | Previous page of the file |

**Slide show (while one runs; U starts one anywhere)**

| Keys | What it does |
|---|---|
| `U`, `P S` | Start or stop the slide show |
| `Ctrl+]`, `P U` | Faster slides (0.5 s) |
| `Ctrl+[`, `P Shift+U` | Slower slides (0.5 s) |
| `Ctrl+Shift+]`, `P F U` | Faster slides (0.1 s) |
| `Ctrl+Shift+[`, `P F Shift+U` | Slower slides (0.1 s) |
| `S`, `F5` | Start or stop the slide show |
| `S` | Start or stop the slide show |
| `U` | Start or stop the slide show |
| `Ctrl+]` | Faster slides (0.5 s) |
| `Ctrl+[` | Slower slides (0.5 s) |
| `Ctrl+Shift+]` | Faster slides (0.1 s) |
| `Ctrl+Shift+[` | Slower slides (0.1 s) |

**Playing (a film, music, an animation)**

| Keys | What it does |
|---|---|
| `Space` | Play / pause |
| `.`, `P F F` | One frame forward |
| `,`, `P F Shift+F` | One frame back |
| `Ctrl+]`, `P U` | Faster (0.25x a step) |
| `Ctrl+[`, `P Shift+U` | Slower (0.25x a step) |
| `Ctrl+\`, `P N` | Normal speed |
| `Right` | 5 seconds on; its Toolbar button, held, offers 5 s, 10 s, 30 s, 1 min and 5 min to drag onto |
| `Left` | 5 seconds back; its Toolbar button, held, offers 5 s to 5 min the same way |
| `Shift+PageDown` | 30 seconds on |
| `Ctrl+Shift+Right`, `P F L` | 1 second on |
| `Ctrl+Shift+Left`, `P F E` | 1 second back |
| `Shift+PageUp` | 30 seconds back |
| `M` | Mute / sound |
| `Shift+[`, `P A` | Repeat from here (A) |
| `Shift+]`, `P B` | Repeat to here (B) |
| `\`, `P C` | Repeat off |
| `Shift+\`, `P E` | Repeat by number: the A-B box (Toolbar `Set A-B`), A = now and B = now take the moment playing |
| `Ctrl+R`, `P R` | At the end of a film or a song: stop, the next file, this one again, all round, shuffle; a tap on its button lists them to choose from |
| `P X` | Stop, and back to the beginning |
| `Shift+Right` | 30 seconds on |
| `Shift+Left` | 30 seconds back |
| `Up` | Volume up 5% |
| `Down` | Volume down 5% |
| `Right` | 5 seconds on; its Toolbar button, held, offers 5 s, 10 s, 30 s, 1 min and 5 min to drag onto |
| `Left` | 5 seconds back; its Toolbar button, held, offers 5 s to 5 min the same way |
| `Shift+M` | Mute / sound |
| `D`, `Right` | 5 seconds on; its Toolbar button, held, offers 5 s, 10 s, 30 s, 1 min and 5 min to drag onto |
| `A`, `Left` | 5 seconds back; its Toolbar button, held, offers 5 s to 5 min the same way |
| `.` | One frame forward |
| `,` | One frame back |
| `Ctrl+]` | Faster (0.25x a step) |
| `Ctrl+[` | Slower (0.25x a step) |
| `Ctrl+\` | Normal speed |
| `Ctrl+Shift+Right` | 1 second on |
| `Ctrl+Shift+Left` | 1 second back |
| `Shift+[` | Repeat from here (A) |
| `Shift+]` | Repeat to here (B) |
| `\` | Repeat off |
| `Shift+\` | Repeat by number: the A-B box (Toolbar `Set A-B`), A = now and B = now take the moment playing |
| `Ctrl+R` | At the end of a film or a song: stop, the next file, this one again, all round, shuffle; a tap on its button lists them to choose from |
| `U` | Subtitles half a second earlier |
| `Shift+U` | Subtitles half a second later |
| `Ctrl+U` | Subtitles a tenth of a second earlier |
| `Ctrl+Shift+U` | Subtitles a tenth of a second later |
| `Alt+U` | Subtitles back to the file's own times |

**Films**

| Keys | What it does |
|---|---|
| `U`, `S E` | Subtitles half a second earlier |
| `Shift+U`, `S L` | Subtitles half a second later |
| `Ctrl+U`, `S F E` | Subtitles a tenth of a second earlier |
| `Ctrl+Shift+U`, `S F L` | Subtitles a tenth of a second later |
| `Alt+U`, `S R` | Subtitles back to the file's own times |
| `R`, `A A` | Next sound track; a tap on its button lists them to choose from |
| `B`, `S S` | Next subtitles |
| `Shift+B`, `S W` | The film's subtitles as a list in a window of their own: a click goes to one, the boxes choose, Earlier and Later move the chosen |
| `Insert` | A subtitle of the word empty where the film is, two seconds long, to be written later; with no subtitle file, the film's own is made (`film.srt`, a song's `song.lrc`) |
| `Shift+Insert` | The subtitle on, or the last one, goes away where the film is |
| `Shift+E` | Adjust the film: light, colour, a brightness curve, blur, sharpening and the upscaler, as it plays (Shift+E) |
| `S O` | Subtitles on or off |
| `S C` | Choose the subtitles from a list |
| `S X` | Save the film's subtitles: the text ones inside a Matroska film as files beside it (`film.kor.srt`, `film.eng.ass`); the film is not changed |
| `A O` | Sound output: Windows' default for every app, or this app's sound alone to another device |
| `A E` | The equaliser's next preset; a tap on its button lists them to choose from |
| `A B` | The equaliser's ten bands, in a widget over the picture |
| `A N` | Night mode: loud passages brought down |
| `Z` | Subtitles half a second earlier |
| `X` | Subtitles half a second later |
| `Shift+Z` | Subtitles a tenth of a second earlier |
| `Shift+X` | Subtitles a tenth of a second later |
| `Alt+Z` | Subtitles back to the file's own times |
| `A` | Next sound track; a tap on its button lists them to choose from |
| `C` | Next subtitles |
| `Shift+C` | The film's subtitles as a list in a window of their own: a click goes to one, the boxes choose, Earlier and Later move the chosen |
| `R` | Next sound track; a tap on its button lists them to choose from |
| `B` | Next subtitles |
| `Shift+B` | The film's subtitles as a list in a window of their own: a click goes to one, the boxes choose, Earlier and Later move the chosen |

**Music**

| Keys | What it does |
|---|---|
| `A V` | The analyser: bars, the wave, or none; a tap on its button lists them to choose from |

**Text (a text page)**

| Keys | What it does |
|---|---|
| `Y` | Turn a text page a quarter clockwise |
| `Shift+Y` | Turn a text page a quarter anticlockwise |
| `Space` | Auto-scroll a text file: start or stop |
| `Ctrl+R` | Text: read the file again, at the same place |
| `Ctrl+]`, `Shift+Up`, `P U` | Auto-scroll faster |
| `Ctrl+[`, `Shift+Down`, `P Shift+U` | Auto-scroll slower |
| `Down` | Text: a line down (while auto-scrolling, faster) |
| `Up` | Text: a line up (while auto-scrolling, slower) |
| `PageDown` | Text: a screen down; at the end, the next file |
| `PageUp`, `Shift+Space` | Text: a screen up; at the start, the file before |
| `Home`, `G G` | Text: to its start |
| `End`, `G E` | Text: to its end |
| `+`, `Shift+.`, `Ctrl++` | Text: larger letters |
| `-`, `Shift+,`, `Ctrl+-` | Text: smaller letters |
| `Alt++`, `V S` | Text: more space between lines |
| `Alt+-`, `V Shift+S` | Text: less space between lines |
| `B`, `V P` | Text: line breaks as they are, all in one run, blank lines dropped, or paragraphs, round; a tap on its button lists them to choose from |
| `Shift+B`, `V I` | Text: remove or keep the indents |
| `U`, `V W` | Text: wrap lines to the window, or not |
| `Ctrl+F` | Text: find |
| `Ctrl+G` | Text: find the next |
| `Ctrl+Shift+G` | Text: find the one before |
| `N`, `V E` | Text: read the file in the next encoding; a tap on its button lists them to choose from |
| `Ctrl+C` | Text: copy what is selected |
| `Ctrl+A` | Text: select all |
| `S`, `Space` | Auto-scroll a text file: start or stop |
| `Down` | Text: a line down (while auto-scrolling, faster) |
| `Up` | Text: a line up (while auto-scrolling, slower) |
| `PageDown` | Text: a screen down; at the end, the next file |
| `PageUp`, `Shift+Space` | Text: a screen up; at the start, the file before |
| `+`, `Ctrl++` | Text: larger letters |
| `-`, `Ctrl+-` | Text: smaller letters |
| `W` | Text: wrap lines to the window, or not |
| `Shift+N` | Text: read the file in the next encoding; a tap on its button lists them to choose from |
| `S`, `Down` | Text: a line down (while auto-scrolling, faster) |
| `W`, `Up` | Text: a line up (while auto-scrolling, slower) |
| `D`, `PageDown` | Text: a screen down; at the end, the next file |
| `A`, `PageUp`, `Shift+Space` | Text: a screen up; at the start, the file before |
| `Home` | Text: to its start |
| `End` | Text: to its end |
| `Ctrl+]`, `Shift+Up` | Auto-scroll faster |
| `Ctrl+[`, `Shift+Down` | Auto-scroll slower |
| `R`, `+`, `Ctrl++` | Text: larger letters |
| `V`, `-`, `Ctrl+-` | Text: smaller letters |
| `Alt++` | Text: more space between lines |
| `Alt+-` | Text: less space between lines |
| `B` | Text: line breaks as they are, all in one run, blank lines dropped, or paragraphs, round; a tap on its button lists them to choose from |
| `Shift+B` | Text: remove or keep the indents |
| `U` | Text: wrap lines to the window, or not |
| `N` | Text: read the file in the next encoding; a tap on its button lists them to choose from |

**The open-file screen (before the keys of everywhere)**

| Keys | What it does |
|---|---|
| `S`, `Ctrl+F` | Find by name: the list of the open-file screen narrowed as you type |
| `F5` | The open-file screen: list the folder again (F5) |
| `Ctrl+L` | The open-file screen: type a path |
| `Ctrl+D` | The open-file screen: make the folder on screen a favourite, or no longer one |
| `Ctrl+Shift+N` | The open-file screen: a new folder, its name typed |
| `Ctrl+C` | The open-file screen: what is picked on the clipboard to copy, as Explorer takes it |
| `Ctrl+X` | The open-file screen: what is picked on the clipboard to move, as Explorer takes it |
| `Ctrl+V` | The open-file screen: the files on the clipboard copied or moved into the folder on screen |
| `Ctrl+A` | The open-file screen: pick everything |
| `Ctrl+Z` | The open-file screen: undo the last file change |
| `Ctrl+Y`, `Ctrl+Shift+Z` | The open-file screen: redo a file change undone |
| `Ctrl+H` | The open-file screen: the panel of file changes, to undo |
| `Alt+Left` | The open-file screen: back to the folder before |
| `Alt+Right` | The open-file screen: forward again |
| `Alt+Up` | The open-file screen: up a folder |

**No key of its own: on the Toolbar or the right click**

| Where | What it does |
|---|---|
| Toolbar `Volume` | Volume: a bar by the button to set it, its percent pressed to type it in a card; the wheel over the button sets it at once |
| Toolbar `1x` | The next playback speed; dragged up or down, or with the wheel over it, 0.1x at a time; a tap on its button lists them to choose from |
| Toolbar `A-B` | A-B repeat: from here, to here, off |
| Toolbar `Send` | Send: where the file on screen goes, in a list (copy or move to the folder set or another, or Classify) |
| Toolbar `Notices` | Notices: this run's messages with when they were said |
| Toolbar `Bar` | The Toolbar as a bar along the bottom, or as the floating box |
| Toolbar `Hide` | Hide the title bar and the Floating Icon Group until the picture is clicked |
| Toolbar `Sort` | Sort: the order the pictures or pages are turned in, in a folder or an archive (name, size, date ...), rising or falling |
| Toolbar `Wheel strip` | Thumbnails while the wheel turns pages |
| Toolbar `Edit` | Text: open the file in the editor Settings > Text names (Notepad without one) |
| Toolbar `Delay` | The slide show's delay: a tap lists 1, 2, 3, 5 and 10 seconds; the wheel over it, or a drag up or down, moves it half a second |
| Right click `Open` | Open what was right-clicked in the open-file screen |
| Right click `Open in the text viewer` | Open the file that was right-clicked in the text viewer, whatever its kind |
| Right click `Look inside (an archive)` | Look inside the archive right-clicked: its folders and files |
| Right click `Add to the list`, Right click `Add them to the list` | Add what is picked to the list on screen |
| Right click `Extract into a folder of its name`, Right click `Extract each into a folder of its name` | The picked archives written out, each into a folder of its name |
| Right click `Extract here (smart)`, Right click `Extract each here (smart)` | The picked archives written out here: as they are when all is in one top folder, else into a folder of the name |
| Right click `Extract to...`, Right click `Extract them to...` | The picked archives written out into a folder chosen |
| Right click `Compress to a ZIP`, Right click `Compress them to a ZIP` | The picked files and folders packed into a ZIP beside them, at once |
| Right click `Compress...`, Right click `Compress them...` | The picked files and folders packed: the new archive's place and name, ZIP or 7z, its level, a password |
| Right click `Copy`, Right click `Copy them` | What is picked on the clipboard to copy, as Explorer takes it (Ctrl+C) |
| Right click `Cut`, Right click `Cut them` | What is picked on the clipboard to move, as Explorer takes it (Ctrl+X) |
| Right click `Copy the whole path`, Right click `Copy their paths` | Copy the paths of what is picked |
| Right click `Show in Explorer` | Show in Explorer what was right-clicked |
| Right click `Favourite (in or out)` | Make the file or folder that was right-clicked a favourite, or no longer one |
| Right click `New folder here`, Right click `New folder` | Make a new folder in the folder on screen and type its name (Ctrl+Shift+N) |
| Right click `Rename` | Rename the file or folder that was right-clicked |
| Right click `Change extensions...`, Right click `Change their extensions...` | Give the picked files new extensions, one for each extension they have |
| Right click `Move the date taken...`, Right click `Move their dates taken...` | The date taken of the picked JPEG and TIFF pictures moved by an amount (a camera clock that was wrong) |
| Right click `Rating` | Rate the picked pictures with 1 to 5 stars, on the row of a right-click list |
| Right click `Copy to...`, Right click `Copy them to...` | Copy what is picked to a folder |
| Right click `Move to...`, Right click `Move them to...` | Move what is picked to a folder |
| Right click `To the recycle bin`, Right click `Them to the recycle bin` | Put what is picked in the recycle bin |
| Right click `Apps' items (Windows 11)` | The items installed apps add to Windows 11's menu for the file, read by a process of its own and shown in this list |
| Right click `Classic Explorer menu` | Explorer's classic menu of the file (Show more options: shell extensions, Send to, Open with) |
| Right click `Make a playlist of them` | Make a playlist of what is picked |
| Right click `Pick none` | Pick nothing in the open-file screen |
| Right click `Paste` | The files on the clipboard, from here or Explorer, copied or moved into the folder on screen (Ctrl+V) |
| Right click `Open` | Navigate the open-file screen to the breadcrumb folder right-clicked |
| Right click `Open in new window` | Open the breadcrumb folder right-clicked in a new window |
| Right click `Copy the whole path` | Copy the path of the breadcrumb folder right-clicked |
| Right click `Show in Explorer` | Open the breadcrumb folder right-clicked in Explorer |
| Right click `Favourite (in or out)` | Make the breadcrumb folder right-clicked a favourite, or no longer one |
| Right click `Open` | A file of a list, right-clicked: open it |
| Right click `Copy the whole path` | A file of a list, right-clicked: its whole path to the clipboard |
| Right click `Show in Explorer` | A file of a list, right-clicked: shown selected in Explorer |
| Right click `Take out of the list` | A file of a list, right-clicked: out of the list (the file stays) |
| Right click `Delete the file...` | A file of a list, right-clicked: to the recycle bin, after a warning and a yes |
| Right click `Add to favourites` | Make the file on screen a favourite, or no longer one |
| Right click `One page` | Layout: one page at a time |
| Right click `Two pages` | Layout: two pages side by side |
| Right click `Webtoon` | Layout: every page one under the other, one long strip |
| Right click `New subtitle file` | Make the film's own subtitle file, or a song's lyrics file, with nothing in it yet |
| Right click `Find lyrics online...` | Look the song's lyrics up at LRCLIB and pick one to keep beside it |
| Right click `Edit lyrics` | The song's .lrc in Notepad; what is saved shows at once |
| Right click `Upload lyrics to LRCLIB...` | Send the song's .lrc to LRCLIB, for everyone (no account) |
| Title bar ☰ `Align the Floating Icon Group` | The Floating Icon Group back in the bottom-right corner, over the information bar when it is shown |
| Title bar ☰ `Remove duplicate files...` | Remove duplicate files: the same files of the folder in the file browser, set by set, which stay and which go |

<!-- keys:end -->

## Mouse and touch

| Do this | And this happens |
|---|---|
| Click the left or right part of the window | The file before or the next one, in every layout (right to left too) |
| Click the middle | Nothing |
| Double-click the picture | Its middle back on the window's |
| Hold the left button still for a moment | The right-click list |
| Hold the left button and drag | Moves a picture zoomed past the window, and the webtoon strip |
| Hold a Toolbar back / forward button | Five steps open over it — 5 s, 10 s, 30 s, 1 min, 5 min; drag onto one and let go (a tap seeks 5 s) |
| Click the Toolbar's seek bar | Goes there, in a film, a song or an animated GIF / WebP / PNG |
| Middle click | Actual size, and back to fit |
| The mouse's back / forward buttons | Previous / next page |
| Click on a film or on music | Pause / play |
| Pointer resting in the middle of the window | The navigator: a page bar and buttons for the page, the picture, first / last, the archive or folder beside; X closes it |
| Wheel over a picture or a book | The next or the previous file or page (zoomed in: the picture up and down); which way is a setting (Settings › Viewer, and Video for the volume) |
| `Ctrl` + wheel, or the wheel over the zoom button | Zoom in or out, 10 % a notch |
| Click the zoom button | Real size (0%), 20% to 200% by twenties, real size again |
| Wheel over a Toolbar button that chooses one of several | The one before or after |
| Wheel over the Toolbar's bar | The size of file names and messages |
| Wheel while a film or music plays | Volume |
| `Shift` + wheel | Ten pages back or forward |
| Wheel over the filmstrip | Goes through its thumbnails; click one to go to it |
| Floating Icon Group **F**: click, drag, wheel, `Alt` + wheel | Opens or folds the Toolbar (never pinned); moves the widget; buttons a row; see-through |
| Floating Icon Group **T**: point, drag, wheel | Opens the Toolbar while pointed at; up or down through the files, sideways through the folders or archives; button size |
| Point at the window's top edge | The title bar: ☰ (its list), the name (the open-file screen), **Set P H T F _ [] R X**; drag it to move the window, double-click it to maximise |
| Point near the middle of the left or right side | A button for the previous or next page |
| Drop files or a folder on the window | Opens them |
| Touch: drag, pinch | Moves the picture, zooms it |
| Touch: a drag sideways over a fitted page | Turns the page |

## Keys in the other windows

These belong to their window and are not in the keys window.

| Where | Keys |
|---|---|
| The file picker (`O`) | Arrows, `PageUp` / `PageDown`, `Home` / `End` move, with `Shift` picking a range; `Space` ticks one; `Enter` opens (`Shift+Enter` shows an archive's pages as tiles); `Backspace` goes up a folder; `Esc` closes. Its other keys (`F5`, `Ctrl+L`, `Ctrl+C`, `Alt+Up`, ...) are in the key table above, under the browser, and change in the keys window. Right-click an archive for its pages, a starred folder to rename it |
| The file list window (`Ctrl+L`) | `Up` / `Down`, `PageUp` / `PageDown`, `Home` / `End` choose a file and preview it; `Enter` or a click turns the viewer to it; `Esc` closes; every other key does what it does in the viewer |
| Settings (`Ctrl+,`) | `Up` / `Down` move; `Left` / `Right` change a value (`PageUp` / `PageDown` by ten steps); `Enter` or `Space` switches or presses; `Tab` / `Shift+Tab` change the page; `Esc` closes |
| Help (`?`, `F1`), information (`I`) | `Up` / `Down`, `PageUp` / `PageDown`, `Home` / `End` scroll; `Esc` closes |
| The playlist (`P`) | A click goes to a file, the wheel scrolls, `Esc` closes |
| Rename (`Ctrl+M`), a typed path, a password | `Enter` accepts, `Esc` gives up |

## Layouts

`B`, the Toolbar's Layout button and a book's right click choose one of six, and Settings > Viewer > Layout keeps it:
**single** (one page), **dual** (two side by side), **webtoon** (every page one under the other at one width, read as
one long strip) and **comic** (one page, a wide scan as its two halves) — and **dual-rtl** and **comic-rtl**, each right
after its own, read right to left as a Japanese comic is: the earlier page on the right, a wide scan's right half first,
clicks and swipes turning the other way. In two pages the page you pick is always the first one shown; Settings >
Viewer > "Two pages: the first page alone" makes a book with its cover by itself (a settings file's old `book` keeps
it on), and `Shift+PageDown` / `Shift+PageUp` or the `+1 page` button after Layout move the pairing by one page.

## Explorer's right-click menu

Settings > Explorer registers a **Rubraview** item on the extensions you switch on — Open, Open these only, Add to the
list, Browse the archive, Convert..., Print... — each working on one file or on many selected together. For this user
it is the classic menu ("Show more options" on Windows 11); "for every user" (an administrator, once) also puts it in
Windows 11's own menu, using `rubraview_menu.dll` and `rubraview_menu.msix` from the zip (they must stay beside `rubraview.exe`). The MSI does that registration when it installs. Plain archives (ZIP, 7z, RAR,
ALZ, EGG) get the menu without becoming Rubraview's to open by double click.

## Command line

| Run | For |
|---|---|
| `rubraview.exe FILE` (or a folder, or an archive) | Opens it. With a window already open the file goes to it: added to the end of its list and shown (Settings > General > Opening a file from Explorer changes this) |
| `--sort=natural\|lexical\|modified\|created\|size\|random`, `--descending`, `--ascending` | The order of this run's folders, over the settings |
| `--recursive` (without `--batch`) | Subfolders are read into the same sequence |
| `--new-instance`, `--new-window FILES...` | A window of its own whatever the settings say |
| `--register-shell`, `--unregister-shell` | Makes Windows open files with Rubraview and puts Rubraview in Explorer's right-click menu, or takes that back. `--types=jpg,png,comics,...` (extensions, or `pictures`, `comics`, `video`, `music`, `archives`, `all`) for some only; `--no-types` / `--no-menu` leave one of the two as it is; `--all-users` from an administrator's prompt for every user (and Windows 11's own menu); `--setup` is the installer's (it ends with 0 when only Windows 11's menu could not be registered). The same is in Settings > Explorer |
| `--wipe-shell` | Removes every Rubraview entry from Explorer's right-click menu and the file types, those an older version or another copy registered too. With `--all-users`, from an administrator's prompt, for every user. |
| `--open`, `--new-window`, `--open-only`, `--add`, `--browse`, `--convert`, `--print` `FILES...` | What the right-click menu's items run: open; open in a new window; open only these; add to the open window's list; an archive's entries; the batch panel on these; print |
| `--batch ...` | Converts many files without a window; the [manual](docs/manual/rubraview-manual.md) lists its options |
| `--version` | The version |

## For administrators: installing on many computers

The MSI is a Windows Installer package, so Group Policy, Intune, Configuration Manager and the like can deploy it. It installs for every user of the computer and needs administrator rights.

**Install, and upgrade:**

```bat
msiexec /i rubraview-v<version>.msi /qn RPCLOSE=no /l*v "%TEMP%\rubraview-install.log"
```

The same command with a newer MSI replaces the older version. An older MSI does not go over a newer version (1603).

**Remove:**

```bat
msiexec /x rubraview-v<version>.msi /qn RPCLOSE=no RPEXTRA=keep /l*v "%TEMP%\rubraview-remove.log"
```

Without the `.msi` file, give the product code in its place. Every version has its own; in PowerShell put it in quotes (`"{...}"`). Each user's settings and history stay.

| Property | What it does |
|---|---|
| `RPCLOSE=no` | Goes on without closing a Rubraview that is open; it stays the old version until it is opened again |
| `RPCLOSE=yes` | Closes every open Rubraview, then goes on. **Unsaved work in it can be lost.** |
| `RPEXTRA=keep` | On removal, keeps files that were put in the program's folder later, such as FFmpeg's DLLs |
| `RPEXTRA=delete` | On removal, deletes those files too |
| `INSTALLDIR="D:\Apps\Rubraview"` | Installs in another folder. **Give it again at every upgrade**: without it the new version goes to Program Files |

With `/qn` there is no window to ask in: when Rubraview is open and `RPCLOSE` is not given, or a removal finds such files and `RPEXTRA` is not given, it stops with 1603 and changes nothing.

| Exit code | Meaning |
|---|---|
| 0 | Done |
| 3010 | Done; Windows must be restarted (it is not restarted by itself) |
| 1603 | Failed, and put back as it was; the log says why |
| 1618 | Another installation is running; try again later |

- **Intune:** add it as a Win32 app with the commands above, and detect it by the MSI product code.
- **Group Policy:** add the `.msi` as *Assigned* under Computer Configuration › Software installation. It takes no properties on a command line; a transform (`.mst`) can hold them.
- **The Microsoft Store's copy** is a separate installation. A silent installation does not ask about it, so a computer that has it ends up with both.

Try the installation, an upgrade and the removal on a few computers first.

## Stack & Architecture

- **Language**: Pure ISO C23 (`-std=c23`)
- **Presentation**: Win32 GUI, Direct2D 1.1+, DirectWrite, DXGI
- **Codecs**: Windows Imaging Component (WIC), FFmpeg (`libav*` dynamic bridge)
- **Base Library**: `proven_c_lib` (memory arenas, `u8str`, dynamic arrays)
- **Portability**: Headless core algorithms testable natively on Linux; Windows binary cross-compiled via MinGW-w64 on a Linux build host.

## FFmpeg (optional)

Rubraview plays most files with Windows' own decoders. FFmpeg is only for
what they cannot open, and it is **five DLLs, not `ffmpeg.exe`**:

```
avcodec-63.dll  avformat-63.dll  avutil-61.dll  swscale-10.dll  swresample-7.dll
```

Get them from [BtbN's Windows builds](https://github.com/BtbN/FFmpeg-Builds/releases) —
the file named `ffmpeg-n9.0-latest-win64-lgpl-shared-9.0.zip`. It must be
**9.0** and the name must say **shared**: a build without `shared` holds
only the programs, and another version names its DLLs differently, so
Rubraview will not use them. Unpack the zip where you like, then name its
`bin` folder in Settings (`Ctrl+,`) › External › **FFmpeg folder**; it is
used at once. (Beside `rubraview.exe` works too, after a restart.) The
`lib` folder's `.dll.a` and `.lib` files are for building against FFmpeg,
not for running it — leave them.

Settings › External says whether they were found and where, with a
link to the download page. Rubraview ships none of FFmpeg.

## Documentation

- [User Manual](docs/manual/)

## Building

### Windows Binary (Cross-Build)
```sh
make win64
```

## Copyright and license

MIT License. See [LICENSE](LICENSE) for details.
