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

\`\`\`bash
cmake -S /run/media/tremor/meow/vera-engine -B /run/media/tremor/meow/vera-engine/build \
  -DCMAKE_BUILD_TYPE=Release \
  -DVERA_SRC_DIR=/run/media/tremor/meow/vera/.deps/voxels/src \
  -DVERA_BUILD_DIR=/run/media/tremor/meow/vera/.deps/voxels/build \
  -DIMGUI_DIR=/run/media/tremor/meow/vera/.deps/imgui
cmake --build /run/media/tremor/meow/vera-engine/build -j\$(nproc)
\`\`\`

## Run

\`\`\`bash
# Interactive editor + live 3D Vera voxel viewport (Alpine Peaks default)
/run/media/tremor/meow/vera-engine/build/vera-engine --preset alpine --rt 1 --sparse-rt

# Headless render of any preset or saved JSON graph
/run/media/tremor/meow/vera-engine/build/vera-engine --headless-render redrock out.ppm --width 1280 --height 720
\`\`\`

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

The **Assets** panel (**F4**) brings model files into the editor. Type or browse to a file and press Import, or drop the file on the window. `--import FILE` does the same from the command line and opens the result.

- **Formats:** glTF (`.gltf`, `.glb`), OpenUSD (`.usd`, `.usda`, `.usdc`, `.usdz`), MaterialX (`.mtlx`) and existing Vera packs (`.vera`).
- **Stored with the project:** with `--project`, the import is written to the project's assets folder as a self-contained `.vera` pack, so the project carries its own assets. Without a project the pack is written next to the source file.
- **Project assets list:** every pack in the assets folder, with **Open** to switch the editor to it and **Startup** to make it the scene the project opens with (this writes `default_scene` in `project.json`). **Close** returns to the project's world or the empty scene.
- **Converter:** anything other than a pack is converted by Vera's `tools/assets.py`, which needs Python with the packages in Vera's `tools/asset-requirements.txt`. The engine looks for it in the Vera source tree it was built against (`VERA_SRC_DIR` overrides) and uses `VERA_PYTHON`, a virtual environment kept with Vera, or `python3`.

Vera loads one scene per renderer, so opening another asset restarts the renderer: the window closes and reopens on the new scene. Game objects stay in memory across the switch, but objects bound to the previous scene's mesh parts are dropped. An import set to **Open alone** replaces the open scene. **Add to scene**, the default, places the model next to what is already there as a mesh object (see below).

## Several models in one scene (the Mesh component)

A game object can carry a **Mesh** component that names a model file (glTF, GLB, USD or MaterialX). The editor builds one Vera scene from every object that has one, so any number of models, armatures included, can be on screen together, and the same model can be used more than once.

- **Adding one:** `+ Mesh` in the Hierarchy, "Add mesh..." on an object's right-click menu, Mesh under "Add component" in the Inspector, "Add to scene" in the Assets panel, or an import with "Add to scene" ticked. With a project the model file is kept under `assets/models`.
- **Parts:** every skinned or morphing mesh of the model becomes a child object (tagged `[part]`), with its own transform and Visible box. The model's animations keep playing.
- **Moving:** animated parts follow their object at once. Static meshes of a model are baked where the object stood, so after moving one the Hierarchy shows a "Rebuild scene" button.
- **Rebuilding:** adding, changing or removing a mesh rebuilds the scene in the background and then restarts the renderer on it, since Vera loads one scene per renderer. The built pack is `worlds/scene.vera` in the project (a temp folder without one) and is reused on the next start when the models have not changed.
- **Saved with the objects:** the objects file stores each mesh as `"mesh": {"asset": "assets/models/hero.glb"}`, and a project that has mesh objects opens on the built scene.

Limits: models cannot be placed in a voxel world, existing `.vera` packs cannot be used as a Mesh (use the model file they were converted from), and `--scene` or a scene picked in the Assets panel still opens that scene alone. Building needs the same Python packages as importing. `tools/compose_scene.py` is the builder.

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
- Vera decides at startup whether a scene can take point lights, so the engine asks for them on every ray traced scene. A scene that cannot take them with the current settings (for example `route.vera` with `--sparse-rt`) starts without, and the Inspector says so. `--no-point-lights` never asks; `--point-lights` fails at startup instead of falling back.
- These need a Vera build that has `vera_set_daylight`. CMake prefers such a checkout when it looks for Vera, and warns at configure time when it ends up with an older one. With an older Vera, point lights replace daylight in mesh scenes, are unavailable in voxel worlds, and are only switched on when the objects file contains a light or with `--point-lights`.
- New meshes cannot be added while running. Vera loads one scene per session, so objects you add are empties and lights; meshes come from the `--scene` file.

## Controls

- **Tab** or **Right-Click on 3D viewport**: Toggle Fly Camera vs. Node Editor UI
- **W A S D / Q E / Shift**: Fly camera movement (Shift = 4x faster)
- **Scroll wheel**: Fly camera speed, in the viewport or while flying. Each notch multiplies it by 1.25, from 0.05 to 2000 m/s; it starts at 4 m/s
- **G**: Toggle Biome Node Graph Editor window
- **F8**: Toggle Vera RT Quality options
- **Middle-Drag / Alt+Left-Drag**: Pan node graph canvas; **Scroll**: Zoom
- **Right-Click Canvas**: Add node by category; **Right-Click Wire**: Disconnect link; **Delete**: Remove selected node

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
