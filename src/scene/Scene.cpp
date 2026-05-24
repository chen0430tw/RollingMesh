#include "rme/scene/Scene.hpp"

// SimpleMath (and its <windows.h> dependency) is confined to this .cpp so the
// public Scene header stays clean.
#include <windows.h>
#include "SimpleMath.h"

namespace rme {

using DirectX::SimpleMath::Matrix;
using DirectX::SimpleMath::Vector3;

static Matrix modelOf(const Transform& t) {
    // Row-vector convention: world = v * Scale * Rotate * Translate.
    return Matrix::CreateScale(t.scale.x, t.scale.y, t.scale.z)
         * Matrix::CreateFromYawPitchRoll(t.rotationEuler.y, t.rotationEuler.x, t.rotationEuler.z)
         * Matrix::CreateTranslation(t.position.x, t.position.y, t.position.z);
}

Mesh Scene::flattenToWorld() const {
    Mesh out;
    for (const auto& e : entities_) {
        if (e.mesh >= meshes_.size()) continue;
        const Mesh& src = meshes_[e.mesh];
        Matrix M = modelOf(e.transform);

        uint32_t base = uint32_t(out.vertices.size());
        out.vertices.reserve(out.vertices.size() + src.vertices.size());
        for (const auto& v : src.vertices) {
            Vector3 p = Vector3::Transform({v.position.x, v.position.y, v.position.z}, M);
            Vector3 n = Vector3::TransformNormal({v.normal.x, v.normal.y, v.normal.z}, M);
            n.Normalize();
            Vertex nv = v;
            nv.position = {p.x, p.y, p.z};
            nv.normal   = {n.x, n.y, n.z};
            out.vertices.push_back(nv);
        }
        for (const auto& tri : src.triangles)
            out.triangles.push_back({tri.a + base, tri.b + base, tri.c + base, tri.clusterId});
    }
    return out;
}

} // namespace rme
