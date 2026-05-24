#include "rme/debug/Image.hpp"
#include <fstream>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace rme {

Image::Image(int w, int h, Color clearColor) : width_(w), height_(h), pixels_(size_t(w*h), clearColor) {}

void Image::clear(Color c) {
    std::fill(pixels_.begin(), pixels_.end(), c);
}

void Image::setPixel(int x, int y, Color c) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    pixels_[size_t(y * width_ + x)] = clampColor(c);
}

Color Image::getPixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return {};
    return pixels_[size_t(y * width_ + x)];
}

void Image::drawLine(int x0, int y0, int x1, int y1, Color c) {
    int dx = std::abs(x1-x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1-y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    while (true) {
        setPixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2*err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Image::toRGBA8(std::vector<uint8_t>& out) const {
    out.resize(size_t(width_) * size_t(height_) * 4);
    for (size_t i = 0; i < pixels_.size(); ++i) {
        Color c = clampColor(pixels_[i]);
        out[i*4+0] = static_cast<uint8_t>(c.r * 255.0f);
        out[i*4+1] = static_cast<uint8_t>(c.g * 255.0f);
        out[i*4+2] = static_cast<uint8_t>(c.b * 255.0f);
        out[i*4+3] = static_cast<uint8_t>(c.a * 255.0f);
    }
}

void Image::drawRect(int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    drawLine(x, y, x + w - 1, y, c);
    drawLine(x, y + h - 1, x + w - 1, y + h - 1, c);
    drawLine(x, y, x, y + h - 1, c);
    drawLine(x + w - 1, y, x + w - 1, y + h - 1, c);
}

void Image::fillRect(int x, int y, int w, int h, Color c) {
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(width_, x + w);
    int y1 = std::min(height_, y + h);
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
            pixels_[size_t(yy * width_ + xx)] = clampColor(c);
        }
    }
}

void Image::blit(const Image& src, int dstX, int dstY) {
    for (int sy = 0; sy < src.height_; ++sy) {
        int dy = dstY + sy;
        if (dy < 0 || dy >= height_) continue;
        for (int sx = 0; sx < src.width_; ++sx) {
            int dx = dstX + sx;
            if (dx < 0 || dx >= width_) continue;
            pixels_[size_t(dy * width_ + dx)] = src.pixels_[size_t(sy * src.width_ + sx)];
        }
    }
}

void Image::writePPM(const std::string& path) const {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width_ << " " << height_ << "\n255\n";
    for (const auto& p : pixels_) {
        unsigned char r = static_cast<unsigned char>(std::clamp(p.r,0.0f,1.0f) * 255.0f);
        unsigned char g = static_cast<unsigned char>(std::clamp(p.g,0.0f,1.0f) * 255.0f);
        unsigned char b = static_cast<unsigned char>(std::clamp(p.b,0.0f,1.0f) * 255.0f);
        out.write(reinterpret_cast<const char*>(&r), 1);
        out.write(reinterpret_cast<const char*>(&g), 1);
        out.write(reinterpret_cast<const char*>(&b), 1);
    }
}

} // namespace rme
