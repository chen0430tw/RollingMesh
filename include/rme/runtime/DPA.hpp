#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <vector>

namespace rme {

struct DPACost {
    float memoryMB{};
    float bandwidthMB{};
};

struct DPALoadDecision {
    uint32_t pageId{};
    float score{};
    float deltaDilution{};
};

struct DPAEvictDecision {
    uint32_t pageId{};
    float score{};
    float evictDilutionCost{};
};

float computeDilution(float actualQuality, float targetQuality);

float computeLoadScore(float deltaDilution, DPACost cost, float lambdaBandwidth = 0.35f);

float computeEvictScore(float memoryMB, float evictDilutionCost, float eps = 1e-4f);

std::vector<DPALoadDecision> rankLoadCandidates(const std::vector<RMEStreamingPage>& pages);

std::vector<DPAEvictDecision> rankEvictCandidates(const std::vector<RMEStreamingPage>& pages);

} // namespace rme
