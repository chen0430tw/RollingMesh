#include <filesystem>
#include "rme/asset/AssetImport.hpp"
#include "rme/geometry/ObjLoader.hpp"
#include <fstream>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <functional>
#include <sstream>
#include <iterator>

#define BCDEC_IMPLEMENTATION
#include "../../third_party/bcdec/bcdec.h"   // public-domain BC1/3/7 block decoder

namespace rme {
#ifdef RME_HAS_MMD
Mesh loadMmdMesh(const std::string& path);
#endif

static std::string extLower(const std::string& path) {
    auto dot = path.find_last_of('.');
    std::string e = (dot == std::string::npos) ? "" : path.substr(dot + 1);
    for (char& c : e) c = char(std::tolower((unsigned char)c));
    return e;
}

Mesh loadModelAsset(const std::string& path) {
    std::string e = extLower(path);
    if (e == "obj") return loadObj(path);
#ifdef RME_HAS_MMD
    if (e == "pmx" || e == "pmd") return loadMmdMesh(path);
#endif
    if (e == "dff") return loadDff(path);
    std::printf("[asset] unsupported model format '.%s' (%s)\n", e.c_str(), path.c_str());
    return {};
}

// ---- RenderWare DFF -------------------------------------------------------
// RW binary stream: a tree of chunks, each a 12-byte header {u32 type, u32 size,
// u32 libraryId} followed by `size` bytes (child chunks or data). We only need
// CLUMP(0x10) -> GEOMETRYLIST(0x1A) -> GEOMETRY(0x0F) -> STRUCT(0x01).
namespace {
    enum RwId : uint32_t {
        RW_STRUCT = 0x01, RW_STRING = 0x02, RW_EXTENSION = 0x03, RW_TEXTURE = 0x06,
        RW_MATERIAL = 0x07, RW_MATLIST = 0x08, RW_FRAMELIST = 0x0E, RW_GEOMETRY = 0x0F,
        RW_CLUMP = 0x10, RW_ATOMIC = 0x14, RW_GEOMETRYLIST = 0x1A,
        RW_NODENAME = 0x253F2FE,   // frame node-name plugin
    };
    // A frame transform (RW Z-up): rotation columns rx/ry/rz + translation pos.
    struct Frame {
        Vec3 rx{1,0,0}, ry{0,1,0}, rz{0,0,1}, pos{0,0,0};
        Vec3 apply(Vec3 p)  const { return rx*p.x + ry*p.y + rz*p.z + pos; }
        Vec3 applyN(Vec3 n) const { return rx*n.x + ry*n.y + rz*n.z; }
    };
    // world = parent ∘ local (column-basis convention matching Frame::apply).
    Frame compose(const Frame& a, const Frame& b) {
        Frame w;
        w.rx  = a.rx*b.rx.x + a.ry*b.rx.y + a.rz*b.rx.z;
        w.ry  = a.rx*b.ry.x + a.ry*b.ry.y + a.rz*b.ry.z;
        w.rz  = a.rx*b.rz.x + a.ry*b.rz.y + a.rz*b.rz.z;
        w.pos = a.rx*b.pos.x + a.ry*b.pos.y + a.rz*b.pos.z + a.pos;
        return w;
    }
    struct Reader {
        std::ifstream f;
        explicit Reader(const std::string& p) : f(std::filesystem::u8path(p), std::ios::binary) {}
        bool ok() const { return bool(f); }
        uint32_t u32() { uint32_t v = 0; f.read(reinterpret_cast<char*>(&v), 4); return v; }
        uint16_t u16() { uint16_t v = 0; f.read(reinterpret_cast<char*>(&v), 2); return v; }
        uint8_t  u8()  { uint8_t  v = 0; f.read(reinterpret_cast<char*>(&v), 1); return v; }
        float    f32() { float v = 0;    f.read(reinterpret_cast<char*>(&v), 4); return v; }
        void bytes(void* d, size_t n) { f.read(reinterpret_cast<char*>(d), std::streamsize(n)); }
        void skip(std::streamoff n) { f.seekg(n, std::ios::cur); }
        bool eof() { return f.peek() == EOF; }
    };
    struct Chunk { uint32_t type, size, lib; };
    Chunk readHeader(Reader& r) { Chunk c; c.type = r.u32(); c.size = r.u32(); c.lib = r.u32(); return c; }
    // RW version from the library-id stamp (post-3.0 packing).
    uint32_t rwVersion(uint32_t lib) {
        if (lib & 0xFFFF0000u) return ((lib >> 14) & 0x3FF00) + 0x30000 + ((lib >> 16) & 0x3F);
        return lib << 8;
    }
    // Seek to the first direct child chunk of the given type; returns false if not found
    // within `parentEnd` (absolute stream offset). Leaves the stream just past that header.
    bool findChild(Reader& r, uint32_t want, std::streampos parentEnd, Chunk& out) {
        while (r.f.tellg() < parentEnd && !r.eof()) {
            Chunk c = readHeader(r);
            if (c.type == want) { out = c; return true; }
            r.skip(c.size);
        }
        return false;
    }
    // Read a RW String chunk's text (stops at the NUL terminator).
    std::string readChunkString(Reader& r, std::streampos parentEnd) {
        Chunk s;
        if (!findChild(r, RW_STRING, parentEnd, s)) return {};
        std::vector<char> buf(s.size + 1, 0);
        r.bytes(buf.data(), s.size);
        return std::string(buf.data());
    }
    // A Material chunk -> its texture name (first String inside its Texture child), or "".
    // Also outputs the material's RGBA color (used to tell chrome / glass apart).
    std::string materialTexture(Reader& r, const Chunk& mat, uint32_t& outColor) {
        std::streampos matEnd = r.f.tellg() + std::streamoff(mat.size);
        Chunk ms;
        if (!findChild(r, RW_STRUCT, matEnd, ms)) { r.f.seekg(matEnd); return {}; }
        std::streampos structEnd = r.f.tellg() + std::streamoff(ms.size);
        r.u32();                                   // flags
        outColor = r.u32();                        // color RGBA (R=low byte)
        r.u32();                                   // unused
        uint32_t textured = r.u32();
        r.f.seekg(structEnd);                      // skip any surface props
        std::string name;
        if (textured) {
            Chunk tex;
            if (findChild(r, RW_TEXTURE, matEnd, tex)) {
                std::streampos texEnd = r.f.tellg() + std::streamoff(tex.size);
                Chunk ts; if (findChild(r, RW_STRUCT, texEnd, ts)) r.skip(ts.size); // filter/addressing
                name = readChunkString(r, texEnd);
            }
        }
        r.f.seekg(matEnd);     // leave the stream past this material for the next findChild
        return name;
    }
}

ImportedModel loadDffModel(const std::string& path, const std::string& onlyFrame) {
    ImportedModel model;
    std::string want; for (char c : onlyFrame) want += char(std::tolower((unsigned char)c));
    Mesh& mesh = model.mesh;
    Reader r(path);
    if (!r.ok()) { std::printf("[dff] cannot open %s\n", path.c_str()); return model; }

    Chunk clump = readHeader(r);
    if (clump.type != RW_CLUMP) { std::printf("[dff] not a Clump (%s)\n", path.c_str()); return model; }
    std::streampos clumpEnd = r.f.tellg() + std::streamoff(clump.size);

    // --- 1. Frame List: per-frame world transforms (RW Z-up) ---
    std::vector<Frame> world;
    {
        Chunk fl;
        if (findChild(r, RW_FRAMELIST, clumpEnd, fl)) {
            std::streampos flEnd = r.f.tellg() + std::streamoff(fl.size);
            Chunk fs;
            if (findChild(r, RW_STRUCT, flEnd, fs)) {
                std::streampos fsEnd = r.f.tellg() + std::streamoff(fs.size);
                uint32_t n = r.u32();
                std::vector<Frame> local(n); std::vector<int> parent(n);
                for (uint32_t i = 0; i < n; ++i) {
                    Frame lf;
                    lf.rx = {r.f32(), r.f32(), r.f32()};
                    lf.ry = {r.f32(), r.f32(), r.f32()};
                    lf.rz = {r.f32(), r.f32(), r.f32()};
                    lf.pos = {r.f32(), r.f32(), r.f32()};
                    parent[i] = int(r.u32());
                    r.u32();                                  // matrix flags
                    local[i] = lf;
                }
                world.resize(n);
                for (uint32_t i = 0; i < n; ++i)
                    world[i] = (parent[i] >= 0 && parent[i] < int(i)) ? compose(world[parent[i]], local[i])
                                                                      : local[i];
                // Node names live in one Extension per frame (after the Struct).
                r.f.seekg(fsEnd);
                model.frames.resize(n);
                for (uint32_t i = 0; i < n; ++i) {
                    model.frames[i].rx = world[i].rx; model.frames[i].ry = world[i].ry;   // RW Z-up world transform
                    model.frames[i].rz = world[i].rz; model.frames[i].pos = world[i].pos;
                    Chunk ext;
                    if (findChild(r, RW_EXTENSION, flEnd, ext)) {
                        std::streampos extEnd = r.f.tellg() + std::streamoff(ext.size);
                        Chunk nm;
                        if (findChild(r, RW_NODENAME, extEnd, nm)) {
                            std::vector<char> buf(nm.size + 1, 0);
                            r.bytes(buf.data(), nm.size);
                            model.frames[i].name = buf.data();
                        }
                        r.f.seekg(extEnd);
                    }
                }
            }
            r.f.seekg(flEnd);
        }
    }

    // --- 2. Geometry List: collect each geometry (local Z-up) + UVs + material textures ---
    struct Tri { uint32_t v[3]; uint32_t mat; };
    struct Geo { std::vector<Vec3> pos, nrm; std::vector<Vec2> uv; std::vector<Tri> tris;
                 std::vector<std::string> matTex; std::vector<Color> matCol; };
    std::vector<Geo> geos;
    uint32_t rwVer = 0;
    {
        Chunk gl;
        if (!findChild(r, RW_GEOMETRYLIST, clumpEnd, gl)) { std::printf("[dff] no GeometryList\n"); return model; }
        std::streampos glEnd = r.f.tellg() + std::streamoff(gl.size);
        Chunk gls; if (findChild(r, RW_STRUCT, glEnd, gls)) r.u32();   // numGeometries
        Chunk geom;
        while (findChild(r, RW_GEOMETRY, glEnd, geom)) {
            std::streampos geomEnd = r.f.tellg() + std::streamoff(geom.size);
            uint32_t ver = rwVersion(geom.lib); rwVer = ver;
            Chunk gs;
            if (!findChild(r, RW_STRUCT, geomEnd, gs)) { r.f.seekg(geomEnd); geos.push_back({}); continue; }
            uint32_t flags = r.u32(), numTris = r.u32(), numVerts = r.u32(); r.u32();
            if (ver < 0x34000) { r.f32(); r.f32(); r.f32(); }
            if (flags & 0x01000000u) { r.f.seekg(geomEnd); geos.push_back({}); continue; }   // native
            const bool prelit = (flags & 0x08);
            uint32_t numTexSets = (flags >> 16) & 0xFF;
            if (numTexSets == 0) numTexSets = (flags & 0x80) ? 2u : (flags & 0x04) ? 1u : 0u;
            Geo g;
            if (prelit) r.skip(std::streamoff(numVerts) * 4);
            if (numTexSets > 0) {
                g.uv.assign(numVerts, {0,0});
                for (uint32_t i = 0; i < numVerts; ++i) g.uv[i] = { r.f32(), r.f32() };  // set 0
                if (numTexSets > 1) r.skip(std::streamoff(numVerts) * 2 * 4 * (numTexSets - 1));
            }
            g.tris.reserve(numTris);
            for (uint32_t i = 0; i < numTris; ++i) {
                uint16_t v1 = r.u16(), v0 = r.u16(), mid = r.u16(), v2 = r.u16();
                g.tris.push_back({ {v0, v1, v2}, mid });
            }
            r.f32(); r.f32(); r.f32(); r.f32();
            uint32_t hasV = r.u32(), hasN = r.u32();
            g.pos.assign(numVerts, {0,0,0}); g.nrm.assign(numVerts, {0,0,0});
            if (hasV) for (uint32_t i = 0; i < numVerts; ++i) g.pos[i] = {r.f32(), r.f32(), r.f32()};
            if (hasN) for (uint32_t i = 0; i < numVerts; ++i) g.nrm[i] = {r.f32(), r.f32(), r.f32()};

            // Material List -> texture name per material slot.
            Chunk ml;
            if (findChild(r, RW_MATLIST, geomEnd, ml)) {
                std::streampos mlEnd = r.f.tellg() + std::streamoff(ml.size);
                Chunk mls;
                if (findChild(r, RW_STRUCT, mlEnd, mls)) {
                    std::streampos msEnd = r.f.tellg() + std::streamoff(mls.size);
                    uint32_t numMat = r.u32();
                    std::vector<int> midx(numMat);
                    for (uint32_t i = 0; i < numMat; ++i) midx[i] = int(r.u32());
                    r.f.seekg(msEnd);
                    g.matTex.assign(numMat, "");
                    g.matCol.assign(numMat, Color{1,1,1,1});
                    for (uint32_t m = 0; m < numMat; ++m) {
                        if (midx[m] < 0) {
                            Chunk mat;
                            if (findChild(r, RW_MATERIAL, mlEnd, mat)) {
                                uint32_t c = 0xFFFFFFFFu;
                                g.matTex[m] = materialTexture(r, mat, c);
                                g.matCol[m] = { (c & 0xFF)/255.0f, ((c>>8)&0xFF)/255.0f, ((c>>16)&0xFF)/255.0f, ((c>>24)&0xFF)/255.0f };
                            }
                        } else if (midx[m] < int(numMat)) { g.matTex[m] = g.matTex[size_t(midx[m])]; g.matCol[m] = g.matCol[size_t(midx[m])]; }
                    }
                }
            }
            geos.push_back(std::move(g));
            r.f.seekg(geomEnd);
        }
        r.f.seekg(glEnd);
    }

    // --- 3. Atomics: place geometry at its frame, emit grouped-by-material surfaces ---
    auto emit = [&](const Geo& g, const Frame& w) {
        uint32_t base = uint32_t(mesh.vertices.size());
        for (size_t i = 0; i < g.pos.size(); ++i) {
            Vec3 p = w.apply(g.pos[i]);          // Z-up world
            Vec3 n = w.applyN(g.nrm[i]);
            Vertex v;
            v.position = { p.x, p.z, -p.y };     // -> RME Y-up
            v.normal   = { -n.x, -n.z, n.y };
            v.color    = {0.85f, 0.85f, 0.88f, 1.0f};
            v.uv       = (i < g.uv.size()) ? g.uv[i] : Vec2{0,0};
            mesh.vertices.push_back(v);
        }
        uint32_t numMat = g.matTex.empty() ? 1u : uint32_t(g.matTex.size());
        for (uint32_t m = 0; m < numMat; ++m) {
            Color mc = (m < g.matCol.size()) ? g.matCol[m] : Color{1,1,1,1};
            // Untextured trim/metal parts: lift near-black so they read as dark metal, not a void.
            if (m < g.matTex.size() && g.matTex[m].empty()) {
                mc.r = std::max(mc.r, 0.20f); mc.g = std::max(mc.g, 0.20f); mc.b = std::max(mc.b, 0.20f);
            }
            uint32_t first = uint32_t(mesh.triangles.size()) * 3, count = 0;
            for (const auto& t : g.tris)
                if (g.matTex.empty() || t.mat == m) {
                    mesh.triangles.push_back({ base + t.v[0], base + t.v[1], base + t.v[2], 0 });
                    mesh.vertices[base + t.v[0]].color = mc;   // bake material color into verts
                    mesh.vertices[base + t.v[1]].color = mc;
                    mesh.vertices[base + t.v[2]].color = mc;
                    count += 3;
                }
            if (count > 0)
                model.surfaces.push_back({ first, count, (m < g.matTex.size()) ? g.matTex[m] : std::string(), mc });
        }
    };
    // A GTA car DFF stacks every LOD + damage variant in one clump (chassis_hi AND
    // chassis_vlo, plus *_hi_ok AND *_hi_dam for each breakable part). The game shows
    // only one at a time; emitting all of them makes the crude low-poly shell and the
    // crumpled "damaged" parts poke out and z-fight the clean body. For a whole-model
    // load, keep the high-detail undamaged variant and drop the rest.
    auto isDisplayVariant = [](std::string fn) {
        for (char& c : fn) c = char(std::tolower((unsigned char)c));
        if (fn.find("_dam") != std::string::npos) return false;   // damaged state
        if (fn.find("_vlo") != std::string::npos) return false;   // very-low LOD shell
        if (fn.size() >= 3 && fn.compare(fn.size()-3, 3, "_lo") == 0) return false;  // low LOD
        return true;
    };
    int placed = 0, skipped = 0;
    {
        Chunk at;
        while (findChild(r, RW_ATOMIC, clumpEnd, at)) {
            std::streampos atEnd = r.f.tellg() + std::streamoff(at.size);
            Chunk as;
            if (findChild(r, RW_STRUCT, atEnd, as)) {
                uint32_t frameIdx = r.u32(), geomIdx = r.u32(); r.u32(); r.u32();
                bool keep = want.empty();
                if (!keep && frameIdx < model.frames.size()) {
                    std::string fn; for (char c : model.frames[frameIdx].name) fn += char(std::tolower((unsigned char)c));
                    keep = (fn == want);   // exact (so "wheel_classic" won't grab the _l0/_l1 LODs)
                }
                if (keep && want.empty() && frameIdx < model.frames.size()
                    && !isDisplayVariant(model.frames[frameIdx].name)) { keep = false; ++skipped; }
                if (keep && geomIdx < geos.size()) {
                    // For a filtered single-part extract, emit in raw local space (identity)
                    // so the caller can orient it; otherwise place it at its frame.
                    Frame xf = (!want.empty()) ? Frame{} : (frameIdx < world.size() ? world[frameIdx] : Frame{});
                    emit(geos[geomIdx], xf), ++placed;
                }
            }
            r.f.seekg(atEnd);
        }
    }
    if (placed == 0 && want.empty()) { Frame id; for (const auto& g : geos) emit(g, id); }  // no atomics: dump at origin

    std::printf("[dff] %s: %zu geoms, %d atomics (%d LOD/dam skipped), %zu verts, %zu tris, %zu surfaces (RW 0x%05x)\n",
                path.c_str(), geos.size(), placed, skipped, mesh.vertices.size(), mesh.triangles.size(), model.surfaces.size(), rwVer);
    return model;
}

Mesh loadDff(const std::string& path) { return loadDffModel(path).mesh; }

// ---- RenderWare TXD --------------------------------------------------------
namespace {
    enum RwTxdId : uint32_t { RW_TEXNATIVE = 0x15, RW_TEXDICTIONARY = 0x16 };

