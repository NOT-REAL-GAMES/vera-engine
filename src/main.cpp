#include "core/app.hpp"
#ifdef VERA_ENGINE_MODULE_VOXEL
#include "modules/voxel/voxel_module.hpp"
#endif
#ifdef VERA_ENGINE_MODULE_BIOME
#include "modules/biome/biome_module.hpp"
#endif

#include <cstdio>
#include <exception>

// The stock vera-engine executable: the engine core plus every module this build
// was configured with. A game can instead link engine_core and register its own set.
int main(int argc, char **argv) {
    try {
        engine::core::Application app;
#ifdef VERA_ENGINE_MODULE_VOXEL
        engine::voxel::VoxelModule voxel;
        app.addModule(voxel);
#endif
#ifdef VERA_ENGINE_MODULE_BIOME
        engine::biome::BiomeModule biome(voxel);
        app.addModule(biome);
#endif
        return app.run(argc, argv);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "vera-engine ERROR: %s\n", e.what());
        return 1;
    }
}
