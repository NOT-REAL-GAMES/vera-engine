#pragma once
#include "graph/biome_graph.hpp"
#include <string>

namespace engine::graph {

std::string serializeBiomeGraphJson(const BiomeGraph &graph);
bool deserializeBiomeGraphJson(const std::string &json, BiomeGraph &outGraph, std::string *error = nullptr);

bool saveBiomeGraphFile(const std::string &path, const BiomeGraph &graph, std::string *error = nullptr);
bool loadBiomeGraphFile(const std::string &path, BiomeGraph &outGraph, std::string *error = nullptr);

} // namespace engine::graph
