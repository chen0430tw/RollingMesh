#define NOMINMAX
#include "rme/mmd/MmdModel.hpp"
#include "rme/particles/Sparks.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <windows.h>
using namespace rme;
using namespace rme::rhi;
using namespace rme::particles;
void check(bool value, const char *name)
{
    if (!value)
        throw std::runtime_error(name);
    std::cout << "PASS " << name << std::endl;
}
std::vector<Vertex> vertices(std::initializer_list<Vec3> list)
{
    std::vector<Vertex> out;
    for (auto p : list)
    {
        Vertex v;
        v.position = p;
        out.push_back(v);
    }
    return out;
}
int main(int argc, char **argv)
{
    HWND hwnd = nullptr;
    try
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_mesh_particle_test";
        RegisterClassW(&wc);
        hwnd = CreateWindowW(wc.lpszClassName, L"Mesh collision", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                             wc.hInstance, nullptr);
        auto backend = argc > 1 && std::string(argv[1]) == "d3d12" ? Backend::D3D12 : Backend::Vulkan;
        auto d = backend == Backend::Vulkan ? createVulkanDevice({hwnd, 64, 64, true, false})
                                            : createD3D12Device({hwnd, 64, 64, true, false});
        Config cfg;
        cfg.capacity = 256;
        cfg.rate = 0;
        cfg.burst = cfg.smoke = false;
        cfg.floor = -100;
        cfg.gravity = cfg.drag = 0;
        cfg.bounce = .5f;
        cfg.friction = 0;
        auto commands = d->createCommands();
        auto advance = [&](Sparks &sys, float dt) {
            commands->reset();
            sys.prepare(*commands, dt);
            commands->close();
            auto f = d->graphicsQueue().submit(*commands);
            sys.submitted(f);
            d->graphicsQueue().fence().wait(f);
        };
        std::vector<uint32_t> ids{0, 1, 2};
        auto v = vertices({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        Sparks sys(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        sys.setCollisionMesh(v, ids);
        auto compare = [&](Sparks &s, Particle input, const char *name, bool expect) {
            s.reset(std::span(&input, 1));
            auto oracle = input;
            referenceStep(oracle, cfg, {}, s.collisionSurface());
            advance(s, 1.f / 120);
            auto result = s.readback()[0];
            float error = 0;
            for (int i = 0; i < 4; ++i)
            {
                error = std::max(error, std::abs(result.positionAge[i] - oracle.positionAge[i]));
                error = std::max(error, std::abs(result.velocityLife[i] - oracle.velocityLife[i]));
            }
            std::cout << name << " maximum error=" << error << " hits=" << result.contact[0]
                      << " limited=" << result.contact[1] << std::endl;
            check(error < .003f, name);
            check((result.contact[0] > 0) == expect, "actual GPU mesh contact classification");
            check(result.contact[1] == 0, "simple contact converges without conservative fallback");
            return result;
        };
        Particle p{{.2f, .2f, 1, 0}, {0, 0, -240, 5}, {.06666667f, 0, 0, 0}};
        auto hit = compare(sys, p, "front face CPU/GPU sphere response", true);
        check(hit.velocityLife[2] > 0 && hit.positionAge[2] > 0, "front face reflects particle");
        p = {{.2f, .2f, -1, 0}, {0, 0, 240, 5}, {.06666667f, 0, 0, 0}};
        hit = compare(sys, p, "back face two-sided collision", true);
        check(hit.velocityLife[2] < 0, "back face reflects particle");
        p = {{-.005f, .5f, 1, 0}, {0, 0, -240, 5}, {.06666667f, 0, 0, 0}};
        compare(sys, p, "finite-radius edge contact", true);
        p = {{-.005f, -.005f, 1, 0}, {0, 0, -240, 5}, {.06666667f, 0, 0, 0}};
        compare(sys, p, "finite-radius vertex contact", true);
        p = {{.9f, .9f, 1, 0}, {0, 0, -240, 5}, {.06666667f, 0, 0, 0}};
        compare(sys, p, "triangle AABB overlap without actual surface contact", false);
        p = {{.2f, .2f, 10, 0}, {0, 0, -2400, 5}, {.006666667f, 0, 0, 0}};
        compare(sys, p, "high-speed thin face CCD", true);
        auto moving = vertices({{-1, -1, -1}, {1, -1, -1}, {0, 1, -1}});
        Sparks dynamic(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        dynamic.setCollisionMesh(moving, ids);
        for (auto &q : moving)
            q.position.z = 1;
        dynamic.updateCollisionMesh(moving);
        p = {{0, 0, 0, 0}, {0, 0, 0, 5}, {.06666667f, 0, 0, 0}};
        hit = compare(dynamic, p, "moving face catches stationary particle between end poses", true);
        check(hit.positionAge[2] > 1 && hit.velocityLife[2] > 0,
              "kinematic surface motion contributes velocity and final separation");
        compare(dynamic, p, "committed mesh motion is not replayed", false);
        auto deform = vertices({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        Sparks deformation(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        deformation.setCollisionMesh(deform, ids);
        deform[2].position.z = 1;
        deformation.updateCollisionMesh(deform);
        p = {{.2f, .2f, .1f, 0}, {0, 0, 0, 5}, {.06666667f, 0, 0, 0}};
        compare(deformation, p, "deforming face CPU/GPU contact with normal transport", true);
        auto lineVertices = vertices({{0, 0, 0}, {1, 0, 0}, {.5f, 0, 0}});
        Sparks degenerate(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        degenerate.setCollisionMesh(lineVertices, ids);
        p = {{.5f, .005f, 1, 0}, {0, 0, -240, 5}, {.06666667f, 0, 0, 0}};
        compare(degenerate, p, "degenerate triangle reduces to finite-radius edge contact", true);
        std::vector<Vertex> layers;
        std::vector<uint32_t> layerIds;
        for (uint32_t layer = 0; layer < 32; ++layer)
        {
            float z = layer * .1f;
            for (Vec3 point : std::array<Vec3, 3>{Vec3{-1, -1, z}, Vec3{1, -1, z}, Vec3{0, 1, z}})
            {
                Vertex vertex;
                vertex.position = point;
                layerIds.push_back(uint32_t(layers.size()));
                layers.push_back(vertex);
            }
        }
        Sparks layered(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        layered.setCollisionMesh(layers, layerIds);
        p = {{0, 0, 5, 0}, {0, 0, -720, 5}, {.06666667f, 0, 0, 0}};
        hit = compare(layered, p, "stackless BVH returns the closest of 32 surface layers", true);
        check(hit.contact[2] == 31, "GPU preserves original triangle IDs through BVH ordering");
        for (auto &vertex : layers)
            vertex.position.z += 10;
        layered.updateCollisionMesh(layers);
        p = {{0, 0, 7, 0}, {0, 0, 0, 5}, {.06666667f, 0, 0, 0}};
        compare(layered, p, "BVH refit includes surfaces that move across the particle", true);
        mmd::Model actor(std::string(RME_MMD_FIXTURE_DIR) + "/triangle.pmx");
        Sparks skinned(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        skinned.setCollisionMesh(actor.vertices(), actor.indices());
        actor.setBoneRotation(0, {0, .70710678f, 0, .70710678f});
        actor.advance(0, false, false);
        skinned.updateCollisionMesh(actor.vertices());
        p = {{.6f, .4f, .15f, 0}, {-144, 0, 0, 5}, {.06666667f, 0, 0, 0}};
        compare(skinned, p, "actual PMX bone rotation updates moving collision triangles", true);
        skinned.updateCollisionMesh(actor.vertices());
        hit = compare(skinned, p, "posed triangle collides away from bind-pose plane", true);
        check(hit.velocityLife[0] > 0, "posed normal changes reflection axis");
        actor.setMorph(0, 1);
        actor.advance(0, false, false);
        skinned.updateCollisionMesh(actor.vertices());
        check(std::abs(*skinned.collisionSurface()->metrics()[0].areaRatio - 1) > .01,
              "PMX morph changes current area/metric instead of cached bind geometry");
        // Reuse all three upload slots across in-flight submissions. The ring owns its fences.
        std::vector<std::unique_ptr<GraphicsCommandList>> flight;
        uint64_t last = 0;
        for (int i = 0; i < 9; ++i)
        {
            skinned.updateCollisionMesh(actor.vertices());
            auto c = d->createCommands();
            c->reset();
            skinned.prepare(*c, 1.f / 120);
            c->close();
            last = d->graphicsQueue().submit(*c);
            skinned.submitted(last);
            flight.push_back(std::move(c));
        }
        d->graphicsQueue().fence().wait(last);
        skinned.setCollisionMesh({}, {});
        check(!skinned.collisionSurface(), "deleting a model detaches its particle collision surface");
        advance(skinned, 1.f / 120);
        skinned.setCollisionMesh(actor.vertices(), actor.indices());
        advance(skinned, 1.f / 120);
        check(skinned.collisionSurface() != nullptr, "particle collisions can attach a new model after deletion");
        check(d->validationErrors() == 0, "in-flight dynamic mesh upload and native validation are clean");
        DestroyWindow(hwnd);
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        if (hwnd)
            DestroyWindow(hwnd);
        return 1;
    }
}
