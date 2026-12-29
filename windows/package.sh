#!/bin/bash
# package.sh build-folder out-folder : the editor with everything it needs, for
# computers without MSYS2. Run it in the MSYS2 shell the editor was built in.
set -euo pipefail
build=$1 out=$2
here=$(dirname "$(readlink -f "$0")")
plugins=$MINGW_PREFIX/share/qt6/plugins
rm -rf "$out"
mkdir -p "$out/platforms" "$out/imageformats" "$out/tls" "$out/licenses"
cp "$build/res-extensa-editor.exe" "$out/"
strip "$out/res-extensa-editor.exe"
cp "$plugins/platforms/qwindows.dll" "$out/platforms/"
cp "$plugins/imageformats/qjpeg.dll" "$out/imageformats/"
cp "$plugins/tls/qschannelbackend.dll" "$out/tls/" # rooms: wss with what Windows has

# every library from MSYS2 that one of these files needs; the rest is Windows
dlls=$(ldd "$out"/*.exe "$out"/*/*.dll | awk -v p="$MINGW_PREFIX/" 'index($3, p) == 1 { print $3 }' | sort -u)
cp $dlls "$out/"

{
	echo "Res Extensa Editor is free software under the GNU GPL, version 3 or later."
	echo "Source code: https://github.com/paprotka2137/res-extensa-editor"
	echo
	echo "It comes with these libraries, built by MSYS2 (https://packages.msys2.org,"
	echo "where every package page links its source code):"
	echo
	for p in $(pacman -Qqo $dlls | sort -u); do
		pacman -Qi "$p" | awk -F' *: ' '/^(Name|Version|URL|Licenses)/ { printf "%s%s", (n++ ? ", " : "  "), $2 } END { print "" }'
		name=${p#"$MINGW_PACKAGE_PREFIX"-}
		if [ -d "$MINGW_PREFIX/share/licenses/$name" ]; then
			cp -r "$MINGW_PREFIX/share/licenses/$name" "$out/licenses/"
		fi
	done
} >"$out/licenses/LIBRARIES.txt"
cp "$here/../LICENSE" "$out/licenses/LICENSE.txt"
cp "$here/README.txt" "$out/"
unix2dos -q "$out/README.txt" "$out/licenses/LIBRARIES.txt"
du -sh "$out"
