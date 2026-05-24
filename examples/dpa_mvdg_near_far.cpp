// RME DPA / MVDG visualization (v0.5).
//
// Emits a 2x2 contact sheet (matching the cube_shading_report frame style)
// showing the four core debug views of RME's streaming runtime:
//
//   [1] MVDG Dilution Grid       — viewport tiles colored by dilution
//   [2] Page Residency States    — 6-state lifecycle per page
//   [3] DPA Load Ranking         — pages sorted by load score
//   [4] DPA Evict Ranking        — resident pages sorted by evict score
//
// Mock data is generated procedurally (sin/cos patterns + state cycling) so
// the visualization is deterministic across runs and platforms.

#include "rme/debug/Image.hpp"
#include "rme/debug/BitmapFont.hpp"
#include "rme/runtime/DPA.hpp"
#include "rme/geometry/GeometryTypes.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace rme;

namespace {

// --------------------------------------------------------------------------
// Color helpers
// --------------------------------------------------------------------------

Color stateColor(RMEResidencyState s) {
    switch (s) {
        case RMEResidencyState::NotResident:       return {0.30f, 0.32f, 0.38f, 1};
        case RMEResidencyState::RequestQueued:     return {0.82f, 0.66f, 0.22f, 1};
        case RMEResidencyState::Streaming:         return {0.92f, 0.55f, 0.20f, 1};
        case RMEResidencyState::Resident:          return {0.34f, 0.72f, 0.42f, 1};
        case RMEResidencyState::EvictCandidate:    return {0.85f, 0.45f, 0.30f, 1};
        case RMEResidencyState::EvictPendingFence: return {0.78f, 0.25f, 0.32f, 1};
    }
    return {1,1,1,1};
}

const char* stateShort(RMEResidencyState s) {
    switch (s) {
        case RMEResidencyState::NotResident:       return "NotRes";
        case RMEResidencyState::RequestQueued:     return "Queued";
        case RMEResidencyState::Streaming:         return "Stream";
        case RMEResidencyState::Resident:          return "Resident";
        case RMEResidencyState::EvictCandidate:    return "EvictC";
        case RMEResidencyState::EvictPendingFence: return "EvFence";
    }
    return "?";
}

// 3-stop heatmap: green (low) -> yellow -> red (high)
Color dilutionHeat(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.5f) {
        float u = t * 2.0f;
        return {0.18f + 0.65f*u, 0.68f + 0.20f*u, 0.30f - 0.10f*u, 1};
    } else {
        float u = (t - 0.5f) * 2.0f;
        return {0.83f + 0.10f*u, 0.88f - 0.72f*u, 0.20f - 0.10f*u, 1};
    }
}

// --------------------------------------------------------------------------
// Mock data generators (deterministic)
// --------------------------------------------------------------------------

std::vector<RMEStreamingPage> makeMockPages(int n) {
    std::vector<RMEStreamingPage> ps;
    ps.reserve(n);
    for (int i = 0; i < n; ++i) {
        RMEStreamingPage p;
        p.pageId          = uint32_t(20 + i);
        p.sliceId         = uint32_t(i / 3);
        p.compressedSize  = uint32_t((2 + (i % 4)) * 1024 * 1024);
        p.decodedSize     = p.compressedSize * 3;
        p.dilutionReduction = 0.06f
                            + 0.10f * std::sin(i * 0.7f + 1.3f)
                            + 0.22f * (1.0f - float(i) / float(n));
        if (p.dilutionReduction < 0.02f) p.dilutionReduction = 0.02f;
        p.evictDilutionCost = 0.04f + 0.42f * std::abs(std::cos(i * 0.55f));
        p.priority          = p.dilutionReduction
                            / (float(p.compressedSize) / (1024.0f * 1024.0f) + 1e-3f);
        switch (i % 6) {
            case 0: p.residency = RMEResidencyState::Resident;           break;
            case 1: p.residency = RMEResidencyState::Streaming;          break;
            case 2: p.residency = RMEResidencyState::RequestQueued;      break;
            case 3: p.residency = RMEResidencyState::Resident;           break;
            case 4: p.residency = RMEResidencyState::EvictCandidate;     break;
            case 5: p.residency = RMEResidencyState::NotResident;        break;
        }
        if (i == 7) p.residency = RMEResidencyState::EvictPendingFence;
        p.lastVisibleFrame = uint64_t(100 + i);
        p.safeReleaseFrame = uint64_t(110 + i);
        ps.push_back(p);
    }
    return ps;
}

