#pragma once
#include "rme/math/Vec.hpp"
#include <vector>
#include <string>
#include <cstdint>

namespace rme {

class Image {
public:
    Image(int w, int h, Color clear = {0,0,0,1});

    int width() const { return width_; }
    int height() const { return height_; }

    void clear(Color c);
    void setPixel(int x, int y, Color c);
    Color getPixel(int x, int y) const;

    void drawLine(int x0, int y0, int x1, int y1, Color c);
    void drawRect(int x, int y, int w, int h, Color c);
    void fillRect(int x, int y, int w, int h, Color c);
    void blit(const Image& src, int dstX, int dstY);

    void writePPM(const std::string& path) const;

    // Pack into tightly-rowed RGBA8 (for uploading as a GPU texture).
    void toRGBA8(std::vector<uint8_t>& out) const;

private:
    int width_{};
    int height_{};
    std::vector<Color> pixels_;
};

} // namespace rme
