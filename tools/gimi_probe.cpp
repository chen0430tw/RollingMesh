// Standalone probe: parse a GIMI .ini + decode its diffuse DDS.
#include "rme/asset/AssetImport.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: gimi_probe <mod.ini> [diffuse.dds]\n"); return 1; }
    rme::ImportedModel im = rme::loadGimi(argv[1]);
    std::printf("MODEL: %zu verts, %zu tris, %zu surfaces\n",
                im.mesh.vertices.size(), im.mesh.triangles.size(), im.surfaces.size());
    float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
    for (const auto& v : im.mesh.vertices) {
        mnx=std::min(mnx,v.position.x); mxx=std::max(mxx,v.position.x);
        mny=std::min(mny,v.position.y); mxy=std::max(mxy,v.position.y);
        mnz=std::min(mnz,v.position.z); mxz=std::max(mxz,v.position.z);
    }
    if (!im.mesh.vertices.empty())
        std::printf("AABB x[%.3f..%.3f] y[%.3f..%.3f] z[%.3f..%.3f]\n", mnx,mxx,mny,mxy,mnz,mxz);
    for (size_t i = 0; i < im.surfaces.size(); ++i)
        std::printf("  surf[%zu] tex='%s' tris=%u\n", i, im.surfaces[i].texture.c_str(), im.surfaces[i].indexCount/3);
    if (argc > 2) {
        rme::TxdTexture t = rme::loadDds(argv[2]);
        std::printf("DDS: %dx%d, %zu bytes; px[0]=(%u,%u,%u,%u) px[center]=(%u,%u,%u,%u)\n",
                    t.width, t.height, t.rgba.size(),
                    t.rgba.size()>3?t.rgba[0]:0, t.rgba.size()>3?t.rgba[1]:0, t.rgba.size()>3?t.rgba[2]:0, t.rgba.size()>3?t.rgba[3]:0,
                    t.rgba.size()? t.rgba[(t.rgba.size()/2)&~3u]:0, t.rgba.size()? t.rgba[((t.rgba.size()/2)&~3u)+1]:0,
                    t.rgba.size()? t.rgba[((t.rgba.size()/2)&~3u)+2]:0, t.rgba.size()? t.rgba[((t.rgba.size()/2)&~3u)+3]:0);
    }
    return 0;
}
