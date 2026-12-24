#pragma once
#include "indep/inc/Ecstasy.hpp"
#include "config.hpp"
#include "control_layout.hpp"
#include <chrono>
#include <iomanip>
#include <ostream>

namespace hp2::nx {
// One bounded record group per five seconds and on profile transitions.
// GPU breakdowns are counted once by their completed submission ID.
class NativePerformanceJournal {
    using Clock=std::chrono::steady_clock;
    std::ostream& log_;
    Clock::time_point start_{Clock::now()},lastPresent_{};
    std::uint64_t frames_{},firstFrame_{},lastFrame_{},replays_{},cpuSamples_{},gpuSamples_{},truncated_{},memorySamples_{};
    std::uint64_t lastGpu_{},lastDetail_{},peakDraws_{},peakTextures_{},peakMemory_{},gpuDetailedFrames_{},gpuPlainFrames_{};
    double gpuDetailedMs_{},gpuPlainMs_{},formatMs_{},peakFormatMs_{};
    std::uint64_t validations_{},textureUploads_{},textureUploadBytes_{},packetHits_{},packetMisses_{},packetFallbacks_{};
    NativeRenderDiagnosticFrame sum_;
    std::array<double,nativeRenderCategoryCount> cpuPeak_{},gpuPeak_{};
    NativePerformanceHistogram intervals_,gather_,submit_,fence_,gpu_,acquire_,present_;
    int cap_{-1};bool gameplay_{},driving_{};
    std::uint32_t workers_{};
    void Reset(Clock::time_point now) {
        start_=now;lastPresent_={};frames_=firstFrame_=lastFrame_=replays_=cpuSamples_=gpuSamples_=truncated_=memorySamples_=0;
        peakDraws_=peakTextures_=peakMemory_=gpuDetailedFrames_=gpuPlainFrames_=0;
        gpuDetailedMs_=gpuPlainMs_=0;sum_={};cpuPeak_={};gpuPeak_={};
        validations_=textureUploads_=textureUploadBytes_=packetHits_=packetMisses_=packetFallbacks_=0;
        intervals_={};gather_={};submit_={};fence_={};gpu_={};acquire_={};present_={};
    }
public:
    explicit NativePerformanceJournal(std::ostream& log):log_(log) {}
    void Observe(const EcstasyVulkanFrameStatistics& s) {
        if constexpr(!platform::nativeDiagnosticsEnabled)return;
        const auto& d=s.nativeDiagnostics;if(!d.enabled || !s.presentAccepted)return;
        const auto now=Clock::now();
        if(cap_!=userSettings.frameLimit || gameplay_!=gameplayPresentation || driving_!=drivingControls) {
            Flush();Reset(now);cap_=userSettings.frameLimit;gameplay_=gameplayPresentation;driving_=drivingControls;
            const auto& q=nativeSceneQuality();const auto& distance=nativeRenderSettings();
            log_<<"native.quality cap="<<cap_<<" in_game="<<gameplay_<<" driving="<<driving_<<" reduced="<<q.reducedOpponents
                <<" scenery_lod="<<q.sceneryLod<<" vehicle_lod="<<q.vehicleLod<<" surface_range="<<q.highDetailSurface
                <<" near_enter="<<q.nearDetailEnter<<" near_exit="<<q.nearDetailExit<<" distance="<<distance.drawDistanceScale
                <<" mirror_distance="<<distance.mirrorDistanceScale<<" round_robin_faces="<<nativeRoundRobinEnvironmentFaces()
                <<" width="<<renderWidth<<" height="<<renderHeight<<" gpu_clip_strips="<<nativeGpuSceneryClipMaximumStrips<<'\n';
        }
        const auto budget=nativeDiagnosticBudget(cap_);
        workers_=s.availableCpuThreads;
        if(lastPresent_!=Clock::time_point{})intervals_.Observe(std::chrono::duration<double,std::milli>(now-lastPresent_).count(),budget*1.05);
        lastPresent_=now;if(!frames_)firstFrame_=s.submittedFrame;lastFrame_=s.submittedFrame;++frames_;replays_+=s.reusedPreparation;
        gather_.Observe(s.gatherMilliseconds,budget);submit_.Observe(s.recordSubmitMilliseconds,budget);
        fence_.Observe(s.fenceWaitMilliseconds,budget);acquire_.Observe(d.cpuAcquireMs,budget);present_.Observe(d.cpuPresentMs,budget);
        if(s.gpuTimeAvailable && s.completedGpuFrame>=firstFrame_ && s.completedGpuFrame!=lastGpu_) {
            lastGpu_=s.completedGpuFrame;gpu_.Observe(s.gpuMilliseconds,budget);
            if(d.completedDetailFrame==s.completedGpuFrame) {++gpuDetailedFrames_;gpuDetailedMs_+=s.gpuMilliseconds;}
            else {++gpuPlainFrames_;gpuPlainMs_+=s.gpuMilliseconds;}
        }
        if(d.cpuSample) {
            ++cpuSamples_;
            log_<<"native.cpu_sample frame="<<s.submittedFrame<<" prepared="<<s.reusedPreparation<<" gather_ms="<<s.gatherMilliseconds
                <<" record_ms="<<s.renderProfile.recordSceneMilliseconds<<" flush_ms="<<d.cpuFlushMs<<" acquire_ms="<<d.cpuAcquireMs
                <<" fence_ms="<<s.fenceWaitMilliseconds<<" trace_ms="<<d.cpuTraceMs<<'\n';
        }
        if(d.gpuDetailAvailable && d.completedDetailFrame>=firstFrame_ && d.completedDetailFrame!=lastDetail_) {
            lastDetail_=d.completedDetailFrame;++gpuSamples_;truncated_+=d.gpuDetailTruncated;
            for(std::size_t i=0;i<nativeRenderCategoryCount;++i) {
                sum_.gpuCategoryMs[i]+=d.gpuCategoryMs[i];gpuPeak_[i]=std::max(gpuPeak_[i],d.gpuCategoryMs[i]);
            }
            for(std::size_t i=0;i<sum_.gpuTargetMs.size();++i)sum_.gpuTargetMs[i]+=d.gpuTargetMs[i];
            const auto category=[&](NativeRenderCategory value) {return d.gpuCategoryMs[static_cast<std::size_t>(value)];};
            log_<<"native.gpu_sample frame="<<d.completedDetailFrame<<" observed_at_frame="<<s.submittedFrame<<" scene_ms="<<d.gpuDetailSceneMs
                <<" truncated="<<d.gpuDetailTruncated<<" target_times_complete="<<d.gpuTargetTimesComplete<<" main_ms="<<d.gpuTargetMs[0]<<" mirror_ms="<<d.gpuTargetMs[7]<<" remap_ms="<<d.gpuTargetMs[14]
                <<" shadows_ms="<<category(NativeRenderCategory::SunShadows)+category(NativeRenderCategory::RoadShadows)
                <<" reflections_ms="<<category(NativeRenderCategory::Reflections)+category(NativeRenderCategory::Specular)
                <<" post_ms="<<category(NativeRenderCategory::Fog)+category(NativeRenderCategory::FocusMask)+category(NativeRenderCategory::FocusBlur)+category(NativeRenderCategory::Filters)
                <<" copies_ms="<<category(NativeRenderCategory::Copies)<<" readbacks_ms="<<category(NativeRenderCategory::Readbacks)<<'\n';
        }
        std::uint64_t draws{};
        for(std::size_t i=0;i<nativeRenderCategoryCount;++i) {
            draws+=d.draws[i];sum_.draws[i]+=d.draws[i];sum_.elements[i]+=d.elements[i];
            if(d.cpuSample) {sum_.cpuCategoryMs[i]+=d.cpuCategoryMs[i];cpuPeak_[i]=std::max(cpuPeak_[i],d.cpuCategoryMs[i]);}
        }
        peakDraws_=std::max(peakDraws_,draws);peakTextures_=std::max(peakTextures_,d.textureCount);
        validations_+=s.textureValidations;textureUploads_+=s.textureUploads;textureUploadBytes_+=s.textureUploadBytes;
        packetHits_+=s.sceneryPacketHits;packetMisses_+=s.sceneryPacketMisses;packetFallbacks_+=s.sceneryPacketFallbacks;
        if(d.memorySample) {++memorySamples_;peakMemory_=std::max(peakMemory_,d.memoryBytes);}
        for(std::size_t i=0;i<sum_.targetDraws.size();++i)sum_.targetDraws[i]+=d.targetDraws[i];
        for(std::size_t i=0;i<sum_.binds.size();++i)sum_.binds[i]+=d.binds[i];
#define HP2_ADD_NATIVE(field) sum_.field+=d.field
        HP2_ADD_NATIVE(cpuGeometryUploadMs);HP2_ADD_NATIVE(cpuTextureMs);HP2_ADD_NATIVE(cpuHistoryMs);HP2_ADD_NATIVE(cpuFlushMs);
        HP2_ADD_NATIVE(cpuReadbackMs);HP2_ADD_NATIVE(cpuQueueMs);HP2_ADD_NATIVE(cpuPlanMs);HP2_ADD_NATIVE(cpuTargetsMs);HP2_ADD_NATIVE(cpuTraceMs);
        HP2_ADD_NATIVE(copies);HP2_ADD_NATIVE(copyBytes);HP2_ADD_NATIVE(uploadBytes);HP2_ADD_NATIVE(flushBytes);HP2_ADD_NATIVE(flushCalls);
        HP2_ADD_NATIVE(allocations);HP2_ADD_NATIVE(allocationBytes);HP2_ADD_NATIVE(indexedDraws);HP2_ADD_NATIVE(instancedDraws);HP2_ADD_NATIVE(sceneryInstances);HP2_ADD_NATIVE(residentDraws);
        HP2_ADD_NATIVE(readbackRequests);HP2_ADD_NATIVE(readbackBytes);HP2_ADD_NATIVE(gpuPresentationMs);
#undef HP2_ADD_NATIVE
        if(now-start_>=std::chrono::seconds(5)) {Flush();Reset(now);}
    }
    void Flush() {
        if constexpr(!platform::nativeDiagnosticsEnabled)return;
        if(!frames_)return;
        const auto formatting=Clock::now();const auto seconds=std::chrono::duration<double>(formatting-start_).count();
        const double n=static_cast<double>(frames_),cpu=static_cast<double>(std::max<std::uint64_t>(1,cpuSamples_)),g=static_cast<double>(std::max<std::uint64_t>(1,gpuSamples_));
        log_<<std::fixed<<std::setprecision(3);
        log_<<"native.window first="<<firstFrame_<<" last="<<lastFrame_<<" frames="<<frames_<<" in_game="<<gameplay_<<" driving="<<driving_<<" cpu_workers="<<workers_
            <<" seconds="<<seconds<<" fps="<<frames_/std::max(seconds,0.001)<<" cap="<<cap_<<" budget_ms="<<nativeDiagnosticBudget(cap_)
            <<" uncapped_reference_fps=120 interval_mean_ms="<<intervals_.Mean()<<" p50_ms="<<intervals_.Quantile(.5)
            <<" p95_ms="<<intervals_.Quantile(.95)<<" p99_ms="<<intervals_.Quantile(.99)<<" peak_ms="<<intervals_.maximum
            <<" intervals="<<intervals_.count<<" over_budget_5pct="<<intervals_.overBudget<<" prepared="<<replays_<<'\n';
        log_<<"native.cpu gather_ms="<<gather_.Mean()<<" gather_peak_ms="<<gather_.maximum<<" submit_ms="<<submit_.Mean()<<" submit_peak_ms="<<submit_.maximum
            <<" fence_ms="<<fence_.Mean()<<" fence_p95_ms="<<fence_.Quantile(.95)<<" acquire_ms="<<acquire_.Mean()<<" acquire_p95_ms="<<acquire_.Quantile(.95)
            <<" present_call_ms="<<present_.Mean()<<" geometry_upload_ms="<<sum_.cpuGeometryUploadMs/n<<" texture_decode_upload_ms="<<sum_.cpuTextureMs/n
            <<" history_ms="<<sum_.cpuHistoryMs/n<<" cache_flush_ms="<<sum_.cpuFlushMs/n<<" readback_ms="<<sum_.cpuReadbackMs/n
            <<" queue_api_ms="<<sum_.cpuQueueMs/n<<" draw_plan_ms="<<sum_.cpuPlanMs/n<<" target_setup_ms="<<sum_.cpuTargetsMs/n<<'\n';
        log_<<"native.gpu scene_mean_ms="<<gpu_.Mean()<<" scene_p95_ms="<<gpu_.Quantile(.95)<<" scene_peak_ms="<<gpu_.maximum<<" samples="<<gpu_.count
            <<" over_budget="<<gpu_.overBudget<<" presentation_copy_ms="<<sum_.gpuPresentationMs/n<<" detail_samples="<<gpuSamples_<<" truncated_samples="<<truncated_
            <<" detailed_frame_gpu_ms="<<gpuDetailedMs_/std::max<std::uint64_t>(1,gpuDetailedFrames_)<<" plain_frame_gpu_ms="<<gpuPlainMs_/std::max<std::uint64_t>(1,gpuPlainFrames_)<<'\n';
        for(std::size_t i=0;i<nativeRenderCategoryCount;++i)
            log_<<"native.category name="<<nativeRenderCategoryNames[i]<<" draws="<<sum_.draws[i]/n<<" elements="<<sum_.elements[i]/n
                <<" cpu_record_ms="<<sum_.cpuCategoryMs[i]/cpu<<" cpu_record_peak_ms="<<cpuPeak_[i]
                <<" gpu_ms="<<sum_.gpuCategoryMs[i]/g<<" gpu_peak_ms="<<gpuPeak_[i]<<'\n';
        for(std::size_t i=0;i<sum_.targetDraws.size();++i)if(sum_.targetDraws[i] || sum_.gpuTargetMs[i])
            log_<<"native.target id="<<i<<" draws="<<sum_.targetDraws[i]/n<<" gpu_ms="<<sum_.gpuTargetMs[i]/g<<'\n';
        log_<<"native.resources draws_peak="<<peakDraws_<<" indexed_draws="<<sum_.indexedDraws/n<<" resident_draws="<<sum_.residentDraws/n
            <<" instanced_draws="<<sum_.instancedDraws/n<<" scenery_instances="<<sum_.sceneryInstances/n
            <<" cpu_upload_bytes="<<sum_.uploadBytes/n<<" cache_flush_span_bytes="<<sum_.flushBytes/n<<" flush_calls="<<sum_.flushCalls/n
            <<" copies="<<sum_.copies/n<<" copy_bytes="<<sum_.copyBytes/n<<" allocations="<<sum_.allocations/n<<" allocation_bytes="<<sum_.allocationBytes/n
            <<" readback_requests="<<sum_.readbackRequests/n<<" readback_bytes="<<sum_.readbackBytes/n
            <<" textures_peak="<<peakTextures_<<" texture_validations="<<validations_/n<<" texture_uploads="<<textureUploads_/n<<" texture_upload_bytes="<<textureUploadBytes_/n
            <<" scenery_hits="<<packetHits_/n<<" scenery_misses="<<packetMisses_/n<<" scenery_fallbacks="<<packetFallbacks_/n
            <<" memory_sample_peak_bytes="<<peakMemory_<<" memory_samples="<<memorySamples_<<'\n';
        log_<<"native.binds textures="<<sum_.binds[0]/n<<" shaders="<<sum_.binds[1]/n<<" viewport="<<sum_.binds[2]/n
            <<" scissor="<<sum_.binds[3]/n<<" depth="<<sum_.binds[4]/n<<" blend="<<sum_.binds[5]/n
            <<" blend_constant="<<sum_.binds[6]/n<<" uniforms="<<sum_.binds[7]/n<<" vertices="<<sum_.binds[8]/n<<" indices="<<sum_.binds[9]/n<<'\n';
        log_<<"native.diagnostics cpu_samples="<<cpuSamples_<<" prime_sample_stride=61 max_gpu_segments=512 cpu_trace_ms_per_sample="<<sum_.cpuTraceMs/cpu
            <<" previous_format_enqueue_total_ms="<<formatMs_<<" previous_format_enqueue_peak_ms="<<peakFormatMs_<<" quantile_bin_ms=0.125\n";
#ifdef __SWITCH2__
        auto* window=nwindowGetDefault();u16 numerator{},denominator{};Vi2Display* display{};u32 hz{};bool vrr{};
        const auto intervalResult=nwindowGetPresentInterval(window,&numerator,&denominator);
        auto refreshResult=nwindowGetVi2Display(window,&display);
        if(R_SUCCEEDED(refreshResult))refreshResult=vi2QueryDisplayRefreshRate(display,&hz,&vrr);
        log_<<"native.display interval_result="<<intervalResult<<" interval="<<numerator<<'/'<<denominator<<" refresh_result="<<refreshResult<<" refresh_hz="<<hz<<" vrr="<<vrr<<'\n';
#endif
        log_<<std::flush;
        const auto cost=std::chrono::duration<double,std::milli>(Clock::now()-formatting).count();
        formatMs_=cost;peakFormatMs_=std::max(peakFormatMs_,cost);frames_=0;
    }
};
}
