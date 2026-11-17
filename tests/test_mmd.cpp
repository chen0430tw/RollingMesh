#include "rme/asset/AssetImport.hpp"
#include "rme/mmd/MmdModel.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace rme;
using mmd::Model;
void require(bool x, const char *message)
{
    if (!x)
        throw std::runtime_error(message);
}
struct Binary
{
    std::ofstream f;
    Binary(const std::filesystem::path &p) : f(p, std::ios::binary)
    {
    }
    template <class T> void put(T x)
    {
        f.write(reinterpret_cast<const char *>(&x), sizeof x);
    }
    void raw(const std::string &s, size_t n)
    {
        std::string data = s;
        data.resize(n, 0);
        f.write(data.data(), n);
    }
    void text(const std::string &s)
    {
        put<int32_t>(int32_t(s.size()));
        raw(s, s.size());
    }
    void v(float x, float y, float z)
    {
        put(x);
        put(y);
        put(z);
    }
    void rgba(float r, float g, float b, float a)
    {
        v(r, g, b);
        put(a);
    }
};
float positions[3][3]{{-.5f, 0, 0}, {.5f, 0, 0}, {0, 1, 0}};
void pmx(const std::filesystem::path &path)
{
    Binary w(path);
    w.raw("PMX ", 4);
    w.put(2.f);
    w.put<uint8_t>(8);
    w.put<uint8_t>(1);
    w.put<uint8_t>(0);
    for (int i = 0; i < 6; ++i)
        w.put<uint8_t>(1);
    w.text("RME fixture");
    w.text("RME fixture");
    w.text("");
    w.text("");
    w.put<int32_t>(3);
    for (auto &p : positions)
    {
        w.v(p[0], p[1], p[2]);
        w.v(0, 0, 1);
        w.put(0.f);
        w.put(0.f);
        w.put<uint8_t>(0);
        w.put<int8_t>(0);
        w.put(1.f);
    }
    w.put<int32_t>(3);
    for (uint8_t i = 0; i < 3; ++i)
        w.put(i);
    w.put<int32_t>(0);
    w.put<int32_t>(1);
    w.text("material");
    w.text("");
    w.rgba(1, 1, 1, 1);
    w.v(0, 0, 0);
    w.put(1.f);
    w.v(.2f, .2f, .2f);
    w.put<uint8_t>(0);
    w.rgba(0, 0, 0, 1);
    w.put(1.f);
    w.put<int8_t>(-1);
    w.put<int8_t>(-1);
    w.put<uint8_t>(0);
    w.put<uint8_t>(1);
    w.put<uint8_t>(0);
    w.text("");
    w.put<int32_t>(3);
    w.put<int32_t>(1);
    w.text("root");
    w.text("root");
    w.v(0, 0, 0);
    w.put<int8_t>(-1);
    w.put<int32_t>(0);
    w.put<uint16_t>(0x001e);
    w.v(0, 1, 0);
    w.put<int32_t>(1);
    w.text("smile");
    w.text("smile");
    w.put<uint8_t>(1);
    w.put<uint8_t>(1);
    w.put<int32_t>(1);
    w.put<uint8_t>(1);
    w.v(.1f, 0, 0);
    for (int i = 0; i < 3; ++i)
        w.put<int32_t>(0);
}
void pmd(const std::filesystem::path &path)
{
    Binary w(path);
    w.raw("Pmd", 3);
    w.put(1.f);
    w.raw("RME fixture", 20);
    w.raw("", 256);
    w.put<uint32_t>(3);
    for (auto &p : positions)
    {
        w.v(p[0], p[1], p[2]);
        w.v(0, 0, 1);
        w.put(0.f);
        w.put(0.f);
        w.put<uint16_t>(0);
        w.put<uint16_t>(0);
        w.put<uint8_t>(100);
        w.put<uint8_t>(0);
    }
    w.put<uint32_t>(3);
    for (uint16_t i = 0; i < 3; ++i)
        w.put(i);
    w.put<uint32_t>(1);
    w.rgba(1, 1, 1, 1);
    w.put(1.f);
    w.v(0, 0, 0);
    w.v(.2f, .2f, .2f);
    w.put<uint8_t>(0);
    w.put<uint8_t>(0);
    w.put<uint32_t>(3);
    w.raw("", 20);
    w.put<uint16_t>(1);
    w.raw("root", 20);
    w.put<uint16_t>(65535);
    w.put<uint16_t>(0);
    w.put<uint8_t>(1);
    w.put<uint16_t>(0);
    w.v(0, 0, 0);
    w.put<uint16_t>(0);
    w.put<uint16_t>(2);
    w.raw("base", 20);
    w.put<uint32_t>(3);
    w.put<uint8_t>(0);
    for (uint32_t i = 0; i < 3; ++i)
    {
        w.put(i);
        w.v(positions[i][0], positions[i][1], positions[i][2]);
    }
    w.raw("smile", 20);
    w.put<uint32_t>(1);
    w.put<uint8_t>(1);
    w.put<uint32_t>(1);
    w.v(.1f, 0, 0);
    w.put<uint8_t>(0);
    w.put<uint8_t>(0);
    w.put<uint32_t>(0);
    w.put<uint8_t>(0);
    w.raw("", 1000);
    w.put<uint32_t>(0);
    w.put<uint32_t>(0);
}
void vmd(const std::filesystem::path &path)
{
    Binary w(path);
    w.raw("Vocaloid Motion Data 0002", 30);
    w.raw("RME fixture", 20);
    w.put<uint32_t>(2);
    for (uint32_t frame : {0u, 30u})
    {
        w.raw("root", 15);
        w.put(frame);
        w.v(frame ? .25f : 0, 0, 0);
        w.rgba(0, 0, frame ? std::sqrt(.5f) : 0, frame ? std::sqrt(.5f) : 1);
        for (int k = 0; k < 64; ++k)
        {
            int row = (k % 16) / 4;
            w.put<uint8_t>(row < 2 ? 20 : 107);
        }
    }
    w.put<uint32_t>(2);
    for (uint32_t frame : {0u, 30u})
    {
        w.raw("smile", 15);
        w.put(frame);
        w.put(frame ? 1.f : 0.f);
    }
    for (int i = 0; i < 4; ++i)
        w.put<uint32_t>(0);
}
double vertexDelta(const std::vector<Vertex> &a, const std::vector<Vertex> &b)
{
    double n = 0;
    for (size_t i = 0; i < a.size(); ++i)
        n += std::abs(a[i].position.x - b[i].position.x) + std::abs(a[i].position.y - b[i].position.y) +
             std::abs(a[i].position.z - b[i].position.z);
    return n;
}
int main()
{
    try
    {
        std::filesystem::path dir = std::filesystem::u8path(RME_MMD_TEST_DIR);
        std::filesystem::create_directories(dir);
        pmx(dir / "triangle.pmx");
        pmd(dir / "triangle.pmd");
        vmd(dir / "pose.vmd");
        for (auto name : {"triangle.pmx", "triangle.pmd"})
        {
            Model model((dir / name).string());
            require(model.vertices().size() == 3 && model.indices().size() == 3, "tiny MMD geometry mismatch");
            require(model.statistics().bones == 1, "tiny skeleton mismatch");
            auto names = model.morphNames();
            auto it = std::find(names.begin(), names.end(), "smile");
            require(it != names.end(), "morph name not loaded");
            model.setMorph(uint32_t(it - names.begin()), 1);
            model.advance(0, false);
            require(std::abs(model.vertices()[1].position.x - 1.08f) < .001, "vertex morph not applied");
            model.clearMorphs();
            model.loadMotion((dir / "pose.vmd").string());
            for (int i = 0; i < 64; ++i)
                model.advance(1.f / 64, false);
            require(std::abs(model.bonePositions()[0].x - .25f) < .001, "VMD translation mismatch");
            require(std::abs(model.vertices()[1].position.x - .45f) < .001 &&
                        std::abs(model.vertices()[1].position.y - 1.08f) < .001,
                    "VMD quaternion/morph skinning mismatch");
            auto atEnd=model.vertices();model.seek(0);model.seek(1);
            require(vertexDelta(model.vertices(),atEnd)<.0001,"editor seek must match sequential animation sample");
            model.seek(.5f);auto middle=model.vertices();model.seek(0);model.seek(.5f);
            require(vertexDelta(model.vertices(),middle)<.0001&&std::abs(model.time()-.5f)<1e-6,"scrubbing must be deterministic without accumulated physics");
            model.setBoneRotation(0,{0,0,.258819f,.965926f});model.advance(0,false);
            require(vertexDelta(model.vertices(),middle)>.001,"paused animation must refresh bone overrides");
            model.clearBoneRotations();model.seek(.5f);
            require(vertexDelta(model.vertices(),middle)<.0001,"stopping bone editor restores sampled pose");
            auto originalPlacement=model.vertices();float originalTime=model.time();model.transformPlacement({3,1,-2},1,0);
            require(length(model.vertices()[0].position-originalPlacement[0].position-Vec3{3,1,-2})<.0001f&&model.time()==originalTime,"placement must translate posed MMD without changing animation time");
            model.transformPlacement({},1,0);require(vertexDelta(model.vertices(),originalPlacement)<.0001,"MMD placement must be absolute and reversible");
            auto staticMesh = loadModelAsset((dir / name).string());
            require(staticMesh.vertices.size() == 3 && staticMesh.triangles.size() == 1,
                    "unified MMD static import failed");
            std::cout << name << " geometry, morph, VMD translation/rotation/skinning, static import: PASS\n";
        }
        {
            Binary bad(dir / "bad.pmx");
            bad.raw("invalid header", 64);
        }
        bool rejected = false;
        try
        {
            Model bad((dir / "bad.pmx").string());
        }
        catch (const std::exception &)
        {
            rejected = true;
        }
        require(rejected, "invalid PMX accepted");
        auto asset = std::filesystem::u8path(RME_MMD_ASSET_DIR);
        if (std::filesystem::exists(asset / "Gene_light.pmx"))
        {
            Model animated((asset / "Gene_light.pmx").string()), still((asset / "Gene_light.pmx").string()),
                noPhysics((asset / "Gene_light.pmx").string()), pmdModel((asset / "Gene_light.pmd").string());
            auto s = animated.statistics();
            require(s.bones > 64 && s.ikSolvers > 0 && s.morphs > 0 && s.rigidBodies > 0 && s.joints > 0,
                    "real rig features missing");
            animated.loadMotion((asset / "motion/01_happy.vmd").string());
            noPhysics.loadMotion((asset / "motion/01_happy.vmd").string());
            auto initialBones = animated.bonePositions();
            for (int i = 0; i < 120; ++i)
            {
                animated.advance(1.f / 60, true);
                noPhysics.advance(1.f / 60, false);
            }
            double bones = 0;
            auto posedBones = animated.bonePositions();
            for (size_t i = 0; i < initialBones.size(); ++i)
                bones += std::abs(posedBones[i].x - initialBones[i].x) + std::abs(posedBones[i].y - initialBones[i].y) +
                         std::abs(posedBones[i].z - initialBones[i].z);
            double motion = vertexDelta(animated.vertices(), still.vertices()),
                   physics = vertexDelta(animated.vertices(), noPhysics.vertices());
            require(bones > .01 && motion > .01, "real VMD did not animate");
            require(physics > .001, "real physics did not affect vertices");
            for (auto &v : animated.vertices())
                require(std::isfinite(v.position.x) && std::isfinite(v.normal.x), "non-finite real model data");
            require(pmdModel.statistics().bones == s.bones, "PMD skeleton mismatch");
            std::cout << "Gene PMX/PMD actual rig: bone delta=" << bones << " motion delta=" << motion
                      << " physics delta=" << physics << " PASS\n";
        }
        else
            std::cout << "External Gene asset absent; generated binary format fixtures passed.\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
