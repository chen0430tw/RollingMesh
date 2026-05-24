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
        RW_STRUCT = 0x01, RW_GEOMETRY = 0x0F, RW_CLUMP = 0x10, RW_GEOMETRYLIST = 0x1A,
    };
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

    Chunk glist;
    if (!findChild(r, RW_GEOMETRYLIST, clumpEnd, glist)) { std::printf("[dff] no GeometryList\n"); return mesh; }
    std::streampos glistEnd = r.f.tellg() + std::streamoff(glist.size);

    Chunk gstruct;                                  // GeometryList: Struct { u32 numGeometries }
    if (!findChild(r, RW_STRUCT, glistEnd, gstruct)) return mesh;
    r.u32();                                        // numGeometries (we take the first)

    Chunk geom;
    if (!findChild(r, RW_GEOMETRY, glistEnd, geom)) { std::printf("[dff] no Geometry\n"); return mesh; }
    std::streampos geomEnd = r.f.tellg() + std::streamoff(geom.size);

    Chunk gs;
    if (!findChild(r, RW_STRUCT, geomEnd, gs)) return mesh;
    uint32_t ver = rwVersion(geom.lib);

    uint32_t flags = r.u32();
    uint32_t numTris = r.u32();
    uint32_t numVerts = r.u32();
    r.u32();                                        // numMorphTargets
    if (ver < 0x34000) { r.f32(); r.f32(); r.f32(); } // pre-3.4 surface props (amb/spec/diff)

    const bool prelit   = (flags & 0x08) != 0;
    const bool textured = (flags & 0x04) != 0 || (flags & 0x80) != 0;
    const bool isNative = (flags & 0x01000000u) != 0;
    if (isNative) { std::printf("[dff] native (platform) geometry not supported yet: %s\n", path.c_str()); return mesh; }

    if (prelit)   r.skip(std::streamoff(numVerts) * 4);              // vertex colors (RGBA8)
    if (textured) r.skip(std::streamoff(numVerts) * 2 * 4);          // 1 UV set (2 floats)

    std::vector<uint32_t> tri; tri.reserve(numTris * 3);
    for (uint32_t i = 0; i < numTris; ++i) {
        uint16_t v1 = r.u16(); uint16_t v0 = r.u16(); r.u16(); uint16_t v2 = r.u16(); // (v1,v0,matId,v2)
        tri.push_back(v0); tri.push_back(v1); tri.push_back(v2);
    }

    r.f32(); r.f32(); r.f32(); r.f32();             // morph target: bounding sphere
    uint32_t hasVerts = r.u32();
    uint32_t hasNorms = r.u32();

    mesh.vertices.resize(numVerts);
    if (hasVerts)
        for (uint32_t i = 0; i < numVerts; ++i) { mesh.vertices[i].position = { r.f32(), r.f32(), r.f32() }; }
    if (hasNorms)
        for (uint32_t i = 0; i < numVerts; ++i) {
            Vec3 n{ r.f32(), r.f32(), r.f32() };
            mesh.vertices[i].normal = n * -1.0f;    // RW outward -> RME inward
        }
    for (auto& v : mesh.vertices) v.color = {0.8f, 0.8f, 0.85f, 1.0f};
    for (size_t i = 0; i + 3 <= tri.size(); i += 3)
        mesh.triangles.push_back({ tri[i], tri[i+1], tri[i+2], 0 });

    std::printf("[dff] %s: %u verts, %u tris (RW ver 0x%05x)%s\n",
                path.c_str(), numVerts, numTris, ver, hasNorms ? "" : " [no normals]");
    return mesh;
}

// ---- RenderWare COL (planned) ---------------------------------------------
std::vector<AABB> loadCol(const std::string& path) {
    std::printf("[col] %s: COL parsing not implemented yet (provide a sample .col to enable)\n", path.c_str());
    return {};
}

} // namespace rme
