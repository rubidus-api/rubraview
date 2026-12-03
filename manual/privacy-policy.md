# Rubraview Privacy Policy

Effective date: December 2, 2026

This policy covers Rubraview, an image, comic book and video viewer for Windows, whether you get it from the Microsoft Store, the installer or the standalone download.

## Summary

Rubraview does not collect, send or share any personal information. It works with files on your device, or on drives you open from it. It connects to the internet only to look up song lyrics at LRCLIB (which you can turn off), to upload lyrics there when you ask, to play internet radio stations you add, and, in version 1.65.0 and later, other than the Microsoft Store's, to fetch FFmpeg from GitHub when you ask.

## Information we collect

None. Rubraview has no accounts, advertising, analytics, telemetry or crash reporting of its own. It does not send anything to the developer or to anyone else.

## Information stored on your device

To work as you expect, Rubraview keeps a few plain-text files on your device. They never leave it.

- **Settings** (`settings.ini`, `keymap.ini`, `layout.ini`): your options, keyboard shortcuts and window layout.
- **History** (`history.ini`, `recent.ini`): the files you opened recently and where you stopped reading or watching. You can turn off the recent-files list, keep chosen folders out of it, or clear the reading history in Settings.
- **Favorites** (`favorites.ini`): the files and folders you mark as favorites.
- **Media facts** (`media-facts.txt`): the size and length of pictures, videos and music in folders and lists you have looked at, with their paths, so they need not be read again. It is not written while the recent-files list is turned off, and nothing from folders kept out of it goes in.
- **Lists** (`.rvlist`, `.m3u8`): saved only when you save a list yourself, at the place you choose.
- **Ratings** (`.xmp`): a rating you give a picture, in a file beside that picture. It stays until you delete it.
- **Date and position backups**: when you change or clear a picture's date taken or position, the picture as it was, location included, is copied to `%LOCALAPPDATA%\Rubraview\backup` (also when Rubraview runs as a portable program), so that Undo can put it back. A copy older than 24 hours is deleted the next time Rubraview starts or makes such a change; you can delete the folder yourself at any time.

The settings, history, favorites and media facts are kept in your user profile's application data folder or, if you run Rubraview as a portable program, in its own folder. Uninstalling the MSI version leaves them there; deleting these files removes this information.

Rubraview may write short-lived working files to Windows' temporary folder, for example when Explorer passes it a long selection of files. Rubraview keeps its thumbnails in memory only. If you let it make Explorer's thumbnails (the MSI version does so; Settings › Explorer), it makes them on your device when Windows asks, and Windows keeps them in its own thumbnail cache.

## Your files and their metadata

Rubraview reads the pictures, videos, subtitles and archives you open, including metadata in them such as EXIF data, camera details and GPS location. It shows this only on your screen and never sends it anywhere. When you export or convert a picture, you can choose to remove location and other personal metadata from the copy. You can also change or clear the date taken and the position in a JPEG or TIFF itself (see the backups above).

Passwords you enter for encrypted archives are kept in memory only while the archive is open. They are never written to disk.

Rubraview changes, moves, copies or deletes your files only when you ask it to.

## Lyrics from LRCLIB

When a song you play has no lyrics beside it or in its tags, Rubraview asks LRCLIB (lrclib.net, a free, open lyrics database) for them. It sends only the song's artist, title, album and length, as written in its tags or file name, and a client name ("Rubraview" and its version); never the file, its sound, or anything about you. Found lyrics are saved as a `.lrc` file beside the song. You can turn this off in Settings › Audio ("Find missing lyrics online").

When you choose "Find lyrics online…", the words you type are sent to LRCLIB to search. When you choose "Upload lyrics to LRCLIB…" and confirm, the song's artist, title, album, length and the lyrics in its `.lrc` are published at LRCLIB for anyone to read; no account is used. LRCLIB's own terms and privacy policy apply to what it receives; like any web server, it sees your IP address.

## Windows integration

When you ask for it, Rubraview registers itself with Windows so that it can open file types and appear in Explorer's menus. This information is stored in the Windows registry on your device. You can remove it from Rubraview's settings, and uninstalling Rubraview removes it.

If you put FFmpeg libraries on your device for extra video formats, Rubraview loads them locally. The Microsoft Store's copy, and every version before 1.65.0, does not download them.

## FFmpeg from GitHub

In version 1.65.0 and later, other than the Microsoft Store's copy, choosing "Find builds and install" in Settings › External › FFmpeg asks GitHub for the builds in a release (FFmpeg-Builds' own, or a release page you type), and picking one downloads it. Nothing is asked or downloaded unless you do this. The request carries the address asked for and a client name ("Rubraview" and its version); no account is used and nothing about you or your files is sent. GitHub's own terms and privacy policy apply; like any web server, it sees your IP address. Installing from an archive you already have does not use the internet.

## The clipboard

The clipboard is used only when you copy something yourself.

## Microsoft Store and Windows

If you install Rubraview from the Microsoft Store, Microsoft may collect information about the download, installation and use of apps, as described in the [Microsoft Privacy Statement](https://privacy.microsoft.com/privacystatement). The developer does not control this and receives only the aggregate reports Microsoft provides to app publishers. Error reports collected by Windows are handled under the same statement.

## Children

Rubraview collects no information from anyone, including children under 13.

## Changes to this policy

If this policy changes, the new version will be published at this address with a new effective date.

## Contact

If you have questions about this policy, please open an issue at <https://github.com/rubidus-api/rubraview/issues>.
