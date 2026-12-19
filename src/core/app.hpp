#pragma once
#include "core/module.hpp"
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

    bool parseCli(int argc, char **argv); // false when --help was handled
    void printHelp() const;
    int runHeadless();
    int runInteractive();
    void stopModules(AppContext &ctx);
};

} // namespace engine::core
