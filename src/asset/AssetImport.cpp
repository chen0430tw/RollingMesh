#include "rme/asset/AssetImport.hpp"
#include "rme/geometry/ObjLoader.hpp"
#include <fstream>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cctype>

namespace rme {

static std::string extLower(const std::string& path) {
    auto dot = path.find_last_of('.');
    std::string e = (dot == std::string::npos) ? "" : path.substr(dot + 1);
    for (char& c : e) c = char(std::tolower((unsigned char)c));
    return e;
}

Mesh loadModelAsset(const std::string& path) {
    std::string e = extLower(path);
    if (e == "obj") return loadObj(path);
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
        RW_STRUCT = 0x01, RW_FRAMELIST = 0x0E, RW_GEOMETRY = 0x0F,
        RW_CLUMP = 0x10, RW_ATOMIC = 0x14, RW_GEOMETRYLIST = 0x1A,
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
        explicit Reader(const std::string& p) : f(p, std::ios::binary) {}
        bool ok() const { return bool(f); }
        uint32_t u32() { uint32_t v = 0; f.read(reinterpret_cast<char*>(&v), 4); return v; }
        uint16_t u16() { uint16_t v = 0; f.read(reinterpret_cast<char*>(&v), 2); return v; }
        float    f32() { float v = 0;    f.read(reinterpret_cast<char*>(&v), 4); return v; }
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
}

Mesh loadDff(const std::string& path) {
    Mesh mesh;
    Reader r(path);
    if (!r.ok()) { std::printf("[dff] cannot open %s\n", path.c_str()); return mesh; }

    Chunk clump = readHeader(r);
    if (clump.type != RW_CLUMP) { std::printf("[dff] not a Clump (%s)\n", path.c_str()); return mesh; }
    std::streampos clumpEnd = r.f.tellg() + std::streamoff(clump.size);

    // --- 1. Frame List: per-frame world transforms (RW Z-up) ---
    std::vector<Frame> world;
    {
        Chunk fl;
        if (findChild(r, RW_FRAMELIST, clumpEnd, fl)) {
            std::streampos flEnd = r.f.tellg() + std::streamoff(fl.size);
            Chunk fs;
            if (findChild(r, RW_STRUCT, flEnd, fs)) {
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
            }
            r.f.seekg(flEnd);
        }
    }

    // --- 2. Geometry List: collect each geometry in its local (Z-up) space ---
    struct Geo { std::vector<Vec3> pos, nrm; std::vector<uint32_t> idx; };
    std::vector<Geo> geos;
    uint32_t rwVer = 0;
    {
        Chunk gl;
        if (!findChild(r, RW_GEOMETRYLIST, clumpEnd, gl)) { std::printf("[dff] no GeometryList\n"); return mesh; }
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
            const bool prelit = (flags & 0x08), textured = (flags & 0x04) || (flags & 0x80);
            if (flags & 0x01000000u) { r.f.seekg(geomEnd); geos.push_back({}); continue; }   // native
            if (prelit)   r.skip(std::streamoff(numVerts) * 4);
            if (textured) r.skip(std::streamoff(numVerts) * 2 * 4);
            Geo g; g.idx.reserve(numTris * 3);
            for (uint32_t i = 0; i < numTris; ++i) {
                uint16_t v1 = r.u16(); uint16_t v0 = r.u16(); r.u16(); uint16_t v2 = r.u16();
                g.idx.push_back(v0); g.idx.push_back(v1); g.idx.push_back(v2);
            }
            r.f32(); r.f32(); r.f32(); r.f32();
            uint32_t hasV = r.u32(), hasN = r.u32();
            g.pos.assign(numVerts, {0,0,0}); g.nrm.assign(numVerts, {0,0,0});
            if (hasV) for (uint32_t i = 0; i < numVerts; ++i) g.pos[i] = {r.f32(), r.f32(), r.f32()};
            if (hasN) for (uint32_t i = 0; i < numVerts; ++i) g.nrm[i] = {r.f32(), r.f32(), r.f32()};
            geos.push_back(std::move(g));
            r.f.seekg(geomEnd);
        }
        r.f.seekg(glEnd);
    }

    // --- 3. Atomics: place geometry[geomIdx] at frame[frameIdx]; emit to the mesh ---
    auto emit = [&](const Geo& g, const Frame& w) {
        uint32_t base = uint32_t(mesh.vertices.size());
        for (size_t i = 0; i < g.pos.size(); ++i) {
            Vec3 p = w.apply(g.pos[i]);          // Z-up world
            Vec3 n = w.applyN(g.nrm[i]);
            Vertex v;
            v.position = { p.x, p.z, -p.y };     // -> RME Y-up
            v.normal   = { -n.x, -n.z, n.y };    // Y-up, outward -> inward
            v.color    = {0.8f, 0.8f, 0.85f, 1.0f};
            mesh.vertices.push_back(v);
        }
        for (size_t i = 0; i + 3 <= g.idx.size(); i += 3)
            mesh.triangles.push_back({ base + g.idx[i], base + g.idx[i+1], base + g.idx[i+2], 0 });
    };
    int placed = 0;
    {
        Chunk at;
        while (findChild(r, RW_ATOMIC, clumpEnd, at)) {
            std::streampos atEnd = r.f.tellg() + std::streamoff(at.size);
            Chunk as;
            if (findChild(r, RW_STRUCT, atEnd, as)) {
                uint32_t frameIdx = r.u32(), geomIdx = r.u32(); r.u32(); r.u32();
                if (geomIdx < geos.size())
                    emit(geos[geomIdx], frameIdx < world.size() ? world[frameIdx] : Frame{}), ++placed;
            }
            r.f.seekg(atEnd);
        }
    }
    if (placed == 0) { Frame id; for (const auto& g : geos) emit(g, id); }  // no atomics -> dump at origin

    std::printf("[dff] %s: %zu geometries, %d atomics, %zu verts, %zu tris (RW ver 0x%05x)\n",
                path.c_str(), geos.size(), placed, mesh.vertices.size(), mesh.triangles.size(), rwVer);
    return mesh;
}

// ---- RenderWare COL (planned) ---------------------------------------------
std::vector<AABB> loadCol(const std::string& path) {
    std::printf("[col] %s: COL parsing not implemented yet (provide a sample .col to enable)\n", path.c_str());
    return {};
}

} // namespace rme
