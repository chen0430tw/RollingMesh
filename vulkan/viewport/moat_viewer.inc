// ============================================================================
// moat_viewer.inc  -- CORE / MOAT (private repo only).
// MVDG (Multi-View Dilution Grid) diagnostic overlay + page-residency heatmap.
// Builds the bottom-left widget texture each frame. Textually included into
// vk_viewport.cpp (same TU). A public/open viewer build replaces this with a stub.
// See ARCHITECTURE.md (open/core boundary).
// ============================================================================
void updateMvdg(int f) {
    using rme::Color;
    auto heat = [](float t) -> Color {
        t = std::clamp(t, 0.0f, 1.0f);
        if (t < 0.5f) { float u = t * 2.0f; return {0.15f + 0.6f*u, 0.70f + 0.15f*u, 0.25f, 1}; }
        float u = (t - 0.5f) * 2.0f; return {0.85f + 0.10f*u, 0.85f - 0.70f*u, 0.20f, 1};
    };
    const Color panelBg{0.13f, 0.15f, 0.20f, 0.96f};            // lighter so it reads against the dark scene
    const Color accent {0.34f, 0.72f, 0.92f, 1.0f};
    const Color frame  {0.45f, 0.55f, 0.68f, 1.0f};
    static rme::Image img(kMvdgW, kMvdgH, panelBg);   // persistent — avoid per-frame heap churn
    static std::vector<uint8_t> rgba;
    using clk = std::chrono::steady_clock;
    static auto lastDraw = clk::now(); static bool firstDraw = true;
    auto nowD = clk::now();
    if (firstDraw || std::chrono::duration<float>(nowD - lastDraw).count() > (1.0f/30.0f)) {  // ~30 Hz
        firstDraw = false; lastDraw = nowD;
        img.clear(panelBg);
        const int titleH = kMvdgTitleH;
        img.fillRect(0, 0, kMvdgW, 4, accent);                       // top accent bar
        img.drawRect(0, 0, kMvdgW, kMvdgH, frame);                   // panel border
        const Color cellBorder{0.30f, 0.36f, 0.46f, 0.9f};

        if (gPageMode) {
            // Page residency grid (kPageGridN x kPageGridN), state-colored.
            rme::drawText(img, 8, 9, "Page Residency (5x5)", accent, 1);
            int cell = std::min(kMvdgW / kPageGridN, (kMvdgH - titleH) / kPageGridN);
            int ox = (kMvdgW - cell * kPageGridN) / 2;
            int oy = titleH + ((kMvdgH - titleH) - cell * kPageGridN) / 2;
            for (int i = 0; i < int(gPages.size()) && i < kPageCount; ++i) {
                int gx = i % kPageGridN, gy = i / kPageGridN;
                Color sc;
                switch (gPages[size_t(i)].state) {
                    case rme::RMEResidencyState::Resident:       sc = {0.34f,0.72f,0.42f,0.95f}; break; // green
                    case rme::RMEResidencyState::Streaming:      sc = {0.92f,0.55f,0.20f,0.95f}; break; // orange
                    case rme::RMEResidencyState::EvictCandidate: sc = {0.85f,0.35f,0.30f,0.95f}; break; // red
                    default:                                     sc = {0.26f,0.28f,0.33f,0.95f}; break; // gray
                }
                int cx = ox + gx*cell, cy = oy + gy*cell;
                img.fillRect(cx + 1, cy + 1, cell - 2, cell - 2, sc);
                img.drawRect(cx, cy, cell, cell, cellBorder);
            }
        } else {
            rme::drawText(img, 8, 9, "MVDG Dilution Grid (9x6)", accent, 1);
            const float minU = gCubeBBox[0], minV = gCubeBBox[1], maxU = gCubeBBox[2], maxV = gCubeBBox[3];
            float sum = 0.0f; int cnt = 0;
            for (int j = 0; j < kMvdgRows; ++j) {
                for (int i = 0; i < kMvdgCols; ++i) {
                    float cu = (i + 0.5f) / kMvdgCols, cv = (j + 0.5f) / kMvdgRows;
                    float dx = std::max({minU - cu, 0.0f, cu - maxU});
                    float dy = std::max({minV - cv, 0.0f, cv - maxV});
                    float dist = std::sqrt(dx*dx + dy*dy);
                    float D = std::clamp(0.06f + dist * 3.4f, 0.0f, 1.0f);
                    sum += D; ++cnt;
                    int cx = i*kMvdgCell, cy = titleH + j*kMvdgCell;
                    Color hc = heat(D); hc.a = 0.95f;
                    img.fillRect(cx + 1, cy + 1, kMvdgCell - 2, kMvdgCell - 2, hc);
                    img.drawRect(cx, cy, kMvdgCell, kMvdgCell, cellBorder);
                }
            }
            gFrameDilution = cnt ? sum / cnt : 0.0f;
        }
        img.toRGBA8(rgba);
    }

    auto* dst = static_cast<uint8_t*>(gMvdg[f].mapped);
    const size_t srcPitch = size_t(kMvdgW) * 4;
    for (int y = 0; y < kMvdgH; ++y)
        std::memcpy(dst + size_t(y) * gMvdg[f].rowPitch, rgba.data() + size_t(y) * srcPitch, srcPitch);
}

// Project the (rotated) unit cube's 8 corners to screen UV [0,1] -> gCubeBBox,
// which the MVDG heatmap uses as the "covered" region. (hero-cube demo)
void computeMvdgBBox(const Matrix& model, const rme::Camera& cam) {
    float minU = 1e9f, minV = 1e9f, maxU = -1e9f, maxV = -1e9f;
    for (int c = 0; c < 8; ++c) {
        DirectX::SimpleMath::Vector3 lc(
            (c & 1) ? 1.0f : -1.0f, (c & 2) ? 1.0f : -1.0f, (c & 4) ? 1.0f : -1.0f);
        DirectX::SimpleMath::Vector3 wc = DirectX::SimpleMath::Vector3::Transform(lc, model);
        rme::Vec3 sp = cam.project({wc.x, wc.y, wc.z}, 1, 1);
        minU = std::min(minU, sp.x); maxU = std::max(maxU, sp.x);
        minV = std::min(minV, sp.y); maxV = std::max(maxV, sp.y);
    }
    gCubeBBox[0] = minU; gCubeBBox[1] = minV; gCubeBBox[2] = maxU; gCubeBBox[3] = maxV;
}

// Cone-based cluster cull in the cube's local space (model is a pure rotation):
// transform the eye into local space, run the cone test per face-cluster ->
// gClusterVisible / gVisibleClusters, and stash the local eye for the task shader.
void computeConeCull(const Matrix& model, rme::Vec3 eye) {
    Matrix invModel = model.Invert();
    DirectX::SimpleMath::Vector3 eyeLocal =
        DirectX::SimpleMath::Vector3::Transform({eye.x, eye.y, eye.z}, invModel);
    rme::Vec3 el{eyeLocal.x, eyeLocal.y, eyeLocal.z};
    gMeshEyeLocal[0] = el.x; gMeshEyeLocal[1] = el.y; gMeshEyeLocal[2] = el.z;
    int vis = 0;
    for (int c = 0; c < gTotalClusters && c < int(gClusterVisible.size()); ++c) {
        bool culled = rme::coneBackfaceCulled(gClusters[size_t(c)], el);
        gClusterVisible[size_t(c)] = !culled;
        if (!culled) ++vis;
    }
    gVisibleClusters = vis;
}
