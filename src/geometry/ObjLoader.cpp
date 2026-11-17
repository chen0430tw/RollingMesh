#include <filesystem>
#include "rme/geometry/ObjLoader.hpp"
#include <fstream>
#include <sstream>
#include <vector>
#include <map>
#include <cstdint>
#include <cmath>

namespace rme {

namespace {
// Parse one face-corner token "v", "v/vt", "v//vn", or "v/vt/vn" (1-based,
// negative = relative). Returns 0-based indices; vt/vn = -1 if absent.
struct Corner { int v = -1, vt = -1, vn = -1; };

int resolveIndex(int raw, int count) {
    if (raw > 0) return raw - 1;        // 1-based
    if (raw < 0) return count + raw;    // negative = from end
    return -1;
}

Corner parseCorner(const std::string& tok, int nv, int nt, int nn) {
    Corner c;
    int field = 0; std::string cur;
    auto flush = [&](){
        if (!cur.empty()) {
            int val = std::atoi(cur.c_str());
            if (field == 0) c.v  = resolveIndex(val, nv);
            else if (field == 1) c.vt = resolveIndex(val, nt);
            else if (field == 2) c.vn = resolveIndex(val, nn);
        }
        cur.clear();
    };
    for (char ch : tok) {
        if (ch == '/') { flush(); ++field; }
        else cur += ch;
    }
    flush();
    return c;
}
} // namespace

Mesh loadObj(const std::string& path) {
    Mesh mesh;
    std::ifstream f(std::filesystem::u8path(path));
    if (!f) return mesh;

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> texcoords;

    // Dedup unique (v,vt,vn) corners into mesh vertices.
    std::map<std::tuple<int,int,int>, uint32_t> vmap;

    auto getVertex = [&](const Corner& c) -> uint32_t {
        std::tuple<int,int,int> key{c.v, c.vt, c.vn};
        auto it = vmap.find(key);
        if (it != vmap.end()) return it->second;
        Vertex vert{};
        if (c.v >= 0 && c.v < int(positions.size())) vert.position = positions[size_t(c.v)];
        if (c.vn >= 0 && c.vn < int(normals.size()))
            vert.normal = normalize(normals[size_t(c.vn)]) * -1.0f;   // outward -> inward (RME)
        if (c.vt >= 0 && c.vt < int(texcoords.size())) vert.uv = texcoords[size_t(c.vt)];
        vert.color = {0.72f, 0.78f, 0.88f, 1.0f};
        uint32_t idx = uint32_t(mesh.vertices.size());
        mesh.vertices.push_back(vert);
        vmap[key] = idx;
        return idx;
    };

    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string tag; ss >> tag;
        if (tag == "v") {
            Vec3 p; ss >> p.x >> p.y >> p.z; positions.push_back(p);
        } else if (tag == "vn") {
            Vec3 n; ss >> n.x >> n.y >> n.z; normals.push_back(n);
        } else if (tag == "vt") {
            Vec2 uv; ss >> uv.x >> uv.y; texcoords.push_back(uv);
        } else if (tag == "f") {
            std::vector<Corner> corners;
            std::string tok;
            while (ss >> tok)
                corners.push_back(parseCorner(tok, int(positions.size()), int(texcoords.size()), int(normals.size())));
            if (corners.size() < 3) continue;
            // Fan-triangulate.
            for (size_t i = 1; i + 1 < corners.size(); ++i) {
                uint32_t a = getVertex(corners[0]);
                uint32_t b = getVertex(corners[i]);
                uint32_t cc = getVertex(corners[i+1]);
                // If any corner lacked a normal, compute a flat face normal (inward).
                if (corners[0].vn < 0 || corners[i].vn < 0 || corners[i+1].vn < 0) {
                    Vec3 p0 = mesh.vertices[a].position, p1 = mesh.vertices[b].position, p2 = mesh.vertices[cc].position;
                    Vec3 nIn = normalize(cross(p1 - p0, p2 - p0)) * -1.0f;
                    mesh.vertices[a].normal = nIn; mesh.vertices[b].normal = nIn; mesh.vertices[cc].normal = nIn;
                }
                mesh.triangles.push_back({a, b, cc, 0});
            }
        }
    }
    return mesh;
}

bool writeObj(const std::string& path, const Mesh& mesh) {
    std::ofstream f(path);
    if (!f) return false;
    f << "# RollingMesh Engine OBJ export\n";
    for (const auto& v : mesh.vertices)
        f << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
    for (const auto& v : mesh.vertices) {
        Vec3 nOut = v.normal * -1.0f;   // RME stores inward; export outward
        f << "vn " << nOut.x << ' ' << nOut.y << ' ' << nOut.z << '\n';
    }
    for (const auto& t : mesh.triangles)
        f << "f " << (t.a+1) << "//" << (t.a+1) << ' '
                  << (t.b+1) << "//" << (t.b+1) << ' '
                  << (t.c+1) << "//" << (t.c+1) << '\n';
    return true;
}

} // namespace rme
