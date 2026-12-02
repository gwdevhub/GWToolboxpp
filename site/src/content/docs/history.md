---
title: "Version History"
description: "Release changelog for GWToolbox++, listing new features, fixes and minor changes across every published version."
section: meta
---

Previous releases are available on Github as dll files. There is no support for older releases. If you are looking for
the latest version, go to the [Home Page](./) instead.

## Version 8.35
* [Developers] GWCA headers: `GW::Map::SightIntersect()` asks the client whether the map's sight data blocks the segment between two points, and how far along it. It lives in the header for now and finds the client's function on first use.
* [Developers] GWCA headers: `UIPacket::kAgentOverheadNumber` names `type` (was `h0004`), `color` (was `style`), `text_style` (was `h0010`) and `skill_id` (was `h0018`); `kAgentSkillStartedCast::h000c` is `activation`, `kLoadMapContext::h0014` is the float `spawn_facing`, `kVendorWindow::unk` is `owner_agent_id` and `kInventorySlotUpdated::unk` is `inventory_id`. `kItemUpdated` is now the item's id alone: the client sends nothing else with that message. `Constants::ErrorTextID` names twenty-three texts the server sends alone as a chat message ("Invalid attack target", "Not enough energy", "Inventory is full" and the like); the chat filter reads them in place of bare numbers.
* [Developers] GWCA headers: the unknown fields of the StoC packets are named: `AgentAdd`, `AgentSetPlayer`, `AgentProjectileLaunched`, the item packets' dye tint, `DisplayCape`, `PlayerJoinInstance`, `MercenaryHeroInfo`, `WindowItemsEnd`, `ItemStreamEnd`, `TransactionDone`, `ManipulateMapObject2`, `CharacterAddGold`, `CharacterRemoveGold`, `ItemGeneral`, `InstanceLoadStart` and `UpdateGuildInfo`; `AgentUnk2` is renamed `NpcUpdateWeapons`. Packets are laid out as the client decodes them: `MercenaryHeroInfo::name` is 32 characters, `InstanceLoadFile` (`spawn_plane` is a dword, then `spawn_facing`, `h0014`, `server_time` at +0x1C), `CreateMissionProgress` and `UpdateMissionProgress` (`id` is a dword, `unk3` and `unk1` are gone, a dword follows `color`), `PartyLock` (`locked`, `unk2`, `message[122]`), `TitleInfo` (`props`, `current_title_tier_index`, a new `next_title_tier_index` before `next_rank_minimum_value`, `first_title_tier_index`), `MapLoaded` holds `team_token`, `CompassEvent` sixteen points and `PartyHenchmanAdd::name_enc` twenty characters. `GuildGeneral` names its fields as `UpdateGuildInfo` does: `faction`, `rank` and the cape's fields move, `allegiance` and `unk1` to `unk5` are gone. `GAME_SMSG_VANQUISH_PROGRESS` is now 252, the message `VanquishProgress` describes (250 is `GAME_SMSG_VANQUISHED_AREAS`), and `ErrorMessage` belongs to `GAME_SMSG_INSTANCE_CANT_ENTER`. `Opcodes.h` names seventy-five more server messages, and `StoC.h` gains structs for twenty-two of the most frequent ones (`AgentMovementTick`, `AgentMoveToPoint`, `AgentUpdateDestination`, `AgentStopMoving`, `AgentUpdateSpeed`, `AgentUpdateRotation`, `AgentInitialState`, `AgentMorale`, `AgentAttackInterval`, `AgentProjectileLanded`, `SkillActivated`, `SkillInterrupted`, `QuestDescription`, `QuestGeneralInfo`, `QuestUpdateMarker` and others). Code that read `unk3` and the like needs the new names.
* [Developers] GWCA headers: `MapContext`'s chunk slots are named and typed (`MapLocationsContext`, `MapSightContext`, `MapCollisionContext`, `MapCubeMapContext`, `MapOccludersContext`, `MapShoreContext`, `MapSoundContext`, `MapVisDataContext`; `terrain` is a `TerrainTexContext`, which names the height field's head), `spawns1` to `3` have row structs, and `h0014`, `h005C`, `h00B0`, `h00D8`, `h00E4`, `h00F0` to `h0104` and `h010C` to `h0118` are named (`param_flags`, `map_guid`, `snapshot_camera`, `update_count`, `in_cinematic`, `display_mode`, the overlays, `render_models`). Code that cast `terrain`, `sight` and the like from `void*` with `static_cast` needs `reinterpret_cast` or the typed fields. `MapStaticData` starts with its vtable and the map's guid (`trapezoidCount` was the guid's last dword), `PathContext::allocatedPathNodes` is an `Array` and takes `h005C` as its growth, and `PathEngineContext::vtable` and `user_data` are renamed `engine` and `error_handler`. `PropModelInfo::h0000` is its `vtable`, `MapProp::h0000` starts with `color_index` and `h0074` is split into `flags` and `h0078`. `WorldMapContext` names `zoomable`, `center`, `view_size` (was `h0030`, `h0034`), `viewport_valid`, `map_rect` (was `h004c[3]` to `[6]`), `mouse_down_pos` (was `h000c`, `h0010`) and `last_mouse_pos` (was `h0068`, `h006c`). `MissionMapContext::h0020` and `h003c` are renamed `layers` and `viewport` and it names `dragging` and `model`; a layer starts with its vtable and the viewport, and the viewport names its `frame_id`, `map_rect`, `continent` and `area_rect` (was `unk3`).
* [Developers] GWCA headers: `HeroInfo` names its skill count, skills and flags and types its armor pieces as `CompositeModel` and `CompositeDye`: its `chestpiece_dye_tint` and `chestpiece_model_file_id` were swapped, as were the four other pairs, and are now `chestpiece.model_file_id` and `chestpiece.dye_tint`. `HeroFlag::h0018` is `flag_plane`, `HeroConstData::h0004` is `unlock_cost`, `HenchmanPartyMember::h0004[10]` is `name`, `Player::h0004[2]` is `model_file_id` and `skin_file_id` and `Player` names its visual adjustment and level, and `Title::h0028` is `tooltip_desc`. `SkillbarCast` is 8 bytes (`copy`, `skill_id` as a word at +2, `count`; it was declared with 12), `Skillbar::h00B8` is `prioritized_slot`, and `Skill::h0050[4]` is `animation_code` and `animation_code_alt`. `MissionMapIcon::h000C` is `plane` and `h0024` is `name` (a `wchar_t*`), and `Quest` gains `HasDescription()` (bit 0x1 of `log_state`). `Camera::h00D8` is `controller`, `h00DC` and `h00E0` are `turn_rate`, `h00E4` is `faded_agent_id` and `h00E8` is `faded_agent_opacity`, and `camera_mode` 7 is the observer's camera.
* [Developers] GWCA headers: the agent structs are mapped further. `Agent` names `model_handle`, `opacity`, `target_opacity`, `scale`, `selection_overlay`, `move_z`, `forward_z` and `up`; `AgentItem::h00CC` is `appear_effect_handle` and `AgentGadget` names `gadget_flags`. `AgentLiving::animation_type` and `animation_speed` are renamed `animation_scale` and `animation_length` and `next_queued_agent_effect` becomes `effect_queue`; `AgentLiving` names `animation_table`, `transmog_animation_table`, `transmog_equip`, `guild_id` (was `h010C`), the energy and health caps (`energy_cap`, `energy_cap_regen`, `hp_cap`, `hp_cap_regen`, also in `AgentCharData`), `fade`, the health bar's handles, `speech_sound_handle`, `shadow_handle` and `sounds`, and `h0194[32]` is split. `AgentLiving::weapon_item_type` moves to +0x1BB and `offhand_item_type` to +0x1BC (each was one byte further), `h01BA` becomes the byte `weapon_stance`, and `weapon_type` is a `uint8_t` followed by `h01B7`. `GetIsKnockedDown()`, `GetIsMoving()` and `GetIsCasting()` test the model state's bits instead of whole values, so they hold while other bits are set, and `GetIsSitting()` tests bit 0x2000 of `effects`. `AgentAnimation` names nineteen values of `AgentLiving::animation`, and `Constants::TeamToken` the three team tokens the client compares an agent's with. `AgentCharData` names its fields as `AgentLiving` does (its `level` is one byte, followed by the team id), and `AgentInfo` types its armor pieces as `CompositeModel` and `CompositeDye` and names its level and visual adjustment. `NPCEquipment` loses `left_hand_ptr`, `right_hand_ptr`, `shield_ptr` (now `link_model_handles[4]`, model handles) and `weapon_item_type`, `weapon_item_id`, `offhand_item_type`, `offhand_item_id` (they lay inside `costume_pieces[9]` and the two `links`); `h000C` is `links_to_update`, and `PlayerEquipment` names `appearance`, `create_flags`, `profession`, `resolution`, `race` and `sex`. `VisibleEffect::unk` is `link_type` (the struct is 0x1C bytes, with its link), and `MapAgent` names its energy cap pool and `health_timestamp`. `AgentMovement` starts with its `vtable`, its `agent_id` moves to its real offset, and it names `agent_type`, `world`, `rotation_stop_time`, `detours`, `segment_start`, `direction` and the fields of its path. `AgentEffect` names its two links and is 0x34 bytes long, and `AgentEffectType` names the identified types (`Status` and `Status2` become `InitialEffects` and `UpdateEffects`).
* [Developers] GWCA headers: `Item.h` gains `CompositeModel` and `CompositeDye`, the armor pieces of an agent's and a hero's look. `Item::h0040[2]` is `local_flags` and `market_cost`, `Inventory::h0088[2]` is `h0088` (a pointer) and `flags`, `PvPItemInfo::unk[9]` is `file_id`, `name_id`, `item_type`, `h000C`, `h0010`, `campaign_id`, `interaction`, `mod_struct_size` and `mod_struct`, and `PvPItemUpgradeInfo::h0018` is `sort_order`. `ItemContext`'s unknown fields are mapped: `item_owners` (the reserved drops, as `ItemOwner`), `bag_pool`, `free_bag_slots`, `books`, `files` (as `ItemFile`) with `file_pool`, `manifest_file_ids`, `items_awaiting_files`, `item_pool` and `pending_market_rows`; the three pools are `ObjectPool`.
* [Developers] GWCA headers: `WorldContext` is mapped further: `characters`, `mission_infoboxes`, `client_flags`, `requested_file_ids`, `animation_notices`, `observer` (an `ObserverTable`), `player_name_override`, `last_stop_point`, `score_history`, `skill_adrenaline_updates` and `sound_handles` replace `h04EC`, `h053C`, `h0644`, `h0688[1]`, `h0694`, `h06CC` to `h06E0` and `h0730`; `h0640`'s first dword is `damage_skill_id` and `h0518` is an array of `uint32_t`. `cartographed_areas` is an array of `uint32_t` and `h05B4` becomes `cartographed_width` and `cartographed_height`. The `accumMapInit` fields are renamed after the client's own (`accumMapInitOffset` moved to +0x58). `PlayerControlledCharacter` names its timer, equipped item ids, movement, rotation and path fields and is 0x130 bytes long, and `PartyAlly::unk` is `team`.
* [Developers] GWCA headers: `AgentContext` names the agent definitions (`agent_defs`), the notify queue (`notify_queue_index`, `notify_queues`, with `AgentNotify`), the update queue and each world's timer queue (`server_timers`, `instance_timers`, holding `AgentTimer`s); `AgentSummaryInfo::h0000` and `h0004` are `notify_time` and `notify_callback`, and `agent_array1` is typed as `agent_movement` is. `TeamInfo` is the whole 0x60-byte record (`flags`, `account_info`, `guild_info`, its hash link), `CharContext` names `team_count`, `teams`, `teams_by_team` (was `unk_player_agent_thing`), `config_options` (three hash tables; `h00EC` was not an array but part of the third) and `server_time_offset`, and documents the bits of `player_flags`; `ObservablePlayer` is removed. `GameContext::h0000`, `h0004` and `h0024` are `random`, `time` and `msg`, `PartyContext::h0004` is `battles` (of `PartyBattle`) and `h0050` is `party_building`, `TradeContext::h0004` is `pending_request`, `pending_value` and `pending_quantity`, `GadgetInfo` names `model_file_id`, `flags` and `scale`, and `Cinematic` is mapped (`script`, null unless a cinematic is playing, and `script_data`), with `CinematicScript` for the playing script.
* [New] Agent Appearance: gadget rules can require the gadget to be targettable or not, and the locked chest defaults match the chest's encoded name with it. The "Gadget (Locked chest)" and "Gadget (Other)" agent types are replaced by this; saved rules that used them are converted on load.
* [New] Agent Appearance: border thickness has its own checkbox, so a rule can set it to zero and remove the border.
* [Minor] Agent Appearance: dead, quest and boss state, combat, weapon, target state and maps start at "Any" and are listed first. Dead, quest and boss state are single choices instead of multi-selects.
* [New] Agent Appearance: rules can match an encoded name, typed as the info window shows it (for example `0x815 0xAE2`). The five spirit defaults now match on encoded name instead of model ID.
* [Fix] Agent Appearance: rules carried over from 8.34 keep their colours, map and size after updating, instead of falling back to white.
* [Perf] The price checker, the update check and wiki lookups keep their answers on disk for a while and ask the server only whether they changed, so repeated fetches download less.
* [Developers] The bootstrap writes CLion's CMake profile state itself, so CLion lists the build presets for a fresh checkout without the first-open wizard.
* [New] Linux: the launcher now runs natively as `GWToolbox.AppImage`, which can inject Toolbox into a Guild Wars client already running in Wine. The [Linux Install Guide](/docs/linux/) is rewritten around it, and the site's download buttons offer the AppImage to Linux visitors.
* [New] Agent Appearance: rules can draw up to five marker layers, so a range circle or aura can sit alongside an agent's normal marker. Border thickness is now set per rule.
* [New] Minimap: custom lines, markers, polygons and range circles can be reordered by dragging one row's up/down arrow onto another row.
* [New] Camera Settings: added a "Camera speed multiplier" (0.5x to 5x) that scales how fast the camera turns when you hold right-click.
* [New] Item info window: shows the item's dye slots and dye tint, so dye colours can be checked against the game.
* [New] Missing item and skill images are now downloaded in the background from ArenaNet when your local `Gw.dat` does not have them, so images fill in without running `-image`. Toolbox still reads images from `Gw.dat`; the `-image` option remains for a full download.
* [Fix] Item icons are tinted with Guild Wars' own dye routine, so drops, Pcons, the Armory and inventory windows show the same colours as the game, including dye tint.
* [Fix] Wiki item icons now load for pages whose markup puts `src` before `alt`, which were previously missed.
* [Fix] Wiki: Game_link pages open their article again, as the wiki had started rejecting the redirect with a 403.
* [Fix] Pcons: the War Supplies icon now shows the correct model.
* [Fix] Text to Speech requests and other HTTPS and websocket connections that ignore certificate errors now use Windows' Schannel TLS stack, fixing failures under Wine where TTS requests failed with a bare "error code: 0". HTTP error responses from TTS are logged with a description.
* [Fix] Text to Speech: the settings window no longer crashes Guild Wars when the voice log has entries.
* [Fix] Fixed a crash when drawing some settings sections.
* [Fix] Title Tracker: fixed a use-after-free that could be hit when titles were sorted after Toolbox shut down.
* [Fix] Launcher: `/localdll` lists the DLL beside the exe, `/quiet` opens the launcher window to show a failed injection or missing game instead of exiting silently, and a saved DLL path is kept when that DLL is temporarily missing.
* [Minor] Launcher: removed the `/uninstall`, `/reinstall`, `/noupdate`, `/noinstall` and `/noexecheck` flags, so scripts that use them need updating. `/install`, `/quiet` and `/localdll` remain. See [Launch Options](/docs/launch_options/).
* [Minor] Launcher windows (character picker, settings and updates) are now drawn as web pages, using WebView2 on Windows.
* [Perf] Agent Appearance: friend, guild and party relation lookups are now recalculated only when those lists change, rather than on every agent update.
* [Developers] Toolbox is now built only with llvm-mingw, on Windows and Linux. The MSVC, clang-cl and xwin builds were removed; run `bootstrap.sh` or `bootstrap.bat`, then `scripts/build.py` (see `bootstrap/README.md`).
* [Fix] Target Info window shows skills, armor ratings, items dropped and notes again; the Guild Wars Wiki had changed its page layout, so only the infobox was being read.
* [Developers] Plugins now talk to Toolbox only through a plain C interface (`GWToolboxdll/PluginApi.h`), so a plugin built with MSVC, clang or GCC works with any Toolbox build. Existing plugin dlls will not load until they are rebuilt against the new plugin SDK; plugin source code does not need changing.
* [New] Download Speed module: uses the maximum supported 32 KiB chunk size for `Gw.dat` downloads instead of adapting to smaller chunks. Enabled by default; can be disabled in the module list.
* [New] Added `/version` to write the Guild Wars build, Toolbox version, operating system and processor architecture to Global chat as one multiline entry for support screenshots. Flags ARM64 CPU emulation and includes Wine version and host OS details when available.
* [New] Item Tooltip: added an optional "Show account inventory in item tooltip" setting to show matching item quantities recorded by Account Inventory, including storage totals and per-character quantities. Disabled by default.

