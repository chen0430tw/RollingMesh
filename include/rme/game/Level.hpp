#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include "rme/physics/Collision.hpp"
#include <vector>
#include <string>

namespace rme {

// v1.0 mini-playable level: a room the player walks in, solid obstacles, and a
// goal trigger zone. `renderMesh` is one world-space mesh (inward normals +
// vertex colors) the viewport uploads straight into its vertex/index buffers;
// `colliders` are the walls/obstacles the player sphere is pushed out of; `goal`
// is the trigger volume that fires when the player walks into it.
struct Level {
    Mesh              renderMesh;       // floor + walls + props, baked to world space
    std::vector<AABB> colliders;        // walls + obstacles (not the floor)
    bool              hasGoal=false;
    AABB              goal{};           // trigger zone over the glowing pad
    Vec3              spawn{0, 1.6f, 0}; // player start (eye position)
    Vec3              goalCenter{};     // pad center, for aiming the spawn look-at
    float             floorY = 0.0f;    // ground plane for walk-mode clamp
    bool              hasLight = false; // scene specified a static light position
    Vec3              lightPos{};       // static point-light position (if hasLight)

    // Textured model props (loaded + GPU-uploaded by the viewport, not baked here).
    struct PropPlacement { std::string dff, txd; Vec3 pos{}; float fit = 2.0f; bool solid = false;
                           float metallic = 0.0f, roughness = 0.6f;
                           bool gimi = false;   // dff holds a GIMI .ini (Genshin dump); render cel-shaded
                           float yaw = 0.0f; }; // optional Y rotation (radians) to face the model
    std::vector<PropPlacement> props;
};

// Append an axis-aligned box (flat-shaded, INWARD normals matching the RME
// convention) centered at `center` with the given half-extents and color.
void appendBox(Mesh& dst, Vec3 center, Vec3 halfExtent, Color col);

// Bake `src` into `dst`: uniform-scale it so its largest dimension equals
// `fitSize`, drop it on the floor so its xz-center sits at (floorPos.x, floorPos.z)
// and its bottom rests at floorPos.y. `tint` multiplies the source vertex color.
// Returns the placed model's world-space AABB (use it as a collider).
AABB appendModelOnFloor(Mesh& dst, const Mesh& src, Vec3 floorPos, float fitSize, Color tint);

// Build the default mini level (room + obstacles + goal pad). Imported models,
// if any, are appended by the caller afterward.
Level buildMiniLevel();

} // namespace rme