    void rgb565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
        r = uint8_t(((c >> 11) & 0x1F) * 255 / 31);
        g = uint8_t(((c >> 5)  & 0x3F) * 255 / 63);
        b = uint8_t(( c        & 0x1F) * 255 / 31);
    }
    // Decode a DXT1/3/5 block stream to RGBA8 (top-down).
    void decodeDXT(const std::vector<uint8_t>& src, int w, int h, int dxt, std::vector<uint8_t>& out) {
        out.assign(size_t(w) * h * 4, 0);
        const int bx = (w + 3) / 4, by = (h + 3) / 4;
        const int blockBytes = (dxt == 1) ? 8 : 16;
        size_t off = 0;
        for (int byi = 0; byi < by; ++byi)
        for (int bxi = 0; bxi < bx; ++bxi, off += size_t(blockBytes)) {
            if (off + blockBytes > src.size()) return;
            const uint8_t* blk = &src[off];
            uint8_t alpha[16]; for (int i = 0; i < 16; ++i) alpha[i] = 255;
            const uint8_t* col = blk;
            if (dxt == 3) {
                for (int i = 0; i < 16; ++i) { uint8_t a = (blk[i/2] >> ((i&1)*4)) & 0xF; alpha[i] = uint8_t(a * 17); }
                col = blk + 8;
            } else if (dxt == 5) {
                uint8_t a0 = blk[0], a1 = blk[1]; uint8_t at[8]; at[0]=a0; at[1]=a1;
                if (a0 > a1) { for (int i=1;i<7;++i) at[i+1]=uint8_t(((7-i)*a0 + i*a1)/7); }
                else { for (int i=1;i<5;++i) at[i+1]=uint8_t(((5-i)*a0 + i*a1)/5); at[6]=0; at[7]=255; }
                uint64_t bits = 0; for (int i=0;i<6;++i) bits |= uint64_t(blk[2+i]) << (8*i);
                for (int i=0;i<16;++i) alpha[i] = at[(bits >> (3*i)) & 7];
                col = blk + 8;
            }
            uint16_t c0 = uint16_t(col[0] | (col[1]<<8)), c1 = uint16_t(col[2] | (col[3]<<8));
            uint8_t r[4], g[4], b[4];
            rgb565(c0, r[0],g[0],b[0]); rgb565(c1, r[1],g[1],b[1]);
            bool fourCol = (dxt != 1) || (c0 > c1);
            if (fourCol) {
                r[2]=uint8_t((2*r[0]+r[1])/3); g[2]=uint8_t((2*g[0]+g[1])/3); b[2]=uint8_t((2*b[0]+b[1])/3);
                r[3]=uint8_t((r[0]+2*r[1])/3); g[3]=uint8_t((g[0]+2*g[1])/3); b[3]=uint8_t((b[0]+2*b[1])/3);
            } else {
                r[2]=uint8_t((r[0]+r[1])/2); g[2]=uint8_t((g[0]+g[1])/2); b[2]=uint8_t((b[0]+b[1])/2);
                r[3]=g[3]=b[3]=0;
            }
            uint32_t idx = uint32_t(col[4] | (col[5]<<8) | (col[6]<<16) | (col[7]<<24));
            for (int ty=0;ty<4;++ty) for (int tx=0;tx<4;++tx) {
                int px = bxi*4+tx, py = byi*4+ty; if (px>=w||py>=h) continue;
                int t = ty*4+tx; uint32_t ci = (idx >> (2*t)) & 3;
                uint8_t a = alpha[t];
                if (dxt == 1 && !fourCol && ci == 3) a = 0;   // DXT1 1-bit transparent
                uint8_t* o = &out[(size_t(py)*w + px)*4];
                o[0]=r[ci]; o[1]=g[ci]; o[2]=b[ci]; o[3]=a;
            }
        }
    }
}

