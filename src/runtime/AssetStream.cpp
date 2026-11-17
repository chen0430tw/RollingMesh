#include "rme/runtime/AssetStream.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace rme::stream
{
namespace
{
uint64_t amount(const std::string &s)
{
    size_t used = 0;
    double n = std::stod(s, &used);
    if (used != s.size() || !std::isfinite(n) || n < .001 || n > 8192)
        throw std::invalid_argument("stream MiB budget outside [.001,8192]");
    return uint64_t(n * 1048576);
}
float scalar(const std::string &s)
{
    size_t used = 0;
    float n = std::stof(s, &used);
    if (used != s.size() || !std::isfinite(n))
        throw std::invalid_argument("invalid stream number");
    return n;
}
} // namespace
bool Options::parse(const std::string &a)
{
    if (a == "--stream" || a == "--stream=1")
        enabled = true;
    else if (a == "--stream=0")
        enabled = false;
    else if (a == "--stream-report")
        report = true;
    else if (a.rfind("--stream-radius=", 0) == 0)
        loadRadius = scalar(a.substr(16));
    else if (a.rfind("--stream-unload-radius=", 0) == 0)
        unloadRadius = scalar(a.substr(23));
    else if (a.rfind("--stream-budget-mb=", 0) == 0)
        gpuBudget = amount(a.substr(19));
    else if (a.rfind("--stream-cpu-mb=", 0) == 0)
        readyBudget = amount(a.substr(16));
    else if (a.rfind("--stream-upload-mb=", 0) == 0)
        uploadBudget = amount(a.substr(19));
    else if (a.rfind("--stream-interval=", 0) == 0)
        updateInterval = scalar(a.substr(18));
    else if (a.rfind("--stream-lookahead=", 0) == 0)
        lookahead = scalar(a.substr(19));
    else
        return false;
    return true;
}
void Options::validate() const
{
    if (!std::isfinite(updateInterval) || updateInterval < .01 || updateInterval > 10 || !std::isfinite(lookahead) ||
        lookahead < 0 || lookahead > 5)
        throw std::invalid_argument("invalid stream cadence/lookahead");
    if (!std::isfinite(loadRadius) || !std::isfinite(unloadRadius) || loadRadius <= 0 || unloadRadius < loadRadius ||
        !gpuBudget || !readyBudget || !uploadBudget || !uploadsPerFrame || uploadsPerFrame > 16 || !readyLimit ||
        readyLimit > 16)
        throw std::invalid_argument("invalid streaming budgets/radius hysteresis");
}
uint64_t Asset::cpuBytes() const
{
    uint64_t result = model.mesh.vertices.size() * sizeof(Vertex) + model.mesh.triangles.size() * sizeof(Triangle);
    for (auto &t : images)
        result += t.rgba.size();
    return result;
}
uint64_t Asset::gpuBytes() const
{
    uint64_t result = model.mesh.vertices.size() * sizeof(Vertex) + model.mesh.triangles.size() * 12;
    std::unordered_set<std::string> names;
    for (auto &t : images)
        if (!t.rgba.empty() && names.insert(t.name).second)
        {
            if (t.width <= 0 || t.height <= 0 || uint64_t(t.width) * uint64_t(t.height) * 4 != t.rgba.size())
                throw std::runtime_error("invalid decoded image dimensions");
            unsigned w = unsigned(t.width), h = unsigned(t.height);
            while (w && h)
            {
                result += uint64_t(w) * h * 4;
                if (w == 1 && h == 1)
                    break;
                w = std::max(1u, w / 2);
                h = std::max(1u, h / 2);
            }
        }
    return result;
}
struct AssetStream::Impl
{
    struct Slot
    {
        Entry entry;
        Vec3 center;
        std::optional<Asset> data;
        bool known = false;
    };
    Options options;
    Loader loader;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::vector<Slot> slots;
    Statistics stats;
    uint64_t reservedGpu = 0;
    bool stopping = false;
    std::thread worker;
    Impl(std::vector<Vec3> centers, Options o, Loader l) : options(o), loader(std::move(l))
    {
        options.validate();
        if (!loader)
            throw std::invalid_argument("missing asset loader");
        for (auto c : centers)
        {
            if (!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z))
                throw std::invalid_argument("nonfinite stream center");
            Slot s;
            s.center = c;
            slots.push_back(std::move(s));
        }
        worker = std::thread([this] { run(); });
    }
    ~Impl()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_all();
        worker.join();
    }
    void discard(Slot &s)
    {
        if (s.data)
        {
            stats.readyBytes -= s.data->cpuBytes();
            s.data.reset();
            ++stats.discarded;
        }
        s.entry.state = State::Dormant;
    }
    size_t queued() const
    {
        size_t best = slots.size();
        for (size_t i = 0; i < slots.size(); ++i)
            if (slots[i].entry.state == State::Queued &&
                (best == slots.size() || slots[i].entry.distance < slots[best].entry.distance))
                best = i;
        return best;
    }
    unsigned readyCount() const
    {
        unsigned count = 0;
        for (auto &s : slots)
            count += s.entry.state == State::Ready;
        return count;
    }
    void run()
    {
        std::unique_lock lock(mutex);
        while (!stopping)
        {
            changed.wait(lock, [&] {
                return stopping || (queued() != slots.size() && readyCount() < options.readyLimit &&
                                    stats.readyBytes < options.readyBudget);
            });
            if (stopping)
                break;
            size_t id = queued();
            auto &s = slots[id];
            s.entry.state = State::Loading;
            lock.unlock();
            std::optional<Asset> asset;
            std::string error;
            uint64_t gpu = 0;
            try
            {
                asset = loader(id);
                if (asset->model.mesh.vertices.empty() || asset->model.mesh.triangles.empty())
                    throw std::runtime_error("empty/missing asset");
                if (asset->cpuBytes() > options.readyBudget)
                    throw std::runtime_error("asset exceeds CPU-ready budget");
                gpu = asset->gpuBytes();
            }
            catch (const std::exception &e)
            {
                error = e.what();
                asset.reset();
            }
            catch (...)
            {
                error = "unknown asset load error";
                asset.reset();
            }
            lock.lock();
            if (stopping)
                break;
            if (!asset)
            {
                s.entry.state = State::Failed;
                s.entry.error = error;
                ++stats.failed;
                continue;
            }
            ++stats.decoded;
            s.known = true;
            s.entry.bytes = gpu;
            if (!s.entry.desired)
            {
                s.entry.state = State::Dormant;
                ++stats.discarded;
                continue;
            }
            auto bytes = asset->cpuBytes();
            changed.wait(lock, [&] {
                return stopping || !s.entry.desired ||
                       (readyCount() < options.readyLimit && stats.readyBytes + bytes <= options.readyBudget);
            });
            if (stopping)
                break;
            if (!s.entry.desired)
            {
                s.entry.state = State::Dormant;
                ++stats.discarded;
                continue;
            }
            s.data = std::move(asset);
            s.entry.state = State::Ready;
            stats.readyBytes += bytes;
            stats.peakReadyBytes = std::max(stats.peakReadyBytes, stats.readyBytes);
        }
    }
};
AssetStream::AssetStream(std::vector<Vec3> centers, Options o, Loader l)
    : impl(std::make_unique<Impl>(std::move(centers), o, std::move(l)))
{
}
AssetStream::~AssetStream() = default;
void AssetStream::update(Vec3 focus, std::optional<Vec3> predicted)
{
    if (!std::isfinite(focus.x) || !std::isfinite(focus.y) || !std::isfinite(focus.z))
        throw std::invalid_argument("nonfinite stream focus");
    if (predicted)
        for (float f : {predicted->x, predicted->y, predicted->z})
            if (!std::isfinite(f))
                throw std::invalid_argument("nonfinite predicted focus");
    std::lock_guard lock(impl->mutex);
    std::vector<size_t> order(impl->slots.size());
    std::iota(order.begin(), order.end(), 0);
    for (auto &s : impl->slots)
    {
        auto delta = s.center - focus;
        delta.y = 0;
        s.entry.distance = length(delta);
        if (predicted)
        {
            auto ahead = s.center - *predicted;
            ahead.y = 0;
            s.entry.distance = std::min(s.entry.distance, length(ahead));
        }
        s.entry.inRange = s.entry.distance <= (s.entry.inRange ? impl->options.unloadRadius : impl->options.loadRadius);
        s.entry.desired = false;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](auto a, auto b) { return impl->slots[a].entry.distance < impl->slots[b].entry.distance; });
    uint64_t remaining = impl->options.gpuBudget;
    for (auto i : order)
    {
        auto &s = impl->slots[i];
        if (!s.entry.inRange || s.entry.state == State::Failed)
            continue;
        if (s.known && s.entry.bytes > remaining)
            continue;
        s.entry.desired = true;
        if (s.known)
            remaining -= s.entry.bytes;
    }
    for (auto &s : impl->slots)
    {
        if (!s.entry.desired && (s.entry.state == State::Queued || s.entry.state == State::Ready))
            impl->discard(s);
        if (s.entry.desired && s.entry.state == State::Dormant)
            s.entry.state = State::Queued;
    }
    impl->changed.notify_all();
}
void AssetStream::setDistances(float load,float unload)
{
    std::lock_guard lock(impl->mutex);auto next=impl->options;next.loadRadius=load;next.unloadRadius=unload;next.validate();
    impl->options.loadRadius=load;impl->options.unloadRadius=unload;impl->changed.notify_all();
}
std::vector<size_t> AssetStream::evictions() const
{
    std::lock_guard lock(impl->mutex);
    std::vector<size_t> result;
    for (size_t i = 0; i < impl->slots.size(); ++i)
        if (impl->slots[i].entry.state == State::Resident && !impl->slots[i].entry.desired)
            result.push_back(i);
    return result;
}
std::optional<AssetStream::Ready> AssetStream::takeReady(uint64_t budget, bool oversized)
{
    std::lock_guard lock(impl->mutex);
    size_t best = impl->slots.size();
    for (size_t i = 0; i < impl->slots.size(); ++i)
    {
        auto &e = impl->slots[i].entry;
        if (e.state != State::Ready || !e.desired ||
            e.bytes > impl->options.gpuBudget - impl->stats.residentBytes - impl->reservedGpu ||
            (!oversized && e.bytes > budget))
            continue;
        if (best == impl->slots.size() || e.distance < impl->slots[best].entry.distance)
            best = i;
    }
    if (best == impl->slots.size())
        return {};
    auto &s = impl->slots[best];
    impl->stats.readyBytes -= s.data->cpuBytes();
    Ready result{best, s.entry.bytes, std::move(*s.data)};
    s.data.reset();
    s.entry.state = State::Uploading;
    impl->reservedGpu += s.entry.bytes;
    impl->changed.notify_all();
    return result;
}
void AssetStream::uploaded(size_t id)
{
    std::lock_guard lock(impl->mutex);
    auto &e = impl->slots.at(id).entry;
    if (e.state != State::Uploading)
        throw std::logic_error("asset not uploading");
    e.state = State::Resident;
    impl->reservedGpu -= e.bytes;
    impl->stats.residentBytes += e.bytes;
    ++impl->stats.uploaded;
    impl->stats.peakResidentBytes = std::max(impl->stats.peakResidentBytes, impl->stats.residentBytes);
}
void AssetStream::evicted(size_t id)
{
    std::lock_guard lock(impl->mutex);
    auto &e = impl->slots.at(id).entry;
    if (e.state != State::Resident)
        throw std::logic_error("asset not resident");
    impl->stats.residentBytes -= e.bytes;
    ++impl->stats.evicted;
    e.state = State::Dormant;
    impl->changed.notify_all();
}
void AssetStream::failed(size_t id, const std::string &message)
{
    std::lock_guard lock(impl->mutex);
    auto &e = impl->slots.at(id).entry;
    if (e.state != State::Uploading)
        throw std::logic_error("asset not uploading");
    e.state = State::Failed;
    impl->reservedGpu -= e.bytes;
    e.error = message;
    ++impl->stats.failed;
    impl->changed.notify_all();
}
Statistics AssetStream::statistics() const
{
    std::lock_guard lock(impl->mutex);
    auto result = impl->stats;
    for (auto &s : impl->slots)
    {
        result.resident += s.entry.state == State::Resident;
        result.ready += s.entry.state == State::Ready;
        result.loading += s.entry.state == State::Loading;
        result.queued += s.entry.state == State::Queued;
        result.suppressed += s.entry.inRange && !s.entry.desired && s.entry.state != State::Failed;
    }
    return result;
}
std::vector<Entry> AssetStream::entries() const
{
    std::lock_guard lock(impl->mutex);
    std::vector<Entry> result;
    for (auto &s : impl->slots)
        result.push_back(s.entry);
    return result;
}
} // namespace rme::stream
