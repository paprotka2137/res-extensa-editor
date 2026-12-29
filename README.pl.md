# Res Extensa Editor

Osobny program do robienia chartów do Res Extensa: 7K, 9K, 10K i 14K DP.
Czyta i zapisuje `.sm`, `.ssc` i `.ojn` (O2Jam). Kod nie jest częścią gry i nic w niej nie zmienia.

[English](README.md)

## Windows

Pobierz zip z [Releases](https://github.com/paprotka2137/res-extensa-editor/releases),
rozpakuj go w folderze gry (tam, gdzie są `Songs` i `Themes`) i uruchom
`res-extensa-editor.exe`. Niczego nie trzeba instalować. W innym miejscu też
zadziała, tylko raz wskaż folder gry: Plik > Folder Songs gry.

## Linux

    ./edytor.sh                  # sam program
    ./edytor.sh utwor.mp3        # nowy chart z pliku muzyki
    ./edytor.sh chart.sm         # istniejący chart, także .ojn
    ./edytor.sh --menu           # dodaje program do menu systemu

Za pierwszym razem (i po zmianie kodu) skrypt sam kompiluje program. Potrzebne
są: cmake, kompilator C++20, Qt 6 z WebSockets, SDL3, libmad, libvorbis. Do plików innych
niż mp3, ogg i wav także ffmpeg.

## Nowy chart krok po kroku

1. Przeciągnij plik muzyki na okno (albo Ctrl+N), podaj tytuł i pack. Edytor
   założy folder `Songs/<pack>/<tytuł>` w grze i skopiuje tam muzykę.
2. Zakładka BPM, **Znajdź BPM**, potem **Ustaw BPM i offset**. Gdy utwór jest
   dwa razy szybszy niż wynik, kliknij ×2. F3 włącza tik na beatach, więc od
   razu słychać, czy siatka siedzi. Narzędzie Siatka (S) pozwala ją przesunąć
   i rozciągnąć myszką.
3. Tempo się zmienia? Przeciągnij po numerach taktów, żeby zaznaczyć fragment,
   i szukaj BPM jeszcze raz: zmieni się tylko od tego miejsca.
4. Rysuj: klik stawia nutę, przeciągnięcie robi LN, prawy przycisk zmazuje.
   Wszystkie skróty są pod F1.
5. Fale z LN jak w Fire Storm: narzędzie Fala (A) i przeciągnięcie wzdłuż
   torów. Kształt, długość jednej fali i grubość są na pasku.
   Przy kształcie „/ pojedyncza” przytrzymaj i ruszaj myszką: w górę fala się
   wydłuża, w dół skraca, z Shift zmieniają się same LN. Full LN: zaznacz
   nuty i Shift+H, będą trzymane do następnej nuty w torze.
   F7 zmienia waveform za nutami na spektrogram: bas po lewej, góra pasma po
   prawej, a każdy dźwięk zaczyna się na swojej linii.
   F8 pokazuje i chowa drugi waveform obok torów, a Shift+F7 spektrogram.
   Przeciągnij pasek, żeby go przesunąć, a za zewnętrzny brzeg, żeby zmienić
   szerokość.
6. Ctrl+S. W grze, na liście utworów, Ctrl+Q dodaje nowy utwór, a
   Ctrl+Shift+R wczytuje na nowo zmieniony. Gra pamięta starą wersję, więc
   Ctrl+Shift+R jest potrzebne także po jej restarcie.

## O2Jam (.ojn i .ojm)

- **Otwieranie:** otwórz albo przeciągnij `.ojn`. Dźwięki z `.ojm` obok są
  miksowane w całość, więc słychać też keysoundy. EX, NX i HX to w edytorze
  Easy, Medium i Hard. Gdy charty w pliku mają różne tempo, edytor pyta, który
  otworzyć.
- **Zapis:** Ctrl+S zapisuje ten sam `.ojn` (stara wersja trafia do kopii),
  `.ojm` zostaje bez zmian. Utwór brzmi tak samo: nuta gra dźwięk, który był
  w tym miejscu, a dźwięki bez nuty grają w tle.
- **Zapisz jako .sm:** muzyka zostaje wyjęta (albo zmiksowana) do `.ogg`,
  a obrazek zapisany obok.
- **Eksport (Ctrl+E):** każdy chart 7K jako `o2ma<numer>.ojn` + `.ojm`. O2Jam
  nie zna offsetu ani stopów, więc zamieniają się w krótkie zmiany tempa; nuty
  zostają dokładnie w tych samych miejscach muzyki. Miny i nuty Fake odpadają,
  rolle stają się zwykłymi LN.
- Takty o innej długości niż 4/4 zostają w pliku, ale numery taktów i linie
  w edytorze liczą po 4/4.

## Edytowanie razem

Do 8 osób edytuje ten sam chart na żywo przez internet. Otwórz utwór, wybierz
zakładkę **Razem** (Shift+M) i **Utwórz pokój**, a potem podaj innym kod. Kto go
wpisze, dostaje chart razem z muzyką jako nowy utwór w swojej grze.

- Widać, gdzie są inni, ich kursory i nuty, które stawiają. **Idź do tej osoby**
  przenosi tam, gdzie ona teraz edytuje.
- Cofnij cofa tylko twoje zmiany, a każdy zapisuje chart u siebie przez Ctrl+S.
- Gdy połączenie się zerwie, edytuj dalej: edytor sam połączy się ponownie i wyśle
  to, co zrobiłeś w tym czasie.
- Pokój istnieje, dopóki ktoś w nim jest. Serwer tylko przekazuje wiadomości,
  chartów ani muzyki nie zapisuje.

Kopie poprzednich wersji (20 na chart) i autozapis leżą w
`~/.local/share/res-extensa/res-extensa-editor/`, a na Windowsie w
`%APPDATA%\res-extensa\res-extensa-editor\`.

## Dla programisty

    cmake -S . -B build -G Ninja -DEDITOR_TESTS=ON && cmake --build build
    build/make_song probny               # zmyślony utwór do testów
    tests/run_gui.sh chart.sm            # okno: mysz, klawisze, odtwarzanie, BPM
    build/roundtrip Songs/...            # wczytaj, zapisz, porównaj
    build/o2_test - Songs/.../*.ojn       # to samo dla O2Jam
    build/tempo_bench lista.tsv          # szukanie BPM na znanych utworach
    build/patch_test                     # wiele osób edytuje naraz
    build/room_test chart.sm muzyka.wav wynik   # trzy edytory w pokoju

- `src/tempo.cpp` szuka BPM i offsetu, `src/audiofile.cpp` dekoduje muzykę
  z tymi samymi czasami próbek co gra (mp3 przez libmad, bez poprawki na
  opóźnienie kodera).
- `src/spectrogram.cpp` liczy spektrogram (`build/spec_test`).
- `src/patterns.cpp` układa fale.
- `src/o2jam.cpp` czyta, miksuje i zapisuje `.ojn` i `.ojm`, tak jak czyta je
  gra; `src/o2dialog.cpp` to okno eksportu.
- `src/simfile.cpp` czyta i zapisuje charty, `src/document.cpp` trzyma chart
  i cofanie, `src/canvas.cpp` rysuje pole i obsługuje myszkę.
- `src/patch.cpp` to zmiana w drodze do innych, `src/room.cpp` połączenie,
  a `server/` pokoje: mały Cloudflare Worker, który układa zmiany wszystkich
  w jednej kolejności (`node server/test.mjs`).
- Wersję na Windowsa buduje `.github/workflows/windows.yml` w MSYS2 (UCRT64),
  a `windows/package.sh` dokłada do niej biblioteki.

Licencja: GPL 3 lub nowsza (wymaga jej libmad, ten sam dekoder mp3 co w grze).
