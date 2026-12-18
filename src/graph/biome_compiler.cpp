#include "graph/biome_compiler.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace engine::graph {
namespace {

inline uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

inline uint32_t hash3i(int32_t x, int32_t y, int32_t z, uint32_t seed) noexcept {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(z) * 2147483647u + seed * 1597334677u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float hashFloat(uint32_t h) noexcept {
    return float(h & 0x00ffffffu) * (1.0f / 16777216.0f);
}

inline float fade5(float t) noexcept { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
inline float smoothstep01(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float valueNoise2D(float x, float z, uint32_t seed) noexcept {
    int32_t ix = int32_t(std::floor(x));
    int32_t iz = int32_t(std::floor(z));
    float fx = smoothstep01(x - float(ix));
    float fz = smoothstep01(z - float(iz));
    float v00 = hashFloat(hash3i(ix, 0, iz, seed));
    float v10 = hashFloat(hash3i(ix + 1, 0, iz, seed));
    float v01 = hashFloat(hash3i(ix, 0, iz + 1, seed));
    float v11 = hashFloat(hash3i(ix + 1, 0, iz + 1, seed));
    float a = v00 + (v10 - v00) * fx;
    float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fz;
}

inline float valueNoise3D(float x, float y, float z, uint32_t seed) noexcept {
    int32_t ix = int32_t(std::floor(x));
    int32_t iy = int32_t(std::floor(y));
    int32_t iz = int32_t(std::floor(z));
    float fx = smoothstep01(x - float(ix));
    float fy = smoothstep01(y - float(iy));
    float fz = smoothstep01(z - float(iz));
    auto h = [&](int32_t dx, int32_t dy, int32_t dz) {
        return hashFloat(hash3i(ix + dx, iy + dy, iz + dz, seed));
    };
    float c00 = h(0, 0, 0) + (h(1, 0, 0) - h(0, 0, 0)) * fx;
    float c10 = h(0, 1, 0) + (h(1, 1, 0) - h(0, 1, 0)) * fx;
    float c01 = h(0, 0, 1) + (h(1, 0, 1) - h(0, 0, 1)) * fx;
    float c11 = h(0, 1, 1) + (h(1, 1, 1) - h(0, 1, 1)) * fx;
    float c0 = c00 + (c10 - c00) * fy;
    float c1 = c01 + (c11 - c01) * fy;
    return c0 + (c1 - c0) * fz;
}

inline float perlin2D(float x, float z, uint32_t seed) noexcept {
    int32_t ix = int32_t(std::floor(x));
    int32_t iz = int32_t(std::floor(z));
    float fx = x - float(ix);
    float fz = z - float(iz);
    float ux = fade5(fx);
    float uz = fade5(fz);
    auto grad = [&](int32_t cx, int32_t cz, float dx, float dz) {
        uint32_t h = hash3i(cx, 0, cz, seed) & 7u;
        static constexpr float gx[8] = {1, -1, 1, -1, 1, -1, 0, 0};
        static constexpr float gz[8] = {0, 0, 1, 1, -1, -1, 1, -1};
        return gx[h] * dx + gz[h] * dz;
    };
    float n00 = grad(ix, iz, fx, fz);
    float n10 = grad(ix + 1, iz, fx - 1.0f, fz);
    float n01 = grad(ix, iz + 1, fx, fz - 1.0f);
    float n11 = grad(ix + 1, iz + 1, fx - 1.0f, fz - 1.0f);
    float a = n00 + (n10 - n00) * ux;
    float b = n01 + (n11 - n01) * ux;
    return std::clamp(0.5f + 0.5f * (a + (b - a) * uz), 0.0f, 1.0f);
}

inline float fbm2D(float x, float z, uint32_t seed, int octaves, float lacunarity, float gain) noexcept {
    octaves = std::clamp(octaves, 1, 8);
    float sum = 0.0f, amp = 0.5f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * valueNoise2D(x * freq, z * freq, seed + uint32_t(i) * 1013u);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

inline float ridged2D(float x, float z, uint32_t seed, int octaves, float lacunarity, float gain) noexcept {
    octaves = std::clamp(octaves, 1, 8);
    float sum = 0.0f, amp = 0.5f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        float n = valueNoise2D(x * freq, z * freq, seed + uint32_t(i) * 2027u);
        float r = 1.0f - std::abs(2.0f * n - 1.0f);
        sum += amp * r * r;
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

inline void voronoi2D(float x, float z, uint32_t seed, float &outF1, float &outCell) noexcept {
    int32_t ix = int32_t(std::floor(x));
    int32_t iz = int32_t(std::floor(z));
    float bestD2 = 1e9f;
    uint32_t bestH = 0;
    for (int32_t dz = -1; dz <= 1; ++dz) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            uint32_t h1 = hash3i(ix + dx, 11, iz + dz, seed);
            uint32_t h2 = hash3i(ix + dx, 37, iz + dz, seed ^ 0x9e3779b9u);
            float px = float(ix + dx) + hashFloat(h1);
            float pz = float(iz + dz) + hashFloat(h2);
            float rx = px - x;
            float rz = pz - z;
            float d2 = rx * rx + rz * rz;
            if (d2 < bestD2) {
                bestD2 = d2;
                bestH = h1;
            }
        }
    }
    outF1 = std::min(std::sqrt(bestD2), 1.5f);
    outCell = hashFloat(bestH);
}

// Analytical-derivative 2D value noise for fast O(1) hydraulic/thermal erosion detail.
inline void valueNoise2DGrad(float x, float z, uint32_t seed, float &val, float &dx, float &dz) noexcept {
    int32_t ix = int32_t(std::floor(x));
    int32_t iz = int32_t(std::floor(z));
    float fx = x - float(ix);
    float fz = z - float(iz);
    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uz = fz * fz * (3.0f - 2.0f * fz);
    float dux = 6.0f * fx * (1.0f - fx);
    float duz = 6.0f * fz * (1.0f - fz);
    float v00 = hashFloat(hash3i(ix, 0, iz, seed));
    float v10 = hashFloat(hash3i(ix + 1, 0, iz, seed));
    float v01 = hashFloat(hash3i(ix, 0, iz + 1, seed));
    float v11 = hashFloat(hash3i(ix + 1, 0, iz + 1, seed));
    float k0 = v00;
    float k1 = v10 - v00;
    float k2 = v01 - v00;
    float k3 = v00 - v10 - v01 + v11;
    val = k0 + k1 * ux + k2 * uz + k3 * ux * uz;
    dx = (k1 + k3 * uz) * dux;
    dz = (k2 + k3 * ux) * duz;
}

inline CompiledCurveData buildCurveData(const NodeParams &p) noexcept {
    CompiledCurveData cd{};
    cd.count = std::clamp(p.curveCount, 2, NodeParams::kMaxCurvePoints);
    cd.inMin = p.minVal;
    cd.inMax = p.maxVal;
    std::array<std::pair<float, float>, NodeParams::kMaxCurvePoints> pts{};
    for (int i = 0; i < cd.count; ++i)
        pts[i] = {p.curveT[i], p.curveV[i]};
    std::sort(pts.begin(), pts.begin() + cd.count, [](const auto &a, const auto &b) { return a.first < b.first; });
    for (int i = 0; i < cd.count; ++i) {
        cd.t[i] = pts[i].first;
        cd.v[i] = pts[i].second;
    }
    float d[NodeParams::kMaxCurvePoints]{};
    for (int i = 0; i < cd.count - 1; ++i) {
        cd.h[i] = std::max(1e-5f, cd.t[i + 1] - cd.t[i]);
        d[i] = (cd.v[i + 1] - cd.v[i]) / cd.h[i];
    }
    cd.m[0] = d[0];
    cd.m[cd.count - 1] = d[cd.count - 2];
    for (int i = 1; i < cd.count - 1; ++i) {
        cd.m[i] = (d[i - 1] * d[i] <= 0.0f) ? 0.0f : 0.5f * (d[i - 1] + d[i]);
    }
    for (int i = 0; i < cd.count - 1; ++i) {
        if (std::abs(d[i]) < 1e-6f) {
            cd.m[i] = 0.0f;
            cd.m[i + 1] = 0.0f;
        } else {
            float a = cd.m[i] / d[i];
            float b = cd.m[i + 1] / d[i];
            float r2 = a * a + b * b;
            if (r2 > 9.0f) {
                float tau = 3.0f / std::sqrt(r2);
                cd.m[i] = tau * a * d[i];
                cd.m[i + 1] = tau * b * d[i];
            }
        }
    }
    return cd;
}

inline float evalCompiledCurve(const CompiledCurveData &cd, float x) noexcept {
    const float span = cd.inMax - cd.inMin;
    const float u = (std::abs(span) > 1e-6f) ? (x - cd.inMin) / span : 0.0f;
    if (u <= cd.t[0]) return cd.v[0];
    if (u >= cd.t[cd.count - 1]) return cd.v[cd.count - 1];
    int seg = 0;
    for (int i = 0; i < cd.count - 1; ++i) {
        if (u >= cd.t[i] && u <= cd.t[i + 1]) { seg = i; break; }
    }
    const float t = std::clamp((u - cd.t[seg]) / cd.h[seg], 0.0f, 1.0f);
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * cd.v[seg] +
           (t3 - 2.0f * t2 + t) * cd.h[seg] * cd.m[seg] +
           (-2.0f * t3 + 3.0f * t2) * cd.v[seg + 1] +
           (t3 - t2) * cd.h[seg] * cd.m[seg + 1];
}

inline void execOps(const CompiledBiomeGraph &cg, const std::vector<CompiledOp> &ops,
                    float *regs, float x, float y, float z, float slope) noexcept {
    for (const auto &op : ops) {
        switch (op.kind) {
        case NodeKind::WorldCoord:
            regs[op.outReg[0]] = x;
            regs[op.outReg[1]] = z;
            regs[op.outReg[2]] = y;
            break;
        case NodeKind::Constant:
        case NodeKind::MaterialId:
            regs[op.outReg[0]] = op.p0;
            break;
        case NodeKind::FBM2D: {
            float nx = regs[op.inReg[0]] * op.p0;
            float nz = regs[op.inReg[1]] * op.p0;
            regs[op.outReg[0]] = fbm2D(nx, nz, op.seed, op.i0, op.p1, op.p2);
            break;
        }
        case NodeKind::RidgedNoise2D: {
            float nx = regs[op.inReg[0]] * op.p0;
            float nz = regs[op.inReg[1]] * op.p0;
            regs[op.outReg[0]] = ridged2D(nx, nz, op.seed, op.i0, op.p1, op.p2);
            break;
        }
        case NodeKind::ValueNoise2D:
            regs[op.outReg[0]] = valueNoise2D(regs[op.inReg[0]] * op.p0, regs[op.inReg[1]] * op.p0, op.seed);
            break;
        case NodeKind::Perlin2D:
            regs[op.outReg[0]] = perlin2D(regs[op.inReg[0]] * op.p0, regs[op.inReg[1]] * op.p0, op.seed);
            break;
        case NodeKind::Voronoi2D: {
            float f1 = 0.0f, cell = 0.0f;
            voronoi2D(regs[op.inReg[0]] * op.p0, regs[op.inReg[1]] * op.p0, op.seed, f1, cell);
            regs[op.outReg[0]] = f1;
            regs[op.outReg[1]] = cell;
            break;
        }
        case NodeKind::DomainWarp2D: {
            float ix = regs[op.inReg[0]];
            float iz = regs[op.inReg[1]];
            float wx = (fbm2D(ix * op.p0 + 13.7f, iz * op.p0 - 9.2f, op.seed, op.i0, 2.0f, 0.5f) - 0.5f) * 2.0f * op.p1;
            float wz = (fbm2D(ix * op.p0 - 27.1f, iz * op.p0 + 18.4f, op.seed + 7919u, op.i0, 2.0f, 0.5f) - 0.5f) * 2.0f * op.p1;
            regs[op.outReg[0]] = ix + wx;
            regs[op.outReg[1]] = iz + wz;
            break;
        }
        case NodeKind::CaveNoise3D: {
            float nx = regs[op.inReg[0]] * op.p0;
            float ny = regs[op.inReg[1]] * op.p0 * 1.25f;
            float nz = regs[op.inReg[2]] * op.p0;
            float n1 = valueNoise3D(nx, ny, nz, op.seed);
            float n2 = valueNoise3D(nx * 2.05f + 11.3f, ny * 2.05f, nz * 2.05f - 7.1f, op.seed + 3571u);
            float v = (op.i0 <= 1) ? n1 : (0.68f * n1 + 0.32f * n2);
            regs[op.outReg[0]] = v - op.p1;
            break;
        }
        case NodeKind::Add:
            regs[op.outReg[0]] = regs[op.inReg[0]] + regs[op.inReg[1]];
            break;
        case NodeKind::Sub:
            regs[op.outReg[0]] = regs[op.inReg[0]] - regs[op.inReg[1]];
            break;
        case NodeKind::Mul:
            regs[op.outReg[0]] = regs[op.inReg[0]] * regs[op.inReg[1]];
            break;
        case NodeKind::Min:
            regs[op.outReg[0]] = std::min(regs[op.inReg[0]], regs[op.inReg[1]]);
            break;
        case NodeKind::Max:
            regs[op.outReg[0]] = std::max(regs[op.inReg[0]], regs[op.inReg[1]]);
            break;
        case NodeKind::Clamp:
            regs[op.outReg[0]] = std::clamp(regs[op.inReg[0]], op.p0, op.p1);
            break;
        case NodeKind::Abs:
            regs[op.outReg[0]] = std::abs(regs[op.inReg[0]]);
            break;
        case NodeKind::Power: {
            float b = std::max(0.0f, regs[op.inReg[0]]);
            float e = (op.i0 != 0) ? regs[op.inReg[1]] : op.p0;
            regs[op.outReg[0]] = std::pow(b, std::clamp(e, 0.05f, 12.0f));
            break;
        }
        case NodeKind::Smoothstep: {
            float span = op.p1 - op.p0;
            float t = (std::abs(span) > 1e-6f) ? (regs[op.inReg[0]] - op.p0) / span : 0.0f;
            regs[op.outReg[0]] = smoothstep01(t);
            break;
        }
        case NodeKind::Remap: {
            float span = op.p1 - op.p0;
            float t = (std::abs(span) > 1e-6f) ? (regs[op.inReg[0]] - op.p0) / span : 0.0f;
            regs[op.outReg[0]] = op.p2 + (op.p3 - op.p2) * t;
            break;
        }
        case NodeKind::Lerp: {
            float t = std::clamp(regs[op.inReg[2]], 0.0f, 1.0f);
            regs[op.outReg[0]] = regs[op.inReg[0]] + (regs[op.inReg[1]] - regs[op.inReg[0]]) * t;
            break;
        }
        case NodeKind::Terrace: {
            float v = regs[op.inReg[0]];
            float span = std::max(1e-4f, op.p1 - op.p0);
            float steps = float(std::max(1, op.i0));
            float u = std::clamp((v - op.p0) / span, 0.0f, 1.0f) * steps;
            float idx = std::floor(u);
            float frac = u - idx;
            float sm = std::clamp(op.p2, 0.01f, 0.5f);
            float stepFrac = smoothstep01((frac - (1.0f - sm)) / sm);
            float outU = (idx + stepFrac) / steps;
            regs[op.outReg[0]] = op.p0 + outU * span;
            break;
        }
        case NodeKind::HeightMask: {
            float h = regs[op.inReg[0]];
            float sm = std::max(0.05f, op.p2);
            float lo = smoothstep01((h - (op.p0 - sm)) / (2.0f * sm));
            float hi = 1.0f - smoothstep01((h - (op.p1 - sm)) / (2.0f * sm));
            regs[op.outReg[0]] = lo * hi;
            break;
        }
        case NodeKind::SlopeMask: {
            float span = std::max(1e-4f, op.p1 - op.p0);
            regs[op.outReg[0]] = smoothstep01((slope - op.p0) / span);
            break;
        }
        case NodeKind::Curve: {
            const auto &cd = cg.curves[op.extraIdx];
            regs[op.outReg[0]] = evalCompiledCurve(cd, regs[op.inReg[0]]);
            break;
        }
        case NodeKind::ClimateMap: {
            float px = (op.inReg[0] == 0xffffu) ? x : regs[op.inReg[0]];
            float pz = (op.inReg[1] == 0xffffu) ? z : regs[op.inReg[1]];
            float warp = op.p3;
            float wx = (fbm2D(px * 0.0025f, pz * 0.0025f, op.seed + 101u, 3, 2.0f, 0.5f) - 0.5f) * 2.0f * warp;
            float wz = (fbm2D(px * 0.0025f, pz * 0.0025f, op.seed + 211u, 3, 2.0f, 0.5f) - 0.5f) * 2.0f * warp;
            float qx = px + wx;
            float qz = pz + wz;
            // Contrast-stretched temperature & moisture so full 0..1 climate space is visited cleanly
            float tRaw = fbm2D(qx * op.p0, qz * op.p0, op.seed + 307u, 4, 2.03f, 0.5f);
            float mRaw = fbm2D(qx * op.p1, qz * op.p1, op.seed + 613u, 4, 2.03f, 0.5f);
            float cRaw = fbm2D(qx * op.p2, qz * op.p2, op.seed + 919u, 4, 2.03f, 0.5f);
            regs[op.outReg[0]] = std::clamp((tRaw - 0.22f) / 0.56f, 0.0f, 1.0f);
            regs[op.outReg[1]] = std::clamp((mRaw - 0.22f) / 0.56f, 0.0f, 1.0f);
            regs[op.outReg[2]] = std::clamp((cRaw - 0.5f) * 2.8f, -1.0f, 1.0f);
            break;
        }
        case NodeKind::BiomeBlend4: {
            const auto &bd = cg.blends[op.extraIdx];
            float T = regs[op.inReg[0]];
            float M = regs[op.inReg[1]];
            float w[4]{};
            float maxLog = -1e30f;
            float logW[4]{};
            for (int i = 0; i < 4; ++i) {
                float dt = T - bd.temp[i];
                float dm = M - bd.moist[i];
                logW[i] = -bd.sharpness * (dt * dt + dm * dm);
                if (logW[i] > maxLog) maxLog = logW[i];
            }
            float wSum = 0.0f;
            int domIdx = 0;
            float bestW = -1.0f;
            for (int i = 0; i < 4; ++i) {
                w[i] = std::exp(logW[i] - maxLog);
                wSum += w[i];
            }
            const float invSum = (wSum > 1e-8f) ? (1.0f / wSum) : 0.25f;
            float hOut = 0.0f;
            float tOut = 0.0f;
            for (int i = 0; i < 4; ++i) {
                w[i] *= invSum;
                if (w[i] > bestW) { bestW = w[i]; domIdx = i; }
                hOut += w[i] * regs[op.inReg[2 + i]];
                tOut += w[i] * regs[op.inReg[10 + i]];
            }
            // Coherent organic biome border selection (low-frequency noise avoids salt-and-pepper speckling)
            int matIdx = domIdx;
            if (bestW < 0.72f) {
                float n = fbm2D(x * 0.035f, z * 0.035f, op.seed + 547u, 2, 2.0f, 0.5f);
                float bestScore = -1.0f;
                for (int i = 0; i < 4; ++i) {
                    float jitter = (hashFloat(hash3i(i, 19, 31, op.seed)) - 0.5f) * 0.16f + (n - 0.5f) * 0.24f * (i & 1 ? 1.0f : -1.0f);
                    float sc = w[i] + jitter * w[i];
                    if (sc > bestScore) { bestScore = sc; matIdx = i; }
                }
            }
            regs[op.outReg[0]] = hOut;
            regs[op.outReg[1]] = regs[op.inReg[6 + matIdx]];
            regs[op.outReg[2]] = tOut;
            regs[op.outReg[3]] = float(domIdx);
            break;
        }
        case NodeKind::RiverCarve: {
            float px = (op.inReg[0] == 0xffffu) ? x : regs[op.inReg[0]];
            float pz = (op.inReg[1] == 0xffffu) ? z : regs[op.inReg[1]];
            float hIn = regs[op.inReg[2]];
            float waterLvl = regs[op.inReg[3]];
            float sc = op.p0;
            float warp = op.p1;
            float width = std::max(0.005f, op.p2);
            float depth = std::max(0.0f, op.p3);
            float bankSmooth = std::clamp(op.p4, 0.05f, 1.0f);
            float wx = (fbm2D(px * sc * 1.35f, pz * sc * 1.35f, op.seed + 41u, 3, 2.0f, 0.5f) - 0.5f) * 2.0f * warp;
            float wz = (fbm2D(px * sc * 1.35f, pz * sc * 1.35f, op.seed + 83u, 3, 2.0f, 0.5f) - 0.5f) * 2.0f * warp;
            float n = perlin2D((px + wx) * sc, (pz + wz) * sc, op.seed + 131u) * 2.0f - 1.0f;
            float dist = std::abs(n);
            float bankWidth = width * (1.0f + 2.4f * bankSmooth);
            float bankMask = 1.0f - smoothstep01(dist / std::max(1e-4f, bankWidth));
            float chanMask = 1.0f - smoothstep01(dist / width);
            float riverBed = waterLvl - depth * (0.28f + 0.72f * chanMask);
            // Smoothly carve terrain down toward riverBed without raising ocean floors
            float carved = hIn;
            if (hIn > riverBed && bankMask > 1e-4f) {
                float blend = std::pow(bankMask, 1.0f + (1.0f - bankSmooth) * 1.4f);
                carved = hIn + (riverBed - hIn) * blend;
            }
            regs[op.outReg[0]] = carved;
            regs[op.outReg[1]] = std::clamp(bankMask * (hIn > waterLvl - 4.0f ? 1.0f : 0.0f), 0.0f, 1.0f);
            break;
        }
        case NodeKind::ErosionDetail: {
            float px = (op.inReg[0] == 0xffffu) ? x : regs[op.inReg[0]];
            float pz = (op.inReg[1] == 0xffffu) ? z : regs[op.inReg[1]];
            float hIn = regs[op.inReg[2]];
            float sc = op.p0;
            float strength = op.p1;
            float ridgeSharp = std::max(0.0f, op.p2);
            float talusBias = std::clamp(op.p3, 0.0f, 1.0f);
            int octs = std::clamp(op.i0, 1, 8);
            float sum = 0.0f;
            float amp = 0.55f;
            float freq = 1.0f;
            float dSumX = 0.0f, dSumZ = 0.0f;
            float gullyAcc = 0.0f;
            for (int i = 0; i < octs; ++i) {
                float v = 0.0f, gx = 0.0f, gz = 0.0f;
                valueNoise2DGrad(px * sc * freq, pz * sc * freq, op.seed + uint32_t(i) * 1571u, v, gx, gz);
                dSumX += gx;
                dSumZ += gz;
                float gMag = std::sqrt(dSumX * dSumX + dSumZ * dSumZ);
                float damp = 1.0f / (1.0f + ridgeSharp * gMag);
                float ridged = 1.0f - std::abs(2.0f * v - 1.0f);
                sum += amp * ridged * damp;
                gullyAcc += amp * (1.0f - ridged) * (1.0f - damp);
                amp *= 0.52f;
                freq *= 2.04f;
            }
            // Talus bias fills low valleys softly while carving ridges & gullies on higher slopes
            float elevFactor = smoothstep01((hIn + 2.0f) / 22.0f);
            float delta = ((sum - 0.52f) - talusBias * 0.35f * gullyAcc) * strength * elevFactor;
            regs[op.outReg[0]] = hIn + delta;
            regs[op.outReg[1]] = std::clamp(gullyAcc * 2.2f * elevFactor, 0.0f, 1.0f);
            break;
        }
        case NodeKind::MaterialBlend: {
            float mask = regs[op.inReg[2]];
            regs[op.outReg[0]] = (mask >= op.p0) ? regs[op.inReg[1]] : regs[op.inReg[0]];
            break;
        }
        case NodeKind::OutputTerrain:
        case NodeKind::Count:
            break;
        }
    }
}

void veraEvalColumnBridge(void *user, float x, float z, VeraVoxelColumn *out) {
    const auto *cg = static_cast<const CompiledBiomeGraph *>(user);
    *out = cg->evalColumn(x, z);
}

uint8_t veraEvalVoxelBridge(void *user, float x, float y, float z,
                            const VeraVoxelColumn *col, float voxelSize, uint32_t lod) {
    const auto *cg = static_cast<const CompiledBiomeGraph *>(user);
    return cg->evalVoxel(x, y, z, *col, voxelSize, lod);
}

} // namespace

float CompiledBiomeGraph::evalHeightOnly(float x, float z) const noexcept {
    if (!valid)
        return 0.0f;
    float regs[kMaxRegs];
    std::memcpy(regs, constInit.data(), constInit.size() * sizeof(float));
    execOps(*this, heightOps, regs, x, 0.0f, z, 0.0f);
    float h = regs[regHeight];
    return std::isfinite(h) ? std::clamp(h, -256.0f, 256.0f) : 0.0f;
}

VeraVoxelColumn CompiledBiomeGraph::evalColumn(float x, float z) const noexcept {
    VeraVoxelColumn out{};
    out.height = 0.0f;
    out.water_level = defaultWaterLevel;
    out.slope = 0.0f;
    out.tree_density = 0.0f;
    out.surface_mat = 0;
    out.sub_mat = 3;
    out.rock_mat = 4;
    out.water_mat = 20;
    if (!valid)
        return out;

    float h0 = evalHeightOnly(x, z);
    float hx = evalHeightOnly(x + 1.0f, z);
    float hz = evalHeightOnly(x, z + 1.0f);
    float slope = std::sqrt((hx - h0) * (hx - h0) + (hz - h0) * (hz - h0));

    float regs[kMaxRegs];
    std::memcpy(regs, constInit.data(), constInit.size() * sizeof(float));
    execOps(*this, columnOps, regs, x, h0, z, slope);

    out.height = std::isfinite(regs[regHeight]) ? std::clamp(regs[regHeight], -256.0f, 256.0f) : h0;
    out.water_level = std::isfinite(regs[regWater]) ? regs[regWater] : defaultWaterLevel;
    out.slope = slope;
    out.tree_density = std::isfinite(regs[regTreeDensity]) ? std::clamp(regs[regTreeDensity], 0.0f, 1.0f) : 0.0f;
    out.surface_mat = uint16_t(std::clamp(int(std::lround(regs[regSurfaceMat])), 0, 23));
    out.sub_mat = uint16_t(std::clamp(int(std::lround(regs[regSubMat])), 0, 23));
    out.rock_mat = uint16_t(std::clamp(int(std::lround(regs[regCliffMat])), 0, 23));
    out.water_mat = 20;
    return out;
}

uint8_t CompiledBiomeGraph::evalVoxel(float x, float y, float z, const VeraVoxelColumn &col,
                                      float voxelSize, uint32_t lod) const noexcept {
    // 1. Procedural trees & foliage scatter in L0..L1 when tree_density > 0
    if (lod <= 1u && col.tree_density > 0.01f && y > col.water_level + 0.6f &&
        y >= col.height - 0.5f && y <= col.height + 11.5f) {
        constexpr float cellSz = 7.0f;
        int32_t cx = int32_t(std::floor(x / cellSz));
        int32_t cz = int32_t(std::floor(z / cellSz));
        uint32_t treeSeed = uint32_t(splitmix64(seed ^ 0x51a7c3d9ull));
        uint32_t ch = hash3i(cx, 73, cz, treeSeed);
        float chance = hashFloat(ch);
        if (chance < col.tree_density * 0.55f) {
            float ox = (float(cx) + 0.2f + 0.6f * hashFloat(ch ^ 0x9e3779b9u)) * cellSz;
            float oz = (float(cz) + 0.2f + 0.6f * hashFloat(ch ^ 0x85ebca6bu)) * cellSz;
            float dx = x - ox, dz = z - oz;
            float r2 = dx * dx + dz * dz;
            if (r2 < 7.2f) {
                float baseH = evalHeightOnly(ox, oz);
                if (baseH > col.water_level + 1.0f && col.slope < 0.85f) {
                    float dy = y - baseH;
                    uint32_t kind = (ch >> 24) & 3u;
                    float trunkH = 3.0f + hashFloat(ch ^ 0xc2b2ae35u) * 3.2f;
                    float trunkR = (kind == 1) ? 0.28f : 0.35f;
                    if (dy >= -0.3f && dy <= trunkH && r2 <= trunkR * trunkR)
                        return uint8_t(((kind == 2) ? 12u : 11u) + 1u);
                    if (kind == 1) { // Pine cone
                        if (dy >= 1.3f && dy <= trunkH + 3.8f) {
                            float t = (dy - 1.3f) / (trunkH + 2.5f);
                            float coneR = (1.0f - t) * 2.1f + 0.22f * std::sin(dy * 5.0f);
                            if (r2 <= coneR * coneR && valueNoise3D(x * 1.1f, y * 1.1f, z * 1.1f, treeSeed) > 0.28f)
                                return uint8_t(13u + 1u);
                        }
                    } else { // Rounded oak / autumn crown
                        float crownY = trunkH + 0.7f;
                        float crownR = 1.65f + hashFloat(ch ^ 0x27d4eb2fu) * 0.65f;
                        float cdy = (y - (baseH + crownY)) * 1.15f;
                        float d2 = r2 + cdy * cdy;
                        if (d2 <= crownR * crownR) {
                            if (d2 < (crownR * 0.60f) * (crownR * 0.60f) ||
                                valueNoise3D(x, y, z, treeSeed + 31u) > 0.36f)
                                return uint8_t(((kind == 3) ? 15u : 14u) + 1u);
                        }
                    }
                }
            }
        }
    }

    // 2. Terrain solid + optional 3D caves/overhangs
    float depth = col.height - y;
    if (depth >= 0.0f) {
        if (hasCave3D && lod <= 2u && depth > 1.2f && depth < 17.5f && y > col.water_level + 0.6f) {
            float regs[kMaxRegs];
            std::memcpy(regs, constInit.data(), constInit.size() * sizeof(float));
            execOps(*this, caveOps, regs, x, y, z, col.slope);
            if (regs[regCave] > 0.0f)
                return 0u;
        }
        uint16_t mat = col.rock_mat;
        if (depth < std::max(0.45f, voxelSize * 1.1f))
            mat = col.surface_mat;
        else if (depth < 2.6f)
            mat = (col.slope > 1.0f) ? col.rock_mat : col.sub_mat;
        return uint8_t((mat % 24u) + 1u);
    }

    // 3. Water fill
    if (y <= col.water_level)
        return uint8_t((col.water_mat % 24u) + 1u);

    return 0u;
}

VeraVoxelGenerator CompiledBiomeGraph::asVeraGenerator() const noexcept {
    VeraVoxelGenerator gen{};
    gen.user_data = const_cast<CompiledBiomeGraph *>(this);
    gen.eval_column = veraEvalColumnBridge;
    gen.eval_voxel = veraEvalVoxelBridge;
    gen.default_water_level = defaultWaterLevel;
    gen.generation = generation;
    return gen;
}

std::shared_ptr<const CompiledBiomeGraph> compileBiomeGraph(const BiomeGraph &graph, uint64_t generation) {
    auto out = std::make_shared<CompiledBiomeGraph>();
    out->seed = graph.seed;
    out->generation = generation;

    const Node *sink = graph.findOutputNode();
    if (!sink) {
        out->error = "Missing OutputTerrain node";
        return out;
    }

    std::unordered_map<uint32_t, uint32_t> pinDriver;
    for (const auto &l : graph.links)
        pinDriver[l.toPin] = l.fromPin;

    std::unordered_map<uint32_t, uint16_t> outPinReg;
    out->constInit.clear();
    auto allocReg = [&](float initVal) -> uint16_t {
        if (out->constInit.size() >= CompiledBiomeGraph::kMaxRegs)
            return 0;
        uint16_t r = uint16_t(out->constInit.size());
        out->constInit.push_back(initVal);
        return r;
    };
    allocReg(0.0f);

    for (const auto &n : graph.nodes) {
        for (const auto &op : n.outputs)
            outPinReg[op.id] = allocReg(0.0f);
    }

    auto buildSlice = [&](const std::vector<uint32_t> &roots, std::vector<CompiledOp> &ops) -> bool {
        std::unordered_map<uint32_t, int> state;
        std::vector<uint32_t> order;
        bool hasCycle = false;

        auto dfs = [&](auto &&self, uint32_t nid) -> void {
            int &st = state[nid];
            if (st == 2) return;
            if (st == 1) { hasCycle = true; return; }
            st = 1;
            const Node *n = graph.findNode(nid);
            if (!n) { st = 2; return; }
            for (const auto &inP : n->inputs) {
                auto it = pinDriver.find(inP.id);
                if (it != pinDriver.end()) {
                    if (const Pin *src = graph.findPin(it->second))
                        self(self, src->nodeId);
                }
            }
            st = 2;
            if (n->kind != NodeKind::OutputTerrain)
                order.push_back(nid);
        };

        for (uint32_t r : roots)
            dfs(dfs, r);
        if (hasCycle)
            return false;

        ops.clear();
        ops.reserve(order.size());
        for (uint32_t nid : order) {
            const Node *n = graph.findNode(nid);
            if (!n) continue;
            CompiledOp op{};
            op.kind = n->kind;
            op.seed = uint32_t(splitmix64(graph.seed + uint64_t(n->id) * 1315423911ull + uint64_t(n->params.seedOffset) * 2654435761ull));
            for (size_t i = 0; i < n->outputs.size() && i < 4; ++i)
                op.outReg[i] = outPinReg[n->outputs[i].id];
            for (size_t i = 0; i < n->inputs.size() && i < 14; ++i) {
                auto it = pinDriver.find(n->inputs[i].id);
                if (it != pinDriver.end())
                    op.inReg[i] = outPinReg[it->second];
                else
                    op.inReg[i] = allocReg(n->inputs[i].defaultValue);
            }
            switch (n->kind) {
            case NodeKind::Constant:
                op.p0 = n->params.value;
                break;
            case NodeKind::MaterialId:
                op.p0 = float(n->params.materialId % 24u);
                break;
            case NodeKind::FBM2D:
            case NodeKind::RidgedNoise2D:
                op.p0 = n->params.scale;
                op.p1 = n->params.lacunarity;
                op.p2 = n->params.gain;
                op.i0 = n->params.octaves;
                break;
            case NodeKind::ValueNoise2D:
            case NodeKind::Perlin2D:
            case NodeKind::Voronoi2D:
                op.p0 = n->params.scale;
                break;
            case NodeKind::DomainWarp2D:
                op.p0 = n->params.scale;
                op.p1 = n->params.warpAmp;
                op.i0 = n->params.octaves;
                break;
            case NodeKind::CaveNoise3D:
                op.p0 = n->params.scale;
                op.p1 = n->params.minVal;
                op.i0 = n->params.octaves;
                break;
            case NodeKind::Clamp:
            case NodeKind::Smoothstep:
            case NodeKind::SlopeMask:
                op.p0 = n->params.minVal;
                op.p1 = n->params.maxVal;
                break;
            case NodeKind::Remap:
                op.p0 = n->params.minVal;
                op.p1 = n->params.maxVal;
                op.p2 = n->params.outMin;
                op.p3 = n->params.outMax;
                break;
            case NodeKind::Power:
                op.p0 = n->params.value;
                op.i0 = (n->inputs.size() > 1 && pinDriver.count(n->inputs[1].id)) ? 1 : 0;
                break;
            case NodeKind::Terrace:
                op.p0 = n->params.minVal;
                op.p1 = n->params.maxVal;
                op.p2 = n->params.smoothness;
                op.i0 = n->params.steps;
                break;
            case NodeKind::HeightMask:
                op.p0 = n->params.minVal;
                op.p1 = n->params.maxVal;
                op.p2 = n->params.smoothness;
                break;
            case NodeKind::Curve:
                op.extraIdx = uint16_t(out->curves.size());
                out->curves.push_back(buildCurveData(n->params));
                break;
            case NodeKind::ClimateMap:
                if (!pinDriver.count(n->inputs[0].id)) op.inReg[0] = 0xffffu;
                if (!pinDriver.count(n->inputs[1].id)) op.inReg[1] = 0xffffu;
                op.p0 = n->params.tempScale;
                op.p1 = n->params.moistScale;
                op.p2 = n->params.contScale;
                op.p3 = n->params.warpAmp;
                break;
            case NodeKind::BiomeBlend4: {
                op.extraIdx = uint16_t(out->blends.size());
                CompiledBiomeBlendData bd{};
                for (int i = 0; i < 4; ++i) {
                    bd.temp[i] = n->params.biomeTemp[i];
                    bd.moist[i] = n->params.biomeMoist[i];
                }
                bd.sharpness = std::clamp(n->params.sharpness, 0.25f, 40.0f);
                out->blends.push_back(bd);
                break;
            }
            case NodeKind::RiverCarve:
                if (!pinDriver.count(n->inputs[0].id)) op.inReg[0] = 0xffffu;
                if (!pinDriver.count(n->inputs[1].id)) op.inReg[1] = 0xffffu;
                op.p0 = n->params.scale;
                op.p1 = n->params.warpAmp;
                op.p2 = n->params.riverWidth;
                op.p3 = n->params.riverDepth;
                op.p4 = n->params.smoothness;
                break;
            case NodeKind::ErosionDetail:
                if (!pinDriver.count(n->inputs[0].id)) op.inReg[0] = 0xffffu;
                if (!pinDriver.count(n->inputs[1].id)) op.inReg[1] = 0xffffu;
                op.p0 = n->params.scale;
                op.p1 = n->params.strength;
                op.p2 = n->params.ridgeSharpness;
                op.p3 = n->params.talusBias;
                op.i0 = n->params.octaves;
                break;
            case NodeKind::MaterialBlend:
                op.p0 = n->params.value;
                break;
            default:
                break;
            }
            ops.push_back(op);
        }
        return true;
    };

    auto sinkInputReg = [&](size_t idx, uint32_t &driverNodeId) -> uint16_t {
        driverNodeId = 0;
        if (idx >= sink->inputs.size())
            return 0;
        const Pin &p = sink->inputs[idx];
        auto it = pinDriver.find(p.id);
        if (it != pinDriver.end()) {
            if (const Pin *src = graph.findPin(it->second)) {
                driverNodeId = src->nodeId;
                return outPinReg[it->second];
            }
        }
        return allocReg(p.defaultValue);
    };

    uint32_t nH = 0, nW = 0, nC = 0, nS = 0, nSub = 0, nCl = 0, nT = 0;
    out->regHeight = sinkInputReg(0, nH);
    out->regWater = sinkInputReg(1, nW);
    out->regCave = sinkInputReg(2, nC);
    out->regSurfaceMat = sinkInputReg(3, nS);
    out->regSubMat = sinkInputReg(4, nSub);
    out->regCliffMat = sinkInputReg(5, nCl);
    out->regTreeDensity = sinkInputReg(6, nT);

    if (nH) {
        if (!buildSlice({nH}, out->heightOps)) {
            out->error = "Cycle detected in height graph";
            return out;
        }
    }
    std::vector<uint32_t> colRoots;
    for (uint32_t r : {nH, nW, nS, nSub, nCl, nT})
        if (r) colRoots.push_back(r);
    if (!colRoots.empty()) {
        if (!buildSlice(colRoots, out->columnOps)) {
            out->error = "Cycle detected in column graph";
            return out;
        }
    }
    if (nC) {
        if (!buildSlice({nC}, out->caveOps)) {
            out->error = "Cycle detected in cave graph";
            return out;
        }
        out->hasCave3D = true;
    }

    out->regCount = uint16_t(out->constInit.size());
    out->valid = true;

    auto sample0 = out->evalColumn(0.0f, 0.0f);
    out->defaultWaterLevel = sample0.water_level;
    return out;
}

} // namespace engine::graph
