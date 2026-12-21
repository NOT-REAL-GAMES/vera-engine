# Vera Engine

General-purpose C++23 engine built on the Vera renderer (`libvera.so`). A small core runs the application, and optional modules add world types and tools. The stock build ships the voxel world module and the live non-destructive **Biome Node Graph Editor**.

## Layout

| Path | What it is |
| --- | --- |
| `src/core` | Engine core: application shell and frame loop (`app`), module interface (`module.hpp`), window, swapchain, fly camera, ImGui overlay, project manifest, image output. No voxel or biome knowledge. |
| `src/modules/scene` | Scene module: opens mesh scenes (`.vera` packs, glTF, OpenUSD) with `--scene` and exposes authored cameras, animated actors and streaming status. |
| `src/modules/assets` | Assets module: import models into the project and switch the open scene. The import itself is `src/core/asset_import`. |
| `src/objects` | Game objects as an entity component system (EnTT): names, parent and child hierarchy, transforms, components, JSON save and load. No UI or GPU dependencies. |
| `src/modules/objects` | Objects module: Hierarchy and Inspector panels, viewport gizmos, and the per-frame push of object transforms and lights to the renderer. |
| `src/modules/voxel` | Voxel module: runs Vera's procedural voxel world and accepts a generator and palette from other modules. |
| `src/modules/biome` | Biome module: compiles biome graphs into voxel generators and hosts the editor. Needs the voxel module. |
| `src/nodegraph` | Generic node graph (nodes, typed pins, links, cycle checks). Header only, reusable by any module. |
| `src/graph`, `src/editor` | Biome node set, compiler and node editor, built on the generic node graph (used by the biome module). |

Modules are switched at configure time with `-DVERA_ENGINE_MODULE_SCENE`, `-DVERA_ENGINE_MODULE_VOXEL`, `-DVERA_ENGINE_MODULE_BIOME` and `-DVERA_ENGINE_MODULE_OBJECTS` (`ON` or `OFF`, all default `ON`). A game can also link `engine_core` and register its own modules; see `src/main.cpp` and `engine::core::Module`.

## Build

Build the matching [Vera](../vera) checkout first. Its headers and shared library must both provide `vera_asset_submit`. With sibling checkouts, run these commands from the engine directory.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DVERA_SRC_DIR="$PWD/../vera" -DVERA_BUILD_DIR="$PWD/../vera/build"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Run

```bash
build/vera-engine --preset alpine
build/vera-engine --headless-render redrock out.ppm --width 1280 --height 720
```

The interactive editor and headless renderer start with temporal reconstruction and sparse RT at 2×4. A 16.67 ms frame budget lets the grid adapt between 2×2 and 5×4. Use `--no-sparse-rt` for full-rate lighting or `--rt 0` for raster rendering. By default the engine can start without RT on unsupported hardware.

## Mesh scenes (`--scene`)

```bash
# Open a mesh scene instead of the voxel world (pack, glTF or OpenUSD stage)
vera-engine --scene /path/to/scene.vera --rt 1
vera-engine --scene /path/to/stage.usda --camera shotCam
vera-engine --scene /path/to/scene.vera --headless-render scene out.ppm --width 1280 --height 720
```

The **Scene** panel (**F2**) lists authored cameras to jump to, streaming status for USD stages, and each actor's visibility and animation clips. Packs open on the fly camera near the origin; tick the route camera box to ride their built-in route instead (headless renders use the route unless `--eye` is given). Paths may be relative to the `--project` directory.

## What opens at startup

- `vera-engine` with no scene arguments opens an **empty scene**: sky, no terrain, and the Hierarchy and Inspector panels ready for objects and lights.
- `--scene FILE` opens a mesh scene, and `--import FILE` imports a model and opens it.
- `--preset NAME`, `--graph FILE.json` or `--project DIR` open a generated voxel world with the biome node graph editor.

## Importing assets

Open **Assets** with **F4**. Choose an action, then drop a file on the window, browse, or paste its path and press **Import**. The project list also has **Add** and **Open** controls for packs. Interactive `--import FILE` queues **Open alone** on startup. A headless import finishes conversion before capture.

