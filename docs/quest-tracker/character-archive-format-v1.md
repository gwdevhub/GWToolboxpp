# gwtoolbox-character-archive formatVersion 1

**Status:** S1 engine format + S2-A character inventory families + S2-B account storage families + S2-C `item_correlation` (live-wired offline gate). Does not modify Contract v1.  
**DATA_CAPTURE_READY:** `NOT_READY` until later collector slices complete.

## Identity

| Field | Rule |
| --- | --- |
| `formatId` | `gwtoolbox-character-archive` |
| `formatVersion` | `1` (major). Unknown major → fail closed on write upgrade. |
| `sequence` | Decimal string of uint64 stream sequence; ordering source of truth |
| `recordId` | Stable across retry/restart; not derived from `producer.version` or `std::hash` |
| `captureSessionId` | Capture session binding; unclean end is visible |

## On-disk layout

`Q = Resources::GetPath("QuestProgress")` (never hard-coded Documents/AppData).

```text
Q/archive-v1/<account_uuid>/account/segments/seg_NNNNNN.jsonl
Q/archive-v1/<account_uuid>/characters/<character_uuid>/segments/seg_NNNNNN.jsonl
Q/exports/<account_uuid>/<character_uuid>/archive/<UTC>_<export_uuid>/
  manifest.json
  coverage.json
  streams/character/*.jsonl
  streams/account/*.jsonl
```

UUID path components must pass the same safe-UUID checks as Contract character-folder exports.

## Record envelope (JSONL line)

Required: `formatVersion`, `family`, `recordType`, `payloadVersion`, `recordId`, `captureSessionId`, `streamId`, `sequence`, `accountUuid`, `characterUuid` (empty for account scope), `observedAt`, `source`, `confidence`, `availability`, `payload` object. Optional: `mapId`, `continent` (default `unknown`).

`recordType` values in S1: `baseline_snapshot`, `observed_snapshot`, `event`.

## Writer / reader

- Game/UI thread enqueues owned records only; disk I/O on archive writer path.
- Queue cap: 16 MiB (bytes of encoded lines). Overflow → health gap, no silent truncate.
- Flush ≤ 1 s or earlier on size/rotate. Durable watermark advances only after successful append+flush/close semantics of the store adapter.
- Truncated JSONL tail after crash → valid prefix kept; unclean session flagged.
- Unknown family/payloadVersion: preserve opaque payload on read/export.

## Export bundle

Sealed durable prefix only. Staging `*.partial` directory → rename without replace. Collision or cleanup failure → no success, existing bundles untouched.

## S2-A families (payloadVersion=1, character scope)

Envelope rules unchanged (`formatVersion=1`, stable `recordId`, session/identity binding). New families:

| Family | `recordType` | Payload summary |
| --- | --- | --- |
| `inventory_bag` | `baseline_snapshot` / `observed_snapshot` | One bag: `bagKey`, index/type, capacity, availability (`available`/`absent`/`not_loaded`/`unavailable`), completeness, slots with `presence` (`present`/`empty`/`unknown`) and owned item descriptors |
| `equipment_state` | snapshot | Equipped slots, optional bundle, four weapon sets, active set |
| `character_gold` | snapshot | Absolute observed character gold; `meaning=absolute_observed`; not lifetime earned; not storage gold |
| `item_observation` | `event` | Typed UI/StoC evidence: `observationKind`, `callbackPhase`, `sourceName`, `meaning`, `intent`/`outcome`, runtime ids, optional item copy, optional gold absolute/delta |
| `inventory_change` | `event` | Diff between comparable bag snapshots: `changeKind`, slot, before/after refs and optional items |

### Owned item descriptor

Numeric fields from `GW::Item` owned copy: `itemId`, `agentId`, `modelId`, `modelFileId`, `quantity`, unresolved `quantityExtensionRaw`, type/interaction/value, dye channels, equipped/profession/slot, raw `modifiers[]`, `itemIncarnation` (session|generation|mapEpoch|itemId — **not** a durable UUID). Encoded wchar strings as `{available, encodedContentUnits, encodedContentHex}` (UTF-16 LE hex), same pattern as S1 encoded content.

### Semantics

- Runtime `itemId` may be reused across sessions; incarnation + capture session prevent merge.
- Ground-agent remove meaning is `ground_item_removed_not_confirmed_pickup` — not confirmed loot.
- UI send_* / identify / salvage request messages are `intent=true`, `outcome=false` unless StoC salvage success evidence sets outcome.
- Account storage / material / Xunlai are **not** written as character bags; they use account-scope families (S2-B).
- State dedup key includes bag/context via `state_context` on `EnqueueStateSnapshot`.

## S2-B families (payloadVersion=1, account scope)

`characterUuid` empty; `streamId` = `account:{accountUuid}`. Envelope rules unchanged.

