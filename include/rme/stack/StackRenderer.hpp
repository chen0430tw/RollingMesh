#pragma once
// GPU side of 2.5D sprite stacking: each baked model becomes one slice atlas and
// one quad per slice; objects reusing a baked model share it.
#include "rme/rhi/RenderDevice.hpp"
#include "rme/stack/SpriteStack.hpp"
#include <memory>
#include <set>
#include <string>
namespace rme::stack {
class Renderer {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  // shaderDir holds stack.vs/ps.{vk,dx}; draws into RGBA16Float colour with Depth32.
  Renderer(rhi::RenderDevice &, const std::string &shaderDir);
  ~Renderer();
  bool has(const std::string &key) const;
  void upload(const std::string &key, const Slices &);
  // Frees stacks whose key is not in use (waits for the GPU first when something goes).
  void retain(const std::set<std::string> &keys);
  size_t count() const;
  void prepare(rhi::GraphicsCommandList &);
  // Inside a scene render pass. yaw in degrees, as editor placements store it.
  void draw(rhi::GraphicsCommandList &, const float *viewProj, const std::string &key, Vec3 position, float yaw,
            float scale, float shade);
};
} // namespace rme::stack