std::vector<TxdTexture> loadTxd(const std::string& path) {
    std::vector<TxdTexture> out;
    Reader r(path);
    if (!r.ok()) { std::printf("[txd] cannot open %s\n", path.c_str()); return out; }
    Chunk dict = readHeader(r);
    if (dict.type != RW_TEXDICTIONARY) { std::printf("[txd] not a TexDictionary (%s)\n", path.c_str()); return out; }
    std::streampos dictEnd = r.f.tellg() + std::streamoff(dict.size);

    Chunk tex;
    while (findChild(r, RW_TEXNATIVE, dictEnd, tex)) {
        std::streampos texEnd = r.f.tellg() + std::streamoff(tex.size);
        Chunk st;
        if (!findChild(r, RW_STRUCT, texEnd, st)) { r.f.seekg(texEnd); continue; }

        uint32_t platform = r.u32();
        r.u32();                                    // filter / addressing
        char name[33] = {0}, mask[33] = {0};
        r.bytes(name, 32); r.bytes(mask, 32);
        uint32_t rasterFmt = r.u32();
        uint32_t d3dOrAlpha = r.u32();              // D3D9: d3dFormat/FourCC; D3D8: hasAlpha
        uint16_t w = r.u16(), h = r.u16();
        uint8_t depth = r.u8(), levels = r.u8(), rasterType = r.u8(), flags = r.u8();
        (void)rasterType;

        // Determine compression / pixel layout.
        int dxt = 0;
        if (platform == 9) {
            uint32_t fmt = d3dOrAlpha;
            if ((fmt & 0xFFFFFF) == 0x545844 /* "DXT" */) dxt = int((fmt >> 24) - '0');
            else if (flags & 0x8) dxt = 1;          // compressed flag, assume DXT1
        } else {                                    // D3D8 (platform 8): compression byte = low byte of flags field
            dxt = flags;                            // 1=DXT1,3=DXT3,5=DXT5 (0=raw)
        }
        const uint32_t fmtBits = (rasterFmt >> 8) & 0xF;   // 1=1555,2=565,3=4444,4=LUM8,5=8888,6=888,7=555
        const bool pal8 = (rasterFmt & 0x4000) != 0;

        // Palette (PAL8) precedes the raster data.
        std::vector<uint8_t> palette;
        if (pal8) { palette.resize(256 * 4); r.bytes(palette.data(), palette.size()); }

        uint32_t lvl0 = r.u32();                    // level-0 data size
        std::vector<uint8_t> data(lvl0);
        r.bytes(data.data(), lvl0);

        TxdTexture t; t.name = name; t.width = w; t.height = h;
        t.rgba.assign(size_t(w) * h * 4, 255);
        const char* fmtStr = "?";
        if (dxt == 1 || dxt == 3 || dxt == 5) {
            decodeDXT(data, w, h, dxt, t.rgba);
            fmtStr = dxt == 1 ? "DXT1" : dxt == 3 ? "DXT3" : "DXT5";
        } else if (pal8) {
            for (int i = 0; i < w*h; ++i) {
                uint8_t idx = (size_t(i) < data.size()) ? data[i] : 0;
                const uint8_t* p = &palette[size_t(idx)*4];   // stored RGBA
                t.rgba[i*4+0]=p[0]; t.rgba[i*4+1]=p[1]; t.rgba[i*4+2]=p[2]; t.rgba[i*4+3]=p[3];
            }
            fmtStr = "PAL8";
        } else if (depth == 32) {                   // raw 8888 / 888 stored BGRA
            for (int i = 0; i < w*h; ++i) {
                if (size_t(i)*4+3 >= data.size()) break;
                t.rgba[i*4+0]=data[i*4+2]; t.rgba[i*4+1]=data[i*4+1]; t.rgba[i*4+2]=data[i*4+0];
                t.rgba[i*4+3]=(fmtBits==6)?255:data[i*4+3];
            }
            fmtStr = (fmtBits==6) ? "888" : "8888";
        } else {
            fmtStr = "unhandled";   // 16-bit raw etc — leave white
        }
        std::printf("[txd] '%s' %dx%d depth%u lvls%u fmt=%s (plat %u)\n", name, w, h, depth, levels, fmtStr, platform);
        out.push_back(std::move(t));
        r.f.seekg(texEnd);
    }
    return out;
}

