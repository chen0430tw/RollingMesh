// v0.7 Scene Graph demo: build a small scene out of entities (loaded OBJ +
// procedural meshes) at different transforms, flatten to one world-space mesh,
// and render the whole scene with shared depth from the baseline camera.

#include "rme/scene/Scene.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/geometry/ObjLoader.hpp"
#include "rme/debug/DebugRasterizer.hpp"
#include "rme/debug/BitmapFont.hpp"
#include "rme/math/Camera.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace rme;

int main() {
    std::filesystem::create_directories("out");

    // A hand-authored pyramid asset (so the scene mixes loaded + procedural).
    {
        std::ofstream p("out/pyramid.obj");
        p << "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 1.6 0\n"
             "vn 0 -1 0\nvn 0 0.4 -0.9\nvn 0.9 0.4 0\nvn 0 0.4 0.9\nvn -0.9 0.4 0\n"
             "f 1//1 3//1 2//1\nf 1//1 4//1 3//1\n"
             "f 1//2 2//2 5//2\nf 2//3 3//3 5//3\nf 3//4 4//4 5//4\nf 4//5 1//5 5//5\n";
    }

    Scene scene;
    MeshHandle hCube  = scene.addMesh(makeCubeMesh());
    MeshHandle hCore  = scene.addMesh(makeFacetedCoreMesh(10, 22));
    MeshHandle hPyr   = scene.addMesh(loadObj("out/pyramid.obj"));

    // Place several entities — a little "world".
    scene.addEntity({ {{ 0.0f, 0.0f,  0.0f}, {0,0,0},        {0.8f,0.8f,0.8f}}, hCube, 1, "center_cube" });
    scene.addEntity({ {{-2.6f, 0.2f,  0.4f}, {0,0.6f,0},     {0.9f,0.9f,0.9f}}, hPyr,  1, "left_pyramid" });
    scene.addEntity({ {{ 2.6f, 0.0f, -0.3f}, {0,0,0},        {1.0f,1.0f,1.0f}}, hCore, 1, "right_core" });
    scene.addEntity({ {{ 0.4f, 0.0f, -2.4f}, {0.3f,0.3f,0},  {0.55f,0.55f,0.55f}}, hCube, 1, "back_cube" });

    Mesh world = scene.flattenToWorld();
    std::printf("scene: %zu meshes, %zu entities -> world mesh %zu verts / %zu tris\n",
                scene.meshCount(), scene.entities().size(),
                world.vertices.size(), world.triangles.size());

    // Render the whole scene (shared z-buffer => correct occlusion between objects).
    constexpr int W = 900, H = 600;
    DebugRasterizer raster(W, H);
    Camera cam({5.0f, 3.5f, 7.0f}, {0, 0, 0}, {0, 1, 0},
               55.0f * 3.14159265f / 180.0f, float(W) / float(H), 0.1f, 100.0f);
    Image img = raster.renderMesh(world, DebugPass::Smooth, cam);

    img.fillRect(0, 0, W, 3, {0.28f, 0.62f, 0.78f, 1});
    drawText(img, 12, 12, "RME v0.7 Scene Graph - 4 entities (cube/pyramid/core), shared-depth scene render",
             {0.94f, 0.96f, 0.99f, 1}, 1);
    img.writePPM("out/rme_scene_demo.ppm");
    std::printf("wrote out/rme_scene_demo.ppm\n");

    bool ok = scene.entities().size() == 4 && world.triangles.size() > 0;
    std::printf("%s\n", ok ? "[OK] scene graph works" : "[FAIL]");
    return ok ? 0 : 1;
}
