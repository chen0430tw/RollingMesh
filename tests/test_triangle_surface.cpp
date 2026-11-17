#include "rme/physics/TriangleSurface.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
using namespace rme;
using namespace rme::physics::tmamts;
void check(bool v, const char *name)
{
    if (!v)
        throw std::runtime_error(name);
    std::cout << "PASS " << name << std::endl;
}
std::vector<Vertex> vertices(std::initializer_list<Vec3> p)
{
    std::vector<Vertex> v;
    for (auto x : p)
    {
        Vertex a;
        a.position = x;
        v.push_back(a);
    }
    return v;
}
int main()
{
    try
    {
        std::array<Vec3, 3> a{{{0, 0, 0}, {2, 0, 0}, {0, 3, 0}}};
        auto metric = measure(a);
        check(metric.gram == std::array<double, 4>{4, 0, 0, 9} && metric.area == 3,
              "Gram matrix and area match analytic right triangle");
        auto v = vertices({a[0], a[1], a[2]});
        std::vector<uint32_t> ids{0, 1, 2};
        TriangleSurface surface(v, ids);
        for (auto &p : v)
        {
            auto x = p.position;
            p.position = {-x.z + 4, x.y + 2, x.x + 3};
        }
        surface.update(v);
        check(surface.metrics()[0].current.gram == metric.gram && *surface.metrics()[0].areaRatio == 1,
              "rigid rotation and translation preserve metric and area ratio");
        v = vertices({{0, 0, 0}, {2, 0, 0}, {1, 3, 0}});
        surface.update(v);
        check(surface.metrics()[0].current.area == 3 && surface.metrics()[0].current.gram[1] == 2 &&
                  *surface.metrics()[0].areaRatio == 1,
              "equal area shear still changes the metric");
        v = vertices({{0, 0, 0}, {4, 0, 0}, {0, 6, 0}});
        surface.update(v);
        check(*surface.metrics()[0].areaRatio == 4, "uniform scale two produces area ratio four");
        v = vertices({{0, 0, 0}, {1, 0, 0}, {2, 0, 0}});
        surface.update(v);
        check(!surface.metrics()[0].current.nondegenerate && *surface.metrics()[0].areaRatio == 0,
              "collapse to a segment gives zero area without division by zero");
        TriangleSurface degenerate(v, ids);
        check(!degenerate.metrics()[0].areaRatio.has_value(), "degenerate reference has no defined area ratio");
        auto square = vertices({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}});
        std::vector<uint32_t> quad{0, 1, 2, 2, 1, 3};
        TriangleSurface adjacency(square, quad);
        check(adjacency.adjacency().offsets == std::vector<uint32_t>{0, 1, 2} &&
                  adjacency.adjacency().neighbors == std::vector<uint32_t>{1, 0} &&
                  adjacency.adjacency().areaCoupling[0] == .5,
              "sparse shared-edge adjacency and area weighting");
        for (auto &p : square)
            p.position.x *= 2;
        adjacency.update(square);
        check(adjacency.adjacency().areaCoupling[0] == 1, "area coupling updates with deformation");
        std::vector<double> zeroWeights(adjacency.adjacency().weights.size(), 0);
        adjacency.setCouplingWeights(zeroWeights);
        check(std::all_of(adjacency.adjacency().areaCoupling.begin(), adjacency.adjacency().areaCoupling.end(),
                          [](double v) { return v == 0; }),
              "explicit zero coupling does not fabricate a material force");
        std::array<Vec3, 3> t{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}},
            u{{{.25f, .25f, 0}, {1.25f, .25f, 0}, {.25f, 1.25f, 0}}};
        auto hit = intersect(t, u);
        check(hit && std::abs(hit->overlapArea - .125) < 1e-12,
              "coplanar triangle intersection computes actual overlap area");
        u = {{{.9f, .9f, 0}, {1.9f, .9f, 0}, {.9f, 1.9f, 0}}};
        check(!intersect(t, u), "overlapping AABBs do not imply triangle contact");
        u = {{{1, 0, 0}, {2, 0, 0}, {1, 1, 0}}};
        hit = intersect(t, u);
        check(hit && hit->overlapArea == 0, "vertex touching is a zero-area contact");
        u = {{{.2f, .2f, -1}, {.2f, .2f, 1}, {.2f, .8f, 0}}};
        check(intersect(t, u) && intersect(u, t), "noncoplanar triangles collide symmetrically");
        u = {{{.2f, .2f, -1}, {.2f, .2f, 1}, {.2f, .2f, 1}}};
        check(intersect(t, u).has_value(), "degenerate segment crossing face interior is detected");
        auto disconnected = vertices({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {.2f, .2f, -1}, {.2f, .2f, 1}, {.2f, .8f, 0}});
        std::vector<uint32_t> two{0, 1, 2, 3, 4, 5};
        TriangleSurface self(disconnected, two);
        check(self.adjacency().neighbors.empty() && self.contacts(self).contacts.size() == 1,
              "nonadjacent faces contact independently of adjacency matrix");
        auto moving = vertices({{-1, -1, -1}, {1, -1, -1}, {0, 1, -1}});
        TriangleSurface swept(moving, ids);
        for (auto &p : moving)
            p.position.z = 1;
        swept.update(moving);
        auto sphere = swept.sweepSphere({0, 0, 0}, {0, 0, 0}, .01f);
        check(sphere.hit && !sphere.limited && std::abs(sphere.time - .495) < 1e-4 && sphere.endPoint.z == 1,
              "moving triangle sweeps through stationary sphere between endpoints");
        swept.commit();
        check(!swept.sweepSphere({0, 0, 0}, {0, 0, 0}, .01f).hit,
              "committing pose advances motion baseline without replaying previous movement");
        auto face = vertices({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        TriangleSurface edge(face, ids);
        check(edge.sweepSphere({-.005f, .5f, 1}, {-.005f, .5f, -1}, .01f).hit,
              "sphere sweep includes triangle edge radius");
        check(edge.sweepSphere({-.005f, -.005f, 1}, {-.005f, -.005f, -1}, .01f).hit,
              "sphere sweep includes triangle vertex radius");
        check(edge.sweepSphere({.2f, .2f, 10}, {.2f, .2f, -10}, .001f).hit,
              "high-speed sweep does not skip a thin triangle");
        std::mt19937 random(137);
        std::uniform_real_distribution<float> coordinate(-2, 2);
        std::vector<Vertex> soup;
        std::vector<uint32_t> soupIds;
        std::vector<std::unique_ptr<TriangleSurface>> brute;
        for (int faceId = 0; faceId < 32; ++faceId)
        {
            auto points = vertices({{coordinate(random), coordinate(random), coordinate(random)},
                                    {coordinate(random), coordinate(random), coordinate(random)},
                                    {coordinate(random), coordinate(random), coordinate(random)}});
            brute.push_back(std::make_unique<TriangleSurface>(points, ids));
            for (auto point : points)
            {
                soupIds.push_back(uint32_t(soup.size()));
                soup.push_back(point);
            }
        }
        TriangleSurface accelerated(soup, soupIds);
        bool accelerationValid = true;
        for (int sample = 0; sample < 100; ++sample)
        {
            Vec3 from{coordinate(random), coordinate(random), coordinate(random)},
                to{coordinate(random), coordinate(random), coordinate(random)};
            auto fast = accelerated.sweepSphere(from, to, .02f);
            SphereContact slow;
            for (auto &triangle : brute)
            {
                auto candidate = triangle->sweepSphere(from, to, .02f);
                if (candidate.hit && (!slow.hit || candidate.time < slow.time))
                    slow = candidate;
            }
            accelerationValid &= fast.hit == slow.hit && (!fast.hit || std::abs(fast.time - slow.time) < 1e-5f);
        }
        check(accelerationValid, "randomized BVH sweeps match exhaustive triangle queries");
        bool rejected = false;
        try
        {
            std::vector<uint32_t> bad{0, 1, 8};
            TriangleSurface invalid(face, bad);
        }
        catch (const std::exception &)
        {
            rejected = true;
        }
        check(rejected, "invalid mesh indices rejected");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
