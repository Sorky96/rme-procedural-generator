# Procedural terrain user guide

This Windows x64 walkthrough uses the shipped [G9 samples](G9_SAMPLES.md). You will import the demo into a new map, place another area of terrain alongside it, and save and reopen the result.

## 1. Install

- **From CI.** In GitHub, go to **Actions > Procedural CI**. Open a successful run for the revision you want and download **rme-windows-x64.zip** under **Artifacts**. Extract the entire ZIP into a writable folder. Keep `rme.exe`, the DLLs, and the `assets`, `data`, `brushes` and `extensions` folders together. The samples are under `data/procedural/samples`. [Packaging workflow](../../.github/workflows/procedural-ci.yml)
- **From source.** Install Visual Studio with **Desktop development with C++**, the Windows SDK, CMake, Ninja, and a bootstrapped vcpkg. Put CMake and Ninja on `PATH` and set `VCPKG_ROOT` to the vcpkg directory. Run `cmd /c build_ninja.bat` from the repository root. The build produces `build-ninja/rme.exe` and stages `assets` and `data` beside it. Use `build-ninja/data/procedural/samples` for the steps below. [Build script](../../build_ninja.bat)

For either installation, provide your own matching **1098-BlackTek** client asset folder containing `Tibia.dat` and `Tibia.spr`. The shipped `data/1098/items.otb` and your DAT must match the sample profile hashes. [Sample provenance](../../data/procedural/samples/PROVENANCE.md)

## 2. Launch

1. Start `rme.exe` from its folder. From PowerShell in that folder, run `.\rme.exe`.
2. On the welcome screen, click **Preferences** and select **Client Version**. From the main editor, the same page is under **File > Preferences > Client Version**. Set **Default client version** to **1098-BlackTek**. Under **Client Versions**, expand the **10.x** group and select **1098-BlackTek**. Under **Files & Paths**, set **Client Path** to the folder containing the matching files. Keep **Metadata File (.dat)** and **Sprites File (.spr)** set to `Tibia.dat` and `Tibia.spr`. On **General**, keep **Show welcome dialog on startup** checked. Click **OK**.
3. Click **New Map** on the welcome screen. From the main editor, choose **File > New...** after closing any startup map with **File > Close**. If client loading displays warnings, acknowledge them with **OK**. The editor opens a blank 10.98 map.
4. Install the sample profiles and presets using the directories in [G9 samples](G9_SAMPLES.md). To find the local styles directory on a fresh installation, open **Map > Generate terrain...**, click **Reference Style**, and hover over **Style profile** to see the local folder path. Use **Cancel** to close the dialog before copying the files. Put the two `.profile` files in that directory and the six `.preset` files in its `presets` subfolder.

![Welcome screen with Preferences and New Map](images/user-guide/welcome.png)

*Welcome screen, 2026-12-02, commit `5692710`.*

![Preferences on the Client Version page with 1098-BlackTek selected](images/user-guide/client-version.png)

*Preferences, 2026-12-02, commit `5692710`.*

![Client loading warnings with an OK button](images/user-guide/client-load-warnings.png)

*Client loading warnings, 2026-12-02, commit `5692710`.*

## 3. Import the reference map

1. With the blank map open, choose **File > Import > Import Map...**.
2. In **Import Map**, enter the path to the shipped `demo.otbm` into **Map File**. Keep `demo-house.xml` and `demo-spawn.xml` beside the demo. Set **Offset X** and **Offset Y** to `0`, **House Import Behaviour** to **Smart Merge**, and **Spawn Import Behaviour** to **Merge**. Click **Ok**.
3. Click **OK** on the import success message. The editor fits the view to the imported terrain. The demo surface begins at **X** `100`, **Y** `100`, **Z** `7`. Keep this map open for the next steps.

![Import Map with the sample and zero offsets](images/user-guide/import-map.png)

*Import Map, 2026-12-02, commit `5692710`.*

![Import confirmation reporting zero discarded tiles](images/user-guide/import-success.png)

*Import confirmation, 2026-12-02, commit `5692710`.*

## 4. Review the learning dialog and learn from your own maps

Open **Map > Generate terrain... > Reference Style > Learn from open map...**. In the walkthrough, enter **X** `100`, **Y** `100`, **Floor** `7`, **Width** `128`, and **Height** `128`. Check **I have the right to use this map for local style learning** for the shipped practice sample, then click **Read rectangle** to inspect the sample's ground mapping and item list, then click **Close** and **Cancel**. The walkthrough uses the shipped `sample-temperate` profile in the next step.

