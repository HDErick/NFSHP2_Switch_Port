#include "indep/inc/Ecstasy.hpp"
#include "src/nx/platform.hpp"
#include <cassert>
int main() {
    using namespace hp2;
    configureNativeRenderSettings({});
    // Both native consoles omit Road's extra highlight; the generic backend
    // retains it. Unbound/programmatic and non-road vehicle materials survive.
#ifdef HP2_ENABLE_DEKO3D
    assert(!nativeSpecularMaterialEnabled(0x001c3745u));
#else
    assert(nativeSpecularMaterialEnabled(0x001c3745u));
#endif
    assert(nativeSpecularMaterialEnabled(0));
    assert(nativeSpecularMaterialEnabled(0x2c420d64u));

    // Main and mirror scenery reductions cannot bring the car's four-pixel
    // rejection threshold closer. Both players keep at least the retail range.
    for(int view : {1,2,3})assert(nativeVehicleVisibilityDistanceScale(view)==1.0f);
    // Test every accepted config cap, including native Switch 1's 60 FPS
    // case: mailbox must keep its software limiter instead of relying on FIFO.
    for(int cap=0;cap<=nx::maximumFrameLimit;++cap) {
        assert(nx::SoftwarePresentationLimit(cap,false)==cap);
#if defined(HP2_ENABLE_DEKO3D) || defined(__SWITCH2__)
        assert(nx::SoftwarePresentationLimit(cap,true)==cap);
#else
        assert(nx::SoftwarePresentationLimit(cap,true)==(cap==60 ? 0:cap));
#endif
    }
#ifdef HP2_ENABLE_DEKO3D
    assert(!nx::PresentationVsync(true,true));
    assert(!nx::PresentationVsync(false,true));
    assert(nx::PresentationVsync(true,false));
    assert(nx::PresentationVsync(false,false));
#else
    for(bool gameplay : {false,true}) {
        assert(nx::PresentationVsync(true,gameplay));
        assert(!nx::PresentationVsync(false,gameplay));
    }
#endif
#ifdef __SWITCH2__
    assert(nativeRenderSettings().drawDistanceScale==1 && !nativeSceneQuality().reducedOpponents);
    for(int limit : {30,60,75,90})assert(!configureNativeFrameLimitQuality(limit));
    assert(configureNativeFrameLimitQuality(120));
    assert(nativeRoundRobinEnvironmentFaces());
    assert(nativeSceneQuality().reducedOpponents && nativeSceneQuality().vehicleLod==1.75f);
    assert(nativeSceneQuality().sceneryLod==1 && nativeSceneQuality().nearDetailEnter==35);
    assert(nativeRenderSettings().drawDistanceScale==1 && nativeRenderSettings().mirrorDistanceScale==.5f);
    assert(nativeVehicleVisibilityDistanceScale(3)==1.0f);
    assert(!configureNativeFrameLimitQuality(0));
    assert(configureNativeFrameLimitQuality(60));
    assert(!nativeRoundRobinEnvironmentFaces());
    assert(nativeSceneQuality().sceneryLod==3 && nativeSceneQuality().vehicleLod==2.5f);
    assert(nativeSceneQuality().nearDetailEnter==125 && nativeSceneQuality().nearDetailExit==165);
    assert(nativeRenderSettings().drawDistanceScale==1 && nativeRenderSettings().mirrorDistanceScale==1);
    assert(configureNativeFrameLimitQuality(0));
    assert(nativeRoundRobinEnvironmentFaces());
    assert(configureNativeFrameLimitQuality(90));
#else
    for(int limit : {0,30,60,120})assert(!configureNativeFrameLimitQuality(limit));
    assert(nativeSceneQuality().reducedOpponents && nativeSceneQuality().vehicleLod==1.75f);
    assert(nativeRenderSettings().drawDistanceScale==.3f && nativeRenderSettings().mirrorDistanceScale==.5f);
    assert(nativeRoundRobinEnvironmentFaces());
#endif
    const auto savedDistance=nativeRenderSettingsStorage;
    const auto savedQuality=nativeSceneQualityStorage;
    const std::array<std::int16_t,3> thresholds{{100,40,10}};
    const std::array<bool,3> allLods{{true,true,true}};
    nativeSceneQualityStorage=switchSceneQuality;
    assert(nativeBillboardDetailLod(0,110,false,thresholds,allLods,true)==1);
    assert(nativeBillboardDetailLod(0,110,true,thresholds,allLods,true)==0);
    assert(nativeBillboardDetailLod(0,110,false,thresholds,allLods,false)==0);
    assert(nativeBillboardDetailLod(0,110,false,thresholds,{{true,false,false}},true)==0);
    assert(nativeBillboardDetailLod(2,10,false,thresholds,allLods,true)==2);
    assert(nativeBillboardDetailLod(3,1,false,thresholds,allLods,true)==3);
    nativeSceneQualityStorage=upstreamSceneQuality;
    assert(nativeBillboardDetailLod(0,110,false,thresholds,allLods,true)==0);
    nativeSceneQualityStorage=savedQuality;
    nativeRenderSettingsStorage={0.3f,0.5f};
    for(int view : {1,2,3})assert(nativeVehicleVisibilityDistanceScale(view)==1.0f);
    assert(nativeViewDistanceScale(1)==0.3f && nativeViewDistanceScale(3)==0.5f);
    nativeRenderSettingsStorage={2.0f,3.0f};
    assert(nativeVehicleVisibilityDistanceScale(1)==2.0f && nativeVehicleVisibilityDistanceScale(3)==3.0f);
    assert(nativeVehicleVisibilityDistanceScale(4)==1.0f);
    nativeRenderSettingsStorage=savedDistance;
    assert(EcstasyAdvanceEnvironmentImages(false,false,false,0));
    assert(EcstasyAdvanceEnvironmentImages(true,true,true,0));
    assert(EcstasyAdvanceEnvironmentImages(true,true,false,3));
    assert(!EcstasyAdvanceEnvironmentImages(true,true,false,0));
    assert(!EcstasyAdvanceEnvironmentImages(true,false,false,0));
    // 120 Hz renders of a 50 Hz PAL schedule blend each new map once.
    int updates=0;
    for(int frame=0;frame<120;++frame) {
        const bool tick=frame*50/120!=(frame+1)*50/120;
        updates+=EcstasyAdvanceEnvironmentImages(true,true,tick,tick ? 1u:0u);
    }
    assert(updates==50);
    // A capped capture after a logical tick still consumes fresh pending faces.
    for(int frame=0;frame<30;++frame)assert(EcstasyAdvanceEnvironmentImages(true,true,false,1));

    // A fresh capture between ticks must sample the latest completed map,
    // rather than flash back to the snapshot from before its last update.
    const auto renderOnly=EcstasyEnvironmentHistoryPolicy(true,true,false,0);
    assert(renderOnly.snapshotPrevious && !renderOnly.remap);
    const auto replay=EcstasyEnvironmentHistoryPolicy(true,false,false,0);
    assert(!replay.snapshotPrevious && !replay.remap);
    for(int rate : {30,60,90,120}) {
        int current=0,history=0,oldHistory=0,last=0,oldLast=0,flashes=0,oldFlashes=0;
        for(int frame=0;frame<rate*4;++frame) {
            const int ticks=(frame+1)*50/rate-frame*50/rate;
            const unsigned faces=ticks ? 1u:0u;
            const auto policy=EcstasyEnvironmentHistoryPolicy(true,true,false,faces);
            if(policy.snapshotPrevious)history=current;
            // Negative control: the original code skipped this snapshot
            // whenever no simulation/camera update coincided with capture.
            if(EcstasyAdvanceEnvironmentImages(true,true,false,faces))oldHistory=current;
            if(policy.remap && faces)++current;
            const int shown=faces ? current:history;
            const int oldShown=faces ? current:oldHistory;
            flashes+=shown<last;oldFlashes+=oldShown<oldLast;
            last=shown;oldLast=oldShown;
        }
        assert(flashes==0);
        if(rate>50)assert(oldFlashes>0);
    }
}
