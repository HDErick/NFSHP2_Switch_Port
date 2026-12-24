// Native diagnostic timestamps use the public GPU report API. Every detailed
// sample belongs to the completed submission identified by completedDetailFrame.
void EcstasyVulkanDevice::Storage::DiagnosticStart()
{
    if constexpr(!platform::nativeDiagnosticsEnabled)return;
    auto& d=statistics.nativeDiagnostics;d.enabled=true;
    // Prime interval avoids repeatedly sampling one phase of a PAL/120Hz cycle.
    d.cpuSample=nextSubmission%61u==17u;
    diagnosticSegmentCount=diagnosticStampCount=0;
    diagnosticTargetMask=0;
    diagnosticGpuActive=d.cpuSample;diagnosticGpuTruncated=false;
    diagnosticCpuActive=false;diagnosticCpuCategory=nativeRenderCategoryCount;diagnosticCpuTarget=-1;
    DiagnosticCategory(NativeRenderCategory::Setup);
}
void EcstasyVulkanDevice::Storage::DiagnosticCategory(NativeRenderCategory category,int target)
{
    if constexpr(!platform::nativeDiagnosticsEnabled)return;
    if(!statistics.nativeDiagnostics.cpuSample)return;
    using Clock=std::chrono::steady_clock;
    const auto kind=static_cast<std::size_t>(category);
    if(diagnosticCpuCategory==kind && diagnosticCpuTarget==target)return;
    const auto started=Clock::now();
    if(diagnosticCpuActive && diagnosticCpuCategory<nativeRenderCategoryCount)
        statistics.nativeDiagnostics.cpuCategoryMs[diagnosticCpuCategory]+=
            std::chrono::duration<double,std::milli>(started-diagnosticCpuStarted).count();
    if(diagnosticGpuActive) {
        const auto stamp=static_cast<std::uint16_t>(diagnosticStampCount++);
        dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+(4u+stamp)*32u);
        if(diagnosticSegmentCount)diagnosticSegments[diagnosticSegmentCount-1].end=stamp;
        if(diagnosticSegmentCount==diagnosticSegments.size()) {
            diagnosticGpuActive=false;diagnosticGpuTruncated=true;
        } else diagnosticSegments[diagnosticSegmentCount++]={stamp,stamp,static_cast<std::uint8_t>(kind),static_cast<std::int8_t>(target)};
    }
    const auto finished=Clock::now();
    statistics.nativeDiagnostics.cpuTraceMs+=std::chrono::duration<double,std::milli>(finished-started).count();
    diagnosticCpuCategory=kind;diagnosticCpuTarget=target;diagnosticCpuStarted=finished;
}
void EcstasyVulkanDevice::Storage::DiagnosticEnd()
{
    if constexpr(!platform::nativeDiagnosticsEnabled)return;
    if(diagnosticCpuActive && diagnosticCpuCategory<nativeRenderCategoryCount)
        statistics.nativeDiagnostics.cpuCategoryMs[diagnosticCpuCategory]+=
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-diagnosticCpuStarted).count();
    diagnosticCpuActive=false;diagnosticCpuCategory=nativeRenderCategoryCount;
    if(diagnosticGpuActive && diagnosticSegmentCount) {
        const auto stamp=static_cast<std::uint16_t>(diagnosticStampCount++);
        dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+(4u+stamp)*32u);
        diagnosticSegments[diagnosticSegmentCount-1].end=stamp;
    }
    diagnosticGpuActive=false;
}
void EcstasyVulkanDevice::Storage::DiagnosticCollect()
{
    if constexpr(!platform::nativeDiagnosticsEnabled)return;
    NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuTraceMs);
    const auto* reports=static_cast<const std::uint64_t*>(timestamps.Cpu());
    completedDiagnostic.gpuPresentationMs=reports[13]>=reports[9] ?
        static_cast<double>(dkTimestampToNs(reports[13]-reports[9]))/1'000'000.0:0;
    if(!diagnosticSegmentCount)return;
    completedDiagnostic.gpuCategoryMs={};completedDiagnostic.gpuTargetMs={};
    completedDiagnostic.completedDetailFrame=nextSubmission;
    completedDiagnostic.gpuDetailSceneMs=completedGpuMilliseconds;
    completedDiagnostic.gpuDetailAvailable=true;completedDiagnostic.gpuDetailTruncated=diagnosticGpuTruncated;
    completedDiagnostic.gpuTargetTimesComplete=true;
    for(std::size_t i=0;i<diagnosticSegmentCount;++i) {
        const auto& segment=diagnosticSegments[i];
        const auto begin=reports[(4u+segment.begin)*4u+1u],end=reports[(4u+segment.end)*4u+1u];
        if(end<begin) {completedDiagnostic.gpuDetailAvailable=false;continue;}
        const auto ms=static_cast<double>(dkTimestampToNs(end-begin))/1'000'000.0;
        completedDiagnostic.gpuCategoryMs.at(segment.category)+=ms;
    }
    // Independent pass markers survive category-segment truncation in forests.
    // Dependencies finish before the parent pass begins, so no double counting.
    for(std::size_t id=0;id<completedDiagnostic.gpuTargetMs.size();++id)if(diagnosticTargetMask&(1u<<id)) {
        const auto begin=reports[(DkTargetStampBase+id*2)*4+1],end=reports[(DkTargetStampBase+id*2+1)*4+1];
        if(end<begin) {completedDiagnostic.gpuTargetTimesComplete=false;continue;}
        completedDiagnostic.gpuTargetMs[id]=static_cast<double>(dkTimestampToNs(end-begin))/1'000'000.0;
    }
}
void EcstasyVulkanDevice::Storage::DiagnosticMemory()
{
    if constexpr(!platform::nativeDiagnosticsEnabled)return;
    auto& d=statistics.nativeDiagnostics;d.textureCount=textures.size();
    if(!d.cpuSample)return;
    NativeDkDiagnosticTimer measured(d.cpuTraceMs);
    d.memorySample=true;
    const auto add=[&](const NativeDkSurface* surface) {if(surface)d.memoryBytes+=surface->memory.size;};
    for(const auto& t:textures)add(t.surface.get());
    for(const auto& t:renderedTargets)for(const auto* surface:{t.second.color.get(),t.second.depth.get(),t.second.previous.get(),t.second.feedback.get()})add(surface);
    for(const auto& t:swapImages)add(t.get());
    add(fogSnapshot.get());add(focusBlur.get());
    for(const auto* buffer:{vertices.get(),indices.get(),glyphs.get(),uniforms.get(),&residentVertices,&residentIndices,&descriptors,&timestamps})
        if(buffer)d.memoryBytes+=buffer->size;
    for(const auto& page:staging)d.memoryBytes+=page->size;
    for(const auto& block:commandMemory)d.memoryBytes+=block->size;
    for(const auto& block:depthReadbackPool)d.memoryBytes+=block->size;
    for(const auto& item:depthReadbacks)if(item.buffer)d.memoryBytes+=item.buffer->size;
    d.memoryBytes+=vertexShader.code.size+fragmentShader.code.size;
    for(const auto& shader:fragmentVariants)d.memoryBytes+=shader.code.size;
}
