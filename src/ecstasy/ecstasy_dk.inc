// Native Maxwell/Ampere submission. The CPU Gather and shader equations are
// shared with Vulkan; this implementation makes no Vulkan API calls.
#if defined(__GNUC__) && !defined(__clang__)
// This private implementation is included by exactly one translation unit.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsubobject-linkage"
#endif
namespace nativeDk {
#include "native_dk_shaders.inc"
constexpr std::uint32_t DkDescriptorCount=16384;
constexpr std::uint32_t DkSamplerCount=4096;
constexpr std::size_t DkDiagnosticSegments=512,DkTargetStampBase=DkDiagnosticSegments+5;
constexpr std::size_t DkTimestampBytes=(DkTargetStampBase+30)*32;
class NativeDkDiagnosticTimer {
    using Clock=std::chrono::steady_clock;
    double* output_{};Clock::time_point start_{};
public:
    explicit NativeDkDiagnosticTimer(double& output):output_(platform::nativeDiagnosticsEnabled ? &output:nullptr) {
        if(output_)start_=Clock::now();
    }
    ~NativeDkDiagnosticTimer() {if(output_)*output_+=std::chrono::duration<double,std::milli>(Clock::now()-start_).count();}
};
std::uint32_t dkAligned(std::size_t size,std::uint32_t alignment=DK_MEMBLOCK_ALIGNMENT)
{
    Require(size<=UINT32_MAX-alignment,"Native GPU allocation exceeds its addressable extent");
    return (static_cast<std::uint32_t>(size)+alignment-1)&~(alignment-1);
}
struct NativeDkMemory {
    DkMemBlock block{};
    std::uint32_t size{};
    bool cpuCached{};
    NativeDkDirtyRanges dirty;
#ifdef HP2_NATIVE_GPU_VALIDATION
    struct Range {std::uint64_t address{};std::uint32_t bytes{};const char* name{};std::uint64_t imageAddress{};};
    struct Registry {
        std::mutex mutex;
        std::vector<const NativeDkMemory*> live;
        std::array<Range,64> retired{};
        std::size_t nextRetired{};
    };
    static Registry& MemoryRegistry() {static Registry state;return state;}
    Range validationRange;
    void TrackImage(const DkImage& image) {
        const auto address=dkImageGetGpuAddr(&image);
        auto& registry=MemoryRegistry();std::lock_guard<std::mutex> guard(registry.mutex);
        validationRange.imageAddress=address;
    }
    static void DumpMemory(std::FILE* output) {
        auto& registry=MemoryRegistry();std::lock_guard<std::mutex> guard(registry.mutex);
        std::fprintf(output,"GPU allocation map: live=%zu; ranges are [begin,end)\n",registry.live.size());
        for(const auto* memory:registry.live)if(memory->block) {
            const auto& r=memory->validationRange;
            std::fprintf(output,"  live 0x%012llx-0x%012llx bytes=%u role=%s\n",
                static_cast<unsigned long long>(r.address),static_cast<unsigned long long>(r.address+r.bytes),r.bytes,r.name);
            if(r.imageAddress && r.imageAddress!=r.address)
                std::fprintf(output,"  live image_alias 0x%012llx-0x%012llx bytes=%u role=%s\n",
                    static_cast<unsigned long long>(r.imageAddress),static_cast<unsigned long long>(r.imageAddress+r.bytes),r.bytes,r.name);
        }
        for(std::size_t i=0;i<registry.retired.size();++i) {
            const auto& r=registry.retired[(registry.nextRetired+i)%registry.retired.size()];
            if(r.bytes)std::fprintf(output,"  freed 0x%012llx-0x%012llx bytes=%u role=%s\n",
                static_cast<unsigned long long>(r.address),static_cast<unsigned long long>(r.address+r.bytes),r.bytes,r.name);
            if(r.bytes && r.imageAddress && r.imageAddress!=r.address)
                std::fprintf(output,"  freed image_alias 0x%012llx-0x%012llx bytes=%u role=%s\n",
                    static_cast<unsigned long long>(r.imageAddress),static_cast<unsigned long long>(r.imageAddress+r.bytes),r.bytes,r.name);
        }
    }
#endif
    NativeDkMemory()=default;
    NativeDkMemory(const NativeDkMemory&)=delete;
    NativeDkMemory& operator=(const NativeDkMemory&)=delete;
    ~NativeDkMemory() {
#ifdef HP2_NATIVE_GPU_VALIDATION
        if(validationRange.bytes) {
            auto& registry=MemoryRegistry();std::lock_guard<std::mutex> guard(registry.mutex);
            const auto at=std::find(registry.live.begin(),registry.live.end(),this);
            if(at!=registry.live.end())registry.live.erase(at);
            registry.retired[registry.nextRetired++%registry.retired.size()]=validationRange;
        }
#endif
        if(block)dkMemBlockDestroy(block);
    }
    void Allocate(DkDevice device,std::size_t bytes,std::uint32_t flags,const char* name="GPU allocation") {
        Require(!block,"Native GPU allocation is already live");
        size=dkAligned(std::max<std::size_t>(bytes,1));
        cpuCached=(flags&DkMemBlockFlags_CpuCached)!=0;
        DkMemBlockMaker maker;dkMemBlockMakerDefaults(&maker,device,size);maker.flags=flags;
        block=dkMemBlockCreate(&maker);Require(block!=nullptr,"Native GPU memory allocation failed");
#ifdef HP2_NATIVE_GPU_VALIDATION
        validationRange={Gpu(),size,name};
        auto& registry=MemoryRegistry();std::lock_guard<std::mutex> guard(registry.mutex);
        registry.live.push_back(this);
#else
        (void)name;
#endif
    }
    void* Cpu() const {return dkMemBlockGetCpuAddr(block);}
    DkGpuAddr Gpu() const {return dkMemBlockGetGpuAddr(block);}
    void Written(std::size_t offset,std::size_t bytes) {
        Require(offset<=size && bytes<=size-offset,"Native CPU write exceeds GPU allocation");
        if(cpuCached)dirty.Include(static_cast<std::uint32_t>(offset),static_cast<std::uint32_t>(bytes));
    }
    std::uint32_t Publish(std::uint64_t* calls=nullptr) {
        return dirty.Publish([&](std::uint32_t offset,std::uint32_t bytes) {
            Require(dkMemBlockFlushCpuCache(block,offset,bytes)==DkResult_Success,
                "Cannot publish native cached GPU upload");
            if(calls)++*calls;
        });
    }
};
struct NativeDkSurface {
    NativeDkMemory memory;
    DkImage image{};
    std::uint32_t width{},height{},levels{},slot{};
    DkImageView View(std::uint32_t level=0) const {
        DkImageView view;dkImageViewDefaults(&view,&image);
        view.mipLevelOffset=level;view.mipLevelCount=1;return view;
    }
};
struct NativeDkUpload {
    NativeDkMemory* memory{};std::uint32_t offset{};
    DkGpuAddr Gpu() const {return memory->Gpu()+offset;}
};
struct NativeDkTexture:VkDrawTexture {std::unique_ptr<NativeDkSurface> surface;std::array<std::uint32_t,3> samplers{};};
struct NativeDkTarget {
    std::uint32_t width{},height{};
    std::unique_ptr<NativeDkSurface> color,depth,previous,feedback;
    bool initialized{},previousValid{},previousAliasesColor{},feedbackValid{};
    NativeDkSurface* presentationColor{};
    NativeDkSurface& Color() const {return presentationColor ? *presentationColor:*color;}
};
struct NativeDkShader {
    NativeDkMemory code;
    std::vector<std::uint8_t> control;
    DkShader shader{};
    void Initialize(DkDevice device,const unsigned char* bytes,std::size_t size) {
        Require(size>=24,"Native shader has no DKSH header");
        std::uint32_t header[6];std::memcpy(header,bytes,sizeof(header));
        Require(header[0]==0x48534b44u && header[2]<=size && header[3]<=size-header[2],"Invalid native shader image");
        control.assign(bytes,bytes+header[2]);
        code.Allocate(device,header[3]+DK_SHADER_CODE_UNUSABLE_SIZE,
            DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code,"shader code");
        std::memcpy(code.Cpu(),bytes+header[2],header[3]);
        DkShaderMaker maker;dkShaderMakerDefaults(&maker,code.block,0);maker.control=control.data();
        dkShaderInitialize(&shader,&maker);
        Require(dkShaderIsValid(&shader),"Native shader initialization failed");
    }
};
struct alignas(16) NativeDkDrawParameters {
    NativeVulkanDrawPush draw;
    std::int32_t texturing{1},clamp{},showcase{};
    std::uint32_t padding[2]{};
};
static_assert(offsetof(NativeDkDrawParameters,texturing)==108 &&
    offsetof(NativeDkDrawParameters,showcase)==116 && sizeof(NativeDkDrawParameters)==128,"Native shader parameter ABI changed");
struct NativeDkDrawState {
    NativeDkValueCache<std::array<DkResHandle,3>> textures;
    NativeDkValueCache<std::array<float,6>> viewport;
    NativeDkValueCache<std::array<std::uint32_t,4>> scissor;
    NativeDkValueCache<std::uint32_t> depth;
    NativeDkValueCache<std::array<std::uint32_t,2>> blend;
    NativeDkValueCache<float> blendConstant;
    NativeDkValueCache<std::array<std::uint32_t,32>> parameters;
    NativeDkValueCache<std::array<std::uint64_t,2>> vertexBuffer;
    NativeDkValueCache<DkGpuAddr> indexBuffer;
    int fragment{-1};
};
}
using namespace nativeDk;