To learn a profile, open a map of your own and follow the same menu path. Enter the bounds of a representative single-floor surface region or click **Use map selection** with a single-floor selection active. Check **I have the right to use this map for local style learning** and click **Read rectangle**. Review the class column in **Ground mapping** and keep the tabs between columns. Enter a new **Profile name**, then click **Analyze**. When analysis finishes, click **Save profile**. The generator lists the saved profile under **Reference Style > Style profile** for the matching client. [Profile files and compatibility](FORMATS.md) · [Learning troubleshooting](TROUBLESHOOTING.md#learning-and-copy-index-editing)

Newly learned profiles synthesize terrain from the sample's ground patterns and item stacks when selected. Include whole scenery objects and both landings of each walkway in the learning rectangle. The generator keeps recognized footprints whole, places walkways with walkable landings, and keeps sampled borders that the border pass would miss. The **Vegetation** checkbox controls sampled scenery. The generator honors the target mask and protection margin and checks for copied 16 × 16 natural-ground windows with I53. Relearn older profiles to capture footprints and hand-placed borders.

After step 6, you can learn from the new terrain you placed in the walkthrough. In the reopened map, use **X** and **Y** `500`, **Floor** `7`, **Width** and **Height** `192`, and **Profile name** `user-guide-style`.

To learn wooden walkways, sample the planks with the surrounding land and water. Leave the planks **Unmapped** in **Ground mapping**. The ground item name must match a wall brush with walkable horizontal and vertical ground variants. The profile learns the most common matching brush, its share, typical widths and runs, junction density, and the frequency of one eligible item per plank tile. Generation uses these measurements for bank crossings, piers and platforms. Water availability and selection shape can limit the result. Relearn under a new profile name to keep the original alongside the updated style.

Newly learned walkway styles with decoration turn on **Vegetation** when selected. The generator matches learned decoration coverage for each ground class where it can preserve access. Walkway styles with still water use the learned water share after terrain cleanup.

The **Bridge brush** still controls bridges placed by **Repair unreachable places**. Leaving **Bridge brush** empty uses the learned walkway brush for repairs when the profile has one, or sand fords otherwise. Learned walkways can appear with repairs disabled.

![Learn from open map showing the demo ground mapping](images/user-guide/learn-from-open-map.png)

*Learn from open map, 2026-12-02, commit `5692710`.*

## 5. Preview, compare, and place terrain

1. On the imported demo map, open **Map > Generate terrain...**. In **Generate Terrain**, choose **Preset > multi-floor**. Under **Reference Style**, confirm **Style profile** reads **sample-temperate**.
2. In the **Area** tab, choose **Area > Empty rectangle** and use the settings below. This rectangle leaves room between the imported demo and the new terrain.

   | Field | Value |
   | --- | ---: |
   | X | 500 |
   | Y | 500 |
   | Z (floor) | 7 |
   | Width | 192 |
   | Height | 192 |
   | Seed | 1729 |

3. Keep the other preset settings: the preset adds walled buildings, caves and floors above and below the surface. This area fits the default Undo memory limit (40 MB). A larger area can need more: if **Place on map** reports **Undo history refused this change**, raise **Undo memory limit (MB)** under **File > Preferences > General**, or choose a smaller area, then click **Preview** again.
4. Under **Advanced**, set **Candidates (1-16)** to `3`. Click **Preview**. When the gallery finishes, it lists three candidates with seeds and validation results. Preview keeps the map unchanged. Select the row marked **Recommended** and review its image, **Statistics**, and **Warnings**. Pick another row number in **Compare with** to see it alongside the selected candidate, then set **Compare with** back to **None**.
5. When **Place on map** is available, click it. **Generate Terrain** closes and places the selected candidate as one edit. Choose **Navigate > Go to Position...**, enter **X** `596`, **Y** `596`, and **Z** `7` under **Destination**, then click **OK** to see it.
6. Choose **Edit > Undo**. The placed terrain disappears and the imported demo stays. Choose **Edit > Redo** to restore the terrain before saving.

See [Configuration](CONFIGURATION.md) for the controls and [Troubleshooting](TROUBLESHOOTING.md#preview-validation-and-place) if none of the candidates can be placed.

![Generate Terrain comparing two candidates of the multi-floor preset](images/user-guide/generate-area.png)

*Generate Terrain, 2026-12-02, commit `5692710`.*

![Go To Position with the destination set to the generated area](images/user-guide/go-to-position.png)

*Go To Position, 2026-12-02, commit `5692710`.*

## 6. Save and reopen the OTBM

1. Choose **File > Save**. In **Save...**, select a writable folder and enter `user-guide.otbm` in **File name**. Keep **Save as type** at **OpenTibia Binary Map (*.otbm)** and click **Save**.
2. Verify that `user-guide.otbm`, `user-guide-house.xml`, and `user-guide-spawn.xml` are together. Keep the companion XML files next to the OTBM when moving or sharing the map. The walkthrough writes companions even when there are no house or spawn entries.
3. Choose **File > Close**, then **File > Exit**. Start `rme.exe` again and choose **Browse Map** on the welcome screen. In **Open map file**, select `user-guide.otbm` and click **Open**.
4. Select **1098-BlackTek** under **Available Clients** and click **Load Map**. The welcome screen lets you select the exact client when several 10.98 entries share the same OTB version. Click **OK** if client warnings reappear. If the editor asks whether to load missing creatures from a monster/NPC file, choose **No** for this walkthrough. Use **Navigate > Go to Position...** and go to **X** `596`, **Y** `596`, **Z** `7` again to see the saved generation.

The file pickers are the standard Windows dialogs in your display language, so they are not shown here.

![Welcome screen ready to reopen the saved map with 1098-BlackTek](images/user-guide/welcome-load.png)

*Welcome screen with the saved map selected, 2026-12-02, commit `5692710`.*
