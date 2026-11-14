#pragma once
#include <algorithm>
#include <cmath>
namespace rme {
class FixedStep {
    double accumulator_=0;
public:
    static constexpr double step=1.0/120.0;
    double droppedSeconds=0;
    template<class Tick> unsigned advance(double elapsed,Tick tick) {
        if(!std::isfinite(elapsed) || elapsed<0) return 0;
        double accepted=std::min(elapsed,0.25);
        droppedSeconds+=elapsed-accepted;
        accumulator_+=accepted;
        unsigned count=0;
        while(accumulator_+1e-12>=step && count<8) {
            tick(float(step));accumulator_-=step;++count;
        }
        if(accumulator_>=step) {
            double retained=std::fmod(accumulator_,step);
            droppedSeconds+=accumulator_-retained;accumulator_=retained;
        }
        return count;
    }
};
} // namespace rme
