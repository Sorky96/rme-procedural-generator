# Procedural file formats

All formats below are text. The dialog looks for local profiles and indexes under the local data directory in `procedural/styles`, with presets under its `presets` subdirectory. Unsigned integers are decimal unless stated otherwise. `u32` and `u64` mean the full unsigned 32-bit and 64-bit ranges where no narrower range is given. A percentage uses 0–100, a per-mille share uses 0–1000, and a ppm share uses 0–1,000,000.

## Learned profile (.profile)

The first nonblank line must be `g4-profile/6`. Use tab-separated records and a final newline. The parser skips blank lines and accepts LF or CRLF. Unknown records, wrong column counts, duplicate singleton records, missing required records and invalid numeric syntax give `BadFormat`. A different `g4-profile/` version gives `UnsupportedSchema`. The loader limits files to 8 MiB and scans up to 64 profiles. A profile offered in the dialog needs matching client, exact OTB/DAT identity strings, floor 7 in the surface range, valid surface tuning and available named assets.

Open-map learning adds one optional `exemplar/1` record. Its single payload column contains a hexadecimal encoding of the following little-endian data in order.

1. Four unsigned 16-bit integers give width, height, ground count and label count.
2. Each ground gives a 16-bit server item ID, one byte of flags, a one-byte I53 natural class (0–4 or 255 for absent), and a 16-bit byte length followed by the name. Flags use bits 0 (brush), 1 (walkway) and 2 (blocking). The name is a brush name or `item <name>` and uses at most 256 bytes.
3. Each label gives a one-based 16-bit ground index and one byte with the item count in bits 0–5, a retained-border flag in bit 6 and a blocking-stack flag in bit 7. Up to 16 nonzero 16-bit server item IDs follow in stack order.
4. One 16-bit label index per cell follows in row-major order. Index zero marks an unsampled cell.
5. If the sample contains multi-cell footprints or walkways, one unsigned 24-bit index per cell follows in the same order. Zero marks an independent cell. A nonzero value is the one-based index of the first cell in that footprint.

Each rectangle is at most 512 × 512. A profile learned from several rectangles stacks them vertically with two empty rows between them. The combined grid allows up to 1,048,576 cells and the two dictionaries each allow up to 65,535 entries. The profile stores relative tile patterns and item IDs. Store learned profiles only where you are permitted to share that sample data. Profiles without this record retain their existing encoding and generation behavior.

Kind columns use this order for vectors and matrix columns. Natural kinds are `Grass`, `Dirt`, `Rock`, `Shore`, `Water`. The full set adds `Other`, `Unmapped`, `NoGround` in that order. Unrecognized or disallowed kinds give `UnknownKind` on kind-parsing rows. Explicitly empty required strings give `EmptyField` or `BadFormat` as indicated. Names and keys may contain spaces. Tabs and line breaks cannot be embedded in names.

