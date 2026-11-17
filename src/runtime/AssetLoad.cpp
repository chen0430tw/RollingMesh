#include "rme/runtime/AssetStream.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace rme::stream
{
Asset loadAsset(const SceneItem &item, float floorY)
{
    if (item.type == SceneItemType::Model)
    {
        auto mesh = loadModelAsset(item.asset);
        if (mesh.vertices.empty())
            throw std::runtime_error("empty/missing model: " + item.asset);
        Asset out;
        appendModelOnFloor(out.model.mesh, mesh, {item.position.x, floorY, item.position.z}, item.fit, item.color);
        return out;
    }
    Level::PropPlacement pp;
    pp.dff = item.asset;
    pp.txd = item.texture;
    pp.pos = {item.position.x, floorY, item.position.z};
    pp.fit = item.fit;
    pp.metallic = item.metallic;
    pp.roughness = item.roughness;
    pp.gimi = item.type == SceneItemType::Gimi;
    pp.yaw = item.yawDegrees * 3.14159265f / 180.f;
    if (pp.gimi)
        pp.roughness = .85f;
    rme::ImportedModel m = pp.gimi ? rme::loadGimi(pp.dff) : rme::loadDffModel(pp.dff);
    if (m.mesh.vertices.empty())
        throw std::runtime_error("empty/missing imported model: " + pp.dff);
    // Attach wheels at the car's "wheel" dummy frames, instancing the sibling
    // wheel model (GTA cars carry only wheel dummies; the wheel mesh is separate).
    if (!pp.gimi)
    {
        std::string dir = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
        rme::ImportedModel wheel =
            rme::loadDffModel(dir + "wheels.dff", "wheel_classic_l0"); // one stock wheel (high-LOD)
        if (wheel.mesh.vertices.empty())
            wheel = rme::loadDffModel(dir + "nowheel.DFF");
        int nw = 0;
        if (!wheel.mesh.vertices.empty())
        {
            rme::AABB wb = rme::meshAABB(wheel.mesh);
            rme::Vec3 wc = (wb.mn + wb.mx) * 0.5f;
            float wr = std::max(wb.mx.y - wb.mn.y, wb.mx.z - wb.mn.z) * 0.5f;
            float ws = (wr > 1e-4f) ? 0.34f / wr : 1.0f; // target ~0.34u wheel radius
            for (const auto &fr : m.frames)
            {
                std::string ln = fr.name;
                for (char &c : ln)
                    c = char(std::tolower((unsigned char)c));
                if (ln.find("wheel") == std::string::npos)
                    continue;
                uint32_t base = uint32_t(m.mesh.vertices.size());
                for (auto v : wheel.mesh.vertices)
                {
                    rme::Vec3 p = (v.position - wc) * ws;                               // centered + scaled (Y-up)
                    rme::Vec3 pz{p.x, -p.z, p.y};                                       // Y-up -> Z-up
                    rme::Vec3 wz = fr.rx * pz.x + fr.ry * pz.y + fr.rz * pz.z + fr.pos; // dummy world (Z-up)
                    v.position = {wz.x, wz.z, -wz.y};                                   // Z-up -> Y-up
                    // rotate the normal too (no translation)
                    rme::Vec3 n = v.normal, nz{n.x, -n.z, n.y};
                    rme::Vec3 nw = fr.rx * nz.x + fr.ry * nz.y + fr.rz * nz.z;
                    v.normal = {nw.x, nw.z, -nw.y};
                    m.mesh.vertices.push_back(v);
                }
                // keep the wheel's own surfaces (rim / tread) + texture names (T_Wheel_*).
                for (const auto &wsf : wheel.surfaces)
                {
                    uint32_t first = uint32_t(m.mesh.triangles.size()) * 3;
                    uint32_t t0 = wsf.firstIndex / 3, tn = wsf.indexCount / 3;
                    for (uint32_t k = t0; k < t0 + tn && k < wheel.mesh.triangles.size(); ++k)
                    {
                        const auto &t = wheel.mesh.triangles[k];
                        m.mesh.triangles.push_back({t.a + base, t.b + base, t.c + base, 0});
                    }
                    m.surfaces.push_back({first, wsf.indexCount, wsf.texture});
                }
                ++nw;
            }
        }
        std::printf("[prop] %s: %d wheels attached at dummies\n", pp.dff.c_str(), nw);
    }

    if (pp.yaw != 0)
    {
        float cy = std::cos(pp.yaw), sy = std::sin(pp.yaw);
        for (auto &v : m.mesh.vertices)
        {
            auto p = v.position, n = v.normal;
            v.position = {cy * p.x + sy * p.z, p.y, -sy * p.x + cy * p.z};
            v.normal = {cy * n.x + sy * n.z, n.y, -sy * n.x + cy * n.z};
        }
    }
    rme::Mesh placed;
    rme::appendModelOnFloor(placed, m.mesh, pp.pos, pp.fit, {1, 1, 1, 1});
    m.mesh = std::move(placed);
    std::vector<rme::TxdTexture> images;
    auto dir = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
    if (pp.gimi)
    {
        for (auto &s : m.surfaces)
        {
            if (s.texture.empty())
                continue;
            auto t = rme::loadDds(dir + s.texture);
            t.name = s.texture;
            images.push_back(std::move(t));
        }
    }
    else
    {
        images = rme::loadTxd(pp.txd);
        auto wheels = rme::loadTxd(dir + "wheels.TXD");
        images.insert(images.end(), std::make_move_iterator(wheels.begin()), std::make_move_iterator(wheels.end()));
    }

    return {std::move(m), std::move(images), pp.gimi, pp.metallic, pp.roughness};
}
} // namespace rme::stream