std::vector<RMEDilutionCell> makeMockDilutionGrid(int cols, int rows) {
    std::vector<RMEDilutionCell> grid;
    grid.reserve(size_t(cols * rows));
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < cols; ++i) {
            float cx = (i + 0.5f) / float(cols);
            float cy = (j + 0.5f) / float(rows);
            // High dilution band in lower-right, low band in upper-left.
            float d = 0.50f
                    + 0.32f * std::sin(cx * 5.0f + 0.4f)
                    + 0.22f * std::cos(cy * 3.6f - 0.7f)
                    - 0.10f * (cx + cy);
            d = std::clamp(d, 0.0f, 1.0f);
            RMEDilutionCell c{};
            c.x = uint16_t(i);
            c.y = uint16_t(j);
            c.targetQuality = 1.0f;
            c.actualQuality = 1.0f - d;
            c.dilution      = d;
            c.redundancy    = 0.18f * std::abs(std::sin(d * 6.28f));
            c.reflectionRisk = std::max(0.0f, std::sin(cx * 7.0f) - 0.55f);
            c.dominantPage   = uint32_t(20 + (i + j * cols) % 10);
            c.dominantSlice  = uint32_t((i + j * cols) % 4);
            grid.push_back(c);
        }
    }
    return grid;
}

// --------------------------------------------------------------------------
// Panel drawers — each takes a panel rect (px, py, pw, ph) and renders into
// the target sheet image.
// --------------------------------------------------------------------------

void drawPanelChrome(Image& sheet, int px, int py, int pw, int ph,
                     const std::string& title, const std::string& subtitle,
                     Color frame, Color fg, Color mute, Color rule) {
    sheet.drawRect(px, py, pw, ph, frame);
    drawText(sheet, px + 10, py + 8,  title,    fg,   1);
    drawText(sheet, px + 10, py + 20, subtitle, mute, 1);
    sheet.fillRect(px + 10, py + 32, pw - 20, 1, rule);
}

void drawDilutionGridPanel(Image& sheet, int px, int py, int pw, int ph,
                           const std::vector<RMEDilutionCell>& grid,
                           int cols, int rows,
                           Color frame, Color fg, Color mute, Color rule) {
    drawPanelChrome(sheet, px, py, pw, ph,
                    "[1] MVDG Dilution Grid",
                    "viewport tiles, hue = dilution (green=0, red=1)",
                    frame, fg, mute, rule);

    int gridX = px + 12;
    int gridY = py + 40;
    int gridW = pw - 24;
    int gridH = ph - 56;
    int cellW = gridW / cols;
    int cellH = gridH / rows;

    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < cols; ++i) {
            const RMEDilutionCell& c = grid[size_t(j * cols + i)];
            int x = gridX + i * cellW;
            int y = gridY + j * cellH;
            sheet.fillRect(x + 1, y + 1, cellW - 2, cellH - 2, dilutionHeat(c.dilution));
        }
    }

    // Inline legend strip at the bottom of the grid.
    int legY = gridY + gridH - 6;
    for (int x = 0; x < gridW - 60; ++x) {
        float t = float(x) / float(gridW - 60 - 1);
        sheet.fillRect(gridX + x, legY, 1, 4, dilutionHeat(t));
    }
    drawText(sheet, gridX, legY - 10, "D=0", mute, 1);
    drawText(sheet, gridX + gridW - 58, legY - 10, "D=1", mute, 1);
}

