# Animacje New Balance (AB_Anims.vdf)

Paczka `AB_Anims.vdf` (ok. 200 MB, ~9000 plików `.MAN` + `.MSB`/`.MDH` modeli) zawiera animacje i skrypty modeli NB. Przydatne:

- **Nakładki bohatera** (`HUMANS_*.MSB`): `HUMANS_BOWT2`/`HUMANS_CBOWT2` (łuk/kusza NB), `HUMANS_ACROBATIC`, `HUMANS_SPRINT`, `HUMANS_FLEE`, style walki `HUMANS_1HST1..3`, `HUMANS_2HST1..3`, `HUMANS_RAPIER_ST*`, `HUMANS_SPEER`, `HUMANS_AXEST*`, `HUMANS_FISTBLOOD` i inne.
- **Łuk/kusza** (poprawka 337): napinanie `T_BOWRUN_2_BOWAIM` (kl. 1-11), strzał `S_BOWSHOOT`, ponowne napinanie `T_BOWRELOAD`; chód z celowaniem `S_BOW_AIM_MOVE{F,L,LF,RF}` + aliasy odwrócone `{B,R,LB,RB}` na warstwie 2, koniec `T_BOW_AIM_MOVE_2_AIM_STAND`; kusza tak samo z `CBOW`. Pozostałe: `T_BOW_AIM_HURT`, `S_BOWAIM` jako kombinacja `C_BOW_1..9` (kąt celowania).
- Wtyczka (`UNION_ABI.DLL`) zna też przejścia `T_BOW_AIM_MOVE_2_AIM_MOVE*` i `T_BOWWALK_2_BOWAIM`, `T_BOWAIM_2_BOWSHOOT`.
- Modele stworów (OGER, ORC, DRACONIAN, SNAPPER itd.) mają własne `.MSB` z animacjami NB.

Narzędzia: lista plików i zrzut definicji `.MSB` (nazwy, warstwy, `next`, flagi, aliasy) robione zenkitem (`ModelScript`), na hoście w `/tmp/mt` (`vls`, `msd`), paczka rozpakowana w `/tmp/abz`.
