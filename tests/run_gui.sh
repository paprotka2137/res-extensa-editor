#!/bin/sh
# run_gui.sh song.sm : the window test, silent and without a screen
here=$(dirname "$(readlink -f "$0")")
out=${2:-/tmp/rx-editor-test}
mkdir -p "$out/home"
export XDG_CONFIG_HOME="$out/home/config" XDG_DATA_HOME="$out/home/data"
export QT_QPA_PLATFORM=offscreen SDL_AUDIODRIVER=dummy
exec "$here/../build/gui_test" "$1" "$out"