## Version 8.34
* [Fix] Loot Beacons now detect drops already on the ground when Toolbox starts or a map finishes loading. Custom rarity-filtered beacons also render as soon as an item matches, without waiting for its name to decode.
* [Fix] Objective Timer: collapsed past runs are visible again in the run history window.
* [Perf] Loot Beacons now update when item agents appear or disappear instead of repeatedly scanning every agent. Custom name rules are applied once the item's name has decoded.
* [New] Loot Beacons: custom item beacon rules can now require a specific rarity, so you can beacon a named item only when it is, for example, Purple or Gold. New rules accept any rarity by default; their colour is also optional, with transparent using the item's normal name-tag colour.
* [New] Pcons: Heroes' Trifecta and Empowering Feast can now be automatically used. Each is used when any of its constituent effects is absent or about to expire.
* [New] Pcons can now be automatically disabled when a cinematic starts.
* [Fix] Minimap: pings now use Guild Wars' own graphics and stay correctly aligned when the minimap is rotated. The inner ping indicator clamps to the minimap edge when its location is out of view, and the **Player Pings** setting controls their opacity with a less-obtrusive default.
* [Fix] Minimap: game-generated pings now follow the compass's limit of eight at a time, so effects such as Stalker's Ration no longer flood the minimap in crowded areas.
* [New] Armory: search armor and weapon previews by name.
* [New] Hero Builds: the hero selector now shows profession icons, can optionally group heroes by profession, and shows each mercenary hero's in-game name while you are in an outpost.
* [Fix] Hero Builds now applies saved disabled skill states at a controlled rate, so loading teams with more than 16 disabled hero skills no longer leaves later skills enabled.
* [Fix] Effects Monitor now tracks Shadowsong, Dissonance, Wanderlust, Anguish, Gaze of Fury and Vampirism after you summon them. These spirit timers also highlight their matching skill and appear in the Skillbar widget's effect monitor. Timers use each spirit's actual lifespan, including Shadowsong's fixed 30 seconds and Vampirism's Sunspear-rank scaling.
* [Fix] Cartographer now detects the Bird's Eye View effect automatically and adjusts its reveal range while the effect is active, replacing the manual Bird's Eye Compass setting.
* [Fix] Cartographer now uses the current map's pathing data after transitions between missions and outposts, and no longer periodically rebuilds continent-wide fog while the mission map is open.
* [Fix] Cartographer now recognises reachable spots on the edge of walkable terrain, so it no longer marks the fog squares they can uncover as impossible to explore.
* [Fix] Automatic title selection (`/title` and the Reapply Title hotkey) now uses Lightbringer instead of Sunspear in Turai's Procession, Jennur's Horde, Nundu Bay, Dzagonur Bastion, Yatendi Canyons, Vehtendi Valley, Forum Highlands and The Mirror of Lyss, where Margonites make Lightbringer the useful title.
* [Fix] Fixed a crash while replacing the fallback font during Toolbox startup.
* [Fix] Audio Settings no longer crashes Guild Wars when an audio handle has already been released.
* [Fix] Game Settings: in-game name tag colour overrides can now be disabled so the colours configured in Guild Wars are used instead. The overrides are off by default.
* [Fix] Minimap: fixed a crash when reordering, adding or deleting custom markers or polygons, most likely to happen when clicking the controls rapidly.
* [Minor] Mouse Settings: disabled the "Enable cursor fix" camera-glitch workaround because an August 2026 Guild Wars update changed lookaround speed. Cursor-size scaling remains available.
* [Minor] Breakout buttons are now available only for modules with an icon, preventing ambiguous text-only buttons.
* [Minor] Game Settings: removed the option to hide the game's minimise, restore and close buttons in borderless and fullscreen modes. Guild Wars now controls these buttons; the Toolbox override could cause the close button to reappear and crash the game when clicked.

