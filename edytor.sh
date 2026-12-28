#!/bin/sh
# Res Extensa Editor: builds the editor when needed and starts it.
#   ./edytor.sh [chart.sm | chart.ojn | song.mp3]
#   ./edytor.sh --menu        adds it to the system's application menu
#   ./edytor.sh --menu-remove takes it out again
here=$(dirname "$(readlink -f "$0")")
bin="$here/build/res-extensa-editor"
entry="${XDG_DATA_HOME:-$HOME/.local/share}/applications/res-extensa-editor.desktop"

build() {
	echo "Kompiluję edytor / building the editor"
	cmake -S "$here" -B "$here/build" -DCMAKE_BUILD_TYPE=Release >"$here/build.log" 2>&1 &&
		cmake --build "$here/build" --parallel --target res-extensa-editor >>"$here/build.log" 2>&1 || {
		tail -n 20 "$here/build.log"
		echo "Nie udało się, cały zapis / it failed, the whole log: $here/build.log"
		exit 1
	}
	rm -f "$here/build.log"
}

if [ ! -x "$bin" ] || [ -n "$(find "$here/src" "$here/ui" "$here/CMakeLists.txt" "$here/ui.qrc" "$here/icon.qrc" -newer "$bin" -type f | head -n 1)" ]; then
	build
	touch "$bin"
fi

case "$1" in
--menu)
	mkdir -p "$(dirname "$entry")"
	cat >"$entry" <<END
[Desktop Entry]
Type=Application
Name=Res Extensa Editor
Comment=Chart editor for Res Extensa
Comment[pl]=Edytor chartów do Res Extensa
Exec="$here/edytor.sh" %f
Icon=$here/icon.png
Categories=AudioVideo;Audio;
MimeType=audio/mpeg;audio/ogg;audio/x-vorbis+ogg;audio/wav;audio/flac;
StartupWMClass=res-extensa-editor
END
	echo "Dodano do menu / added to the menu: $entry"
	;;
--menu-remove)
	rm -f "$entry"
	;;
*)
	exec "$bin" "$@"
	;;
esac
