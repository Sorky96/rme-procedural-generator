<p align="left">
  <a href="https://suppi.pl/karolak6612" style="text-decoration: none; border: none;"><img src="https://github.com/user-attachments/assets/39c46c55-bcdb-42d0-9f2a-b23bb05b4019" alt="Suppi" width="160" height="90" style="display: inline-block; vertical-align: middle;"></a>&nbsp;&nbsp;&nbsp;&nbsp;<a href="https://revolut.me/karolak6612" style="text-decoration: none; border: none;"><img width="160" height="90" alt="Image" src="https://github.com/user-attachments/assets/6f2c7220-9108-4274-817d-fbabeb5cdcc3" /></a>
</p>

# RME Redux: Procedural Generator

A fork of [Remere's Map Editor: Redux](https://github.com/Open-Tibia-Tools/remeres-map-editor-redux) that adds a procedural terrain generator. Show it a map you made, and it generates new terrain in the same style: the same grounds, borders, shores, vegetation, walkways and multi-tile objects, arranged into new layouts.

Everything else in the editor comes from upstream Redux. See [What is new in Redux?](#what-is-new-in-redux) below.

**Note:** This is an active work-in-progress. There is no final stable release yet, only test builds.

---

## Download the latest build (Windows x64)

Every push to `master` builds a ready-to-run package on GitHub Actions.

1. Sign in to GitHub. Only signed-in users can download artifacts.
2. Open [Actions → Procedural CI](https://github.com/Sorky96/rme-procedural-generator/actions/workflows/procedural-ci.yml?query=branch%3Amaster+is%3Asuccess).
3. Open the newest successful run on `master`.
4. Under **Artifacts**, download **rme-windows-x64.zip**.
5. Unpack it into an empty folder and run `rme.exe`. The package contains the editor, its data files and the Visual C++ runtime DLLs.

Artifacts expire after the repository's retention period. If the newest run has none, start the workflow again with **Run workflow**, or [build from source](#building-from-source).

---

## How generation works

<p align="center"><img src="docs/images/procedural/seeds.gif" alt="Terrain generated from two swamp sample maps with three different seeds" width="480"></p>

1. **Learn a style.** Open a map you made and choose **Map → Generate terrain… → Terrain → Learn from open map…**. Select a rectangle of the sample, review the ground mapping and choose **Analyze**. Save the result as a style profile.
2. **Pick a target.** Open the map you want to fill, or a new one with the same client. Choose **Map → Generate terrain…**, set the area and a seed, and select your profile under **Natural surface**.
3. **Preview.** The generator rebuilds the terrain from pieces of the sample. It stitches patches along matching seams, keeps objects such as bridges, rocks and buildings whole, balances how much of each terrain appears, smooths shores and recomputes borders. Preview leaves the map unchanged. Change the seed for a different layout.
4. **Place.** **Place on map** fills the empty tiles as one undoable edit. **Edit → Undo** removes it again.

Learning runs locally. The profile stores learned terrain patterns, not the source map, its path or its coordinates. The generator refuses output that copies large windows of the sample.

Full instructions: [procedural terrain guide](PROCEDURAL_README.md).

### Results on four sample maps

Left: the sample. Right: terrain generated with seed 1729.

**swamp_simple** (bog water, muddy and mossy floors, plank walkways):

![swamp_simple: sample on the left, generated terrain on the right](docs/images/procedural/swamp-simple-comparison.jpg)

**swamp-island** (sea, grass islands, mangroves and jungle):

![swamp-island: sample on the left, generated terrain on the right](docs/images/procedural/swamp-island-comparison.jpg)

**sand_jungle** (sandy island with jungle, mangroves, mountains, huts and moored ships):

![sand_jungle: sample on the left, generated terrain on the right](docs/images/procedural/sand-jungle-comparison.jpg)

**sand_island** (desert island with rocks, dirt patches and palms):

![sand_island: sample on the left, generated terrain on the right](docs/images/procedural/sand-island-comparison.jpg)

No output has tiles without ground or windows copied from the sample. Only sand_jungle has cut multi-tile objects: 9 of 45, mostly mountain edge pieces. Shores on swamp-island are still somewhat rougher than in the sample; this is being worked on.

To compare your own sample and output side by side, use `tools/map_compare.py`.

---

## Updating from upstream Redux

This fork tracks [Open-Tibia-Tools/remeres-map-editor-redux](https://github.com/Open-Tibia-Tools/remeres-map-editor-redux). To bring your clone up to date with upstream:

```bash
git remote add upstream https://github.com/Open-Tibia-Tools/remeres-map-editor-redux.git   # once
git fetch upstream
git checkout master
git merge upstream/master
```

Resolve any conflicts, rebuild with `cmd /c build_ninja.bat`, and run `ctest -R test_procedural_` in `build-ninja` before pushing. For the upstream editor without the generator, clone upstream directly or download its [alpha releases](https://github.com/Open-Tibia-Tools/remeres-map-editor-redux/releases).

---

## What is new in Redux?

### Rendering & Performance
- Rewrote the map renderer with modern OpenGL (Core Profile), async sprite loading, sprite batching, and ring buffers. Runs easily at 160+ FPS without stuttering.
- Switched the lighting system to a GPU-based tile lighting engine with support for server light colors.
- Replaced legacy UI overlay drawing with NanoVG (smoother tooltips, selection boxes, etc.).

### Support
- Support for multiple asset modes: OTB+DAT, DAT only, even SRV.

### Palettes & Quality of Life
- Completely modular dynamic palettes: tilesets are no longer hardcoded into the binary. They are split into clean folders (`terrain`, `doodad`, `creatures`, `items`, `raw`).
- Live search bar and filter tool: search across all palettes and jump straight to the tile or creature you need.
- Palette toolbar: resize tile previews, sort alphabetically or by server ID, and toggle labels.
- Fallback looks: creatures without a looktype or with missing sprites show a placeholder (like the Citizen outfit) instead of disappearing.
- Advanced item finder with category filters and pagination.

### Tools, Minimap & In-Game Simulation
- Minimap exporter: export your map (or multiple floors) to OTMM, JPG, or WebP with adjustable scale and screenshot capture.
- In-game walking preview: simulate player movement with walk animations right on the canvas.
- Autoborder preview: see border transitions live before clicking.

### Built-in Lua Scripting
- Integrated Lua 5.4 scripting engine with Sol2 bindings.
- Procedural generation tools: build terrain, caves, and biomes using built-in Simplex and Perlin noise.
- Custom UI dialogs: create interactive scripts with windows and inputs using `app.create_dialog`.
- Full map automation API for tiles, items, creatures, selections, and HTTP requests.
- See `scripts/README.md` for full scripting documentation and examples.

### Codebase Cleanups
- Bumped standard to C++23.
- Upgraded wxWidgets from 2.9.x to 3.3.x.
- Cut out a massive amount of dead code, raw pointer leaks, and legacy workarounds.

---

## How to migrate brushes from RME to Redux?

RME Redux replaces the legacy monolithic XML format (where brushes, grounds, walls, doodads, and tilesets were mixed together across files like `grounds.xml`, `walls.xml`, and `tilesets.xml`) with a **modular XML architecture**:

```text
<client_version>/
├── borders/
│   └── borders.xml
├── brushes/
│   └── brushes.xml
├── creatures/
│   └── creatures.xml
├── items/
│   └── items.xml
├── tilesets/
│   ├── terrain/
│   ├── doodad/
│   ├── creatures/
│   ├── items/
│   └── raw/
├── materials.xml
├── palettes.xml
├── items.otb
└── conversion_report.json
```

To migrate your custom brushes, tilesets, and client data from legacy RME into the Redux format, run the **Legacy Data XML Converter** from `tools/`:

```powershell
python tools/convert_legacy_data_gui.py
```

*(If `wxPython` is not installed, the tool offers to install it on startup.)*

<img width="1208" height="838" alt="Legacy Data XML Converter" src="https://github.com/user-attachments/assets/68df076d-b3c1-4c67-a33e-a15e5de5c882" />

1. **Choose Source Path**: select your legacy client folder (e.g. `800` containing `materials.xml`) or a directory containing multiple client versions.
2. **Choose Target Output Directory**: select where to save the converted modular folders.
3. **Set Output Folder Name**: for a single version, choose the subfolder name (defaults to the version name).
4. **Review Before & After**: the tool lists detected borders, brushes, tilesets, creatures and items, flags legacy XML issues, and previews the generated layout.
5. **Start Conversion**: progress and XML validation stream to the **Conversion Log** tab.
6. **Open Output Folder** to view the converted files.

---

## Building from Source

Check `BUILDING.md` for complete step-by-step instructions.

### Windows x64

1. Install Visual Studio with the Desktop development with C++ workload, CMake, Ninja, and vcpkg. Set `VCPKG_ROOT` to your vcpkg directory if the build script cannot locate it.
2. From the repository root, run `cmd /c build_ninja.bat`.
3. Run `build-ninja/rme.exe`.

### Linux (Ubuntu)
1. Run `./setup_conan.sh` to install dependencies.
2. Run `./build_clang.sh` (fast Clang+Ninja build) or `./linux_build.sh` (GCC build).
3. The executable will be in `build_clang/build/Debug/rme`.

---

## Disclaimers

- This project is largely "vibe-coded." Much of the code was generated and refactored using various AI coding agents following solid engineering practices.
- This project does not aim for 1:1 bug-for-bug compatibility with old RME. Some systems are rewritten completely. However, opening, editing, and saving standard OTBM maps should work normally.
- Since so much has changed under the hood, there will be bugs. Please report anything you find on the GitHub Issues page so we can fix it.

## Support the Project

Redux is developed for free as a hobby in spare time.

If you want to support development, donations go directly toward funding the AI licenses (Claude Code, Cursor, Google Pro/Ultra) that make this fast development pace possible:

- Suppi by Patronite (PL): https://suppi.pl/karolak6612
- Revolut (Global): https://revolut.me/karolak6612

No private edits or gatekept features - anything funded is merged into the public repo for everyone.

---

## Media & Demos

### Video Previews
- Autoborder preview: https://imgur.com/7bQrM09
- UI preview: https://imgur.com/qeaMwws
- Performance comparison vs RME OTA: https://imgur.com/Y3zecwk
- Player walking simulation: https://imgur.com/5ZPcuxa

### Screenshots

<img width="2553" height="1390" alt="RME Redux Overview" src="https://github.com/user-attachments/assets/ee37c4f8-4997-4358-965d-f462dac4b603" />

<img width="1485" height="850" alt="Map Editing" src="https://github.com/user-attachments/assets/4e6e8aa9-6353-4a87-9175-ba3e8dc5fbb4" />

<img width="1798" height="1044" alt="Lighting and Shaders" src="https://github.com/user-attachments/assets/4118bff9-6873-450a-8ba9-627c065bf40e" />

<img width="1114" height="929" alt="Palette Tools" src="https://github.com/user-attachments/assets/7d61d223-7d74-4660-8a06-cbc1b57f36f3" />
