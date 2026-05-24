#include "rme/debug/DebugRasterizer.hpp"
#include <vector>
#include <cmath>
#include <limits>
#include <algorithm>

namespace rme {

DebugRasterizer::DebugRasterizer(int w, int h) : width_(w), height_(h) {}

Image DebugRasterizer::renderMesh(const Mesh& mesh, DebugPass pass, const Camera& camera) {
    Image img(width_, height_, {0.03f, 0.06f, 0.10f, 1.0f});
    std::vector<float> zbuf(size_t(width_*height_), std::numeric_limits<float>::infinity());

    // Project every vertex to screen space once.
    std::vector<Vec2> screen(mesh.vertices.size());
    std::vector<float> depth(mesh.vertices.size());

    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        Vec3 sp = camera.project(mesh.vertices[i].position, width_, height_);
        screen[i] = {sp.x, sp.y};
        depth[i]  = sp.z;
    }

    // Hard-coded "upper-right-front" key light. Direction is *outgoing* (where
    // photons travel toward); -light gives the surface-to-light vector for
    // Lambert. Tuned so the world-space +Y face reads brightest under the
    // canonical Pos(3, 2.25, 3.5) → Target(0,0,0) camera.
    const Vec3 light = normalize({-0.45f, -0.62f, -0.65f});
    const Vec3 eye   = camera.eye();

    // shade() expects the *outward* face normal `n`. Visibility / culling code
    // produces an inward normal (RME mesh winding convention); callers pass
    // `-nIn` here so this function stays in standard physical convention.
    auto shade = [&](Vec3 n, Vec3 worldPos, float zNDC, DebugPass p) -> Color {
        float lam = std::max(0.0f, dot(n, -light));
        if (p == DebugPass::Flat) {
            return {0.32f*(0.28f+0.72f*lam), 0.51f*(0.28f+0.72f*lam), 0.78f*(0.28f+0.72f*lam), 1};
        }
        if (p == DebugPass::Smooth) {
            return {0.40f*(0.22f+0.78f*lam), 0.62f*(0.22f+0.78f*lam), 0.92f*(0.22f+0.78f*lam), 1};
        }
        if (p == DebugPass::Normals) {
            return {n.x*0.5f+0.5f, n.y*0.5f+0.5f, n.z*0.5f+0.5f, 1};
        }
        if (p == DebugPass::PBRLike) {
            Vec3 viewDir = normalize(eye - worldPos);
            Vec3 h       = normalize((-light) + viewDir);
            float spec   = std::pow(std::max(0.0f, dot(n, h)), 36.0f);
            return {0.09f + 0.40f*(0.20f+0.80f*lam)+spec,
                    0.11f + 0.43f*(0.20f+0.80f*lam)+0.88f*spec,
                    0.14f + 0.46f*(0.20f+0.80f*lam)+0.70f*spec, 1};
        }
        if (p == DebugPass::DepthAO) {
            float zn = std::clamp(zNDC, 0.0f, 1.0f);
            float ao = 1.0f - 0.28f*(1.0f-lam);
            float s  = ((1.0f-zn)*0.82f + 0.18f) * ao;
            return {s,s,s,1};
        }
        (void)worldPos;
        return {0.8f,0.8f,0.8f,1};
    };

    // Backface test: with cross(p1-p0, p2-p0) returning inward normals, a face
    // is visible iff dot(inwardN, faceCenter - eye) > 0.
    auto isFrontFacing = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3& outInwardN) {
        outInwardN = normalize(cross(p1 - p0, p2 - p0));
        Vec3 faceCenter = (p0 + p1 + p2) * (1.0f / 3.0f);
        return dot(outInwardN, faceCenter - eye) > 0.0f;
    };

    if (pass == DebugPass::Wireframe) {
        for (const auto& t : mesh.triangles) {
            Vec3 p0 = mesh.vertices[t.a].position;
            Vec3 p1 = mesh.vertices[t.b].position;
            Vec3 p2 = mesh.vertices[t.c].position;
            Vec3 nIn;
            if (!isFrontFacing(p0, p1, p2, nIn)) continue;
            Vec2 a = screen[t.a], b = screen[t.b], c = screen[t.c];
            img.drawLine(int(a.x), int(a.y), int(b.x), int(b.y), {0.95f,0.95f,0.90f,1});
            img.drawLine(int(b.x), int(b.y), int(c.x), int(c.y), {0.95f,0.95f,0.90f,1});
            img.drawLine(int(c.x), int(c.y), int(a.x), int(a.y), {0.95f,0.95f,0.90f,1});
        }
        return img;
    }

    for (const auto& t : mesh.triangles) {
        Vec3 p0 = mesh.vertices[t.a].position;
        Vec3 p1 = mesh.vertices[t.b].position;
        Vec3 p2 = mesh.vertices[t.c].position;
        Vec3 nIn;
        if (!isFrontFacing(p0, p1, p2, nIn)) continue;

        Vec2 a = screen[t.a], b = screen[t.b], c = screen[t.c];
        float z0 = depth[t.a], z1 = depth[t.b], z2 = depth[t.c];

        int minX = std::max(0, int(std::floor(std::min({a.x,b.x,c.x}))));
        int maxX = std::min(width_-1, int(std::ceil(std::max({a.x,b.x,c.x}))));
        int minY = std::max(0, int(std::floor(std::min({a.y,b.y,c.y}))));
        int maxY = std::min(height_-1, int(std::ceil(std::max({a.y,b.y,c.y}))));

        float denom = ((b.y-c.y)*(a.x-c.x) + (c.x-b.x)*(a.y-c.y));
        if (std::abs(denom) < 1e-6f) continue;

        for (int y=minY; y<=maxY; ++y) {
            for (int x=minX; x<=maxX; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = ((b.y-c.y)*(px-c.x) + (c.x-b.x)*(py-c.y)) / denom;
                float w1 = ((c.y-a.y)*(px-c.x) + (a.x-c.x)*(py-c.y)) / denom;
                float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
                float z = w0*z0 + w1*z1 + w2*z2;
                size_t idx = size_t(y*width_+x);
                if (z >= zbuf[idx]) continue;
                zbuf[idx] = z;

                Vec3 nn = nIn;
                if (pass == DebugPass::Smooth || pass == DebugPass::Normals) {
                    // Vertex normals are stored inward (matching the face
                    // winding); interpolate then negate alongside the face
                    // normal below.
                    Vec3 n0 = normalize(mesh.vertices[t.a].normal);
                    Vec3 n1 = normalize(mesh.vertices[t.b].normal);
                    Vec3 n2 = normalize(mesh.vertices[t.c].normal);
                    nn = normalize(n0*w0 + n1*w1 + n2*w2);
                }
                Vec3 worldPos = p0*w0 + p1*w1 + p2*w2;
                img.setPixel(x, y, shade(-nn, worldPos, z, pass));
            }
        }
    }

    return img;
}

} // namespace rme
