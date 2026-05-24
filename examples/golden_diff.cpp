// golden_diff — compare a render against a golden PPM and exit non-zero on
// mismatch, so CI / scripts can gate Vulkan output against the CPU baseline.
//
// Usage: golden_diff <golden.ppm> <candidate.ppm> [perPixelThreshold] [rmseTol]

#include "rme/debug/ImageDiff.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    using namespace rme;
    if (argc < 3) {
        std::printf("usage: golden_diff <golden.ppm> <candidate.ppm> [perPixelThreshold=0.02] [rmseTol=0.01]\n");
        return 2;
    }
    float thr  = argc > 3 ? float(std::atof(argv[3])) : 0.02f;
    double rmseTol = argc > 4 ? std::atof(argv[4]) : 0.01;

    ImageDiffResult r = diffPPM(argv[1], argv[2], thr, rmseTol);
    if (!r.loaded) {
        std::printf("FAIL: could not load or size mismatch (golden %dx%d)\n", r.width, r.height);
        return 1;
    }
    std::printf("golden_diff %dx%d  rmse=%.5f  maxAbs=%.4f  pctAbove(%.3f)=%.3f%%  -> %s\n",
                r.width, r.height, r.rmse, r.maxAbs, thr, r.pctAbove, r.pass ? "PASS" : "FAIL");
    return r.pass ? 0 : 1;
}