void drawPageResidencyPanel(Image& sheet, int px, int py, int pw, int ph,
                            const std::vector<RMEStreamingPage>& pages,
                            Color frame, Color fg, Color mute, Color rule,
                            Color shadow) {
    drawPanelChrome(sheet, px, py, pw, ph,
                    "[2] Page Residency States",
                    "6-state lifecycle: NotRes / Queued / Stream / Resident / EvictC / EvFence",
                    frame, fg, mute, rule);

    // 5x2 grid of page boxes, padding around.
    const int cols = 5, rows = 2;
    int areaX = px + 12;
    int areaY = py + 40;
    int areaW = pw - 24;
    int areaH = ph - 56 - 18; // leave room for legend at bottom
    int boxW = (areaW - 8 * (cols - 1)) / cols;
    int boxH = (areaH - 8 * (rows - 1)) / rows;

    int n = int(pages.size());
    for (int idx = 0; idx < n && idx < cols * rows; ++idx) {
        int col = idx % cols;
        int row = idx / cols;
        int x = areaX + col * (boxW + 8);
        int y = areaY + row * (boxH + 8);
        const RMEStreamingPage& p = pages[size_t(idx)];
        Color c = stateColor(p.residency);
        sheet.fillRect(x, y, boxW, boxH, c);
        sheet.drawRect(x, y, boxW, boxH, frame);

        char idBuf[32];
        std::snprintf(idBuf, sizeof(idBuf), "Page %u", p.pageId);
        drawText(sheet, x + 6, y + 7, idBuf, shadow, 1);
        drawText(sheet, x + 5, y + 6, idBuf, fg,     1);

        drawText(sheet, x + 6, y + boxH - 11, stateShort(p.residency), shadow, 1);
        drawText(sheet, x + 5, y + boxH - 12, stateShort(p.residency), fg,     1);

        char sizeBuf[32];
        std::snprintf(sizeBuf, sizeof(sizeBuf), "%uMB",
                      p.compressedSize / (1024 * 1024));
        drawText(sheet, x + 5, y + boxH / 2 - 3, sizeBuf, fg, 1);
    }

    // Color legend row at panel bottom.
    int legY = py + ph - 16;
    RMEResidencyState legend[] = {
        RMEResidencyState::NotResident,
        RMEResidencyState::RequestQueued,
        RMEResidencyState::Streaming,
        RMEResidencyState::Resident,
        RMEResidencyState::EvictCandidate,
        RMEResidencyState::EvictPendingFence,
    };
    int legX = px + 12;
    for (auto st : legend) {
        sheet.fillRect(legX, legY, 8, 8, stateColor(st));
        drawText(sheet, legX + 12, legY + 1, stateShort(st), mute, 1);
        legX += 12 + textWidth(stateShort(st), 1) + 8;
    }
}

void drawRankingPanel(Image& sheet, int px, int py, int pw, int ph,
                      const std::string& title, const std::string& subtitle,
                      const std::vector<std::pair<uint32_t, float>>& rows,
                      Color barColor,
                      Color frame, Color fg, Color mute, Color rule) {
    drawPanelChrome(sheet, px, py, pw, ph, title, subtitle, frame, fg, mute, rule);

    int rowX = px + 12;
    int rowY = py + 40;
    int rowW = pw - 24;
    int rowH = (ph - 50) / int(std::max<size_t>(rows.size(), 1));

    float maxScore = 1e-6f;
    for (const auto& r : rows) maxScore = std::max(maxScore, r.second);

    constexpr int labelW = 56;
    constexpr int scoreW = 70;
    int barAreaW = rowW - labelW - scoreW - 8;

    for (size_t i = 0; i < rows.size(); ++i) {
        int y = rowY + int(i) * rowH;
        // Page label
        char buf[32];
        std::snprintf(buf, sizeof(buf), "Page %u", rows[i].first);
        drawText(sheet, rowX, y + 2, buf, fg, 1);
        // Bar background
        int barX = rowX + labelW;
        int barY = y + 2;
        int barH = rowH - 6;
        sheet.fillRect(barX, barY, barAreaW, barH, {0.16f, 0.19f, 0.24f, 1});
        int barLen = int(float(barAreaW) * (rows[i].second / maxScore));
        if (barLen < 2) barLen = 2;
        sheet.fillRect(barX, barY, barLen, barH, barColor);
        // Score text
        std::snprintf(buf, sizeof(buf), "%.3f", rows[i].second);
        drawText(sheet, rowX + rowW - scoreW + 8, y + 2, buf, fg, 1);
    }
}

// --------------------------------------------------------------------------
// Contact sheet composition
// --------------------------------------------------------------------------

