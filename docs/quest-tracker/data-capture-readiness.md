# DATA_CAPTURE_READY — feltételek és állapot

**Állapot: `DATA_CAPTURE_READY=NOT_READY`.** Ez a dokumentum csak felsorolja, mi kell a READY-hez, és hol tartunk. A státuszt nem változtatja meg. A producer, a Contract v1 és a Wayfarer változatlan.

## Feltételek

| # | Feltétel | Állapot | Bizonyíték |
| --- | --- | --- | --- |
| 1 | C++ build llvm-mingw-vel | **kész** | Rebase utáni build `relwithdebinfo` preset-tel (llvm-mingw 20260616, clang 22.1.8). A munkafa az `share.h` javítás után lefordul; a C++ tesztek zöldek (2026-11-29). |
| 2 | Játékbeli füstteszt | **kész (2026-12-08)** | A Contract v1 export érvényes, a character archive export elkészült, a kilépés tiszta volt. A katalógus-kötés: `84` (Monk Test) és `1462` (Getting Started in Guild Wars) `linked`; a War Preparations `gameQuestId 220` `ambiguous_candidate`. |
| 3 | Tiszta session-párosítás az archive-ban | **kész (2026-12-10)** | Játékbeli újrateszt (2026-12-10, 06:08–06:10): **megfelelt**. Az új `sessions.jsonl` sorok két start/end pár: egy karakterválasztó session, amely belépéskor lezárult, majd a karakter-session. Mindkettő `unclean:false`, saját ID-val. Nincs üres ID-jú sor, a log tiszta leállást mutat, nincs crash dump. Korábbi hiba: tiszta kilépéskor a `QuestProgressExportModule::SignalTerminate` leállítja a gyűjtést, és a `StopCollectionSession` kiírja a tiszta `session_end`-et az aktív ID-val. Utána a `Terminate` újra meghívja az `EndCaptureSession(true)`-t, amikor már nincs aktív session, és ez egy második, üres ID-jú, `unclean:true` sort írt. Javítás: ha nincs aktív session, az `EndCaptureSession` nem ír sort, és nem állít unclean jelzést. Regressziós teszt: `TestK01CleanShutdownWritesNoEmptyUncleanEnd` (a javítás előtt 4 ellenőrzés bukik, utána mind zöld). |
| 4 | Reward ready állapot nélkül | **eldöntve (2026-12-08)** | Döntés: **completed, likely**. Indok: az NPC-vel beszélgetős küldetéseknek nincs ready állapota, ezért a reward önmagában valószínű befejezést jelent. A Contract v1 szemantikája nem változik; ez a meglévő `probable` értelmezést rögzíti. |
| 5 | A nem commitolt capture kód review-ja és commitja | **függőben** | A capture kód (character archive, inventory, account storage, item correlation, export) még nincs commitolva. Commit csak külön jóváhagyással. |
| 6 | Combat-hiány az archive-ban | **eldöntve (2026-12-10): nem blokkoló** | Az inventory (S2-A) és az account storage (S2-B) gyűjtők be vannak kötve és szűk körben élőben igazolva. A combat `not_audited` / későbbi szelet. Döntés (2026-12-10): a combat nem lényeges, és nem blokkolja a READY-t. Lásd lent. |

## 3. Session-párosítás: a történeti bejegyzések

A futásidejű `sessions.jsonl` (csak olvasva, nem módosítva) a 2026-12-08-i füstteszt után:

- 25 üres ID-jú, `unclean:true` `session_end` van benne, és **mind a 25** közvetlenül egy tiszta, ID-s `session_end` után áll. Ez a 3. pontban leírt kettős lezárás nyoma.
- 3 `session_start` (44., 77. és 112. sor) mögött nincs `session_end`. Mindhárom után közvetlenül egy új `session_start` jön, tehát ezek korábbi futások, amelyek lezárás nélkül értek véget (pl. a játékfolyamat kilövése vagy összeomlás). Nem a mostani tiszta kilépés hibái.

**Javaslat a diagnosztikára:** a párosítatlan session-szám (`unpaired session_start without session_end count=N`) és az `uncleanSession=true` maradjon meg úgy, ahogy van. A történeti bejegyzéseket nem hagyjuk figyelmen kívül, mert azok valódi, lezárás nélküli futásokat jeleznek, és a meglévő tesztek (E04, F03) is ezt a viselkedést rögzítik. A felhasználói adatfájlt nem írjuk át. A READY feltételhez azt nézzük, hogy **a javítás utáni új játékbeli futás** tiszta kilépésénél pontosan egy, ID-s, `unclean:false` `session_end` keletkezik-e. A korábbi 3 párosítatlan start és a 25 üres unclean sor történeti nyom marad.

## 6. Combat-hiány

Az archive állapot- és manifest-szövege korábban ezt írta: `S1 owned observations only; DATA_CAPTURE_READY=NOT_READY` (a manifestben `missing inventory/combat/etc.`). Ez elavult volt, mert az inventoryt is hiányzónak jelezte. Az új szöveg:

`S1 owned observations + S2-A inventory + S2-B account storage; DATA_CAPTURE_READY=NOT_READY; missing combat (not_audited); later slices: skillbar, position, NPC/social; foggrid uint32 sample only`

A lefedettségi dokumentum ([`character-archive-coverage.md`](character-archive-coverage.md)) szerint a karakter-inventory gyűjtők (S2-A) és az account storage gyűjtők (S2-B) be vannak kötve és szűk körben élőben igazolva vannak. A combat (C12) `not_audited` / későbbi szelet. Ugyanez a dokumentum további, nem bekötött területeket is felsorol: skillbar/build (C10, `readable_not_captured`), NPC/üzenetek (C14, `not_audited`), guild/social (C16, `not_audited`), valamint a teljes kontinens-foggrid (csak uint32 minta). A mission/vanquish/dungeon (C03) és a skill/profession (C05) család `implemented_not_validated`: van gyűjtés, de nincs igazolva. Ezek alacsony szintű karakterrel élőben csak részben tesztelhetők.

**Döntés (2026-12-10):** a combat nem lényeges, és nem blokkolja a READY-t. A `DATA_CAPTURE_READY=NOT_READY` marad, mert más feltételek (5. pont: a nem commitolt capture kód review-ja és commitja) még nyitottak. Későbbi kérdés, hogy mi maradt ki a questeken túl (skill-megszerzések, missionök, bossok, dungeonök); ezt a lefedettségi dokumentum sorai alapján érdemes külön átnézni.

## Kapcsolódó

- Katalógus: [`catalog/README.md`](catalog/README.md)
- Korábbi hiánylista: [`verification/TOOLBOX-CAPTURE-READINESS-GAP-01.md`](verification/TOOLBOX-CAPTURE-READINESS-GAP-01.md)