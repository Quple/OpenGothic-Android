# Ikarus/LeGo bez obsługi: konwerter silnika, rejestr luk, przebieg gry bez człowieka

Stan: **26.11.2026 wieczorem, PC: plan i stan w `docs/PLAN_0_100.md`** (sekcje „Postęp 26.11 na PC” i „po południu”
niżej). Wszystko poniżej jest zaimplementowane,
zbudowane (desktop, MSVC, z `-DOPENGOTHIC_TOUCH_UI=ON` i bez) i sprawdzone na Kronikach Myrtany, chyba że napisano inaczej.
Pierwsza część zmian jest też w jednym pliku: `patches/025-ikarus-automation.patch` (zastosowanie: niżej).

## Po co

Do tej pory każda luka Ikarusa/LeGo wymagała ręcznej pracy: ktoś grał na telefonie, czytał log, szukał adresu w
źródłach Ikarusa, zgadywał sygnaturę funkcji silnika, pisał handler i znowu grał. Teraz pętla jest zamknięta i może ją
prowadzić agent AI bez człowieka:

```
modcheck.py  ->  DAT moda  ->  audyt statyczny  ->  gra bez człowieka (-autorun)  ->  rejestr luk  ->  worklist (zadania)
     ^                                                                                                     |
     +---------------------------- agent implementuje zadanie, buduje, uruchamia ponownie <----------------+
```

## Elementy

