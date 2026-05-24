// v0.6 asset pipeline demo: prove RME can import real OBJ models (not just
// procedural cubes). Round-trips an exported procedural mesh AND loads a
// hand-written pyramid OBJ, then renders both with the CPU DebugRasterizer +
// the shared LookAt camera, into a contact sheet.

#include "rme/geometry/ObjLoader.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/debug/DebugRasterizer.hpp"
#include "rme/debug/BitmapFont.hpp"
#include "rme/math/Camera.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace rme;

int main() {
    std::filesystem::create_directories("out");

    // 1. Export a procedural mesh to OBJ, then load it back (round-trip).
    Mesh core = makeFacetedCoreMesh(10, 22);
    writeObj("out/core_export.obj", core);
    Mesh coreLoaded = loadObj("out/core_export.obj");
    std::printf("round-trip: core %zu verts/%zu tris -> OBJ -> %zu verts/%zu tris\n",
                core.vertices.size(), core.triangles.size(),
                coreLoaded.vertices.size(), coreLoaded.triangles.size());

    // 2. Hand-written pyramid OBJ (a "real" external asset format, with normals).
    {
        std::ofstream p("out/pyramid.obj");
        p << "# hand-authored pyramid\n"
             "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 1.6 0\n"
             "vn 0 -1 0\nvn 0 0.4 -0.9\nvn 0.9 0.4 0\nvn 0 0.4 0.9\nvn -0.9 0.4 0\n"
             "f 1//1 3//1 2//1\nf 1//1 4//1 3//1\n"          // base
             "f 1//2 2//2 5//2\nf 2//3 3//3 5//3\n"          // sides
             "f 3//4 4//4 5//4\nf 4//5 1//5 5//5\n";
    }
    Mesh pyramid = loadObj("out/pyramid.obj");
    std::printf("pyramid OBJ -> %zu verts / %zu tris\n",
                pyramid.vertices.size(), pyramid.triangles.size());

    // 3. Render both with the shared baseline camera into a contact sheet.
    constexpr int TILE_W = 380, TILE_H = 300;
    DebugRasterizer raster(TILE_W, TILE_H);
    Camera cam({3.0f, 2.25f, 3.5f}, {0,0,0}, {0,1,0}, 60.0f*3.14159265f/180.0f,
               float(TILE_W)/float(TILE_H), 0.1f, 100.0f);

    Image coreImg = raster.renderMesh(coreLoaded, DebugPass::Smooth, cam);
    Image pyrImg  = raster.renderMesh(pyramid,    DebugPass::Smooth, cam);

    constexpr int CS_W = TILE_W*2 + 48, CS_H = TILE_H + 80;
    Image sheet(CS_W, CS_H, {0.07f,0.08f,0.11f,1});
    sheet.fillRect(8, 8, CS_W-16, 3, {0.28f,0.62f,0.78f,1});
    drawText(sheet, 16, 20, "RME v0.6 Asset Pipeline - OBJ import (real models, not procedural)", {0.94f,0.96f,0.99f,1}, 1);
    sheet.blit(coreImg, 16, 56);  sheet.drawRect(15,55,TILE_W+2,TILE_H+2,{0.30f,0.36f,0.46f,1});
    sheet.blit(pyrImg,  16+TILE_W+16, 56); sheet.drawRect(15+TILE_W+16,55,TILE_W+2,TILE_H+2,{0.30f,0.36f,0.46f,1});
    drawText(sheet, 22, 56+TILE_H-14, "core_export.obj (round-trip)", {0.94f,0.96f,0.99f,1}, 1);
    drawText(sheet, 22+TILE_W+16, 56+TILE_H-14, "pyramid.obj (hand-authored)", {0.94f,0.96f,0.99f,1}, 1);
    sheet.writePPM("out/rme_obj_asset_demo.ppm");
    std::printf("wrote out/rme_obj_asset_demo.ppm\n");

    bool ok = coreLoaded.triangles.size() > 0 && pyramid.triangles.size() == 6;
    std::printf("%s\n", ok ? "[OK] OBJ asset pipeline works" : "[FAIL]");
    return ok ? 0 : 1;
}
