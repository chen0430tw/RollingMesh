// Standalone probe: run loadDff on a real .dff and report what it parsed.
#include "rme/asset/AssetImport.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: dff_probe <file.dff>\n"); return 1; }
    rme::ImportedModel im = rme::loadDffModel(argv[1], argc > 2 ? argv[2] : "");
    rme::Mesh m = im.mesh;
    std::printf("RESULT: %zu verts, %zu tris, %zu surfaces, %zu frames\n",
                m.vertices.size(), m.triangles.size(), im.surfaces.size(), im.frames.size());
    for (size_t i = 0; i < im.frames.size(); ++i)
        if (!im.frames[i].name.empty())
            std::printf("  frame[%zu] '%s' pos=(%.2f,%.2f,%.2f)\n", i, im.frames[i].name.c_str(),
                        im.frames[i].pos.x, im.frames[i].pos.y, im.frames[i].pos.z);
    for (size_t i = 0; i < im.surfaces.size() && i < 40; ++i) {
        const auto& s = im.surfaces[i];
        std::printf("  surf[%zu] tex='%s' col=(%.2f,%.2f,%.2f) tris=%u\n", i, s.texture.c_str(),
                    s.color.r, s.color.g, s.color.b, s.indexCount / 3);
    }
    float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
    for (const auto& v : m.vertices) {
        mnx=std::min(mnx,v.position.x); mxx=std::max(mxx,v.position.x);
        mny=std::min(mny,v.position.y); mxy=std::max(mxy,v.position.y);
        mnz=std::min(mnz,v.position.z); mxz=std::max(mxz,v.position.z);
    }
    if (!m.vertices.empty())
        std::printf("AABB: x[%.2f..%.2f] y[%.2f..%.2f] z[%.2f..%.2f]\n", mnx,mxx,mny,mxy,mnz,mxz);
    for (size_t i = 0; i < m.vertices.size() && i < 3; ++i)
        std::printf("  v[%zu]=(%.3f,%.3f,%.3f) n=(%.2f,%.2f,%.2f)\n", i,
                    m.vertices[i].position.x, m.vertices[i].position.y, m.vertices[i].position.z,
                    m.vertices[i].normal.x, m.vertices[i].normal.y, m.vertices[i].normal.z);
    return 0;
}
