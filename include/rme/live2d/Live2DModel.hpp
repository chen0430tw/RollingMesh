#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace rme::live2d
{
struct Vertex
{
    float x, y, u, v;
};
struct Drawable
{
    uint32_t firstIndex = 0, indexCount = 0, firstVertex = 0, vertexCount = 0, texture = 0;
    int order = 0, mask = -1, blend = 0;
    bool visible = false, inverted = false, cull = false;
    float opacity = 1;
    std::array<float, 4> multiply{1, 1, 1, 1}, screen{0, 0, 0, 0};
};
struct TextureData
{
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels;
};
class Model
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Model(const std::string &model3);
    ~Model();
    Model(const Model &) = delete;
    Model &operator=(const Model &) = delete;
    void update(float dt, float lookX = 0, float lookY = 0, bool physics = true);
    void motion(uint32_t);
    void expression(uint32_t);
    uint32_t motionCount() const;
    uint32_t expressionCount() const;
    const std::vector<Vertex> &vertices() const;
    const std::vector<uint16_t> &indices() const;
    const std::vector<Drawable> &drawables() const;
    const std::vector<std::vector<uint32_t>> &masks() const;
    const std::vector<TextureData> &textures() const;
    std::array<float, 4> bounds() const;
    std::vector<float> parameters() const;
};
} // namespace rme::live2d
