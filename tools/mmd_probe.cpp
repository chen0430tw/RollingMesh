#include "rme/mmd/MmdModel.hpp"
#include <cmath>
#include <algorithm>
#include <iostream>
int main(int argc, char **argv)
{
    try
    {
        if (argc < 2)
            return 1;
        rme::mmd::Model m(argv[1]);
        if (argc > 2)
            m.loadMotion(argv[2]);
        for (int i = 0; i < 120; ++i)
            m.advance(1.f / 60);
        float minU=1e9f,maxU=-1e9f,minV=1e9f,maxV=-1e9f;
        for(auto& v:m.vertices()){minU=std::min(minU,v.uv.x);maxU=std::max(maxU,v.uv.x);minV=std::min(minV,v.uv.y);maxV=std::max(maxV,v.uv.y);}
        std::cout<<"UV range "<<minU<<","<<maxU<<" / "<<minV<<","<<maxV<<"\n";
        auto stats = m.statistics();
        std::cout << "MMD_PROBE PASS bones=" << stats.bones << " rigidBodies=" << stats.rigidBodies
                  << " duration=" << m.duration() << "\n";
        for (auto &mat : m.materials())
            std::cout << "texture=" << mat.texture << " toon=" << mat.toon << " sphere=" << mat.sphere << "\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