| Record | Columns after the record tag, in order | Refusal or limit |
|---|---|---|
| `client` | Nonempty client identifier string | Required once. Empty gives `EmptyField`. |
| `level` | `surface` or `underground` | Required once. Other values give `BadFormat`. |
| `floors` | Signed integers `zMin`, `zMax`, inclusive | Required once. Ordered 0–7 for surface or 8–15 for underground. Out of range gives `InvalidRange`. |
| `assets` | `otb_sha256` or `dat_sha256`, then identity string | Each required once. Empty gives `EmptyField`. The parser accepts nonempty strings, and the loader compares them verbatim with the loaded assets. |
| `source` | Nonempty source alias, then weight 0–1000‰ | Repeatable. Empty alias gives `EmptyField`. Invalid weight gives `BadFormat`. No total-weight requirement. |
| `exemplarbare` | Comma-separated ascending server item IDs, up to 4,096 | Optional once, after `exemplar/1`. These are auto-border items that the sample omits at more than three quarters of the boundaries where its ground brushes would draw them, with at least four omissions. This happens, for example, beside ground laid without its brush. Generation removes these items after auto-bordering. Unsorted, duplicate or zero IDs give `BadFormat`. |
| `walkway` | Wall brush name, then share 1–1000‰ of natural surface tiles, including the sampled walkway | Optional once for surface profiles. The brush needs walkable ground variants in both directions. An invalid name gives `InvalidKey`. An out-of-range share or an underground profile gives `InvalidRange`. |
| `walkshape` | `minWidth`, `maxWidth`, `minRun`, `maxRun`, and `junctionPermille` | Optional once with `walkway`. Widths are 1–8 and run lengths 1–32. Enables shaped decks and chance-weighted plank variants. |
| `walkitem` | Server item ID and frequency in permille of all walkway tiles | Up to 32 distinct items with a combined frequency of at most 1000‰. Requires `walkshape`. |
| `surface-coverage` | `1` | Optional once. Enables class decoration quotas and uses the learned water share for surfaces without rivers. A style with zero learned Shore share keeps the natural ground on islands. |
| `key` | Full kind, rule string (`-` for no rule), ground key string | Repeatable. Duplicate ground keys give `DuplicateKey`. Embedded tabs or line breaks give `InvalidKey` if retained in parsed text. |
| `stat` `kind_tiles` | Eight u64 tile counts (`kindTiles`) | Required once. |
| `stat` `pairs` | Full row kind, eight u64 neighbor counts | All eight rows required once. |
| `palette` | Natural kind, nonempty ground brush name | One per kind. Empty or duplicate gives `BadFormat`. |
| `doodad` | `Tree`, `Bush` or `Stone`, nonempty doodad brush name | One per kind. Empty or duplicate gives `BadFormat`. |
| `mix` | `Grass`, `Tree` or `Bush`, 1–1000‰ share (`permille`), nonempty brush name | Up to three rows per kind. Missing names or excess rows give `BadFormat`. Each kind's total above 1000‰ or a zero share gives `InvalidRange`. |
| `mixpatch` | Lattice step (`grassPatchStep`) 1–64 tiles | Optional once. Invalid step gives `BadFormat`. |
| `mixdecor` | Grass slot 0–2, three keep chances (`keepPermille`) 0–1000‰, then three brush names or `-`, both triples in tree/bush/stone order | Duplicate or invalid slot and empty name columns give `BadFormat`. An out-of-range chance or non-default decoration for an unused slot gives `InvalidRange`. |
| `buildings` | `density` 1–100 per 65,536 cells, `ruinPercent` 0–100, retained `floorPercent` 1–100, `compoundPercent` 0–100, nonempty floor brush, wall brush or `-` | Optional once. Zero density and empty brush columns give `BadFormat`. Other percentage/rate violations give `InvalidRange`. |
| `interior` | Ground chance `onGroundPpm` 1–1,000,000 ppm, nonempty doodad name | Up to 32. Missing name or excess rows give `BadFormat`. Out-of-range chance gives `InvalidRange`. |
| `rockoutline` | Outline share `rockOutlinePermille` 1–1000‰ | Optional once. Zero gives `BadFormat`, above 1000 gives `InvalidRange`. |
| `unreached` | `unreachedRockPermille` and `unreachedWalkPermille` shares, each 0–1000‰ | Optional once. Both zero gives `BadFormat`. Out-of-range shares give `InvalidRange`. |
| `band` | Metric name, signed i64 `reference`, `lowerHundredths`, `upperHundredths` | Metrics listed below. Unknown names give `BadFormat`. Rows must be unique and in metric order, and bounds must match the learned rule. Violations give `InvalidRange`. |
| `carpet` | Ground chance `onGroundPpm` 1–1,000,000 ppm, nonempty carpet name | Optional once. Requires buildings. Out-of-range chance or missing buildings gives `InvalidRange`. |
| `wallstack` | Side mask `sides` 0–15 (bits north/east/south/west from bit 0), chance `ppm` 1–1,000,000, 1–4 comma-separated item IDs 1–65535 | Up to 64 rows. Requires buildings and per-mask summed chance ≤1,000,000. Invalid mask, chance or missing buildings gives `InvalidRange`. Oversized IDs/lists or excess rows give `BadFormat`, ID 0 gives `ZeroItemId`. |
| `structure` | Chance `ppm` 1–1,000,000, `width` and `height` 1–24, cell list `cells`, water mask `water` | Up to eight structures. The list has 1–255 semicolon-separated cells. Each cell contains `dx`, `dy`, `ground`, then zero or more item IDs (`items`), separated by commas. Offsets must be unique and inside the box. Ground is 0–65535 (0 means unchanged), and the list can contain 0–8 ordered items with IDs 1–65535. Each cell needs ground or an item. Water is `-` or width × height row-major binary digits. Numeric syntax, item overflow, excess rows/cells/items and nonbinary water characters give `BadFormat`. Item 0 gives `ZeroItemId`. Invalid dimensions, offsets, ground, empty cells, chance and nonempty wrong-length water masks give `InvalidRange`. An empty water column is also accepted as no mask. |
| `overlay` | On-tree and on-ground chances `onTreePpm` and `onGroundPpm`, each 0–1,000,000, nonempty doodad name | Up to 32 rows. Empty names or excess rows give `BadFormat`. Both chances zero or a chance above the limit gives `InvalidRange`. |
| `target` `shares` | Five u32 natural-kind ppm shares (`sharesPpm`) | Optional block with all adjacency rows. Parser accepts the full u32 range and does not check the sum. |
| `target` `adjacency` | Natural row kind, five u32 adjacency ppm values (`adjacencyPpm`) | All five rows required when a target is present. Parser accepts the full u32 range and does not check the sum. |
| `decor` `cell` | Context index 0–7, then u64 counts of `tiles`, `trees`, `bushes`, `stones` | If present, all eight rows required once. Index is (dirt × 2 + near water) × 2 + near rock, using 0/1 flags, with “near” within two cardinal steps. Counts are parsed independently. |
| `decor` `tuning` | Six u32 values in order `treeScalePermille`, `waterTreePermille`, `bushPermille`, `waterBushPermille`, `dirtStonePermille`, `rockStonePermille` | Optional once. Parser checks u32 syntax only. Usable generation values are 0–9000 for tree scale and 0–1000 for the other five. |
| `decor` `shoretree` | Chance `shoreTreePermille` 1–1000‰ and nonempty brush name | Optional once after decor tuning. Invalid values give `BadFormat`. |
| `decor` `clump` | Clumping `clumpPermille` 1–1000‰ | Optional once after decor tuning. Invalid values give `BadFormat`. |
| `decor` | Natural kind, coverage 0–1000‰ of the cells of that kind | Optional once per natural kind. Zero coverage requires an empty palette, and positive coverage requires at least one pick. A missing row keeps legacy decoration for that kind. |
| `decorpick` | Natural kind, weight 1–1000‰, nonempty doodad brush name or raw decoration reference | Up to eight distinct picks per kind, following its coverage row. Weights must sum to at most 1000‰. The generator chooses among the listed names in proportion to their weights after rolling for coverage. |
| `tuning` | Eleven u32s in order `featureSize`, `lakePermille`, `minLakeCells`, `riverCount`, `minRiverLength`, `shoreWidth`, `rockPermille`, `minRockCells`, `dirtPermille`, `transitionWidth`, `meander` | Optional once for parsing. The dialog requires tuning and validates its ranges as listed in [Configuration](CONFIGURATION.md#core-generationconfig). |
| `tuning` `cleanedges` | Literal 1 | Optional once after base tuning. Other values give `BadFormat`. |
| `tuning` `dirtsize` | Moisture lattice step `dirtSize` 1–4096 | Optional once after base tuning. Out of range gives `BadFormat`. |
| `tuning` `island` | Sea share `islandPermille` 1–900‰ | Optional once after base tuning. Out of range gives `BadFormat`. |
| `plateauEdge` | One ignored column | Legacy record accepted with two total columns. |
| `walldecor` | Three ignored columns | Legacy record accepted with four total columns. |

Raw decoration references have the form `raw:tree:<id>`, `raw:bush:<id>`, `raw:rock:<id>` or `raw:item:<id>`. Use a decimal server item ID from 1 to 65535 with no leading zeroes. The writer emits these references for raw items in learned profiles. Use them in the name column of `doodad`, Tree or Bush `mix`, `interior`, `overlay`, `decor` `shoretree` and `decorpick`, or any of the three name columns of `mixdecor`. Ground palettes, Grass mixes, building floors and walls, and carpets use brush names.

Open-map learning measures coverage by counting each eligible decorated cell once. It ranks decoration names by how many cells of that class contain them and keeps up to eight names observed on at least 20 cells. A sampled class with no qualifying picks saves zero coverage. The ground-class palettes extend `g4-profile/6`, so profiles saved before these records were added still load with their original decoration.

When checking assets before offering a profile, a malformed raw reference gives `Invalid raw item reference '{}'.` A well-formed reference gives `Item ID {} is unavailable in the loaded client.` if its ID is 65535 or fails to resolve to a valid client item. Load the matching client assets or correct the reference.

Accepted learned `band` names in order are `channels.L`, `channels.W`, `channels.B`, `channels.C`, `scale.E16`, `scale.E64`, `patch.D`, `patch.F`, `patch.P`, `patch.RB`, `patch.RF`, `patch.RS`, `trans.R0`, `trans.R1`, `trans.R2`, `trans.R3`, `trans.D0`, `trans.D1`, `trans.D2`, `trans.D3`. References are restricted to i64 minimum/200 through maximum/200 (integer division). Only the two scale metrics allow negative references. Bounds are the ordered endpoints 67 × reference and 150 × reference, except transition references below 50 use 100 × max(0, reference − 50) and patch.RS below 20 uses 0 and 100 × (reference + 20).

The parser recognizes these other candidate metric names and refuses their use in learned bands with `InvalidRange`. These are `paths.L`, `paths.W`, `build.per64k`, `build.long`, `build.short`, `outline.median`, `scale.E4`, `rivers.T`, `rivers.S`, `rivers.W`, `paths.B`, `paths.rockadj`, and `paths.rocknear`.

## Dialog preset (.preset)

The first line is `terrain-preset/1`. Every following line is a `key`, tab, `value`, and newline. LF and CRLF are accepted. There can be 0–128 settings in ascending key order. Keys start with `terrain-`, then one or more lowercase ASCII letters, digits or hyphens, with at most 64 total bytes. Values can be empty, up to 1024 bytes, with no ASCII controls or DEL. Wrong header, duplicate or out-of-order key, invalid name/value, missing tab or final newline, too many settings, oversized file (over 139,712 bytes), unreadable file and insufficient memory are refused.

The file parser accepts any key matching that grammar. Applying a preset to the dialog limits keys to the table below. Preset loading supplies `None` and `30` for an omitted secondary biome and secondary share. Other omitted settings keep their current values unless a choice handler changes them. For example, selecting a profile history version reapplies its saved path length and building density even if the preset omits them. Integer fields must be in the listed range, flags must be `0` or `1`, choice text must exactly match a current entry, and nonempty brush values must name a brush in the loaded client. The seed is stored as text and checked at Preview. Preview also validates brush type and feature dependencies. The dialog refuses unknown keys, invalid values and combinations that fail to settle after three passes. See [Configuration](CONFIGURATION.md) for effects and defaults.

| Keys | Value type and range at load |
|---|---|
| `terrain-width`, `terrain-height` | Decimal integer 1–2000. |
| `terrain-seed` | Text. Preview requires decimal u64. |
| `terrain-grass-weight`, `terrain-dirt-weight`, `terrain-water-weight` | Decimal integer 0–1000. |
| `terrain-style` | Classic (random mix) or Natural surface (lakes, rivers, rock). |
| `terrain-secondary-biome` | None, Temperate, Snow, Desert, Jungle or Swamp. |
| `terrain-secondary-share`, `terrain-building-density`, `terrain-ruin-percent`, `terrain-upper-floor-percent`, `terrain-dungeon-percent`, `terrain-plateau-percent` | Decimal integer 0–100. |
| `terrain-path-length`, `terrain-ford-length` | Decimal integer 0–400 and 0–256 respectively. |
| `terrain-camp-count`, `terrain-cave-entrances` | Decimal integer 0–50 and 0–20 respectively. |
| `terrain-mountain-passes`, `terrain-protection-margin` | Decimal integer 0–8. |
| `terrain-plateau-levels` | Decimal integer 1–3. |
| `terrain-candidate-count`, `terrain-retry-seeds` | Decimal integer 1–16 and 0–16 respectively. |
| `terrain-door-type` | Normal door, Locked door, Magic door, Quest door, Normal door (alt) or Archway. |
| `terrain-cave-entrance-style` | Rock face or Floor hole. |
| `terrain-profile` | Built-in (manual settings) or an entry in the local compatible profile list. |
| `terrain-smooth-beaches`, `terrain-rock-passes`, `terrain-walls`, `terrain-doors`, `terrain-building-storeys`, `terrain-cave-far-exits`, `terrain-cave-door-corridors`, `terrain-building-dungeons`, `terrain-vegetation`, `terrain-repair`, `terrain-archipelago` | Flag, 0 or 1. |
| `terrain-grass-brush`, `terrain-dirt-brush`, `terrain-water-brush`, `terrain-rock-brush`, `terrain-shore-brush`, `terrain-path-brush`, `terrain-floor-brush`, `terrain-wall-brush`, `terrain-building-stairs`, `terrain-campfire-brush`, `terrain-cave-entrance-brush`, `terrain-cave-exit-brush`, `terrain-cave-ground-brush`, `terrain-cave-wall-brush`, `terrain-cave-door-brush`, `terrain-dungeon-floor`, `terrain-dungeon-wall`, `terrain-dungeon-stairs`, `terrain-dungeon-descent`, `terrain-plateau-ground`, `terrain-plateau-cliff`, `terrain-plateau-ramp`, `terrain-tree-brush`, `terrain-bush-brush`, `terrain-stone-brush`, `terrain-bridge-brush` | Brush name string or empty. |

## Copy index (.i53)

The current writer uses `i53-index/3`. The reader also accepts `i53-index/2`. Both are LF text with separately length-delimited fingerprint payloads and a checksum. The file cap is 64 MiB. The reader also checks that 16 × file bytes + 65,536 fits its memory allowance. All malformed, incompatible, oversized or unreadable inputs are refused as `BadFormat`. Allocation failures can be reported separately.

| Record | Fields and refusal conditions |
|---|---|
| Header | `schema` must be `i53-index/2` or `i53-index/3`, `projection` must be `g4-natural-v1`, and `fingerprintKind` must be `d4-canonical-v1`. Exact spacing is required on this line. |
| Asset identity | `client` (nonempty whitespace-free token), `otbSha256`, `datSha256` (64 lowercase hexadecimal digits each). All three must match the loaded assets at read time. |
| Count, /3 only | Literal `references` then `count` 1–16. /2 omits this line and requires exactly two references, `M06` then `M19`, with the same keymap hash. |
| Reference header | `alias`, `sourceSha256`, `semanticSha256`, `keymapSha256`, `length` in decimal bytes. All hashes are 64 lowercase hexadecimal digits. In /3 aliases use 1–64 ASCII letters, digits, hyphens or underscores, excluding CON, PRN, AUX, NUL, COM1–COM9 and LPT1–LPT9 case-insensitively. Aliases and source hashes must be unique. Length must fit in the remaining input. |
| `payload` | Canonical `g4-fingerprint/1` text of precisely that length. It must reserialize byte-for-byte, and each reference must retain at least 16 nongeneric hashes. With two or more references, the hashes shared by all references are generic. |
| `sha256` | Final line is the literal tag, a space, lowercase SHA-256 of every preceding byte, and a newline. A mismatch, extra data or a missing final newline is refused. |

| Payload record | Fields and refusal conditions |
|---|---|
| `g4-fingerprint/1` options | `window` = 16, `modulo` = 4, `minpresent` = 50. Use name=value tokens in that order. The index rejects all other values. |
| `counts` | u64 `windows` (examined), `sparse` (insufficient coverage), `candidates` (nonsparse sampled), `uniform` (dropped candidates), `kept` (distinct hashes), in that order as name=value. Sparse ≤ windows, candidates ≤ windows − sparse, uniform ≤ candidates, kept ≤ candidates − uniform and kept ≤ payload bytes / 17. |
| `hashes` | Exactly kept lines of 16-digit lowercase hexadecimal u64 hashes, strictly increasing without duplicates, each followed by LF. |

The old i53-index/1 format needs rebuilding. Build an index from local samples through **Learn from open map**.
