# Instalator New Balance (`NewBalanceMod.exe` + `*.bin`) – rozpakowywanie bez Windowsa

Skrypt testowy: [`tools/nb_unpack.py`](../tools/nb_unpack.py) (Python 3.8+, tylko biblioteka standardowa).
Cel: sprawdzić, czy launcher na Androidzie może sam zainstalować moda z oryginalnego instalatora, bez uruchamiania exe.

## Co jest w instalatorze

- `NewBalanceMod.exe` (ok. 1,8 MB) to **Inno Setup 6.1 (unicode)** z podziałem na części (disk spanning).
  W exe są tylko nagłówki: lista plików, rozmiary, SHA1 i pozycje w `.bin`. Danych w exe nie ma.
- Dane leżą w **4 plikach** `NewBalanceMod-1.bin` … `NewBalanceMod-4.bin`. Każdy zaczyna się od `idska32\x1a` i rozmiaru (uint32).
- 1501 bloków danych, każdy plik to osobny blok (nie ma kompresji „solid”), więc można rozpakować pojedynczy plik.
- Blok zaczyna się od `zlb\x1a`, potem:
  - **stored**: surowe bajty (np. `AB_Meshes.vdf`, `AB_Music.vdf`, `AB_Sounds.vdf`, wszystkie filmy `.bik`);
  - **LZMA1** (5 bajtów nagłówka props + strumień bez znacznika końca), np. `AB_Speech_*.vdf`, `AB_Textures_*.vdf`, `AB_Worlds.vdf`;
  - **LZMA1 + filtr x86** (tylko exe/dll, launcherowi niepotrzebne).
- Bloki mogą przechodzić z jednego `.bin` do następnego (dalej od offsetu 12).
- Szyfrowania (hasła) brak.
- Komponenty: `main` (77 plików, 10,4 GB), `dx11` (renderer GD3D11, 1419 plików – niepotrzebny),
  `redist` (VC++), `iniReset` (gotowe `Gothic.ini`/`SystemPack.ini`), `font\1..3` (jedna z trzech czcionek do wyboru).

## Użycie

Pliki `.bin` muszą leżeć obok exe (albo podaj `--bin-dir`).

```
python3 tools/nb_unpack.py info    NewBalanceMod.exe          # nagłówek + kontrola plików .bin
python3 tools/nb_unpack.py list    NewBalanceMod.exe          # co zostanie wypakowane
python3 tools/nb_unpack.py test    NewBalanceMod.exe --max-mb 100   # dekompresja + SHA1, bez zapisu
python3 tools/nb_unpack.py test    NewBalanceMod.exe          # pełny test (ok. 10 GB do przeczytania)
python3 tools/nb_unpack.py extract NewBalanceMod.exe WYJSCIE  # zapis do katalogu
```

Opcje: `--all` (wszystkie pliki, nie tylko potrzebne OpenGothic), `--font latin|cyrillic|original`,
`--only REGEX` (filtr po ścieżce, np. `--only AB_Worlds`).

Domyślny profil „opengothic” (37 plików, ok. 10,3 GB): `Data/*.vdf`, `_work/data/Video/*.bik`, `_work/data/Presets`,
`System/AB_Translation.lbr`, `_work/data/Scripts/ab_version.txt` i jedna czcionka. Pomijane: DX11, VC++, Union exe, narzędzia moderskie, ini.

Każdy plik jest sprawdzany SHA1 z nagłówka instalatora. Plik ze złą sumą trafia do `*.badsha1`.

## Co jest sprawdzone, a co nie

- Sprawdzone na prawdziwym `NewBalanceMod.exe`: odczyt nagłówków, lista plików, komponenty, pozycje w `.bin`, flagi.
- Sprawdzone na sztucznych `.bin` w tym samym formacie: blok stored przechodzący między binami, LZMA1, LZMA1 + filtr x86, SHA1.
- **Niesprawdzone na prawdziwych `.bin`** – wynik `test` na prawdziwych plikach rozstrzyga sprawę.
  Jedna niewiadoma: po skompresowanych blokach jest 15 bajtów więcej, niż mówi nagłówek. Skrypt czyta z zapasem i kończy po właściwej liczbie bajtów, a SHA1 pokaże, czy to działa.

## W launcherze (poprawka 340)

Karta New Balance → menu „⋮” → **„Wypakuj z instalatora (.exe)”** → wybór `NewBalanceMod.exe` (pliki `.bin` obok) → wybór czcionki → **Wypakuj**.
Pliki trafiają do nowego folderu **`NewBalance_mod`** obok exe. Wypakowanie działa w tle (powiadomienie z postępem i przyciskiem „Zatrzymaj”), także przy zgaszonym ekranie.
Po przerwaniu wystarczy uruchomić je jeszcze raz: gotowe pliki (zapisane dopiero po sprawdzeniu SHA1) są pomijane.

Python nie działa na telefonie, dlatego launcher ma tę samą logikę w Javie:
`NbInstaller.java` (nagłówki, pliki `.bin`, SHA1, filtr x86), `Lzma1Decoder.java` (dekoder LZMA1 bez bibliotek), `NbInstallService.java` (usługa w tle).

## Przeniesienie do launchera (Java) – notatki

- LZMA1 surowe: własny `Lzma1Decoder.java` (build APK nie ma bibliotek, więc zamiast XZ for Java).
- Stored: zwykłe kopiowanie strumienia.
- Filtr x86 i komponenty `dx11`/`redist` można pominąć.
- Parsowanie nagłówka: dwa bloki LZMA/stored z exe (`Installer.__init__`), rekord lokalizacji ma 74 bajty (`LOC_FMT`).