struct EcstasyVulkanDevice::Storage {
    EcstasyVulkanOptions options;
    EcstasyVulkanFrameStatistics statistics{};
    DkDevice device{};DkQueue queue{};DkCmdBuf commands{};DkSwapchain swapchain{};
    DkFence fence{};bool pending{},preparedValid{},hasFrame{},descriptorsDirty{true},uploadsPending{};
    bool frameRecording{};
#ifdef HP2_NATIVE_GPU_VALIDATION
    std::atomic<bool> gpuFaultCaptured{};
    static constexpr std::size_t FaultMarkerCapacity=16384;
    static constexpr std::size_t FaultChunkMarkers=64;
    NativeDkMemory faultMarkers;
    struct FaultMarker {const char* operation{};VkDrawBatch batch{};std::uint64_t source{},destination{};};
    std::vector<FaultMarker> faultMarkerRecords;
    std::size_t faultSubmittedMarkers{},faultCompletedMarkers{};
    void FlushFaultChunk() {
        // Full barriers split command streams into GPFIFO entries. Submit a
        // bounded prefix instead of letting diagnostic entries fill one kickoff.
        DkFence chunkFence{};dkCmdBufSignalFence(commands,&chunkFence,true);
        const auto list=dkCmdBufFinishList(commands);PublishUploads();__sync_synchronize();
        faultSubmittedMarkers=faultMarkerRecords.size();
        dkQueueSubmitCommands(queue,list);dkQueueFlush(queue);
        if(!FenceSucceeded(chunkFence)) {
            Debug(this,"GPU checkpoint chunk",DkResult_Fail,"Diagnostic command chunk failed to complete");
            throw std::runtime_error("Native GPU checkpoint chunk failed; see NFSHP2_native_error.txt");
        }
        faultCompletedMarkers=faultSubmittedMarkers;
        // Subsequent CPU-written uniform slots are published before their next
        // chunk is submitted. Invalidate the shader caches at that boundary.
        dkCmdBufBarrier(commands,DkBarrier_None,DkInvalidateFlags_Shader);
    }
    void FaultMark(const char* operation,const VkDrawBatch* batch=nullptr,std::uint64_t source=0,std::uint64_t destination=0) {
        if(faultMarkerRecords.size()>=FaultMarkerCapacity)return;
        if(faultMarkerRecords.size() && faultMarkerRecords.size()%FaultChunkMarkers==0)FlushFaultChunk();
        const auto slot=faultMarkerRecords.size();
        faultMarkerRecords.push_back({operation,batch ? *batch:VkDrawBatch{},source,destination});
        // Investigation only: drain prior work before reporting this checkpoint.
        // CPU metadata stays in memory; write it to disk only if the queue fails.
        dkCmdBufBarrier(commands,DkBarrier_Full,0);
        dkCmdBufReportCounter(commands,DkCounter_Timestamp,faultMarkers.Gpu()+slot*32);
    }
    void DumpFaultMarkers(std::FILE* output) const {
        if(!faultMarkers.block) {std::fprintf(output,"GPU checkpoints: not initialized\n");return;}
        const auto* reports=static_cast<const volatile std::uint64_t*>(faultMarkers.Cpu());
        // A submission refusal does not stop the GPU. Snapshot once so the
        // summary and individual records refer to the same observation.
        std::vector<std::uint64_t> snapshot(faultMarkerRecords.size());
        for(std::size_t i=0;i<snapshot.size();++i)snapshot[i]=reports[i*4+1];
        std::size_t last=0;bool found=false;
        for(std::size_t i=0;i<snapshot.size();++i)if(snapshot[i]) {last=i;found=true;}
        std::fprintf(output,"GPU checkpoints: recorded=%zu last_reported=%lld capacity=%zu submitted_prefix=%zu completed_prefix=%zu chunk_limit=%zu; serialized validation build\n",
            faultMarkerRecords.size(),found ? static_cast<long long>(last):-1ll,FaultMarkerCapacity,
            faultSubmittedMarkers,faultCompletedMarkers,FaultChunkMarkers);
        const auto first=found && last>2 ? last-2:0;
        const auto end=std::min(faultMarkerRecords.size(),(found ? last:0)+5);
        for(auto i=first;i<end;++i) {
            const auto& record=faultMarkerRecords[i];const auto& b=record.batch;
            std::fprintf(output,"  checkpoint=%zu reported=%u operation=%s target=%d sampled=%d texture=%zu function=%d alpha=%d category=%u first=%u count=%u indexed=%u resident_vertices=%u resident_indices=%u instances=%u indirect=%u shading=%u transform=%u minification=%d resource0=0x%012llx resource1=0x%012llx\n",
                i,snapshot[i]!=0,record.operation,b.target,b.sampledTarget,b.texture,b.textureFunction,b.alphaTest,
                static_cast<unsigned>(b.diagnosticCategory),b.first,b.count,b.indexed,b.residentGeometry,b.residentIndices,
                b.nativeInstanceCount,b.nativeIndirectTransform,b.nativeShadingIndex,b.nativeTransformIndex,b.minification,
                static_cast<unsigned long long>(record.source),static_cast<unsigned long long>(record.destination));
        }
    }
#endif
    std::vector<std::unique_ptr<NativeDkMemory>> commandMemory,staging;
    std::size_t stagingPage{};
    std::uint32_t stagingOffset{};
    NativeDkMemory descriptors,residentVertices,residentIndices,timestamps;
    double completedGpuMilliseconds{};
    std::uint64_t completedGpuFrame{};
    bool completedGpuTimeValid{};
    struct DiagnosticSegment {std::uint16_t begin{},end{};std::uint8_t category{};std::int8_t target{-1};};
    std::array<DiagnosticSegment,DkDiagnosticSegments> diagnosticSegments{};
    std::size_t diagnosticSegmentCount{},diagnosticStampCount{};
    bool diagnosticGpuActive{},diagnosticGpuTruncated{},diagnosticCpuActive{};
    std::uint32_t diagnosticTargetMask{};
    std::size_t diagnosticCpuCategory{nativeRenderCategoryCount};
    int diagnosticCpuTarget{-1};
    std::chrono::steady_clock::time_point diagnosticCpuStarted{};
    NativeRenderDiagnosticFrame completedDiagnostic;
    std::unique_ptr<NativeDkMemory> vertices,indices,glyphs,uniforms;
    NativeDkShader vertexShader,fragmentShader;
    std::array<NativeDkShader,dkFragmentVariantCount> fragmentVariants;
    NativeDkDrawState drawState;
    std::array<std::unique_ptr<NativeDkSurface>,3> swapImages;
    std::vector<std::uint32_t> freeImageSlots;
    std::vector<std::unique_ptr<NativeDkSurface>> retiredSurfaces;
    std::vector<std::unique_ptr<NativeDkMemory>> retiredBuffers;
    std::uint64_t retiredSurfaceCount{},retiredBufferCount{};
    std::uint32_t nextImageSlot{},nextSamplerSlot{};
#ifdef HP2_DEKO3D_FRAME_TEXTURE
    DkImage frameDataImage{};
    std::uint32_t frameDataSlot{};
#endif
    std::map<std::array<std::uint32_t,5>,std::uint32_t> samplerCache;
    std::map<std::int32_t,NativeDkTarget> renderedTargets;
    std::unique_ptr<NativeDkSurface> fogSnapshot,focusBlur;
    std::vector<NativeDkTexture> textures;
    std::unordered_map<VkNativeTextureKey,std::size_t,VkNativeTextureKeyHash> textureIndices;
    std::vector<VkVertex> gatheredVertices;
    std::vector<std::uint32_t> gatheredIndices;
    std::vector<VkDrawBatch> gatheredBatches;
    std::vector<VkDrawBatch> targetBatchScratch;
    std::vector<const VkResidentGeometryEntry*> targetSpanScratch;
    std::vector<std::array<float,4>> gatheredGlyphBounds;
    std::vector<const VkResidentGeometryEntry*> gatheredResidentIndexSpans;
    VkResidentGeometryCache residentGeometry;
    VkResidentIndexCache residentIndexCache;
    VkSceneryPacketCache sceneryPackets;
    VkNativeFrameShading nativeFrameShading;
    std::vector<VkSolidStripJob> nativeStripJobs;
    std::deque<EcstasyDrawCommand> sceneryRunFallbacks;
    std::vector<VkNativeStripWorkRange> nativeWorkRanges;
    std::uint64_t gatherSerial{},nextSubmission{},nextTextureGeneration{},residentFrameVertices{},residentFrameIndices{};
    struct {EcstasyNativeHistoryReaders historyReaders;} preparedFrame;
    struct NativeDepthPalette {
        const EcstasyDepthPalettePass* source{};
        std::array<std::uint32_t,256> colors{};
        std::array<std::array<float,4>,256> converted{};
        std::uint64_t gathered{};std::uint32_t offset{};bool valid{};
    };
    std::array<NativeDepthPalette,8> depthPaletteCache{};
    struct DepthReadback {
        EcstasyDepthTransfer request;
        std::unique_ptr<NativeDkMemory> buffer;
        std::uint32_t width{},height{};
        std::int32_t left{},top{};
        float sx{},sy{};
        std::array<double,2> translation{};
    };
    std::vector<DepthReadback> depthReadbacks;
    std::vector<std::unique_ptr<NativeDkMemory>> depthReadbackPool;
    std::array<std::vector<const VkDrawBatch*>,15> targetPackets;