| Element | Plik | Co robi |
|---|---|---|
| Konwerter silnika | `tools/ikarus/enginedb.py` | Z nagłówków Gothic API (Union, https://github.com/gothicuef/gothic-api) buduje bazy JSON dla G1, G1A, G2, G2A: ok. 11 tys. funkcji z pełną sygnaturą C++ i konwencją wywołania, 650 klas z polami i offsetami (z klasami bazowymi i polami bitowymi), zmienne globalne, statyczne składowe, vtable. Komendy: `build --fetch`, `lookup`, `find`, `class`, `field`, `stub` (szkielet handlera C++), `symbolize` (nazwy adresów w dowolnym logu/CSV). |
| Rejestr luk w grze | `common/game/compatibility/gaplog.h/.cpp` | Każda luka trafia do rejestru z licznikiem i stosem wywołań skryptu: wywołanie silnika bez handlera (Cpu32, z ECX i argumentami), hook bez mostu, odczyt/zapis nieistniejącej pamięci, pole `oCNpc`/`oCItem` czytane przez uchwyt a niewypełniane (`observeHandleAccess`), external bez bindingu, wyjątek VM. Pierwsze wystąpienie to linia `IKGAP {json}` w `log.txt` (więc jest też w raportach z telefonów), całość z licznikami w `ikarus-gaps.json` (zapis przy każdym zapisie gry, na końcu sesji, na żądanie). JS: `debug.gaps(flush)`. |
| Stos skryptu | `patches/zenkit-opengothic.patch` | ZenKit dostał `DaedalusVm::call_stack()` (sam akcesor, bez zmiany działania). |
| Obserwator pamięci | `mem32.h/.cpp` | `Mem32::setObserver(Type, fn)`: odczyty i zapisy skryptów w regionach typowanych (readInt/writeInt/bajty/copyBytes). |
| Gra bez człowieka | `common/utils/autorun.h/.cpp`, `commandline.*`, `mainwindow.cpp` | `-autorun "<komendy>"` i `-autoexit <s>`. Komendy po `;`: `wait <s>`, `waitfor <tekst> [s]`, `gaps`, `quit`, reszta do konsoli modów (`comcheck ...`, `dlgall`, `eval <mod> <kod>`). Po ostatniej komendzie gra sama się zamyka i pisze `autorun-report.json` (wynik, konsola modów, błędy logu, luki). |
| Wszystkie dialogi z konsoli | `mods/devtools/index.js` | `dlgall [słowa]`, `dlgall resume` (po crashu, pomija dialog, który go wywołał), `dlgall stop` — to samo co przycisk „Test all”, kilka dialogów na klatkę, stały krok gry 1000/60 ms (wyniki nie zależą od szybkości komputera). |
| Lista zadań | `tools/ikarus/worklist.py` | Łączy audyt, DAT, bazę silnika, rekordy z gry (log.txt z telefonu, `ikarus-gaps.json`, `autorun-report.json`, crash) i oryginalny exe. Jedno zadanie = jeden plik `.md`: sygnatura, klasa i jej układ, gdzie są handlery tej samej klasy, bajtkod wywołujących funkcji z nazwami adresów, kod x86 w miejscu hooka wewnątrz funkcji (capstone), rekordy z gry, szkielet C++, kryterium „gotowe”, zasady warstwy. Kolejność: crash, nieudane testy, trafienia w grze, zasięg w skryptach. |
| Jedna komenda | `tools/ikarus/modcheck.py` | Instalacja gry → GOTHIC.DAT (najnowszy wolumen, jak w VDF Gothica) → baza silnika → audyt → (opcjonalnie) przebieg gry → worklist → `SUMMARY.md`. Crash bez raportu jest zadaniem z ogonem logu i nazwą dialogu (`dialogtest_last.txt`). Folderu gry nie zmienia. |
| `disasm.py` | `tools/ikarus/disasm.py` | `Dat.find`, `Dat.disasm_lines` (tekst z nazwami celów `bl` i wartościami stałych) dla worklist. |

## Użycie

Raz na maszynę:

```powershell
python tools/ikarus/enginedb.py build --fetch                       # klonuje gothic-api do build-ikarus/, ~15 s
pip install --target build-ikarus/pylib capstone                   # opcjonalnie: kod x86 hooków w zadaniach
# gra desktop (Vulkan; z touch UI albo bez, -DOPENGOTHIC_TOUCH_UI=OFF):
cmd /c '"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" && cmake -S . -B build-desktop -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_TOUCH_UI=ON && cmake --build build-desktop --target Gothic2Notr'
```

CMake 4.5.0-rc1 (osobna instalacja w `PATH`) generuje dla Ninja regułę do `CXXInterfaceObjects.rsp`, którego nie tworzy:
build kończy się `ninja: error: ... CXXInterfaceObjects.rsp ... missing`. CMake z Visual Studio (4.3.1-msvc1) działa: po
`vcvars64.bat` dopisz `set "PATH=<VS>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"` (na PC tak robi
`build-ikarus\build-pc.cmd`). Visual Studio Build Tools 18 (2026) też działa, nie tylko 2022.

Mod:

```powershell
$g = 'C:/Program Files (x86)/Steam/steamapps/common/TheChroniclesOfMyrtana'
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini                        # tylko statycznie
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini --run "wait 30; comcheck test ikarus; comcheck fix all; wait 5" --timeout 300
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini --run "wait 5; dlgall; waitfor Done: 900; wait 5" --timeout 1000 --out build-ikarus/com-dialogs   # wszystkie 6145 dialogów, ok. 2,2 min dialogów, ok. 2,9 min całość (laptop, Ryzen 5 5600H, 29.11); po crashu: "wait 5; dlgall resume; waitfor Done: ..."
# log z telefonu:
python tools/ikarus/worklist.py --audit build-ikarus/TheChroniclesOfMyrtana/audit --dat build-ikarus/TheChroniclesOfMyrtana/GOTHIC.DAT --gaps <log.txt> --out build-ikarus/phone
```

Wynik: `build-ikarus/<mod>/SUMMARY.md`, `worklist/INDEX.md`, `worklist/tasks/NNN-*.md`, `run/autorun-report.json`,
`run/log.txt`. Gra działa w `build-ikarus/<mod>/run` (tam `Gothic.ini`, logi, kopia `mods/`). Po zmianie C++ dodaj
`--fresh`, żeby audyt czytał nowe rejestracje. `--save N` wczytuje zapis zamiast nowej gry.

Przebieg `-autorun` pomija filmy (intro `IntroKm.bik` na starcie Kronik) i przewija kwestie dialogów po 0,4 s, jak gracz
klawiszem (pierwsza rozmowa z Jornem kończy się sama po ok. 2,5 s). W logu: `autorun: the video ... is skipped`,
`autorun: the line of <postać> is skipped`. Komenda `skip off` w `--run` przywraca filmy i pełne kwestie od tego miejsca,
`skip on` znowu je pomija. `dlgall` prowadzi swoje dialogi sam i tego nie dotyczy.

`modcheck.py` uruchamia grę z `-background` (zamiast `-window`), żeby można było w tym czasie pracować: okno 960×540
w prawym dolnym rogu, nie zabiera fokusu (wraca on do okna, które go miało), „minimalizuj” chowa je za inne okna
zamiast minimalizować (zminimalizowane okno nie rysuje klatek, a gra liczy się z klatkami, więc by stanęła),
a Windows nie dławi procesu w tle (EcoQoS wyłączone). Klawisze i mysz trafiają do gry tylko, gdy ktoś kliknie w jej okno.
`--foreground` przywraca zwykłe okno. Log: `background: ...`.

Pętla agenta: weź pierwsze zadanie z `INDEX.md` → zaimplementuj według karty → zbuduj → ten sam `modcheck.py ... --run`
→ zadanie znika z listy, a test w przebiegu przechodzi → commit.

## Wyniki na Kronikach (25.11.2026)

- Konwerter: wszystkie 178 adresów z audytu CoM mają nazwę i sygnaturę (128 to początki funkcji, 50 hooków wewnątrz
  funkcji z offsetem, np. `0x437d9f` = `oCSavegameInfo::Archive+0x42f`).
- Przebieg nowej gry + `comcheck test ikarus` + `comcheck fix all`: 76–90 s, bez człowieka. Wyniki:
  - **FAIL** `QSORT_G2`: tablica z liczbą ujemną kończy się `-3` (komparator bez znaku), test oczekuje kolejności ze
    znakiem; trzeba rozstrzygnąć na podstawie oryginału, kto ma rację (test czy warstwa). Także `comcheck fix sort`:
    „the log still says TODO: QSORT_G2”.
  - **FAIL** „a pointer of a character is positive”: wskaźnik postaci = 0 w teście.
  - Luka co klatkę: odczyt nieistniejącego globalnego `zrenderer` (0x00982f08) przez
    `_SPRITE_DORENDER → ZRND_XD3D_SETRENDERSTATE → CALL_END` (ok. 50 razy na sekundę).
  - Błędy ZenKit „Accessing member without an instance” w `RESTORENPCNAMES` (C_NPC.AIVAR) i `INIT_ITEMGROUPS_MEAT` (C_ITEM.HP).
  - 38 hooków bez mostu (te same co w `ARCHOLOS_BLOCKERS_2026-10-26.md`), 0 nieznanych wywołań silnika, 0 pól uchwytów.
- `dlgall` na wszystkich 6145 dialogach: po ok. 18 min gra **zakończyła się bez raportu** (kod 0xCFFFFFFF, bez
  `crash.log`) na dialogu `PC_BOW_H_01`. Sam ten dialog osobno przechodzi — przyczyna zależy od stanu po wcześniejszych
  dialogach (pamięć? stan świata?). Do zbadania: `dlgall resume`, ewentualnie debugger.
- Przez 18 min dialogów żadne nieznane wywołanie silnika ani pole uchwytu się nie pojawiło: braki CoM to dziś głównie
  semantyka i hooki, nie brakujące adresy.

Zadania tych wyników: `build-ikarus/TheChroniclesOfMyrtana/worklist`, `build-ikarus/com-dialogs/worklist`,
`build-ikarus/com-crash/worklist` (lokalnie, `build-*/` jest w `.gitignore`).

## Postęp 25.11 wieczorem

Zrobione (przebieg `wait 30; comcheck test ikarus; comcheck fix sort; wait 10`: 3/3 testy ikarus PASS, `fix sort` PASS,
luki spadły z 39 (2951 trafień) do 38 hooków po 1 trafieniu, błędy logu z 84 do 76):

- **QSORT_G2**: błąd był w teście, nie w warstwie. Komparator silnika `zArraySortDefaultCompare` (0x553ca0:
  `cmp ecx,eax; jbe; sbb; neg`) porównuje słowa bez znaku, więc w Gothicu `-3` ląduje na końcu. Testy
  (`selftests.js`, `fixcases.js`) oczekują teraz kolejności bez znaku.
- **Wskaźnik postaci = 0**: błąd w teście. `MEM_InstToPtr(var int inst)` dostaje indeks symbolu (jak skrypt
  `MEM_InstToPtr(hero)`), a test podawał obiekt JS, który `debug.call` zamieniał po cichu na 0. Test podaje teraz
  `debug.symbol("HERO").index`. `debug.call` odrzuca obiekt dla parametru int/string z czytelnym błędem.
- **`logSerial` w `fixcases.js`** zwracał numer najstarszej linii bufora, więc „błędy od początku przypadku” obejmowały
  2000 najstarszych linii logu (stąd fałszywe „the log still says TODO: QSORT_G2”). `debug.log` zwraca teraz też
  `last` (numer najnowszej linii).
- **`zrenderer` (0x982f08)**: globalny wskaźnik jest odwzorowany (obiekt z vtable `zCRnd_D3D`). LeGo woła
  `SetRenderState`/`DrawPolySimple`/`SetAlphaBlendFunc` z `ECX=[zrenderer]`; handlery w `directmemory_ui.cpp` już
  istniały, ale odczyt wskaźnika kończył się luką ok. 50 razy na sekundę. Wizualnie sprite'ów nie sprawdzałem.
- Znane problemy 1 i 2 rozwiązane: `stopAll` wypisuje „Done: …” do konsoli (sprawdzone: `dlgall PC_BOW; waitfor Done: 120`
  kończy się po 67 s), a `rainfx.cpp` ma osłonę `#ifdef OPENGOTHIC_TOUCH_UI` (bez touch UI: deszcz 2, mokra ziemia 2,
  jak domyślne ustawienia touch UI). Pełny build bez touch UI w `build-notouch` przechodzi.
- Crash na Windows zostawia teraz dane: `crash.dmp` (minidump, `MiniDumpWriteDump`), kod i adres wyjątku w pierwszej
  linii `crash.log`, 80 ostatnich linii logu z pamięci (linie info w `log.txt` są buforowane i crash je gubił),
  rezerwa stosu na przepełnienie stosu, obsługa „pure virtual call” i „invalid parameter” CRT. `modcheck.py` kasuje
  stare pliki crasha przed przebiegiem, pokazuje kod wyjścia szesnastkowo i wskazuje `crash.dmp`.

Przebieg `dlgall` (30 min, limit `-autoexit 1800`): bez crasha, 669 z 6145 dialogów. **Narzędzie dialogów jest wolne:**
ok. 20 dialogów na minutę przy jednym rdzeniu CPU zajętym w 100%, czyli pełny przebieg to ok. 5 godzin. Wcześniejszy
crash na `PC_BOW_H_01` był więc dalej w kolejce, niż sądziłem. Przebieg można dzielić: `dlgall resume` czyta
`dialogtest_progress.txt` z `build-ikarus/<out>/run` (modcheck go nie kasuje). Okno gry nie może być ukryte
(`Start-Process -WindowStyle Hidden` ukrywa też okno gry i przebieg prawie staje).

Nowe zadania z tego przebiegu (`build-ikarus/com-dialogs/worklist`): odczyt `0x0067b968` (`oCNpc::OnDamage+0x108`),
`write to symbol PRINT.PARN table is not implemented`, `mem_free: address is not an owned allocation`,
`mem_readint: address translation failure`, `_takeref - not a memory-instance: AI_TELEPORTALWAYS.NPC`, ostrzeżenia
`MEM_WARN`/`MEM_PRINTSTACKTRACE` oraz kilkanaście „Accessing member … without an instance set”.

„Accessing member … without an instance set” (`RESTORENPCNAMES`, `INIT_ITEMGROUPS_MEAT` i inne) zostawiłem. Skrypty
czytają tam pola instancji, które w nowej grze jeszcze nie istnieją (np. `BDT_6289_VILLAN` wstawia dopiero
`KQ405_HUNTERSSPAWN`, `ITGR_MEAT` tworzy dopiero `Itm_GetPtr`). OpenGothic działa z `ALLOW_NULL_INSTANCE_ACCESS`
(odczyt 0, zapis pominięty). Nie sprawdziłem w kodzie x86, czy oryginalny `zCParser` robi to samo; do potwierdzenia,
zanim te zadania zostaną zamknięte jako „jak w oryginale”.

Następne kroki: wolność `dlgall` (profilowanie: co zajmuje ok. 3 s CPU na dialog), pełny przebieg dialogów
(na szybszym PC albo w kilku częściach przez `dlgall resume`), potem zadania z `com-dialogs/worklist` od góry.
(Zrobione 26.11 na PC, sekcja niżej.)

## Postęp 26.11 na PC

Pełny przebieg `dlgall` (6145 dialogów) trwa ok. 3 min zamiast ok. 5,5 h i daje te same wyniki przy każdym uruchomieniu,
także na zajętym komputerze. Commity `130deac3`, `e964cbd6`, `4a1ff35f`.

- **Wolność nie była w dialogach.** Pomiar czasu klatki: sam `dlgRun` 5–40 ms, reszta to funkcje klatkowe LeGo
  (`_FF_Hook`: `_ANIM8_LOOP`, `GCPRINTS_ALPHA`, napisy ekranowe modu), z 130 ms do 11 s na klatkę po 600 dialogach.
  Profil próbkujący licznik instrukcji VM: 84% w `MEM_ArrayRemoveValue`/`MEM_ReadIntArray`, potem `_HT_Get`/`MEM_ArrayRead`.
  Przyczyna: `Mem32::implTranslate` szukał bloku liniowo (było „TODO: binary-search”), więc każdy `MEM_ReadInt` kosztował
  tyle, ile bloków pamięci (uchwyty PermMem, napisy, Anim8), a bloków przybywało z każdym dialogiem.
  - `Mem32`: blok szukany binarnie (`regionAt`, regiony są posortowane po adresie), także w `free` i `realloc`;
    po zwolnieniu łączone są tylko sąsiednie wolne bloki.
  - Tablice Ikarusa natywnie (`MEM_ArrayRead/Write`, `MEM_ArrayIndexOf`, `MEM_ArrayRemoveValue(Once)`,
    `MEM_Read/WriteIntArray`), z semantyką skryptów: ostatni element w lukę, `MEMINT_ArrayRemoveValue_OnlyOnce`,
    `MEM_Error` przy złym indeksie. Test w `comcheck test ikarus` („an array: index of a value, remove a value…”)
    przechodzi tak samo na nadpisaniach i na oryginalnym kodzie Ikarusa.
- **`dlgall` gubił dialogi przy zmianie świata.** Gdy dialog przenosił gracza do innego świata, `debug.dlgRun` przez czas
  ładowania zwracał `null`, a kolejka szła dalej: ok. 340 dialogów (wszystkie `MIL_*`) nie miało wyniku. Teraz dialog czeka
  na następną klatkę; po 5 min bez gry przebieg kończy się komunikatem „There is no game for 5 minutes”.
- **Wyniki zależały od obciążenia komputera.** Dłuższa klatka to większy krok gry (do 50 ms zamiast 16), więc na dialog
  przypadało więcej czasu świata: włączało się `Q602_START` (zmiana świata na `ARCHOLOS_ENDGAME`), mnożyły się napisy LeGo,
  a przebieg trwał 7–26 min z innymi wynikami. Podczas `dlgall` (`DialogTest::guardExit`) krok gry wynosi 1000/60 ms
  (`MainWindow::tick`). Do tego limit 400 ms na wywołanie skryptu liczył też pracę gry w `debug.dlg*`: przy obciążeniu
  `dlgall` przerywał się przy budowie listy (`InternalError: interrupted`), a przerwanie po `dlgRun` powtarzało dialog.
  Funkcje `dlg*` odnawiają limit po swojej pracy (`ModHost::renewDeadline`), kolejka przesuwa się przed wywołaniem,
  lista dialogów to jedno wywołanie `dlgList`. Sprawdzone: bez obciążenia 2,8 min, przy 16 zajętych wątkach 4,4 min,
  wyniki identyczne co do linii.
- Wynik przebiegu: 5786 ok, 165 issues, 131 cond-false, 42 cond-unsolved, 21 skipped; świat do końca
  `ARCHOLOS_MAINLAND.ZEN`; worklist 87 zadań (call 31, hook 38, log 10, script 1, unmapped 7).
- Nocny przebieg na PC (stary kod, 5,5 h, `dlgall` + `dlgall resume`) jest w `build-ikarus/com-dialogs` i
  `com-dialogs-part1`; jego worklist pochodzi w połowie ze świata `ARCHOLOS_ENDGAME` i nie nadaje się już na listę zadań.

Zadanie `memory 0x00000194` (pierwsze na liście z nocnego przebiegu) to nie luka warstwy. `Q514_CHANGEDOOR_APPLY`
(funkcja klatkowa z `DIA_KESSEL_Q514_GARGOYLE`, opóźnienie w czasie gry) szuka `Q514_MOVER_GARGOYLEDOOR_01/02`, a te
drzwi są tylko w `ARCHOLOS_VOLFZACKE.ZEN` (`KM_Worlds.mod`). Narzędzie uruchomiło dialog w innym świecie,
`MEM_SearchVobByName` zwróciło 0, a skrypt co klatkę czytał `moverState` przez pusty wskaźnik (0 + 0x194). W
deterministycznym przebiegu ta funkcja nie zdąża się włączyć i luki nie ma. Handlera nie dodałem (zasady warstwy).

Testy JS (`node --test tests/js`): `devtools` 22/22; w `comtest` 1, a w `fixcases` 2 testy nie przechodzą tak samo na
HEAD sprzed tych zmian (do sprawdzenia osobno).

Następne kroki: zadania z worklisty deterministycznego przebiegu od góry (`memory 0x00000070`, `0x38`, `0x0c`, `0x00`,
`0x20`, `0x1c`: odczyty przez pusty wskaźnik; każde rozpoznać, czy to luka warstwy, czy dialog spoza swojego świata,
patrz problem 8 niżej).

## Postęp 26.11 po południu (PC)

Plan dalszej pracy, stan i polecenia dla agenta: **`docs/PLAN_0_100.md`**. Krótko:

- `15ae804a`: `MEM_GetBufferCRC32` natywnie (test w `comcheck test ikarus`), `Mem32` przydziela next-fit (profil funkcji
  klatkowych LeGo: czas szedł w `MEM_Alloc` i w hash uchwytów).
- `29fe7ada`: zdarzenie `tick` modów ma `gameTime`; `dlgall` uruchamia dialogi raz na krok gry (20 na krok), krok
  1000/60 ms także dla menu i kamery. Wcześniej liczba dialogów na krok zależała od szybkości pętli okna.
- `2ef21280`: wybór, którego dialog już nie oferuje, jest oznaczony (`applied` w wyniku, `context`/`contextCount` w
  `ikarus-gaps.json`); `worklist.py` daje takie zadania na koniec z uwagą „Probably not a gap of the game”.
- **Uwaga:** wynik „ok. 3 min” z sekcji wyżej był przy starym liczeniu dialogów na przejście pętli okna (dużo dialogów na
  jeden krok gry). Przy stałej liczbie dialogów na krok przebieg przechodzi w okolicy 2700. dialogu do `ARCHOLOS_ENDGAME`
  (`Q602_START`) i trwa ok. 26 min (5360 z 6145 w limicie 1565 s). To pierwszy punkt w `docs/PLAN_0_100.md`.

## Znane problemy i następne kroki

1. ~~`waitfor Done:` po `dlgall` nie działa~~ — rozwiązane 25.11 wieczorem: `waitfor Done: <s>` działa.
2. ~~Desktop bez touch UI się nie kompiluje~~ — rozwiązane 25.11 wieczorem (osłona w `rainfx.cpp`).
3. Crash bez raportu: od 25.11 wieczorem `crash.dmp` i ogon logu w `crash.log` (patrz wyżej). Gdy proces zginie bez
   wywołania filtra wyjątków (np. zabity przez sterownik), dalej zostaje tylko `dialogtest_last.txt`.
4. `observeHandleAccess` obejmuje tylko uchwyty `oCNpc`/`oCItem`; movery (`zCMover`) i moby (`oCMobLockable`) mają
   wypełniane pola i można je objąć tym samym sposobem.
5. Gry G1: `enginedb` ma bazę G1, ale audyt rozwiązuje `MEMINT_SWITCHG1G2` zawsze na G2; DAT z G1 trzeba sprawdzić.
6. Inne mody: Spine/Sefaris na Androidzie **usuwają** mody z Ikarusem/LeGo przy instalacji (`SpineScan`). Na desktopie
   wystarczy rozpakowany mod i `modcheck.py --game <folder> --ini <ini>`; skompresowane wolumeny: `--dat` z ZenKit.
7. Zasady warstwy (bez pustych handlerów, bez oznaczania adresu jako obsłużonego bez skutku) są w każdej karcie zadania.
8. `dlgall` uruchamia wszystkie dialogi w jednym świecie (postać spoza świata stawia obok gracza). Dialog z innego
   świata może zostawić luki, których w grze nie ma: skrypt szuka voba po nazwie (`Ikarus: MEM_SearchVobByName: there is
   no vob X` w logu), dostaje 0 i czyta pola przez pusty wskaźnik (np. `memory 0x00000194`, drzwi z
   `ARCHOLOS_VOLFZACKE.ZEN`). `worklist.py` jeszcze tego nie rozpoznaje; propozycja: przy luce `unmapped` z małym adresem
   sprawdzić w logu nieznalezione voby z tego samego stosu i ich świat w plikach ZEN, i oznaczyć zadanie jako „dialog
   spoza swojego świata”.
9. `Mem32::implAlloc` (pierwszy pasujący wolny blok) dalej przegląda bloki liniowo; przy obecnej liczbie alokacji to nie
   jest wąskie gardło.

## Postęp 29.11 na laptopie: wydajność `dlgall`

Pełny przebieg `dlgall` (6145 dialogów) na laptopie (Ryzen 5 5600H): **156,9 s**, bez crasha (5587 ok, 280 issues,
151 cond-unsolved, 106 cond-false, 21 skipped; świat na końcu `ARCHOLOS_ENDGAME` po `Q602_START`, tak samo przed
zmianami). Przed zmianami ten sam przebieg po 19 min doszedł do 4000 dialogów (limit `-autoexit`), bo zwalniał z każdym
dialogiem; na tych 4000 statusy są identyczne co do wiersza. Na początku przebiegu: ok. 1460 dialogów na minutę przed,
ok. 3660 po.
Gra liczy skrypty w jednym wątku (główny wątek na 85–90%, reszta procesora stoi), więc przyspieszenie to mniej pracy
na dialog, nie więcej rdzeni.

- **Profiler.** `profile start` / `profile stop` w `--run` (`common/utils/profiler.*`, Windows x64): próbkuje główny
  wątek ok. 800 razy na sekundę, `profile.txt` obok `log.txt` ma czas własny i łączny funkcji C++, najgorętsze adresy
  z linią źródła, najczęstsze stosy oraz **czas funkcji skryptów** (licznik programu VM w próbkach z `DaedalusVm::exec`).
  Przykład: `--run "wait 20; profile start; dlgall; waitfor Done: 60; profile stop; wait 1"`.
- `Mem32`: regiony w `std::map` zamiast posortowanego `vector` (każdy `alloc`/`free` LeGo przesuwał pół tablicy:
  46% czasu w `memmove`) i pamięć podręczna `translate` (slot na 16 bajtów adresu, czyszczona dla zwalnianego bloku).
- ZenKit: `instruction_at` dekoduje z bajtów kodu, `inline` w pętli VM (wcześniej seek i wirtualne odczyty, potem
  zwracanie struktury przez pamięć: ~20% czasu). `pc_address()` dla profilera. Patch: `patches/zenkit-opengothic.patch`.
- Natywnie, z tymi samymi odczytami i zapisami pamięci: `_HT_Get`, `_HT_Has`, `Hlp_IsValidHandle` (tablice mieszające
  PermMem), `ASM` (kod maszynowy wywołań silnika), `List_End`. Każda tylko wtedy, gdy jej bajtkod ma znany kształt
  Ikarus 1.2 / LeGo 2.x (`DirectMemory::bytecodeShape`); inna wersja zostaje w skryptach, log:
  `DMA: answered natively: ...` albo `DMA: X is not the one of Ikarus/LeGo`.
- Log: błąd idzie na dysk najwyżej co 250 ms (było: `FlushFileBuffers` po każdej linii, do 20% czasu przy zajętym
  dysku); crash najpierw zapisuje bufor (`CrashLog::setLogFlush`). Android bez zmian.
- `dialogtest_progress.txt` i `dialogtest_last.txt` otwarte przez cały przebieg (było: otwieranie i zamykanie dla
  każdego dialogu). Ustawienia sterowania dotykowego czytane po zmianie ustawień (`Gothic::settingsGeneration`), nie
  kilkadziesiąt razy na klatkę.
- W `-background` podczas `dlgall` rysowana jest tylko część klatek (krok gry = klatka = 20 dialogów).
- Wyniki: te same co przed zmianami w granicach rozrzutu przebiegów. Ten sam build uruchomiony dwa razy różni się
  w ok. 2 z 2800 dialogów (od ok. 1600. dialogu, np. `DIA_OKTAV_REWARDPRISON`, `DIA_HARRY_BORING`), więc przebieg
  nie jest w pełni powtarzalny; zmiany dają różnice tego samego rzędu (2–3 wiersze).

### Druga runda (29.11): 156,9 s → 131,5 s dialogów, 227 s → ok. 170 s całość

Statusy wszystkich 6145 dialogów identyczne co do wiersza z przebiegiem przed tą rundą.

- `wait 5` zamiast `wait 30` przed `dlgall`: te same statusy, 25 s krócej.
- Autorun po pierwszym świecie czeka już tylko na ładowanie: gdy skrypty wyjdą ze świata (`ExitSession`, napisy końcowe
  Kronik po `dlgall`), komendy idą dalej (było: czekanie do `-autoexit`). Log: `autorun: there is no world any more`.
- ZenKit `override_function_or_bytecode`: natywna wersja funkcji robi zwykły przypadek, a resztę (błąd, pierwszy
  przydział, powiększenie tablicy) oddaje bajtkodowi z tymi samymi argumentami, więc rzadkie ścieżki działają jak w
  skryptach. `bl` szuka symbolu i nadpisania raz (`_m_bl_targets`), `push_reference` dołącza instancję tylko do pól klas.
- Natywnie (z kontrolą bajtkodu, `64:*` w kształcie to dowolny `pushi`, np. indeks symbolu): `_HT_Insert`, `_HT_Remove`,
  `get`, `getPtr`, `MEM_ArrayInsert`, `MEM_ArrayRemoveIndex` (razem 11 funkcji).
- Pad: pusty slot XInput sprawdzany raz na sekundę (było: 4 wyliczenia urządzeń co klatkę, ~10% czasu), w `-autorun`
  pad nie jest czytany. `-background` + `dlgall`: klatka rysowana 4 razy na sekundę. `Mem32`: 65536 slotów pamięci
  podręcznej.
- Sprawdzone i odrzucone: 60 dialogów na krok gry (po 10 min ledwie 2820 dialogów: coś narasta między krokami), 10 na
  krok (159,8 s i 335 innych statusów, bo więcej czasu świata na dialog), test kolizji postaci kończony na pierwszej
  (bez zysku). Zostaje 20 na krok.
- Profil całego przebiegu (`build-ikarus/com-prof/run/profile.txt`): ~60% to funkcje klatkowe LeGo (`_FF_Hook`: Anim8,
  foreach, napisy) raz na krok, ~13% wywołania silnika przez kod maszynowy Ikarusa (`ASM_*`, `CALLINT_MAKECALL`,
  `CALL_IntParam`), ~12% ustawianie postaci po `Wld_SetTime` (dialogi spania, `fixNpcPosition`), ~20% same dialogi.
  Dalsze zyski: natywne `CALL__*` (parametry zbierane bez składania kodu x86) i pętle `Anim8`/`foreach` — duże zmiany.

## Postęp 29.11 wieczorem: dialogi w swoich światach (punkty 1 i 2 z „Narzędzie” w `PLAN_0_100.md`)

- **Zmiana świata podczas `dlgall` jest blokowana** (`GameSession::changeWorld`, tak jak `ExitSession`): `Q602_START`
  nie przenosi już gracza do `ARCHOLOS_ENDGAME` w połowie przebiegu. Dialog, który prosi o zmianę świata, ma to w wyniku
  („the dialog sends the player to X: the test stays in this world”).
- **Każdy dialog idzie w świecie swojej postaci.** `debug.dlgWorlds()` daje światy moda (funkcje `STARTUP_X` z plikiem
  `X.ZEN`), `debug.dlgGoTo(zen)` przenosi gracza (tylko narzędzie, skrypty nie mogą). Świat postaci jest czytany z bajtkodu:
  punkty jej rutyny dnia i `Wld_InsertNpc(postać, "PUNKT")` (`debug.dlgPoints(npc)` je pokazuje). Kroniki wstawiają
  większość postaci na etapach fabuły, więc „postać jest w świecie” nie wystarcza. Kolejność: Mainland (5810 dialogów),
  Volfzacke (143), kopalnia (4), kanały (43), Endgame (82), z powrotem Mainland (63 bez punktów). Po dialogach świata
  przebieg czeka 5 s czasu gry, żeby rozpoczęte zdarzenia skończyły się w swoim świecie.
- **Postacie, które dialog wymienia, a których świat jeszcze nie ma** (także w funkcjach, które dialog wywołuje lub
  kolejkuje przez `AI_Function`, dwa poziomy), są wstawiane obok gracza i po dialogu idą na `TOT` (do 8 na dialog).
  Zniknęły przez to błędy „AIVAR/WP bez instancji” (54 dialogi, np. druga postać pułapki Volkera).
- **Błąd gry: koniec sesji przy otwartym dialogu.** Po napisach końcowych (`ExitSession`) menu dialogu rysowało postać
  ze zwolnionego świata (crash w `Npc::haveOutput`). Teraz menu dialogu i ekwipunku puszczają postacie przed końcem
  sesji (`Gothic::onSessionEnding`).
- **Błąd gry: wybór dialogu z parametrem.** Kroniki dodają wybory, których funkcja ma parametr
  (`RESERVED_FUNC_INT_PAR_INT1_56(int)`, trofea u Markusa). Oryginalny silnik woła je bez argumentów (parametr = 0), ZenKit
  odmawiał („not enough arguments”) i dialog się przerywał. `GameScript::exec` podaje teraz zera.
- Wyniki (laptop, `--run "wait 5; dlgall; waitfor Done: 1200; wait 5"`): ok 5587 → 5874, issues 280 → 93,
  cond-unsolved 151 → 25, cond-false 106 → 132, skipped 21, error 0. Dwa przebiegi tej samej wersji dały te same statusy
  co do linii; między wersjami różnią się 2 trialogi (`TRIA_Invite`: postać poza zasięgiem), znana niedeterministyczność.
  Czas: ok. 210 s dialogów (6 wczytań światów), ok. 256 s całość. Worklist: 91 zadań (`build-ikarus/com-stage8`).
- Co zostało w `worklist`: `memory 0x194` pochodzi teraz z `QA305_TAKEBARREL_APPLY` w Mainland. Beczki `_01`–`_08` są
  tam movery, ale `_09`/`_10` są w `ARCHOLOS_SEWERS.ZEN`. Skrypt szuka wszystkich dziesięciu, w oryginale odczyt też daje 0.
  To do rozpoznania w `worklist.py` (vob z innego świata), nie luka warstwy. Podobnie „X without an instance set” w
  funkcjach inicjalizacji świata (`RESTORENPCNAMES`, `BAR_SETVALUE`), które dotykają postaci innych światów: oryginał daje
  tam 0 i wpis w zSpy.

### Dalej 29.11: mapa, stos VM, znane przypadki

- **Mapa Kronik** (`SpriteMap_Loop`): czyta `zCVob.trafoObjToWorld` bohatera na instancji z `Hlp_GetNpc`. `INpc` ma
  `compat_trafo` (int[16], bity floatów jak w Ikarusie), wypełniane przy zmianie położenia postaci (commit `17adad11`).
- **ZenKit: ramka funkcji silnika po wyjątku.** `BE` wstawia ramkę wywołania; gdy funkcja silnika rzuciła wyjątek, a
  łagodna obsługa kazała iść dalej, ramka zostawała. `RSR` skryptu zdejmował wtedy nie swoją ramkę i wracał do `BE`, a na
  stosie wywołań zostawała ramka (`DIA_OTIS_AFTERTOURNAMENTFIGHT_INFO`, pod wszystkimi dalszymi wywołaniami: stąd
  `FOREACHHNDL < _FF_HOOK` w stosach luk). Teraz ramka i nie zdjęte argumenty znikają razem z wyjątkiem, a `unsafe_call`
  przy wyjątku zdejmuje swoje ramki. `DirectMemory::tick` loguje ramki, które zostały na stosie na początku klatki
  („frames of the scripts are left on the call stack”); w pełnym przebiegu: 0.
- **Znane przypadki** (`tools/ikarus/known-gaps.json`): sprawdzone ręcznie rekordy, które nie są lukami warstwy (mod robi to
  samo w oryginale albo robi je narzędzie), z uzasadnieniem. `worklist.py` stawia takie zadania na końcu, ze statusem
  `known-mod`/`known-tool`/`known-native` i powodem w karcie. `native`: OpenGothic robi to, co hook, po swojemu, a test w
  grze to pokazuje (34 adresy hooków Kronik z 3.12: kategorie ekwipunku, kompani poza celownikiem, podgląd receptur,
  wpisywana odpowiedź, zbieranie pod wodą, przezroczystość listy; jako `mod`: telemetria handlu, konsola Marvina, wersja
  zapisu, plik zSpy). Zadanie hooka może mieć wpis, choć ma miejsca wywołań: to skrypty, które go rejestrują.
  Na razie: beczki QA305 z dwóch światów, pusta głowa listy plansz końcowych
  (plansze działają: `comcheck dlg scene FINALBOARDS`, 10 plansz z kwestiami Marvina), Otis areny i pasek bossa w innym
  świecie przebiegu, `RestoreNpcNames` przy wczytaniu świata.
- **Sterowanie interfejsem z testów** (`game_debug.cpp`, `ui/debugui.h`): `debug.uiKey(klawisz|akcja, shift)` (klawisz
  idzie przez okno, jak z klawiatury; litery niosą znak dla pól tekstowych), `uiMenu`, `uiInventory`, `uiInteract`,
  `uiCategory`, `uiDialog` (wybory menu dialogu i zaznaczenie), `focus`, `cycleTarget`, `mobPoint`, `autoChoices(on)`
  (w `-autorun` wybory dialogów wybiera sam przebieg; polecenie autorun `choices off` robi to samo). Używają ich
  `comcheck catinv`, `partyfocus`, `crafting auto`.
- **Światy i przemiana** (`mods/devtools/lib/worldcheck.js`, patch 110): `comcheck worlds [NAZWA[@WP]...]` wczytuje
  każdy świat Kronik (bez nazw: SEWERS, SILVERMINE, VOLFZACKE, ENDGAME na `Q602_START`, MAINLAND) przez
  `world.changeLevel` i sprawdza: świat się wczytał, bohater stoi (zmiana wysokości < 100 w 5 s), są postacie; potem
  wypisuje rodzaje błędów logu i nowe linie `IKGAP`. Ostatnia linia „worlds: N passed, M failed”. `comcheck transform`:
  bohater rzuca zwój przemiany w owcę (`AI_READYSPELL` + `debug.heroKey("action", ...)`), wchodzi w
  `CHANGELEVEL_ARCHOLOS_2_SEWERS`: wraca do swojej postaci i zostaje w świecie, następne wejście zmienia świat.
  Pomocnicze: `debug.symbol(nazwa).instance` (na jaką instancję wskazuje zmienna instancji, `null` jeśli żadna),
  `debug.triggers` z rodzajem `damage` (strefy `zCTouchDamage`, także bez nazwy; stan = obrażenia),
  `debug.heroKey("action", down)`.
- **Skok** (`mods/devtools/lib/jumpcheck.js`, patch 111): `comcheck jump` szuka płaskiego, odkrytego miejsca przy punktach
  drogi i robi skok w miejscu i z biegu, potem skok w ścianę przed startem (Kroniki: statek) i przy kracie włazu. Co 50 ms
  `debug.heroMove()` („stan ciało skok lot x y z”, stan z `MoveAlgo::State`); sprawdza lądowanie w 2 s, brak wiszenia
  (ta sama wysokość 300 ms w powietrzu) i brak spadania szybszego niż swobodne. Działa też w G2 (bez części włazu) i w G1
  (woda liczy się jako lądowanie, na czas testu tryb boga: płaskie miejsce bywa przy spawnie krwiopijców).
  `globalThis.later` w `eval devtools` to timer moda.
- **Atak potwora** (`mods/devtools/lib/chargecheck.js`, patch 113): `comcheck charge [INSTANCJA]` szuka otwartej drogi 6 m
  (grunt co metr na wysokości bohatera), stawia tam potwora (domyślnie `YSCAVENGER`) i przez 15 s sprawdza, czy podejdzie
  na zasięg ciosu (< 3 m) i nie robi uników z daleka (> 4 m); potem go usuwa. W G2 ścierwojady i kretoszczury z 9 m nie
  widzą bohatera (jedzą), więc 6 m i do G2 wilki (`YWOLF`, `WOLF`). W Kronikach przy punkcie startowym walczą inne
  postacie: tam test nie mówi nic.
- **ZenKit: `zCTouchDamage:zCVob`** (klasa bazowa silnika, w Volfzacke 3 strefy, np. `VZ_PIT`): jej archiwum ma jeden
  typ obrażeń `damageTypeDefault` (`zCTouchDamage::GetDamageTypeArcEnum` w `Gothic2.exe`) zamiast ośmiu z
  `oCTouchDamage`; ZenKit czyta go do `barrier`. Wcześniej „Unknown object type” i strefa nie istniała.
- `comcheck test ikarus`: 5 PASS, `comcheck fix all`: 7 PASS. `dlgall`: ok 5876, issues 92, cond-unsolved 25.

## Zapis/wczytanie i przejście fabuły (29.11, commit `ce880116`)

```powershell
# zapis i wczytanie: migawka stanu, zapis do autotest_saveload.sav (w run\, nie w Steamie), wczytanie, porównanie
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini --fresh --run "wait 20; savecheck; waitfor savecheck: 300; wait 3" --timeout 500
# główna fabuła krokami pomocników moda (STORYHELPER_MAINSTORYLINE_CHAPTERk_N), savecheck na końcu każdego rozdziału
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini --fresh --run "wait 5; storyrun; waitfor storyrun: 3000; wait 3" --timeout 3300
# jeden rozdział / bez zapisu: storyrun 1 | storyrun 2 3 nosave
```

- `savecheck`: `debug.snapshot()` (zmienne skryptów bez stałych i lokalnych, świat, miejsce i atrybuty bohatera, ekwipunek
  i założone rzeczy, dziennik, dialogi, które bohater miał, każda postać: zdrowie, śmierć, gildia, AIVAR). Czeka, aż gra
  może zapisać (`debug.canSave()`: bez dialogu, scenki i blokady `ENABLESAVEGAME`). Pomija to, co po wczytaniu i tak się
  zmienia: pamięć Ikarusa/LeGo, `*_RANDOMIZER`, `NPCUNIQUEIDCOUNTER`, `AIV_LASTTARGET`, `AIV_TAPOSITION`, nadanie
  `AIV_IDENTIFIER`. Wynik: `savecheck: PASS ...` albo `FAIL` z różnicami (`npc:X aivar[98]: 40 -> 42`).
- Wyniki: nowa gra 8914/8924 takich samych, po pełnym `dlgall` 16707/16728. Do sprawdzenia: `AIV_ARROWSINQUIVER` dwóch
  strażników 40 → 42 po wczytaniu; szczur `RAT_RATCATCHER_03` wstawiony przez narzędzie na `TOT` znika po wczytaniu.
  Podczas zapisu LeGo PermMem przy sprzątaniu struktur (`_PM_SaveStruct_DeleteArr` → `MEM_ArrayFree`) czytał zwolnioną
  pamięć (184 rekordy). Przyczyna (naprawione 30.11): ZenKit przy rekurencji funkcji z `Locals()` zachowywał tylko
  zmienne lokalne, bez parametrów (`find_locals_for_function` zaczyna za parametrami), a Ikarus zachowuje wszystkie.
  Rodzic po powrocie z dziecka miał jego `ARR` i zwalniał tablicę dziecka drugi raz. Teraz `find_frame_variables`
  (parametry i lokalne): 0 rekordów, `comcheck test ikarus` 5 PASS, `comcheck fix all` 7 PASS, `dlgall` bez zmian.
- `storyrun`: krok = wywołanie pomocnika (ustawia zadania, przedmioty, dialogi do danego punktu i teleportuje), potem 15 s
  gry; wynik kroku to błędy logu (bez linii stosu) i nowe luki warstwy. Gałęzie `_A/_B` i drogi gildii (`ARAXOS`,
  `MILITIA`) nie są uruchamiane. `-autorun` wybiera w dialogach pierwszą opcję po 0,4 s, po 5 wyborach w jednej rozmowie
  ostatnią (log: „autorun: the choice ... is picked”). Ostrzeżenia, które daje też oryginał (`ZS_DEAD` postaci zabitej
  skryptem bez zabójcy, model ZenKit dłuższy o bajt), są liczone osobno.
- `savecheck` ma dwie rundy: pierwszy zapis i wczytanie pozwala skryptom wejścia do świata zrobić to, co robią po każdym
  wczytaniu (np. `B_Enter_ArcholosMainland` usuwa uchodźców Q308 z miasta, ustawia `Q404_REMOVEKURT`), druga runda jest
  porównywana. Postacie jednej instancji (tłum, wilki) są sortowane, nie numerowane w kolejności świata.
- **Pełna fabuła (29.11, `build-ikarus/com-story-all2`, 836 s):** 45 kroków z 6 rozdziałów, 43 bez błędów; dwa z
  błędami modu (`TeleportNpcToWP` postaci, której nie ma; `FIRETREE_LARGE.ZEN` wymieniony w świecie, a nieobecny w
  archiwach). Zapis po każdym rozdziale: 8970–11547 wartości takich samych, różnice 0–2: `AIV_NPCSTARTEDTALK` i
  `AIV_INVINCIBLE` Riordiana (szedł zagadać bohatera, po wczytaniu podejście do rozmowy znika), `AIV_IDENTIFIER` jednego
  z ośmiu identycznych uchodźców (sortowanie grupy). Bez crasha, bez nowych luk warstwy.
- **Drogi gildii i zakończenie** (`storyrun araxos end`, `storyrun militia end`): rozdział 2 krokami gildii
  (`CHAPTER2_ARAXOS_n`/`CHAPTER2_MILITIA_n`, wariant `_A` przy rozwidleniu), w rozdziałach 3–6 pomocnik wyboru gildii
  (`CHAPTERk_ARAXOS`: `STORYHELPERMAINSTORYLINE_CHAPTERk_CHOSENGUILD`) przed krokami rozdziału, na końcu
  `CHAPTER6_STARTCREDITS` (plansze końcowe, `OutroKm`, `CreditsKm`, `ExitSession`). Kroki ze zmianą świata mają własnych
  pomocników: `CHAPTER5_13_START` → `ARCHOLOS_VOLFZACKE` (`VOLFZACKE_START`), `CHAPTER6_START` (krok 2 rozdziału 6) →
  `ARCHOLOS_ENDGAME` (`Q602_START`); storyrun używa ich zamiast zwykłych kroków.
- **Araxos (29.11, `build-ikarus/com-way-araxos`, 1585 s, jeszcze bez kroków w innych światach):** 61 kroków, 59 bez
  błędów (2 błędy modu jak wyżej), 6/6 zapisów PASS, zakończenie do `ExitSession` (plansze: Peacekeeper, Roderich,
  Lorenzo...).
- **Milicja (30.11, `build-ikarus/com-way-militia`, 1531 s, z krokami w innych światach):** 60 kroków, przejścia do
  `ARCHOLOS_VOLFZACKE` (rozdział 5) i `ARCHOLOS_ENDGAME` (rozdział 6) działają, 6/6 zapisów PASS (także w Volfzacke i
  Endgame), zakończenie do `ExitSession`. Kroki w innych światach mają setki wpisów „without an instance set” i
  „unable to process trigger”: pomocnik narastająco odtwarza stan Mainland (postacie, drzwi miasta, movery) już w innym
  świecie, a menedżer zdarzeń (`EVENTSMANAGER_Q*`) czyta postacie Mainland co klatkę. W grze te zmiany dzieją się w
  Mainland; oryginał też ignoruje wyzwalacze obiektów, których świat nie ma. Nowych luk warstwy: 0.
- **Warianty zakończenia** (`storyrun 6 <droga> ending=A..D pick=A..D fates=A|B death=A..C`): `fates` losy towarzyszy
  (`CHAPTER6_ARWIDA` …), `death` kto ginie w Q308, `ending` rodzaj zakończenia, potem 23 decyzje plansz
  (`CHAPTER6_CHOICEnn_<pick>`, A gdy litery nie ma) i `CHOICE24_A`, który uruchamia napisy; `ENDINGC` od razu napisy.
  30.11 (`build-ikarus/com-end1..4`): A (milicja, picks A) – FinalMoments, Albyn, Arwid w Silbach; B (Araxos, picks B) –
  ucieczka z Haven, Grayson, Ivy; C – od razu napisy; D (Araxos, picks C) – walka o miasto, Caramon. Wszystkie do
  `ExitSession`, zapis rozdziału 6 PASS. Błędy kroków to znów stan Mainland w Endgame oraz `EVENTSMANAGER_Q602`, który co
  klatkę czyta strażników Volkera i Bradlocka: `Q602_SpawnAllNpc` wstawia ich, gdy bohater odejdzie od punktu startu, a w
  przebiegu bez gracza bohater stoi.
- Do obejrzenia w grze: 5 obiektów świata z literówką w nazwie modelu (`NW_HARBOUR_CRATEBROKEN_01.3DSM`,
  `NW_HARBOUR_CRATE_01.3DS ` ze spacją, `NW_NATURE_WATERGRASS_02_100P.3DSS`, `KM_VOB_FLOWERS_08.3DSM`, `FIRE_MEDIUM.pfx`
  jako siatka): OpenGothic ich nie wczytuje, nie wiem, czy oryginał je toleruje.

## Długa gra bez człowieka: `soak` (30.11)

```powershell
python tools/ikarus/modcheck.py --game $g --ini TheChroniclesOfMyrtana.ini --fresh --run "wait 5; soak 60; waitfor soak: 4000; wait 2" --timeout 4200
```

- Co minutę „soak N min:”: czas klatek (średni, najgorszy, ile ponad 50 ms), pamięć procesu (`debug.stats()`: working set i
  pamięć prywatna), pamięć skryptów Ikarusa/LeGo (bloki, bajty), postacie, ramki na stosie VM, nowe błędy. Co 3 min bohater
  idzie na inny punkt świata (co 37. z listy), co 10 min czas świata +6 h. Na końcu „soak: Done …” z przyrostem na godzinę.
  Linie pośrednie mają „soak -”, żeby `waitfor soak:` czekał na wynik.
- **Pomiar 30.11 (laptop, 30 z 60 min: Claude Code zatrzymał przebieg, bo w systemie zabrakło RAM):** klatka 25 ms przez
  całe 30 min (bez spowolnienia), pamięć prywatna 2287 → 2296 MB (bez wycieku; spadek working set do 1,3 GB to Windows
  oddający pamięć innym programom), pamięć skryptów 38,1 MB stale, ale bloków 1180 → 2172 skokami po każdym przesunięciu
  czasu (zmiana rutyn): `Mem32` się rozdrabnia, choć zajętość się nie zmienia. 1 błąd w 30 min. Gra zajmuje ok. 2,3 GB
  pamięci prywatnej; długie przebiegi lepiej robić, gdy na komputerze nic ciężkiego nie działa.

## Stosowanie patcha na czystym repozytorium

```powershell
git apply --check patches/025-ikarus-automation.patch
git apply patches/025-ikarus-automation.patch
```

Patch zawiera też nową wersję `patches/zenkit-opengothic.patch`. Na czystym klonie CMake nałoży ją na ZenKit sam. W
istniejącym checkoucie, gdzie stara wersja jest już nałożona na `lib/ZenKit`, CMake jej nie nałoży (nie da się jej
odwrócić ani nałożyć): wtedy wycofać starą (`git -C lib/ZenKit apply -R <stary patch>` albo `git -C lib/ZenKit checkout .`
— to kasuje tylko wygenerowane zmiany submodułu) i ponownie uruchomić konfigurację CMake. Nowe pliki źródłowe są zbierane
przez `GLOB_RECURSE`, więc po nałożeniu patcha konfigurację trzeba uruchomić ponownie.