## Version 8.33
* [New] Cartographer widget: helps you finish the Cartographer titles. It shades the parts of the world map you still have to uncover, and — using the game's own cartography rules — marks the exact squares you need to *stand in* to clear them, rather than just the fog itself. Reachability is derived from real pathing (travel portals count as walls, so it won't suggest a square you can only reach by zoning), the whole continent is shown rather than just your current map, and hovering a fog patch names the map you have to travel to in order to uncover it. Squares you can get close to but still can't uncover are drawn in grey.
* [New] Armory: 830 additional weapon models, found by scanning `Gw.dat`, are now available to preview. **NOTE: There are loads of unnamed weapons/items now - not all of them are actually weapons, and might be in the wrong place, but I've left them in so the community can help label them/filter them for us**
* [New] Splash Screen module: replaces the Guild Wars startup splash artwork with an image of your own.
* [New] Game Settings: separate name colours for Friends, Guild Members and Other Players (In My Party), on top of the existing name colouring.
* [New] Toolbox is no longer disabled in guild halls. It remains disabled in PvP maps.
* [New] World map: elite skill capture icons can now have profession-coloured borders, using the profession colours configured in Minimap settings. The option is enabled by default, and the icon tooltip also shows the profession icon.
* [Minor] Nicholas item counts are now the total needed for all 5 trades everywhere, instead of Nicholas the Traveler showing the total while Nicholas Sandford showed the amount for a single trade. Sandford item tooltips now read "collects 25 of these" rather than 5, and the Daily Quests window counters for both Nicholases count towards a full set of gifts (and turn green once you have it).
* [New] Loot Beacons: beacon drops by name. Add your own list of text/colour pairs — any drop whose name contains the text gets a beacon in that colour, whatever its rarity or trader value, so things like scrolls, dyes or a specific green can be picked out at a glance. Name rules are checked before the value and rarity rules, and the first matching rule wins.
* [Fix] `/dialog` (including `/dialog take` and `/dialog 0`) works again. A Guild Wars update stopped Toolbox from noticing when a conversation window closed, so the command still believed you were talking to the previous NPC: it would no longer start a conversation with your current target, and queued steps — such as taking a quest and then accepting its reward — stalled for a few seconds and were dropped instead of being sent. Conversations that the game ends part-way through a sequence are also reopened again.
* [Fix] Minimap: Custom Agents size edits now apply to other party members/players — previously the per-allegiance sizes (Ally, Neutral, Ally (NPC), Ally (Spirit/Pet), Ally (Minion)) set in the Custom Agents list had no effect on players, who always fell through to a legacy field that could no longer be changed from the UI.
* [Fix] Loot Beacons: each beacon now always matches the colour of the item's name tag, and the per-rarity colour pickers have been removed — the rarity colours were also realigned to the game's own item palette so beacons read the same as the drop text.
* [Fix] Salvage: items the game has no salvage formula for — such as Stalker's Ration and other bundle-style items — are no longer treated as salvageable, so "Salvage All" stops queueing them up. Previously only one hard-coded formula was excluded, which let these items through: the kit would pause on them and then report a salvage failure for that slot.
* [Fix] Title Tracker: the old, no-longer-obtainable versions of the Treasure Hunter and Wisdom title tracks (and the pre-hard-mode Skill Hunter) no longer appear in the widget's title list or the `/title` command.
* [Fix] Trader window: the per-order "Whisper" buttons no longer share a click target when order descriptions are blank, so whispering a specific seller works reliably.
* [Fix] Price Checker: rune and insignia tooltips while in pre-searing now show pre-searing prices, sourced from presearing.com's community price sheet, instead of the unrelated post-searing Kamadan Trading Post price for the same item.
* [Minor] Bonds: the refrain checkboxes in the bond monitor's settings (Heroic, Burning, Mending, Bladeturn, Hasty and Aggressive Refrain) now have a help tooltip explaining that refrains can only be shown on yourself and your own heroes — Guild Wars doesn't tell your client about refrains you maintain on other players, so they can't be displayed.
* [Minor] Filters you type by hand now accept a regular expression anywhere: wrap the line in slashes, e.g. `/(wtb|wts).*ecto/`. This works in the chat filter's keyword and author lists, trade and party-search alert keywords, the trade window's search box and the new loot beacon name rules; flags go after the closing slash, and matching is case-insensitive unless you add `I` — the chat filter's dedicated regex list keeps its existing case-sensitive default. Filters written as plain text behave exactly as before.
* [Fix] Quest paths: the leading segment of the path is now re-anchored to your position every frame, and recalculating a quest or marker path no longer routes you back through a waypoint you already passed.
* [Fix] In-world overlays (quest paths, rings, beacons) are lifted slightly off the ground, so they no longer flicker against the terrain they are draped on.
* [Fix] Mission map: "Draw all minimap lines" no longer overrides the individual Toolbox line toggles.
* [Fix] Mouse fix: a bitmap was leaked on every cursor change, which could eventually degrade or break cursor rendering. A workaround for the symptom has also been added to [Troubleshooting](/docs/troubleshooting/).
* [Fix] Game Settings: "Remember my online status" is honoured again, and the legacy Enter Mission button is restored when the party leader changes.
* [Fix] Completion window: map-specific checks now resolve the map info for the map being asked about instead of the map you are standing in, and title progress can be checked against your primary profession only.
* [Fix] Text to Speech: the API key field is wide enough to see what you pasted, and both the key and user id accept longer values without being truncated.
* [Fix] Crash handler: C runtime failures are now routed through the crash handler, and dumps triggered by Guild Wars itself record the real exception code instead of a placeholder. Additional safety checks were added around `/rr`, quest removal, the party window and in-game-thread ImGui access, from reported crash dumps.
* [Perf] Large in-world overlays are substantially cheaper: navmesh point location is indexed instead of scanned, and path re-anchoring is throttled.
* [Perf] The Objective Timer no longer saves and restores the full Direct3D state every frame while idle, which was a significant framerate cost in dungeons and missions.
* [Perf] The Friend List, the Settings window's section lists, ImGui's window clamping and a number of hot container lookups no longer redo their work every frame.
* [Minor] Weather: automatic weather is now off by default (the module is still available and can be enabled), and climate chances are shown as percentages.
* [Minor] Settings search: only settings the Settings window actually draws are offered, and the pet/hero auto-flag entry's search label matches its checkbox.
* [Minor] Alcohol widget: recognises Juniberry Gin, Vabbian Wine and Zehtuka's Jug, and no longer counts Battle Isle Iced Tea as alcohol.
* [Minor] Launcher: the Linux guide URL in the error dialog is clickable, the Defender failure dialog has a "don't ask again" checkbox, and the star request dialog has an "I've already starred" option.
* [Minor] The [Flag Hero hotkey](/docs/hotkeys/#flag-hero) is properly documented: its Degree/Distance/Hero fields, the fact that the angle is measured from the line between you and your target when you have one (and from your facing direction otherwise), that pressing the hotkey again unflags, and how to build hero formations out of a handful of them.

## Version 8.32
* [Perf] In-world overlays that drape on the ground — quest paths, Skill Range Rings, Loot Beacons, Danger Rings and Weather — now read the terrain height straight from the game's heightfield instead of asking the game to recalculate it once per vertex every frame. Large overlays that used to drag the framerate down are now a fraction of the cost.
* [Fix] Skill Range Rings: fixed severe FPS drops while hovering a skill. The rings were re-projected onto the terrain every frame; the draped geometry is now cached and only recomputed when you or your target moves, so inspecting a skill's range no longer tanks the framerate.
* [Fix] Guild Wars no longer crashes when you exit the game with Toolbox loaded.
* [Fix] Quest paths (both custom markers and quest markers) no longer sometimes fail to appear after changing maps — previously this could require a Toolbox restart to recover.
* [Fix] World map: quest markers and other icons no longer show up as blank white squares when Toolbox is injected before Guild Wars has finished opening its data file.
* [Fix] Account Inventory: reduced the delay when loading into the game with the module enabled. Item icons are now loaded from `Gw.dat` on demand as they are displayed, rather than decoding an icon for every stored item on every map load — which flooded Toolbox's texture-loading threads and stalled load-in.
* [Fix] Domain of Anguish: quest pathing now rebuilds its navigation mesh when moving between the outpost and the explorable area, so paths are correct in both.
* [Fix] In-world overlays now draw correctly beneath the in-game interface.
* [Fix] Fixed a crash and cloth/hair physics glitches that could occur when a rotating 3D character model was on screen (such as the hero or character-select panel) with in-world overlays enabled.
* [Fix] Mission map: overlays no longer lag behind the map while you drag it.
* [Fix] Objective Timer: added the Forsaken Tunnels dungeon, fixed the Cathedral of Flames level list, and corrected dungeon level numbering (levels now count from 1 instead of 0).
* [Fix] Added extra safety checks to prevent occasional crashes across the enemy, party statistics and target info windows and in skill handling.
* [Minor] Weather: Sandstorm now only appears automatically in true desert climates (Crystal Desert, Desolation, Istan) instead of all arid regions, and is disabled by default like Fog since it heavily obscures vision.
* [Minor] Pathfinding settings are now found by the settings window's search box.
* [Minor] Launcher: warns when Guild Wars is running under ARM/CPU emulation (e.g. an Apple Silicon or ARM Windows machine), which is unsupported and known to crash texture-pack hooking.
* [Minor] Launcher: the update changelog now shows line breaks correctly instead of stray box characters.
* [Minor] Save and open file dialogs now pre-fill the suggested file name.

## Version 8.31
* [New] Danger Rings: draws enemy ground AoE effects (Meteor Shower, Maelstrom, traps, and more) as rings on the ground in the 3D game world — depth-tested against the terrain and drawn under the interface. Ring thickness, fill/rim opacity and whether rings are hidden behind terrain are configurable.
* [New] Loot Beacons: marks dropped loot worth grabbing with a pillar of light in the game world, selectable by item rarity (white/blue/purple/gold/green) and/or trader value, with an option to also beacon items reserved for other party members.
* [New] Skill Range Rings: hover any skill (skillbar, skills window, template previews) to see its ranges drawn on the ground — cast/use range around you, the AoE radius around your target or yourself, earshot for shouts and chants, and spirit/constant-effect range.
* [New] When an item icon isn't present in your local `Gw.dat` — common on the Steam release, which downloads game data on demand — the Armory now shows a warning and explains the fix: launch Guild Wars once with the `-image` command line option to download all game data. A new [Troubleshooting](/docs/troubleshooting/#missing-images-in-toolbox) section walks through the setup for Steam and standalone installs.
* [New] Mission Map: minimap overlays can now be drawn directly on the in-game mission map frame — toggle "Show minimap on mission map" in Mission Map settings, then individually enable agents, range rings, pings, AoE effects, background, terrain pmap and symbols. All layers default off.
* [New] Mission Map: new "Show walkable terrain" overlay shades walkable vs non-walkable terrain on the mission map, independent of the vanquish overlay, with configurable fill and border colours.
* [New] Quest paths can now be drawn on the 3D game terrain — draped along the ground at correct heights including bridges and steps — in addition to the minimap and world map. Quest paths are also drawn on the in-game mission map by default. Both are configurable in Quest module settings.
* [New] Armory: right-clicking any armor or weapon piece now opens a context menu with "Copy chat command" (copies the `/armory` command with current dye slots to clipboard) and "Guild Wars Wiki" to look up the piece.
* [New] Minimap: added "Show props on minimap" option in minimap settings to display map objects (barrels, containers, environment props) as dots on the minimap.
* [New] Game Settings: added options to disable the camera's built-in mouse-movement smoothing and controller-movement smoothing independently, for snappier camera response.
* [New] Game Settings: added option to suppress the sparkle/glow particle effect that plays on newly dropped items.
* [New] Game Settings: added options to block the full-screen popup shown when completing a vanquish and when opening a dungeon chest.
* [New] Audio Settings: added "Blocked In-Game Sounds" section to permanently mute specific audio files from playing in-game; an optional "In-Game Sound Log" records every sound as it plays so you can identify files to block.
* [New] Launcher: the character-selection window now checks for exe and dll updates in the background and shows status inline with an Update button, so updates can be applied without closing the dialog.
* [Fix] Fixed occasional crashing.
* [Fix] Fixed layout bugs with the party window position module.
* [Fix] Camera unlock: fixed a vanilla Guild Wars hang when dying while in first-person camera mode (camera unlock active) and then resurrecting — a NaN camera pitch left by the death-orbit transition caused the game's terrain ray-march to loop forever, hanging the render thread until you died again.
* [Minor] Launcher: Windows Defender exclusion prompt now includes a "don't ask again for this version" option, suppressing repeat nags on the same build.
* [Minor] Launcher: the launch window now uses per-monitor DPI awareness for correct layout on HiDPI and 4K displays.

## Version 8.30
* [New] Item icons are now shown in the item's applied dye colour — including combined multi-dye colours — wherever Toolbox draws an item icon, such as the item info window and the Armory piece previews.
* [Fix] Item and skill icons now load directly from the game's `Gw.dat` file, so they keep working across Guild Wars updates that shift the game's memory (which broke the previous method).
* [Fix] Fixed a crash when opening a skill trainer — the merchant "hold Ctrl for a bulk quote" hint mistook the trainer window for a merchant window and read the wrong field.
* [Fix] Fixed a crash when using `/chest` or `/xunlai` to close the Xunlai storage window.
* [Fix] The hero command panel position-memory option added in 8.29 is temporarily disabled — it caused UI drawing glitches and could crash.
* [Fix] Launcher now verifies Windows Defender folder permissions before injecting, so a blocked injection is caught up front with a clear prompt instead of failing quietly.
* [Fix] Toolbox now resolves your Documents folder correctly when Windows Defender Controlled Folder Access is enabled, so settings and crash dumps save to the right place.

## Version 8.29
* **[New] Weather module: draws weather — rain, snow, ash, fog and overhead clouds — into the 3D game world, occluded by terrain and able to dim the scene with an overcast. Ships with presets (Heavy/Light Rain, Snow, Ashfall, Fog, Sandstorm, Blizzard) and lets you author your own. Optional automatic weather picks conditions from the climate of the region you're in; the new `/weather` and `/climate` chat commands control it.**
* [New] Skills: added an "Export HD skill icons as DDS" button to save high-resolution skill icons to image files.
* [New] Launcher: can now allow GWToolbox.exe and Guild Wars through Windows Defender Controlled Folder Access during install, so Toolbox can still write settings and crash dumps to your Documents folder when ransomware protection is on.
* [New] Chat: added `/dropitem <model_id> [quantity]` to drop inventory items matching a model id, stack by stack — drops up to the given quantity, or every matching stack when no quantity is given. Only works in an explorable area and skips equipped/customized items.
* [New] Hero command panel: you can now choose whether remembered panel positions track the party slot (new default) or follow a specific hero, via a radio in Party Settings.
* [New] Defender detection now extends to gMod and plugin load failures — if Windows Defender blocks one from loading, you get an exclusion prompt instead of a silent failure.
* [Fix] Launcher: the "Couldn't find character name RVA" error is no longer shown when anti-virus / Controlled Folder Access blocks Toolbox from reading the Guild Wars process. You now get a clear anti-virus message pointing at the real cause instead of being told to update the launcher.
* [Fix] Launcher: re-downloading GWToolbox.exe from the website now also updates the installed copy used by desktop shortcuts, so a stale exe is properly replaced.
* [Fix] Launcher: self-update now verifies the new GWToolbox.exe actually landed (and wasn't silently restored or quarantined by anti-virus) instead of re-prompting to update on every launch.
* [Fix] Health widget: the absolute HP readout now uses the agent's own max HP, so it shows a value immediately instead of "-" until a party member damages or heals the target.
* [Fix] Mission map: fixed a crash when the minimap overlay drew while the Minimap module was turned off; mission-map options that require the Minimap are now disabled (with a tooltip) while it's off.
* [Fix] Game Settings: the "hide window buttons" option now applies in every non-windowed mode, not only borderless and fullscreen.
* [Fix] Settings migration: custom minimap agent colours and your friend list now carry across correctly when upgrading from the old `.ini` settings.
* [Minor] World map: shows a "Calculating path…" indicator while a cross-map route is still being calculated.
* [Minor] Release builds are now code-signed, which should reduce false antivirus warnings over the long run.
* [Minor] Launcher dialogs now show the launcher version in their title bar.
* [Minor] Crash-file write failures now report the actual cause (missing folder, full disk, permissions) instead of only a raw error code.
* [Minor] Plugins: plugin-load error messages now display non-ASCII (e.g. Korean) file paths correctly.
* [Minor] Docs site: headings now have hover-to-copy permalink anchors.
* [Fix] Quest paths now follow raised ground correctly — bridges, monuments, steps and similar props — instead of cutting straight through them at floor height.
* [Fix] Navmesh overlay: fixed phantom walls drawn across flat, walkable seams where two map layers meet, and overlay edges now sit on the terrain (steps included) at their true height.
* [New] Navmesh overlay: added a "Terrain sample spacing" setting controlling how closely the overlay hugs the floor (lower = tighter detail).
* **[Perf] Quest pathing is much faster now — try turning "Path recalc distance" (Pathfinding settings) down for a near-instant quest path that keeps up as you move. New installs default to 5.**

## Version 8.28
* [New] Launcher: GWToolbox.exe now updates itself from GitHub (separately from the DLL) and offers to restart into the new version once the download finishes.
* [New] Launcher: failed injections are now diagnosed — you get a clear Windows Defender / anti-virus prompt (with the folder to exclude) instead of a generic crash, and Wine/Proton/Lutris details are reported when launching on Linux.
* [New] Toolbox now detects when anti-virus quarantines its components at load time and shows an exclusion prompt instead of crashing.
* [Fix] Fixed compatibility with the latest Guild Wars update.
* [Fix] Texture packs (gMod/uMod/Texmod) are no longer lost on restart when stored in the new JSON settings.
* [Minor] Docs site: the search box is now focused automatically when you open it, and the Linux page notes that non-Windows hosts are unsupported.

## Version 8.27
* [New] Chat: added a block list to hide messages from specific players by name (Chat Settings → "Hide any messages from these players").
* [New] Minimap: opened and closed locked chests now have separate colour and size settings.
* [New] Game Settings: added an option to hide the window buttons (minimise/restore/close) in borderless and fullscreen modes.
* [Fix] Multi-map pathing now routes to the nearest map break, and portal/pathing diagnostic messages no longer appear in chat.
* [Fix] Multi-map pathing no longer fails when the portal connection data isn't sitting next to the DLL — the data is now bundled inside Toolbox.
* [Fix] Party damage monitor no longer shows a "0" for members who haven't dealt damage or healing.

## Version 8.26
* [New] Multi-map pathfinding — quest paths now route across map boundaries. The path to a quest in another area is drawn on the world map and continues seamlessly once you zone in.
* [New] Added Backup module to archive and restore your Toolbox settings.
* [New] Added a feature to combine the floating damage/heal numbers that stack over an agent's head, to reduce on-screen noise (toggle in Game Settings).
* [New] World map: added campaign filter buttons above the profession buttons.
* [New] Minimap: added a setting to target gadgets (chests, levers, etc.) when clicking the minimap.
* [New] Minimap: hero flag circle colour and thickness are now customisable.
* [New] Minimap layers (markers and lines) now render on the in-game mission map frame.
* [New] Hero command panel positions are now remembered and restored on map load.
* [New] `/target` now supports `|` as an OR separator to match any of several search terms.
* [New] Added `/pref resolution` chat command.
* [Fix] Fixed compatibility with the latest Guild Wars update.
* [Fix] Fixed salvage confirmation not being auto-accepted after the recent gw update; salvage-all flows work again.
* [Fix] Fixed various quest pathing bugs — quest paths now recalculate when you change quest in the log, route to the destination map's marker when it points off the current map, and back off cleanly when a marker is unreachable instead of retrying every frame.
* [Fix] Custom quest markers are now plotted at their exact world-map position.
* [Fix] Fixed quest path corruption when routes were built concurrently.
* [Fix] Fixed slider-related `/pref` settings not working, e.g. `/volume`.
* [Fix] Fixed a bug preventing targeting of valid agents near an opened locked chest.
* [Fix] Fixed a bug preventing some module settings from showing in the Toolbox settings window.
* [Fix] Fixed some UI elements being drawn twice.
* [Fix] Texmod module no longer shows an error when no texmods are selected.
* [Fix] Fixed a crash/freeze and other bugs in chat command handling after the move to shared encoded-string pointers.
* [Minor] Settings files are now stored as `.json` in the `configs` folder. Existing `.ini` settings are migrated automatically; the migration path stays in place until 9.0.
* [Minor] `/pref` name matching is now more forgiving and gives a clearer error on an unknown name.
* [Minor] `/target` accumulates pending searches across hotkeys triggered in quick succession.
* [Minor] Performance improvements to pathfinding — skips redundant DAT re-reads, and bounds memory with an LRU cache and lazily-built visibility graphs.
* [Minor] Minimap custom-line buffer rebuilds are throttled to reduce CPU use.
* [Minor] Vanquish overlay map grid is now rebuilt on a worker thread to avoid frame hitches.
* [Minor] Hero Builds: the load button is disabled when the party is full and the hero isn't already in the party.
* [Minor] Added Tunnels of the Forsaken to the Objective Timer window.
* [Minor] Performance window can now stream per-second timings to a CSV file (opt-in).
* [Minor] Enforced a minimum interval between quote requests in the Materials window to avoid spamming the trader.
* [Minor] Added anonymous gwmarket purchase analytics when whispering a seller/buyer (see the Anonymous Analytics docs page for what is sent).

## Version 8.25
* [Minor] The texmod module now works with pre-loaded instances of gMod

## Version 8.24
* [Fix] Fixed an imgui bug causing some elements to be duplicated

## Version 8.23
* [Fix] Various bug fixes
* [New] Added texmod module to load texmods without needing to pre-launch umod/texmod/gmod

## Version 8.22
* [Fix] Fixed a crash when trying to bulk sell items

## Version 8.21
* [Fix] Fixed a crash when trying to custom sort party members

## Version 8.20
* [Fix] Fixes for gw 38618

## Version 8.19
* [Fix] Fixed hotkey groups not being saved/loaded correctly to ini.
* [Minor] Entire hotkey groups can now be triggered the same way normal hotkeys can, so you can activate more than one hotkey at a time.
* [Fix] Fixed hero panels popping up on map travel due to gw's async settings saving mechanism

## Version 8.18

* [New] Added `/tb save [profile]` and `/tb load [profile]` chat commands to save/load Toolbox settings to disk with optional profile names
* [New] Vanquish map overlay now detects and visualises unreachable areas (blocked gates, impassable terrain) using BFS pathfinding — distinct colours distinguish blocked vs reachable areas
* [New] Daily Quests window: added toggle to show pre-searing dailies while in post-searing (and vice versa, including Vanguard Quest and Nicholas Sandford)
* [New] Travel window: added option to show/hide the Zaishen daily quest buttons
* [New] Travel window: custom destination buttons — add, remove and reorder your own travel destinations directly from the Travel window settings
* [New] Travel window: improved nearest outpost algorithm using the full map adjacency graph via BFS for smarter outpost selection
* [New] Hero Builds window: added checkbox to filter builds to only show those matching your primary profession
* [New] Minimap: per-agent-type size controls for hostile, neutral, ally, ally NPC, ally NPC with quest marker, and ally spirit agents
* [New] Minimap: profession-based colour customisation for agents on the minimap
* [New] Game Settings: added option to prevent dervish avatar elites from changing your character's appearance
* [New] Title Tracker widget: hover tooltip now shows current rank number, next tier name and point requirement
* [New] Added `/resignlog pending` (or `/resignlog notresigned`) to filter the resign log to players who haven't resigned yet
* [New] Added settings cog button to Toolbox window title bars for quick access to that window's settings (can be disabled in Toolbox Settings)
* [New] Armory window: added many new weapon and offhand item model IDs (axes, bows, daggers, hammers, shields, scythes, focus items)
* [New] Added Bounty Kill Tracker widget — overlays a kill counter on active bounty effect icons, similar to the vanquish counter on the Hard Mode effect icon
* [New] Pcons window: optional enabled/disabled status indicator (green tick or red cross) shown in the collapsed window title bar
* [New] Hotkeys — Use Item: new "Use by Slot" mode to trigger the item in a specific bag/slot position, regardless of what item it is
* [New] `/transmo` NPC list is now fully user-configurable in settings — add your current target as a named entry, edit or remove existing entries, and reset to built-in defaults; also added `/transmo model NPC_ID MODEL_FILE_ID MODEL_FILE FLAGS [SCALE]` subcommand for direct model specification
* [New] Inventory Sorting: new `/sortinventory` and `/sortstorage` chat commands to sort character or storage inventory from chat; sorting now automatically deprioritises Nicholas The Traveller collectibles until the week they are needed
* [New] Notifications: added Team Chat as an option for toast notifications and window flash; new "Change window title on notification" option — the GW window title changes to show pending unread notifications when the game is minimised or running in the background
* [New] Effects Monitor widget: new option to track spirit effect timers for spirits you summon and display their remaining duration alongside your own effects
* [New] Item Drops: new "Always hide items for player" and "Always hide items for party" lists — items on these lists are always hidden from the drop overlay regardless of rarity or other filter settings
* [New] Added `/disableheroskill <hero_number> <slot_number> [0|1]` chat command to enable or disable a specific hero's skill slot from chat
* [New] Added `/custommarker <x> <y>` chat command to place a custom quest marker at exact world coordinates; `/custommarker clear` removes it
* [New] Account Inventory window: Ctrl+Click on an item to move it to your current inventory
* [Fix] Corrected model file IDs for dervish avatar forms in the Armory window
* [Fix] Fixed title tracker using a deprecated API for bounty title detection
* [Fix] Fixed auto-assigned quests overriding the player's manually chosen active quest
* [Fix] Improved reliability of character auto-selection on the character select screen
* [Fix] Trade window: messages from players on your ignore list are now filtered from trade chat
* [Fix] Chat Filter: "Target is immune to Spells" (Vow of Silence) is now correctly blocked when the "Invalid target" filter is enabled
* [Minor] Completion window now hides empty categories when "hide completed" filters are active
* [Minor] Custom quest markers are now correctly preserved across map loads
* [Minor] Added a hint that warns you when a hero is set to "Avoid Combat" while you are in Junundu (Desert Wurm) form

We've tackled over 80 issues for this release, so I've probably missed loads more. Let us know on discord or with a github issue if you have bugs.

And there will be bugs - sorry about that.

"Progress just means bad things happen faster." -- Terry

## Verion 8.17

* [Fix] Fixed disconnect on reroll when gw was started with -character arg
* [Fix] Fixed crashing on withdrawing/depositing gold, trading players and viewing/saving templates, equipping items
* [Fix] World map widget showing up again
* [Fix] Fixed font sizes not working properly with some widgets
* [Fix] Armory widget colours working properly
* [Fix] Fixed messed up fonts
* [Minor] Builds from gwtoolbox are also saved to the Guild Wars / Templates / Builds folder to be able to access them in-game without running tb
* [Minor] Added performance window to see in real time how shit our code is

## Verion 8.16

* [Fix] Working with 38511
* [Fix] Fixed bug preventing /useskill working for stances/shouts/pet attacks if you've got a skill queued.
* [Fix] Removed Wintersday LA from completion window
* [Fix] Fixed crash in hero builds window related to new heroes
* [Fix] Fixed bug preventing targetting message from being filtered when checked
* [Fix] Fixed bug hiding damage percent
* [Fix] TB remembers last login status on login screen again
* [Fix] Various other bug fixes and mem leak fixes
* [Minor] Added support for forsaken tunnels
* [Minor] Global font scale renders text better
* [Minor] Re-added reconnect qol fix
* [Minor] Improvements to vanquish widget improve FPS
* [Minor] Added Althea to hero list
* [New] Added Account Inventory window to track items across characters

## Version 8.15

* [Fix] Fixed various features not working since gw 38359 e.g. tick as toggle, /enter command
* [Fix] Fixed bug causing minimap clicks to read in the wrong place when the minimap isnt square
* [Fix] Fix hero names not showing up properly in hero builds
* [Fix] Fix quest markers not showing for all quests after zone change
* [Fix] Fix minimap cardinal behaviour on pan/zoom.
* [Fix] Fixed /addhenchman not working if henchmen are out of compass range
* [Fix] Marked targets on minimap now inherit the custom size/shape that was given
* [Fix] Fixed bug showing title tracks when the player doesn't have any progress on it in the hero window
* [Fix] Fixed crashing on machines with non ascii characters in the GWToolbox path
* [Fix] Fixed a freeze/deadlock issue related to TTS module
* [Fix] Fixed nearest outpost logic to use campaign; fixes issues when travelling to eotn from proph an vice versa
* [Fix] Revisited minimap key modifier code to fix bugs related to custom modifier keys
* [Fix] Keg of age is used correctly in pcons module
* [Fix] Fixed toolbox colouring rare items yellow
* [Minor] Added a few more dialog options to /dialog take
* [Minor] Reduced FPS hit when rendering minimap on-screen
* [Minor] Added some more NPCs to TTS module
* [Minor] Fixed bug preventing /useskill to be used as a toggle, and factored behavior to allow /useskill without args to print usage instead
* [New] Added vanquish monitor to mission map widget
* [New] Added favor widget to show current favor of the gods on-screen
* [New] Added option to show healing on the damage monitor widget
* [New] Added option to set colours for salvage, price checker, nicholas info
* [New] Added "/camera distance" command and settings to set max camera distance from your character
* [New] Added "/travel outpost" command to travel to the nearest unlocked outpost to wherever you are
* [New] Added feature to link toolbox windows or widgets to some GW in-game UI components when "Lock position" is unticked - helps to avoid toolbox ui position getting borked on window resize.

## Version 8.14

* [Fix] Working with 38219
* [Fix] Fixed bug causing a player's active quest to change on map load
* [Fix] Fixed bug preventing edited builds from pinging in chat
* [Fix] Fixed crash when deleting a teambuild
* [Fix] Fixed bug causing automatic screenshots being done on reroll
* [Minor] Adjusted ui for salvage info, and all rune trader and dye sale prices are shown instead of just some of them now
* [New] Added an option to clear the chat input when hiding the chat window
* [New] Added optional message under the name tag of a locked chest in-game to tell you how many lockpicks you have
* [New] Stops GW from grabbing controller input if the game isn't in focus
* [New] Added widget to track number of exploitable corpses in range
* [New] Added option to hide in-game store advertisement on char select screen
* [New] Added /addhenchman, /addhero and /leave chat commands
* [New] Added hotkey option to block later hotkeys when its triggered
* [New] Optimised storage sorting to take much less time
* [New] Added optional context menu button to search for an item on gwmarket

## Version 8.13
* [Fix] Fixed tolbox failing to inject for people without vcredist

## Version 8.12
* [Fix] Fixed toolbox for gw 38127
* [Fix] Fixed occasional incorrect path generation
* [Fix] Fixed minimap markers not loading unless toggled on and off
* [Minor] Adjusted spirit ranges to new patch
* [Minor] Added support for self-hosted Kokoro TTS

## Version 8.9
* [Fix] Fixed crash when trying to save a skillbar in-game whilst toolbox is running
* [Fix] Fixed issues with title display/use after gw update 38106
* [Fix] Fixed issue causing minimap to reset position on map load
* [Fix] Fixed title sort order not doing anything in the title widget
* [Fix] Tengu/imperial summoning stones now match their skill properly when the setting is enabled
* [Fix] Fixed bug preventing rerolling if you have an empty character slot in some situations
* [Fix] Fixed bug causing some NPC dialogue messages from being processed twice for TTS
* [Fix] Fixed some issues preventing quest markers for non-active quests from being displayed on world map when enabled
* [Fix] Fixed bug preventing the "salvage all" feature from working with a lesser kit on purple/gold items
* [Fix] Automatic screenshots now include the UI when taken; was previously emulating the shift+screenshot functionality
* [Minor] Changed ui for managing items that you want to hide from the merchant - you can't add via model id anymore, but you can add via item context menu instead.
* [New] Added item context menu option to prevent some items from being salvaged accidentally - you can remove these entries in inventory settings

## Version 8.8
* [Fix] Updated to work with GW 38092
* [Fix] Fixed more compass related display and flagging issues
* [Fix] Fixed occasional crash on shutdown and start related to minimap code
* [Fix] Fixed gwtoolbox settings not saving to disk when closing gw via close button in top right
* [Fix] Fixed repeated prompts to update toolbox caused by filesize rounding error
* [Fix] Fixed occasional delayed loading caused by networking issues
* [Fix] Fixed crash when trying to travel to nearest outpost and failing to find a suitable unlocked outpost
* [Minor] Only play TTS when GW is in focus
* [Minor] "Automatically cancel unyielding aura when re-casting" now also applies to heroes
* [Minor] Added elite skills on world map for GW Beyond, and lots of other community amends for the elite skill locations on the world map :)
* [New] Added options in game settings to automatically screenshot on vq/mission/title max
* [New] Added camera unlock module; re-introduces stuff like camera speed and vertical movement from previous version of tb, but in a separate module.

## Version 8.7
* [Fix] Fixed bug preventing gamepads from working as intended when toolbox is running (again)
* [Fix] Fixed crash when using the reroll feature in some situations
* [Fix] Fixed client freezing when toolbox is closed from the char select screen
* [Fix] Fixed a bug with pathing that caused paths to cut through impassable terrain
* [Fix] Fixed a bug causing the currently typed chat message to be cleared when a chat command is triggered by toolbox
* [Fix] Fixed some issues hiding/showing compass when the relevent minimap options are enabled
* [Fix] Fixed a bug preventing guild wars hotkeys like "logout" from working
* [Fix] Fixed issues flagging heroes using the toolbox minimap
* [Fix] Fixed crash when printing resign log for some players
* [Fix] Fixed bug preventing compass drawings from other players showing up on minimap
* [Fix] Fixed memory leak caused by the item drops feature
* [Fix] Fixed title tracker widget showing wrong counts for some titles
* [Fix] Fixed bug causing heroes to drop bundles when calling a target with toolbox
* [Minor] Added Frozen Soil to spirit effects
* [Minor] "Automatically cancel unyielding aura when re-casting" now also applies to heroes
* [Minor] Added elite skills on world map for GW Beyond, and lots of other community amends for the elite skill locations on the world map :)
* [New] Added free text-to-speech api https://tts.gwtoolbox.com - allows the Text-to-speech module to be used for free.
* [New] Added Market Browser window, allowing players to browse items from https://v2.gwmarket.net
* [New] Added Inventory Sorting module - settings to organise inventory are in Inventory Settings

