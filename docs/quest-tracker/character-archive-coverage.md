# Character archive coverage register (C01–C16)

**Program:** TOOLBOX-CHARACTER-ARCHIVE-01  
**S1 status:** archive engine + owned observation ingest. **DATA_CAPTURE_READY = NOT_READY**  
**S2-A status:** character inventory/equipment/gold + item observation collectors; automated gates green; scoped live IL1–IL7 + merchant M1–M3 PASS (intent-gap documented).  
**S2-B status:** account Xunlai panes / material storage / storage gold; automated gates + LIVE-REPAIR-01; scoped live SB-L1…L8 **PASS**.  
**S1 scoped live:** PASS — [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S1-live-acceptance.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S1-live-acceptance.md) (2026-10-20)  
**S2-A scoped live:** PASS — [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-live-acceptance.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-live-acceptance.md) (2026-10-25)  
**Merchant intent live:** PASS (scoped) — [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-MERCHANT-INTENT-01-live-acceptance.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-MERCHANT-INTENT-01-live-acceptance.md) (2026-11-01)  
**S2-B scoped live:** PASS — [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-B-live-acceptance.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-B-live-acceptance.md) (2026-11-04)  
**Related:** [`character-archive-format-v1.md`](character-archive-format-v1.md), [`gwca-character-account-coverage.md`](gwca-character-account-coverage.md), [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-SOURCE-COVERAGE.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-A-SOURCE-COVERAGE.md), [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-B.taskspec.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-B.taskspec.md), [`verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-C.taskspec.md`](verification/TOOLBOX-CHARACTER-ARCHIVE-01-S2-C.taskspec.md)

States: `not_audited`, `readable_not_captured`, `implemented_not_validated`, `validated`, `client_visibility_limited`, `not_readable`.

| ID | Family | S1 archive | Notes / next slice |
| --- | --- | --- | --- |
| C01 | Identity / profile | `implemented_not_validated` | Account/character UUID, session lifecycle via captureSession; display name metadata via existing progress path |
| C02 | Quests / objectives | `implemented_not_validated` | `quest_log` snapshots from owned `QuestSnapshot` |
| C03 | Missions / vanquish / dungeon | `implemented_not_validated` | `mission_completion` map + journey timed clears as events when produced |
| C04 | Level / XP / skill points | `implemented_not_validated` | `journey_fields` + raw `skillPoints`; playtime/deaths still `not_audited` |
| C05 | Skills / professions | `implemented_not_validated` | raw character/account skill id sets + professions; attributes `readable_not_captured` |
| C06 | Titles / factions | `implemented_not_validated` | raw factions totals; title map via journey titles path partially; current/cap lifetime split S3 |
| C07 | World / map / cartography | `implemented_not_validated` | map id on records; cartography uint32 sample + `continent=unknown` (not full foggrid) — S3 |
| C08 | Inventory / equipment | `validated` (scoped: S2-A character bags/equipment; S2-B account panes on tested host) | Full-content only for loaded/unlocked panes; hero → S4 |
| C09 | Gold / materials / storage | `validated` (scoped: character gold S2-A; storage gold/materials/Xunlai S2-B live SB-L*) | Locked panes emit `loadState=locked`; UI close ≠ forced `not_loaded` when bags readable |
| C10 | Skillbar / build | `readable_not_captured` | S4 |
| C11 | Hero / party | `implemented_not_validated` | raw hero id set only; loadout S4 |
| C12 | Combat | `not_audited` / limited | S5 |
| C13 | Loot / item transactions | `implemented_partially_validated` (S2-C-3 wire offline green; S2-C-4 SC-L2/L7 raw + anti-false-pair PASS on repair-06; salvage instance bind OPEN) | Raw intents/outcomes + `item_correlation` bridge; native Merchant quote/transact intent often absent — **do not synthesize**; salvage request≠start → honest `unpaired_*` until TOOLBOX-SALVAGE-ITEM-LINK-01 |
| C14 | NPC / messages | `not_audited` | S5 |
| C15 | HoM / completion panels | `implemented_not_validated` | `hall_of_monuments` async snapshot when available |
| C16 | Guild / social | `not_audited` | S6 |

## S1 wiring

Source → owned → archive (after identity validity), before Contract reduction loss for raw flood:

- `QuestProgressExportModule::Update` → `Archive::IngestOwnedObservations`
- Families archived even when Contract journey reducer does not emit events: `raw_journey_flood`, `raw_account_skills`, cartography/faction availability flags

## C08 / C09 / C13 field notes

| Area | Captured now | Tests | Remaining |
| --- | --- | --- | --- |
| Backpack / belt / bag1–2 / equipment pack / unclaimed | yes (per-bag snapshot + changes) | IA01–IA11, IA15–IA21 | locked/absent vs empty distinguished |
| Equipped + 4 weapon sets + active set | yes | IA02–IA03 | — |
| Character gold absolute + StoC delta evidence | yes | IA12 | — |
| Encoded names / modifiers | owned hex + raw u32 mods | IA11 | async decode not required |
| Slot/item UI + StoC evidence | yes | IA05–IA07, IA13–IA14 | trade/craft/reward finals S2-C |
| Materials / Xunlai / storage panes / storage gold | yes (account stream; Locked/NotLoaded markers + content states) | AS01–AS11, ASL2–ASL3; live SB-L1…L8 | full-content claim only for loaded panes |
| Confirmed pickup / sell / use outcome pairing | S2-C-3 `item_correlation` live-wired (honest unpaired when intent absent); merchant sell/buy often lacks send-transact on tested Merchant UI; salvage SC-L2/L7 raw PASS / bind OPEN | IA06, IA13; IC*/S2-C-3; merchant live M1–M3; S2-C-4 live acceptance (partial) | Salvage instance link → TOOLBOX-SALVAGE-ITEM-LINK-01; do not synthesize merchant intent from bag/gold |

## Explicit gaps (honest)

- Full continent foggrid: **missing capability** in S1 (uint32 sample only).
- Transaction correlation: **S2-C-1…3** offline implemented (pure correlator + move/use/identify + live bridge); live SC-L* acceptance is **S2-C-4**. Craft/trade/reward producers remain separate TaskSpecs.
- Combat/position/skillbar/social collectors: later slices.
- Wayfarer archive consumer: out of scope.
- Live: S1 L1–L5 PASS (L1 = closed-window collection; **fresh-character first login not live-verified**); S2-A IL1–IL7 + IL-S1 salvage PASS; merchant M1–M3 scoped PASS with documented native-Merchant quote/transact intent gap; temporary merchant probe disabled after live; **S2-B SB-L1…L8 scoped PASS**; S2-C SC-L2/L7 raw + anti-false-pair PASS (repair-06); salvage instance bind OPEN (SIL live); `DATA_CAPTURE_READY=NOT_READY`. Capture readiness gap: [`verification/TOOLBOX-CAPTURE-READINESS-GAP-01.md`](verification/TOOLBOX-CAPTURE-READINESS-GAP-01.md). Quest reward A/B/C evidence: [`verification/TOOLBOX-QUEST-REWARD-COMPLETION-EVIDENCE-01-code-audit.md`](verification/TOOLBOX-QUEST-REWARD-COMPLETION-EVIDENCE-01-code-audit.md).