- **Add to scene** places a model in the current empty, voxel, mesh or streamed world. The Hierarchy and Inspector use the same queue for adding or replacing a Mesh component.
- **Open alone** keeps the current world and camera active until the first lit preview is ready. Cancelling or encountering an error restores the previous view and editor state. **Close** returns to the underlying world.
- **Just import** prepares the file without adding an object or changing the view.

The first preview shows the entire model at reduced detail, including its initial pose. Geometry and materials refine while you work. Preview geometry participates in the enabled lighting passes. The incoming model stays read-only and outside the saved object list until the final pack is ready for streaming. At that point clip zero starts at time zero when present. The normal camera-driven detail updates continue while you edit.

The queue runs one conversion at a time. **Cancel** works while waiting, converting or previewing. A failed replacement leaves the previous model available. Use **Retry** to start a fresh attempt. Additions queued behind **Open alone** remember its destination. If that opening fails or is cancelled, those additions wait for a retry, explicit **Add to current scene**, or cancellation. Independent work continues.

### Models and project files

Interactive conversion supports glTF, GLB, OpenUSD, MaterialX and existing Vera packs. Install Vera’s `tools/asset-requirements.txt` in the Python environment used by the editor, including for `.vera` imports. Set `VERA_PYTHON` to its interpreter and `VERA_SRC_DIR` to the matching renderer source tree if needed.

Each attempt gets a separate directory. A project stores accepted versions under `<assets_dir>/imports/<name>-<unique>/final.vera`. External models and local dependencies are copied under `source/`. Put dependencies inside the source folder for project imports. Standalone sessions use `.vera-cache` beside the source or a temporary directory if that location is unwritable. Keep the final pack accessible when reopening saved objects.

A Mesh has a stable placement ID, a transform and local animated parts. Save records the accepted pack and source paths relative to the project where possible. Different placements can move independently. Moving, replacing or deleting a live object leaves the renderer, modules and other game objects running. Old projects with baked mesh objects can still use the legacy scene composer.

Streamed `VERAAS03` imports flatten the placements and approximate vertex colors. The editor supplies lighting and the camera. Use `--scene` to open a large native stage with authored cameras and streaming. Live stage rendering supports base color, textures and cutouts. The mixed voxel pass has no separate refractive glass pass.

### Check a live import

Run `VERA_IMPORT_PROFILE=1 build/vera-engine --preset alpine --import /path/to/model.glb`. Move the camera during conversion and use **F4** to queue another model. The log records the renderer and device, visible revisions, acceptance time, frame percentiles and reported memory. A live import should produce no whole-scene change request. Run `ctest --test-dir build -R 'engine-import|asset-import-job|import-queue|object-world' --output-on-failure` for generated test cases including rollback after a damaged final pack.

## Game objects

Every scene has a set of game objects, edited in the **Hierarchy** and **Inspector** panels (**F3**).

- **Objects** have a name, a transform relative to their parent, and components. Drag one onto another in the Hierarchy to reparent it (it keeps its place in the world), or onto the empty space below the tree to move it to the top level. Right-click for more.
- **Mesh parts**: each animated part of a `--scene` pack appears as an object with a Mesh component, grouped under one parent. Move, rotate or scale the parent to place the whole model; untick Visible to hide a part.
- **Point Light** component: color, intensity and radius. Lights are drawn as dots in the viewport and can be clicked to select.
- **Gizmo**: the selected object gets a move (**1**), rotate (**2**) or scale (**3**) gizmo in the viewport.
- **Save / Load** writes the objects as JSON. `--objects FILE.json` picks the file; with `--project` the default is `<worlds_dir>/objects.json`, loaded at startup when present.

Point lights and the renderer:

- Ray tracing is on by default (`--rt 0` turns it off), and point lights need it. They work in mesh scenes and in voxel worlds, and are positioned in world metres.
- The **Daylight** box in the Hierarchy panel keeps the sun and sky alongside the lights. Untick it for night, where the point lights dominate. The setting is saved with the objects.
- Vera decides at startup whether a scene can take point lights, so the engine asks for them on every ray traced scene. A scene that cannot take them with the current settings starts without, and the Inspector says so. `--no-point-lights` never asks; `--point-lights` fails at startup instead of falling back.

