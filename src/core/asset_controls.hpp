#pragma once
#include "core/module.hpp"
#include <imgui.h>

namespace engine::core {

// Both the Scene panel and Inspector address the same placement-local clip.
inline void drawLivePlayback(AppContext &ctx, uint64_t id, uint32_t index, LivePart &part) {
    ImGui::TextDisabled("%u joints, %u morph targets, %u clips", part.info.joint_count, part.info.target_count,
                        part.info.clip_count);
    if (!part.info.clip_count) return;
    ImGui::BeginDisabled(ctx.imports.locked(id));
    int clip = part.clip;
    bool loop = part.loop;
    bool replay = ImGui::RadioButton("Rest pose", &clip, -1);
    for (uint32_t i = 0; i < part.info.clip_count; ++i) {
        char label[32];
        std::snprintf(label, sizeof(label), "Clip %u", i);
        replay |= ImGui::RadioButton(label, &clip, int(i));
    }
    replay |= ImGui::Checkbox("Loop", &loop);
    if (replay) {
        if (vera_asset_actor_play(ctx.renderer.get(), id, index, clip < 0 ? VERA_ACTOR_CLIP_NONE : uint32_t(clip), loop)) {
            part.clip = clip;
            part.loop = loop;
        } else ctx.imports.error = vera_error();
    }
    ImGui::EndDisabled();
}
} // namespace engine::core
