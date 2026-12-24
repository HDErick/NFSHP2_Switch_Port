#ifndef NFSHP2_NATIVE_RENDER_SETTINGS_HPP
#define NFSHP2_NATIVE_RENDER_SETTINGS_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <array>

namespace hp2 {
struct NativeRenderSettings {
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    float drawDistanceScale{0.3f};
    float mirrorDistanceScale{0.5f};
#else
    float drawDistanceScale{1.0f};
    float mirrorDistanceScale{1.0f};
#endif
};
inline NativeRenderSettings validateNativeRenderSettings(NativeRenderSettings value) noexcept
{
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    // The Switch port uses one fixed scene profile, including legacy configs.
    value.drawDistanceScale=0.3f;value.mirrorDistanceScale=0.5f;
#else
    value.drawDistanceScale=std::isfinite(value.drawDistanceScale) ?
        std::clamp(value.drawDistanceScale,1.0f,4.0f):1.0f;
    value.mirrorDistanceScale=std::isfinite(value.mirrorDistanceScale) ?
        std::clamp(value.mirrorDistanceScale,0.5f,4.0f):1.0f;
#endif
    return value;
}

// Configured on the application thread before a frame is built. Gather workers
// borrow these immutable settings for that frame; launcher edits apply at startup.
inline NativeRenderSettings nativeRenderSettingsStorage{};
inline void configureNativeRenderSettings(const NativeRenderSettings& value) noexcept
{
    nativeRenderSettingsStorage=validateNativeRenderSettings(value);
}
inline const NativeRenderSettings& nativeRenderSettings() noexcept
{
    return nativeRenderSettingsStorage;
}
inline float nativeViewDistanceScale(std::int32_t viewId) noexcept
{
    return viewId==3 ? nativeRenderSettings().mirrorDistanceScale :
        viewId==1 || viewId==2 ? nativeRenderSettings().drawDistanceScale:1.0f;
}

inline float nativeVehicleVisibilityDistanceScale(std::int32_t viewId) noexcept
{
    // Reduced scenery must not shrink the car's authored four-pixel visibility
    // range. Preserve optional extended ranges without making mesh LOD coarser.
    return std::max(1.0f,nativeViewDistanceScale(viewId));
}

// Updated only at application-frame boundaries, before scene workers run.
struct NativeSceneQuality {
    float sceneryLod,vehicleLod,highDetailSurface,nearDetailEnter,nearDetailExit;
    bool reducedOpponents;
};
inline constexpr NativeSceneQuality switchSceneQuality{1.0f,1.75f,35.0f,35.0f,50.0f,true};
inline constexpr NativeSceneQuality upstreamSceneQuality{3.0f,2.5f,125.0f,125.0f,165.0f,false};
#if defined(__SWITCH__) && !defined(__SWITCH2__)
inline NativeSceneQuality nativeSceneQualityStorage=switchSceneQuality;
#else
inline NativeSceneQuality nativeSceneQualityStorage=upstreamSceneQuality;
#endif
inline const NativeSceneQuality& nativeSceneQuality() noexcept {return nativeSceneQualityStorage;}
inline bool nativeRoundRobinEnvironmentFaces() noexcept {return nativeSceneQuality().reducedOpponents;}
inline std::size_t nativeBillboardDetailLod(std::size_t selected,std::int32_t pixels,bool near,
    const std::array<std::int16_t,3>& thresholds,const std::array<bool,3>& available,
    bool hasBillboard) noexcept {
    // Billboard-capable scenery commonly includes trees. Prefer one existing
    // coarser mesh at 75% projected pixels in the reduced profile, outside the
    // protected near range. Never introduce a new visibility cutoff or hide
    // a model because its optional LOD is missing.
    if(!nativeSceneQuality().reducedOpponents || near || !hasBillboard || selected>=2)return selected;
    const auto detailPixels=static_cast<std::int32_t>(static_cast<double>(pixels)*0.75);
    if(detailPixels>=thresholds[selected])return selected;
    for(auto lod=selected+1;lod<available.size();++lod)
        if(available[lod] && detailPixels>=thresholds[lod])return lod;
    return selected;
}
inline bool configureNativeFrameLimitQuality(int limit) noexcept {
#ifdef __SWITCH2__
    const bool reduced=limit==120 || limit==0;
    if(nativeSceneQualityStorage.reducedOpponents==reduced)return false;
    nativeSceneQualityStorage=reduced ? switchSceneQuality:upstreamSceneQuality;
    // Keep the larger main distance even in the high-FPS scene profile.
    nativeRenderSettingsStorage.drawDistanceScale=1.0f;
    nativeRenderSettingsStorage.mirrorDistanceScale=reduced ? 0.5f:1.0f;
    return true;
#else
    (void)limit;return false;
#endif
}

inline constexpr std::uint32_t nativeGpuSceneryClipMaximumStrips=512;

// The shared Road material's extra highlight produces bright rectangles at
// puddles and tunnel transitions. Preserve base/mask draws and car highlights.
inline constexpr bool nativeSpecularMaterialEnabled(std::uint32_t materialKey) noexcept {
#ifdef HP2_ENABLE_DEKO3D
    return materialKey!=0x001c3745u;
#else
    (void)materialKey;return true;
#endif
}

} // namespace hp2
#endif
