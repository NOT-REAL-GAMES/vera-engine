# Vera Engine (Milestone 1)

Standalone C++23 voxel RPG engine and live non-destructive **Biome Node Graph Editor**, linking Vera as a pure renderer library (\`libvera.so\`).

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

## Controls

- **Tab** or **Right-Click on 3D viewport**: Toggle Fly Camera vs. Node Editor UI
- **W A S D / Q E / Shift**: Fly camera movement (Shift = fast)
- **G**: Toggle Biome Node Graph Editor window
- **F8**: Toggle Vera RT Quality options
- **Middle-Drag / Alt+Left-Drag**: Pan node graph canvas; **Scroll**: Zoom
- **Right-Click Canvas**: Add node by category; **Right-Click Wire**: Disconnect link; **Delete**: Remove selected node

## Tests

\`\`\`bash
ctest --test-dir /run/media/tremor/meow/vera-engine/build --output-on-failure
\`\`\`
