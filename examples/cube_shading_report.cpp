#include "rme/debug/DebugRasterizer.hpp"
#include "rme/debug/BitmapFont.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/math/Camera.hpp"
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace rme;

namespace {

struct ReportMode {
    const char* tag;          // e.g. "[Baseline: geometry-strict]"
    const char* fileSuffix;   // "baseline" or "presentation"
    float cubeScale;          // 1.0 for baseline, >1 for presentation zoom
    const char* extraNote;    // shown in param bar
    bool emitSingleTiles;     // true = also write per-pass PPMs
};

void renderContactSheet(const ReportMode& mode) {
    // ----------------------------------------------------------------------
    // Geometry + camera. Camera labels stay constant across modes — the only
    // thing presentation mode changes is mesh scale, which is reported
    // honestly in the param bar (no metadata lying, per guide §2.6).
    // ----------------------------------------------------------------------
    Mesh cube = makeCubeMesh();
    if (mode.cubeScale != 1.0f) {
        for (auto& v : cube.vertices) v.position = v.position * mode.cubeScale;
    }

    constexpr int TILE_W = 300;
    constexpr int TILE_H = 200;
    DebugRasterizer raster(TILE_W, TILE_H);

    const Vec3 eye{3.0f, 2.25f, 3.5f};
    const Vec3 tgt{0.0f, 0.0f, 0.0f};
    const Vec3 up {0.0f, 1.0f, 0.0f};
    const float fovY   = 60.0f * 3.14159265f / 180.0f;
    const float aspect = float(TILE_W) / float(TILE_H);
    Camera camera(eye, tgt, up, fovY, aspect, 0.1f, 100.0f);

    struct PassInfo { DebugPass pass; const char* label; const char* shortName; };
    const PassInfo passes[6] = {
        {DebugPass::Wireframe, "1) Wireframe",         "wireframe"},
        {DebugPass::Flat,      "2) Flat Shading",      "flat"},
        {DebugPass::Smooth,    "3) Smooth / Lambert",  "smooth_lambert"},
        {DebugPass::Normals,   "4) Normals (RGB)",     "normals"},
        {DebugPass::PBRLike,   "5) PBR-like Lit",      "pbr_like"},
        {DebugPass::DepthAO,   "6) Depth / AO",        "depth_ao"},
    };

    std::vector<Image> tiles;
    tiles.reserve(6);
    for (const auto& p : passes) {
        Image img = raster.renderMesh(cube, p.pass, camera);
        if (mode.emitSingleTiles) {
            std::string path = std::string("out/rme_cube_") + p.shortName + ".ppm";
            img.writePPM(path);
            std::cout << "wrote " << path << "\n";
        }
        tiles.push_back(std::move(img));
    }

    // ----------------------------------------------------------------------
    // Contact sheet composition. v0.5 polish: top/bottom accent stripe,
    // mode tag right-aligned alongside subtitle.
    // ----------------------------------------------------------------------
    constexpr int CS_W = 964;
    constexpr int CS_H = 540;

    const Color bg     {0.07f, 0.08f, 0.11f, 1.0f};
    const Color panel  {0.10f, 0.12f, 0.16f, 1.0f};
    const Color fg     {0.94f, 0.96f, 0.99f, 1.0f};
    const Color mute   {0.62f, 0.68f, 0.78f, 1.0f};
    const Color frame  {0.30f, 0.36f, 0.46f, 1.0f};
    const Color rule   {0.20f, 0.24f, 0.30f, 1.0f};
    const Color shadow {0.00f, 0.00f, 0.00f, 1.0f};
    const Color accent {0.28f, 0.62f, 0.78f, 1.0f};

    Image sheet(CS_W, CS_H, bg);
    sheet.fillRect(8, 8, CS_W - 16, CS_H - 16, panel);
    // Accent stripes top + bottom
    sheet.fillRect(8, 10, CS_W - 16, 3, accent);
    sheet.fillRect(8, CS_H - 13, CS_W - 16, 3, accent);

    const std::string title    = "RME CPU Debug Renderer - Cube Shading View Comparison";
    const std::string subtitle = "Same cube, same camera, six computed debug/render passes";
    drawText(sheet, (CS_W - textWidth(title, 2)) / 2, 22, title, fg, 2);
    drawText(sheet, 24, 46, subtitle, mute, 1);
    // Mode tag right-aligned on subtitle line
    int tagW = textWidth(mode.tag, 1);
    drawText(sheet, CS_W - 24 - tagW, 46, mode.tag, accent, 1);

    sheet.fillRect(24, 58, CS_W - 48, 1, rule);

    constexpr int outerPadX = 16;
    constexpr int colGap    = 16;
    constexpr int rowGap    = 16;
    constexpr int gridY0    = 66;

    for (int i = 0; i < 6; ++i) {
        int col = i % 3;
        int row = i / 3;
        int x = outerPadX + col * (TILE_W + colGap);
        int y = gridY0 + row * (TILE_H + rowGap);
        sheet.blit(tiles[i], x, y);
        sheet.drawRect(x - 1, y - 1, TILE_W + 2, TILE_H + 2, frame);

        const std::string lbl = passes[i].label;
        drawText(sheet, x + 7, y + TILE_H - 11, lbl, shadow, 1);
        drawText(sheet, x + 6, y + TILE_H - 12, lbl, fg,     1);
    }

    sheet.fillRect(24, CS_H - 50, CS_W - 48, 1, rule);

    const std::string p1 =
        "Camera: Pos(3.0, 2.25, 3.5)  Target(0,0,0)  Up(0,1,0)  FOV 60deg"
        "  Aspect 3:2  Near 0.1  Far 100";
    std::string p2 =
        "Renderer: RME CPU Debug Rasterizer (DirectXMath/SimpleMath LookAt+Perspective)"
        "  -  Geometry: Cube (12 triangles, 24 vertices)"
        "  -  Tile: 300x200  -  Frame: 964x540";
    if (mode.extraNote && *mode.extraNote) {
        p2 += std::string("  -  ") + mode.extraNote;
    }
    drawText(sheet, 24, CS_H - 42, p1, mute, 1);
    drawText(sheet, 24, CS_H - 28, p2, mute, 1);

    std::string outPath = std::string("out/rme_cpu_cube_shading_comparison_")
                        + mode.fileSuffix + ".ppm";
    sheet.writePPM(outPath);
    std::cout << "wrote " << outPath << "\n";
}

} // namespace

int main() {
    std::filesystem::create_directories("out");

    renderContactSheet({
        "[Baseline: geometry-strict]",
        "baseline",
        1.0f,
        "Mode: Baseline (no model scaling)",
        true   // also dump per-pass PPMs in baseline mode
    });

    renderContactSheet({
        "[Presentation: cube scale 1.5x]",
        "presentation",
        1.5f,
        "Mode: Presentation, cube vertex scale 1.5x",
        false
    });

    return 0;
}