    bool FenceSucceeded(DkFence& completion) {
        if(dkQueueIsInErrorState(queue))return false;
        const auto result=dkFenceWait(&completion,5'000'000'000ll);
        // The driver releases semaphore waiters when a queue fails. Recheck
        // after waiting before accepting uploads/readbacks or another submit.
        return result==DkResult_Success && !dkQueueIsInErrorState(queue);
    }
    static void Fault(const char* context,const char* message) noexcept {
        try {
            const auto file=std::string(nx::installDirectory)+"/NFSHP2_native_error.txt";
            if(auto* output=std::fopen(file.c_str(),"a")) {
                static std::atomic<bool> identified{};
                if(!identified.exchange(true))std::fprintf(output,"native.error_build compiled=%s %s gpu_validation=%u frame_data=%s\n",__DATE__,__TIME__,
#ifdef HP2_NATIVE_GPU_VALIDATION
                    1u,
#else
                    0u,
#endif
#ifdef HP2_DEKO3D_FRAME_TEXTURE
                    "texture"
#else
                    "storage"
#endif
                );
                std::fprintf(output,"%s: %s\n",context ? context:"native GPU",message ? message:"");std::fclose(output);
            }
        } catch(...) {}
    }
    static void Debug(void* userData,const char* context,DkResult result,const char* message) noexcept {
        // Deko3D's GPU page/method/timeout details arrive as success-coded
        // WarningMsg callbacks. Validation trainers must retain those lines.
        constexpr bool warnings=
#ifdef HP2_NATIVE_GPU_VALIDATION
            true;
#else
            false;
#endif
        if(result!=DkResult_Success || (warnings && message && *message))Fault(context,message);
#ifdef HP2_NATIVE_GPU_VALIDATION
        auto* self=static_cast<Storage*>(userData);
        if(self && (result!=DkResult_Success || (message &&
            (std::strstr(message,"GPU page fault") || std::strstr(message,"GPU method error") || std::strstr(message,"timeout")))) &&
            !self->gpuFaultCaptured.exchange(true)) {
            try {
                const auto file=std::string(nx::installDirectory)+"/NFSHP2_native_error.txt";
                if(auto* output=std::fopen(file.c_str(),"a")) {
                    std::fprintf(output,"GPU fault context: submission=%llu completed=%llu batches=%zu vertices=%zu indices=%zu frame_vectors=%zu uniform_bytes=%u\n",
                        static_cast<unsigned long long>(self->nextSubmission),static_cast<unsigned long long>(self->completedGpuFrame),
                        self->gatheredBatches.size(),self->gatheredVertices.size(),self->gatheredIndices.size(),
                        self->gatheredGlyphBounds.size(),self->uniformAt);
                    self->DumpFaultMarkers(output);NativeDkMemory::DumpMemory(output);std::fclose(output);
                }
            } catch(...) {}
        }
#else
        (void)userData;
#endif
    }
    static void MoreCommands(void* context,DkCmdBuf buffer,std::size_t required) {
        auto& self=*static_cast<Storage*>(context);
        auto memory=std::make_unique<NativeDkMemory>();
        memory->Allocate(self.device,std::max<std::size_t>(required,4u<<20),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"command memory");
        dkCmdBufAddMemory(buffer,memory->block,0,memory->size);self.commandMemory.push_back(std::move(memory));
    }
    explicit Storage(const EcstasyVulkanOptions& value):options(value) {
        try {
            Require(options.width && options.height,"Native GPU target has no dimensions");
            DkDeviceMaker maker;dkDeviceMakerDefaults(&maker);maker.cbDebug=Debug;maker.userData=this;
            maker.flags=DkDeviceFlags_DepthZeroToOne|DkDeviceFlags_OriginUpperLeft;
            device=dkDeviceCreate(&maker);Require(device!=nullptr,"Cannot create native GPU device");
            DkQueueMaker queueMaker;dkQueueMakerDefaults(&queueMaker,device);
            queueMaker.flags=DkQueueFlags_Graphics|DkQueueFlags_MediumPrio|DkQueueFlags_EnableZcull;
            queue=dkQueueCreate(&queueMaker);Require(queue!=nullptr,"Cannot create native GPU queue");
            DkCmdBufMaker commandMaker;dkCmdBufMakerDefaults(&commandMaker,device);
            commandMaker.userData=this;commandMaker.cbAddMem=MoreCommands;
            commands=dkCmdBufCreate(&commandMaker);Require(commands!=nullptr,"Cannot create native GPU command buffer");
            MoreCommands(this,commands,4u<<20);
            descriptors.Allocate(device,DkDescriptorCount*sizeof(DkImageDescriptor)+DkSamplerCount*sizeof(DkSamplerDescriptor),
                DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"image/sampler descriptors");
#ifdef HP2_DEKO3D_FRAME_TEXTURE
            // Reserve this descriptor for the lifetime of the queue. Update it
            // only after EnsureRecording has retired the previous frame.
            frameDataSlot=ImageSlot();
#endif
            timestamps.Allocate(device,DkTimestampBytes,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"GPU timestamps");
#ifdef HP2_NATIVE_GPU_VALIDATION
            faultMarkers.Allocate(device,FaultMarkerCapacity*32,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"GPU fault checkpoints");
#endif
            InitializeShaders();
            constexpr std::uint32_t geometryBudget=64u<<20;
            residentGeometry.Configure(geometryBudget/VkResidentGeometryCache::SlotBytes);
            sceneryPackets.Configure(residentGeometry.Capacity());residentIndexCache.Configure((geometryBudget/4)/sizeof(std::uint32_t));
            residentVertices.Allocate(device,geometryBudget,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached,"resident vertices");
            residentIndices.Allocate(device,geometryBudget/4,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached,"resident indices");
            CreateSwapchain();
            platform::RecordSessionEvent("renderer.backend",
#ifdef __SWITCH2__
                "Drako3D native Ampere"
#else
                "Deko3D native Maxwell"
#endif
            );
        } catch(...) {Close();throw;}
    }
    ~Storage() {Close();}
    void Close() noexcept {
        if(queue)dkQueueWaitIdle(queue);
        depthReadbacks.clear();depthReadbackPool.clear();textures.clear();renderedTargets.clear();fogSnapshot.reset();focusBlur.reset();
        retiredSurfaces.clear();retiredBuffers.clear();
        if(swapchain) {dkSwapchainDestroy(swapchain);swapchain=nullptr;}
        for(auto& image:swapImages)image.reset();
        if(commands) {dkCmdBufDestroy(commands);commands=nullptr;}
        staging.clear();commandMemory.clear();vertices.reset();indices.reset();glyphs.reset();uniforms.reset();
        // GPU allocations and shaders must die before their device.
        for(auto* memory:{&descriptors,&residentVertices,&residentIndices,&timestamps,&vertexShader.code,&fragmentShader.code})
            if(memory->block) {dkMemBlockDestroy(memory->block);memory->block=nullptr;}
        for(auto& shader:fragmentVariants)if(shader.code.block) {
            dkMemBlockDestroy(shader.code.block);shader.code.block=nullptr;
        }
#ifdef HP2_NATIVE_GPU_VALIDATION
        if(faultMarkers.block) {dkMemBlockDestroy(faultMarkers.block);faultMarkers.block=nullptr;}
#endif
        if(queue) {dkQueueDestroy(queue);queue=nullptr;}
        if(device) {dkDeviceDestroy(device);device=nullptr;}
    }
    void InitializeShaders() {
#ifdef __SWITCH2__
        const auto compile=[&](NativeDkShader& shader,const char* source,int stage) {
            // libounce uses software TLS; NAK's Rust runtime reads TPIDR_EL0.
            std::uint64_t old;asm volatile("mrs %0, tpidr_el0":"=r"(old));
            const auto tls=reinterpret_cast<std::uint64_t>(::__aarch64_read_tp());
            asm volatile("msr tpidr_el0, %0"::"r"(tls):"memory");
            std::size_t size{};char* log{};void* image=uam2rtCompileGlsl(source,stage,&size,&log,nullptr);
            asm volatile("msr tpidr_el0, %0"::"r"(old):"memory");
            const std::string failure=log?log:"uam2rt returned no shader";
            if(log)uam2rtFree(log);
            if(!image || !size) {if(image)uam2rtFree(image);throw std::runtime_error(failure);}
            try {shader.Initialize(device,static_cast<const unsigned char*>(image),size);}
            catch(...) {uam2rtFree(image);throw;}
            uam2rtFree(image);
        };
        compile(vertexShader,dkVertexGLSL,Uam2rtStage_Vertex);compile(fragmentShader,dkFragmentGLSL,Uam2rtStage_Fragment);
        for(std::size_t i=0;i<fragmentVariants.size();++i)
            compile(fragmentVariants[i],dkFragmentSources[i],Uam2rtStage_Fragment);
#else
        vertexShader.Initialize(device,dkVertexProgram,sizeof(dkVertexProgram));
        fragmentShader.Initialize(device,dkFragmentProgram,sizeof(dkFragmentProgram));
        for(std::size_t i=0;i<fragmentVariants.size();++i)
            fragmentVariants[i].Initialize(device,dkFragmentSources[i].bytes,dkFragmentSources[i].size);
#endif
    }
    std::uint32_t ImageSlot() {
        if(!freeImageSlots.empty()) {const auto slot=freeImageSlots.back();freeImageSlots.pop_back();return slot;}
        Require(nextImageSlot<DkDescriptorCount,"Native image descriptor slots exhausted");return nextImageSlot++;
    }
    void Release(std::unique_ptr<NativeDkSurface>& surface) {
        if(!surface)return;
        if(frameRecording || pending) {
            // A previous-frame fence does not retire earlier commands in the
            // list being recorded. Keep both the allocation and descriptor slot
            // until this frame completes, including queued texture uploads.
            retiredSurfaces.push_back(std::move(surface));++retiredSurfaceCount;
        } else {freeImageSlots.push_back(surface->slot);surface.reset();}
    }
    void ReclaimRetired() {
        for(const auto& surface:retiredSurfaces)freeImageSlots.push_back(surface->slot);
        retiredSurfaces.clear();retiredBuffers.clear();
    }
    std::unique_ptr<NativeDkSurface> Surface(std::uint32_t width,std::uint32_t height,
        DkImageFormat format=DkImageFormat_RGBA8_Unorm,std::uint32_t levels=1,bool present=false) {
        auto surface=std::make_unique<NativeDkSurface>();surface->width=width;surface->height=height;surface->levels=levels;
        DkImageLayoutMaker maker;dkImageLayoutMakerDefaults(&maker,device);
        maker.flags=DkImageFlags_UsageRender|(present ? DkImageFlags_UsagePresent:0);
        maker.format=format;maker.dimensions[0]=width;maker.dimensions[1]=height;maker.mipLevels=levels;
        DkImageLayout layout;dkImageLayoutInitialize(&layout,&maker);
        surface->memory.Allocate(device,dkImageLayoutGetSize(&layout),DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image,
            present ? "presentation image":format==DkImageFormat_ZF32 ? "depth image":"color/texture image");
        dkImageInitialize(&surface->image,&layout,surface->memory.block,0);
#ifdef HP2_NATIVE_GPU_VALIDATION
        surface->memory.TrackImage(surface->image);
#endif
        surface->slot=ImageSlot();auto view=surface->View();view.mipLevelCount=levels;
        if constexpr(platform::nativeDiagnosticsEnabled) {++statistics.nativeDiagnostics.allocations;statistics.nativeDiagnostics.allocationBytes+=surface->memory.size;}
        auto* descriptor=static_cast<DkImageDescriptor*>(descriptors.Cpu())+surface->slot;
        dkImageDescriptorInitialize(descriptor,&view,false,false);descriptorsDirty=true;return surface;
    }
    std::uint32_t Sampler(DkFilter filter,DkMipFilter mip,DkWrapMode u,DkWrapMode v,float maxLod) {
        const std::array<std::uint32_t,5> key{{static_cast<std::uint32_t>(filter),static_cast<std::uint32_t>(mip),
            static_cast<std::uint32_t>(u),static_cast<std::uint32_t>(v),static_cast<std::uint32_t>(maxLod)}};
        if(const auto found=samplerCache.find(key);found!=samplerCache.end())return found->second;
        Require(nextSamplerSlot<DkSamplerCount,"Native sampler descriptors exhausted");
        DkSampler sampler;dkSamplerDefaults(&sampler);sampler.minFilter=filter;sampler.magFilter=filter;
        sampler.mipFilter=mip;sampler.wrapMode[0]=u;sampler.wrapMode[1]=v;sampler.wrapMode[2]=DkWrapMode_ClampToEdge;
        sampler.lodClampMax=maxLod;
        if(options.textureFilter==EcstasyTextureFilter::Anisotropic && mip!=DkMipFilter_None)
            sampler.maxAnisotropy=std::clamp(static_cast<float>(options.anisotropy),1.0f,16.0f);
        auto* bytes=static_cast<unsigned char*>(descriptors.Cpu())+DkDescriptorCount*sizeof(DkImageDescriptor);
        dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(bytes)+nextSamplerSlot,&sampler);
        descriptorsDirty=true;
        samplerCache.emplace(key,nextSamplerSlot);return nextSamplerSlot++;
    }
    std::uint32_t targetSampler{};
    void CreateSwapchain() {
        const DkImage* images[3];
        for(std::size_t at=0;at<swapImages.size();++at) {swapImages[at]=Surface(options.width,options.height,DkImageFormat_RGBA8_Unorm,1,true);images[at]=&swapImages[at]->image;}
        DkSwapchainMaker maker;dkSwapchainMakerDefaults(&maker,device,options.nativeWindow,images,3);
        swapchain=dkSwapchainCreate(&maker);Require(swapchain!=nullptr,"Cannot create native GPU swapchain");
#ifdef __SWITCH2__
        // A legacy swap interval withdraws VI2's 120 Hz/VRR request. Apply
        // the display policy after opening the native swapchain's layer.
        nx::UpdateDisplayRefresh(true);
#else
        dkSwapchainSetSwapInterval(swapchain,options.vsync ? 1u:0u);
#endif
        if(!nextSamplerSlot)targetSampler=Sampler(DkFilter_Linear,DkMipFilter_None,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,0);
    }
    void Wait() {
        if(pending) {
            const auto waitStarted=std::chrono::steady_clock::now();
            if(!FenceSucceeded(fence)) {
                char detail[256];std::snprintf(detail,sizeof(detail),
                    "Native queue failed or did not finish within five seconds; queue_error=%u retired_images=%zu retired_buffers=%zu total_retired_images=%llu total_retired_buffers=%llu",
                    dkQueueIsInErrorState(queue) ? 1u:0u,retiredSurfaces.size(),retiredBuffers.size(),static_cast<unsigned long long>(retiredSurfaceCount),
                    static_cast<unsigned long long>(retiredBufferCount));
                Fault("GPU completion",detail);
                throw std::runtime_error("Native GPU completion failed; see NFSHP2_native_error.txt");
            }
            statistics.fenceWaitMilliseconds+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-waitStarted).count();
            const auto* report=static_cast<const std::uint64_t*>(timestamps.Cpu());
            completedGpuTimeValid=report[5]>=report[1];
            if(completedGpuTimeValid)completedGpuMilliseconds=static_cast<double>(dkTimestampToNs(report[5]-report[1]))/1'000'000.0;
            completedGpuFrame=nextSubmission;pending=false;DiagnosticCollect();PublishDepth();
            ReclaimRetired();
        }
    }
    void Begin() {
        Wait();dkCmdBufClear(commands);drawState={};uploadsPending=false;
        // Reuse mapped upload pages; retire an idle cold-load peak periodically.
        if(nextSubmission%120u==0 && staging.size()>stagingPage+1)staging.resize(stagingPage+1);
        stagingPage=0;stagingOffset=0;
        // Reattach retained command blocks after Clear (capacity is reused).
        for(auto& memory:commandMemory)dkCmdBufAddMemory(commands,memory->block,0,memory->size);
        dkCmdBufBindImageDescriptorSet(commands,descriptors.Gpu(),DkDescriptorCount);
        dkCmdBufBindSamplerDescriptorSet(commands,descriptors.Gpu()+DkDescriptorCount*sizeof(DkImageDescriptor),DkSamplerCount);
    }
    void EnsureRecording() {
        if(frameRecording)return;
        // CPU-only Gather may run while the preceding submission is in flight.
        // Any GPU allocation replacement/upload must retire that submission.
        Begin();++nextSubmission;frameRecording=true;
#ifdef HP2_NATIVE_GPU_VALIDATION
        faultMarkerRecords.clear();std::memset(faultMarkers.Cpu(),0,faultMarkers.size);
        faultSubmittedMarkers=faultCompletedMarkers=0;
#endif
        dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu());
        DiagnosticStart();
    }
    NativeDkUpload Stage(const void* bytes,std::size_t size) {
        const auto reserved=dkAligned(size,256);
        for(;;) {
            if(stagingPage==staging.size()) {
                auto memory=std::make_unique<NativeDkMemory>();
                memory->Allocate(device,std::max<std::uint32_t>(reserved,4u<<20),DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached,"texture staging");
                if constexpr(platform::nativeDiagnosticsEnabled) {++statistics.nativeDiagnostics.allocations;statistics.nativeDiagnostics.allocationBytes+=memory->size;}
                staging.push_back(std::move(memory));
            }
            auto& memory=*staging[stagingPage];
            if(reserved<=memory.size-stagingOffset) {
                const auto offset=stagingOffset;stagingOffset+=reserved;
                if(size)std::memcpy(static_cast<unsigned char*>(memory.Cpu())+offset,bytes,size);
                memory.Written(offset,size);
                if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.uploadBytes+=size;
                return {&memory,offset};
            }
            ++stagingPage;stagingOffset=0;
        }
    }
    void Buffer(std::unique_ptr<NativeDkMemory>& buffer,const void* data,std::size_t bytes,const char* name) {
        if(!buffer || buffer->size<bytes) {
            auto replacement=std::make_unique<NativeDkMemory>();
            replacement->Allocate(device,std::max<std::size_t>(bytes,256),DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached,name);
            if(buffer && (frameRecording || pending)) {retiredBuffers.push_back(std::move(buffer));++retiredBufferCount;}
            buffer=std::move(replacement);
            if constexpr(platform::nativeDiagnosticsEnabled) {++statistics.nativeDiagnostics.allocations;statistics.nativeDiagnostics.allocationBytes+=buffer->size;}
        }
        if(bytes && data) {
            std::memcpy(buffer->Cpu(),data,bytes);buffer->Written(0,bytes);
            if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.uploadBytes+=bytes;
        }
    }
