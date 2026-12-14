# GWCA character / account coverage inventory

**Slice:** TOOLBOX-EXPORT-INDEPENDENCE-01  
**Role:** Planning inventory for export expansion. Does not change Contract v1.  
**Normative Contract:** [`../contracts/quest_progress_contract_v1.md`](../contracts/quest_progress_contract_v1.md)  
**Related:** [`data-availability.md`](data-availability.md), [`../contracts/quest_progress_contract_v1_toolbox_capability_notes.md`](../contracts/quest_progress_contract_v1_toolbox_capability_notes.md)

Labels for **Export status**:

| Status | Meaning |
|--------|---------|
| exported | Present in Contract v1 producer path today (event and/or durable field emitted) |
| sampled_not_exported | Live code samples GWCA into an intermediate structure, but no baseline transition / journey event / Contract field is wired |
| missing | Readable via GWCA / Toolbox today, not in Contract export |
| not_readable | No honest client API / not validated |
| needs_new_format | Needs a new export schema or a dedicated implementation slice |

Observation columns:

| Column | Meaning |
|--------|---------|
| Readable | GWCA / Toolbox API can yield the value when world/account context allows |
| Sampled | Live collector copies it into owned/raw flood structures today |
| Exported | Contract producer emits a durable field and/or journey event today |

Observation mode:

| Mode | Meaning |
|------|---------|
| snapshot | Immediate owned copy while world is ready |
| runtime | Event-driven while hooks are registered |
| async | Out-of-band fetch (network / UI open) |

**Baseline honesty:** a sealed journey baseline plus later observed deltas is **not** full historical coverage while Toolbox was offline. First-seal catch-up rules remain producer-specific; absence of pre-Toolbox history stays `not_readable` / uncertain.

---

## Identity and session

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Account UUID / key | `GW::AccountMgr` / portal UUID helpers | account | snapshot | yes | yes | yes | Logged into account | exported |
| Character UUID / key | `CharContext::player_uuid` | character | snapshot | yes | yes | yes | Character in world | exported |
| Display name | `GetCurrentPlayerName` / `player_name` | character | snapshot | yes | yes | yes (metadata) | Character in world | exported |
| Pre-Searing | `GW::Map::IsPreSearing` | character (map) | snapshot | yes | yes | yes (`isPreSearing`) | On character map | exported |
| PvP flag | `AvailableCharacterInfo::is_pvp` | character | snapshot | yes | yes | yes when known | Account roster row present | exported |
| Logout / load | UI `kLogout`, `kStartMapLoad`, `kMapLoaded` | session | runtime | yes | yes | barriers only | Collection hooks registered | used for barriers; not a Contract field |

---

## Quests and mission instance UI

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Quest log | `QuestMgr::GetQuestLog` | character | snapshot + runtime | yes | yes | yes | World ready; collection enabled | exported |
| Active quest | `GetActiveQuestId` + UI active-quest msgs | character | snapshot + runtime | yes | yes | yes | World ready | exported |
| Quest objectives | `Quest::objectives` parse / `RequestQuestInfoId` | character | snapshot + runtime | yes | yes | yes | May need info fetch | exported |
| In-log ready flag | `Quest::IsCompleted` / `log_state` | character | snapshot | yes | yes | presence/ready only | Entry still in log | exported as presence/ready, not permanent completion |
| Quest add/remove | UI `kQuestAdded` / `kQuestRemoved` | character | runtime | yes | yes | observations | Collection hooks registered | exported as observations; remove ≠ completion |
| Abandon correlation | `kSendAbandonQuest` + remove | character | runtime | yes | yes | probable evidence | User abandons | probable evidence path; not confirmed completion |
| Mission objectives | `WorldContext::mission_objectives` | character (instance) | snapshot + runtime | yes | yes | live/store UI path | In mission / instance UI | live UI + store path; not permanent quest history |
| Reward dialog correlation | `DialogModule` REWARD types | character | runtime | yes | yes | uncertain/probable | At NPC reward | uncertain / probable; not auto-confirmed |

---

