#pragma once
#include "rme/debug/Image.hpp"
#include <string>

namespace rme {

// Minimal embedded 5x7 bitmap font covering printable ASCII (0x20..0x7E).
// Zero external dependency, no font file lookup — values baked into BitmapFont.cpp.
// Unsupported characters render as '?'.

void drawChar(Image& img, int x, int y, char c, Color color, int scale = 1);
void drawText(Image& img, int x, int y, const std::string& s, Color color, int scale = 1);

int textWidth(const std::string& s, int scale = 1);
int textHeight(int scale = 1);

} // namespace rme