#ifdef HP2_DEKO3D_FRAME_TEXTURE
    void BindFrameTexture() {
        DkImageLayoutMaker maker;dkImageLayoutMakerDefaults(&maker,device);
        maker.type=DkImageType_Buffer;maker.format=DkImageFormat_RGBA32_Uint;maker.flags=0;
        maker.dimensions[0]=static_cast<std::uint32_t>(std::max<std::size_t>(gatheredGlyphBounds.size(),1));
        DkImageLayout layout;dkImageLayoutInitialize(&layout,&maker);
        Require(dkImageLayoutGetSize(&layout)<=glyphs->size,"Native frame texture exceeds its backing buffer");
        dkImageInitialize(&frameDataImage,&layout,glyphs->block,0);
        DkImageView view;dkImageViewDefaults(&view,&frameDataImage);
        auto* table=static_cast<DkImageDescriptor*>(descriptors.Cpu());
        dkImageDescriptorInitialize(table+frameDataSlot,&view,false,false);descriptorsDirty=true;
        const auto handle=dkMakeTextureHandle(frameDataSlot,targetSampler);
        dkCmdBufBindTextures(commands,DkStage_Vertex,0,&handle,1);
        dkCmdBufBindTextures(commands,DkStage_Fragment,3,&handle,1);
    }
#endif
    NativeDkTarget& Target(std::int32_t id,std::uint32_t width,std::uint32_t height) {
        auto& target=renderedTargets[id];
        if(!target.color || target.width!=width || target.height!=height) {
            EnsureRecording();target.presentationColor=nullptr;
            Release(target.color);Release(target.depth);Release(target.previous);Release(target.feedback);
            target.width=width;target.height=height;target.color=Surface(width,height);
            target.depth=Surface(width,height,DkImageFormat_ZF32);target.previous=Surface(width,height);target.feedback=Surface(width,height);
            target.initialized=target.previousValid=target.previousAliasesColor=target.feedbackValid=false;
        }
        return target;
    }
    void UploadTexture(const TextureInfo& texture,std::size_t index,bool repeatedPadding) {
        EnsureRecording();
        NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuTextureMs);
        DiagnosticCategory(NativeRenderCategory::Copies);
        const auto* wire=texture.descriptor->authoredRecord;
        const auto levels=static_cast<std::uint32_t>(wire[0x6e])+1u;
        Require(levels<=7 && wire[0x70]<=5,"Native texture mip/filter metadata is invalid");
        const auto base=static_cast<std::size_t>(ReadU32(wire+0x44));
        auto& target=textures[index];std::size_t sourceBytes=0;
        for(std::uint32_t level=0;level<levels;++level) {
            std::uint32_t width{},height{};const auto bytes=base>>(2u*level);
            auto rgba=DecodeTextureMipRgba(texture,level,sourceBytes,bytes,width,height,repeatedPadding);sourceBytes+=bytes;
            if(!level) {
                nx::OverrideControllerTexture(texture.descriptor->key,width,height,rgba);
                if(!target.surface || target.width!=width || target.height!=height || target.levels!=levels ||
                    std::memcmp(wire,target.sourceDescriptor.data(),target.sourceDescriptor.size())!=0) {
                    Release(target.surface);target.surface=Surface(width,height,DkImageFormat_RGBA8_Unorm,levels);
                    target.width=width;target.height=height;target.levels=levels;
                    const auto u=wire[0x4c]&1u ? DkWrapMode_Repeat:DkWrapMode_ClampToEdge;
                    const auto v=wire[0x4c]&2u ? DkWrapMode_Repeat:DkWrapMode_ClampToEdge;
                    const auto min=wire[0x70];const bool authored=options.textureFilter==EcstasyTextureFilter::Authored;
                    const auto filter=authored && !(min==1 || min>=4) ? DkFilter_Nearest:DkFilter_Linear;
                    const auto mip=authored && !(min==3 || min==5) ? DkMipFilter_Nearest:DkMipFilter_Linear;
                    target.samplers[0]=Sampler(filter,mip,u,v,static_cast<float>(levels-1));
                    target.samplers[1]=Sampler(authored && !wire[0x6f] ? DkFilter_Nearest:DkFilter_Linear,DkMipFilter_None,u,v,0);
                    target.samplers[2]=Sampler(DkFilter_Linear,DkMipFilter_None,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,0);
                }
            }
            const auto upload=Stage(rgba.data(),rgba.size());auto view=target.surface->View(level);
            // Zero strides select tightly packed bytes (explicit strides are bytes, not texels).
            const DkCopyBuf source{upload.Gpu(),0,0};const DkImageRect region{0,0,0,width,height,1};
            dkCmdBufCopyBufferToImage(commands,&source,&view,&region,0);uploadsPending=true;
            ++statistics.textureUploads;statistics.textureUploadBytes+=rgba.size();
        }
        target.source=&texture;target.repeatedPadding=repeatedPadding;target.scenery={};
        target.sourcePixels.assign(texture.pixels.Data(),texture.pixels.Data()+sourceBytes);
        target.sourcePalette.clear();target.sourcePaletteBytes=texture.paletteBytes;
        if(texture.paletteBytes>0)target.sourcePalette.assign(texture.palette.Data(),texture.palette.Data()+texture.paletteBytes);
        std::copy_n(wire,target.sourceDescriptor.size(),target.sourceDescriptor.begin());target.CaptureOwners(texture);
        target.generation=++nextTextureGeneration;target.uploadCompleted=true;
    }
    std::uint32_t DepthPalette(const EcstasyDepthPalettePass& palette) {
        auto& cache=depthPaletteCache[reinterpret_cast<std::uintptr_t>(&palette)&7u];
        if(cache.source!=&palette || cache.gathered!=gatherSerial) {
            cache.source=&palette;cache.gathered=gatherSerial;cache.offset=static_cast<std::uint32_t>(gatheredGlyphBounds.size());
            for(const auto color:palette.palette)gatheredGlyphBounds.push_back({{
                static_cast<float>(color&255)/255.0f,static_cast<float>((color>>8)&255)/255.0f,
                static_cast<float>((color>>16)&255)/255.0f,static_cast<float>(color>>24)/128.0f}});
        }
        return cache.offset;
    }
    void Gather(const EcstasyFrame&,std::vector<VkVertex>&,std::vector<std::uint32_t>&,std::vector<VkDrawBatch>&);
    void RetireTextures(const EcstasyFrame& frame) {
        if(std::all_of(textures.begin(),textures.end(),[](const auto& t){return t.OwnersAlive();}))return;
        std::vector<VkNativeTextureKey> referenced;CollectNativeTextureReferences(referenced,frame.Commands());
        std::vector<std::size_t> remap(textures.size(),~std::size_t(0));std::size_t output=0;
        for(std::size_t input=0;input<textures.size();++input) {
            auto& texture=textures[input];
            if(!texture.OwnersAlive() && !NativeTextureReferenced(referenced,{texture.source,texture.repeatedPadding})) {
                EnsureRecording();
                Release(texture.surface);continue;
            }
            remap[input]=output;
            if(input!=output)textures[output]=std::move(texture);
            ++output;
        }
        textures.resize(output);
        for(auto at=textureIndices.begin();at!=textureIndices.end();) {
            const auto mapped=remap.at(at->second);
            if(mapped==~std::size_t(0))at=textureIndices.erase(at);
            else {at->second=mapped;++at;}
        }
    }
    void Draw(const VkDrawBatch&);
    void RenderTarget(std::int32_t,std::array<unsigned char,15>&,bool);
    void Copy(NativeDkSurface&,NativeDkSurface&);
    void RecordDepth(const EcstasyFrame&);
    void PlanHistory();
    void PublishUploads() {
        NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuFlushMs);
        const auto publish=[&](NativeDkMemory& buffer) {
            const auto bytes=buffer.Publish(platform::nativeDiagnosticsEnabled ? &statistics.nativeDiagnostics.flushCalls:nullptr);
            if constexpr(platform::nativeDiagnosticsEnabled)if(bytes) {
                statistics.nativeDiagnostics.flushBytes+=bytes;
            }
        };
        for(auto* buffer:{vertices.get(),indices.get(),glyphs.get(),uniforms.get(),&residentVertices,&residentIndices})if(buffer)publish(*buffer);
        // A replaced buffer may still be read by commands earlier in this list.
        for(auto& buffer:retiredBuffers)publish(*buffer);
        for(auto& page:staging)publish(*page);
    }
    void DiagnosticStart();
    void DiagnosticCategory(NativeRenderCategory category,int target=-1);
    void DiagnosticEnd();
    void DiagnosticCollect();
    void DiagnosticMemory();
    void DiagnosticTarget(std::int32_t id,bool end) {
        if constexpr(platform::nativeDiagnosticsEnabled)if(statistics.nativeDiagnostics.cpuSample) {
            dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+(DkTargetStampBase+id*2+(end ? 1:0))*32);
            if(end)diagnosticTargetMask|=1u<<id;
        }
    }
    void DiagnosticBind(NativeRenderBind bind,std::uint64_t count=1) {
        if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.binds[static_cast<std::size_t>(bind)]+=count;
    }
    void PublishDepth();
    bool Render(EcstasyFrame*);
    bool CanRenderPrepared() const noexcept {return preparedValid && !preparedFrame.historyReaders.display && depthReadbacks.empty();}
    void InvalidatePrepared() noexcept {preparedValid=false;}
    void Resize(std::uint32_t width,std::uint32_t height) {
        Wait();dkQueueWaitIdle(queue);dkSwapchainDestroy(swapchain);swapchain=nullptr;
        for(auto& image:swapImages)Release(image);
        for(auto& item:renderedTargets) {Release(item.second.color);Release(item.second.depth);Release(item.second.previous);Release(item.second.feedback);}
        renderedTargets.clear();Release(fogSnapshot);Release(focusBlur);
        options.width=width;options.height=height;CreateSwapchain();preparedValid=false;
    }
    EcstasyVulkanColorReadback ReadColorTarget(std::int32_t);
    std::uint32_t uniformAt{};
    bool sceneHistoryBoundary{},displaySceneHistoryValid{},useDisplayHistory{},remapEnvironment{};
