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

## Wynik (2.12.2026, po patchu 098)

- 157 modów z polskimi skryptami (Spine, Sefaris spoza Spine, Kroniki, Odyseja z Workshopu, mody z telefonu),
  **52 z Ikarusem** (48 z LeGo). Pozostałe 105 nie potrzebują warstwy Ikarusa.
- **7 z 52 to mody do Gothic 1** (Edycja Rozszerzona, Revised Edition, Definitive Edition, Świat Skazańców, Banda Quentina,
  Dolina Zombie Ewolucja, Free Aiming G1). Warstwa ma tylko adresy Gothic 2, więc ich Ikarus wymaga najpierw mapy adresów
  G1; w `CENSUS.md` mają osobną tabelę i nie wchodzą do liczb poniżej.
- Kod pod warunkiem ze stałych, który jest fałszywy (`GOTHIC_BASE_VERSION == 1` w modzie do G2, przełączniki bibliotek),
  nie jest liczony (`audit.py: dead_ranges`); wcześniej dawało to ok. 190 pozornych luk.
- 45 modów G2, 540 różnych luk (adresy silnika bez obsługi, brakujące funkcje zewnętrzne, niezwiązane pola):

| rodzina | luki | w 10+ modach | w 2–9 | w 1 |
|---|---|---|---|---|
| kod samego moda | 299 | 9 | 146 | 144 |
| Free Aim (GFA, wolne celowanie) | 101 | 88 | 13 | 0 |
| funkcje zewnętrzne bez wywołującego | 64 | 0 | 9 | 55 |
| LeGo | 52 | 6 | 22 | 24 |
| G12 | 23 | 2 | 5 | 16 |
| Ikarus | 1 | 0 | 1 | 0 |

- Pokrycie statyczne (luki od najczęstszych): 100 luk → 10 z 45 modów bez luk, 200 → 22, 300 → 26, wszystkie → 45.
- API Spine: 4 luki z pierwszego spisu to zCEarthquake::OnTrigger/OnUntrigger (G1 i G2); żaden polski mod nie włącza
  modułu pada Spine, haki obsłużone w patchu 097. Spine_Init w OpenGothic kończy się „init function failed”: mody działają
  jak bez Spine (bez osiągnięć w 14 modach, wyników, wspólnego zapisu).
- Sefaris spoza Spine: 61 modów G1/G2, skrypty przeczytane z 5 (ZIP). Reszta wymaga pełnego pobrania i rozpakowania:
  21 RAR, 18 instalatorów `.exe`, 4 × 7z, 7 bez linku do pobrania, 1 pojedynczy `.vdf`.

## Ponowne uruchomienie

```powershell
python tools/ikarus/census/spinefiles.py     # listy plików (pomija już pobrane)
python tools/ikarus/census/spinedat.py       # DAT-y Spine (pomija gotowe)
python tools/ikarus/census/sefarisdat.py     # DAT-y Sefaris spoza Spine
python tools/ikarus/census/aggregate.py      # audyt i tabela; po zmianie warstwy usunąć build-ikarus/census/audit
```