## Missions, vanquish, map unlocks

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Missions completed / bonus (+ HM) | `WorldContext::missions_*` | character | snapshot | yes | yes | yes | World ready | exported (`mission_completion_data`) |
| Vanquished areas | `WorldContext::vanquished_areas` | character | snapshot | yes | yes | yes (`vanquish_area`) | World ready | exported via id-set baseline transition |
| Unlocked maps | `WorldContext::unlocked_map` | character | snapshot | yes | yes | yes (`map_unlock`) | World ready | exported via id-set baseline transition |
| Map enter | `GW::Map::GetMapID` change | character | runtime | yes | yes | yes (`map_enter`) | World ready | exported |
| Mission / dungeon / vanquish complete UI | `kMissionComplete` / `kDungeonComplete` / `kVanquishComplete` | character | runtime | yes | yes | yes (timed journey kinds) | During clear | exported |
| Cartography thresholds | continent fog / `cartographed_areas` + `h05B4` | character | snapshot | yes | yes (`raw_flood.cartography` in `SampleLiveJourneySnapshot`) | **no** | World ready | **sampled_not_exported** — `BuildCartographyThresholdEvents` exists, but `ApplyCharacterJourneyBaselineTransitions` does not call a cartography transition |

---

## Titles, professions, heroes, skills

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Title tiers | `WorldContext::titles` / `title_tiers` | character | snapshot | yes | yes | yes | World ready | exported (state + `title_tier` journey) |
| Primary / secondary profession | account roster / party profession state | character | snapshot | yes | yes | yes | Roster or party row | exported |
| Unlocked professions | `party_profession_states.unlocked_professions` | character | snapshot | yes | yes | yes (`profession_unlock`) | World ready | exported via id-set baseline transition |
| Hero unlocks | `WorldContext::hero_info[].hero_id` | character | snapshot | yes | yes | yes (`hero_unlock`) | World ready | exported via id-set baseline transition |
| Character skill unlocks | `unlocked_character_skills` | character | snapshot | yes | yes | yes (`skill_unlock`) | World ready | exported via id-set baseline transition |
| Account skill unlocks | `AccountContext::unlocked_account_skills` | account | snapshot | yes | yes (`raw_flood.account_skills`) | **no** | Account context | **sampled_not_exported** — sampled in `SampleLiveJourneySnapshot`, not applied in `ApplyCharacterJourneyBaselineTransitions` (no `account_skill_unlock` emission) |
| Hard Mode unlock | `is_hard_mode_unlocked` | character | snapshot | yes | yes | yes (`hard_mode_unlock`) | World ready | exported |
| Current skillbar | `WorldContext::skillbar` | character | snapshot | yes | no | no | World ready | missing — needs_new_format |
| Hero equipment / flags | `HeroInfo` / `HeroFlag` / hero inventory | character | snapshot | yes | no | no | World ready; hero inventory when available | missing — needs_new_format |

---

## Level, XP, factions, currencies

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Level / XP | `WorldContext::level` / `experience` | character | snapshot | yes | yes | yes | World ready | exported |
| Skill points (earned) | `total_earned_skill_points` | character | snapshot | yes | yes | yes | World ready | exported state + **`skill_point_threshold`** via `TransitionSkillPointsJourneyBaseline` (already wired — do not re-implement) |
| Skill points (current pool) | `current_skill_points` | character | snapshot | yes | no | no | World ready | missing |
| Faction lifetime totals | `total_earned_{kurzick,luxon,balth,imperial}` | character | snapshot | yes | yes | yes (`factionTotals`) | World ready | exported as durable totals only |
| Faction threshold journey events | same totals → `faction_threshold` | character | snapshot | yes | yes (`raw_flood.factions`) | **no** | World ready | **sampled_not_exported** — factions enter `raw_flood` / totals store, but `ApplyCharacterJourneyBaselineTransitions` does not emit `faction_threshold` |
| Gold on character | `Items::GetGoldAmountOnCharacter` + UI/StoC gold msgs | character | snapshot + runtime | yes | yes (archive-v1 `character_gold` / `item_observation`) | no (Contract) | World ready; collection enabled | archive S2-A; Contract still missing |
| Gold in storage | `Items::GetGoldAmountInStorage` + UI `kUpdateGoldStorage` | account | snapshot + runtime | yes | yes (archive-v1 `account_storage_gold`) | no (Contract) | Inventory present; collection enabled; evidence-gated | archive S2-B; live SB-L6 PASS |

---

