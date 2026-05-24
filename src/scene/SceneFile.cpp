#include "rme/scene/SceneFile.hpp"
#include "rme/asset/AssetImport.hpp"
#include <fstream>
#include <sstream>
#include <cstdio>

namespace rme {

// .rmscene grammar (one directive per line, '#' starts a comment):
//   floor <y>
//   spawn <x> <z>                                   (player start; y = floor + 1.6)
//   light <x> <y> <z>                               (optional static point light)
//   box   <cx> <cy> <cz> <hx> <hy> <hz> <r> <g> <b> [solid]
//   model <objpath> <x> <z> <fit> <r> <g> <b> [solid]
//   goal  <cx> <cz>                                 (glowing pad + win trigger)
bool loadScene(const std::string& path, Level& lv) {
    std::ifstream f(path);
    if (!f) return false;

    lv = Level{};
    lv.floorY = 0.0f;

    std::string raw;
    int lineNo = 0;
    while (std::getline(f, raw)) {
        ++lineNo;
        if (auto h = raw.find('#'); h != std::string::npos) raw.erase(h);
        std::istringstream ss(raw);
        std::string cmd;
        if (!(ss >> cmd)) continue;

        if (cmd == "floor") {
            ss >> lv.floorY;
        } else if (cmd == "spawn") {
            float x = 0, z = 0; ss >> x >> z;
            lv.spawn = { x, lv.floorY + 1.6f, z };
        } else if (cmd == "light") {
            ss >> lv.lightPos.x >> lv.lightPos.y >> lv.lightPos.z;
            lv.hasLight = true;
        } else if (cmd == "box") {
            float cx,cy,cz,hx,hy,hz,r,g,b; std::string flag;
            if (ss >> cx>>cy>>cz>>hx>>hy>>hz>>r>>g>>b) {
                ss >> flag;
                appendBox(lv.renderMesh, {cx,cy,cz}, {hx,hy,hz}, {r,g,b});
                if (flag == "solid")
                    lv.colliders.push_back({ {cx-hx,cy-hy,cz-hz}, {cx+hx,cy+hy,cz+hz} });
            } else std::printf("[scene] bad 'box' (line %d)\n", lineNo);
        } else if (cmd == "model") {
            std::string objp; float x,z,fit,r,g,b; std::string flag;
            if (ss >> objp >> x >> z >> fit >> r >> g >> b) {
                ss >> flag;
                Mesh mdl = loadModelAsset(objp);   // .obj / .dff dispatch
                if (!mdl.vertices.empty()) {
                    AABB box = appendModelOnFloor(lv.renderMesh, mdl, {x, lv.floorY, z}, fit, {r,g,b});
                    if (flag == "solid") lv.colliders.push_back(box);
                } else std::printf("[scene] model '%s' missing/empty (line %d)\n", objp.c_str(), lineNo);
            } else std::printf("[scene] bad 'model' (line %d)\n", lineNo);
        } else if (cmd == "prop") {
            // prop <dff> <txd> <x> <z> <fit> <metallic> <roughness> [solid]
            Level::PropPlacement pp; float x = 0, z = 0; std::string flag;
            if (ss >> pp.dff >> pp.txd >> x >> z >> pp.fit >> pp.metallic >> pp.roughness) {
                ss >> flag; pp.pos = { x, lv.floorY, z }; pp.solid = (flag == "solid");
                lv.props.push_back(pp);
            } else std::printf("[scene] bad 'prop' (line %d)\n", lineNo);
        } else if (cmd == "gimi") {
            // gimi <ini> <x> <z> <fit> <yaw_deg> [solid]   (Genshin/3DMigoto dump, cel-shaded)
            Level::PropPlacement pp; float x = 0, z = 0, yawDeg = 0; std::string flag;
            if (ss >> pp.dff >> x >> z >> pp.fit >> yawDeg) {
                ss >> flag;
                pp.gimi = true; pp.txd = "";
                pp.pos = { x, lv.floorY, z }; pp.solid = (flag == "solid");
                pp.yaw = yawDeg * 3.14159265f / 180.0f;
                pp.roughness = 0.85f;
                lv.props.push_back(pp);
            } else std::printf("[scene] bad 'gimi' (line %d)\n", lineNo);
        } else if (cmd == "goal") {
            float cx = 0, cz = 0; ss >> cx >> cz;
            Vec3 padC{ cx, lv.floorY + 0.04f, cz };
            appendBox(lv.renderMesh, padC, {1.2f, 0.04f, 1.2f}, {0.20f, 0.95f, 0.40f});
            lv.goal = { {cx-1.2f, lv.floorY, cz-1.2f}, {cx+1.2f, lv.floorY+2.4f, cz+1.2f} };
            lv.goalCenter = { cx, lv.floorY + 1.2f, cz };
        } else {
            std::printf("[scene] unknown directive '%s' (line %d)\n", cmd.c_str(), lineNo);
        }
    }
    return true;
}

} // namespace rme
