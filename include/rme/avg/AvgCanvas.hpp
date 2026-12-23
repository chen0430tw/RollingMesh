#pragma once
#include "rme/avg/Avg.hpp"
#include "rme/avg/Menu.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
namespace rme::avg {
// Draws the AVG layer (background, pictures, dialogue box, choices) into a
// straight-alpha RGBA image the size of the viewport, using the system fonts.
class Canvas {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  Canvas();
  ~Canvas();
  struct Image {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
    // Choice buttons in image pixels: left, top, right, bottom.
    std::vector<std::array<int, 4>> choices;
  };
  // hover: highlighted choice, or -1.
  Image draw(const View &, uint32_t width, uint32_t height, int hover = -1);
  // A title or Esc screen; its buttons come back in Image::choices.
  Image drawMenu(const MenuScreen &, uint32_t width, uint32_t height, int hover = -1);
  // Game text from a script: a status panel in the top left corner, and a banner in the
  // middle whose first line is large. Empty text leaves its part out.
  Image drawHud(const std::string &status, const std::string &banner, uint32_t width, uint32_t height);
};
} // namespace rme::avg