## Inventory, equipment, storage

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Bags / backpack / belt / bag1–2 / equipment pack / unclaimed | `Items::GetBag` + UI slot msgs | character | snapshot + runtime | yes | yes (archive-v1 `inventory_bag` / `inventory_change` / `item_observation`) | no (Contract) | World ready; collection enabled | archive S2-A |
| Equipped items / weapon sets | inventory equipment + UI equipment msgs | character | snapshot + runtime | yes | yes (archive-v1 `equipment_state`) | no (Contract) | World ready; collection enabled | archive S2-A |
| Material storage | `Inventory::material_storage` / `GetBag(Material_Storage)` | account | snapshot + runtime | yes | yes (archive-v1 `account_storage_bag`) | no (Contract) | Often requires Xunlai / outpost storage open | archive S2-B; live SB-L5 PASS; not_loaded ≠ empty wipe |
| Xunlai storage panes | `storage1..14`, `storage_panes_unlocked` | account | snapshot + runtime | yes | yes (archive-v1 `account_storage_bag` / `account_storage_status`) | no (Contract) | Unlock mask + Locked markers; UI close may leave bags readable | archive S2-B; live SB-L1…L8 scoped PASS; Account Inventory window parallel JSON unchanged |
| Merchant stock | `merch_items` | session | snapshot | yes | no | no | At merchant | missing; low export value |
| Drop tracking CSV | Toolbox Item Settings | character/session | runtime | yes | optional side path | no (Contract) | Drop Tracking Enabled | optional side file; archive collector does not depend on it |
| Item / gold / salvage StoC+UI evidence | UI send_* + StoC agent/gold/salvage | character/session | runtime | yes | yes (`item_observation`) | no (Contract) | Collection hooks registered | archive S2-A; confirmed transactions → S2-C |

---

## Hall of Monuments and external panels

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| HoM points + dedications | `HallOfMonumentsModule::AsyncGetAccountAchievements` | character (account-tied fetch) | async | yes | yes | yes | Collection module running; network | exported |
| Completion window panel | `character_completion.json` | character | snapshot (window) | yes | window path | no (Contract) | Completion window enabled | missing from Contract; optional side file — needs_new_format if unified |
| Objective timer runs | Objectives window disk runs | character | runtime | yes | window path | no (Contract) | Window + save | missing from Contract |

---

## Friends, guild, party (available, not Contract)

| Data group | Source | Scope | Mode | Readable | Sampled | Exported | Load / user step | Export status |
|------------|--------|-------|------|----------|---------|----------|------------------|---------------|
| Friends list | `FriendListMgr` | account | snapshot | yes | no | no | Logged in | missing — needs_new_format |
| Guild info | `GuildMgr` | account/guild | snapshot | yes | no | no | In guild | missing — needs_new_format |
| Party composition | `PartyMgr` / map agents | session | snapshot | yes | no | no | In party | missing — needs_new_format |

---

## Groups that need a new export format or slice

1. **Full inventory / equipment / material + Xunlai storage** — large, account/character split, storage-open constraints; do not fold into Contract v1 quest events.  
2. **Currencies beyond exported totals** — current gold, current faction pools, caps, tournament points.  
3. **Wire sampled-but-unexported journey producers** (separate slices; not this repair): `account_skill_unlock`, `cartography_threshold`, `faction_threshold`.  
4. **Skillbar / build templates / attribute spreads** — separate build-export slice.  
5. **Hero loadouts** — hero inventory + skills.  
6. **Unified completion panel merge** — Completion window JSON vs Contract missions bits.  
7. **Friends / guild / social** — unrelated to quest progress Contract.  
8. **Permanent historical quest completions while Toolbox offline** — not_readable from GWCA; only manual / import.

---

## Collection independence (this slice)

| Concern | Design |
|---------|--------|
| Owner | `QuestProgressExportModule` (core Toolbox module; not optional window) |
| Setting | `collection_enabled` desired flag (UI/settings thread) applied on the game thread via `Update` lifecycle sync |
| Manual export | Module settings + Quest Tracker UI button (same path); blocked while disabled / unbound / awaiting fresh observation |
| Disabled Quest Tracker / Completion / other windows | Must not stop collection or unregister export hooks |
| Disable semantics | Pause observation (unregister hooks, discard pending evidence/hints, invalidate live snapshot), unbind identity after flush; history retained on disk |
| History / identity / fingerprints | Unchanged Contract v1 + `QuestProgressStore` rules |
