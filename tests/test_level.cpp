// v1.0 mini-level logic tests: the room builds sane geometry, the player spawns
// in open space, the goal trigger fires at the pad, and walls push the player
// back inside. Pure CPU — no Vulkan, mirrors what the viewport does each frame.

#include "rme/game/Level.hpp"
#include "rme/physics/Collision.hpp"
#include <cstdio>
#include <cmath>

using namespace rme;

static int failures = 0;
static void check(bool c, const char* what) {
    std::printf("  %s %s\n", c ? "[OK]" : "[FAIL]", what);
    if (!c) ++failures;
}

// True if the player sphere overlaps any solid collider (would be "stuck").
static bool stuck(const Level& lv, Vec3 pos, float r = 0.45f) {
    for (const auto& box : lv.colliders) {
        Vec3 push;
        if (sphereVsAABB(Sphere{pos, r}, box, push)) return true;
    }
    return false;
}

int main() {
    // appendBox: one box -> 24 verts (flat-shaded) + 12 triangles.
    {
        Mesh m;
        appendBox(m, {0,0,0}, {1,1,1}, {1,1,1});
        check(m.vertices.size() == 24 && m.triangles.size() == 12, "appendBox = 24 verts / 12 tris");
    }
    // appendModelOnFloor: a unit cube fit to size 2 rests its bottom on the floor.
    {
        Mesh src; appendBox(src, {0,0,0}, {1,1,1}, {1,1,1});  // cube spanning [-1,1]
        Mesh dst;
        AABB w = appendModelOnFloor(dst, src, {5, 0, -3}, 2.0f, {1,1,1});
        check(std::fabs(w.mn.y - 0.0f) < 1e-3f, "placed model bottom sits on floor y=0");
        check(std::fabs((w.mn.x + w.mx.x) * 0.5f - 5.0f) < 1e-3f, "placed model centered at x=5");
        check(std::fabs((w.mx.y - w.mn.y) - 2.0f) < 1e-3f, "placed model fit to size 2");
    }

    Level lv = buildMiniLevel();

    // 4 walls + 3 obstacle crates (models are appended later by the caller).
    check(lv.colliders.size() == 7, "level has 7 base colliders (4 walls + 3 crates)");
    check(!lv.renderMesh.vertices.empty() && !lv.renderMesh.triangles.empty(), "level mesh non-empty");

    // Player spawns in open space, not embedded in a wall/crate.
    check(!stuck(lv, lv.spawn), "spawn is not stuck in geometry");

    // Goal trigger fires when the player stands on the pad, not at spawn.
    {
        Vec3 dummy;
        Vec3 atPad{lv.goalCenter.x, lv.floorY + 1.6f, lv.goalCenter.z};
        bool firesAtPad   = sphereVsAABB(Sphere{atPad,     0.45f}, lv.goal, dummy);
        bool firesAtSpawn = sphereVsAABB(Sphere{lv.spawn,  0.45f}, lv.goal, dummy);
        check(firesAtPad && !firesAtSpawn, "goal triggers on the pad, not at spawn");
    }

    // Walking into the far wall (+Z) pushes the player back toward room center.
    {
        Vec3 intoWall{0, lv.floorY + 1.6f, 7.0f};   // R = 7, wall inner face ~6.7
        Vec3 p = intoWall;
        for (const auto& box : lv.colliders) {
            Vec3 push;
            if (sphereVsAABB(Sphere{p, 0.45f}, box, push)) p = p + push;
        }
        check(p.z < intoWall.z, "far wall pushes player back inward (-Z)");
        check(!stuck(lv, p), "player no longer stuck after wall push-out");
    }

    // Walking player vs a knee-high obstacle: an eye-height sphere alone misses
    // it (the bug the user hit), but clamping the test sphere's Y into the box's
    // height range (the capsule fix) blocks horizontally.
    {
        AABB low{{-0.5f, 0.0f, 2.0f}, {0.5f, 0.8f, 3.0f}};   // top at 0.8m
        Vec3 eye{0.0f, 1.6f, 1.7f};                          // just outside the near face, eye above the box
        Vec3 p;
        bool naive = sphereVsAABB(Sphere{eye, 0.45f}, low, p);
        Vec3 c = eye; c.y = (c.y > low.mx.y) ? low.mx.y : (c.y < low.mn.y ? low.mn.y : c.y);
        Vec3 push;
        bool capsule = sphereVsAABB(Sphere{c, 0.45f}, low, push);
        check(!naive, "eye-height sphere misses a knee-high obstacle (the reported bug)");
        check(capsule && std::fabs(push.z) > 0.0f && std::fabs(push.y) < 1.0f,
              "capsule clamp blocks the low obstacle horizontally");
    }

    std::printf(failures == 0 ? "[OK] all level tests passed\n"
                              : "[FAIL] %d test(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
