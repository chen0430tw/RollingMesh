#include "rme/mmd/MmdModel.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
using namespace rme;
int main(int argc, char **argv)
{
    try
    {
        if (argc < 2)
            throw std::invalid_argument("elastic_probe model.pmx [motion.vmd] [material=-1] [steps=10] [self=1]");
        mmd::Model model(argv[1]), reference(argv[1]);
        if (argc > 2 && std::string(argv[2]) != "none")
        {
            model.loadMotion(argv[2]);
            reference.loadMotion(argv[2]);
        }
        for (auto &s : model.surfaces())
            std::cout << "material=" << s.material << " triangles=" << s.indexCount / 3
                      << " texture=" << model.materials()[s.material].texture << '\n';
        int material = argc > 3 ? std::stoi(argv[3]) : -1, steps = argc > 4 ? std::stoi(argv[4]) : 10;
        physics::tmamts::ElasticOptions options;
        options.config.selfCollision = argc > 5 ? std::stoi(argv[5]) != 0 : true;
        model.enableElastic(options.config, material);
        double maxDelta = 0, totalMs = 0;
        for (int i = 0; i < steps; ++i)
        {
            reference.advance(1.f / 60, false);
            auto t = std::chrono::steady_clock::now();
            model.advance(1.f / 60, false);
            totalMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            for (size_t j = 0; j < model.vertices().size(); ++j)
            {
                auto p = model.vertices()[j].position;
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                    throw std::runtime_error("nonfinite");
                maxDelta = std::max(maxDelta, double(length(p - reference.vertices()[j].position)));
            }
        }
        const auto &s = *model.elasticStatistics();
        std::cout << "ELASTIC_PROBE max_delta=" << maxDelta << " cpu_ms_per_frame=" << totalMs / steps
                  << " membrane=" << s.membraneError << " curvature=" << s.curvatureError << " contacts=" << s.contacts
                  << " capped=" << s.contactBudgetExceeded << " ccd_limits=" << s.conservativeLimits
                  << " rest_filtered=" << s.restFiltered << " penetration=" << s.penetration << std::endl;
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
