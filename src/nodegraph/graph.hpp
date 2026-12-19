#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

// Generic directed node graph: nodes with typed input and output pins, joined by
// links. It knows nothing about what the nodes compute, so any module can build its
// own node set on top (biome terrain today; materials, behavior or dialogue later).
namespace engine::nodegraph {

// A connection point on a node. PinTypeT is the module's own enum of value types;
// links only join pins of equal type.
template <class PinTypeT> struct Pin {
    uint32_t id = 0;
    uint32_t nodeId = 0;
    std::string name;
    PinTypeT type{};
    bool isOutput = false;
    float defaultValue = 0.0f; // value used while an input pin is unconnected
};

struct Link {
    uint32_t id = 0;
    uint32_t fromPin = 0; // output pin id
    uint32_t toPin = 0;   // input pin id
};

// Storage and structural editing for a graph of NodeT. NodeT must provide
// `uint32_t id` and `std::vector<Pin<...>> inputs, outputs`. The graph stays acyclic
// and each input pin has at most one incoming link.
template <class NodeT> class Graph {
  public:
    using PinT = typename decltype(NodeT::inputs)::value_type;

    uint32_t nextNodeId = 1;
    uint32_t nextPinId = 1;
    uint32_t nextLinkId = 1;
    std::vector<NodeT> nodes;
    std::vector<Link> links;

    // Removes a node and every link touching its pins.
    bool removeNode(uint32_t nodeId) {
        auto it = std::find_if(nodes.begin(), nodes.end(), [&](const NodeT &n) { return n.id == nodeId; });
        if (it == nodes.end())
            return false;
        std::unordered_set<uint32_t> pinIds;
        for (const auto &p : it->inputs) pinIds.insert(p.id);
        for (const auto &p : it->outputs) pinIds.insert(p.id);
        std::erase_if(links, [&](const Link &l) { return pinIds.count(l.fromPin) || pinIds.count(l.toPin); });
        nodes.erase(it);
        return true;
    }

    // Adding edge fromNodeId -> toNodeId creates a cycle iff fromNodeId is reachable from toNodeId.
    bool wouldCreateCycle(uint32_t fromNodeId, uint32_t toNodeId) const {
        if (fromNodeId == toNodeId)
            return true;
        std::vector<uint32_t> stack{toNodeId};
        std::unordered_set<uint32_t> visited;
        while (!stack.empty()) {
            uint32_t cur = stack.back();
            stack.pop_back();
            if (cur == fromNodeId)
                return true;
            if (!visited.insert(cur).second)
                continue;
            const NodeT *cn = findNode(cur);
            if (!cn)
                continue;
            for (const auto &outP : cn->outputs)
                for (const auto &l : links)
                    if (l.fromPin == outP.id)
                        if (const PinT *dst = findPin(l.toPin))
                            stack.push_back(dst->nodeId);
        }
        return false;
    }

    // Adds a directed link from an output pin to an input pin (either order accepted).
    // Returns the new link id, or 0 if the pin types differ or it would create a cycle.
    // Replaces any existing link feeding the input pin.
    uint32_t addLink(uint32_t fromPin, uint32_t toPin) {
        const PinT *src = findPin(fromPin);
        const PinT *dst = findPin(toPin);
        if (!src || !dst)
            return 0;
        // Allow dragging from input to output by swapping
        if (!src->isOutput && dst->isOutput) {
            std::swap(fromPin, toPin);
            std::swap(src, dst);
        }
        if (!src->isOutput || dst->isOutput)
            return 0;
        if (src->type != dst->type)
            return 0;
        if (wouldCreateCycle(src->nodeId, dst->nodeId))
            return 0;
        removeLinksForPin(toPin);
        Link l{nextLinkId++, fromPin, toPin};
        links.push_back(l);
        return l.id;
    }

    bool removeLink(uint32_t linkId) {
        auto it = std::find_if(links.begin(), links.end(), [&](const Link &l) { return l.id == linkId; });
        if (it == links.end())
            return false;
        links.erase(it);
        return true;
    }

    bool removeLinksForPin(uint32_t pinId) {
        return std::erase_if(links, [&](const Link &l) { return l.fromPin == pinId || l.toPin == pinId; }) != 0;
    }

    NodeT *findNode(uint32_t nodeId) noexcept {
        for (auto &n : nodes)
            if (n.id == nodeId)
                return &n;
        return nullptr;
    }
    const NodeT *findNode(uint32_t nodeId) const noexcept {
        for (const auto &n : nodes)
            if (n.id == nodeId)
                return &n;
        return nullptr;
    }
    PinT *findPin(uint32_t pinId) noexcept {
        for (auto &n : nodes) {
            for (auto &p : n.inputs)
                if (p.id == pinId) return &p;
            for (auto &p : n.outputs)
                if (p.id == pinId) return &p;
        }
        return nullptr;
    }
    const PinT *findPin(uint32_t pinId) const noexcept {
        for (const auto &n : nodes) {
            for (const auto &p : n.inputs)
                if (p.id == pinId) return &p;
            for (const auto &p : n.outputs)
                if (p.id == pinId) return &p;
        }
        return nullptr;
    }

    // Pin id of a node's index-th output/input, or 0 when out of range.
    uint32_t outputPin(uint32_t nodeId, size_t index = 0) const noexcept {
        const NodeT *n = findNode(nodeId);
        return (n && index < n->outputs.size()) ? n->outputs[index].id : 0;
    }
    uint32_t inputPin(uint32_t nodeId, size_t index = 0) const noexcept {
        const NodeT *n = findNode(nodeId);
        return (n && index < n->inputs.size()) ? n->inputs[index].id : 0;
    }
};

} // namespace engine::nodegraph