// ---- RenderWare COL --------------------------------------------------------
// Returns collider AABBs in RME (Y-up) local model space. COL1 ("COLL") header:
// fourcc[4], size u32, name[22], modelId u16, then TBounds { radius, center[3],
// min[3], max[3] } (RW Z-up). We take the bounds box (Z-up -> Y-up).
std::vector<AABB> loadCol(const std::string& path) {
    std::vector<AABB> out;
    Reader r(path);
    if (!r.ok()) return out;
    char cc[4] = {0}; r.bytes(cc, 4); r.u32();        // fourcc + size
    if (std::memcmp(cc, "COLL", 4) == 0) {
        char name[22]; r.bytes(name, 22); r.u16();    // name + modelId
        r.f32(); r.f32(); r.f32(); r.f32();           // TBounds: radius + center
        Vec3 mn{ r.f32(), r.f32(), r.f32() };         // min (Z-up)
        Vec3 mx{ r.f32(), r.f32(), r.f32() };         // max (Z-up)
        out.push_back({ {mn.x, mn.z, -mx.y}, {mx.x, mx.z, -mn.y} });  // -> Y-up box
        std::printf("[col] %s: COL1 bounds box\n", path.c_str());
    } else {
        std::printf("[col] %s: COL version '%.4s' not supported yet\n", path.c_str(), cc);
    }
    return out;
}

