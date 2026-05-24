#pragma once
#include "rme/debug/Image.hpp"
#include <string>

namespace rme {

// Golden-image regression helper: load a P6 PPM and compare two images so a
// Vulkan/GPU render can be checked against the CPU baseline automatically
// (instead of eyeballing). Used as the safety net for the Vulkan path.

struct ImageDiffResult {
    bool   loaded   = false;   // both images loaded and sizes match
    int    width    = 0;
    int    height   = 0;
    double rmse     = 0.0;     // RMS error over RGB, range [0,1]
    float  maxAbs   = 0.0f;    // max per-channel absolute difference [0,1]
    double pctAbove = 0.0;     // % of pixels whose max-channel diff exceeds threshold
    bool   pass     = false;   // rmse <= rmseTol && pctAbove <= pctTol
};

// Loads a binary P6 PPM (the format Image::writePPM emits). Returns a 0x0 image
// on failure.
Image loadPPM(const std::string& path);

// Compare two PPM files. pass requires rmse <= rmseTol and the fraction of
// pixels exceeding perPixelThreshold to stay <= pctTol.
ImageDiffResult diffPPM(const std::string& pathA, const std::string& pathB,
                        float perPixelThreshold = 0.02f,
                        double rmseTol = 0.01,
                        double pctTol = 0.5);

} // namespace rme
