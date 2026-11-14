#include "rme/asset/AssetImport.hpp"
#include "rme/mmd/MmdModel.hpp"
#include <cstdio>
#include <exception>
namespace rme
{
Mesh loadMmdMesh(const std::string &path)
{
    try
    {
        mmd::Model model(path);
        Mesh mesh;
        mesh.vertices = model.vertices();
        for (size_t i = 0; i < model.indices().size(); i += 3)
            mesh.triangles.push_back({model.indices()[i], model.indices()[i + 1], model.indices()[i + 2], 0});
        return mesh;
    }
    catch (const std::exception &e)
    {
        std::fprintf(stderr, "[MMD] static import failed: %s: %s\n", path.c_str(), e.what());
        return {};
    }
}
} // namespace rme
