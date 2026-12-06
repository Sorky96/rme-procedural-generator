# Generator configuration

Open **Map → Generate terrain…**. The tables give the initial dialog values before choosing a profile, biome or preset. If a compatible local history version is already active, the dialog restores that version and selects Natural surface on open. A brush default is a preferred name. Availability and valid brush variants depend on the loaded client. If a preference is missing, the usual fallback is the first compatible brush. Cave entrance, exit, ground and wall, campfire and bridge can start empty when their preferred names are missing. Brush fields accept a name from the appropriate client catalog. Checkboxes are on or off.

## Area, terrain and biomes

| Control | Default | Range and effect |
|---|---|---|
| `terrain-sections` | Area | Selects `Area`, `Terrain`, `Biomes`, `Structures`, `Decoration`, `Reference Style`, `Advanced` or `Validation`. |
| `terrain-scope` | Empty rectangle | Empty rectangle uses coordinates below. Current selection uses exact tile membership on one floor, including holes in the selection bounds as exclusions. |
| `terrain-x`, `terrain-y` | 100 each | 0–65535 each. Rectangle origin. The complete rectangle must be in bounds. |
| `terrain-z` | 7 | 0–15. Rectangle floor. Lower numbers are above it. |
| `terrain-width`, `terrain-height` | 100 each | 1–2000 tiles each. The selection bounds have the same maximum side. |
| `terrain-seed` | 1729 | Decimal unsigned 64-bit integer, 0–18446744073709551615. Controls the reproducible random streams. |
| `terrain-seed-random` | Ready | Replaces the seed with a random one. Preview starts generation. |
| `terrain-style` | Classic (random mix) | Classic rolls a ground class per tile. Natural surface (lakes, rivers, rock) uses the landscape and optional feature passes. |
| `terrain-grass-weight`, `terrain-dirt-weight`, `terrain-water-weight` | 3, 2, 1 | Each 0–1000, with at least one positive. Relative chances for Classic. |
| `terrain-grass-brush`, `terrain-dirt-brush`, `terrain-water-brush` | grass, dirt, clear water | Ground brushes for the three classes. Natural surface uses the water brush for lakes and rivers. |
| `terrain-rock-brush`, `terrain-shore-brush` | rocky ground, sand | Natural surface rock and shore ground. |
| `terrain-smooth-beaches` | On | Runs two smoothing passes around lakes when enabled. |
| `terrain-biome` | Keep current settings | Temperate, Snow, Desert, Jungle or Swamp applies available ground and vegetation brushes and the biome's Classic weights. |
| `terrain-secondary-biome` | None | Same five biomes. Patches of Natural surface grass take the secondary ground and, if enabled, vegetation. |
| `terrain-secondary-share`, `terrain-secondary-share-slider` | 30% | Linked 0–100% controls. Uses remaining grass-mix capacity after learned mixes. |

## Natural surface features

