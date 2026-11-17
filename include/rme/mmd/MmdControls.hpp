#pragma once
#include "rme/mmd/MmdModel.hpp"
#include <map>
#include <optional>
#include <span>
namespace rme::mmd
{
// Non-owning model bindings. Bound models must outlive the registry's use.
class ControlObjects
{
    struct Object
    {
        Model *model = nullptr;
        bool visible = true;
        std::map<std::string, std::vector<float>> values;
    };
    std::map<std::string, Object> objects;

  public:
    void bindModel(const std::string &name, Model &);
    void setVisible(const std::string &name, bool);
    void setValue(const std::string &name, const std::string &item, std::span<const float>);
    std::optional<std::vector<float>> resolve(const std::string &name, const std::string &item,
                                              const std::string &kind) const;
};
} // namespace rme::mmd
