#include "rme/platform/OrbitCamera.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::preview;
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
        auto o = Options::character();
        check(o.parse("--preview") && o.enabled, "preview enable");
        check(o.parse("--preview-only") && o.only, "standalone preview");
        check(o.parse("--preview=0") && !o.only && !o.enabled, "disable overrides standalone");
        check(o.parse("--preview-size=800x600") && o.width == 800 && o.height == 600, "strict extent parser");
        check(o.parse("--preview-target=2,1,-3"), "target parser");
        check(o.parse("--preview-camera=front"), "camera preset");
        o.parse("--preview-distance=5");
        o.parse("--preview-fov=60");
        OrbitCamera cam(o.camera);
        check(length(cam.eye() - Vec3{2, 1, 2}) < 1e-5, "front camera looks at configured target");
        cam.rotate(120, 20);
        check(length(cam.eye() - Vec3{2, 1, 2}) > 1, "mouse orbit changes eye");
        check(std::abs(length(cam.eye() - cam.state().target) - 5) < 1e-5, "orbit preserves distance");
        auto s = cam.state();
        cam.pan(80, 30, 600);
        check(length(cam.state().target - s.target) > .1f, "screen-plane pan moves target");
        cam.zoom(1);
        check(cam.state().distance < 5, "wheel zoom");
        cam.reset();
        check(length(cam.eye() - Vec3{2, 1, 2}) < 1e-5, "reset restores configured CLI camera");
        for (int i = 0; i < 100; ++i)
            cam.rotate(1e5f, 1e5f);
        check(std::isfinite(cam.eye().x) && std::abs(cam.state().pitch) < 1.56f,
              "pole clamp avoids singular up vector");
        cam.zoom(10000);
        check(cam.state().distance >= .15f, "zoom near clamp");
        cam.zoom(-10000);
        check(cam.state().distance <= 1000, "zoom far clamp");
        // Animation keys may hold any number: limited() brings each one to a view set() accepts.
        for (float wild : {-1e9f, -1.f, 0.f, .05f, 3.f, 1e9f, INFINITY, NAN})
        {
            CameraState k;
            k.target = {wild, wild, wild};
            k.yaw = k.pitch = k.distance = k.fov = wild;
            cam.set(k.limited());
            check(std::isfinite(cam.eye().x) && cam.state().distance >= .15f, "any key value gives a valid view");
        }
        CameraState lens;
        lens.fov = .04f;
        check(std::abs(lens.limited().fov * 57.29578f - 5) < 1e-3f, "a too narrow key stops at 5 degrees");
        lens.fov = .5f;
        lens.distance = 24;
        check(lens.limited().fov == .5f && lens.limited().distance == 24 && lens.limited().yaw == lens.yaw,
              "a view within range is left alone");
        for (auto bad : {"--preview=2", "--preview-pitch=90", "--preview-yaw=nan", "--preview-target=1,2",
                         "--preview-target=1,2,3,4", "--preview-size=10x10", "--preview-size=800x600junk",
                         "--preview-camera=unknown", "--preview-distance=-1"})
        {
            bool rejected = false;
            try
            {
                auto x = Options{};
                x.parse(bad);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            check(rejected, bad);
        }
        check(!o.parse("--unrelated"), "unrelated arguments remain available to engine");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