| Control | Default | Range and effect |
|---|---|---|
| `terrain-path-length` | 0 | 0–400 skeleton cells per 65,536 cells. Zero disables trails. |
| `terrain-path-brush` | cobblestone | Ground for trails and camp clearings. |
| `terrain-ford-length` | 0 | 0–256 tiles. Maximum water span for a ford. Applies during base Natural surface generation even with Repair off, and during access repair when enabled. |
| `terrain-rock-passes` | Off | Allows paths to cross rock bands when path length is positive. |
| `terrain-building-density`, `terrain-building-density-slider` | 0 | Linked 0–100 foundations per 65,536 cells. |
| `terrain-floor-brush` | stone floor | Ground for building and camp floors. |
| `terrain-walls`, `terrain-wall-brush` | Off, stone wall | Enables optional building walls and chooses the wall brush. |
| `terrain-doors`, `terrain-door-type` | Off, Normal door | Requires walls and a matching wall variant. Choices are Normal door, Locked door, Magic door, Quest door, Normal door (alt) and Archway. |
| `terrain-ruin-percent`, `terrain-ruin-percent-slider` | 0 | Linked 0–100% of buildings with wall gaps and no door. |
| `terrain-building-storeys` | Off | Adds an upper storey to eligible buildings with doors and at least 16 interior cells. Requires usable stairs and a free upper rectangle. |
| `terrain-upper-floor-percent`, `terrain-upper-floor-percent-slider` | 30 | Linked 0–100% of eligible buildings that gain an upper storey. |
| `terrain-building-stairs` | ramp | Floor-changing doodad for upper storeys. |
| `terrain-camp-count`, `terrain-campfire-brush` | 0, campfire | 0–50 camps per 65,536 cells. Optional doodad at each camp center. |
| `terrain-cave-entrances` | 0 | 0–20 per 65,536 cells. Generates cave space on z+1 around existing tiles. |
| `terrain-cave-entrance-style` | Rock face | Rock face uses a doodad against rock. Floor hole uses a floor-change ground brush. |
| `terrain-cave-entrance-brush` | cave enter | Entrance matching the chosen style. Switching to Floor hole prefers cave hole. |
| `terrain-cave-exit-brush` | ramp | Floor-changing doodad. Each variant has a floor-change tile, a tile above and at most one tail tile. |
| `terrain-cave-ground-brush`, `terrain-cave-wall-brush` | cave, mountain | Cave floor ground and wall band. The wall band accepts a wall brush or ground. |
| `terrain-cave-far-exits` | On | Adds an exit at the far end of each cave when possible. |
| `terrain-cave-door-corridors`, `terrain-cave-door-brush` | Off, stone wall | Adds narrow corridors with closed unlocked doors if a matching wall variant is available. |
| `terrain-building-dungeons` | Off | Requires caves, eligible buildings with doors and compatible dungeon brushes. Places walled rooms on the cave floor. |
| `terrain-dungeon-percent`, `terrain-dungeon-percent-slider` | 20 | Linked 0–100% of qualifying buildings that get a dungeon. |
| `terrain-dungeon-floor`, `terrain-dungeon-wall` | dark tiled stone floor, brick wall | Dungeon floor ground and wall brush. |
| `terrain-dungeon-stairs`, `terrain-dungeon-descent` | ramp, stairs down | Exit doodad below and north-facing floor-change-down ground inside the building. |
| `terrain-plateau-percent`, `terrain-plateau-percent-slider` | 10 | Linked 0–100% cap area. Zero disables mountains. Each cap uses the floor below as its base and requires an empty destination rectangle. |
| `terrain-mountain-passes` | 0 | 0–8 valleys through mountain rock. |
| `terrain-plateau-ground`, `terrain-plateau-cliff`, `terrain-plateau-ramp` | grass, mountain, ramp | Cap ground, cliff ground and floor-changing ramp doodad. |
| `terrain-plateau-levels` | 1 | 1–3 floors above the surface. |
| `terrain-vegetation` | Off | Enables trees, bushes and stones and applies the selected profile's decoration palettes for Grass, Dirt, Rock, Shore and Water where available. |
| `terrain-tree-brush`, `terrain-bush-brush`, `terrain-stone-brush` | trees, bushes, small rocks | Doodad brushes for eligible decoration cells. |
| `terrain-repair`, `terrain-bridge-brush` | On, bridge | Repairs access across floors with up to 64 repairs. Optional bridge wall brush provides walkable crossing ground. Empty uses sand fords. |
| `terrain-retry-seeds` | 0 | Setting range 0–16. Attempts per variant before fallback are capped at max(1, setting), counting the initial seed, so 0 and 1 both run only the initial seed. Retries happen only while a completed attempt leaves places unreachable; a preparation error ends the series. If the last attempt still leaves places unreachable and an alternate seed was used, the dialog rebuilds the initial seed once outside the cap, so the displayed attempt count can exceed it. |
| `terrain-protection-margin` | 0 | 0–8 tiles by Chebyshev distance around existing protected tiles, which are kept even at zero. |

## Profiles, presets, gallery and actions