// ---- DDS (BC1/BC3/BC7) -----------------------------------------------------
TxdTexture loadDds(const std::string& path) {
    TxdTexture out;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) { std::printf("[dds] cannot open %s\n", path.c_str()); return out; }
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 128 || std::memcmp(b.data(), "DDS ", 4) != 0) {
        std::printf("[dds] not a DDS: %s\n", path.c_str()); return out;
    }
    auto u32 = [&](size_t o){ return uint32_t(b[o] | (b[o+1]<<8) | (b[o+2]<<16) | (uint32_t(b[o+3])<<24)); };
    uint32_t height = u32(12), width = u32(16);
    char fourcc[4]; std::memcpy(fourcc, &b[84], 4);
    size_t dataOff = 128;            // magic(4)+DDS_HEADER(124)
    int bc = 0;                      // 1, 3, or 7
    if (std::memcmp(fourcc, "DX10", 4) == 0) {
        uint32_t dxgi = u32(128);    // DDS_HEADER_DXT10.dxgiFormat
        dataOff = 148;               // + 20-byte DX10 header
        if      (dxgi >= 70 && dxgi <= 72) bc = 1;   // BC1_*
        else if (dxgi >= 76 && dxgi <= 78) bc = 3;   // BC3_*
        else if (dxgi >= 97 && dxgi <= 100) bc = 7;  // BC7_*
        else { std::printf("[dds] %s: unsupported dxgiFormat %u\n", path.c_str(), dxgi); return out; }
    } else if ((u32(80) & 0x40) && u32(88) == 32) {   // DDPF_RGB, 32 bits: any byte order given by the masks
        out.width = int(width); out.height = int(height);
        if (b.size() < dataOff + size_t(width) * height * 4) { std::printf("[dds] %s: truncated\n", path.c_str()); return {}; }
        uint32_t masks[4] = {u32(92), u32(96), u32(100), (u32(80) & 0x1) ? u32(104) : 0u};
        int shift[4];
        for (int c = 0; c < 4; ++c) { shift[c] = 0; if (masks[c]) while (!((masks[c] >> shift[c]) & 1)) ++shift[c]; }
        out.rgba.resize(size_t(width) * height * 4);
        for (size_t i = 0; i < size_t(width) * height; ++i) {
            uint32_t px = u32(dataOff + i * 4);
            for (int c = 0; c < 4; ++c) out.rgba[i * 4 + c] = masks[c] ? uint8_t((px & masks[c]) >> shift[c]) : 255;
        }
        size_t s = path.find_last_of("/\\");
        out.name = (s == std::string::npos) ? path : path.substr(s + 1);
        std::printf("[dds] %s: %dx%d RGBA8\n", path.c_str(), out.width, out.height);
        return out;
    } else if (std::memcmp(fourcc, "DXT1", 4) == 0) bc = 1;
      else if (std::memcmp(fourcc, "DXT5", 4) == 0) bc = 3;
      else { std::printf("[dds] %s: unsupported fourCC '%.4s'\n", path.c_str(), fourcc); return out; }

    const int blockBytes = (bc == 1) ? BCDEC_BC1_BLOCK_SIZE : BCDEC_BC7_BLOCK_SIZE; // BC3==BC7==16
    out.width = int(width); out.height = int(height);
    out.rgba.assign(size_t(width) * height * 4, 0);
    const int bx = (int(width) + 3) / 4, by = (int(height) + 3) / 4;
    const int pitch = int(width) * 4;
    size_t off = dataOff;
    for (int yb = 0; yb < by; ++yb)
    for (int xb = 0; xb < bx; ++xb, off += size_t(blockBytes)) {
        if (off + blockBytes > b.size()) { yb = by; break; }
        uint8_t* dst = &out.rgba[(size_t(yb) * 4 * width + size_t(xb) * 4) * 4];
        switch (bc) {
            case 1: bcdec_bc1(&b[off], dst, pitch); break;
            case 3: bcdec_bc3(&b[off], dst, pitch); break;
            case 7: bcdec_bc7(&b[off], dst, pitch); break;
        }
    }
    size_t s = path.find_last_of("/\\");
    out.name = (s == std::string::npos) ? path : path.substr(s + 1);
    std::printf("[dds] %s: %dx%d BC%d\n", path.c_str(), out.width, out.height, bc);
    return out;
}

