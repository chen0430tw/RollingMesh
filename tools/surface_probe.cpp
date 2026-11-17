#include "rme/mmd/MmdModel.hpp"
#include "rme/physics/TriangleSurface.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::physics::tmamts;
int main(int argc, char **argv)
{
    try
    {
        if (argc < 2)
            throw std::runtime_error("usage: surface_probe model.pmx [motion.vmd]");
        mmd::Model actor(argv[1]);
        if (argc > 2)
            actor.loadMotion(argv[2]);
        TriangleSurface surface(actor.vertices(), actor.indices());
        std::vector<double> times;
        for (int i = 0; i < 30; ++i)
        {
            actor.advance(1.f / 60, false);
            auto start = std::chrono::steady_clock::now();
            surface.update(actor.vertices());
            times.push_back(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            surface.commit();
        }
        std::sort(times.begin(), times.end());
        double area = 0;
        size_t degenerate = 0;
        for (auto &f : surface.metrics())
        {
            area += f.current.area;
            degenerate += !f.current.nondegenerate;
        }
        std::vector<Vertex> plane(3);
        plane[0].position = {-2, .9f, -2};
        plane[1].position = {2, .9f, -2};
        plane[2].position = {0, .9f, 2};
        std::vector<uint32_t> ids{0, 1, 2};
        TriangleSurface probe(plane, ids);
        auto contact = surface.contacts(probe, 4096, false);
        std::cout << "TM-AMTS faces=" << surface.metrics().size()
                  << " adjacency_entries=" << surface.adjacency().neighbors.size()
                  << " bvh_nodes=" << surface.gpuNodes().size() << " area=" << area << " degenerate=" << degenerate
                  << "\nrefit+metrics median_ms=" << times[times.size() / 2] << " min_ms=" << times.front()
                  << " max_ms=" << times.back()
                  << "\nanimated triangle/triangle plane contacts=" << contact.contacts.size()
                  << " truncated=" << contact.truncated << "\nupload_bytes_per_pose="
                  << surface.gpuTriangles().size() * sizeof(MotionTriangle) +
                         surface.gpuNodes().size() * sizeof(BvhNode)
                  << std::endl;
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
