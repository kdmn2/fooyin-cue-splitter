# Cue Splitter for fooyin

A [fooyin](https://github.com/fooyin/fooyin) plugin that turns a cue sheet album (one big audio file and a
`.cue`) into one audio file per track, tagged from the cue sheet.

fooyin can already play cue sheet albums as separate tracks. This plugin writes them out as real files. It
starts from the cue tracks fooyin has already loaded, so it uses fooyin's cue parsing and any tag edits you
made to those tracks.

## What it does

- **Lossless sources** (FLAC, WAV, APE, WavPack, TTA, AIFF) are written as **FLAC**. The cuts are
  sample-exact and lossless: decoding the split files one after another gives back exactly the original
  audio, bit depth included. ffmpeg decodes the source and encodes each track; nothing is lost.
- **MP3** is split **without re-encoding**: MP3 frames are copied as they are. Every frame ends up in exactly
  one track, so nothing is repeated or dropped. A cut can only fall between MP3 frames, so each boundary is
  within one frame (about 26 ms) of the cue time. The decoder needs one frame to start up, so a track that
  starts mid-album can have a very short click or a few ms of silence at its start. The plugin fixes the
  gapless info (LAME tag) that ffmpeg writes. Without this fix, players would skip up to about 90 ms at the start
  of later tracks. The first track keeps the album's encoder delay, and the last track keeps its padding.
- **Tags** are written by fooyin itself, the same way its converter does it: the cue track's title, artist,
  album, track number, date, genre and other tags. Cue-only tags (`CUESHEET`, `CUE_TRACK…`) are left out.
- **Embedded cover art** is copied into each track (optional).
- Album files with an **embedded cue sheet** (a `CUESHEET` tag) work too.
- Audio before the first track's `INDEX 01` (the pregap, or a hidden track) is not written to any file.
- Tracks from a cue sheet that already points to one file per track are skipped. They are already separate
  files.

The menu is **right-click → Utilities → Split cue sheet into files…**. It is enabled when the selection
contains cue sheet tracks. Select the whole album to split all of it, or only the tracks you want. The action
can also be given a shortcut under *Settings → Shortcuts*.

New files are written next to the album file by default. If that folder is in your library, fooyin's library
monitoring picks them up. Otherwise, rescan the library.

## Settings

Open them from fooyin's plugin settings page (*Settings → Plugins*, select Cue Splitter).

- **ffmpeg**: `ffmpeg` (looked up in `PATH`) or the full path to the executable.
- **Output folder**: empty means the album's own folder. A relative path is created below the album's
  folder. Uses fooyin title formatting, e.g. `%album%` or `/home/me/Music/%albumartist%/%album%`.
- **File name**: fooyin title formatting without the extension. The default is `$num(%track%,2). %title%`.
  A `/` creates subfolders. Characters that aren't allowed in file names are replaced with `_`.
- **FLAC compression level** (0–8, default 5).
- **Overwrite existing files**: off by default. When it is off, a track whose file already exists is skipped.
- **Copy embedded cover art**: on by default.

Each track is first written to `<name>.part` and only renamed when ffmpeg succeeds. A failed or cancelled run
never leaves a half-written track. The source files are never changed.

## Requirements

- fooyin **0.16.x** on Linux x64.
- **ffmpeg** (any recent version; tested with 6.1 and 8.0), e.g. `sudo apt install ffmpeg`.

## Install

Install `dist/fooyin-cuesplitter-linux-x64.fyplugin` from fooyin's plugin settings page
(*Settings → Plugins → Install*). You can also unpack the `.so` inside it into `~/.local/lib/fooyin/plugins/`.
For the Flatpak version, use `~/.var/app/org.fooyin.fooyin/.local/lib/fooyin/plugins/`. The Flatpak sandbox
must also be able to run ffmpeg.

fooyin only loads plugins built for the same plugin interface version (`org.fooyin.fooyin.plugin/2` for
0.16.x). After a fooyin upgrade that changes it, rebuild the plugin.

## Build

Using Docker. This downloads the fooyin SDK and builds in Ubuntu 24.04 to match the official packages. The
tests split generated FLAC and MP3 files with ffmpeg:

```sh
tools/docker-build.sh
```

Or by hand, given the fooyin SDK from the fooyin release page and Qt 6 development packages:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/fooyin-sdk
cmake --build build
ctest --test-dir build
cmake --build build --target package_plugin
```

## Layout

- `src/core/`: logic with no fooyin dependency, unit tested in `tests/`.
  - `splitplan.*`: output modes, cue sector to sample/second conversion, ffmpeg arguments, file names.
  - `lametag.*`: reading and rewriting the gapless fields of an MP3's LAME tag, with its CRC.
- `src/splitter.*`: turns the selected fooyin tracks into split tasks and runs ffmpeg for each, then writes
  the tags.
- `src/cuesplitterplugin.*`: the context menu entry, progress dialog and settings page.

### How cut positions are found

fooyin's cue parser stores each track's exact `INDEX 01` position in CD sectors (1/75 s) as the track property
`_CUE_INDEX01_SECTOR`. It stores the next track's position as `_CUE_END_SECTOR`. The plugin uses these
directly. FLAC is cut at sample `sector × rate / 75` with ffmpeg's `atrim` filter. MP3 is cut with
output-side `-ss`/`-to` and stream copy. That keeps exactly the frames whose timestamps fall in
`[start, end)`, so consecutive tracks share no frame. The last track of a file runs to the end of the file.

## License

GPL-3.0-or-later, see `COPYING`.