// ---- GIMI / 3DMigoto frame-dump --------------------------------------------
namespace {
    std::string trimv(std::string s) {
        size_t a = s.find_first_not_of(" \t\r\n");
        size_t b = s.find_last_not_of(" \t\r\n");
        if (a == std::string::npos) return "";
        s = s.substr(a, b - a + 1);
        if (size_t c = s.find(';'); c != std::string::npos) s = s.substr(0, c);  // strip inline comment
        b = s.find_last_not_of(" \t\r\n");
        return (b == std::string::npos) ? "" : s.substr(0, b + 1);
    }
    std::string fixPath(std::string p) {            // ".\00\X" -> "00/X"
        for (char& c : p) if (c == '\\') c = '/';
        if (p.rfind("./", 0) == 0) p = p.substr(2);
        return p;
    }
}

// GIMI mod layout (GI-Model-Importer, genshin_3dmigoto_generate.py):
//   <Name>Position.buf  stride 40: POSITION f32x3, NORMAL f32x3, TANGENT f32x4
//   <Name>Blend.buf     stride 32: BLENDWEIGHT f32x4, BLENDINDICES s32x4 (needs the game skeleton)
//   <Name>Texcoord.buf  stride 20 or 12: COLOR unorm8x4, TEXCOORD f32x2 [, TEXCOORD1 f32x2]
//   <Name><Part>IB      R32_UINT (R16_UINT accepted), indices into that component's buffers
// One ini may hold several components, each with its own buffers. Resource names tie
// them together: Resource<Name>Position / Resource<Name>Texcoord / Resource<Name><Part>IB.
ImportedModel loadGimi(const std::string& iniPath) {
    ImportedModel model;
    std::ifstream f(std::filesystem::u8path(iniPath));
    if (!f) { std::printf("[gimi] cannot open %s\n", iniPath.c_str()); return model; }
    std::string baseDir = iniPath.substr(0, iniPath.find_last_of("/\\") + 1);

    struct Res  { std::string filename, format; int stride = 0; };
    // Ranges come from drawindexed = count, first, base; none means the whole IB.
    struct Range { size_t count = 0, first = 0; long long base = 0; };
    struct Part { std::string ib; std::map<int, std::string> textures; std::vector<Range> ranges; bool whole = false; };
    std::map<std::string, Res> res;
    std::vector<Part> parts;
    std::set<std::string> vertexBuffers;                    // vbN resources bound in taken branches

    // Merged mods (genshin_merge_mods) keep several variants behind $swapvar and the like:
    //   if $swapvar == 0  ib = ...Head.0 ...  else if $swapvar == 1  ib = ...Head.1 ...  endif
    // Conditions are evaluated with the [Constants] start values, so one variant is
    // read consistently; assignments in branches not taken are ignored.
    std::map<std::string, double> vars;
    auto value = [&](std::string token) -> double {
        token = trimv(token);
        if (!token.empty() && token[0] == '$') { auto it = vars.find(token); return it == vars.end() ? 0 : it->second; }
        return std::atof(token.c_str());
    };
    std::function<bool(std::string)> truth = [&](std::string c) -> bool {
        c = trimv(c);
        if (auto o = c.find("||"); o != std::string::npos) return truth(c.substr(0, o)) || truth(c.substr(o + 2));
        if (auto a = c.find("&&"); a != std::string::npos) return truth(c.substr(0, a)) && truth(c.substr(a + 2));
        for (const char* op : {"==", "!=", ">=", "<=", ">", "<"}) {
            auto at = c.find(op);
            if (at == std::string::npos) continue;
            double l = value(c.substr(0, at)), r = value(c.substr(at + std::strlen(op)));
            std::string o = op;
            return o == "==" ? l == r : o == "!=" ? l != r : o == ">=" ? l >= r : o == "<=" ? l <= r : o == ">" ? l > r : l < r;
        }
        return value(c) != 0;
    };
    struct Branch { bool parentActive, taken, active; };
    std::vector<Branch> branches;
    auto active = [&] { return branches.empty() || branches.back().active; };

    std::string line, section;
    Part cur; bool curHasIb = false;
    auto flush = [&]{ if (curHasIb && !cur.ib.empty()) parts.push_back(cur); cur = Part{}; curHasIb = false; branches.clear(); };
    auto lower = [](std::string x) { for (auto& ch : x) ch = char(std::tolower((unsigned char)ch)); return x; };

    while (std::getline(f, line)) {
        std::string t = trimv(line);
        if (t.empty()) continue;
        if (t[0] == '[') { flush(); section = t.substr(1, t.find(']') - 1); continue; }
        std::string head = lower(t.substr(0, t.find_first_of(" \t")));
        if (head == "if") { bool parent = active(); bool ok = parent && truth(t.substr(2)); branches.push_back({parent, ok, ok}); continue; }
        if (head == "else" || head == "elif") {
            if (branches.empty()) continue;
            auto& b = branches.back();
            std::string rest = trimv(t.substr(head.size()));
            bool conditional = head == "elif" || lower(rest.substr(0, 2)) == "if";
            if (conditional && head == "else") rest = trimv(rest.substr(2));
            bool ok = b.parentActive && !b.taken && (!conditional || truth(rest));
            b.active = ok; b.taken = b.taken || ok;
            continue;
        }
        if (head == "endif") { if (!branches.empty()) branches.pop_back(); continue; }
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trimv(t.substr(0, eq)), val = trimv(t.substr(eq + 1));
        if (lower(section) == "constants") {
            // global persist $swapvar = 0  /  $x = 1
            auto dollar = key.find('$');
            if (dollar != std::string::npos) vars[trimv(key.substr(dollar))] = std::atof(val.c_str());
            continue;
        }
        bool isRes = section.rfind("Resource", 0) == 0;
        if (isRes) {
            if      (key == "filename") res[section].filename = fixPath(val);
            else if (key == "stride")   res[section].stride   = std::atoi(val.c_str());
            else if (key == "format")   res[section].format   = val;
            continue;
        }
        if (!active()) continue;
        if      (key == "ib")    { cur.ib = val; curHasIb = (val != "null"); }
        else if (key.rfind("ps-t", 0) == 0 && key.size() > 4 && std::isdigit((unsigned char)key[4])) cur.textures[std::atoi(key.c_str() + 4)] = val;
        else if (key.size() == 3 && key.rfind("vb", 0) == 0 && std::isdigit((unsigned char)key[2])) vertexBuffers.insert(val);
        else if (key == "drawindexed") {
            // Mods often leave parts of the original IB undrawn; only drawn ranges count.
            Range r; char comma = 0;
            std::istringstream in(val);
            if (in >> r.count >> comma >> r.first && comma == ',') {
                if (in >> comma >> r.base) {}
                cur.ranges.push_back(r);
            } else cur.whole = true;                              // e.g. drawindexed = auto
        }
    }
    flush();
    if (!vars.empty()) {
        std::printf("[gimi] %s: variant", iniPath.c_str());
        for (auto& [k, v] : vars) std::printf(" %s=%g", k.c_str(), v);
        std::printf("\n");
    }
    // Colour and lightmap by slot, as the game binds them (Genshin character shader):
    // ps-t0 normal map, ps-t1 colour, ps-t2 lightmap. Resource and file names are not
    // trusted: merged mods often keep labels that are off by one slot (a flat normal map
    // named "Diffuse", the colour atlas named "LightMap"). A part with a single slot
    // uses it as colour.
    auto pickTextures = [&](const Part& part, std::string& diffuse, std::string& lightmap) {
        auto slot = [&](int n) { auto it = part.textures.find(n); return it != part.textures.end() && res.count(it->second) ? it->second : std::string{}; };
        diffuse = slot(1);
        if (diffuse.empty()) diffuse = slot(0);
        lightmap = slot(2);
    };

    auto readAll = [&](const std::string& fn) {
        std::ifstream g(std::filesystem::u8path(baseDir + fn), std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
    };
    auto f32 = [](const std::vector<uint8_t>& v, size_t o){ float x; std::memcpy(&x, &v[o], 4); return x; };
    auto ends = [](const std::string& s, const char* tail) {
        std::string t = tail; return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
    };

    // Components: every stride-40 Position buffer, with the Texcoord of the same name.
    // A variant suffix (".0", ".1") is kept aside so the Texcoord of the same variant is used;
    // when the ini binds vertex buffers, only those bound in taken branches count.
    struct Component { std::string name, position, texcoord, suffix; uint32_t base = 0; size_t count = 0; };
    std::vector<Component> components;
    auto variant = [](const std::string& name) {
        auto dot = name.find_last_of('.');
        if (dot == std::string::npos || dot + 1 >= name.size()) return std::string{};
        for (size_t i = dot + 1; i < name.size(); ++i) if (!std::isdigit((unsigned char)name[i])) return std::string{};
        return name.substr(dot);
    };
    auto bound = [&](const std::string& name) { return vertexBuffers.empty() || vertexBuffers.count(name) > 0; };
    for (auto& [name, r] : res) {
        auto suffix = variant(name); auto base = name.substr(0, name.size() - suffix.size());
        if (r.stride == 40 && ends(base, "Position") && bound(name))
            components.push_back({base.substr(0, base.size() - 8), name, {}, suffix});
    }
    if (components.empty())          // Unconventional names: the first bound stride-40 buffer.
        for (auto& [name, r] : res)
            if (r.stride == 40 && bound(name)) { components.push_back({{}, name, {}, variant(name)}); break; }
    if (components.empty()) { std::printf("[gimi] %s: no stride-40 position buffer\n", iniPath.c_str()); return model; }

    for (auto& c : components) {
        std::vector<uint8_t> pb = readAll(res[c.position].filename);
        c.count = pb.size() / 40;
        if (!c.count) continue;
        // Texcoord: same-named resource, else any 12/20-stride buffer with as many vertices.
        std::vector<uint8_t> tb; int ts = 0;
        auto tryTex = [&](const std::string& name) {
            auto& r = res[name]; if (r.stride != 12 && r.stride != 20) return false;
            auto data = readAll(r.filename); if (data.size() / size_t(r.stride) != c.count) return false;
            tb = std::move(data); ts = r.stride; c.texcoord = name; return true;
        };
        if (!(res.count(c.name + "Texcoord" + c.suffix) && tryTex(c.name + "Texcoord" + c.suffix)))
            for (auto& [name, r] : res) if (name != c.position && bound(name) && variant(name) == c.suffix && tryTex(name)) break;
        c.base = uint32_t(model.mesh.vertices.size());
        model.mesh.vertices.resize(c.base + c.count);
        for (size_t i = 0; i < c.count; ++i) {
            Vertex& v = model.mesh.vertices[c.base + i];
            v.position = { f32(pb, i*40 + 0), f32(pb, i*40 + 4), f32(pb, i*40 + 8) };   // Y-up already
            Vec3 nrm   = { f32(pb, i*40 + 12), f32(pb, i*40 + 16), f32(pb, i*40 + 20) };
            v.normal   = { -nrm.x, -nrm.y, -nrm.z };                                     // RME inward convention
            v.uv       = ts ? Vec2{ f32(tb, i*ts + 4), f32(tb, i*ts + 8) } : Vec2{0, 0};
            v.color    = {1, 1, 1, 1};
        }
    }
    if (model.mesh.vertices.empty()) { std::printf("[gimi] %s: empty position buffer\n", iniPath.c_str()); return model; }

    // One surface per drawn part; its IB indexes the shared vertices of its component.
    for (const auto& part : parts) {
        std::string diffuse, lightmap;
        pickTextures(part, diffuse, lightmap);
        auto itIb = res.find(part.ib); auto itTex = res.find(diffuse);
        auto itLm = res.find(lightmap);
        if (itIb == res.end()) continue;
        const Component* owner = &components.front();
        for (auto& c : components)
            if (!c.name.empty() && part.ib.rfind(c.name, 0) == 0 && variant(part.ib) == c.suffix && c.name.size() >= owner->name.size()) owner = &c;
        std::vector<uint8_t> ib = readAll(itIb->second.filename);
        bool narrow = itIb->second.format.find("R16") != std::string::npos;
        size_t width = narrow ? 2 : 4, tris = ib.size() / (width * 3);
        if (tris == 0) continue;
        auto index = [&](size_t k) {
            uint32_t x = 0;
            if (narrow) { uint16_t s; std::memcpy(&s, &ib[k * 2], 2); x = s; } else std::memcpy(&x, &ib[k * 4], 4);
            return x;
        };
        uint32_t first = uint32_t(model.mesh.triangles.size()) * 3;
        auto ranges = part.ranges;
        if (ranges.empty() || part.whole) ranges = {{tris * 3, 0, 0}};
        for (auto& range : ranges)
            for (size_t k = range.first / 3; k < std::min(tris, (range.first + range.count) / 3); ++k) {
                long long a = index(k*3) + range.base, b = index(k*3 + 1) + range.base, c = index(k*3 + 2) + range.base;
                auto ok = [&](long long x) { return x >= 0 && size_t(x) < owner->count; };
                if (ok(a) && ok(b) && ok(c))
                    model.mesh.triangles.push_back({ owner->base + uint32_t(a), owner->base + uint32_t(b), owner->base + uint32_t(c), 0 });
            }
        std::string tex = (itTex != res.end()) ? itTex->second.filename : std::string();
        std::string lm  = (itLm  != res.end()) ? itLm->second.filename  : std::string();
        uint32_t count = uint32_t(model.mesh.triangles.size()) * 3 - first;
        if (count) model.surfaces.push_back({ first, count, tex, Color{1,1,1,1}, lm });
    }
    std::printf("[gimi] %s: %zu verts, %zu tris, %zu surfaces, %zu components\n",
                iniPath.c_str(), model.mesh.vertices.size(), model.mesh.triangles.size(), model.surfaces.size(), components.size());
    return model;
}

// The ini that loads a .buf / .ib: same folder or up to two levels above (mods often keep
// buffers in subfolders such as .\00\).
std::string findGimiIni(const std::string& bufferPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto target = fs::weakly_canonical(fs::u8path(bufferPath), ec);
    auto folder = target.parent_path();
    for (int up = 0; up < 3 && !folder.empty(); ++up, folder = folder.parent_path()) {
        std::vector<fs::path> inis;
        for (auto& entry : fs::directory_iterator(folder, ec)) {
            auto u = entry.path().extension().u8string();
            std::string e(u.begin(), u.end());
            for (auto& ch : e) ch = char(std::tolower((unsigned char)ch));
            if (e == ".ini" && entry.is_regular_file(ec)) inis.push_back(entry.path());
        }
        std::sort(inis.begin(), inis.end());
        for (auto& ini : inis) {
            std::ifstream f(ini);
            std::string line;
            while (std::getline(f, line)) {
                auto t = trimv(line);
                auto eq = t.find('=');
                if (eq == std::string::npos || trimv(t.substr(0, eq)) != "filename") continue;
                auto ref = fs::weakly_canonical(ini.parent_path() / fs::u8path(fixPath(trimv(t.substr(eq + 1)))), ec);
                if (!ec && fs::equivalent(ref, target, ec)) {
                    auto u = ini.u8string();
                    return std::string(u.begin(), u.end());
                }
            }
        }
        if (folder == folder.root_path()) break;
    }
    return {};
}

} // namespace rme
