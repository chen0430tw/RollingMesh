#include "rme/physics/ElasticSurface.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::physics::tmamts;
void check(bool v, const char *s)
{
    if (!v)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
std::vector<Vertex> verts(std::initializer_list<Vec3> list)
{
    std::vector<Vertex> v;
    for (auto p : list)
    {
        Vertex x;
        x.position = p;
        v.push_back(x);
    }
    return v;
}
int main()
{
    try
    {
        auto quad = verts({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}});
        std::vector<uint32_t> ids{0, 1, 2, 2, 1, 3};
        std::array<Vec3, 4> h{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {.2f, -.7f, .4f}}};
        auto ev = evaluateHinge(h);
        auto collapsed = h;
        collapsed[2] = collapsed[0];
        check(!evaluateHinge(collapsed).valid, "collapsed hinge returns an explicit invalid result");
        check(ev.valid, "signed curvature valid");
        double error = 0;
        for (int i = 0; i < 4; ++i)
            for (int k = 0; k < 3; ++k)
            {
                auto a = h, b = h;
                float *ap = k == 0 ? &a[i].x : k == 1 ? &a[i].y : &a[i].z;
                float *bp = k == 0 ? &b[i].x : k == 1 ? &b[i].y : &b[i].z;
                *ap += .001f;
                *bp -= .001f;
                double d = (evaluateHinge(a).angle - evaluateHinge(b).angle) / .002, g = k == 0   ? ev.gradient[i].x
                                                                                         : k == 1 ? ev.gradient[i].y
                                                                                                  : ev.gradient[i].z;
                error = std::max(error, std::abs(d - g));
            }
        std::cout << "gradient error=" << error << std::endl;
        check(error < 1e-4, "analytic derivative vs finite differences");
        auto moved = h;
        for (auto &p : moved)
            p = {-p.z + 3, p.y + 4, p.x - 2};
        check(std::abs(evaluateHinge(moved).angle - ev.angle) < 1e-6, "curvature rigid invariance");
        ElasticConfig cfg;
        cfg.gravity = {};
        cfg.selfCollision = false;
        cfg.damping = 15;
        cfg.iterations = 16;
        cfg.substeps = 2;
        cfg.stretchCompliance = 1e-8;
        cfg.bendCompliance = 1e-7;
        ElasticSurface shell(quad, ids, cfg);
        check(shell.statistics().boundaryEdges == 4 && shell.statistics().hinges == 1,
              "free open boundary and interior curvature hinge");
        shell.setMobility(std::array<float, 4>{0, 0, 0, 1});
        auto folded = quad;
        folded[3].position = {.5f, .5f, .70710678f};
        shell.reset(folded);
        for (int i = 0; i < 90; ++i)
            shell.step(1. / 120, quad);
        std::cout << "fold recovery z=" << shell.vertices()[3].position.z
                  << " strain=" << shell.statistics().membraneError
                  << " curvature=" << shell.statistics().curvatureError << std::endl;
        check(std::abs(shell.vertices()[3].position.z) < .02 && shell.statistics().membraneError < .01,
              "curvature restores isometric fold");
        check(length(shell.vertices()[0].position - quad[0].position) == 0, "pins remain exact");
        auto no = cfg;
        no.bendCompliance = INFINITY;
        ElasticSurface free(quad, ids, no);
        free.setMobility(std::array<float, 4>{0, 0, 0, 1});
        free.reset(folded);
        for (int i = 0; i < 90; ++i)
            free.step(1. / 120, quad);
        std::cout << "bend ablation z=" << free.vertices()[3].position.z << std::endl;
        check(std::abs(free.vertices()[3].position.z) > .2, "removing curvature leaves fold");
        auto stretched = quad;
        stretched[3].position = {1.4f, 1.2f, 0};
        ElasticSurface strain(quad, ids, cfg);
        strain.setMobility(std::array<float, 4>{0, 0, 0, 1});
        strain.reset(stretched);
        for (int i = 0; i < 45; ++i)
            strain.step(1. / 120, quad);
        check(strain.statistics().membraneError < .01, "metric restores stretch and shear");
        auto deg = verts({{0, 0, 0}, {1, 0, 0}, {2, 0, 0}});
        ElasticSurface ds(deg, std::array<uint32_t, 3>{0, 1, 2}, cfg);
        ds.step(1. / 120, deg);
        check(ds.statistics().skippedFaces == 1, "degenerate face explicitly skipped");
        bool rejected = false;
        try
        {
            ElasticSurface bad(quad, std::array<uint32_t, 6>{0, 1, 2, 1, 2, 3}, cfg);
        }
        catch (const std::invalid_argument &)
        {
            rejected = true;
        }
        check(rejected, "inconsistent winding rejected");
        auto layers =
            verts({{-.5f, -.5f, .02f}, {.5f, -.5f, .02f}, {0, .5f, .02f}, {-1, -1, 0}, {1, -1, 0}, {0, 1, 0}});
        std::vector<uint32_t> li{0, 1, 2, 3, 4, 5};
        auto cc = cfg;
        cc.selfCollision = true;
        cc.substeps = 1;
        cc.thickness = .005;
        cc.damping = 0;
        ElasticSurface contact(layers, li, cc);
        contact.setMobility(std::array<float, 6>{1, 1, 1, 0, 0, 0});
        std::vector<Vec3> vel(6);
        for (int i = 0; i < 3; ++i)
            vel[i] = {0, 0, -10};
        contact.setVelocities(vel);
        contact.step(.01, layers);
        for (int i = 0; i < 3; ++i)
            check(contact.vertices()[i].position.z >= .0049, "swept feature prevents fast layer crossing");
        check(contact.statistics().contacts > 0 && !contact.statistics().contactBudgetExceeded,
              "contact independent of adjacency");
        auto symmetric = layers;
        for (int i = 3; i < 6; ++i)
            symmetric[i].position = layers[i - 3].position - Vec3{0, 0, .04f};
        ElasticSurface mutual(symmetric, li, cc);
        std::vector<Vec3> mv(6);
        for (int i = 0; i < 3; ++i)
        {
            mv[i] = {0, 0, -3};
            mv[i + 3] = {0, 0, 3};
        }
        mutual.setVelocities(mv);
        mutual.step(.01, symmetric);
        double mean = 0;
        for (auto v : mutual.vertices())
            mean += v.position.z;
        check(std::abs(mean) < 1e-5 && mutual.statistics().contacts > 0,
              "mass-weighted two-sided contact preserves center of mass");
        ElasticSurface ob(quad, ids, cc);
        auto plane = verts({{-2, -2, -.01f}, {2, -2, -.01f}, {0, 3, -.01f}});
        ob.setObstacle(plane, std::array<uint32_t, 3>{0, 1, 2});
        std::vector<Vec3> ov(4, Vec3{0, 0, -4});
        ob.setVelocities(ov);
        ob.step(.01, quad);
        std::cout << "obstacle penetration=" << ob.statistics().penetration << std::endl;
        check(ob.statistics().contacts > 0 && ob.statistics().penetration < 1e-4,
              "external triangle obstacle constraint");

        // Edge/edge crossing with all six vertices outside the opposing face.
        auto edges = verts({{-1, 0, .02f}, {1, 0, .02f}, {-1, -1, .02f}, {0, -1, 0}, {0, 1, 0}, {1, 1, 0}});
        ElasticSurface edgeContact(edges, li, cc);
        edgeContact.setMobility(std::array<float, 6>{1, 1, 1, 0, 0, 0});
        edgeContact.setVelocities(vel);
        edgeContact.step(.01, edges);
        check(edgeContact.statistics().contacts > 0 && edgeContact.statistics().penetration < 1e-4,
              "edge/edge-only swept intersection response");
        auto curved = quad;
        curved[3].position = {.5f, .5f, .70710678f};
        ElasticSurface curvedRest(curved, ids, cfg);
        curvedRest.setMobility(std::array<float, 4>{0, 0, 0, 1});
        curvedRest.step(.01, curved);
        check(curvedRest.statistics().curvatureError < 1e-4,
              "nonzero rest curvature is preserved rather than flattened");
        auto filteredCfg = cc;
        filteredCfg.restFilterDistance = .05;
        ElasticSurface filtered(layers, li, filteredCfg);
        filtered.setMobility(std::array<float, 6>{1, 1, 1, 0, 0, 0});
        filtered.setVelocities(vel);
        filtered.step(.01, layers);
        check(filtered.statistics().restFiltered > 0 && filtered.statistics().contacts == 0,
              "explicit rest exclusion is observable and does not pretend to enforce excluded contacts");
        auto cappedCfg = cc;
        cappedCfg.contactBudget = 1;
        ElasticSurface capped(layers, li, cappedCfg);
        capped.setVelocities(std::vector<Vec3>{{0, 0, -10}, {0, 0, -10}, {0, 0, -10}, {}, {}, {}});
        capped.step(.01, layers);
        check(capped.statistics().contactBudgetExceeded, "contact budget exhaustion is reported");
        bool invalid = false;
        try
        {
            auto bad = cfg;
            bad.density = 0;
            ElasticSurface s(quad, ids, bad);
        }
        catch (const std::invalid_argument &)
        {
            invalid = true;
        }
        check(invalid, "invalid material data rejected");
        ElasticOptions options;
        check(options.parse("--elastic-material=2") && options.enabled && options.material == 2, "material CLI");
        check(options.parse("--elastic-bend=0.0001") && options.config.bendCompliance == .0001,
              "curvature compliance CLI");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "FAIL " << e.what() << std::endl;
        return 1;
    }
}