## Version 8.6
* [Fix] Fixed bug preventing window positions from being saved on close
* [Fix] Fixed flagging cursor not being cleared when flagging on the minimap
* [Fix] Fixed hanging process when kamadan trade chat isn't responding
* [Fix] Fixed crash when removing a player name from a hotkey
* [Fix] Fixed crash when trying to load a build that doesn't match your primary profession
* [Fix] Fixed agent colours not correctly being assigned on minimap due to agent model id changes
* [Fix] Fixed crash when trade with another player is completed
* [Fix] Fixed crash when in-game hints are displayed via toolbox
* [Minor] Extended unlocked elites on world map to use completion window
* [Minor] Added piken square to pre searing travel window
* [New] Added LiveSplit websocket to objective timer, wip

## Version 8.5
* [New] Added directx texture list to info window for exporting textures to gMod easily
* [Fix] Working with gw build 38015
* [Fix] Fixed bug preventing gamepads from working as intended when toolbox is running (again)
* [Fix] Fixed decimal point issue when showing title progress widget
* [Fix] Fixed more issues identifying items in error
* [Fix] Fixed /call command not working
* [Fix] Fixed toolbox settings not being saved when closing the game via new F12 menu

## Version 8.4
* [Fix] Fixed crash on launch reported by some users (restarting windows usually fixed it!)
* [Fix] Drop gold hotkey working again
* [Fix] Fixed crashes related to quest pathing
* [Fix] Fixed bugs related to gw settings not loading/saving properly
* [Fix] Fixed bug preventing minimap from showing if compass was hidden
* [Fix] Fixed bug preventing gamepads from working as intended when toolbox is running
* [Fix] Fixed bug preventing white items from being identified when toolbox is running
* [Fix] Fixed costume previews not working in armory
* [Fix] Fixed bug preventing "flag all" from working when in an explorable area with only henchmen
* [Minor] Removed checkbox to hide email address on login screen (this is part of the game now)
* [Minor] Added chat commands to hide armor pieces via armory
* [New] Ordered Jon a new keyboard because all these bug fixes have broken his ctrl key

## Version 8.3
* [New] Added extra settings to hotkeys to trigger in controller mode or not
* [New] Added extra setting to camera smoothing in game settings to turn off in controller mode
* [Minor] Hide non-elite skills when capturing from a boss now has a setting to turn it off
* [Minor] Updated gwtoolbox.exe to stop using registry for settings - use command line args instead
* [Fix] Fixed double click to travel not working
* [Fix] Fixed an issue preventing bonds monitor clicking from working

## Version 8.1
* [Fix] Fixes to work with reforged
* [Fix] Launcher updated to work with reforged
* [Fix] Fixed items not moving to storage tabs when dropped
* [Fix] Fixed crash when bulk id'ing when "reuse kit" options are enabled

## Version 7.14
* [New] Added weapon skins to Armory window
* [New] Added `/armory` chat command to set armor pieces on map load
* [New] Added "Preview Item" to item context menu for trying on weapons and armor before buying/trading
* [New] Added `/button` chat command
* [New] Added Steam module to allow steam to recognise gw as a running game properly.
* [New] Added TitleTrackerWidget for monitoring title progress
* [New] Added module to sort account titles in a useful way
* [New] Added elite skill capture locations to world map
* [New] Added auto party sorting by map and/or party size
* [New] Added feature to log, block and play music based on events
* [New] Added strict key combo setting to only trigger hotkeys with exact key combinations
* [New] Added bulk consume context menu for Krytan Brandy and similar items
* [New] Added option to change experience bar label to show experience progress rather than level
* [New] Added extra text indicators for bulk buying/selling at traders
* [New] Added world position location to agent info in info window
* [New] Added tooltip on build names in builds window
* [New] Prefill build code when adding builds in builds window
* [New] Added an option to Inventory Settings to auto re-use id/salvage kit to avoid having to double click it every time
* [Minor] Extended `/target <name>` to check items and gadgets as well as NPC names
* [Minor] Auto re-open tome when a skill is learned
* [Minor] "Only show learned skills" now works with skill trainers
* [Minor] Hide non-elite skills when capturing from a boss
* [Minor] Open Xunlai Chest hotkey now toggles chest on/off
* [Minor] UseItem hotkey/command can now be used for kits
* [Minor] Don't use positional audio for GUI TTS
* [Minor] Check system volume to reduce TTS credit usage
* [Minor] "Show all areas" now completely reloads world map on change
* [Minor] Removed level cap check for experience bar label
* [Minor] Tidied up click handling logic in inventory manager
* [Minor] Removed xunlai storage patch - this was fixed in a recent gw update
* [Minor] Exposed GetPartyWindowHealthBars functionality
* [Minor] Updated cast struct definitions
* [Fix] Fixed armory chat command bug
* [Fix] Fixed close signal not firing in some contexts
* [Fix] Fixed crash when observing matches with Toolbox running
* [Fix] Fixed some miniatures showing incorrectly in completion window
* [Fix] Fixed crash with large number values in NPC voice module
* [Fix] Fixed login screen connection issues
* [Fix] Fixed bug preventing materials window from bulk selling/buying in some situations
* [Fix] Fixed bug preventing quest marker path checkboxes from working in quest module
* [Fix] Fixed bug preventing objective names showing up on objective timer for DoA
* [Fix] Fixed bug causing wrong overall time to show for FoW/UW runs
* [Fix] Fixed bug preventing correct profession icon on hover for character completion
* [Fix] Fixed bug preventing EotN locations being identified on world map when right-clicking in Prophecies areas and vice versa
* [Fix] Fixed raw input assertion errors when using emulation software e.g. wine
* [Fix] Code tweak to avoid early assertion failure on exit
* [Fix] Reduced spam from target info window when GWW is unresponsive
* [Fix] Reverted some modules not being loaded by default

## Version 7.13
* [Fix] Fixed crashing on startup for some players
* [Fix] Fixed flagging hotkeys not working for players that don't have the in-game gw compass displayed
* [Fix] Fixed bug preventing "show all areas" from working when the world map is shown for the first time since tb launch
* [Fix] Fixed disconnect issue when selecting a character from char select screen in some cases
* [Fix] Fixed a bug preventing the "hide gw quest marker" setting from working in some cases
* [Fix] Fixed some edge cases for pcon counts not being correct
* [Fix] Fixed clock font size being remembered after toolbox restart
* [Fix] Fixed bug causing some in-game volume preferences to be mixed up when being set via toolbox
* [Minor] Added logic to make sure that the text for effect countdowns/vanquish progress isn't larger than the icon its overlaying in Effect Monitor
* [New] Added option to hide gold items from merchant in Toolbox Settings > Inventory Settings
* [New] Added context menu option to store all/withdraw all unidentified golds in item context menu
* [New] Added option to further scale the in-game interface size to be smaller or larger than the value set in the F11 settings window in Toolbox Settings > UI Scaler


## Version 7.11
* [Fix] Rebased code fixes for June update to fix bugs
* [Fix] Fixed bug preventing hero builds from loading
* [Fix] Fixed bug preventing quest log double click to trave feature

## Version 7.9
* [Fix] Compatibility with Guild Wars after the 17.06.2025 update

## Version 7.8
* [Fix] Fixed trade alerts no longer working
* [Fix] Fixed bug preventing player speech bubbles from showing
* [Fix] Fixed crash in npc voice module when processing some speech bubbles in explorable areas
* [Fix] Fixed bug causing updater to get stuck on "checking"
* [Fix] Fixed crash when whispering an offline player with "redirect whispers" enabled
* [Fix] Fixed /fps command not working after gw update
* [Fix] Fixed "trade whole stacks by default" not working after gw update
* [Fix] Fixed issues interacting with world map widgets after gw update
* [Minor] NPC voice module checks dialog volume to avoid sending API requests when its off
* [Minor] Char sort order preference is no longer being messed with when rerolling or auto-login via toolbox

## Version 7.7
* [Fix] Fixed crash when talking to some faction donation NPCs
* [Fix] Fixed hanging on toolbox launch caused by poor internet connection
* [Minor] Added a set of default toolbox window module buttons; previously only showed settings when launching toolbox for the first ever time
* [New] Added option to armory module to globally dye armor pieces
* [New] Added Google and Play.ht API options to NPC voice module

## Version 7.6
* [Fix] Fixed gw sometimes crashing when toolbox is closed
* [Fix] Fixed bug with nicholas item info not always being correct
* [Fix] Fixed GW's built in 180 fps limit to allow higher framerates (up to your fastest monitors max refresh rate)
* [Fix] Fixed enter mission "are you sure" popup not automatically proceeding when triggered from an NPC dialog button
* [Fix] Fixed item price being shown twice when hovering materials
* [Fix] Fixed bug preventing ally npc chat being sent to emote channel
* [Fix] Fixed materials window not working
* [Fix] Fixed ctrl + request quote not working
* [Fix] Ctrl + X will no longer trigger X hotkey too.
* [Fix] Item filter no longer blocks some nightfall mission item
* [Fix] /enter uw|fow now works from Zin Ku Corridor and Chanty of Secrets too
* [Fix] prompt if mission is already completed no longer causes crash in some situations in Nightfall
* [Fix] Fixed a bug causing filtered trade chat messages to show up
* [Fix] Fixed crash when running send chat hotkey whilst chat is focussed
* [Fix] Fixed bug preventing the new miniatures from being flagged as collected in completion window
* [Minor] Updated pcon settings ui
* [Minor] Vastly improved regex performance, watch out for bugs though
* [Minor] Added "skills offered" section to target info
* [Minor] Improved TargetInfo window performance
* [Minor] Unlock all option now affects all widgets too
* [Minor] Added a warning message in chat if toolbox is launched in a pvp area
* [New] ChatSettings: setting to hide all friendly speech bubbles
* [New] /pref command now supports 'textlanguage' and 'audiolanguage'
* [New] TargetInfo window now has a setting to automatically hide if no suitable target is selected
* [New] PconWindow settings: option to block air of superiority messages
* [New] /hero target [hero_name] added
* [New] Setting not to draw toolbox during loading screens
* [New] Game world quest path can now be shown independently from Minimap (settings for it are still in Minimap settings)
* [New] /spawnblockeditems to spawn all items the Item Filter settings currently have blocked
* [New] /config chat command - see help > chat commands
* [New] Added Hero Equipment module - an inventory icon is shown in the title bar of a hero skill bar
* [New] Added NPC Voice module - add an API key in settings > NPC Voice to enable in-game text to speech

## Version 7.3
* [Fix] Fix keys being stuck when you hold them as you open an imgui modal

## Version 7.2
* [Fix] Fixed bug causing hotkeys not to trigger
* [Fix] Fixed crash when font paths contained cyrillic or chinese characters
* [Fix] Fixed crash when changing targets through Toolbox UI controls
* [Fix] Fixed skipping factions character name input not working
* [Fix] Fixed bug preventing chat commmands /wiki /report and /help when triggered through toolbox
* [Fix] Fixed bug preventing shouts to be listed in the Target Info window
* [Fix] Fixed bug causing right click weirdness after placing a marker on the world map
* [Minor] Changed visibility checkbox for widgets and windows to eye / eye-slash symbols.
* [New] /transmo model command (see website)
* [New] /tp quest command
* [New] option to identify and salvage all (gold and lower rarity) items in your inventory on ctrl + click
* [New] option to set different colour for non-active quest markers (Minimap - Symbols)
* [New] option to show all quests on the world map, even when the minimap setting is disabled
 
