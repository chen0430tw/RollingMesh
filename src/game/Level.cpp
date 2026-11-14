#include "rme/game/Level.hpp"
#include <algorithm>

namespace rme {

void appendBox(Mesh& dst, Vec3 c, Vec3 h, Color col) {
    // Six faces, each its own 4 verts so the box is flat-shaded. Normals are
    // stored INWARD (= -outward) to match makeCubeMesh / loadObj; the shader
    // flips them back (N = -vNormal). Winding is irrelevant — the pipeline runs
    // with VK_CULL_MODE_NONE.
    struct Face { Vec3 n, u, v; };   // outward normal + two in-plane axes
    const Vec3 X{1,0,0}, Y{0,1,0}, Z{0,0,1};
    const Face faces[6] = {
        { X, Y, Z}, {{-1,0,0}, Y, Z},
        { Y, Z, X}, {{0,-1,0}, Z, X},
        { Z, X, Y}, {{0,0,-1}, X, Y},
    };
    for (const auto& f : faces) {
        Vec3 nOut = f.n;
        Vec3 center{ c.x + nOut.x*h.x, c.y + nOut.y*h.y, c.z + nOut.z*h.z };
        Vec3 hu{ f.u.x*h.x, f.u.y*h.y, f.u.z*h.z };
        Vec3 hv{ f.v.x*h.x, f.v.y*h.y, f.v.z*h.z };
        Vec3 nIn = -nOut;
        const Vec3 corners[4] = {
            center - hu - hv, center + hu - hv, center + hu + hv, center - hu + hv
        };
        const Vec2 uvs[4] = {{0,0},{1,0},{1,1},{0,1}};
        uint32_t base = uint32_t(dst.vertices.size());
        for (int i = 0; i < 4; ++i) {
            Vertex vert;
            vert.position = corners[i];
            vert.normal   = nIn;
            vert.color    = col;
            vert.uv       = uvs[i];
            dst.vertices.push_back(vert);
        }
        dst.triangles.push_back({base + 0, base + 1, base + 2, 0});
        dst.triangles.push_back({base + 0, base + 2, base + 3, 0});
    }
}

AABB appendModelOnFloor(Mesh& dst, const Mesh& src, Vec3 floorPos, float fitSize, Color tint) {
    AABB b = meshAABB(src);
    Vec3 size = b.mx - b.mn;
    float maxDim = std::max(size.x, std::max(size.y, size.z));
    float s = (maxDim > 1e-6f) ? fitSize / maxDim : 1.0f;
    Vec3 ctr = (b.mn + b.mx) * 0.5f;

    // After scaling about the model center, the bottom sits at (b.mn.y-ctr.y)*s;
    // translate so that lands on floorPos.y and the xz-center on floorPos.xz.
    float bottom = (b.mn.y - ctr.y) * s;
    Vec3 trans{ floorPos.x, floorPos.y - bottom, floorPos.z };

    uint32_t base = uint32_t(dst.vertices.size());
    for (const auto& v : src.vertices) {
        Vertex nv = v;
        nv.position = (v.position - ctr) * s + trans;
        nv.color    = Color{ v.color.r*tint.r, v.color.g*tint.g, v.color.b*tint.b, v.color.a*tint.a };
        dst.vertices.push_back(nv);
    }
    for (const auto& t : src.triangles)
        dst.triangles.push_back({ t.a + base, t.b + base, t.c + base, 0 });

    AABB w;
    w.mn = (b.mn - ctr) * s + trans;
    w.mx = (b.mx - ctr) * s + trans;
    return w;
}

Level buildMiniLevel() {
    Level lv;
    lv.floorY = 0.0f;

    const float R  = 7.0f;    // room half-size (14x14 floor)
    const float WH = 3.2f;    // wall height
    const float WT = 0.3f;    // wall half-thickness

    const Color floorCol{0.20f, 0.22f, 0.26f};
    const Color wallCol {0.30f, 0.34f, 0.44f};

    // Floor (top surface at y = 0).
    appendBox(lv.renderMesh, {0, -0.15f, 0}, {R, 0.15f, R}, floorCol);

    // Four walls; each is also a collider so the player can't leave the room.
    auto addWall = [&](Vec3 c, Vec3 h) {
        appendBox(lv.renderMesh, c, h, wallCol);
        lv.colliders.push_back({ c - h, c + h });
    };
    addWall({0, WH*0.5f,  R}, {R,  WH*0.5f, WT});
    addWall({0, WH*0.5f, -R}, {R,  WH*0.5f, WT});
    addWall({ R, WH*0.5f, 0}, {WT, WH*0.5f, R });
    addWall({-R, WH*0.5f, 0}, {WT, WH*0.5f, R });

    // A few colored obstacle crates.
    auto addObstacle = [&](Vec3 c, Vec3 h, Color col) {
        appendBox(lv.renderMesh, c, h, col);
        lv.colliders.push_back({ c - h, c + h });
    };
    addObstacle({-2.5f, 0.6f, -1.5f}, {0.6f, 0.6f, 0.6f}, {0.85f, 0.45f, 0.25f}); // orange crate
    addObstacle({ 2.0f, 0.9f,  1.0f}, {0.5f, 0.9f, 0.5f}, {0.25f, 0.55f, 0.75f}); // tall blue
    addObstacle({ 0.5f, 0.4f,  3.0f}, {1.2f, 0.4f, 0.4f}, {0.55f, 0.35f, 0.65f}); // long purple

    lv.hasGoal=true;
    // Goal: a thin glowing pad in the far-right corner + a trigger volume above it.
    Vec3 padC{ R - 1.8f, 0.04f, R - 1.8f };
    appendBox(lv.renderMesh, padC, {1.2f, 0.04f, 1.2f}, {0.20f, 0.95f, 0.40f});
    lv.goal = { {padC.x - 1.2f, 0.0f, padC.z - 1.2f}, {padC.x + 1.2f, 2.4f, padC.z + 1.2f} };
    lv.goalCenter = { padC.x, 1.2f, padC.z };

    // Spawn near the opposite (near-left) corner at eye height, facing the pad.
    lv.spawn = { -(R - 2.0f), lv.floorY + 1.6f, -(R - 2.0f) };
    return lv;
}

} // namespace rme
