#pragma once
#include "rme/asset/AssetImport.hpp"
#include "rme/scene/SceneFile.hpp"
#include <functional>
#include <memory>
#include <optional>

namespace rme::stream
{
struct Asset
{
    ImportedModel model;
    std::vector<TxdTexture> images;
    bool toon = false;
    float metallic = 0, roughness = .6f;
    uint64_t cpuBytes() const;
    uint64_t gpuBytes() const;
};
Asset loadAsset(const SceneItem &, float floorY);
struct Options
{
    bool enabled = false, report = false;
    float loadRadius = 25, unloadRadius = 35;
    double updateInterval = .1, lookahead = .5;
    uint64_t gpuBudget = 256ull << 20, readyBudget = 128ull << 20, uploadBudget = 8ull << 20;
    unsigned uploadsPerFrame = 1, readyLimit = 2;
    bool parse(const std::string &);
    void validate() const;
};
enum class State
{
    Dormant,
    Queued,
    Loading,
    Ready,
    Uploading,
    Resident,
    Failed
};
struct Entry
{
    State state = State::Dormant;
    bool desired = false, inRange = false;
    float distance = 0;
    uint64_t bytes = 0;
    std::string error;
};
struct Statistics
{
    uint64_t decoded = 0, uploaded = 0, evicted = 0, discarded = 0, failed = 0;
    uint64_t readyBytes = 0, peakReadyBytes = 0, residentBytes = 0, peakResidentBytes = 0;
    unsigned resident = 0, ready = 0, loading = 0, queued = 0, suppressed = 0;
};
class AssetStream
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    using Loader = std::function<Asset(size_t)>;
    struct Ready
    {
        size_t id;
        uint64_t bytes;
        Asset asset;
    };
    AssetStream(std::vector<Vec3> centers, Options, Loader);
    ~AssetStream();
    AssetStream(const AssetStream &) = delete;
    AssetStream &operator=(const AssetStream &) = delete;
    // Main-thread operations. The loader is only called on one owned CPU worker.
    void update(Vec3 focus, std::optional<Vec3> predicted = {});
    void setDistances(float loadRadius,float unloadRadius);
    std::vector<size_t> evictions() const;
    std::optional<Ready> takeReady(uint64_t remainingBytes, bool allowOneOversized);
    void uploaded(size_t id);
    void evicted(size_t id);
    void failed(size_t id, const std::string &error);
    Statistics statistics() const;
    std::vector<Entry> entries() const;
};
} // namespace rme::stream
