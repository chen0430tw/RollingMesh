// v0.9 collision math unit tests: sphere-vs-AABB push-out, ray-vs-AABB,
// ray-vs-ground, plus PlayerController input-driven movement.

#include "rme/physics/Collision.hpp"
#include "rme/game/PlayerController.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include <cstdio>
#include <cmath>

using namespace rme;

static int failures = 0;
static void check(bool c, const char* what) {
    std::printf("  %s %s\n", c ? "[OK]" : "[FAIL]", what);
    if (!c) ++failures;
}

int main() {
    AABB box{{-1,-1,-1}, {1,1,1}};

    // Sphere outside (no hit).
    {
        Sphere s{{3, 0, 0}, 0.5f}; Vec3 push;
        check(!sphereVsAABB(s, box, push), "sphere far outside -> no hit");
    }
    // Sphere overlapping the +X face -> pushed out along +X.
    {
        Sphere s{{1.2f, 0, 0}, 0.5f}; Vec3 push{};
        bool hit = sphereVsAABB(s, box, push);
        Vec3 resolved = s.center + push;
        check(hit && push.x > 0.0f && resolved.x >= 1.5f - 1e-3f, "sphere on +X face pushed outward");
    }
    // Sphere center inside -> pushed fully out.
    {
        Sphere s{{0.1f, 0, 0}, 0.3f}; Vec3 push{};
        bool hit = sphereVsAABB(s, box, push);
        check(hit && (length(push) > 0.0f), "sphere inside box -> nonzero push");
    }
    // Ray hits box from -Z.
    {
        Ray r{{0, 0, -5}, {0, 0, 1}}; float t = -1;
        bool hit = rayVsAABB(r, box, t);
        check(hit && std::fabs(t - 4.0f) < 1e-3f, "ray -Z hits box at t=4");
    }
    // Ray misses box.
    {
        Ray r{{5, 5, -5}, {0, 0, 1}}; float t;
        check(!rayVsAABB(r, box, t), "ray offset misses box");
    }
    // Ray vs ground y=0 from above.
    {
        Ray r{{0, 3, 0}, {0, -1, 0}}; float t = -1;
        bool hit = rayVsGround(r, 0.0f, t);
        check(hit && std::fabs(t - 3.0f) < 1e-3f, "ray down hits ground at t=3");
    }
    // meshAABB on the cube.
    {
        AABB b = meshAABB(makeCubeMesh());
        check(std::fabs(b.mn.x + 1) < 1e-3f && std::fabs(b.mx.x - 1) < 1e-3f, "cube AABB is [-1,1]");
    }
    // PlayerController: pressing Forward moves along view dir.
    {
        PlayerController p; p.position = {0,0,0}; p.yaw = 0; p.pitch = 0; p.fly = true;
        InputState in; in.set(Key::Forward, true);
        Vec3 before = p.position;
        p.update(in, 0.5f);
        // yaw=0,pitch=0 -> forward = (0,0,1)
        check(p.position.z > before.z && std::fabs(p.position.x) < 1e-4f, "forward moves +Z");
    }

    std::printf(failures == 0 ? "[OK] all collision/controller tests passed\n"
                              : "[FAIL] %d test(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
