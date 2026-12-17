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
- **MP3** is split **without re-encoding and without ffmpeg**, and still **sample-exact and gapless**. MP3
  frames are copied as they are. Each track also gets a LAME tag that tells the decoder exactly which samples
  to skip at the start and the end. Played one after another, the tracks give exactly the album's samples:
  no gap, no click, nothing repeated. See [How MP3 is cut](#how-mp3-is-cut). This needs a player that reads
  the LAME tag, which almost all do: fooyin, foobar2000, and players built on ffmpeg or mpg123. A player that
  ignores the tag plays a few tens of milliseconds of the previous track's audio at the start of each track.
- **Tags** are written by fooyin itself, the same way its converter does it: the cue track's title, artist,
  album, track number, date, genre and other tags. Cue-only tags (`CUESHEET`, `CUE_TRACK…`) are left out.
- **Embedded cover art** (front, back, artist and other pictures) is copied into each track (optional).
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

- **ffmpeg**: `ffmpeg` (looked up in `PATH`) or the full path to the executable. Only needed for lossless
  sources.
- **Ask for the output folder each time**: when this is on, a folder dialog opens for each album before
  splitting starts. It opens in the album file's folder. Cancelling it cancels the split.
- **Output folder** (when not asking): empty means the album's own folder. A relative path is created below
  the album's folder. Uses fooyin title formatting, e.g. `%album%` or
  `/home/me/Music/%albumartist%/%album%`.
- **File name**: fooyin title formatting without the extension. The default is `$num(%track%,2). %title%`.
  A `/` creates subfolders. Characters that aren't allowed in file names are replaced with `_`.
- **FLAC compression level** (0–8, default 5).
- **Overwrite existing files**: off by default. When it is off, a track whose file already exists is skipped.
- **Copy embedded cover art**: on by default.

Each track is first written to `<name>.part` and only renamed once it is complete. A failed or cancelled run
never leaves a half-written track. The source files are never changed.

## Requirements

- fooyin **0.16.x** on Linux x64.
- **ffmpeg** for lossless sources (any recent version; tested with 6.1 and 8.0), e.g.
  `sudo apt install ffmpeg`. MP3 splitting doesn't need it.

## Install

Install `dist/fooyin-cuesplitter-linux-x64.fyplugin` from fooyin's plugin settings page
(*Settings → Plugins → Install*). You can also unpack the `.so` inside it into `~/.local/lib/fooyin/plugins/`.
For the Flatpak version, use `~/.var/app/org.fooyin.fooyin/.local/lib/fooyin/plugins/`. The Flatpak sandbox
must also be able to run ffmpeg for lossless sources.

fooyin only loads plugins built for the same plugin interface version (`org.fooyin.fooyin.plugin/2` for
0.16.x). After a fooyin upgrade that changes it, rebuild the plugin.

## Build

Using Docker. This downloads the fooyin SDK and builds in Ubuntu 24.04 to match the official packages. The
tests split generated FLAC and MP3 files and compare the decoded tracks with the album, using ffmpeg and
mpg123:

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
  - `splitplan.*`: output modes, cue sector to sample conversion, ffmpeg arguments, file names.
  - `mp3cutter.*`: the MP3 frame scanner and the sample-exact, gapless MP3 cutter.
  - `lametag.*`: finding and setting the gapless fields of a LAME tag, with its CRC.
- `src/splitter.*`: turns the selected fooyin tracks into split tasks. It writes each track (FLAC with
  ffmpeg, MP3 in-process), then the tags and pictures through fooyin.
- `src/cuesplitterplugin.*`: the context menu entry, progress dialog and settings page.

### How cut positions are found

fooyin's cue parser stores each track's exact `INDEX 01` position in CD sectors (1/75 s) as the track property
`_CUE_INDEX01_SECTOR`. It stores the next track's position as `_CUE_END_SECTOR`. The plugin uses these
directly. Each track runs from sample `sector × rate / 75` to the next track's start. The last track of a
file runs to the end of the file. FLAC is cut with ffmpeg's `atrim` filter.

### How MP3 is cut

An MP3 file can only be cut between frames (1152 samples, or 576 at sample rates below 32 kHz). A frame
also isn't self-contained, for two reasons:

- **Bit reservoir.** A frame can start its data inside earlier frames (up to 511 bytes back).
- **Decoder state.** The decoder's output for a frame depends on the frames before it.

So a track can't simply start at the frame that holds its first sample. Each track file is built like this:

```
[Info frame] [donor] [primer] [primer] [frame with the first sample] … [frame with the last sample]
```

- **Info frame:** a Xing tag (frame count, size, seek table) and a LAME tag. The LAME tag's *delay* field
  tells the decoder how many samples to drop at the start. Its *padding* field says how many to drop at the
  end. Both are set so the decoded track starts and ends on exactly the right sample.
- **Donor:** a silent frame made for this track. It carries the reservoir bytes that the next frames point
  back to. The frames before it don't have to be copied, which keeps the delay within the LAME tag's 4095
  samples at any bitrate.
- **Primers:** two copied frames, decoded only so the decoder's state is exact when the track's first
  sample comes.
- The track's own frames are copied unchanged. The frames at a boundary appear in both tracks' files, but
  each sample is played only once.

The first track keeps the album's encoder delay, and the last track keeps the album's padding. The album
plays gaplessly the same way.

The tests decode the tracks one after another and compare them with the decoded album. They cover MPEG-1
VBR and CBR, low bitrates with heavy reservoir use, mono, MPEG-2 and MPEG-2.5, and files without a LAME tag.
With ffmpeg's decoder the samples are identical. With mpg123 they are identical for MPEG-1. For MPEG-2 they
are within one least significant bit, because mpg123 itself restarts decoding only two frames before a seek
point. A source without a LAME tag plays with the decoder's 529-sample start-up delay at its start. The first
track drops that delay, and every later boundary is still exact.

## License

GPL-3.0-or-later, see `COPYING`.
