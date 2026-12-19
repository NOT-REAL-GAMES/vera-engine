#pragma once
#include "core/module.hpp"
#include <optional>
#include <vector>

namespace engine::core {

// The engine's application shell: command line, project manifest, window, renderer,
// frame loop and headless rendering. Everything game- or world-specific comes from
// the registered modules.
class Application {
  public:
    // Modules are borrowed and must outlive run(). Register dependencies first.
    void addModule(Module &m) { modules_.push_back(&m); }

    int run(int argc, char **argv);

  private:
    std::vector<Module *> modules_;
    AppOptions options_;
    bool hasProject_ = false;
    ProjectConfig project_;
    // Scene chosen from inside the editor (AppContext::requestScene). While restart_
    // is set, run() starts the interactive session again with it.
    std::optional<std::string> sceneOverride_;
    bool restart_ = false;
    double cameraSpeed_ = 0.0; // fly speed carried across scene switches; 0 = default

    bool parseCli(int argc, char **argv); // false when --help was handled
    void printHelp() const;
    int runHeadless();
    int runInteractive();
    void stopModules(AppContext &ctx);
};

} // namespace engine::core
