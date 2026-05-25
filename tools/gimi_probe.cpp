// Standalone probe: parse a GIMI .ini + decode/inspect its diffuse DDS.
#include "rme/asset/AssetImport.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <fstream>

// Write a decoded RGBA texture as a 24-bit BMP, nearest-downsampled to maxDim.
static void writeBMP(const rme::TxdTexture& t, const char* path, int maxDim) {
    if (t.rgba.empty()) return;
    int scale = 1; while (t.width/scale > maxDim || t.height/scale > maxDim) scale *= 2;
    int ow = t.width/scale, oh = t.height/scale;
    int rowpad = (4 - (ow*3)%4)%4, rowsz = ow*3 + rowpad;
    uint32_t dataSz = rowsz*oh, fileSz = 54+dataSz;
    std::ofstream f(path, std::ios::binary);
    auto w16=[&](uint16_t v){f.put(char(v&0xff));f.put(char(v>>8));};
    auto w32=[&](uint32_t v){for(int i=0;i<4;++i)f.put(char((v>>(8*i))&0xff));};
    f.put('B');f.put('M'); w32(fileSz); w32(0); w32(54);
    w32(40); w32(ow); w32(oh); w16(1); w16(24); w32(0); w32(dataSz); w32(2835); w32(2835); w32(0); w32(0);
    for (int y=oh-1; y>=0; --y) {                       // BMP is bottom-up
        for (int x=0; x<ow; ++x) {
            size_t i = (size_t(y*scale)*t.width + size_t(x*scale))*4;
            f.put(char(t.rgba[i+2])); f.put(char(t.rgba[i+1])); f.put(char(t.rgba[i+0]));  // BGR
        }
        for (int p=0;p<rowpad;++p) f.put(0);
    }
    std::printf("wrote %s (%dx%d)\n", path, ow, oh);
}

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
        if (argc > 3) writeBMP(t, argv[3], 700);
    }
    return 0;
}