#ifdef HP2_NATIVE_GPU_VALIDATION
    void ValidateFrameTables() {
        const auto count=gatheredGlyphBounds.size();
        const auto range=[&](std::uint32_t first,std::uint64_t needed,const char* role) {
            if(first<=count && needed<=count-first)return;
            char detail[256];std::snprintf(detail,sizeof(detail),
                "%s out of range: index=%u count=%llu frame_vectors=%zu submission=%llu",
                role,first,static_cast<unsigned long long>(needed),count,
                static_cast<unsigned long long>(nextSubmission+(frameRecording ? 0u:1u)));
            Fault("CPU frame-table validation",detail);throw std::runtime_error(detail);
        };
        const auto word=[&](std::uint32_t first,std::size_t lane) {
            std::uint32_t value;std::memcpy(&value,&gatheredGlyphBounds[first][lane],sizeof(value));return value;
        };
        const auto shading=[&](std::uint32_t first) {
            if(!first)return;
            range(first,19,"shading record");
            const auto flags=word(first,0),mode=word(first,1),material=word(first,2);
            if(mode>3) {
                char detail[160];std::snprintf(detail,sizeof(detail),"invalid shading header: index=%u flags=0x%08x mode=0x%08x material=0x%08x",first,flags,mode,material);
                Fault("CPU frame-table validation",detail);throw std::runtime_error(detail);
            }
            if((mode&1u) || (flags&192u))range(material,519,"material record");
        };
        for(const auto& batch:gatheredBatches) {
            if(batch.nativeIndirectTransform) {
                range(batch.nativeTransformIndex,static_cast<std::uint64_t>(batch.nativeInstanceCount)*6,"instance records");
                for(std::uint32_t instance=0;instance<batch.nativeInstanceCount;++instance)
                    shading(word(batch.nativeTransformIndex+instance*6+5,1));
            } else shading(batch.nativeShadingIndex);
        }
        for(const auto& vertex:gatheredVertices)if(vertex.glyphBoundsIndex)range(vertex.glyphBoundsIndex,1,"streamed glyph bounds");
        for(const auto slot:residentGeometry.Active()) {
            const auto& entry=residentGeometry.Entry(slot);
            for(std::size_t i=0;i<entry.count;++i)if(entry.shadow[i].glyphBoundsIndex)
                range(entry.shadow[i].glyphBoundsIndex,1,"resident glyph bounds");
        }
    }
#endif
};

#include "ecstasy_gather.inc"
#include "ecstasy_dk_diagnostics.inc"

void EcstasyVulkanDevice::Storage::Copy(NativeDkSurface& source,NativeDkSurface& destination)
{
#ifdef HP2_NATIVE_GPU_VALIDATION
    FaultMark("copy.begin",nullptr,dkImageGetGpuAddr(&source.image),dkImageGetGpuAddr(&destination.image));
#endif
    DiagnosticCategory(NativeRenderCategory::Copies);
    if constexpr(platform::nativeDiagnosticsEnabled) {++statistics.nativeDiagnostics.copies;statistics.nativeDiagnostics.copyBytes+=static_cast<std::uint64_t>(source.width)*source.height*4;}
    Require(source.width==destination.width && source.height==destination.height,"Native image copy extents differ");
    dkCmdBufBarrier(commands,DkBarrier_Full,DkInvalidateFlags_Image);
    const auto from=source.View(),to=destination.View();
    const DkImageRect region{0,0,0,source.width,source.height,1};
    dkCmdBufCopyImage(commands,&from,&region,&to,&region,0);
    dkCmdBufBarrier(commands,DkBarrier_Full,DkInvalidateFlags_Image);
#ifdef HP2_NATIVE_GPU_VALIDATION
    FaultMark("copy.end",nullptr,dkImageGetGpuAddr(&source.image),dkImageGetGpuAddr(&destination.image));
#endif
}

