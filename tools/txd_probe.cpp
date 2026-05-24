// Probe: decode a .txd and dump texture(s) to 24-bit BMP for inspection.
#include "rme/asset/AssetImport.hpp"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include <string>

static void writeBmp(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba) {
    uint32_t rowBytes = uint32_t(w) * 3, pad = (4 - (rowBytes % 4)) % 4;
    uint32_t dataSize = (rowBytes + pad) * h, fileSize = 54 + dataSize, off = 54, ih = 40;
    uint16_t planes = 1, bpp = 24;
    std::ofstream f(path, std::ios::binary);
    uint8_t hdr[54] = {0}; hdr[0]='B'; hdr[1]='M';
    std::memcpy(hdr+2,&fileSize,4); std::memcpy(hdr+10,&off,4); std::memcpy(hdr+14,&ih,4);
    std::memcpy(hdr+18,&w,4); std::memcpy(hdr+22,&h,4); std::memcpy(hdr+26,&planes,2);
    std::memcpy(hdr+28,&bpp,2); std::memcpy(hdr+34,&dataSize,4);
    f.write(reinterpret_cast<char*>(hdr),54);
    std::vector<uint8_t> row(rowBytes+pad,0);
    for (int y=h-1;y>=0;--y){
        for (int x=0;x<w;++x){ const uint8_t* p=&rgba[(size_t(y)*w+x)*4];
            row[x*3+0]=p[2]; row[x*3+1]=p[1]; row[x*3+2]=p[0]; }
        f.write(reinterpret_cast<char*>(row.data()), rowBytes+pad);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: txd_probe <file.txd> [outdir]\n"); return 1; }
    auto texs = rme::loadTxd(argv[1]);
    std::printf("TEXTURES: %zu\n", texs.size());
    std::string outdir = argc > 2 ? argv[2] : ".";
    int n = 0;
    for (const auto& t : texs) {
        if (t.width <= 0 || t.rgba.empty()) continue;
        std::string p = outdir + "/txd_" + (t.name.empty() ? ("tex" + std::to_string(n)) : t.name) + ".bmp";
        writeBmp(p, t.width, t.height, t.rgba);
        std::printf("  wrote %s (%dx%d)\n", p.c_str(), t.width, t.height);
        if (++n >= 6) break;
    }
    return 0;
}