## Version 7.1
* [Fix] Fixed crash in combination with steam overlay
* [Fix] Fixed problem where chat messages from ignored players would still be seen
* [Fix] Fixed /call command
* [Fix] Fixed /fps command crash
* [Fix] Fixed /fps command crash
* [Fix] Fixed changing secondary profession
* [Fix] Fixed salvage all uncommon showing a popup
* [Fix] Fixed crash after equipping a weapon in game when armory was no longer active
* [Fix] Fixed weapon skill incorrectly showing on normal enchantments
* [Fix] Fixed completion window not properly loading completions on startup
* [Fix] Fixed skip entering character name when donating faction
* [Fix] Fixed /tp interpreting district numbers as single digit
* [Fix] Hopefully fixed linux loading issue
* [Minor] Skillbar widget can shrink to any size now
* [Minor] Completion window dropdown is ordered now
* [New] Skillbar widget has new option to outline the recharge text
* [New] Options for Distance and Health widgets to not show the header name, introduce font sizes for these and Timer too
* [New] Feature to set target for all heroes and pets on target call
* [New] Added quest markers to worldmap (game has these, but they were so small that you couldn't see them)
* [Removed] Removed /zoom and /cam fov as they had no effect due to gw updates

## Version 7.0
* [Fix] Fixed occasional crashing when disabling or enabling modules whilst toolbox is running
* [Fix] Fixed bug mixing up messages if a previous message is received (and blocked) from an ignored player
* [Fix] Fixed issue preventing compass drawing
* [Fix] Fixed issue preventing world map widget from being shown
* [Fix] Fixed crash when trying to use a skill tome with "only show non learned skills" setting checked
* [Fix] Fixes crash when loading settings whilst toolbox is running
* [Fix] Fixed bug preventing salvaging via right click menu from working
* [Fix] Fixed bug preventing identifying via right click menu from working
* [Fix] Fixed skill warmup setting not working
* [Fix] Fixed /cam fog working the wrong way round
* [Fix] Fixed crash when using /reinvite command
* [Fix] Fixed custom markers not showing immediately by default
* [Fix] Fixed disconnect on map load when using an equip item hotkey on map entry
* [Fix] Fixed bug preventing custom map marker from checking current map
* [Fix] Fixed crash when targetted enemy is despawned
* [Fix] Fixed materials window now working as expected
* [Fix] Fixed /age2 on /age and /age on vanquish not working
* [Fix] Fixed bug causing travel to deep/urgoz when using `/tp` to visit the nearest outpost
* [Fix] Fixed crash caused by armory module clearing currently held weapon when tb is closed
* [Fix] Fixed some items being incorrectly labelled as tomes when right clicking
* [Minor] Added "That skill is still recharging" message block when invalid target messages are filtered
* [Minor] Removed "Ping Build" hotkey, added `/pingbuild` command instead
* [Minor] Removed "Disable loading screen fade animation" - unstable
* [Minor] Challenge mission outposts work with /travel now
* [Minor] Re-enabled cursor fix module
* [Minor] Allowed more fine grained control over text size for skillbar, clock and effect monitor widgets
* [Minor] Added auto resize option for all widgets and windows
* [Minor] Show/Hide position and size settings when lock position/size is checked
* [Minor] Addded campaign name to skill description tooltip
* [New] Added option to disable pcons on mission complete, vanquish complete and dungeon complete
* [New] Added option to assign multiple character names to a single hotkey
* [New] Added custom marker context menu to mission map
* [New] Added option to skip "You have characters from another campaign" prompt when entering a mission
* [New] Added option on chat settings to change colour of highlighted text items e.g. rarity, skill and quest descriptions
* [New] Added an option in game settings to prevent weapon spell skin showing on player weapons
* [New] Added audio settings section to access gw window to change rolloff etc in Audio Settings section
* [New] Added feature to log and block in-game sounds in Audio Settings section
* [New] Added option to block the vanquish complete popup

## Version 6.25
* [New] Code overhaul to GWCA and GWToolbox to work with vs2022 compiler update
* [New] Added pathing to mission map
* [New] Added ability to trigger hotkeys on key up instead of key down
* [Fix] Fixed bug causing the "are you sure" dialog for entering a mission to show in error - added an option to disable this feature
* [Fix] Fixed crash when dropping zaishen coins with salvage info module enabled
* [Fix] Fixed occasional crashes when using any widget that is snapped to the party health bars
* [Fix] Fixed a bug causing incoming messages getting mixed up with other messages that have been blocked by toolbox
* [Fix] Fixed text glitches for text sizes > 16
* [Fix] Fixed bugs with quest markers not showing or showing incorrectly
* [Fix] Fixed autologin not working when injecting via gwlauncher
* [Removed] Removed option specifically related to holding a button down to toggle mouse walking - use `/pref disablemousewalking [0|1]` in combination with hotkey key up/down
* [Removed] Removed Pathfinding window from release, not used.

## Version 6.24
* [New] Slightly optimised GW's dat loading ccode
* [New] Added EnemyWindow (party window but for enemies)
* [New] Added party broadcast module to anonymously send outpost party info to https://party.gwtoolbox.com 
* [New] Added `/duncan` chat command to share your quest progress
* [New] Quests (markers) now have different colors
* [New] Added option to show the path to the current quest in the 3d world via Toolbox Settings > Quest Module
* [New] Added option to show the path to the current quest in the toolbox minimap via Toolbox Settings > Quest Module
* [New] Added tickbox option on the world map to show toolbox minimap lines
* [New] Added context menu with right clicking anywhere on the world map to place a custom marker when WorldMapWidget is enabled. Custom markers create a quest in the gw quest log called "Map Travel" to allow you to plot a route.
* [New] Added message to nicholas items when he will collect them
* [New] Added hover tooltip for daily quests and completion window to easily check who needs an area or skill
* [New] Added option in item context menu to store all nicholas items if you're hovering one
* [New] Double clicking on a quest in the GW quest log will now take you to the nearest unlocked outpost to that quest
* [New] When sending a whisper to another player whilst offline, toolbox will let you know in chat and suggest changing your FL status
* [New] Daily quests window now checks your inventory for nick items to show you how many you already have
* [New] Added tooltip to build codes in builds and hero builds windows ot show you the build at a glance without having to view it
* [New] Added "are you sure?" prompt if you try to enter a mission in NM/HM that you've already completed fully on that character
* [Minor] /useskill now toggles that skill on/off, you can still only have ONE skill active at a time
* [Minor] added option in HotkeyWindow to change the autoclicker clicker speed
* [Minor] changed /prefs command to allow changing almost all preferences by english setting name
* [Minor] When ctrl-spacing enemy whilst holding an item, the game will call the target instead of "I'm following <enemy>"
* [Minor] Added `/travel nick` to travel to Nicholas the Traveller's nearest unlocked outpost
* [Minor] Adjusted the nearest outpost calc to add some special exceptions when the nearest outpost by world coords isn't the closest by foot
* [Minor] Some toolbox info messages are now "temporary", meaning they will not stay in the chat log, and will be removed when changing map
* [Minor] Added more Prophecies NPCs to party window module by default
* [Minor] Added notification when an invite via party search window is received
* [Minor] Salvage info now fetches from in-game memory instead of asking GWW; armor items now also show salvage info when hovered
* [Minor] Salvage info now also shows on hover for items listed the "Salvage All" window
* [Minor] Completion window automatically removes deleted characters, and doesn't show pre searing or pvp chars
* [Fix] Fixed party window related widgets (damage monitor etc) from not moving when the main gw window is moved
* [Fix] Fixed bug causing armory module to display equipped weapons on your character when in an outpost
* [Fix] fixed autoclicker potentially rendering your guild wars unresponsive for a short while after using it
* [Fix] /title applies asuran title in some asura missions now that previously defaulted to your default title
* [Fix] fixed rare crash that could occur when activating pcons during a loading screen
* [Fix] fixed /tp command to correctly teleport to explorable areas that start with "The"
* [Fix] Active quest widget works in non-latin languages now
* [Fix] fixed toolbox minimap being hard to ping
* [Fix] fixed friend list alias in whispers
* [Fix] Fixed bug preventing player from moving the gw compass if toolbox minimap is enabled
* [Fix] Fixed bug preventing friend aliasing from working when receiving or sending whispers
* [Fix] Fixed crash when trying to set ready status outside of an outpost
* [Fix] Fixed party damage widget not recording stats until shown
* [Fix] Fixed bug preventing minimap drawing when spectating someone else outside of your own character's compass range
* [Fix] Fixed working with gw build 37503
* [Removed] removed chat log module because it led to too many issues

## Version 6.22
* [New] Added highlight info and right click menu to daily quests window to make doing dailies easier
* [New] Added option to hide gw compass when toolbox minimap is active
* [Minor] Changed UI layout of travel window
* [Minor] /tp [zm, zv, zb] now does the same as /zm take or /zm travel
* [Fix] Fixed compass being hidden when toolbox starts
* [Fix] Fixed alcohol being spammed too much
* [Fix] Fixed rounding issues for SkillMonitor width causing wrong pixel offsets
* [Fix] Fixed crash when offering an item to trade that is already already offered

## Version 6.21
* [Fix] Party widgets do not disappear when party members are out of compass range
* [Fix] Minimap does not disappear when spectating
* [Fix] /deposit works with model ids now
* [Fix] open chest hotkey now works (still, prefer using the setting to automatically open locked chests in GameSettings)
* [Fix] fixes update mode showing as unticked if you selected "never update"
* [Removed] open locked chest hotkeys. Use the "automatically open chests with keys (or lockpicks)" in GameSettings instead.
* [New] Added /wanted take, /zb take, /zm take, /zc take, /zv take to take Zaishen/daily quests and travel to the next quest outpost
* [New] Added salvage info and nicholas info to item
* [New] Added option to hide gw compass flagging controls
* [New] Automatically send a party invite when a party search invite is sent

## Version 6.20
* [Minor] Added warning message when rerolling to a character that is currently in a map that toolbox won't work in e.g. guild hall
* [Minor] `/tb load` now dynamically enables/disables modules when run
* [Minor] Fixed some layout errors when Party damage widget is snapped to the in-game UI.
* [Minor] Fixed some layout errors when Skill monitor widget is snapped to the in-game UI.
* [Minor] Fixed some layout errors when Bond monitor damage is snapped to the in-game UI.
* [Minor] Fixed some layout errors when Effect monitor is snapped to the in-game UI.
* [Minor] Force Party damage/skill/bond/effect monitor snapped to in-game UI.
* [Minor] Added option to turn the whisper redirect feature of the friend list window module off.
* [Minor] Added missing deldrimor paragon armor to armory module
* [Minor] Added option to exclude nicholas items from bulk salvage
* [Minor] Updated `/deposit` command to allow more options; see chat commands section in help.
* [New] Added nicholas info when hovering an applicable item
* [New] Added option to bypass item quantity selection when dropping/moving/trading items (hold shift to prompt when enabled)
* [New] Added ability to create a Hero build template from current setup via the Hero build window
* [New] Added `/call` command to ping current target
* [Fix] Fixed toolbox not loading up on first run due to missing fonts
* [Fix] Fixed hotkeys being triggered by typing keys before map change
* [Fix] Fixed crash caused by triggering hotkeys just before map change
* [Fix] Fixed bugs related to the whisper redirect feature of the friend list window module.
* [Fix] Fixed bug causing layout errors for snapped UI widgets when screen is small.
* [Fix] Fixed spammy errors caused by issues fetching salvage info for hovered items
* [Fix] Fixed crash caused by spectating heroes when you're dead
* [Fix] Fixed bug causing items offered in trade to be removed when hovering
* [Fix] Fixed crash when trading with "hide item descriptions" enabled

## Version 6.18
* [Removed] Toolbox no longer works in Guild Halls. This is intentional.
* [New] Salvage information module added
* [Minor] TravelWindow: Renamed minimize_on_travel to collapse_on_travel, default false
* [Minor] Toolbox now respects fetch_salvage_info checkbox
* [Minor] Removed outdated move_to_cast help
* [Fix] Show All Areas (world map widget) no longer disables guild/ally chat buttons
* [Fix] replying to Twitch (TwitchModule) correctly sends to twitch chat now
* [Fix] Fixed option to flash gw window when player is pinged
* [Fix] Fixed show notification/flash window on invite not saving
* [Fix] Fixed crash when trying to withdraw to character without unlocked bags
* [Fix] ChatFilter blocking ally drops no longer blocks drop messages for the player
* [Fix] Fixed bug preventing URLs being sent as templates in whispers
* [Fix] Fixed bug causing "I'm following X" messages from ignored players to still be shown
* [Fix] Fixed bug preventing `/offline` chat command from working
* [Fix] Fixed bug showing the wrong points for devotion in the completion window

## Version 6.17
* [New] Added a release channel option to the toolbox updating functionality
* [New] Draw all quests option (Minimap) now offers to draw non-active quests in a different colour
* [Minor] /target <name> can now target players, previously it required /target player <name>
* [Minor] Minimap targetting is now able to target locked chests again
* [Minor] You can now create multiple chat aliases with the same alias, i.e. `/hi !sayinghello` and `/hi /wave`
* [Minor] Disable camera smoothing now works while reverse camera is active
* [Minor] /marktarget can now highlight other players
* [Fix] Hide city pcons in explorable areas now saves and loads
* [Fix] Real time timer no longer resets on entering explorables if never reset is ticked
* [Fix] Minimap drawing is fluent again
* [Fix] Travelling to a pvp outpost while mouse hovers over toolbox windows no longer blocks left clicks
* [Fix] Draw all quests no longer switches your active quest around
* [Fix] reroll confirmation now waits for a separate enter press, rather than a forced wait of 500ms

## Version 6.16
* [Minor] `/dialog take` can now be used the take bounties
* [Minor] Current character is highlighted in Reroll window now
* [Minor] Added option to colour outgoing whispers blue, instead of always doing so
* [Fix] Fixed dialog hotkeys
* [Fix] Fixed salvaging and storing functionality
* [Fix] Disabled toolbox in PvP explorables as well
* [Fix] Fixed bug preventing minimap flag buttons from working
* [Fix] Capitalised chat aliases work again
* [Fix] Fixed autoclicker not being possible to turn off
* [Fix] Completionwindow EotN is correctly tracked again
* [Fix] Fixed urls not being turned into templates when sending to chat
* [Fix] Fixed tb not being disabled fully in pvp
* [Fix] Fixed crash on world map when toggling "view all areas" in cantha

## Version 6.13
* [Update] Compatibility with GW Version 37.363
* [Removed] Toolbox no longer works in PvP. This is intentional.
* [New] Added option to show quest markers for all quests on the minimap
* [New] Added /bonds chat command
* [New] Added XP scrolls to pcon window
* [Minor] Completion window stores mission state
* [Minor] Added texture creation tracking to info window
* [Minor] Added lockpicks to pcons window
* [Minor] Fixed skill monitor cast indication for half-casttime casts
* [Minor] Reordered the armory window pieces to ingame order
* [Fix] Fixed gw crash when using /chat without an argument
* [Fix] Fixed bonds not showing for allies like summoning stones
* [Fix] Fixed minimap not taking inputs when it was snapped to compass, but size and position were unlocked

## Version 6.12
* [Fix] You can search in the TravelWindow again
* [Minor] Added Festive Winter Hood to ArmoryWindow

## Version 6.11

* [New] Added item upgrade unlocks to completion window
* [New] Added option in FriendlistWindow to replace friends character names in chat with their alias.
* [New] Added chat filter for dropped ashes
* [New] Added option to remove the 1.5 second minimum for a cast bar to show up for your own casts (Gamesettings).
* [New] Added GameWorldRenderer to render lines, circles and polygons on the game terrain. This isn't fully fleshed out
  yet and draws even on parts that are behind walls or agents - might be enhanced in the future.
* [New] Loading and saving multiple configs (/tb load <configname>, /tb save <configname>) now saves and loads all
  settings.
* [New] Rewrite of Armory window to use icons instead of dropdowns, fixed bugs, added costumes and missing head pieces.
* [Minor] Added watchful intervention to bond monitor
* [Minor] Added default values for the Minimap position if you've never moved the in-game compass
* [Minor] Toolbox widgets now all remember their lock_move and lock_size settings
* [Minor] Added option to auto use keys on chests (prioritised before lockpicks)
* [Minor] Added option to get notified when resurrected
* [Minor] Adjusted height of damage/bonds monitors against party window to cater for HM/NM buttons in outpost
* [Minor] Minimap markers will now draw in outposts, unless there's an explorable version with the same ID (e.g. DoA)
* [Minor] Added "toggle" command to /tb which toggles visibility. E.g. /tb pcons toggle
* [Minor] Damage monitor, bonds widget and cast widget now account for the different party member height in outposts
* [Minor] Skill and image icons now load from the GW DAT file instead of downloading from GWW
* [Minor] Dropdown list of missing outposts added to travel window
* [Fix] Fixed option to auto-login when no character name parameter is passed to gw. Requires you to launch with GW
  Launcher
* [Fix] Removed copy hero build button when no builds existed.
* [Fix] Fixed CompletionWindows mission counting
* [Fix] Fixed bug preventing secondary profession switch on tome use.
* [Fix] Fixed rerolling to characters when you had empty char slots
* [Fix] Fixed trade window timestamps
* [Fix] Fixed bug preventing some minimap colours/symbols from being changed until tb restart.
* [Removed] Removed obfuscator for the time being as it was unstable. Might be re-added later.
* [Developers] Plugins have been reworked in order to more closely integrate into Toolbox. You will have to update your
  plugins in order for them to load.

## Version 6.10

* [New] Added option in party settings to automatically flag pet to attack pinged target
* [Fix] Fixed pet behavior hotkey not working properly
* [Fix] Fixed skillbars not loading that contain skills but not attributes for a secondary profession
* [Fix] Fixed bugs caused by toolbox no longer being able to grab in-game preferences due to change in 37059 gw update

## Version 6.9

* [New] Added command pet hotkey
* [Minor] Added logic to swap primary with secondary when trying to load a build through toolbox that belongs to another
  primary profession but has no dependency on that profession.
* [Fix] Fixed hero builds not loading via toolbox
* [Fix] Removed SSL certificate verification when fetching third party data e.g. trade chat, wiki resources
* [Fix] Fixed crash when completing the last quest in the quest log
* [Fix] Fixed bug preventing item images from loading when game is not in English

## Version 6.8

* [New] Added extended regex options to Chat Filter
* [New] Added option to keep current quest active when accepting a new quest,
* [New] Added shift click to collapse or expand all quest log entries
* [New] Added Guild Wars Settings Module (allowing you to export and import your game settings). Experimental for now.
* [New] Added Chat command aliases (Game Settings)
* [New] Added auto retry function to /travel
* [New] Added feature to exclude character names in Reroll Module
* [New] Added option to filter character list to the current logged in account in Completion window
* [Minor] Fixed "is typing" check to avoid triggering hotkeys when inputting text anywhere in the game
* [Minor] Added agressive refrain to bond monitor
* [Minor] Removed duplicate flash_gw_on_pm settings
* [Minor] Keep last hovered skill id in info window
* [Minor] Added info description to Custor Size under Mouse Settings
* [Minor] Improved chat filter to match accented or special characters
* [Minor] Added feature to re-order Pcons Window
* [Minor] `/quest` command shows the direct wiki url via quest id rather than search term
* [Fix] Fixed map travel outpost matching bug
* [Fix] Fixed friend list crash
* [Fix] Fixed minor minimap range render bug
* [Fix] Fixed missing options for Collector's Edition dance emotes
* [Fix] Fixed bug preventing minimap from showing agents if entering and area without any NPCs
* [Fix] Fixed bug preventing the player from choosing the last option of a dialog when talking to some Nightfall NPCs
* [Fix] Fixed minimap bug related to showing random vertices, usually seen with shadow step skills
* [Fix] Fixed skill monitor history setting not saving
* [Fix] Fixed bug causing skill templates to be continuously loaded in some cases
* [Fix] Fixed crash when assigning equip hotkey to an item with a lot of mods

## Version 6.7

* [New] Added `/chat [all|guild|team|trade|alliance|whisper|close]` to toggle chat tabs
* [Fix] Fixed crash on start related to gwarmory
* [Fix] Fixed imgui theme not being loaded on some starts

## Version 6.6

* [Minor] Separate modules, widgets and windows in toolbox settings
* [Minor] Rename warrior obsidian armor in armory module
* [Minor] Added some hover descriptions to module tickboxes in toolbox settings
* [Fix] Fixed bug causing duplicate module settings if re-enabled within the same runtime
* [Fix] Hide empty keyboard settings tab in settings window
* [Fix] Fixed occasional repeat update prompt when already on latest version
* [Fix] Fixed crashes caused by dupe window bugs
* [Fix] Fixed crashes caused by adding non-existent characters to friendlist.
* [Fix] Fixed occasional crash when right clicking items or changing character with obfuscator on

## Version 6.5

* [New] Enabled plugin system for public use
* [New] Duping Window for solo doa players
* [New] Disables gw automatically adding en-US keyboard layout
* [New] Added TS5 module; use /teamspeak to share current channel info to chat
* [New] Enabled plugin system for public use
* [New] Added marked targets to minimap; use /marktarget to highlight on current target on minimap
* [New] Added GwArmory window
* [Minor] Move To hotkey has an option to go to target or location, and to move a certain distance away from location
* [Minor] Added mission bundles to item filter
* [Minor] Added missing doa tendril
* [Minor] Added honeycomb, pumpkin cookie, gitb and mobstopper to pcons
* [Fix] Fixed honor section of completion window not showing accurate title achievements
* [Fix] Fixed issue causing persistent update notification even if you're on the latest version
* [Fix] Fixed crash related to chat log
* [Fix] Fixed crash when using party stats window before party is ready
* [Fix] Fixed crash related to skill images failing to render on-screen
* [Fix] Fixed crashes caused by adding non-existent characters to friendlist.
* [Fix] Fixed occasional crash when right clicking items or changing character with obfuscator on

## Version 6.4

* [Fix] Fixed crashes caused when saving toolbox settings for the first time

## Version 6.3

* [New] Added option to show notification/flash window when whole party is ready
* [Fix] Fixed right click context menu not working if mouse fix it turned off
* [Fix] Fixed crash when trying to load or save theme on toolbox open or close
* [Minor] Added props to minimap in debug
* [QoL] Changed behavior of the close button when in fullscreen borderless to gracefully close GW

## Version 6.2

* [New] Added `/withdraw <quantity> <model_id1> [<model_id2 ...]` chat command
* [New] Added options to hide skill descriptions on hover
* [New] Added /fps command
* [New] Added /pref command
* [New] Added option for hotkeys to trigger when gw gains/loses focus
* [New] Added grouping to hotkeys
* [New] Added option to set in-game cursor size
* [New] Added windows toast notifications for some triggers
* [New] Added warning in chat when you're last to resign
* [New] Added option to show quest givers on minimap as stars
* [New] Added option to hide or show agents on the gw compass
* [New] Added extra argument to /load command to tell gwtoolbox to load a certain config
* [New] Added notifications for last to tick
* [New] Added options to block map entry message
* [New] Festival hats added to completion window
* [Fix] Restore Windows 7 support
* [Fix] Fixed potential crash when loading custom markers
* [Fix] Fixed crash when item description is blocked when talking to merchant
* [Fix] Fixed skip character name when donating Luxon faction not working
* [Fix] Fixed bug sometimes causing all pcons to be enabled when logging into a character
* [Fix] Fixed hero builds not always loading secondary profession
* [Fix] Fixed bug preventing gw input in a cinematic
* [Fix] Fixed bugs/crashes related to loading the wrong theme
* [Fix] Fixed bugs with party stats window
* [Fix] Fixed bug preventing hotkeys in range of npc from working on map load
* [Minor] Removed dialogs window
* [Minor] Disable ctrl click storage when not in outpost
* [Minor] Added file size check to updater
* [Minor] Obfuscator also hides mercenary hero names
* [Minor] Don't block quest items or minipets in item filter
* [Minor] Reduced auto clicker interval from 50ms to 7ms
* [Minor] Added extra quest related dialog type when using `/dialog take`
* [Minor] GWToolbox modules are toggleable at runtime and don't require a restart
* [Minor] Bump up MSVC toolkit version to 143
* [QoL] Fixed GW bug preventing reconnect dialog when re-running GW using the -charname parameter ( requires gwtoolbox
  to be loaded before login e.g. gwlauncher)
* [QoL] Removed requirement for the -charname parameter to auto login ( requires gwtoolbox to be loaded before login
  e.g. gwlauncher)

## Version 6.0

* [New] GWToolbox no longer requires installation, you can immediately execute the exe or inject the dll manually
* [New] `/target ally` and `/target enemy` added
* [New] Added option to hide merchant items (selling only) in Inventory Settings module
* [New] Added option to disable item descriptions on hover (hold ALT to reveal them)
* [New] Added option to hide/show ally skills in the Skill Monitor Widget
* [New] Added option to only show effects lasting less than N seconds in Effect Monitor Widget
* [New] Added option to snap minimap to in-game compass position
* [New] Added option to hide e-mail on login screen
* [New] Added custom block rules for the Item Filter
* [New] Added option to hide items from the sell window at merchants
* [New] Hall of Monuments integrated into Completion Window
* [Minor] Obfuscate player name in Hall of Monuments
* [Minor] Obfuscate account name in Hero > Account window
* [Minor] Obfuscate player name in cinematics
* [Minor] Hovered item in Info Window stays available after mouse is moved away from item
* [Minor] Added option to hold shift when toggling pcons to turn pcons off/on by group
* [Minor] Minimap circles are more circle-shaped now
* [Minor] Dialog module Take and Reward combined into one button
* [Minor] Disable ImGui keyboard navigation
* [Minor] Added grog messages to alcohol speech bubble filter list
* [Minor] Can change Minimap modifiers now when both clickthrough options are selected
* [Fix] Fixed bugs with wrong Effect Monitor offset when loading toolbox with minions
* [Fix] Fixed crash dialog sometimes showing when GW is closed whilst toolbox is running
* [Fix] Fixed bugs causing wrong or missing skills to be loaded when trying to load a skill bar with toolbox running
* [Fix] Fixed some non-salvagable items being shown as salvagable when using Salvage All function
* [Fix] Fixed re-invite not working on current player
* [Fix] Fixed rare loading screen freeze
* [Fix] Fixed Skillbar and Minimap potentially being off by 1 pixel when pinned to ingame window
* [Fix] Reapply title defaults to Lightbringer again
* [Fix] Fixed camera sometimes jumping/glitching when looking around with RMB pressed

## Version 5.16

* [New] Added option in game settings to suppress overhead info for experience/faction gained
* [Minor] `/dialog take` now also takes quest rewards
* [Fix] Fixed bug preventing access to skill purchases or trader navigation
* [Fix] Fixed bug preventing drawing or pings on the toolbox minimap being sent to the server
* [Fix] Fixed bug causing gwtoolbox to auto update regardless of user preference
* [Fix] Fixed bug stopping shadow walk marker from being shown on minimap
* [Fix] Fixed ownership logic in ItemFilter module
* [Fix] Fixed bug causing rerolling to log out completely rather than to char select screen

## Version 5.15

* [New] Item and skills images now load on demand from Guild Wars Wiki instead of being compiled inside toolbox
* [New] Added Preferred Skill Ordes window via settings > builds
* [New] Added option to override default nametag colour for in-game agents via game settings
* [New] Added option to manage summoning stones in the pcons window via pcons settings
* [New] Show prompt to switch secondary profession when trying to use a tome for a different profession
* [New] Option to override default title used when `/title` doesn't apply to the current map
* [New] Exposed a `Terminate` function for other third party dll's to close toolbox
* [New] `/volume` chat command
* [New] Enabled/fixed the use of third party dll plugins
* [New] Auto reject invitations and chat messages from ignored players
* [New] Option to only trigger hotkey in range of NPC
* [New] Added SkillMonitor widget to see what allies are casting
* [New] Added ItemFilter module
* [New] Added `/hom` chat command, added info to info window
* [Minor] Added dialog hotkey option to auto accept first available quest
* [Minor] Added option to remove imperial guard summons
* [Minor] Added option whether to change back to previous character on a failed reroll
* [Minor] Added option to auto use lockpick
* [Minor] Removed ability to target hidden agents
* [Minor] Removed ability to use dialogs that aren't given by the server
* [Minor] Preventing `/chest` command form opening locked chests from afar
* [Minor] Black borders on agents in minimap
* [Minor] Custom agent circle colors
* [Minor] Map info on discord is always in English
* [Minor] Ensure wiki link searches for English item name when accessing via context menu
* [Minor] Save preference to hide completed areas in the completion window module
* [Minor] GWToolboxpp folder moved to `%USERPROFILE%/Documents/<Computername>
* [Minor] Various fixes to GWToolbox launcher
* [Minor] Added GW Hotkey commands for hero 9 to 12
* [Minor] Added GW Hotkey commands for per/hero commander
* [Minor] Added more maps for default `/title` option
* [Minor] Added target title tier info
* [Minor] Option to toggle reverse minimap when reverse camera is pressed
* [Fix] Fixed bug on effect monitor being messed up when moving between 2 spirits of the same type
* [Fix] Fixed chat filter option for "player x is away" from being saved to file
* [Fix] Fixed some objective timer bugs
* [Fix] Fixed Discord blocking main thread then updating server
* [Fix] Removed option to toggle gw hotkeys on map change due to the game not being ready to receive the command
* [Fix] Fixed UI checkboxes for position and size lock on main window
* [Fix] Fixed various crashes/bugs in party statistics window module
* [Fix] Fixed not being able to use mouse where the toolbox minimap is located on screen when in world map view
* [Fix] Fixed discord dll not being unloaded when closing toolbox

...and loads of other stuff I've forgotten to write down

## Version 5.14

* [New] Added Party Statistics Module
* [New] Added GW Key Hotkeys to be able to bind modifier keys to in-game controls
* [Fix] Fixed bug with some messages in the hints module
* [Fix] Fixed issue preventing toolbox from guessing material storage stack size
* [Fix] Fixed some player names not showing in the reroll window
* [Fix] Vanquish count overlay moved to correct place
* [Fix] UI tweaks to friend list window
* [Minor] More districts recognised when using `/tp` command e.g. int1, ae4
* [Minor] Reroll function now kicks all heroes before re-inviting to former party
* [Minor] Added option to limit signets of capture on skills window to 10

## Version 5.13

* [Fix] Fixed chat related crash when using obfuscator
* [Fix] Fixed `/reroll` command not working unless reroll window is visible
* [Minor] Automatically ignore trade requests and party invites from ignored players

## Version 5.12

* [Fix] Fixed crash when using `/t` command without any other args
* [Fix] Fixed occasional crash talking to NPCs
* [Fix] Fixed crash when loading chat log without a valid timestamp
* [New] Added `/reroll` and `/rr` commands
* [New] Added Reroll Window module
* [New] Added option to hide unsellable items when talking to a merchant
* [Minor] Chat logs now save on map change
* [Minor] Greyed out mission names for maps that aren't unlocked yet in completion window
* [Minor] Revisited clickthough settings in minimap widget
* [Minor] Crash dialogs are handled exclusively by gwtoolbox, and contain more debug info

## Version 5.11

* [Fix] Fixed crash when completing and objective that hasn't started in objective timer
* [Fix] Fixed issues connecting to twitch

## Version 5.10

* [New] Added option to specify player name for hotkeys
* [New] Hotkeys are now able to be triggered for more than 1 map id
* [New] Hotkeys are now able to be triggered for more than 1 profession
* [Minor] Added list view for completion window
* [Minor] Added option to hide completed missions and vanquishes on completion window
* [Minor] Any Guild Wars crash automatically creates a GWToolbox crash dump with all related info.
* [Minor] Added vc142 to installer msi file
* [Minor] Split extra timer options in Timer widget out for better control
* [Fix] Fixed layout issues with checkboxes on smaller window sizes; most checkboxes are now responsive
* [Fix] Further fixes to objective timer window should address recent issues with instance timer not resetting
  properly/invalid times
* [Fix] Fixed occasional crashes related to incoming chat messages

## Version 5.9

* [New] Added `/morale` chat command
* [Minor] Added bulb icon in settings for hints
* [Minor] Rewrite ctrl+click bahaviour for storing materials
* [Fix] Fixed bug crashing on map change related to chat log
* [Fix] Fixed effect monitor widget drawing in wrong place for players who have their effects in the default position on
  screen
* [Fix] Fixed bug causing vanquish icons to not change when selecting character in completion window
* [Fix] Fixed crash when loading gwtoolbox whilst in an outpost and triggering hotkeys on load
* [Fix] Fixed bug preventing friend list messages from displaying in the current map that toolbox is loaded in
* [Fix] Fixed out of memory error after closing toolbox from the char select screen

## Version 5.8

* [New] Added option in Party Settings to rename tengu/imperial guard summons to their elise skill
* [New] Completion overhaul; added hero tracking, hard mode toggle, character selector
* [New] `/travel` command checks explorable areas if no matching outpost is found, tp's the player to closest unlocked
  outpost
* [New] Added Effects Monitor overlay widget
* [New] Added `/quest` chat command to send current quest details to team chat
* [New] Added Chat Log module to keep a record of chat history and sent message logs even if logged out
* [New] Added Hints module to start showing useful hints via the GW hints panel
* [Minor] Added healthbar, energybar, experiencebar, compass and chat to `/toggle | /hide | /show` command to easily
  show/hide some GW UI bits
* [Fix] Fixed bugs with pcon refilling and warning messages in chat
* [Fix] Minimap agent damaged modifier saves and loads correctly
* [Fix] Fixed some bugs related to item moves with ctrl and shift click
* [Fix] Fixed bug causing "move item to current storage pane" to store materials in material storage first
* [Fix] Fixed bug preventing mouse interaction on char select
* [Fix] Fixed bugs with objective timer showing wrong start time for runs

## Version 5.7

* [Fix] Fixed crashing related to stack overflow issues on string decoding
* [Fix] Fixed bug causing wrong outpost teleport when clicking some EotN vanquish icons in completion window
* [Fix] Fixed bug causing crash for players who had a character without any skills (e.g. expired trial account)
* [Fix] Fixed bug causing pcons to refill when disabled

## Version 5.6

* [Minor] Hide pointless quest marker for zaishen scout in all outposts
* [Minor] Renamed Missions window to Completion window
* [New] "Enter new stack size" prompt is now shown when ctrl + shift clicking an item in inventory/chest
* [New] Prophecies/Factions dupe skills are checked and swapped in when loading a skillbar
* [New] Kurzick/Luxon skills are checked and swapped in when loading a skillbar based on title progress
* [New] Added PvE skill tracker to Completion window
* [New] Added Elite skill tracker to Completion window
* [New] Added extra context menu option to withdraw or store all of the same item
* [New] Disable hotkeys on pvp characters by default; added a tickbox to re-enable a hotkey when playing a pvp only
  character
* [New] Added `/toggle` command as a shortcut to `/hide` or `/show` depending on UI
* [New] Added `/toggle helm, custome, costume_head, cape`
* [New] Added `/pcons refill` and `/pcons refill <pcon_name>`
* [New] Added `/target [name|model_id] [index]` to target nth NPC by name or model_id oin distance order
* [Fix] Fixed ctrl + shift + h and shoft + print scrn not hiding toolbox UI
* [Fix] Fixed crashing on character select, map load, and talking to NPCs for some clients
* [Fix] Fixed bug causing `/target` command to target dead NPCs
* [Fix] Fixed bug when using `/target` to target signposts

## Version 5.5

* [Fix] Removed unusable settings for world map widget
* [Fix] Enabled mission window module for release
* [Fix] Fixed jittery movement when camera smoothing is disabled
* [Fix] Fixed bug in toolbox settings related to controls sharing the same ID

## Version 5.4

* [Minor] Don't credit NPC kills in observer module
* [Minor] Added option to show distance widget in percentage and/or absolute value
* [Minor] Added option to show health widget in percentage and/or absolute value
* [Minor] Added extra check for aftercast when using equip item hotkey
* [Minor] Added support for french GWW when accessing wiki links
* [Minor] Added hint to in-game trader window for bulk buy/sell
* [New] Added `/target player [1-12|nearest|name]` command
* [New] Added `/target priority [1-12]` command
* [New] Extended `/target` command to allow partial NPC names instead of model id's e.g. `/target merchant`
* [New] Added `/target item [model_id|nearest|name]` command
* [New] Added custom name label color to minimap custom agents
* [New] `/wiki` command to redirect to `/wiki <current map name>` to make it actually useful
* [New] `/wiki quest` command to redirect to `/wiki <current quest name>`
* [New] `/wiki target` command to redirect to `/wiki <current target name>`
* [New] Extended equip item hotkey to choose specific items to equip instead of just by slot
* [New] Added "Show All Areas" and "Hard Mode" toggles to world map view
* [New] Added Missions module to track in-game vanquish/mission/dungeon progress
* [New] Added option to focus GW when toolbox is launched
* [New] Added option to copy a teambuild instead of having to recreate it manually
* [New] Dialog hotkey now opens dialog with the target NPC when triggered
* [New] Added option to color friend name tags differently when in an outpost
* [New] Added `/ping [build]` chat command
* [New] Added option to Ctrl + click a party member's damage in the damage monitor to print to chat
* [Fix] Fixed bug causing minimap to sometimes show dead enemies as still alive
* [Fix] Fixed bug causing item context menu wiki link to include item quantity when opening the website
* [Fix] Fixed some NPC dialogs still mentioning the player name when obfuscator is on

## Version 5.3

* [Fix] Fixed some map load crashes when using obfuscator
* [Fix] Fixed blank pcon icons caused by d3d errors loading from disk

## Version 5.1

Please note that a lot of changes have been made in this version in an effort to hide player names in-game in response
to the recent bans, so there may be bugs with it. Please raise an issue on GitHub or the Toolbox Discord if you find
one!

* [New] Obfuscate setting added to Game Settings to hide player name(s) in-game
* [Minor] Added option to disable Auto-cancel Unyielding Aura in Game Settings
* [Minor] Clicking wiki link in context menu whilst playing in German will load https://www.guildwiki.de/ instead
  of https://wiki.guildwars.com/
* [Minor] Further improvements to Observer windows
* [Fix] Fixed issues preventing resign log from working properly
* [Fix] Hotfixes for some players on 5.0

## Version 4.11

* [New] Observer module (and windows) added for pvp
* [Fix] Fixed bugs after GW update 37121
* [Fix] Fixed crashing issues from 4.10

## Version 4.9

* [Minor] Added option to disable right click context menu in outpost/explorable
* [Minor] Added option to disable wiki link on context menu
* [Minor] Tweak info window to show relative speed of an agent
* [Fix] Fixed ctrl+click not storing in current storage pane if set
* [Fix] Fixed foundry room 4 not being triggered in objective timer
* [Fix] Fixed exhaustion room not being triggered in Urgoz' Warren
* [Fix] Fixed crashes when using /tell, /whisper, /t and /w
* [Fix] Fixed GWToolbox not working after GW update 37112

## Version 4.8

* [New] Added "Seek Party" to top of trade window when in Kamadan to avoid having to use party search window to buy/sell
* [New] Right click context menu for materials shows option to store all into chest
* [New] Added context menu option to store all materials, tomes and upgrade mods when right clicking those item types
* [New] Added context menu option to go to Guild Wars Wiki on right click
* [New] Added chat filter for player item pickup and salvage messages
* [New] Automatically cancel UA if already maintained when recasting
* [Minor] Added option to disable item sparkles without texmod
* [Minor] Double clicking an item in chest whilst trading now automatically withdraws it into inventory
* [Minor] `/useskill` limited to 1 skill instead of being able to chain skills.
* [Minor] Clicking on your status on the friend list widget will change it in-game
* [Fix] Fixed issue preventing some DoA objectives not being flagged as done when a run is completed.
* [Fix] Fixed bugs related to printing timestamps on objective timer window
* [Fix] Fixed occasional rupt/energy waste when using move-to-cast
* [Fix] Fixed bug preventing GWToolbox from closing gracefully when closing GW window
* [Fix] Fixed right click not always working when clicking on an item
* [Fix] Fixed bug that showed the bulk buy option when using materials window whilst ctrl is held

## Version 4.7.1

* [New] Double click to send items to trade window when trade is open; works with material storage and chest items
  without having to withdraw them
* [New] Added option to move entire stacks to trade window by default
* [New] Ctrl + click working on material storage pane
* [New] Added option to block animations for bottle rockets, party poppers, transmogs, snowmen and sweet points
* [New] Right click context menu for materials shows option to store all into chest
* [Minor] Taking a screenshot in-game will copy to clipboard
* [Minor] Screenshot filename in chat opens the screenshot directory
* [Minor] Hide toolbox on world map
* [Minor] Added setting to set default minimap agent shape
* [Minor] Added Select All" to salvage dialog
* [Minor] Removed URL for daily quests from chat window
* [Minor] Right clicking items also opens context menu
* [Fix] Fixed a bug preventing toolbox from reacting to window focussing mouse click
* [Fix] Fixed bug preventing `/tp kama ae1` from travelling to district 1
* [Fix] Fixed bug causing objectives to start before timer was reset

## Version 4.6

* [New] Added `/herobuild` command to load hero teambuild
* [New] Timer improvements and new options.
* [Fix] Fixed a crash bug with the objective timer in Deep

## Version 4.5

* [Fix] Fixed a crash issue with withdrawing gold from chest
* [Fix] Fixed some issues with the objective timer
* [Fix] Fixed some issues with `/reinvite`

## Version 4.4

* [New] Timer and objective timer now tracks real-time since (first) loading screen. Added options to have the old
  behavior.
* [New] Added more detailed timers for DoA in the objective timer.
* [New] Added option to hide player speech bubbles
* [New] Added /reinvite command - use when targetting someone in your party window to reinvite player/hero/henchman
* [New] Added instance type option for hotkeys (explorable/outpost)
* [New] Added option to block messages from chat channels that you have turned off in-game
* [New] QoL fix to allow hero flagging hotkeys even if you have GW compass disabled
* [New] Added option to attach bond monitor to party window to avoid having to move/resize it manually
* [New] Added option to attach damage monitor to party window to avoid having to move/resize it manually
* [New] Added option to attach skillbar widget to skillbar to avoid having to move/resize it manually
* [Minor] Ctrl + click from storage to inventory tops up any existing stack instead of moving entire stack
* [Fix] Fixed bug preventing chat filter form blocking some player title achievement messages
* [Fix] Fixed bug with flagging hotkeys/buttons not working properly after an initial flagging action

## Version 4.3

* [New] GWToolbox now saves ImGui window positions into Layouts.ini - if you bork up your window size, just "Load Now"
  to fix it
* [New] Target nearest item (default `;`) will avoid targeting a chest if there are non-green assigned items next to it
* [New] Added more visibiltiy over GW's "Auto target ID" - minimap highlights friendly NPCs, items and gadgets to show
  what pressing space will do
* [Minor] Added `/tick` command
* [Minor] Stopped enhanced move-to-cast from double-calling a target
* [Minor] Lockpicks are now identified as "rare" items for purposes of the chat filters
* [Minor] Removed hint text relating to being able to `/salvage all`, as this no longer works
* [Minor] Added "Load Defaults" for minimap settings that didn't have any
* [Minor] Reverse camera button also reverses minimap
* [Minor] Fixed an issue stopping toolbox from storing full item stacks with ctrl-click when the stack is split across
  more than 1 receiving slot
* [Fix] Fixed twitch emotes causing crash
* [Fix] Fixed hero flagging not always working
* [Fix] Re-enabled tick as toggle
* [Fix] Fixed issues with certain alcohol types not triggering alcohol timer correctly
* [Fix] Fixed issue with friend list widget layout when viewing more than 1 column on-screen
* [Fix] Fixed crash when using enhanced move-to-cast just as an enemy (or ally) becomes untargetable
* [Fix] Fixed bug causing windows to open only partially on-screen for the first time due to recent ImGui update
* [Fix] GWToolbox.exe 2.1.0.0 no longer shows console on-screen when launching

## Version 4.2

* [New] Support for multi-column skillbar layouts in the skillbar widget
* [New] Modified launcher to show available GW instances that don't have a character name but do have an email address (
  e.g. login window)
* [Minor] Fixed slow map load times due to new icons
* [Minor] Changed look and feel of nested dropdowns to make them easier to click on
* [Minor] Changed ordering of "enabled features" in settings window
* [Minor] Revisited skillbar widget settings
* [Minor] All color picker swatches now also display transparency alpha channel
* [Minor] Flag All option now available if you're able to control the heroes/henchmen of a disconnected party member
* [Fix] Fixed not being able to move around when camera is unlocked and camera smoothing is disabled
* [Fix] Fixed bug with effects lasting > 180 seconds now showing duration on effect monitor
* [Fix] Fixed various issues relating to flagging heroes in minimap
* [Fix] Fixed some missing window options for Trade Window
* [Fix] Fixed potential crashes in health widget and travel widget relating to fetching map names
* [Fix] Re-fixed click to move on minimap when autorunning after recent GW update
* [Fix] Fixed issue with alcohol not being popped at the right time
* [Fix] Fixed bug preventing hero flagging when observing another player whilst dead

## Version 4.1

* [Fix] Fixed GWToolbox not working for Windows 7/8 users
* [Fix] Fixed wrong character name in window title
* [Fix] Re-fixed click to move on minimap when autorunning after recent GW update
* [Fix] Fixed wrong icon for faction leaderboard in toolbox main window
* [Fix] Fixed "Hello (null)!" message when starting toolbox without being in a map

## Version 4.0

* [New] Added option to improve move-to-cast to better avoid getting aggro when auto-moving to cast range for a spell
* [New] Updated icons for all widgets and windows
* [New] Configurable minimap range circle thickness
* [New] Minimap can now be toggled between square and circular (default circular)
* [New] Added skillbar timer widget, shows time until skill is recharged in an overlay, among other things
* [New] Added `/hero <attack|guard|avoid>` command
* [New] Added hero flagging hotkey - allows hero formations
* [New] Added res aggro and chain aggro ranges to minimap
* [New] Added whisper redirect for all players, not just friends
* [New] Extended `/enter` chat command to trigger challenge mission entries, option to cancel during a countdown
* [New] Hero builds not include option to show/hide hero panel, and change behaviour on load
* [New] Added `/tp <window_name> [hide|show|mini|maxi]` command
* [New] Added option to disable/enable camera smoothing in-game
* [New] Added option to disable/enable minimap smoothing to match compass smoothing
* [New] Added custom polygon option to minimap, with option to color enemies within the polygon differently
* [New] Added `/tb save` and `/tb load`
* [New] Added Teamspeak module, `/ts` to send connected server info to chat
* [Minor] Better crash reporting with issues related to ImGui
* [Minor] Added item model_id to info window
* [Minor] Added tick toggle hotkey
* [Minor] Added background color option to minimap
* [Minor] Re-added configurable modifiers for minimap clicks (e.g. change ctrl + click behaviour)
* [Minor] Prevent weapon set items from being auto salvaged via context menu
* [Minor] Switched project to use CMake for development
* [Minor] Typo fixes
* [Minor] Added Ben Wolfson to special NPC list
* [Minor] Deferred option loading for objective timer and friend list to avoid slow toolbox start time
* [Minor] Disable `/resignlog` in an outpost
* [Minor] Minimap now responds to compass flagging
* [Minor] Added option to consider materials in storage when buying materials for cons via Materials Window
* [Fix] Fixed crash with alcohol widget if no alcohol has ever been used
* [Fix] Fixed bug preventing bond widget showing on screen if effect array is empty
* [Fix] Fixed infinite loop when trying to update toolbox causing crash on closing GW
* [Fix] Fixed a bunch of settings not being loaded/saved correctly
* [Fix] Fixed bug causing minimap to highlight BigCircle agents
* [Fix] Fixed `/tp deep` and `/tp urgoz` not working when in an explorable with disconnected players
* [Fix] Fixed issue preventing toolbox from loading if Font.ttf is not found
* [Fix] Fixed a crash caused by damage monitor when target isn't found in memory
* [Fix] Fixed minimap click-to-move and move hotkeys from working correctly whilst auto running
* [Fix] Fixed Pahnai salad triggering alcohol timer
* [Fix] Fixed discord status updating with wrong character when viewing another party member whilst dead
* [Fix] Fixed issues sending and receiving Twitch messages in chat with `<` and `>` characters
* [Fix] Fixed bond monitor showing bonds on your player that you didn't cast
* [Fix] Fixed a crash when trying to travel to embark beach without it unlocked via `/tp` command

## Version 3.8.1

* [New] Added DoA cave timer to timer widget
* [Minor] Removed salvage/identify chat commands
* [Minor] Hotkeys will now only trigger if GW window is in focus
* [Minor] Some chat commands will now only trigger if GW window is in focus
* [Minor] Hide bonds widget when no relevent skill is equipped
* [Minor] Added Toolbox version information to DLL properties
* [Minor] Modified runtime assertions to crash and create a minidump
* [Fix] Fixed bug causing Toolbox to set window title even if the setting was off
* [Fix] Fixed bug showing resizable option for damage monitor
* [Fix] Fixed bug preventing minimap hero flagging when mouse clickthrough is enabled
* [Fix] Fixed flickering minimap drawings when timeout is reached
* [Fix] Fixed potential crash when viewing advanced item info in InfoWindow
* [Fix] Fixed buffer overflow crash when moving district in Deep/Urgoz
* [Fix] Fixed crash when closing Guild Wars in Windows 8

## Version 3.7

* [Fix] Fixed bug preventing materials from being ctrl+clicked to store when storage is > 250
* [Fix] Fixed crashes when using `/useskill`
* [Fix] Fixed crashes when observing PvP matches
* [Fix] Fixed crash when entering Slavers' Exile dungeon
* [Minor] Added `/tp kc` for Kaineng Center

## Version 3.6

* [New] Added dungeons to objective timer
* [New] Added refrains to bond monitor
* [New] Added wiki buttons to items in the salvage window
* [New] Added auto-target highlighting to toolbox minimap when no current target is selected
* [New] Added option to show/hide hero panels when loading hero builds
* [New] Added Signpost and Item targeting to target hotkey
* [New] Added `/target item 123`, `/target gadget 123`, `/target 123` commands
* [New] Added option to hide build window(s) when entering an explorable area
* [New] Added option to hide settings when entering an explorable area
* [New] Added option to only show 1 teambuild at a time
* [New] Added options to hide dungeon chest popup
* [New] Added option to stop screen shake on environmental effects or skills like Aftershock
* [Minor] Crash dumps now write to /crashes folder
* [Minor] Added scroll icon to Urgoz/Deep in Travel window
* [Minor] Don't maintain Trade chat connection if trade channel is turned off in-game
* [Minor] Disable native chat timestamps in-game if toolbox timestamps are enabled
* [Fix] Fixed layout bugs with Twitch module
* [Fix] Fixed bug preventing zooming out when in first person view
* [Fix] Crash/disconnect when trying to close GWToolbox when minimap is enabled
* [Fix] Fixed bug when using `/tp` to go to the wilds
* [Fix] Fixed builds not loading correctly on heros when loading from Hero Builds window
* [Fix] Fixed `Show past runs` not loading setting from file
* [Fix] Fixed crash when triggering drop/use buff hotkey via UI
* [Fix] Fixed crash when triggering open xunlai chest hotkey via UI
* [Fix] Ensure Toolbox window is visible on first run
* [Fix] Fixed quantity calculation bug when buying Res scrolls via Materials window
* [Fix] Fixed zero health bug on some mobs caused by a bug in Party Window module
* [Fix] Fixed bug preventing "show close button" settings from being available for tb windows
* [Fix] Ignore perfect salvage kits when using the salvage feature

## Version 3.4.2

* [Fix] Reverted custom markers appearing in outposts. Fault Misty.

## Version 3.4

* [New] Changed all color inputs to use a slightly different control; now able to click on the color swatch to choose
  instead of inputting RGBA manually
* [New] Added available dialog IDs to dialog section of info window when talking to an NPC
* [New] Added color thresholds to health widget and distance widget
* [New] Modified/tidied up "Settings" window to make stuff easier to find, see following changes:
* [Minor] Merged "Chat Filter" section into "Chat Settings" section
* [Minor] Merged "Inventory Management" section into "Inventory Settings" section
* [Minor] Merged "Toolbox" section into "Toolbox Settings" section
* [Minor] Merged "Party Window" section into "Party Settings" section
* [Minor] Moved party related function from "Game Settings" into "Party Settings"
* [Minor] Copied lunar and alcohol related settings from "Pcons" into "Game Settings"
* [Minor] Moved chat related options from "Game Settings" into "Chat Settings"
* [Minor] Merged "Discord" and "Twitch" sections into "Third Party Integration" section
* [Minor] Alphabetised all window and widget sections inside "Settings" window
* [Minor] Alphabetised all module checkboxes inside "Toolbox Settings" section, set into columns to better use space
* [Minor] Moved inventory related options from "Game Settings" into "Inventory Settings"
* [Minor] Added chat filter checkbox for "Not enough energy/adrenaline" messages
* [Fix] Fixed bug preventing "show enable" pcons button to load setting from file
* [Fix] Fixed bug preventing custom minimap markers in outposts
* [Fix] Fixed potential crash when cancelling salvage process
* [Fix] Fixed trophies not appearing as salvage options
* [Fix] Fixed bug preventing hero builds being sent to chat in explorable areas
* [Fix] Fixed a bug causing alcohol to be spammed when the alcohol widget is disabled in toolbox

## Version 3.2

* [New] Added DirectX distributable check inside GWToolbox at runtime; will now display a message with a link to the
  DirectX download page instead of just not launching at all.
* [New] Added option to hide bond monitor in outpost (default showing)
* [New] Added option to save objective timer runs to disk (default save)
* [New] Added option to hide date/time of objective timer runs (default hidden)
* [New] Added option to hide runs from previous days (default hidden)
* [Minor] Don't maintain Trade Chat websocket connection when the window is collapsed
* [Minor] Objective timer runs now save to `%localappdata%/GWToolboxpp/runs` to avoid cluttering the main folder
* [Minor] Added option to only use superior salvage kits when using `/salvage` command
* [Minor] Added on-hover item descriptions to "Salvage all?" dialog
* [Minor] Removed extra new line when `/tp` error message is displayed in chat
* [Minor] Fixed a display bug in minimap aor effect colors showing as RGBA instead of ARGB
* [Minor] Don't print target hotkey to emote chat by default
* [Minor] Removed option to swap functionality of Ctrl + Click on minimap; caused issues when shift was held
* [Minor] Disable Pcons on map change set to off by default
* [Minor] Pcon refillers hidden by default
* [Minor] Added option to hide city pcons in explorable areas (default visible)
* [Minor] Removed DoA snakes from default party window NPCs
* [Fix] Re-added in-game option to manually check for updates
* [Fix] Fixed `auto age2 on /age` setting being the same as `auto /age2 on vanquish` setting
* [Fix] Fixed bug causing salvage all process to only salvage the first item in a stack
* [Fix] Fixed bug causing identify blue/purple/gold to identify other rarities
* [Fix] Fixed bug causing salvage all crash when inventory is full
* [Fix] Fixed bug causing salvage all to identify unsalvagable trophies as salvagable
* [Fix] Fixed potential crash when displaying the "Salvage all?" dialog
* [Fix] Fixed crash when adding a new custom minimap agent whilst the matching NPC is within range.
* [Fix] Fixed IRC timeout after 3 minutes when connected to Twitch

## Version 3.1

* [Fix] Fix bug where the launcher would ask everytime to download the toolbox.

## Version 3.0

* [New] Merged [3vcloud](https://github.com/3vcloud) fork and added him as maintainer to GWToolbox. The following
  changes are made to GWToolbox.
* [New] `/loadbuild` command added, allows player to load builds from the GWToolbox Builds window by name or build code.
  See help section of GWToolbox in-game for more info.
* [New] `/pingitem` command added, allows player to ping any currently equipped item. See help section of GWToolbox
  in-game for more info.
* [New] `/transmo` command updated to allow players to transform into a list of pre-defined NPCs by name instead of just
  the one target. "/transmo reset" will remove the current NPC skin on the player. See help section of GWToolbox in-game
  for more info.
* [New] `/transmoparty` command added, similar syntax to `/transmo`.
* [New] `/transmotarget` command added, similar syntax to `/transmo`.
* [New] `/dance` adds Collector's Edition glow to player hands.
* [New] `/dancenew` on Factions/NF professions shows Collector's Edition dance emote instead of standard one.
* [New] Added "Check for Updates" button to Toolbox Settings section. If enabled, it will auto-check every 10 minutes
  instead of just the first load.
* [New] Added "Emotes" and "Other" to Chat Colors section of Game Settings.
* [New] Added "show alias on whisper" to Friend List window, adds player alias in brackets when sending or receiving a
  whisper (default false).
* [New] Added "You gain x faction" chat filter option.
* [New] Added `/addfriend <character_name>` and `/removefriend <character_name|alias>` chat commands.
* [New] Added `/online`, `/away`, `/busy`, `/dnd`, `/offline` chat commands - see Help section for details.
* [New] Added `/target hos` and `/target ee` commands, see help section for info.
* [New] Added 24h Deep module - use /deep24h command to toggle.
* [New] Added `/identify all`, `/identify blue`, `/identify purple`, `/identify gold` chat commands.
* [New] Added `/pc <search_term>` chat command to do a price check from chat.
* [New] Added `/salvage all`, `/salvage blue`, `/salvage purple` chat commands.
* [New] Added ability to view a player's guild info via Target section of Info Window.
* [New] Added AoE circles for Maelstrom, Chaos storm, Lava font, Savannah heat, Breath of fire, Bed of coals, Churning
  earth.
* [New] Added auto-accept party invites when ticked option for faster party reorder.
* [New] Added auto-accept party join requests when ticked option for faster party reorder.
* [New] Added boss by profession color to Minimap.
* [New] Added challenge mission chat filter option.
* [New] Added ctrl + click context menu to Salvage and ID kits - allows user to salvage/identify groups of items at
  once.
* [New] Added Flame Trap, Spike Trap and Barbed Trap to aoe effects on minimap.
* [New] Added option in Game Settings to change Guild Wars window title to name of current character.
* [New] Added option to add player number to player names in explorable areas.
* [New] Added option to hide bonds, health, party damage and instance timer widgets in outpost.
* [New] Added option to show hidden NPCs on Minimap.
* [New] Added option to skip entering character name when donating faction.
* [New] Added option to trigger a hotkey on entering explorable/outpost.
* [New] Added pcons per character option, default turned on.
* [New] Added pcons to GWToolbox Builds window; pcons can now be assigned to a particular build and auto-enabled when
  loaded.
* [New] Added seconds to the clock widget.
* [New] Added spirit timers to Timer widget; default is EoE and QZ. Other spirit timers available in settings.
* [New] Automatic `/age` on vanquish option.
* [New] Automatic `/age2` on `/age` option.
* [New] Better crash handling; more GWToolbox related crashes will be caught and dumped in the GWToolboxpp folder, and
  will show a message on-screen.
* [New] Ctrl + enter to whisper targeted player.
* [New] Friend List window/module added.
* [New] Modified trade alerts; added option to only show trade alerts in chat when in Kamadan ae1.
* [New] Objective timer now saves runs to disk in json format, and auto-collapses previous runs when a new one starts.
* [New] Support for Chinese character set; add "Font_ChineseTraditional.ttf" to GWToolboxpp folder to load
  automatically.
* [New] Support for Japanese character set; add "Font_Japanese.ttf" to GWToolboxpp folder to load automatically.
* [New] Support for Korean character set; add "Font_Korean.ttf" to GWToolboxpp folder to load automatically.
* [New] Support for Russian character set; add "Font_Cyrillic.ttf" to GWToolboxpp folder to load automatically.
* [New] Trade Window changes: removed dependency on kamadan.decltype.org - players can now use this window as normal
  when in Kamadan ae1 even if decltype.org stops working.
* [New] Trade window now uses [https://kamadan.gwtoolbox.com](https://kamadan.gwtoolbox.com) for incoming trade chat.
  Rebased this module to be similar to vanilla.
* [New] Updater module re-enabled; will now give update notifications for this version of toolbox.
* [Minor] `/tb <window_name>` now matches partial window names.
* [Minor] `/tp gh` and `/gh` now check whether you're already in GH before leaving/entering as applicable.
* [Minor] Added "morah" and "surmia" `/tp` commands.
* [Minor] Added client-side checks before trying to travel e.g. same district, to avoid the need for packet sending.
* [Minor] Added current online status to top of friend list.
* [Minor] Added daily quest chat command help section.
* [Minor] Added date/time to headers in Objective timer, and [Failed] to identify failed runs.
* [Minor] Added debug info about current camera position to info window.
* [Minor] Added option to hide friends list when in outpost/explorable.
* [Minor] Added option to only show alcohol widget when using alcohol.
* [Minor] Added option to toggle ctrl + click functionality on minimap. (e.g. ctrl + click to ping, click to target)
* [Minor] Changed `/pingitem` and `/armor` descriptions to include armor rating, infused and +1 stacking attribute if
  applicable.
* [Minor] Fixed `/tp` errors not always displaying on-screen.
* [Minor] Fixed a bug causing some trade messages to be blocked in Kamadan when filtered using the trade window.
* [Minor] Friend list is now amended when saved, not overwritten. This allows multiple accounts to maintain details
  about mutual friends.
* [Minor] Hide `/deep24h` setting from settings window when not enabled.
* [Minor] Performance tweaks and housekeeping for chat filters.
* [Minor] Performance tweaks to resign log and trade window, removed some redundant code blocks.
* [Minor] Remove "I'm wielding" text when pinging weapons with GWToolbox.
* [Minor] Removed "n platinum, n gold" from pinged item descriptions.
* [Minor] Removed armor descriptions when using `/pingitem` command. Will add headpiece +1 info in a later release.
* [Minor] Removed threading code from Friend list, a bit more stable now.
* [Minor] Removed threading code with refilling pcons, a bit more stable now.
* [Minor] Reverted Trade Window to vanilla 2.27. Tweaks to layout widths, fixed bug when trying to whisper player's with
  unicode chars in their name.
* [Minor] Stability changes and shutdown fixes.
* [Minor] Stability/failover changes for Updater module. Will update current dll wherever it is on disk, not just from
  GWToolboxpp folder.
* [Fix] Adjusted AoE range for churning earth from adjacent to nearby.
* [Fix] Fixed a crash when trying to click on Minimap whilst observing PvP matches.
* [Fix] Fixed an issue that didn't do a fresh reload from ini file when clicking "Load Now" in tb settings.
* [Fix] Fixed issues with loading and saving to file.
* [Fix] Fixed trade alerts by regex not working.
* [Fix] Fixes resign log not working when player numbers are turned on in an explorable area.
* [Fix] Reduced flashing GW window spam when being invited to a party.

## Version 2.35

* [Fix] Fixes following April 22 update.

## Version 2.34

* [Fix] Fix crashes with enemies count in info window.

## Version 2.33

* [Fix] Fix crashes when trying to drop gold coins.
* [Fix] Fix a long due bug that caused random crashes, often when using the minimap.

## Version 2.32

* [Fix] Fix crashes caused because of bad header values.

## Version 2.31

* [Fix] Fixes following February 14 update.

## Version 2.30

* [Fix] Fix bug with launcher asking to download every time.
* [Fix] Main window options are now accessible again.
* [Fix] Fixed crash dump generation.

## Version 2.29

* [New] Added Discord 'Rich Presence' integration.
* [Fix] Fixes following December 13th update.
* [Fix] Pcons are not used in cinematic anymore.
* [Minor] Minor improvements to `/tp <town name>` command.
* [Minor] Guild Wars will ask permission to travel when in a group with other players.
* [Minor] Vanquish Widget can now be ctrl+clicked to print the vanquish information to group chat.
* [Minor] Now, '/resignlog' only prints name of players who didn't resigned yet.

## Version 2.27

* [New] Added support for adrenaline skill with /useskill command.
* [New] Added /resignlog command.
* [New] You can now use the command /tp and /to with the prefix of an outpost to teleport to the outpost.
* [Fix] Reduced the connection spams to kamadan.decltype.org when the site is down.
* [Fix] Fixed bug when game process name wasn't "Gw.exe".
* [Fix] Fixed bug related to player status introduced in recent game update.
* [Minor] Several improvements in GWCA and updated 3rd party libraries.

## Version 2.26

* [Fix] Fixed bug with friend status message.

## Version 2.25

* [New] Added option to disable minimap mouse capture in outpost.
* [Fix] Fixed bugs related to GW June 12th update.

## Version 2.24

* [Fix] Fixed several crash bugs related to GW May 1st update.
* [Note] Toolbox borderless functionality is current disabled. It might be fixed or removed in the future. For now,
  please use the in-game borderless that you can find in GW Options -> Graphics -> Resolution.

## Version 2.23

* [New] Added an option to disable the prompt when selling green and gold items.
* [New] Added an option to show a notification when a friend comes online or goes offline.
* [Fix] Fixed ctrl+click with new storage panels.
* [Fix] Fixed bug when selling rare materials with a quantity smaller than 10.
* [Minor] Extended `/flag` command to flag at a given coordinate.
* [Minor] Added more bosses to the minimap.
* [Minor] Added map ids of the event versions of Kamadan to disable the trade chat.

## Version 2.22.1

* [Fix] Material buying and auto-manage gold

## Version 2.22

* [Fix] General fixes for the February 5th update.
* [Fix] Pcons not finding proper quantities
* [Fix] Ctrl+Click storage/inventory item quick-move

## Version 2.21

* [Fix] Added Year of the Pig lunars to lunar pop list.
* [New] Added an option to ctrl+click on target health (widget) to print it.

## Version 2.20

* [Fix] Fixed a bug with the bond monitor.
* [New] The old `click to use` option in bond monitor is now split into `click to cast` and `click to drop`.
* [New] `Item not found` message will now show in the Emotes chat channel.
* [New] `/afk` will now remove the message set by `/afk message`.
* [New] Added an option to not set normal or hard mode when loading hero builds.

## Version 2.19

* [New] Reapply Title hotkey now applies the appropriate title for the area, not just Lightbringer title.
* [New] Added an option to allow mouse clickthrough in the minimap.
* [New] Added an optional timer for dungeon traps.
* [Fix] Fixed a bug where toolbox would consider "Alt" key down after alt-tabbing.
* [Fix] Kegs now are correctly counted in the alcohol counter.
* [Fix] Quest marker animation now adapts to the framerate.
* [Fix] Removed Deep and Urgoz travel buttons, as they are not longer possible.
* [Fix] Fixed bug with bond monitor where it would not update to party size.
* [Fix] Fixed bug where Jora and Keiran were inversed in hero builds.

## Version 2.18

* [New] `/tb`, `/hide` and `/show` do not require quotes for windows with multiple names.
* [New] Added an option (in Game Settings) to only show non-learned skills when using a tome.
* [New] Added an afk message to `/afk <message>`. Toolbox will automatically reply with that message if you get PMd
  while afk.
* [New] Toolbox will now not render during cinematics.
* [New] Added an option to automatically skip cinematics.
* [New] Added an option to alt+click on the minimap to move to that location.
* [New] Added an option to reduce the visual impact in the minimap when agents get spam pinged.
* [New] Added an optional timer for Deep Aspects. You can enable it in Timer settings.
* [Fix] Fixed a bug where the bond monitor would not properly update the party size.
* [Fix] Fixed a bug where toolbox could only control 7 heroes.
* [Fix] Fixed the Dhuum start trigger in the Objective Timer.
* [Fix] Fixed bug where Recall line would not know where to go after your Recall target despawned.

## Version 2.17

* [New] Options to change game messages color. (Under GameSettings)
* [Fix] The "x" in Objective Timer will now delete the record.
* [Fix] Crash bug when zoning into an explorable.
* [Fix] Bug were Materials window wouldn't save his settings.
* [Minor] You can now choose which column to show in Objective Timer.

## Version 2.16

* [New] Objective timer for DoA, UW, FoW
* [New] Option to automatically withdraw and deposit gold while buying materials. (disable by default)
* [New] Option to ctrl+click on instance timer to `/age`. (disable by default)
* [New] Command `/resize width height` to resize Guild Wars window. (Only works with borderless)
* [Fix] Bug were GWToolbox UI was reseted when opening Guild Wars.
* [Fix] Materials window won't stop buying materials anymore.
* [Fix] Bug with "Tick is a toggle" that required a restart to work.
* [Fix] Bug where toolbox wouldn't get input if UI was disable.
* [Fix] "All flag" will be shown even if you only have henchmans in your group.
* [Minor] Chat timestamps will work for older messages. (pre-inject)
* [Minor] The real name of mercenary hero will be used in hero builds instead of "Mercenary Hero X".

## Version 2.15

* [Fix] Fixed toolbox functionality after June 07 2018 game update.
* [New] GWToolbox will hide itself if you hide the game user interface. Will also work with "Shift+Print Screen".
* [New] You can now send whisper with hotkeys. In the message text field use the format: ```<target name>,<message>```.

## Version 2.14

* [Fix] Fixed toolbox functionality after May 9 2018 game update.
* [Fix] Fixed bug with ctrl+click & dyes.

## Version 2.13

* [Fix] Fixed toolbox functionality after May 9 2018 game update.
* [New] The damage report will now print the names of the npcs.
* [Minor] You can now use iso alpha 2 country codes for district with the command `/tp`.
* [Minor] You can now target player with the command `/target "Player Name"`. (with quotes)

## Version 2.12.1

* [Fix] Removed Borderless Windowed mode, use official implementation instead :)
* [Fix] Fixed crash bug on toolbox start.

## Version 2.12

* [Fix] Fixed toolbox functionality after April 30 2018 game update.
* [New] Added an option in the chat filter to match messages with regular expressions.
* [New] Improved custom agent rendering functionality.
* [Fix] Empty lines in the chat filter will not ignore everything any more.

## Version 2.11

* [New] Added the option to set custom color for specific agents in the minimap.
* [Fix] Fixed toolbox functionality after April 23 2018 game update.
* [Fix] Improved overall robustness.
* [Fix] Improved ctrl+click (move items) behaviors.

## Version 2.10

* [Fix] Fixed toolbox functionality after April 2 2018 game update.

## Version 2.9

* [Fix] Fixed toolbox functionality after March 23 2018 game update.
* [New] Added a new Trade chat window containing Kamadan Trade Chat. Powered by `https://kamadan.decltype.org/`.
* [New] Added a Soul Tormentor counter to the Info window.
* [New] Improved camera unlock movement functionality and added an option to keep camera height fixed while moving.
* [New] Minimap targeting (Control+Click) now ignores all but the targetable minipets.
* [New] Added an option to move items to/from chest by Control+click.
* [New] Added an option to maintain `/cam fov` after a map change.
* [New] Each `/useskill` will now reset the skills to use, not add to the previous ones.
* [Fix] Fixed `/flag` functionality. Added `/flag all` and `/flag clear`.
* [Fix] Fixed a bug where hero flags would not show in the minimap. Reduced size of the circle of individual hero flag.
* [Fix] Fixed a bug where settings would not be loaded/saved properly on systems with a username containing non-standard
  characters.
* [Fix] Fixed a bug where pcons would sometimes not be used if the player had no other effects.
* [Fix] Fixed a crash bug when sending Hero Builds to <No Hero>.

## Version 2.8

* [Fix] Fixed a crash bug in the hero build window.

## Version 2.7

* [New] Can now omit the town in `/tp [town] [district] to change district.
* [Fix] Fixed the "Close other windows..." option.

## Version 2.6

* [New] You can now add or remove any window to the main toolbox window - check Settings -> Toolbox Settings.
* [New] Added a new Window to create and load hero team builds.
* [New] Added support for the new Lunars (year of the dog).
* [New] Added cursor fix: mouse should no longer jump between monitors when right clicking.
* [New] You can now use multiple skills with `/useskill`.
* [New] Added rings of fortune messages to the chat filter.
* [Fix] Alcohol monitor is now only visible in explorable areas.
* [Fix] You can now once again set up hotkeys on mouse buttons x1 and x2 (forward and back).
* [Fix] Fixed various small issues.

## Version 2.5

* [Fix] Fixed bug where toolbox window positions would reset when restoring from an alt-tabbed fullscreen GW.

## Version 2.4

* [Fix] Fixed bug where GW would freeze when launching Toolbox while in fullscreen mode.

## Version 2.3

* [New] Added `/load <build name>` command to load builds from your saved templates.
* [New] Added an option to display chat message timestamps.
* [New] Added an option to retain chat history after changing map.
* [New] Added an option to restore GW window from mimized state and bring to focus when zoning into explorables.
* [New] Added an alcohol duration widget.
* [Fix] Fixed several minor bugs.

## Version 2.2

* [New] You can now /tp gh [tag] to any guild in your alliance.
* [New] Added options to make Guild Wars flash in the taskbar when invited to a party or when your party zones.
* [New] Added options to automatically set away after a delay and/or online when back.
* [New] "Use item" hotkey can now use items from the chest in outposts.
* [Fix] VQ counter now only appears in areas that can be vanquished.
* [Fix] /tp fav now starts counting at 1 instead of 0.
* [Fix] Automatically changing URLs to templates now also works in PMs.
* [Fix] Fixed bug where hotkeys would not save properly.
* [Fix] Quest marker will now appear correctly on the minimap.
* [Fix] Fixed several typos and minor issues.

## Version 2.1

In this patch we change the update server to GitHub and fix minor bugs from 2.0 and add a Vanquish counter.

* [New] Toolbox can now self-update (or not). Check the options in Settings->Toolbox Settings
* [New] Added a vanquish counter
* [New] /scwiki now accepts parameters, (e.g. /scwiki doa)
* [New] you can now /tp fav to any number of favorites (e.g. /tp fav5).
* [New] Added an option to flash your guild wars taskbar when receiving a private message
* [New] Added an option to automatically add [;xx] to links you write in chat, but only if they are in their own
  message!
* [Fix] Custom dialog now works properly
* [Fix] Fixed several typos and minor issues

## Version 2.0 - New interface

* [New] Rewrote interface
* [New] Materials Panel
* [New] Chat filter by content
* [New] Custom Minimap markers
* [New] Can completely disable individual toolbox features
* [New] Clock
* [New] Notepad

## Version 1.11

* [Minor] Added support for Year of the Rooster Lunars
* [Minor] Added lunar usage messages to the chat filter
* [Minor] Added “No one hears you…” message to the chat filter
* [Fix] Improved precision of drawings and pings on the minimap
* [Fix] Improved rendering order in the minimap, players should now be more visible

## Version 1.10

* [Fix] Toolbox and timer now show on top and handle clicks on top of the minimap

## Version 1.9 – Minimap Update

**IMPORTANT:** GWToolbox does no longer support GWMultiLaunch. Using GWToolbox on clients launched by GWMultiLaunch will
probably cause crashes or unexpected behavior. Check https://github.com/GregLando113/gwlauncher/releases for an
alternative.

* [New] Added minimap, more info here: tools.fbgmguild.com/gwtoolbox/info/minimap/
* [Minor] Edit Build panel will save whether it’s moved on top or not
* [Minor] Toolbox will now wait for you to log in into a character, so it can be launched early with no issues.
* [New] Added a hotkey for reapplying Lightbringer title (Execute… hotkey)
* [Fix] Toolbox will not make you pm Toolbox when you press delete after a Toolbox message. Toolbox won’t mind the lack
  of pms, don’t worry.
* [Fix] Fixed some crash bugs

## Version 1.8

* [Fix] Fixed a crash bug related to Borderless Window

## Version 1.7

* [New] Added an option to turn Guild Wars into Borderless fullscreen window.
* [New] Added a simple /useskill command to use a skill on recharge.
* [New] Added an option to hide server chat spam such as item drop, pick-up, 9-rings spam and “skills updated to pvp”.
* [New] Added an option to enable or disable Toolbox adjusting widget positions on window resize.
* [Minor] General user interface improvements.
* [Minor] Target hotkey will not target dead agents anymore (e.g. a dead Boo).
* [Minor] Added a few known ferry dialogs.

## Version 1.6

* [Minor] Added support for Lunars [Year of the Monkey]

## Version 1.5

* [Fix] /tp to ae1, ee1 and eg1 will actually port to district 1
* [Fix] Fixed bug where tb would crash on initialization in char selection screen
* [Minor] increased coindrop interval to 500ms (from 400)

## Version 1.4

* [New] Added chat commands
* [New] Added an option to enable or disable opening of template links
* [New] The “Tick” functionality in the default party window now acts as a toggle
* [New] Implemented an anchor system. Toolbox windows will stick to left/center/right and top/center/bottom when gw
  window is resized. Added a setting to enable or disable this functionality.
* [Minor] Party damage window now works with heroes
* [Fix] Party damage window now ignores damage inflicted to allies (e.g. from Life Bond)
* [Fix] Toolbox now properly resize its drawing area after a gw window resize

## Version 1.3

* [Fix] Better fix on crash bug by toggling pcons on loading and char selection screen, added flag in launcher to check
  update messages

## Version 1.2

* [Fix] Fixed a problem with enabling pcons while on a loading screen crashing the client

## Version 1.1

* [New] Toolbox will now detect GWA2 on launch and notify the user instead of crashing the client
* [Fix] Fixed bug where toolbox would not save an empty build or template

## Version 1.0

First GWToolbox++ Release! Rewrote Toolbox from AutoIt to C++ with in-game rendering. Reimplemented most existing
features with several improvements.

* [New] Pcons
* [New] Hotkeys
* [New] Builds
* [New] Fast Travel
* [New] Dialogs
* [New] Info, Distance, Health, Timer

[back](./)
