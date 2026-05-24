#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <vector>
#include <string>
#include <cstdint>

namespace rme {

// v0.7 minimal scene graph (route D): organize a game world out of entities,
// each a Transform + a handle into a mesh registry + a material id. No ECS, no
// parent hierarchy yet (deferred) — just enough to place multiple objects.

struct Transform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotationEuler{0.0f, 0.0f, 0.0f};   // radians, applied X then Y then Z
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

using MeshHandle = uint32_t;
inline constexpr MeshHandle kInvalidMesh = 0xFFFFFFFFu;

struct Entity {
    Transform   transform;
    MeshHandle  mesh     = kInvalidMesh;
    int         material = 0;            // shading mode for now
    std::string name;
};

class Scene {
public:
    MeshHandle  addMesh(const Mesh& m)   { meshes_.push_back(m); return MeshHandle(meshes_.size() - 1); }
    const Mesh& mesh(MeshHandle h) const { return meshes_[h]; }
    size_t      meshCount()        const { return meshes_.size(); }

    Entity& addEntity(Entity e) { entities_.push_back(std::move(e)); return entities_.back(); }
    std::vector<Entity>&       entities()       { return entities_; }
    const std::vector<Entity>& entities() const { return entities_; }

    // Flatten every entity (its mesh transformed by its model matrix) into one
    // world-space mesh — the simplest draw list a renderer can consume.
    Mesh flattenToWorld() const;

private:
    std::vector<Mesh>   meshes_;
    std::vector<Entity> entities_;
};

} // namespace rme
