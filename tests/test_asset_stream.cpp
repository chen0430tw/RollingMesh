#include "rme/runtime/AssetStream.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace rme;
using namespace rme::stream;
void check(bool value, const char *why)
{
    if (!value)
        throw std::runtime_error(why);
    std::cout << "PASS " << why << std::endl;
}
template <class F> void wait(F test)
{
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!test())
    {
        if (std::chrono::steady_clock::now() > end)
            throw std::runtime_error("stream test deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
Asset fixture(unsigned width = 4)
{
    Asset a;
    a.model.mesh.vertices.resize(3);
    a.model.mesh.vertices[1].position = {1, 0, 0};
    a.model.mesh.vertices[2].position = {0, 1, 0};
    a.model.mesh.triangles.push_back({0, 1, 2, 0});
    if (width)
    {
        TxdTexture t;
        t.name = "fixture";
        t.width = t.height = int(width);
        t.rgba.resize(size_t(width) * width * 4, 255);
        a.images.push_back(std::move(t));
    }
    return a;
}
int main()
{
    try
    {
        Options options;
        options.parse("--stream");
        options.parse("--stream-radius=12");
        options.parse("--stream-unload-radius=16");
        options.parse("--stream-budget-mb=64");
        options.parse("--stream-cpu-mb=32");
        options.parse("--stream-upload-mb=2");
        options.validate();
        check(options.enabled && options.gpuBudget == (64ull << 20) && options.uploadBudget == (2ull << 20),
              "stream CLI budgets and radii");
        auto asset = fixture();
        check(asset.gpuBytes() == 3 * sizeof(Vertex) + 12 + 84, "full mip chain budget estimate");
        auto main = std::this_thread::get_id();
        std::atomic<bool> offThread = false;
        AssetStream priority({{5, 0, 0}, {0, 0, 0}}, options, [&](size_t) {
            offThread = std::this_thread::get_id() != main;
            return fixture();
        });
        priority.update({0, 0, 0});
        wait([&] { return priority.statistics().ready == 2; });
        auto ready = priority.takeReady(1, false);
        check(!ready, "byte budget defers too-large upload");
        ready = priority.takeReady(1, true);
        check(ready && ready->id == 1 && offThread, "nearest job runs on a real CPU worker");
        priority.uploaded(ready->id);
        check(priority.statistics().resident == 1, "upload commit residency");
        ready = priority.takeReady(10000, false);
        check(ready && ready->id == 0, "second ready asset retained");
        priority.failed(ready->id, "simulated upload failure");
        check(priority.statistics().failed == 1 && priority.statistics().resident == 1,
              "upload failure releases reservation");
        Options small = options;
        small.gpuBudget = asset.gpuBytes();
        small.loadRadius = 20;
        small.unloadRadius = 30;
        AssetStream budget({{0, 0, 0}, {10, 0, 0}}, small, [](size_t) { return fixture(); });
        budget.update({0, 0, 0});
        wait([&] { return budget.statistics().decoded == 2; });
        budget.update({0, 0, 0});
        ready = budget.takeReady(10000, true);
        check(ready && ready->id == 0, "budget admits nearest known asset");
        budget.uploaded(ready->id);
        check(!budget.takeReady(10000, true) && budget.statistics().suppressed == 1,
              "GPU budget suppresses far asset without overcommit");
        budget.update({10, 0, 0});
        auto evictions = budget.evictions();
        check(evictions == std::vector<size_t>{0}, "moving focus reprioritizes resident asset");
        budget.evicted(0);
        wait([&] {
            budget.update({10, 0, 0});
            return budget.statistics().ready == 1;
        });
        ready = budget.takeReady(10000, true);
        check(ready && ready->id == 1, "far asset reloads when it becomes nearest");
        budget.uploaded(1);
        check(budget.statistics().peakResidentBytes <= small.gpuBudget && budget.statistics().evicted == 1,
              "logical residency stays inside budget");
        Options hysteresis = options;
        hysteresis.loadRadius = 2;
        hysteresis.unloadRadius = 4;
        AssetStream radius({{0, 0, 0}}, hysteresis, [](size_t) { return fixture(); });
        radius.update({});
        wait([&] { return radius.statistics().ready == 1; });
        ready = radius.takeReady(10000, true);
        radius.uploaded(0);
        radius.update({3, 0, 0});
        check(radius.evictions().empty(), "load/unload distance hysteresis");
        radius.update({5, 0, 0});
        check(radius.evictions() == std::vector<size_t>{0}, "outside unload radius schedules eviction");
        radius.evicted(0);
        radius.update({0, 0, 0});
        wait([&] { return radius.statistics().ready == 1; });
        check(radius.statistics().decoded == 2, "evicted data is actually reread");
        std::atomic<bool> started = false, release = false;
        AssetStream cancelled({{0, 0, 0}}, hysteresis, [&](size_t) {
            started = true;
            while (!release)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return fixture();
        });
        cancelled.update({});
        wait([&] { return started.load(); });
        cancelled.update({100, 0, 0});
        check(cancelled.statistics().loading == 1, "main thread remains responsive during blocked IO");
        release = true;
        wait([&] { return cancelled.statistics().loading == 0; });
        check(!cancelled.takeReady(10000, true) && cancelled.statistics().discarded == 1,
              "stale background result never becomes resident");
        Options tiny = options;
        tiny.readyBudget = 500;
        AssetStream oversized({{0, 0, 0}}, tiny, [](size_t) { return fixture(32); });
        oversized.update({});
        wait([&] { return oversized.statistics().failed == 1; });
        check(oversized.statistics().peakReadyBytes == 0, "oversized CPU-ready item fails explicitly");
        AssetStream invalid({{0, 0, 0}}, options, [](size_t) {
            auto a = fixture();
            a.images[0].width = -1;
            return a;
        });
        invalid.update({});
        wait([&] { return invalid.statistics().failed == 1; });
        check(true, "invalid image metadata stays inside worker error path");
        AssetStream missing({{0, 0, 0}}, options, [](size_t) -> Asset { throw std::runtime_error("missing fixture"); });
        missing.update({});
        wait([&] { return missing.statistics().failed == 1; });
        check(missing.entries()[0].error == "missing fixture", "load error is observable");
        for (int i = 0; i < 5; ++i)
        {
            Options one = options;
            one.readyLimit = 1;
            AssetStream shutdown({{}, {}}, one, [](size_t) { return fixture(); });
            shutdown.update({});
            wait([&] { return shutdown.statistics().ready == 1; });
        }
        check(true, "shutdown joins worker with a full ready queue");
        auto path =
            std::filesystem::temp_directory_path() /
            ("rme-stream-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".obj");
        {
            std::ofstream f(path);
            f << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        }
        SceneItem item;
        item.type = SceneItemType::Model;
        item.asset = path.string();
        item.fit = 2;
        auto decoded = loadAsset(item, 0);
        std::filesystem::remove(path);
        check(decoded.model.mesh.vertices.size() == 3 && decoded.model.mesh.triangles.size() == 1,
              "real OBJ disk load and placement");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "FAIL " << e.what() << std::endl;
        return 1;
    }
}
