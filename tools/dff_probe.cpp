// Standalone probe: run loadDff on a real .dff and report what it parsed.
#include "rme/asset/AssetImport.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: dff_probe <file.dff>\n"); return 1; }
    rme::Mesh m = rme::loadDff(argv[1]);
    std::printf("RESULT: %zu verts, %zu tris\n", m.vertices.size(), m.triangles.size());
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