void EcstasyVulkanDevice::Storage::Draw(const VkDrawBatch& batch)
{
    if(!batch.count || !batch.scissor.extent.width || !batch.scissor.extent.height)return;
    auto category=batch.cachedOpaqueScenery ? NativeRenderCategory::Scenery:batch.diagnosticCategory;
    if(batch.target==14)category=NativeRenderCategory::EnvironmentRemap;
    else if(batch.textureFunction==5)category=NativeRenderCategory::Fog;
    else if(batch.textureFunction==6)category=NativeRenderCategory::FocusMask;
    else if(batch.textureFunction==7 || batch.textureFunction==8)category=NativeRenderCategory::FocusBlur;
    else if(batch.textureFunction==4 || batch.textureFunction==9 || batch.textureFunction==10)category=NativeRenderCategory::Filters;
    NativeDkSurface* image{};std::array<std::uint32_t,3> samplers{{targetSampler,targetSampler,targetSampler}};
    NativeDkSurface* feedback{};
    if(batch.textureFunction==5 || batch.textureFunction==6)image=fogSnapshot.get();
    else if(batch.textureFunction==8)image=focusBlur.get();
    else if(batch.textureFunction==9)image=renderedTargets.at(batch.target).feedback.get();
    else if(batch.sampledTarget>=0) {
        auto& source=renderedTargets.at(batch.sampledTarget);
        if(batch.sampledPreviousFrame) {
            if(!source.previousValid || (batch.sampledTarget==0 && !useDisplayHistory))return;
            image=source.previousAliasesColor ? &source.Color():source.previous.get();
        } else image=&source.Color();
    } else {
        const auto& texture=textures.at(batch.texture);image=texture.surface.get();samplers=texture.samplers;
    }
    if(batch.textureFunction==10)feedback=renderedTargets.at(batch.target).feedback.get();
    Require(image!=nullptr,"Native draw has no sampled image");
#ifdef HP2_NATIVE_GPU_VALIDATION
    FaultMark("draw.begin",&batch,uniforms->Gpu()+uniformAt,dkImageGetGpuAddr(&image->image));
#endif
    DiagnosticCategory(category,batch.target);
    if constexpr(platform::nativeDiagnosticsEnabled) {
        auto& d=statistics.nativeDiagnostics;const auto kind=static_cast<std::size_t>(category);
        ++d.draws[kind];d.elements[kind]+=static_cast<std::uint64_t>(batch.count)*batch.nativeInstanceCount;++d.targetDraws.at(batch.target);
        d.indexedDraws+=batch.indexed;d.residentDraws+=batch.residentGeometry;
        if(batch.nativeInstanceCount>1) {++d.instancedDraws;d.sceneryInstances+=batch.nativeInstanceCount;}
    }
    if(descriptorsDirty) {
        dkCmdBufBarrier(commands,DkBarrier_None,DkInvalidateFlags_Descriptors);
        descriptorsDirty=false;
    }
    const bool ordinary=batch.sampledTarget<0 && batch.textureFunction!=5 && batch.textureFunction!=6 &&
        batch.textureFunction!=8 && batch.textureFunction!=9;
    const std::array<DkResHandle,3> handles{{dkMakeTextureHandle(image->slot,samplers[0]),
        dkMakeTextureHandle(image->slot,samplers[1]),
        dkMakeTextureHandle(feedback ? feedback->slot:image->slot,ordinary && !feedback ? samplers[2]:targetSampler)}};
    if(drawState.textures.Changed(handles)) {dkCmdBufBindTextures(commands,DkStage_Fragment,0,handles.data(),3);DiagnosticBind(NativeRenderBind::Textures);}
    const int fragment=NativeDkFragmentVariant(batch.textureFunction,batch.alphaTest,batch.untextured,batch.showcaseEnvironmentBlend);
    if(drawState.fragment!=fragment) {
        const DkShader* shader=fragment<0 ? &fragmentShader.shader:&fragmentVariants[static_cast<std::size_t>(fragment)].shader;
        dkCmdBufBindShaders(commands,DkStageFlag_Fragment,&shader,1);drawState.fragment=fragment;DiagnosticBind(NativeRenderBind::Shaders);
    }
    const DkViewport viewport{batch.viewport.x,batch.viewport.y,batch.viewport.width,batch.viewport.height,batch.viewport.minDepth,batch.viewport.maxDepth};
    const DkScissor scissor{static_cast<std::uint32_t>(batch.scissor.offset.x),static_cast<std::uint32_t>(batch.scissor.offset.y),batch.scissor.extent.width,batch.scissor.extent.height};
    if(drawState.viewport.Changed({{viewport.x,viewport.y,viewport.width,viewport.height,viewport.near,viewport.far}}))
        {dkCmdBufSetViewports(commands,0,&viewport,1);DiagnosticBind(NativeRenderBind::Viewport);}
    if(drawState.scissor.Changed({{scissor.x,scissor.y,scissor.width,scissor.height}}))
        {dkCmdBufSetScissors(commands,0,&scissor,1);DiagnosticBind(NativeRenderBind::Scissor);}
    if(drawState.depth.Changed((batch.depth ? 1u:0u)|(batch.depthWrite ? 2u:0u))) {
        DkDepthStencilState depth;dkDepthStencilStateDefaults(&depth);
        depth.depthTestEnable=batch.depth;depth.depthWriteEnable=batch.depthWrite;depth.depthCompareOp=DkCompareOp_Lequal;
        dkCmdBufBindDepthStencilState(commands,&depth);DiagnosticBind(NativeRenderBind::Depth);
    }
    if(drawState.blend.Changed({{batch.blend,batch.showcaseEnvironmentBlend ? 1u:0u}})) {
        DkBlendState blend;dkBlendStateDefaults(&blend);
        const int a=batch.blend&255u,b=(batch.blend>>8)&255u,c=(batch.blend>>16)&255u,d=batch.blend>>24;
        Require(a<=2 && b<=2 && c<=2 && d<=2,"Native ALPHA selector outside its defined domain");
        const auto factor=c==0 ? DkBlendFactor_SrcAlpha:c==1 ? DkBlendFactor_DstAlpha:DkBlendFactor_ConstAlpha;
        const auto inverse=c==0 ? DkBlendFactor_InvSrcAlpha:c==1 ? DkBlendFactor_InvDstAlpha:DkBlendFactor_InvConstAlpha;
        const auto coefficient=[&](int lane,bool& negative) {
            const int variable=(a==lane)-(b==lane),constant=(d==lane);negative=variable<0 && !constant;
            if(!variable)return constant ? DkBlendFactor_One:DkBlendFactor_Zero;
            if(variable==1 && !constant)return factor;
            if(variable==-1)return constant ? inverse:factor;
            throw std::runtime_error("Native ALPHA equation needs destination feedback");
        };
        bool sourceNegative{},destinationNegative{};
        blend.srcColorBlendFactor=coefficient(0,sourceNegative);blend.dstColorBlendFactor=coefficient(1,destinationNegative);
        blend.colorBlendOp=sourceNegative ? DkBlendOp_RevSub:destinationNegative ? DkBlendOp_Sub:DkBlendOp_Add;
        blend.srcAlphaBlendFactor=DkBlendFactor_One;blend.dstAlphaBlendFactor=DkBlendFactor_Zero;
        if(batch.showcaseEnvironmentBlend) {
            blend.srcColorBlendFactor=DkBlendFactor_One;blend.dstColorBlendFactor=DkBlendFactor_One;blend.colorBlendOp=DkBlendOp_Add;
        }
        DkColorState color;dkColorStateDefaults(&color);
        dkColorStateSetBlendEnable(&color,0,blend.srcColorBlendFactor!=DkBlendFactor_One ||
            blend.dstColorBlendFactor!=DkBlendFactor_Zero || blend.colorBlendOp!=DkBlendOp_Add);
        dkCmdBufBindColorState(commands,&color);dkCmdBufBindBlendState(commands,0,&blend);DiagnosticBind(NativeRenderBind::Blend,2);
    }
    if(drawState.blendConstant.Changed(batch.blendConstant))
        {dkCmdBufSetBlendConst(commands,batch.blendConstant,batch.blendConstant,batch.blendConstant,batch.blendConstant);DiagnosticBind(NativeRenderBind::BlendConstant);}
    NativeDkDrawParameters parameters{};
    parameters.draw.function=batch.textureFunction;parameters.draw.test=batch.alphaTest;
    parameters.draw.scale=batch.lodScale;parameters.draw.minification=batch.minification;
    parameters.draw.localToClip=batch.nativeLocalToClip;parameters.draw.clipMapping=batch.nativeClipMapping;
    parameters.draw.nativePositionMode=batch.nativeIndirectTransform ? 2:batch.nativeGpuPosition ? 1:0;
    parameters.draw.textureQScale=batch.nativeTextureQScale;
    parameters.draw.shadingIndex=batch.nativeIndirectTransform ? batch.nativeTransformIndex:batch.nativeShadingIndex;
    parameters.texturing=batch.untextured ? 0:1;parameters.clamp=batch.clampTopLeft;parameters.showcase=batch.showcaseEnvironmentBlend;
    std::array<std::uint32_t,32> parameterKey;std::memcpy(parameterKey.data(),&parameters,sizeof(parameters));
    if(drawState.parameters.Changed(parameterKey)) {
        Require(uniformAt+256u<=uniforms->size,"Native uniform ring exhausted");
        std::memcpy(static_cast<unsigned char*>(uniforms->Cpu())+uniformAt,&parameters,sizeof(parameters));
        uniforms->Written(uniformAt,sizeof(parameters));
        if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.uploadBytes+=sizeof(parameters);
        const auto address=uniforms->Gpu()+uniformAt;uniformAt+=256;
        dkCmdBufBindUniformBuffer(commands,DkStage_Vertex,0,address,256);dkCmdBufBindUniformBuffer(commands,DkStage_Fragment,0,address,256);DiagnosticBind(NativeRenderBind::Uniforms,2);
    }
    const auto& vertexBuffer=batch.residentGeometry ? residentVertices:*vertices;
    const DkBufExtents extent{vertexBuffer.Gpu(),vertexBuffer.size};
    if(drawState.vertexBuffer.Changed({{extent.addr,extent.size}})) {dkCmdBufBindVtxBuffers(commands,0,&extent,1);DiagnosticBind(NativeRenderBind::Vertices);}
    const auto primitive=batch.wireframe ? DkPrimitive_Lines:DkPrimitive_Triangles;
    if(batch.indexed) {
        const auto address=batch.residentIndices ? residentIndices.Gpu():indices->Gpu();
        if(drawState.indexBuffer.Changed(address)) {dkCmdBufBindIdxBuffer(commands,DkIdxFormat_Uint32,address);DiagnosticBind(NativeRenderBind::Indices);}
        dkCmdBufDrawIndexed(commands,primitive,batch.count,batch.nativeInstanceCount,batch.first,0,0);
    } else dkCmdBufDraw(commands,primitive,batch.count,1,batch.first,0);
#ifdef HP2_NATIVE_GPU_VALIDATION
    FaultMark("draw.end",&batch,uniforms->Gpu()+uniformAt,dkImageGetGpuAddr(&image->image));
#endif
}

void EcstasyVulkanDevice::Storage::RenderTarget(std::int32_t id,std::array<unsigned char,15>& visited,bool updateHistory)
{
    if(visited[id]==2)return;
    auto& target=renderedTargets.at(id);
    if(id==14 && target.initialized && !remapEnvironment) {visited[id]=2;return;}
    Require(visited[id]!=1,"Native render target dependency cycle");visited[id]=1;
    const auto& packets=targetPackets[id];
    for(const auto* packet:packets)if(packet->sampledTarget>=0 && packet->sampledTarget!=id && !packet->sampledPreviousFrame)
        RenderTarget(packet->sampledTarget,visited,updateHistory);
    auto bind=[&] {
        const auto color=target.Color().View(),depth=target.depth->View();const DkImageView* colors[]={&color};
        dkCmdBufBarrier(commands,DkBarrier_Fragments,DkInvalidateFlags_Image);
        dkCmdBufBindRenderTargets(commands,colors,1,&depth);
    };
    DiagnosticCategory(NativeRenderCategory::Setup,id);
    DiagnosticTarget(id,false);
    bind();
    // Full attachment clears must not inherit a previous view's scissor.
    const DkScissor full{0,0,target.width,target.height};dkCmdBufSetScissors(commands,0,&full,1);drawState.scissor.valid=false;
    const float clear[4]={0,0,0,1};
    // The mapped environment image accumulates partial face/back-patch
    // updates. Clearing it per pass makes untouched faces alternate black.
    if(id!=14 || !target.initialized)dkCmdBufClearColor(commands,0,DkColorMask_RGBA,clear);
    dkCmdBufClearDepthStencil(commands,true,1.0f,0,0);
    bool copiedDepth=false;std::uint32_t feedbackGroup=0;
    for(const auto* packet:packets) {
        const auto& batch=*packet;
        if(batch.textureFunction==12) {Copy(target.Color(),*target.feedback);target.feedbackValid=true;bind();continue;}
        if(batch.textureFunction==11) {
            if(updateHistory && target.feedbackValid) {Copy(*target.feedback,*target.previous);target.previousValid=true;}
            bind();continue;
        }
        if(batch.feedbackGroup && batch.feedbackGroup!=feedbackGroup) {
            Copy(target.Color(),*target.feedback);target.feedbackValid=true;feedbackGroup=batch.feedbackGroup;bind();
        }
        if((batch.textureFunction==5 || batch.textureFunction==6) && !copiedDepth) {
            if(!fogSnapshot || fogSnapshot->width!=target.width || fogSnapshot->height!=target.height) {
                Release(fogSnapshot);fogSnapshot=Surface(target.width,target.height,DkImageFormat_ZF32);
            }
            Copy(*target.depth,*fogSnapshot);copiedDepth=true;bind();
        }
        if(batch.textureFunction==8) {
            // The six authored focus offsets are already captured by Gather.
            Copy(target.Color(),*target.feedback);
            const auto blurWidth=std::max(1u,target.width/2),blurHeight=std::max(1u,target.height/2);
            if(!focusBlur || focusBlur->width!=blurWidth || focusBlur->height!=blurHeight) {
                Release(focusBlur);focusBlur=Surface(blurWidth,blurHeight);
            }
            const auto output=focusBlur->View();const DkImageView* outputs[]={&output};
            const DkScissor blurScissor{0,0,blurWidth,blurHeight};
            dkCmdBufBindRenderTargets(commands,outputs,1,nullptr);dkCmdBufSetScissors(commands,0,&blurScissor,1);drawState.scissor.valid=false;
            dkCmdBufClearColor(commands,0,DkColorMask_RGBA,clear);
            // TFX7 samples the unblurred scene; TFX8 composites the tap image.
            auto saved=std::move(focusBlur);focusBlur=std::move(target.feedback);
            for(std::int32_t tap=0;tap<batch.focusPassCount;++tap) {
                VkDrawBatch draw=batch;draw.textureFunction=8;draw.first=batch.focusFirst+static_cast<std::uint32_t>(tap)*3;
                draw.count=3;draw.indexed=false;draw.blend=0x01020200u;draw.blendConstant=batch.focusBlend;
                draw.viewport={0,0,static_cast<float>(blurWidth),static_cast<float>(blurHeight),0,1};
                draw.scissor={{0,0},{blurWidth,blurHeight}};
                Draw(draw);
            }
            target.feedback=std::move(focusBlur);focusBlur=std::move(saved);bind();
        }
        Draw(batch);
    }
    target.initialized=true;visited[id]=2;
    dkCmdBufBarrier(commands,DkBarrier_Fragments,DkInvalidateFlags_Image);
    DiagnosticTarget(id,true);
}