| Control | Default | Range and effect |
|---|---|---|
| `terrain-profile`, `terrain-profile-details` | Built-in (manual settings), summary | Select a compatible local surface profile or built-in tuning. The read-only details show profile information and availability. Selecting a profile can reset related controls. |
| `terrain-archipelago`, `exemplarArchipelago` | Off | Available in Natural surface with an exemplar selected. For samples surrounded by sea, the default is one island per generation region. Enable this to repeat sample-sized islands. |
| `terrain-learn` | Ready when a compatible map is open | Opens **Learn from open map** to read surface samples and save a local profile or add reference data to a copy index. |
| `terrain-copy-index-choice`, `terrain-copy-index` | None, empty | Pick a local index or **Other file...** and enter its path. Natural surface checks similarity only with a valid index. |
| `terrain-candidate-count` | 4 | 1–16 Natural surface variants. Classic always generates one. |
| `terrain-preset`, `terrain-preset-name` | (none), empty | Load a local preset by name or enter a name to save. Names use 1–64 ASCII letters, digits, hyphens or underscores, excluding Windows device names. |
| `terrain-preset-save`, `terrain-preset-delete`, `terrain-confirm` | No action, confirmation when needed | Save current settings or delete the selected local preset. The confirmation asks before replacing or deleting a file. |
| `terrain-preview-image`, `terrain-preview-view` | Empty image, fitted view | Zoom with wheel or +/−, pan with drag or arrows, fit via double-click or 0. Read-only view label shows zoom. |
| `terrain-region` | No prepared area | Read-only area summary. |
| `terrain-preview-floor`, `terrain-preview-sprites` | Surface, On | Show a generated surface, cave or upper floor. Sprites replace minimap colors from 16 screen pixels per tile, when available. |
| `terrain-candidates`, `terrain-compare` | Empty gallery, None | Select a finished candidate and optionally compare it against another. |
| `terrain-candidate-progress` | 0 | Read-only count from zero to the requested variant count. |
| `terrain-statistics`, `terrain-warnings` | Empty | Read-only statistics and severity/message rows for the selected preview. |
| `terrain-feedback-note` | Empty | Optional note of up to 1024 UTF-8 bytes when saving feedback. |
| `terrain-approve`, `terrain-reject`, `terrain-adjust` | Disabled until appropriate candidate selected | Record approval, rejection or an adjusted local style version. Approve and Adjust require admissibility, and Adjust requires a base profile. |
| `terrain-history`, `terrain-rollback` | No local version selected until history is available | Pick and activate a compatible local version. History records are retained. |
| `client_label_` | Current loaded client, or no client | Read-only client compatibility label. |
| `building_storeys_hint_`, `cave_door_hint_`, `building_dungeons_hint_` | Blank at construction | Read-only dependency hints. They appear when the corresponding brush setup or prerequisite is missing. |
| `terrain-status` | Area prompt or no-map message | Read-only lifecycle and refusal messages. |
| `terrain-preview`, `terrain-validate`, `terrain-place`, `terrain-cancel` | Preview and Cancel initially available | Preview generates or reuses a series. Validate rechecks the prepared result. Place applies a current admissible candidate in one undoable action. Cancel stops an active series or closes the dialog. |

The dialog caps the rectangle at 4,000,000 cells and budgeted changes across five floors at 20,000,000. It estimates the joint preparation budget at 20 GiB and the commit budget at 24 GiB. Undo history has separate limits in **File → Preferences → General**.

## Core GenerationConfig

These are C++ defaults before any dialog or profile overrides. Core limits also depend on the supplied extent, mask, protection and budgets.

| Field | Default | Range and effect |
|---|---|---|
| `region` | Zero-initialized | Rectangle on one floor. |
| `x`, `y`, `z` | 0 each | Nonnegative signed 32-bit origin, within the supplied extent. |
| `width`, `height` | 0 each | Positive unsigned 32-bit dimensions at generation time. End coordinates must fit inside the extent and cell/output sizes must fit the budget. |
| `seed` | 0 | Any unsigned 64-bit integer. Seeds local random streams. |
| `grassWeight`, `dirtWeight`, `waterWeight` | 70, 20, 10 | Unsigned 32-bit relative weights. Sum must be positive for GroundRoll. |
| `algorithm` | GroundRoll | GroundRoll or Surface. Selects the core pipeline. |
| `vegetation` | false | Boolean. Enables decoration in Surface. |
| `protectionMargin` | 0 | 0–8 tiles. Extends protection in Surface. The core mask helper clamps larger values. |
| `surface` | SurfaceTuning defaults below | Surface-only landscape and feature settings. |
| `decor` | DecorTuning defaults below | Surface decoration probabilities when vegetation is enabled. |

