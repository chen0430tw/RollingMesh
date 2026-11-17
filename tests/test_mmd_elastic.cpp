#include "rme/mmd/MmdModel.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace rme;
void check(bool v, const char *s)
{
    if (!v)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
int main()
{
    try
    {
        std::string path = std::string(RME_MMD_FIXTURE_DIR) + "/triangle.pmx";
        mmd::Model actor(path), reference(path);
        physics::tmamts::ElasticConfig cfg;
        cfg.selfCollision = false;
        cfg.substeps = 2;
        actor.enableElastic(cfg, 0);
        actor.advance(.02f, false);
        reference.advance(.02f, false);
        check(actor.vertices()[0].position.y < reference.vertices()[0].position.y - .001,
              "post-skin elastic result reaches renderer vertices");
        check(actor.boneTransform(0) == reference.boneTransform(0),
              "elastic correction leaves skeleton transform unchanged");
        actor.reset();
        check(length(actor.vertices()[0].position - reference.vertices()[0].position) < 1e-6,
              "reset clears secondary deformation history");
        actor.place({2, 0, 1}, 2.5f);
        check(actor.elasticStatistics() != nullptr, "placement rebuilds elastic reference instead of disabling it");
        actor.advance(.02f, false);
        actor.disableElastic();
        check(!actor.elasticStatistics(), "elastic feature can be removed explicitly");
        actor.advance(.02f, false);
        check(std::isfinite(actor.vertices()[0].position.y), "normal animation survives disable");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