## Controls

### Steam Deck and gamepads

The editor detects SDL3 gamepads at launch and when plugged in. Move either stick to take control of a mesh or voxel scene, even with the cursor free. Moving or lifting the camera leaves a scripted route at the current view.

| Control | Camera action |
| --- | --- |
| Left stick | Fly forward, backward or sideways |
| Right stick | Look around, with fine control near the center |
| LT / RT | Descend / ascend |
| Hold L3 | Fly at 4× speed |
| D-pad up / down | Increase / decrease speed |
| View (Back) | Hide or restore the editor panels and gizmos |
| Menu (Start) | Switch between the camera and panel navigation |

In panel mode, use the D-pad to move between controls, **A** to select and **B** to go back. Hold **X** and tap **LB** or **RB** to switch windows. Press **Menu** to fly again. These are the Deck and Xbox button labels. Use a trackpad or mouse for pointer gestures such as dragging graph links.

If the Deck sends keyboard or mouse input from the sticks, use a Steam Input **Gamepad** layout for Vera Engine.

### Keyboard and mouse

- **Tab** or **right-click** in the viewport toggles mouse look.
- **WASD** moves, **Q/E** descends or ascends, and **Shift** boosts speed 4×.
- The **scroll wheel** over the viewport and **D-pad up/down** share the same camera speed. Each step scales it by 1.25, starting at 4 m/s and clamped to 0.05–2000 m/s.
- **G** toggles the Biome Node Graph Editor. **F8** toggles Vera RT Quality options.
- **Middle-drag** or **Alt + left-drag** pans the graph. **Scroll** zooms.
- **Right-click** the canvas to add a node or a wire to disconnect it. **Delete** removes the selected node.

`--frames N` quits the interactive app cleanly after N frames and prints the average GPU time of the second half, which is handy for smoke tests and quick timing.

## Tests

\`\`\`bash
ctest --test-dir /run/media/tremor/meow/vera-engine/build --output-on-failure
\`\`\`

## Game projects (```--project```)

```vera-engine --project <dir>``` loads ```<dir>/project.json``` from a game repo (e.g. the Merun umbrella repo):

```json
{
  "name": "Merun",
  "version": 1,
  "biomes_dir": "biomes",
  "palettes_dir": "palettes",
  "worlds_dir": "worlds",
  "assets_dir": "assets",
  "default_biome": "biomes/merun_overworld.json"
}
```

Version 2 manifests may also choose engine modules and a startup mesh scene:

```json
{ "name": "MeshGame", "version": 2, "modules": ["scene"], "default_scene": "assets/town.glb" }
```

- `modules` lists the engine modules the project uses (`scene`, `voxel`, `biome`). Modules left out are switched off, and naming one the build lacks is an error. Without a `modules` list every built module is available, so version 1 manifests keep working unchanged.
- `default_scene` opens that mesh scene at startup, as `--scene` would. It takes the place of the voxel world.

- Startup graph priority: ```--graph <file>``` > ```--preset <name>``` (explicit) > ```default_biome``` > ```alpine```. Outside a project, with neither flag, the editor opens an empty scene instead.
- The editor toolbar shows the project name and a **Project Biomes** selector (with **Refresh**) listing every ```.json``` in ```<dir>/<biomes_dir>```; picking one loads it and triggers a live Vera rebuild. Save/Load default into ```<dir>/<biomes_dir>/```.
- ```--headless-render <target> <out.ppm>``` accepts ```project``` (the project default biome), a ```.json``` path (also project-relative), or a preset name.
- ```--export-preset <preset> <out.json>``` writes a built-in preset (```alpine```, ```redrock```, ```archipelago```, ```highlands```, ```continents```) as a biome graph JSON.

```bash
vera-engine --project /path/to/Merun --rt 1 --sparse-rt
vera-engine --export-preset continents /path/to/Merun/biomes/merun_overworld.json
vera-engine --project /path/to/Merun --headless-render project /tmp/merun.ppm --width 640 --height 360
```
