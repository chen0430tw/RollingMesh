#include "rme/reflection/TPSR.hpp"
#include <iostream>
#include <iomanip>

int main() {
    using namespace rme;

    KReflectPacket K = makeDefaultTPSRPacket();
    Vec2 uv{0.42f, 0.38f};
    Vec2 center{0.42f, 0.38f};

    K.geo.normal = corneaNormalFromUV(uv);
    K.geo.viewDir = {0.0f, 0.0f, 1.0f};
    K.light.halfVec = normalize(K.light.lightDir + K.geo.viewDir);

    TPSRResult r = rasterTPSRIntensity(K, uv, center);

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "Raster-TPSR CPU reference\n";
    std::cout << "intensity = " << r.intensity << "\n";
    std::cout << "mask      = " << r.mask << "\n";
    std::cout << "dTri      = " << r.dTri << "\n";
    std::cout << "energy    = " << r.energy << "\n";
    std::cout << "edge      = " << r.edge << "\n";
    std::cout << "core      = " << r.core << "\n";
    std::cout << "spec      = " << r.spec << "\n";

    return r.intensity >= 0.0f ? 0 : 1;
}
