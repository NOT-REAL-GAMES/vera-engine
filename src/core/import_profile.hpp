#pragma once
#include <vera/vera.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string_view>
#include <vector>

namespace engine::core {

// Opt-in diagnostics. Slot ownership ties delayed GPU measurements to the
// import that actually submitted the frame, including the frame of acceptance.
class ImportProfile {
    struct Samples {
        std::vector<double> frame, cpu, gpu, input;
        uint64_t ram = 0, vram = 0;
    };
    std::array<uint64_t, VERA_IN_FLIGHT> attempts_{};
    std::map<uint64_t, Samples> data_;
    static void report(uint64_t attempt, const char *metric, std::vector<double> &values) {
        if (values.empty()) return;
        std::sort(values.begin(), values.end());
        auto p = [&](double q) { return values[size_t(std::ceil(q * values.size())) - 1]; };
        const auto over = values.end() - std::upper_bound(values.begin(), values.end(), 16.67);
        std::printf("vera-engine: attempt=%llu %s n=%zu p95=%.3f p99=%.3f max=%.3f over_16.67ms=%.2f%%\n",
                    static_cast<unsigned long long>(attempt), metric, values.size(), p(.95), p(.99),
                    values.back(), 100. * double(over) / double(values.size()));
    }
  public:
    const bool enabled = [] {
        auto *value = std::getenv("VERA_IMPORT_PROFILE");
        return value && std::string_view(value) == "1";
    }();
    void submitted(uint32_t slot, uint64_t attempt, double frameMs, double inputMs) {
        attempts_[slot] = attempt;
        auto &samples = data_[attempt];
        samples.frame.push_back(frameMs);
        if (inputMs >= 0.) samples.input.push_back(inputMs);
    }
    void collected(uint32_t slot, const VeraMetrics &m) {
        auto &samples = data_[attempts_[slot]];
        samples.cpu.push_back(m.cpu_ms);
        samples.gpu.push_back(m.gpu_ms);
        samples.ram = std::max(samples.ram, m.ram_bytes);
        samples.vram = std::max(samples.vram, m.vram_bytes);
    }
    void print() {
        for (auto &[id, samples] : data_) {
            report(id, "frame_ms", samples.frame);
            report(id, "renderer_cpu_ms", samples.cpu);
            report(id, "renderer_gpu_ms", samples.gpu);
            report(id, "input_to_submit_ms", samples.input);
            std::printf("vera-engine: attempt=%llu peak_reported_ram_bytes=%llu peak_reported_vram_bytes=%llu\n",
                        static_cast<unsigned long long>(id), static_cast<unsigned long long>(samples.ram),
                        static_cast<unsigned long long>(samples.vram));
        }
    }
};
} // namespace engine::core
