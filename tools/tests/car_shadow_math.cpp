#include "src/CarShadowMath.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

namespace {
using Point=std::array<float,4>;
bool near(float a,float b,float tolerance=0.00002f) {return std::fabs(a-b)<=tolerance;}
float road(float x,float y) {return 0.25f*x-0.125f*y+10.0f;}
}
int main()
{
    for(std::uint32_t opacity=0;opacity<=255;++opacity) {
        const auto colors=hp2::carSunShadowFadeColors(opacity);
        // No sun-shadow opacity may leave an opaque outer border or introduce
        // colour. The fill/feather share an identical alpha at their seam.
        assert(colors[2]==0);
        for(const auto color:colors)assert((color&0x00ffffffu)==0);
        const auto middle=colors[0]>>24u,edge=colors[1]>>24u;
        assert(edge<=middle && middle<=opacity);
        assert(middle==(opacity*127u)/128u && edge==(opacity*113u)/128u);
        float previous=static_cast<float>(edge);
        for(int sample=1;sample<=128;++sample) {
            const float alpha=static_cast<float>(edge)*(1.0f-static_cast<float>(sample)/128.0f);
            assert(alpha>=0.0f && alpha<=previous);previous=alpha;
        }
        assert(previous==0.0f);
    }
#if defined(__SWITCH__) && !defined(__SWITCH2__) && defined(HP2_ENABLE_DEKO3D)
    static_assert(hp2::nativeCarSunShadowUsesVertexFade,"Switch 1 native fade must be enabled");
#else
    static_assert(!hp2::nativeCarSunShadowUsesVertexFade,"Other render paths retain their authored gradient");
#endif
    constexpr float lift=0.06f;
    const Point center{{100.0f,200.0f,10.0f,0.0f}};
    const Point normal{{-0.25f,0.125f,1.0f,0.0f}};
    const Point inner{{102.0f,201.0f,road(102.0f,201.0f)+lift,0.0f}};
    const auto outer=hp2::featherCarShadowPoint(inner,center,normal,1.4f);
    // Regression: the unchanged inner height buried the outer feather on this
    // slope. Its corrected clearance must match the source's six-centimetre lift.
    assert(inner[2]-road(outer[0],outer[1])<0.0f);
    assert(near(outer[2]-road(outer[0],outer[1]),lift));
    assert(near(outer[0],1.4f*(inner[0]-center[0])+center[0]));
    assert(near(outer[1],1.4f*(inner[1]-center[1])+center[1]));
    assert(outer[3]==inner[3]);
    assert(hp2::featherCarShadowPoint(inner,center,normal,1.0f)==inner);
    for(float sign:{-3.0f,1.0f,7.0f}) {
        const Point scaled{{normal[0]*sign,normal[1]*sign,normal[2]*sign,0}};
        const auto same=hp2::featherCarShadowPoint(inner,center,scaled,1.4f);
        assert(near(same[2],outer[2]));
    }
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    for(const Point invalid:{Point{{0,0,0,0}},Point{{1,0,0.000001f,0}},Point{{nan,0,1,0}},Point{{0,inf,1,0}}})
        assert(hp2::featherCarShadowPoint(inner,center,invalid,1.4f)[2]==inner[2]);
    for(int x=-6;x<=6;++x)for(int y=-6;y<=6;++y)for(int slope=-4;slope<=4;++slope) {
        const Point n{{slope*0.13f,-slope*0.07f,1.0f,0}};
        const Point p{{center[0]+x*0.4f,center[1]+y*0.4f,13.0f,1.0f}};
        const auto edge=hp2::featherCarShadowPoint(p,center,n,1.3f);
        const float distance=(edge[0]-p[0])*n[0]+(edge[1]-p[1])*n[1]+(edge[2]-p[2])*n[2];
        assert(near(distance,0.0f));
        if(!slope)assert(edge[2]==p[2]);
        assert(edge[3]==p[3]);
    }
    std::puts("Car-shadow zero-edge fade, opacity, slope clearance and invalid-normal checks passed");
}
