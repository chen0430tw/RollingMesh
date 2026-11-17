#include "rme/mmd/MmdControls.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
namespace rme::mmd
{
namespace
{
std::string key(std::string name)
{
    for (auto &c : name)
        if (static_cast<unsigned char>(c) < 128)
            c = char(std::tolower(static_cast<unsigned char>(c)));
    return name;
}
} // namespace
void ControlObjects::bindModel(const std::string &name, Model &model)
{
    if (name.empty())
        throw std::invalid_argument("empty MME object name");
    objects[key(name)].model = &model;
}
void ControlObjects::setVisible(const std::string &name, bool visible)
{
    objects[key(name)].visible = visible;
}
void ControlObjects::setValue(const std::string &name, const std::string &item, std::span<const float> value)
{
    if (name.empty() || value.empty() || value.size() > 16)
        throw std::invalid_argument("invalid control value");
    for (float v : value)
        if (!std::isfinite(v))
            throw std::invalid_argument("nonfinite control value");
    auto &object = objects[key(name)];
    if (object.model && value.size() == 1)
    {
        auto index = object.model->findMorph(item);
        if (index >= 0)
        {
            object.model->setMorph(uint32_t(index), value[0]);
            object.model->advance(0, false);
            object.values.erase(item);
            return;
        }
    }
    object.values[item] = {value.begin(), value.end()};
}
std::optional<std::vector<float>> ControlObjects::resolve(const std::string &name, const std::string &item,
                                                          const std::string &kind) const
{
    auto found = objects.find(key(name));
    if (found == objects.end())
        return {};
    auto &object = found->second;
    if (auto value = object.values.find(item); value != object.values.end())
        return value->second;
    auto identity = []() {
        std::vector<float> m(16);
        for (int i = 0; i < 4; ++i)
            m[i * 5] = 1;
        return m;
    };
    auto matrix = identity();
    if (object.model)
    {
        auto m = object.model->worldTransform();
        matrix.assign(m.begin(), m.end());
    }
    if (item.empty())
    {
        if (kind == "bool")
            return std::vector<float>{object.visible ? 1.f : 0.f};
        if (kind == "matrix")
            return matrix;
        if (kind == "float")
            return std::vector<float>{std::sqrt(matrix[0] * matrix[0] + matrix[1] * matrix[1] + matrix[2] * matrix[2])};
        return std::vector<float>{matrix[12], matrix[13], matrix[14], 1};
    }
    if (item == "X" || item == "Y" || item == "Z")
        return std::vector<float>{matrix[12 + (item == "X" ? 0 : item == "Y" ? 1 : 2)]};
    if (item == "XYZ")
        return std::vector<float>{matrix[12], matrix[13], matrix[14], 1};
    if (item == "Rx" || item == "Ry" || item == "Rz" || item == "Rxyz")
    {
        float scale = std::sqrt(matrix[0] * matrix[0] + matrix[1] * matrix[1] + matrix[2] * matrix[2]);
        if (scale <= 1e-8f)
            return {};
        constexpr float degrees = 57.295779513f;
        float x = std::asin(std::clamp(-matrix[9] / scale, -1.f, 1.f)) * degrees,
              y = std::atan2(matrix[8], matrix[10]) * degrees, z = std::atan2(matrix[1], matrix[5]) * degrees;
        if (item == "Rxyz")
            return std::vector<float>{x, y, z, 0};
        return std::vector<float>{item == "Rx" ? x : item == "Ry" ? y : z};
    }
    if (item == "Tr")
        return std::vector<float>{1};
    if (item == "Si")
        return std::vector<float>{std::sqrt(matrix[0] * matrix[0] + matrix[1] * matrix[1] + matrix[2] * matrix[2])};
    if (!object.model)
        return {};
    if (kind == "float")
    {
        int index = object.model->findMorph(item);
        if (index >= 0)
            return std::vector<float>{object.model->morphWeight(uint32_t(index))};
    }
    else if (kind == "float3" || kind == "float4" || kind == "matrix")
    {
        int index = object.model->findBone(item);
        if (index >= 0)
        {
            auto &m = object.model->boneTransform(uint32_t(index));
            if (kind == "matrix")
                return std::vector<float>(m.begin(), m.end());
            return std::vector<float>{m[12], m[13], m[14], 1};
        }
    }
    return {};
}
} // namespace rme::mmd
