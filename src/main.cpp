#include "core/app.hpp"
#ifdef VERA_ENGINE_MODULE_ASSETS
#include "modules/assets/assets_module.hpp"
#endif
#ifdef VERA_ENGINE_MODULE_SCENE
#include "modules/scene/scene_module.hpp"
#endif
#ifdef VERA_ENGINE_MODULE_VOXEL
#include "modules/voxel/voxel_module.hpp"
#endif
#ifdef VERA_ENGINE_MODULE_BIOME
#include "modules/biome/biome_module.hpp"
#endif

#ifdef VERA_ENGINE_MODULE_OBJECTS
#include "modules/objects/objects_module.hpp"
#endif

#include <cstdio>
#include <exception>

// The stock vera-engine executable: the engine core plus every module this build
// was configured with. A game can instead link engine_core and register its own set.
int main(int argc, char **argv) {
    try {
        engine::core::Application app;
        // Order matters: the scene module claims the renderer's scene when --scene is
        // given, and the voxel world stands down.
#ifdef VERA_ENGINE_MODULE_ASSETS
        // Before the scene module, so --import can choose the scene.
        engine::assets::AssetsModule assets;
        app.addModule(assets);
#endif
#ifdef VERA_ENGINE_MODULE_SCENE
        engine::scene::SceneModule scene;
        app.addModule(scene);
#endif
#ifdef VERA_ENGINE_MODULE_VOXEL
        engine::voxel::VoxelModule voxel;
        app.addModule(voxel);
#endif
#ifdef VERA_ENGINE_MODULE_BIOME
        engine::biome::BiomeModule biome(voxel);
        app.addModule(biome);
#endif
#ifdef VERA_ENGINE_MODULE_OBJECTS
        // Last, so it sees which scene the modules above set up.
        engine::objects::ObjectsModule objects;
        app.addModule(objects);
#endif
        return app.run(argc, argv);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "vera-engine ERROR: %s\n", e.what());
        return 1;
    }
}