void renderDpaMvdgSheet() {
    auto pages = makeMockPages(10);
    auto grid  = makeMockDilutionGrid(9, 6);

    auto loadRank  = rankLoadCandidates(pages);
    auto evictRank = rankEvictCandidates(pages);

    // Sheet layout mirrors cube_shading_report for visual consistency.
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
    const Color loadBar  {0.34f, 0.72f, 0.85f, 1.0f};
    const Color evictBar {0.92f, 0.55f, 0.40f, 1.0f};

    Image sheet(CS_W, CS_H, bg);
    sheet.fillRect(8, 8, CS_W - 16, CS_H - 16, panel);
    sheet.fillRect(8, 10, CS_W - 16, 3, accent);
    sheet.fillRect(8, CS_H - 13, CS_W - 16, 3, accent);

    const std::string title    = "RME Runtime - MVDG / DPA Streaming Visualization";
    const std::string subtitle = "Mock 10 pages, 9x6 dilution grid, deterministic procedural input";
    drawText(sheet, (CS_W - textWidth(title, 2)) / 2, 22, title, fg, 2);
    drawText(sheet, 24, 46, subtitle, mute, 1);
    const std::string tag = "[Baseline: geometry-strict]";
    int tagW = textWidth(tag, 1);
    drawText(sheet, CS_W - 24 - tagW, 46, tag, accent, 1);

    sheet.fillRect(24, 58, CS_W - 48, 1, rule);

    // 2x2 panel layout.
    constexpr int outerPad = 16;
    constexpr int gap      = 16;
    constexpr int gridY0   = 66;
    constexpr int panelW   = (964 - outerPad * 2 - gap) / 2;  // (964-48)/2 = 458
    constexpr int panelH   = 200;

    // Panel 1: MVDG Dilution Grid (top-left)
    drawDilutionGridPanel(sheet,
                          outerPad, gridY0, panelW, panelH,
                          grid, 9, 6,
                          frame, fg, mute, rule);

    // Panel 2: Page Residency (top-right)
    drawPageResidencyPanel(sheet,
                           outerPad + panelW + gap, gridY0, panelW, panelH,
                           pages,
                           frame, fg, mute, rule, shadow);

    // Panel 3: Load Ranking (bottom-left)
    std::vector<std::pair<uint32_t, float>> loadRows;
    loadRows.reserve(loadRank.size());
    for (const auto& d : loadRank) loadRows.push_back({d.pageId, d.score});
    drawRankingPanel(sheet,
                     outerPad, gridY0 + panelH + gap, panelW, panelH,
                     "[3] DPA Load Score",
                     "score = dilutionReduction / cost  (higher = load first)",
                     loadRows, loadBar,
                     frame, fg, mute, rule);

    // Panel 4: Evict Ranking (bottom-right)
    std::vector<std::pair<uint32_t, float>> evictRows;
    evictRows.reserve(evictRank.size());
    for (const auto& d : evictRank) evictRows.push_back({d.pageId, d.score});
    drawRankingPanel(sheet,
                     outerPad + panelW + gap, gridY0 + panelH + gap, panelW, panelH,
                     "[4] DPA Evict Score",
                     "score = memoryMB / (evictDilutionCost + eps)  (higher = evict first)",
                     evictRows, evictBar,
                     frame, fg, mute, rule);

    // Bottom param bar.
    sheet.fillRect(24, CS_H - 50, CS_W - 48, 1, rule);
    drawText(sheet, 24, CS_H - 42,
             "DPA: dilution-proportional load + evict ranking, mock 10 streaming pages",
             mute, 1);
    drawText(sheet, 24, CS_H - 28,
             "Runtime: rme::rankLoadCandidates / rme::rankEvictCandidates"
             "  -  States: 6-stage residency lifecycle  -  Frame: 964x540",
             mute, 1);

    const std::string outPath = "out/rme_dpa_mvdg_visualization.ppm";
    sheet.writePPM(outPath);
    std::cout << "wrote " << outPath << "\n";

    // Keep the legacy text dump too — useful for diffing CI runs.
    std::ofstream txt("out/rme_dpa_rank.txt");
    txt << "RME DPA load ranking\n";
    for (const auto& d : loadRank) {
        txt << "page " << d.pageId
            << " score="    << d.score
            << " deltaDilution=" << d.deltaDilution << "\n";
    }
    txt << "\nRME DPA evict ranking\n";
    for (const auto& d : evictRank) {
        txt << "page " << d.pageId
            << " score=" << d.score
            << " evictDilutionCost=" << d.evictDilutionCost << "\n";
    }
    std::cout << "wrote out/rme_dpa_rank.txt\n";
}

} // namespace

int main() {
    std::filesystem::create_directories("out");
    renderDpaMvdgSheet();
    return 0;
}
