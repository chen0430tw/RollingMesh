#include "rme/live2d/Live2DModel.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using rme::live2d::Model;
void require(bool ok, const char *text)
{
    if (!ok)
        throw std::runtime_error(text);
}
double difference(const std::vector<float> &a, const std::vector<float> &b)
{
    double n = 0;
    for (size_t i = 0; i < a.size(); ++i)
        n += std::abs(a[i] - b[i]);
    return n;
}
int main()
{
    try
    {
        std::string path = std::string(RME_CUBISM_RESOURCE_DIR) + "/Haru/Haru.model3.json";
        Model baseline(path), expression(path), physics(path), alternate(path);
        require(!baseline.vertices().empty() && !baseline.masks().empty(), "sample geometry/masks missing");
        require(baseline.motionCount() > 1 && baseline.expressionCount() > 0, "sample motions/expressions missing");
        auto initial = baseline.vertices();
        expression.expression(1);
        alternate.motion(1);
        double expressionDelta = 0, physicsDelta = 0, movement = 0, motionDelta = 0;
        for (int frame = 0; frame < 150; ++frame)
        {
            float x = .4f * std::sin(frame * .075f), y = .2f * std::cos(frame * .06f);
            baseline.update(1.f / 60, x, y, false);
            expression.update(1.f / 60, x, y, false);
            physics.update(1.f / 60, x, y, true);
            alternate.update(1.f / 60, x, y, false);
            motionDelta = std::max(motionDelta, difference(baseline.parameters(), alternate.parameters()));
            expressionDelta = std::max(expressionDelta, difference(baseline.parameters(), expression.parameters()));
            physicsDelta = std::max(physicsDelta, difference(baseline.parameters(), physics.parameters()));
            for (size_t i = 0; i < initial.size(); ++i)
            {
                auto &v = baseline.vertices()[i];
                require(std::isfinite(v.x) && std::isfinite(v.y), "non-finite Live2D vertex");
                movement += std::abs(v.x - initial[i].x) + std::abs(v.y - initial[i].y);
            }
        }
        std::cout << "motion=" << movement << " expression=" << expressionDelta << " physics=" << physicsDelta << "\n";
        require(motionDelta > .01, "motion selection did not affect parameters");
        require(movement > .01, "animation did not deform vertices");
        require(expressionDelta > .01, "expression did not affect parameters");
        require(physicsDelta > .01, "physics did not affect parameters");
        baseline.motion(1);
        baseline.update(1.f / 60);
        std::cout << "Live2D actual SDK: vertex motion=" << movement << " expression delta=" << expressionDelta
                  << " physics delta=" << physicsDelta << " PASS\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
