# Spis potrzeb Ikarusa/LeGo w polskich modach

Stan na 2.12.2026, narzędzia w `tools/ikarus/census/`, dane i tabela w `build-ikarus/census/` (poza gitem).

## Jak powstaje

1. `spinefiles.py`: lista projektów Spine (publiczne API) i listy plików w języku polskim (333 projekty z polskim).
2. `spinedat.py`: z każdego archiwum `.mod.z`/`.vdf.z` (strumień zlib VDF) dekompresuje tylko początek z katalogiem,
   a gdy jest w nim `GOTHIC.DAT`, strumień do końca tego pliku. 317 projektów z archiwami, przeczytane 2,2 GB z ok. 96 GB.
3. `sefarisdat.py`: mody Sefaris, których nie ma w Spine. Archiwum ZIP na MEGA albo Google Drive czytane zakresami
   (katalog ZIP z końca pliku, potem wpis `.mod` rozpakowywany do końca `GOTHIC.DAT`). RAR, 7z i instalatory są pomijane. Lista modów
   to `build-ikarus/census/sefaris-only.json` (mody API Sefaris, których nazwy nie ma wśród polskich projektów Spine).
4. `addlocal.py <id> <nazwa> <gra> <źródło> <archiwa...>`: mod z dysku (Steam, Workshop, archiwa ściągnięte z telefonu).
5. `aggregate.py`: dla każdego moda z Ikarusem audyt statyczny `tools/ikarus/analyze.py` i pola `oCNpc`/`oCItem`, których
   warstwa nie wiąże (błąd „illegal access of unbound member”, pomijane w funkcjach, które OpenGothic zastępuje). Wynik:
   `CENSUS.md` (tabela) i `census.csv` (luka → w ilu modach, w jakich funkcjach, rodzina biblioteki).

Nic z modów nie jest uruchamiane: czytany jest tylko bajtkod.

## Wynik (2.12.2026)

- 157 modów z polskimi skryptami (Spine, Sefaris spoza Spine, Kroniki, Odyseja z Workshopu, mody z telefonu),
  **52 z Ikarusem** (48 z LeGo). Pozostałe 105 nie potrzebują warstwy Ikarusa.
- 732 różne luki (adresy silnika bez obsługi, brakujące funkcje zewnętrzne, niezwiązane pola):

| rodzina | luki | w 10+ modach | w 2–9 | w 1 |
|---|---|---|---|---|
| kod samego moda | 350 | 9 | 189 | 152 |
| Free Aim (GFA, wolne celowanie) | 173 | 91 | 82 | 0 |
| LeGo | 88 | 7 | 57 | 24 |
| funkcje zewnętrzne bez wywołującego | 73 | 4 | 21 | 48 |
| G12 | 43 | 2 | 8 | 33 |
| API Spine | 4 | 4 | 0 | 0 |
| Ikarus | 1 | 0 | 1 | 0 |

- Pokrycie statyczne (luki naprawiane od najczęstszych): 100 luk → 12 z 52 modów bez luk, 200 → 18, 400 → 26, wszystkie → 52.
  To górna granica pracy: część luk leży w kodzie, który nie działa w grze (rysowanie do debugowania, wyłączone opcje).
- Sefaris spoza Spine: 61 modów G1/G2, skrypty przeczytane z 5 (ZIP). Reszta wymaga pełnego pobrania i rozpakowania:
  21 RAR, 18 instalatorów `.exe`, 4 × 7z, 7 bez linku do pobrania, 1 pojedynczy `.vdf`.

## Ponowne uruchomienie

```powershell
python tools/ikarus/census/spinefiles.py     # listy plików (pomija już pobrane)
python tools/ikarus/census/spinedat.py       # DAT-y Spine (pomija gotowe)
python tools/ikarus/census/sefarisdat.py     # DAT-y Sefaris spoza Spine
python tools/ikarus/census/aggregate.py      # audyt i tabela; po zmianie warstwy usunąć build-ikarus/census/audit
```