| Family | `recordType` | Payload summary |
| --- | --- | --- |
| `account_storage_bag` | snapshot | One Xunlai pane (`storage1`…`storage14`) or `material_storage`: embeds bag fields + `loadState` (`not_loaded` / `locked` / `partial` / `known_empty` / `loaded`). **Content** durable for `known_empty` / `loaded` / `partial`. **Availability markers** also emitted for `locked` and `not_loaded` (no slot content; do not replace durable cache). Missing bag record alone ≠ locked and ≠ empty — use explicit `loadState` / status mask |
| `account_storage_gold` | snapshot | Vault gold absolute only with storage-gold evidence (`kUpdateGoldStorage` or `loaded`/`known_empty` pane — **not** `partial` alone); unknown (`valueAvailable=false`) is not persisted as confirmed zero |
| `account_storage_status` | snapshot | Aggregate from **current** pane observations (+ unlocked mask for locked); counts include `panesPartial`; `previouslySeenRetained` when durable content exists while overall is not fully loaded |

### Semantics

- Unlock mask (`storagePanesUnlockedMask`) + per-pane `loadState=locked` mark locked panes; do not infer locked/empty from absence of a bag record.
- UI close does **not** force `not_loaded` while GWCA bag pointers remain readable; `not_loaded` only when inventory absent or unlocked pane has no bag pointer. Durable prior content is never rewritten empty.
- Logout/ClearBoundIdentity keeps collection `enabled` and same-account durable cache; only true account switch clears cache.
- Same-account character switch reuses account stream; account switch clears in-memory cache.
- Core capture runs from Quest Progress Export collection lifecycle — optional Account Inventory Window is not required.

## S2-C family (payloadVersion=1, character scope)

| Family | `recordType` | Payload summary |
| --- | --- | --- |
| `item_correlation` | `event` | Honest request↔outcome / unpaired / ambiguous resolution over admitted raw `item_observation` / `inventory_change` `recordId`s |

### Normative payload fields

| Field | Meaning |
| --- | --- |
| `correlationKind` | `paired` \| `unpaired_intent` \| `unpaired_outcome` \| `ambiguous` |
| `operation` | `salvage` \| `merchant_quote` \| `merchant_transact` \| `move_item` \| `use_item` \| `identify_item` |
| `status` | `resolved` \| `timed_out` \| `identity_flushed` \| `overflow_flushed` \| `enqueue_failed` |
| `reason` | e.g. `unique_match`, `timeout`, `identity_boundary`, `loading_boundary`, `overflow`, `proven_abort`, `done_without_proven_cancel`, `no_intent`, `no_outcome`, `ambiguous_candidates`, `enqueue_failed`, `writer_exhausted` |
| `intentRecordIds` / `outcomeRecordIds` / `supportingRecordIds` | Raw envelope `recordId`s admitted earlier on the **same character stream** (accepted ≠ durable; sealed export relies on FIFO + durable watermark) |
| `consumedPendingKeys` | Pending tokens reserved/consumed by this resolution |
| `matchKey` | Operation-specific frozen key (no timestamps) |
| `captureSessionId` / `sessionGeneration` / `mapEpoch` / `mapId` | Scope copied from evidence at resolution create |

### Live wire semantics (S2-C-3)

- Correlator runs inside the inventory observation lifecycle (`ItemCorrelationBridge`), independent of optional Toolbox windows.
- Only raw records with `accepted` or `duplicate_suppressed` are adapted and fed; rejected/oversize raw never appear in correlation id arrays.
- Correlation enqueue happens **after** referenced raw admits on the same stream; retry keeps frozen `recordId` + byte-identical payload (1 immediate + 1 Update).
- Boundaries: loading → `loading_boundary`; character/account/session/disable → `identity_flushed`; overflow → gap `item_correlation_overflow`; terminal enqueue fail → `item_correlation_enqueue_failed` (+ at most one unpaired cleanup / `item_correlation_unpaired_flush_failed`).
- Move destinations use CtoS / `Bag::index` bagIndex→bagKey mapping (`Bag::bag_id() == index+1`, not raw `Constants::Bag` ordinals); unsupported indexes stay unpaired. Stack/split matching uses destination quantity and after-item ids (no assumed stable itemId across split).
- Salvage StoC `start` archives packet `salvage_item_id` / `salvage_session_id` in detail. Observation `itemId` for pairing may use post-packet UI item only when pre/post UI proves an item-level change for this packet (appeared, or item id changed); frame-only change is not enough. Shared `modelId` between a pending request item and the packet item is supplementary evidence only and must not rewrite the pairing item id. Unchanged leftover UI / missing UI proof keeps the packet id and stays unpaired. A start with no pairable item id is still parked as an open salvage start (session id kept when present) so it blocks anonymous close of an older bound chain. Terminal cancel/success/done never adopt leftover UI item ids; anonymous close of a unique bound chain is blocked when another open salvage intent/start exists; `done` alone is never abort.
- Ground remove / gold / bare bag diffs never synthesize merchant or pickup intents.
- Salvage abort is proven only by `salvage_session_cancel` on a bound chain; `salvage_session_done` alone is not abort.
