#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace hp2 {
#if defined(__SWITCH__) && !defined(__SWITCH2__) && defined(HP2_ENABLE_DEKO3D)
inline constexpr bool nativeCarSunShadowUsesVertexFade=true;
#else
inline constexpr bool nativeCarSunShadowUsesVertexFade=false;
#endif
// The PAL gradient has alpha 127 at its centre and 113 at the inner feather
// boundary (U=.155), in GS 128-unit alpha. Preserve those levels but make the
// expanded outer edge exactly transparent. RGB is black for untextured blending.
constexpr std::array<std::uint32_t,3> carSunShadowFadeColors(std::uint32_t alpha) noexcept
{
    alpha=alpha>255u ? 255u:alpha;
    return {{((alpha*127u)>>7u)<<24u,((alpha*113u)>>7u)<<24u,0u}};
}
// Expand a sun-shadow edge along its sampled road plane. Retaining the old Z
// after expanding X/Y can put the feather below an uphill/banked road.
inline std::array<float,4> featherCarShadowPoint(const std::array<float,4>& point,
    const std::array<float,4>& center,const std::array<float,4>& normal,float scale) noexcept
{
    auto outer=point;
    outer[0]=scale*(point[0]-center[0])+center[0];
    outer[1]=scale*(point[1]-center[1])+center[1];
    if(std::isfinite(normal[0]) && std::isfinite(normal[1]) && std::isfinite(normal[2]) &&
        std::fabs(normal[2])>0.0001f) {
        const float height=point[2]-((outer[0]-point[0])*normal[0]+
            (outer[1]-point[1])*normal[1])/normal[2];
        if(std::isfinite(height))outer[2]=height;
    }
    return outer;
}
}