void EcstasyVulkanDevice::Storage::PlanHistory()
{
    NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuHistoryMs);
    // Rotate only targets the dependency walk will actually clear/render.
    // A read-only target can sample its unchanged color directly. Neither
    // operation copies pixels; scene/HUD history on display 0 stays separate.
    std::array<bool,15> scheduled{},readPrevious{};
    const auto visit=[&](auto&& self,std::int32_t id)->void {
        if(scheduled.at(id))return;
        if(id==14 && renderedTargets.at(id).initialized && !remapEnvironment)return;
        scheduled[id]=true;
        for(const auto* batch:targetPackets[id]) {
            if(batch->sampledTarget<0)continue;
            if(batch->sampledPreviousFrame)readPrevious.at(batch->sampledTarget)=true;
            else self(self,batch->sampledTarget);
        }
    };
    visit(visit,0);
    for(auto& item:renderedTargets) {
        auto& target=item.second;
        if(item.first==0) {
            if(target.initialized && preparedFrame.historyReaders.display && !sceneHistoryBoundary) {
                Copy(target.Color(),*target.previous);target.previousValid=true;
            }
            continue;
        }
        const auto action=NativeDkAuxiliaryHistory(target.initialized,readPrevious.at(item.first),scheduled.at(item.first),item.first==14);
        target.previousValid=action!=NativeDkHistoryAction::Unused;
        target.previousAliasesColor=action==NativeDkHistoryAction::Alias;
        if(action==NativeDkHistoryAction::Rotate)std::swap(target.color,target.previous);
        else if(action==NativeDkHistoryAction::Copy)Copy(target.Color(),*target.previous);
    }
}

void EcstasyVulkanDevice::Storage::RecordDepth(const EcstasyFrame& frame)
{
    NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuReadbackMs);
    DiagnosticCategory(NativeRenderCategory::Readbacks);
    auto& source=*renderedTargets.at(0).depth;
    for(const auto& request:frame.DepthTransfers()) {
        if(!request.destination || request.width<=0 || request.height<=0)continue;
        DepthReadback copy;copy.request=request;
        if constexpr(platform::nativeDiagnosticsEnabled)++statistics.nativeDiagnostics.readbackRequests;
        copy.sx=static_cast<float>(options.width)/options.logicalWidth;
        copy.sy=static_cast<float>(options.height)/options.logicalHeight;
        copy.translation={{frame.DisplayTranslation()[0]*options.width,frame.DisplayTranslation()[1]*options.height}};
        const auto x=[&](int value) {return (request.targetLeft+(request.x+value+0.5f)*request.nativeSampleScale)*copy.sx+copy.translation[0];};
        const auto y=[&](int value) {return (request.targetTop+(request.y+value+0.5f)*request.nativeSampleScale)*copy.sy+copy.translation[1];};
        copy.left=std::clamp(static_cast<int>(std::floor(x(0))),0,static_cast<int>(source.width));
        copy.top=std::clamp(static_cast<int>(std::floor(y(0))),0,static_cast<int>(source.height));
        const auto right=std::clamp(static_cast<int>(std::floor(x(request.width-1)))+1,copy.left,static_cast<int>(source.width));
        const auto bottom=std::clamp(static_cast<int>(std::floor(y(request.height-1)))+1,copy.top,static_cast<int>(source.height));
        copy.width=right-copy.left;copy.height=bottom-copy.top;
        if(copy.width && copy.height) {
            const auto bytes=copy.width*copy.height*sizeof(float);
            const auto reusable=std::find_if(depthReadbackPool.begin(),depthReadbackPool.end(),
                [bytes](const auto& buffer) {return buffer->size>=bytes;});
            if(reusable!=depthReadbackPool.end()) {copy.buffer=std::move(*reusable);depthReadbackPool.erase(reusable);}
            else {
                copy.buffer=std::make_unique<NativeDkMemory>();
                copy.buffer->Allocate(device,bytes,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"depth readback");
                if constexpr(platform::nativeDiagnosticsEnabled) {++statistics.nativeDiagnostics.allocations;statistics.nativeDiagnostics.allocationBytes+=copy.buffer->size;}
            }
            if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.readbackBytes+=bytes;
            const DkCopyBuf destination{copy.buffer->Gpu(),0,0};
            const DkImageRect region{static_cast<unsigned>(copy.left),static_cast<unsigned>(copy.top),0,copy.width,copy.height,1};
            const auto view=source.View();dkCmdBufCopyImageToBuffer(commands,&view,&region,&destination,0);
        }
        depthReadbacks.push_back(std::move(copy));
    }
}
void EcstasyVulkanDevice::Storage::PublishDepth()
{
    NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuReadbackMs);
    for(auto& copy:depthReadbacks) {
        const auto& request=copy.request;
        const auto* source=copy.buffer ? static_cast<const float*>(copy.buffer->Cpu()):nullptr;
        for(int y=0;y<request.height;++y)for(int x=0;x<request.width;++x) {
            const auto px=static_cast<int>(std::floor((request.targetLeft+(request.x+x+0.5f)*request.nativeSampleScale)*copy.sx+copy.translation[0]))-copy.left;
            const auto py=static_cast<int>(std::floor((request.targetTop+(request.y+y+0.5f)*request.nativeSampleScale)*copy.sy+copy.translation[1]))-copy.top;
            auto value=request.maximumDepth;
            if(source && px>=0 && py>=0 && static_cast<unsigned>(px)<copy.width && static_cast<unsigned>(py)<copy.height) {
                const auto depth=source[static_cast<unsigned>(py)*copy.width+static_cast<unsigned>(px)];
                Require(std::isfinite(depth) && depth>=0 && depth<=1,"Native GPU depth readback is invalid");
                value=static_cast<std::uint32_t>(std::llround((1.0-static_cast<double>(depth))*request.maximumDepth));
            }
            request.destination->values[static_cast<std::size_t>(y)*request.width+x]=value;
        }
        if(copy.buffer)depthReadbackPool.push_back(std::move(copy.buffer));
    }
    depthReadbacks.clear();
}

bool EcstasyVulkanDevice::Storage::Render(EcstasyFrame* frame)
{
    if(!frame && !CanRenderPrepared())return false;
    const auto started=std::chrono::steady_clock::now();
    statistics={};frameRecording=false;
    const auto previousEnvironment=renderedTargets.find(14);
    remapEnvironment=EcstasyAdvanceEnvironmentImages(previousEnvironment!=renderedTargets.end() && previousEnvironment->second.initialized,
        frame!=nullptr,frame && frame->AdvancesPresentation(),frame ? frame->CapturedEnvironmentFaces():0);
    if(frame) {
        Require(frame->State()==EcstasyFrame::Phase::Ready,"Native renderer needs a sealed frame");
        ++gatherSerial;preparedValid=false;
        preparedFrame.historyReaders=EcstasyFindNativeHistoryReaders(frame->Commands());
        sceneHistoryBoundary=std::any_of(frame->Commands().begin(),frame->Commands().end(),[](const auto& draw) {return draw.kind==EcstasyDrawKind::SceneHistoryBoundary;});
        useDisplayHistory=!sceneHistoryBoundary || (hasFrame && displaySceneHistoryValid);
        {
        NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuTargetsMs);
        Target(0,options.width,options.height);
        for(const auto& draw:frame->Commands())for(const auto* target:{draw.target,draw.sampledTarget})if(target && target->id>=7)
            Target(target->id,static_cast<std::uint32_t>(target->width),static_cast<std::uint32_t>(target->height));
        }
        gatheredVertices.clear();gatheredIndices.clear();gatheredBatches.clear();gatheredGlyphBounds.clear();
        RetireTextures(*frame);
        const auto started=std::chrono::steady_clock::now();
        const auto fenceBefore=statistics.fenceWaitMilliseconds;
        Gather(*frame,gatheredVertices,gatheredIndices,gatheredBatches);
#ifdef HP2_NATIVE_GPU_VALIDATION
        ValidateFrameTables();
#endif
        statistics.gatherMilliseconds=std::max(0.0,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count()-
            (statistics.fenceWaitMilliseconds-fenceBefore));
        EnsureRecording();
        {
        NativeDkDiagnosticTimer measured(statistics.nativeDiagnostics.cpuGeometryUploadMs);
        Buffer(vertices,gatheredVertices.data(),gatheredVertices.size()*sizeof(VkVertex),"streamed vertices");
        Buffer(indices,gatheredIndices.data(),gatheredIndices.size()*sizeof(std::uint32_t),"streamed indices");
        Buffer(glyphs,gatheredGlyphBounds.data(),gatheredGlyphBounds.size()*sizeof(gatheredGlyphBounds[0]),"shading/glyph/instance table");
        for(const auto slot:residentGeometry.Active()) {
            auto& entry=residentGeometry.Entry(slot);
            if(!entry.uploaded) {
                std::memcpy(static_cast<unsigned char*>(residentVertices.Cpu())+slot*VkResidentGeometryCache::SlotBytes,entry.shadow.data(),entry.count*sizeof(VkVertex));
                residentVertices.Written(slot*VkResidentGeometryCache::SlotBytes,entry.count*sizeof(VkVertex));
                if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.uploadBytes+=entry.count*sizeof(VkVertex);
                entry.uploaded=true;
            }
        }
        for(auto* entry:residentIndexCache.Active())if(!entry->uploaded) {
            std::memcpy(static_cast<unsigned char*>(residentIndices.Cpu())+entry->first*sizeof(std::uint32_t),entry->shadow.data(),entry->shadow.size()*sizeof(std::uint32_t));
            residentIndices.Written(entry->first*sizeof(std::uint32_t),entry->shadow.size()*sizeof(std::uint32_t));entry->uploaded=true;
            if constexpr(platform::nativeDiagnosticsEnabled)statistics.nativeDiagnostics.uploadBytes+=entry->shadow.size()*sizeof(std::uint32_t);
        }
        }
        NativeDkDiagnosticTimer plan(statistics.nativeDiagnostics.cpuPlanMs);
        for(auto& packets:targetPackets)packets.clear();
        for(const auto& batch:gatheredBatches)targetPackets.at(static_cast<std::size_t>(batch.target)).push_back(&batch);
        preparedValid=true;
    }
    EnsureRecording();
    // Ordinary frames render into the acquired image. History-heavy RT/LT
    // effects retain the offscreen path, including the scene-only snapshot.
    const bool directPresentation=!preparedFrame.historyReaders.display;
    int imageIndex=-1;
    const auto acquire=[&] {
        const auto started=std::chrono::steady_clock::now();
        const auto index=dkQueueAcquireImage(queue,swapchain);
        statistics.nativeDiagnostics.cpuAcquireMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        Require(index>=0,"Native swapchain acquire failed");return index;
    };
    auto& display=renderedTargets.at(0);
    if(directPresentation)imageIndex=acquire();
    else if(display.presentationColor) {
        Copy(display.Color(),*display.color);display.presentationColor=nullptr;
    }
    if(frame)PlanHistory();
    if(directPresentation)display.presentationColor=swapImages.at(static_cast<std::size_t>(imageIndex)).get();
    statistics.gpuMilliseconds=completedGpuMilliseconds;statistics.gpuTimeAvailable=completedGpuTimeValid;
    statistics.completedGpuFrame=completedGpuFrame;statistics.submittedFrame=nextSubmission;
    statistics.reusedPreparation=frame==nullptr;statistics.availableCpuThreads=NativeSceneEffectiveHardwareConcurrency();
    statistics.commandRecordingThreads=1;statistics.drawBatches=gatheredBatches.size();
    const auto recording=std::chrono::steady_clock::now();
    Buffer(uniforms,nullptr,(gatheredBatches.size()*8u+16u)*256u,"draw uniform ring");uniformAt=0;
