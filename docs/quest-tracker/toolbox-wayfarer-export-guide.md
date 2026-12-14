# Toolbox ↔ Tyrian Wayfarer — what is exported

Mirrored in both repos. Keep wording aligned when editing.

- Fork beta install / `/localdll` / updater notes: [`fork-beta-install.md`](fork-beta-install.md)
- Gate status: [`verification/public-beta-gate.md`](verification/public-beta-gate.md)
- Per-character export folders (scoped live): [`verification/export-character-folders-01-live-acceptance.md`](verification/export-character-folders-01-live-acceptance.md)

Contract `producer.version` is the numeric Toolbox version string only (e.g. `8.34`). In-game Settings may also show fork `+quest` and a Beta label; those are **not** written into `producer.version`.

## Always collected (Quest Progress Export module)

Requires: fork build with **Quest Progress Export** collection enabled (default on; independent of Quest Tracker / Completion windows), character logged in (persistent identity).

| Data | Notes |
|------|--------|
| Quest log observations + append-only history | Disappearance ≠ confirmed completion |
| Active quest / objectives | Current snapshot only |
| Mission / bonus / HM bits | From mission completion data |
| Journey milestones | level_up, map_enter, unlocks, clears, thresholds, HoM points, … |
| Character snapshots | professions, isPreSearing, isPvp, level, XP, skill points earned, faction totals |
| Hall of Monuments | Async ArenaNet fetch; may lag; dedications ≠ ownership history |

**Export:** Settings → **Quest Progress Export** → **Export Contract v1**, or Quest Tracker → **Export Contract v1**.
Writes per character under `Documents/GWToolboxpp/<PC>/QuestProgress/exports/<account_uuid>/<character_uuid>/`:
`quest_progress_contract_v1.json` (latest) and `history/quest_progress_contract_v1_<UTC>_<suffix>.json`.
Unchanged content for that character is skipped (no new file). Older shared root latest/archive files are left untouched.

**Import:** Tyrian Wayfarer → Settings → **GWToolbox quest progress** → select Contract JSON → link character → import.

## Optional (not in Contract v1 beta)

| Data | Enable in Toolbox | On-disk location | Wayfarer |
|------|-------------------|------------------|----------|
| Item drops / loot | Item Settings → **Drop Tracking Enabled** | `…/item_drops/YYYY-MM-DD_drops.csv` | Not imported in beta |
| Completion panel | Use Completion window (auto JSON) | `…/character_completion.json` | Not imported in beta |
| Account inventory | Account Inventory (outpost save) | `…/inventories/…` | Not imported in beta |
| Objective timer runs | Objectives → save to disk | `…/runs/…` | Not imported in beta |

## Honesty

- Observational only — no quest/combat automation.
- Missing optional files means “not recorded”, not empty progress.
- Manual Wayfarer corrections are not overwritten by older imports.
