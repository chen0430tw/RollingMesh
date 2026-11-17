#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
namespace rme::rs {
// RS v1: display-referred style and palette operators. No physical transport
// or particle/field reconstruction is implied by these six preset labels.
struct State {
  bool enabled = false;
  uint32_t mode = 4;
  float blend = 1, exposure = 0, saturation = 1, contrast = 1;
  float levels = 4, edge = .25f, paletteMix = 0;
  std::array<float, 9> palette{.08f, .10f, .18f, .50f, .45f,
                               .55f, 1,    .94f, .82f};
  void validate() const {
    auto range = [](float v, float lo, float hi) {
      if (!std::isfinite(v) || v < lo || v > hi)
        throw std::invalid_argument("RS parameter out of range");
    };
    if (mode < 1 || mode > 6)
      throw std::invalid_argument("RS mode must be 1..6");
    range(blend, 0, 1);
    range(exposure, -5, 5);
    range(saturation, 0, 2);
    range(contrast, 0, 2);
    range(levels, 2, 16);
    range(edge, 0, 1);
    range(paletteMix, 0, 1);
    for (float c : palette)
      range(c, 0, 1);
  }
  std::array<float, 20> constants() const {
    validate();
    return {float(mode), blend,      exposure,   saturation, contrast,
            levels,      edge,       paletteMix, palette[0], palette[1],
            palette[2],  0,          palette[3], palette[4], palette[5],
            0,           palette[6], palette[7], palette[8], 0};
  }
  static State preset(uint32_t mode) {
    State s;
    s.enabled = true;
    s.mode = mode;
    if (mode == 1) {
      s.saturation = 1.3f;
      s.edge = .6f;
    }
    if (mode == 2) {
      s.levels = 4;
      s.edge = .45f;
      s.saturation = 1.1f;
    }
    if (mode == 3) {
      s.saturation = 0;
      s.contrast = 1.15f;
      s.edge = .15f;
    }
    if (mode == 5) {
      s.contrast = 1.12f;
      s.saturation = .92f;
    }
    s.validate();
    return s;
  }
};
} // namespace rme::rs