#ifdef HP2_DEKO3D_FRAME_TEXTURE
    BindFrameTexture();
#endif
    // A CPU fence already retired the preceding frame. Only new copy-engine
    // uploads need a GPU-wide wait; CPU writes still invalidate data caches.
    dkCmdBufBarrier(commands,uploadsPending ? DkBarrier_Full:DkBarrier_None,
        DkInvalidateFlags_Image|DkInvalidateFlags_Shader|(descriptorsDirty ? static_cast<std::uint32_t>(DkInvalidateFlags_Descriptors):0u));
    descriptorsDirty=false;
    const DkShader* shaders[]={&vertexShader.shader,&fragmentShader.shader};
    dkCmdBufBindShaders(commands,DkStageFlag_Vertex|DkStageFlag_Fragment,shaders,2);
#ifndef HP2_DEKO3D_FRAME_TEXTURE
    const DkBufExtents shading{glyphs->Gpu(),glyphs->size};
    dkCmdBufBindStorageBuffers(commands,DkStage_Vertex,0,&shading,1);dkCmdBufBindStorageBuffers(commands,DkStage_Fragment,0,&shading,1);
#endif
    const DkVtxBufferState binding{sizeof(VkVertex),0};dkCmdBufBindVtxBufferState(commands,&binding,1);
    DkVtxAttribState attributes[6]{};
    const std::uint32_t offsets[]={offsetof(VkVertex,position),offsetof(VkVertex,uvq),offsetof(VkVertex,color),offsetof(VkVertex,lod),offsetof(VkVertex,glyphBoundsIndex),offsetof(VkVertex,normal)};
    const DkVtxAttribSize sizes[]={DkVtxAttribSize_4x32,DkVtxAttribSize_3x32,DkVtxAttribSize_4x32,DkVtxAttribSize_2x32,DkVtxAttribSize_1x32,DkVtxAttribSize_3x32};
    for(unsigned at=0;at<6;++at) {attributes[at].offset=offsets[at];attributes[at].size=sizes[at];attributes[at].type=at==4 ? DkVtxAttribType_Uint:DkVtxAttribType_Float;}
    dkCmdBufBindVtxAttribState(commands,attributes,6);
    DkRasterizerState raster;dkRasterizerStateDefaults(&raster);raster.cullMode=DkFace_None;dkCmdBufBindRasterizerState(commands,&raster);
    DkColorWriteState writes;dkColorWriteStateDefaults(&writes);dkCmdBufBindColorWriteState(commands,&writes);
    const auto sceneStarted=std::chrono::steady_clock::now();
    diagnosticCpuActive=statistics.nativeDiagnostics.cpuSample;
    diagnosticCpuCategory=nativeRenderCategoryCount;
    std::array<unsigned char,15> visited{};RenderTarget(0,visited,frame!=nullptr);
    statistics.renderProfile.recordSceneMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-sceneStarted).count();
    if(frame)RecordDepth(*frame);
    DiagnosticEnd();
    dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+32);
    // Direct rendering needs one submission. The history fallback still
    // submits scene work before waiting for a free presentation image.
    if(directPresentation) {
        if constexpr(platform::nativeDiagnosticsEnabled) {
            dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+64);
            dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+96);
        }
        dkCmdBufSignalFence(commands,&fence,true);
    }
    auto list=dkCmdBufFinishList(commands);PublishUploads();__sync_synchronize();
    auto queueStarted=std::chrono::steady_clock::now();dkQueueSubmitCommands(queue,list);
    statistics.nativeDiagnostics.cpuQueueMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-queueStarted).count();
    if(!directPresentation) {
        dkQueueFlush(queue);imageIndex=acquire();
        if constexpr(platform::nativeDiagnosticsEnabled)dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+64);
        Copy(display.Color(),*swapImages.at(static_cast<std::size_t>(imageIndex)));
        if constexpr(platform::nativeDiagnosticsEnabled)dkCmdBufReportCounter(commands,DkCounter_Timestamp,timestamps.Gpu()+96);
        dkCmdBufSignalFence(commands,&fence,true);list=dkCmdBufFinishList(commands);
        __sync_synchronize();queueStarted=std::chrono::steady_clock::now();dkQueueSubmitCommands(queue,list);
        statistics.nativeDiagnostics.cpuQueueMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-queueStarted).count();
    }
    const auto presentStarted=std::chrono::steady_clock::now();dkQueuePresentImage(queue,swapchain,imageIndex);dkQueueFlush(queue);
    statistics.nativeDiagnostics.cpuPresentMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-presentStarted).count();
    pending=true;hasFrame=true;
    (void)recording;
    DiagnosticMemory();
    auto& d=statistics.nativeDiagnostics;
    d.completedDetailFrame=completedDiagnostic.completedDetailFrame;d.gpuDetailAvailable=completedDiagnostic.gpuDetailAvailable;
    d.gpuDetailTruncated=completedDiagnostic.gpuDetailTruncated;d.gpuCategoryMs=completedDiagnostic.gpuCategoryMs;
    d.gpuTargetTimesComplete=completedDiagnostic.gpuTargetTimesComplete;
    d.gpuTargetMs=completedDiagnostic.gpuTargetMs;d.gpuPresentationMs=completedDiagnostic.gpuPresentationMs;
    d.gpuDetailSceneMs=completedDiagnostic.gpuDetailSceneMs;
    if(d.gpuDetailAvailable && !d.gpuDetailTruncated && d.completedDetailFrame==completedGpuFrame) {
        auto& gpu=statistics.gpuProfile;gpu.available=true;
        gpu.mainMilliseconds=d.gpuTargetMs[0];gpu.mirrorMilliseconds=d.gpuTargetMs[7];
        for(std::size_t id=8;id<d.gpuTargetMs.size();++id)gpu.auxMilliseconds+=d.gpuTargetMs[id];
        gpu.tailMilliseconds=d.gpuCategoryMs[static_cast<std::size_t>(NativeRenderCategory::Copies)]+
            d.gpuCategoryMs[static_cast<std::size_t>(NativeRenderCategory::Readbacks)];
        gpu.setupMilliseconds=std::max(0.0,d.gpuDetailSceneMs-gpu.mainMilliseconds-gpu.mirrorMilliseconds-gpu.auxMilliseconds-gpu.tailMilliseconds);
    }
    statistics.presentMilliseconds=d.cpuAcquireMs+d.cpuPresentMs;
    statistics.recordSubmitMilliseconds=std::max(0.0,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count()-
        statistics.fenceWaitMilliseconds-statistics.gatherMilliseconds-statistics.presentMilliseconds);
    statistics.renderProfile.queueSubmitMilliseconds=d.cpuQueueMs;
    statistics.presentationTarget=statistics.presentAccepted=true;
    if(frame) {displaySceneHistoryValid=sceneHistoryBoundary && preparedFrame.historyReaders.display;frame->MarkSubmitted();frame->Complete();}
    return true;
}

EcstasyVulkanColorReadback EcstasyVulkanDevice::Storage::ReadColorTarget(std::int32_t id)
{
    Wait();Begin();auto& target=renderedTargets.at(id);EcstasyVulkanColorReadback result;
    result.width=target.width;result.height=target.height;result.rgba.resize(static_cast<std::size_t>(result.width)*result.height*4);
    NativeDkMemory readback;readback.Allocate(device,result.rgba.size(),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached,"color readback");
    const auto view=target.Color().View();const DkImageRect region{0,0,0,result.width,result.height,1};const DkCopyBuf to{readback.Gpu(),0,0};
    dkCmdBufBarrier(commands,DkBarrier_Full,DkInvalidateFlags_Image);dkCmdBufCopyImageToBuffer(commands,&view,&region,&to,0);
    auto list=dkCmdBufFinishList(commands);dkQueueSubmitCommands(queue,list);dkQueueWaitIdle(queue);
    std::memcpy(result.rgba.data(),readback.Cpu(),result.rgba.size());return result;
}

EcstasyVulkanDevice::EcstasyVulkanDevice(const EcstasyVulkanOptions& options):storage_(std::make_unique<Storage>(options)) {}
EcstasyVulkanDevice::~EcstasyVulkanDevice()=default;
void EcstasyVulkanDevice::Render(EcstasyFrame& frame) {(void)storage_->Render(&frame);}
bool EcstasyVulkanDevice::CanRenderPrepared() const noexcept {return storage_->CanRenderPrepared();}
bool EcstasyVulkanDevice::RenderPrepared() {return storage_->Render(nullptr);}
void EcstasyVulkanDevice::InvalidatePrepared() noexcept {storage_->InvalidatePrepared();}
void EcstasyVulkanDevice::Resize(std::uint32_t width,std::uint32_t height) {if(width!=Width() || height!=Height())storage_->Resize(width,height);}
void EcstasyVulkanDevice::ConfigurePresentation(bool vsync) {
    auto& state=*storage_;if(state.options.vsync==vsync)return;
    state.options.vsync=vsync;
#ifndef __SWITCH2__
    dkSwapchainSetSwapInterval(state.swapchain,vsync ? 1u:0u);
#endif
}
void EcstasyVulkanDevice::SetLogicalSize(std::uint32_t width,std::uint32_t height) {storage_->options.logicalWidth=width;storage_->options.logicalHeight=height;storage_->InvalidatePrepared();}
std::uint32_t EcstasyVulkanDevice::Width() const noexcept {return storage_->options.width;}
std::uint32_t EcstasyVulkanDevice::Height() const noexcept {return storage_->options.height;}
const EcstasyVulkanFrameStatistics& EcstasyVulkanDevice::LastFrameStatistics() const noexcept {return storage_->statistics;}
EcstasyVulkanColorReadback EcstasyVulkanDevice::ReadColorTarget(std::int32_t target) {return storage_->ReadColorTarget(target);}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
