#include "rme/runtime/DPA.hpp"
#include <algorithm>

namespace rme {

float computeDilution(float actualQuality, float targetQuality) {
    if (targetQuality <= 1e-6f) return 0.0f;
    float d = 1.0f - actualQuality / targetQuality;
    if (d < 0.0f) d = 0.0f;
    if (d > 1.0f) d = 1.0f;
    return d;
}

float computeLoadScore(float deltaDilution, DPACost cost, float lambdaBandwidth) {
    return deltaDilution / (cost.memoryMB + lambdaBandwidth * cost.bandwidthMB + 1e-6f);
}

float computeEvictScore(float memoryMB, float evictDilutionCost, float eps) {
    return memoryMB / (evictDilutionCost + eps);
}

std::vector<DPALoadDecision> rankLoadCandidates(const std::vector<RMEStreamingPage>& pages) {
    std::vector<DPALoadDecision> out;
    for (const auto& p : pages) {
        float cost = float(p.compressedSize) / (1024.0f * 1024.0f) + 1e-3f;
        float score = p.dilutionReduction / cost;
        out.push_back({p.pageId, score, p.dilutionReduction});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.score > b.score;
    });
    return out;
}

std::vector<DPAEvictDecision> rankEvictCandidates(const std::vector<RMEStreamingPage>& pages) {
    std::vector<DPAEvictDecision> out;
    for (const auto& p : pages) {
        // Only resident pages are eviction candidates.
        if (p.residency != RMEResidencyState::Resident &&
            p.residency != RMEResidencyState::EvictCandidate) continue;
        float memMB = float(p.compressedSize) / (1024.0f * 1024.0f);
        float score = computeEvictScore(memMB, p.evictDilutionCost);
        out.push_back({p.pageId, score, p.evictDilutionCost});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.score > b.score;
    });
    return out;
}

} // namespace rme
