#include "rme/debug/ImageDiff.hpp"
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cctype>

namespace rme {

namespace {
// Read the next whitespace-separated integer from a P6 header, skipping '#' comments.
bool readHeaderInt(std::istream& in, int& out) {
    int c;
    for (;;) {
        c = in.get();
        if (c == EOF) return false;
        if (c == '#') { while (c != '\n' && c != EOF) c = in.get(); continue; }
        if (std::isspace(c)) continue;
        break;
    }
    int v = 0; bool any = false;
    while (c != EOF && std::isdigit(c)) { v = v * 10 + (c - '0'); any = true; c = in.get(); }
    out = v;
    return any;
}
} // namespace

Image loadPPM(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return Image(0, 0);
    char m0 = 0, m1 = 0; in.get(m0).get(m1);
    if (m0 != 'P' || m1 != '6') return Image(0, 0);
    int w = 0, h = 0, maxv = 0;
    if (!readHeaderInt(in, w) || !readHeaderInt(in, h) || !readHeaderInt(in, maxv)) return Image(0, 0);
    in.get();   // single whitespace after maxval before binary data
    Image img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            unsigned char rgb[3] = {0, 0, 0};
            in.read(reinterpret_cast<char*>(rgb), 3);
            img.setPixel(x, y, {rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f});
        }
    }
    return img;
}

ImageDiffResult diffPPM(const std::string& pathA, const std::string& pathB,
                        float perPixelThreshold, double rmseTol, double pctTol) {
    ImageDiffResult r{};
    Image a = loadPPM(pathA);
    Image b = loadPPM(pathB);
    if (a.width() == 0 || b.width() == 0) return r;
    if (a.width() != b.width() || a.height() != b.height()) {
        r.width = a.width(); r.height = a.height();
        return r;  // size mismatch -> loaded=false, pass=false
    }

    r.loaded = true;
    r.width  = a.width();
    r.height = a.height();

    double sumSq = 0.0;
    long   above = 0;
    const long n = long(a.width()) * a.height();
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            Color ca = a.getPixel(x, y), cb = b.getPixel(x, y);
            float dr = ca.r - cb.r, dg = ca.g - cb.g, db = ca.b - cb.b;
            sumSq += double(dr*dr + dg*dg + db*db);
            float mx = std::max({std::fabs(dr), std::fabs(dg), std::fabs(db)});
            r.maxAbs = std::max(r.maxAbs, mx);
            if (mx > perPixelThreshold) ++above;
        }
    }
    r.rmse     = std::sqrt(sumSq / (double(n) * 3.0));
    r.pctAbove = 100.0 * double(above) / double(n);
    r.pass     = (r.rmse <= rmseTol) && (r.pctAbove <= pctTol);
    return r;
}

} // namespace rme
