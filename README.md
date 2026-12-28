# Res Extensa Editor

A chart editor for Res Extensa, a 7K build of Etterna: 7K, 9K, 10K and 14K DP.
Reads and writes `.sm`, `.ssc` and `.ojn` (O2Jam). It is a separate program and
changes nothing in the game. The window is in English or Polish.

[Po polsku](README.pl.md)

![The editor with a spectrogram behind the notes](docs/editor.png)

## Windows

Download the zip from [Releases](https://github.com/paprotka2137/res-extensa-editor/releases),
unpack it inside the game's folder (the one with `Songs` and `Themes`) and start
`res-extensa-editor.exe`. Nothing has to be installed. It works from anywhere
else too; then pick the folder once in File > The game's Songs folder.

## Linux

    ./edytor.sh                  # builds the editor when needed and starts it
    ./edytor.sh song.mp3         # a new chart from a sound file
    ./edytor.sh chart.sm         # a chart, .ojn too
    ./edytor.sh --menu           # adds it to the application menu

It needs cmake, a C++20 compiler, Qt 6, SDL3, libmad and libvorbis. Sound files
other than mp3, ogg and wav also need ffmpeg, on Windows as well.

## A new chart, step by step

1. Drop a sound file on the window (or Ctrl+N), give it a title and a pack. The
   editor makes `Songs/<pack>/<title>` in the game and copies the music there.
2. BPM page: **Find BPM**, then **Use this BPM and offset**. When the song is twice as
   fast as the result, click ×2. F3 ticks on the beats, so you hear at once
   whether the grid fits. The grid tool (S) moves and stretches it by mouse.
3. The tempo changes? Drag along the measure numbers to mark a part and find the
   BPM again: it changes only from there on.
4. Draw: a click puts a note, a drag makes a hold, the right button erases.
   F1 shows all keys. F7 swaps the waveform behind the notes for a spectrogram,
   with the bass on the left and the highs on the right.
5. Chords of holds in waves: the wave tool (A), dragged along the lanes. Full
   holds: select notes and press Shift+H.
6. Ctrl+S. In the game's song list Ctrl+Q adds a new song and Ctrl+Shift+R loads
   a changed one again.

The last 20 versions of every chart and unsaved work are kept in
`%APPDATA%\res-extensa\res-extensa-editor` on Windows and in
`~/.local/share/res-extensa/res-extensa-editor` on Linux.

## O2Jam (.ojn and .ojm)

- **Open:** the sounds from the `.ojm` are mixed together, keysounds included.
  EX, NX and HX are Easy, Medium and Hard here.
- **Save (Ctrl+S)** writes the same `.ojn` and leaves the `.ojm` alone. The song
  keeps sounding the same when notes move.
- **Save as** makes an `.sm` with its own music file.
- **Export (Ctrl+E):** any 7K chart as `o2ma<number>.ojn` + `.ojm`. Offset and
  stops become short tempo changes, mines and fake notes are left out, rolls
  become plain holds.

## For programmers

    cmake -S . -B build -G Ninja -DEDITOR_TESTS=ON && cmake --build build
    build/make_song demo                        # a made up song for the tests
    tests/run_gui.sh demo/game/Songs/Test/*/demo.sm
    build/o2_test - demo/game/Songs/O2/*.ojn    # open, save, compare
    build/spec_test

`.github/workflows/windows.yml` builds the Windows version in MSYS2 (UCRT64) and
runs the tests there; `windows/package.sh` adds the libraries.

## License

GNU GPL, version 3 or later. libmad, the mp3 decoder of the game, asks for it: the
editor uses the same one so that notes land where the game plays them.