| SurfaceTuning field | Default | Range and effect |
|---|---|---|
| `featureSize` | 24 | 1–4096 cells per coarsest noise lattice step. |
| `lakePermille` | 60 | 0–500‰ of the lowest cells initially selected as lake. |
| `minLakeCells` | 12 | Unsigned 32-bit threshold. Smaller connected lakes become land. |
| `riverCount` | 3 | 0–1024 sources selected from rock cells. |
| `minRiverLength` | 20 | Unsigned 32-bit minimum count of a river's own cells. Shorter rivers are dropped. |
| `shoreWidth` | 3 | 0–8 shore rings. The first is solid and outer rings are noise-shaped. |
| `rockPermille` | 80 | 0–500‰ target for the highest cells marked as rock. |
| `minRockCells` | 8 | Unsigned 32-bit threshold. Smaller connected rock patches become land. |
| `dirtPermille` | 300 | 0–1000‰ dry cells selected as dirt. |
| `transitionWidth` | 6000 | 0–32768 half-width of the grass/dirt dither band. |
| `meander` | 0 | 0–8 tiles of lateral river swing. |
| `islandPermille` | 0 | 0–900‰ open sea around land. Zero disables sea. |
| `cleanEdges` | 0 | 0 or 1. Removes single-cell spurs, strips and channels of lake and dirt. |
| `dirtSize` | 0 | 0–4096 cells per moisture lattice step. Zero uses twice feature size. |
| `pathLength`, `buildingDensity`, `fordLength` | 0 each | 0–400 trail skeleton cells or 0–100 foundations per 65,536 cells, and 0–256 tiles of crossing. |
| `rockPasses` | 0 | 0 or 1. Allows trails through rock bands. |
| `shoreSmoothing`, `shoreRadius` | 0 each | 0–4 majority-filter passes and 0–8 radius. An input radius of zero uses 3. |
| `repairReach` | 0 | 0 or 1. Enables reachability repair for the decorated multi-floor result. |
| `ruinFloorPercent`, `compoundPercent`, `ruinPercent` | 0 each | 0–100% each. Ruin floor retained (0 means all), adjacent foundations joined into halls, and buildings converted to ruins. |
| `campCount`, `caveEntrances` | 0 each | 0–50 camps and 0–20 cave entrances per 65,536 cells. |
| `caveEntranceStyle` | RockFace | RockFace or FloorHole, selecting the entrance geometry and brush class. |
| `plateauMinTop` | 0 | 0 disables plateaus, otherwise minimum 16–4096 cells. The dialog uses 64 when enabled. |
| `plateauLevels`, `plateauMaxPercent` | 1, 0 | 1–3 upper floors and 0–100% cap coverage. In the core, zero means unlimited coverage if plateaus are enabled. |
| `caveFarExits`, `caveDoorCorridors` | true, false | Booleans. Enable far exits and door corridors when caves are present. |
| `passes` | 0 | 0–8 mountain valleys. |
| `buildingStoreys`, `upperFloorPercent` | false, 30 | Boolean and 0–100% eligible coverage. Adds upper rooms above qualifying buildings. |
| `rockBlocks` | false | Boolean. Restricts POIs and cap ramps to land reachable from the start when rock is blocked. The adapter can infer blocking from client ground. |
| `buildingDungeons`, `dungeonPercent` | false, 20 | Boolean and 0–100% eligible coverage. Adds rooms on the cave floor below qualifying buildings. |

| DecorTuning field | Default | Range and effect |
|---|---|---|
| `treeScalePermille` | 1000 | 0–9000‰ multiplier for forest and clearing tree chances. |
| `waterTreePermille` | 0 | 0–1000‰ tree chance on eligible grass near water. |
| `bushPermille`, `waterBushPermille` | 40, 60 | 0–1000‰ bush chance on eligible grass away from or near water. |
| `dirtStonePermille`, `rockStonePermille` | 30, 80 | 0–1000‰ stone chance on eligible dirt away from rock or eligible cells near rock. |
| `clumpPermille` | 0 | 0–1000‰ modulation of grass tree and bush chances by smooth noise. |
| `shoreTreePermille` | 0 | 0–1000‰ tree chance on lake or river cells beside land. |

See [Formats](FORMATS.md) for what presets and learned profiles store and [Troubleshooting](TROUBLESHOOTING.md) for refusal messages.
