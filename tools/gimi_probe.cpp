// Standalone probe: parse a GIMI .ini + decode/inspect its diffuse DDS.
#include "rme/asset/AssetImport.hpp"
#include <algorithm>
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: gimi_probe <mod.ini> [diffuse.dds]\n"); return 1; }
    rme::ImportedModel im = rme::loadGimi(argv[1]);
    std::printf("MODEL: %zu verts, %zu tris, %zu surfaces\n",
                im.mesh.vertices.size(), im.mesh.triangles.size(), im.surfaces.size());
    for (size_t i = 0; i < im.surfaces.size(); ++i)
        std::printf("  surf[%zu] tex='%s' tris=%u\n", i, im.surfaces[i].texture.c_str(), im.surfaces[i].indexCount/3);

    if (argc > 2) {
        rme::TxdTexture t = rme::loadDds(argv[2]);
        std::printf("DDS: %dx%d, %zu bytes\n", t.width, t.height, t.rgba.size());
        double sr=0,sg=0,sb=0,ssat=0,sa=0; long op=0, colorful=0, lowA=0;
        for (size_t i=0; i+3<t.rgba.size(); i+=4) {
            unsigned r=t.rgba[i], g=t.rgba[i+1], b=t.rgba[i+2], a=t.rgba[i+3];
            ++op; sr+=r; sg+=g; sb+=b; sa+=a;
            if (a < 16) ++lowA;
            unsigned mx=std::max(r,std::max(g,b)), mn=std::min(r,std::min(g,b));
            double sat = mx>0 ? double(mx-mn)/mx : 0; ssat+=sat;
            if (sat > 0.18) ++colorful;
        }
        if (op) std::printf("ALL px=%ld  avgRGB=(%.0f,%.0f,%.0f)  avgA=%.0f  avgSat=%.3f  colorful=%.1f%%  alpha<16=%.1f%%\n",
                            op, sr/op, sg/op, sb/op, sa/op, ssat/op, 100.0*colorful/op, 100.0*lowA/op);
    }
    return 0;
}
