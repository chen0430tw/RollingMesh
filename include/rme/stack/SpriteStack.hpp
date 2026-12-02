#pragma once
// 2.5D sprite stacking: a model cut into horizontal slices, one image per slice.
// Drawn as stacked horizontal layers seen from a fixed top-down orthographic
// camera, lower layers darker (the shade gradient), the stack reads as a solid
// pixel-art object that can still turn freely.
#include "rme/asset/AssetImport.hpp"
#include <cstdint>
#include <string>
#include <vector>
namespace rme::stack {
struct Options {
  bool enabled = false;       // 2.5D mode for preview and play
  // Side-scrolling: a fixed side view, slices cut along the depth (z) axis and darker
  // toward the back; in play the character only moves left / right and jumps.
  bool sideScroll = false;
  float voxel = .04f;         // slice thickness and texel size in metres (grown when maxSize is exceeded)
  int maxSize = 256;          // most texels along x / z and most layers
  float shade = .45f;         // brightness of the bottom layer; the top layer is 1
  float pitchDegrees = 50;    // fixed camera elevation, 0..90 (90 looks straight down, 0 straight from the side)
  void validate() const;      // throws std::invalid_argument
  bool operator==(const Options &) const = default;
};
struct Slices {
  // Top-down: layers along y, rows along z. Side (side == true): layers along z
  // (back to front), rows along y (bottom to top). Columns are always along x.
  bool side = false;
  int width = 0, depth = 0, layers = 0; // texels along x, rows; slice count
  float voxel = 0;                      // metres per texel and per layer
  Vec3 origin{};                        // corner of texel (0,0) of layer 0 in the slicing frame:
                                        // (x, y, z) top-down, (x, z, y) side
  // RGBA8, layer after layer from the bottom; inside a layer row r is z = origin.z + (r + .5) * voxel.
  std::vector<uint8_t> rgba;
  size_t surface = 0, filled = 0;       // voxels hit by the surface / filled inside it
  const uint8_t *layer(int k) const { return rgba.data() + size_t(k) * width * depth * 4; }
};
// Model-space mesh (rme inward normals) with the textures its surfaces name.
// Alpha below one half is cut away: vertex / material alpha always, texture alpha
// when the texture is a clear-or-opaque mask. The shade gradient is applied when drawing.
Slices bake(const ImportedModel &model, const std::vector<TxdTexture> &images, const Options &options);
// All layers in one image, first layer (bottom, or back for side slices) at the left,
// `columns` per row (0 = one row), each darkened by the shade gradient so the sheet
// matches what is drawn. Side slices are written upright (top of the model at the top).
TxdTexture sheet(const Slices &, float shade, int columns = 0);
// Uncompressed-deflate PNG writer (RGBA8); throws on I/O errors.
void savePng(const std::string &utf8Path, const TxdTexture &);
// Brightness of layer k of n under the gradient.
inline float layerShade(int k, int n, float shade) { return n <= 1 ? 1.f : shade + (1 - shade) * float(k) / float(n - 1); }
} // namespace rme::stack
