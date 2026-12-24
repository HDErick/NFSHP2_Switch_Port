#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace hp2 {
enum class NativeRenderCategory : std::size_t {
    Scenery,Solids,Reflections,Specular,SunShadows,RoadShadows,Particles,World,Ui,
    Fog,FocusMask,FocusBlur,Filters,EnvironmentRemap,Other,Setup,Copies,Readbacks,Presentation,Count
};
inline constexpr std::size_t nativeRenderCategoryCount=static_cast<std::size_t>(NativeRenderCategory::Count);
inline constexpr const char* nativeRenderCategoryNames[]={
    "scenery","solids","reflections","specular","sun_shadows","road_shadows","particles","world","ui",
    "fog","focus_mask","focus_blur","filters","environment_remap","other","setup","copies","readbacks","presentation"};
enum class NativeRenderBind : std::size_t {Textures,Shaders,Viewport,Scissor,Depth,Blend,BlendConstant,Uniforms,Vertices,Indices,Count};
struct NativeRenderDiagnosticFrame {
    std::array<std::uint64_t,nativeRenderCategoryCount> draws{},elements{};
    std::array<double,nativeRenderCategoryCount> cpuCategoryMs{},gpuCategoryMs{};
    std::array<std::uint64_t,15> targetDraws{};
    std::array<double,15> gpuTargetMs{};
    std::array<std::uint64_t,static_cast<std::size_t>(NativeRenderBind::Count)> binds{};
    double cpuGeometryUploadMs{},cpuTextureMs{},cpuHistoryMs{},cpuFlushMs{},cpuReadbackMs{};
    double cpuAcquireMs{},cpuPresentMs{},cpuQueueMs{},cpuPlanMs{},cpuTargetsMs{},cpuTraceMs{};
    std::uint64_t copies{},copyBytes{},uploadBytes{},flushBytes{},flushCalls{},allocations{},allocationBytes{};
    std::uint64_t indexedDraws{},residentDraws{},textureCount{},memoryBytes{},readbackRequests{},readbackBytes{};
    std::uint64_t instancedDraws{},sceneryInstances{};
    std::uint64_t completedDetailFrame{};
    double gpuPresentationMs{},gpuDetailSceneMs{};
    bool enabled{},cpuSample{},gpuDetailAvailable{},gpuDetailTruncated{},gpuTargetTimesComplete{},memorySample{};
};

// Fixed storage: no frame-loop allocations. Quantiles are approximate upper
// bin edges at 0.125 ms resolution; the overflow bin reports the observed max.
struct NativePerformanceHistogram {
    std::array<std::uint64_t,512> bins{};
    std::uint64_t count{},overBudget{};
    double total{},maximum{};
    void Observe(double milliseconds,double budget) noexcept {
        if(!std::isfinite(milliseconds) || milliseconds<0)return;
        ++count;total+=milliseconds;maximum=std::max(maximum,milliseconds);
        overBudget+=milliseconds>budget;
        const auto bin=milliseconds>=64.0 ? bins.size()-1:static_cast<std::size_t>(milliseconds*8.0);
        ++bins[bin];
    }
    double Mean() const noexcept {return count ? total/static_cast<double>(count):0;}
    double Quantile(double fraction) const noexcept {
        if(!count)return 0;
        const auto required=std::max<std::uint64_t>(1,static_cast<std::uint64_t>(std::ceil(std::clamp(fraction,0.0,1.0)*count)));
        std::uint64_t seen{};
        for(std::size_t i=0;i<bins.size();++i)if((seen+=bins[i])>=required)
            return i+1==bins.size() ? maximum:static_cast<double>(i+1)*0.125;
        return maximum;
    }
};
inline double nativeDiagnosticBudget(int limit) noexcept {return 1000.0/static_cast<double>(limit>0 ? limit:120);}
}
