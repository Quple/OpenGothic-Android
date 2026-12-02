# NB PC logger (Union plugin)

Zapisuje do `nblog.txt` wywołania wybranych funkcji skryptów NB (czas, nazwa, SELF, OTHER) – żeby porównać z logiem z Androida.

**Instalacja (Winlator):** skopiuj `nblog.dll` i `nblog.cfg` do `Gothic II\System\Autorun\`. Uruchom grę, zagraj walkę.
Log: `Gothic II\System\Autorun\nblog.txt`. Bez `nblog.cfg` DLL nic nie robi. Zła wersja exe → hook się nie zakłada (w logu „unknown exe”).

**nblog.cfg:** `SELF`/`OTHER` = indeksy symboli, `MINMS` = ta sama funkcja nie częściej niż co N ms, dalej linie `pozycja nazwa`.

**Budowa:** `./build.sh` (clang + lld-link, bez Windows SDK). Dla `Gothic2.exe` z symbolami (hook `zCParser::DoStack` 0x791960).

## Porównanie z OpenGothic

`nbcompare.py` zestawia `nblog.txt` (PC) z `nbcalls.txt` (OpenGothic zapisuje go, gdy w folderze gry leży `nblog.cfg` lub `nbcalls.cfg`, ta sama lista funkcji):

```
python3 tools/nbcompare.py nblog.txt nbcalls.txt --anchor AI_ONGETDAMAGE_IMARAH --npc "Im'Arah"
```

## Porównanie całej rozgrywki PC ↔ OpenGothic (scenariusze)

Ta sama lista funkcji działa po obu stronach: **ten sam `nblog.cfg`** kładziesz na PC w `System\Autorun\` (obok `nblog.dll`) i w folderze gry OpenGothic (Android). Wynik: `nblog.txt` (PC) i `nbcalls.txt` (port). Tryb pełny: `nblog.cfg` (860 funkcji, `MINMS 250`). Do walki o dużej częstotliwości: `nblog_all_fast.cfg` (`MINMS 1`, log rośnie szybko – tylko krótkie testy).

1. **Zagraj ten sam scenariusz** na obu wersjach (najlepiej od tego samego zapisu, żeby statystyki były równe), nic poza nim.
2. Po scenariuszu zamknij grę (log zapisuje się na bieżąco, ale zamknięcie kończy plik).
3. Porównaj:
   ```
   python3 tools/nbcompare.py nblog.txt nbcalls.txt --min 2
   ```
   `<<` = funkcję woła tylko PC (w porcie czegoś brakuje), `>>` = tylko port (coś dodatkowego), `!` = inna częstotliwość.
   Dla walki z jednym przeciwnikiem dodaj `--anchor AI_ONGETDAMAGE_<NAZWA> --npc "<Imię>"`.

Scenariusze do porównania (każdy osobno, osobne pliki logu – zmień nazwę `nblog.txt` po każdym):

| # | Scenariusz | Co sprawdza |
|---|-----------|-------------|
| 1 | Walka bronią 1H z jednym wilkiem/ścierwojadem (10 trafień) | obrażenia, runy broni, wytrzymałość |
| 2 | Walka magiem: 5 rzutów runą w jednego wroga | koszt many, `B_SelectSpell`, obrażenia czaru, procenty run (opętanie) |
| 3 | Użycie 3 eliksirów stałych i 2 ciast, otwarcie panelu statystyk | liczniki „Zużyte”, `RefreshStatusMenuData` |
| 4 | Rozmowa z nauczycielem i nauka umiejętności | punkty nauki, nowe `Teach*` |
| 5 | Zabicie bossa z listy osiągnięć | flagi osiągnięć, `RX_Achieve_*` |
| 6 | Kupno/sprzedaż u handlarza, przy kuźni: wykucie broni | kowalstwo, alchemia, `RX_Craft*` |
| 7 | 5 minut zwykłej wędrówki po Khorinis (bez walki) | tło: `Rx_*Tick`, głód, pogoda – „szum” różniący obie wersje |

Wynik każdego scenariusza wklej jako dwa pliki – z listy `<<` i `>>` robię poprawki. Pamiętaj: logger PC łapie tylko funkcje **skryptów**; funkcje samej wtyczki (zewnętrzne `RX_*`) są widoczne tylko w porcie jako `not implemented call [X]` i w podsumowaniu „functions of the plugin missing in the port”.

### Tylko brakujące funkcje (PC = baza)

```
python3 tools/nbcompare.py nblog.txt nbcalls.txt --missing
```
Lista funkcji, które woła PC (`nblog.txt`), a OpenGothic (`nbcalls.txt`) ani razu – od najczęstszych, z czasem pierwszego wywołania i pierwszym SELF/OTHER (wskazówka, gdzie szukać). Pod spodem: funkcje wołane w porcie 3x rzadziej niż na PC oraz linie portu o niezaimplementowanych funkcjach wtyczki (`PLUGIN ... not implemented`). Logi nie muszą pochodzić z identycznej rozgrywki, ale im bliższy scenariusz, tym mniej fałszywych wyników.

**`nblog_fight.cfg`** – lista do porównania walki z bossem/magiem na obu stronach: łańcuch obrażeń i run (`RX_CallDamage`, `B_RuneProcCheck`, `B_MagicHurtNpc`…), `B_SelectSpell`, `RX_ReadySpell`, `AI_On*_IMARAH`, `SPELL_LOGIC_*`. **Na PC i w porcie ten sam plik** (w porcie jako `nbcalls.cfg`) – inaczej brakujące funkcje to tylko skutek innej listy. Port zapisuje też zdarzenia `PLUGIN teleport_eligible` i `PLUGIN TELEPORT` (jak logger PC), więc można porównać rytm teleportów magów.

**`nblog_switch.cfg`** – zmiana celu bossa (np. Zeld i przywołany golem): `B_AssessDamage`, `B_MM_AssessDamage`, `B_Attack`, `ZS_Attack`, `ZS_Attack_End`, `ZS_MM_Attack`, `B_ClearPerceptions`. Z `self`/`other` widać, kto bił bossa po kolei (golem czy bohater) i kiedy boss zmienił cel. Też ten sam plik na PC (`nblog.cfg`) i w porcie (`nbcalls.cfg`).

**`nblog_raven.cfg`** – walka z Krukiem w lochu (finał): rozmowa 353 i jej `RX_Callback_RavenDungeon_Final`, `AI_OnTick/OnHit/OnGetDamage/OnDead` Kruka, `RX_SetInactive`/`RX_SetActive`, `Wld_InsertNpcAndAttackEnemy`, `AI_OnDead_*` duchów (Baldar, duchy zagadek), `ZS_MM_Attack`, `B_Attack`, `B_AssessDamage`. Tylko dla portu: skopiuj do folderu gry na Androidzie jako `nbcalls.cfg`, zagraj fazę z duchami, wyślij `nbcalls.txt` (numery w pierwszej kolumnie port pomija).

**`nblog_stagger.cfg`** (NB fix 314, ogłuszanie) – do zmierzenia „kalkulatora staggera” na PC. Nowa `nblog.dll` zakłada dodatkowo dwa hooki w `UNION_ABI.DLL`: `AddStagger` (0x100c5570) i zapis zmiennych NPC (`SetNpcVar`, 0x549d0) dla 152 (pasek 0..1000), 219 (timer), 269 (cooldown). W `nblog.txt` pojawiają się linie `STAGGER AddStagger <wróg> by <atakujący> amount=… force=… bar=… cd=…` i `STAGGER var152 (bar) <wróg> stary -> nowy` (przyrosty zawsze, spadki max co 200 ms). Plik `nblog_stagger.cfg` skopiuj jako `nblog.cfg`; `RX_ApplyStagger` i `RX_CallDamage` dają znaczniki ciosów. Test: kukła (50000 życia) i 1–2 wrogowie, ok. 10 ciosów w odstępach ~1 s, potem przerwa 15 s bez bicia (spadek paska). Zapisz też, jakie obrażenia pokazało okno po lewej przy każdym ciosie.

**`nblog_boss.cfg`** (boss odwraca agro i animuje się wolno) – szeroki log walki z bossem (ogr): `RX_OnDamage`, `RX_OnDamageBossTactics`, `RX_UpdateBossSpeed`, stagger (`RX_ApplyStagger`, `RX_RatioStagger`), łańcuch obrażeń, wybór celu (`B_AssessDamage`, `B_MM_AssessDamage`, `B_AssessEnemy`, `B_Attack`, `ZS_Attack*`, `ZS_MM_Attack*`, `B_SetAttitude`), zamrożenie/spowolnienie (`RX_IsFrozen`, `RX_UnfreezeTarget`, `RX_RemoveSlowAnim`), `RX_ApplySick/Weakness/Curse`. Linia `VARALL 50` (nowa `nblog.dll`) dopisuje do logu wiersze `NPCVAR <indeks zmiennej> <npc> stary -> nowy` dla KAŻDEJ zmiennej NPC zapisywanej przez wtyczkę (max co 50 ms na zmienną) – tak wychwycimy ukryty licznik/flagę spowolnienia. Plus `STAGGER …` jak w `nblog_stagger.cfg`. Skopiuj jako `nblog.cfg`. Log rośnie szybko (kilka MB na minutę walki) – po walce zamknij grę i wyślij `nblog.txt`.

**Wersje pluginu:** `nblog.dll` rozpoznaje `UNION_ABI.DLL` o rozmiarze 6691840 B (łatka białej listy 0x6ea63) i 6545408 B (0x6dc23); hooki teleportu działają tylko na pierwszej, hooki staggera (Set/Inc/Dec NpcVar, AddStagger) na obu. Inna wersja → okno „Some plugins are not compatible with the mod: NBLOG.DLL” albo „skipped” w `nblog.txt` – wyślij wtedy swój `UNION_ABI.DLL`.
