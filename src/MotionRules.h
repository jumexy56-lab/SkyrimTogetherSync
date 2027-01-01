#pragma once
#include <algorithm>
#include <cmath>

namespace TS::MotionRules {
    constexpr float pi=3.14159265358979323846f;
    inline float Alpha(float elapsedMs,float durationMs=90.f) {
        return durationMs>0.f ? std::clamp(elapsedMs/durationMs,0.f,1.f) : 1.f;
    }
    inline float Angle(float a,float b,float t) {
        return a + std::remainder(b-a,2.f*pi)*std::clamp(t,0.f,1.f);
    }
    inline float Axis(float a,float b,float t) {
        return std::lerp(a,b,std::clamp(t,0.f,1.f));
    }
}
