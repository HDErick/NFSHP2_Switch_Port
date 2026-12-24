// Shared CPU preparation and resident geometry; no graphics API calls.
struct VkVertex {
    std::array<float,4> position;std::array<float,3> uvq;std::array<float,4> color;
    // Constant per original strip, carried with vertices so adjacent strips
    // with different K can still share the same native draw/material state.
    std::array<float,2> lod{};
    std::uint32_t glyphBoundsIndex{};
    std::array<float,3> normal{};
};
using VkNativeDrawPush = NativeVulkanDrawPush;

// One job packs a disjoint raw source range on a cold geometry-cache miss.
// Texture resolution, topology and draw order stay on the recording thread;
// no CPU job evaluates lighting or reflection for the native Vulkan path.
struct VkSolidStripJob {
    const EcstasyDrawCommand* draw{};
    const EditorMarkerSolidGeometry::Strip* strip{};
    const EditorMarkerSolidGeometry::Strip* Strip() const noexcept {return strip ? strip:draw->strip;}
    std::uint32_t destination{};
    std::array<float,2> scroll{},lod{};
    std::uint32_t glyphBoundsIndex{};
    std::uint32_t workUnits{};
    std::array<std::uint8_t,48> sourceOrder{};
    std::uint8_t count{};
    bool reflection{},targetSample{};
    bool lineTopology{};
    VkVertex* residentOutput{};
};
std::uint32_t NativePendingVertexWork(const VkSolidStripJob& job)
{
    return job.count;
}

struct VkNativeStripWorkRange {
    std::size_t first{},last{};
};

struct VkSolidTopology {
    std::array<std::uint8_t,48> sourceOrder{};
    std::array<std::uint8_t,138> indices{};
    std::uint32_t indexCount{};
    std::uint8_t count{};
};

// Only topology inputs are captured here. Positions, UVs and lighting still
// have their normal owners and are evaluated independently for each view.
struct VkSolidTopologyInputs {
    std::size_t count{},uniqueCount{},triangleCount{},preparedCount{};
    std::uint64_t disableMask{},preparedMask{};
    std::array<std::uint8_t,48> unique{};
    std::array<std::uint8_t,138> triangles{};
    bool Matches(const EditorMarkerSolidGeometry::Strip& strip) const {
        return count==strip.positions.size() && uniqueCount==strip.nativeUniqueOrder.size() &&
            triangleCount==strip.nativeTriangleOrder.size() && preparedCount==strip.nativeTopologyCount &&
            disableMask==strip.drawDisableMask && preparedMask==strip.nativeTopologyMask &&
            (!uniqueCount || std::memcmp(unique.data(),strip.nativeUniqueOrder.data(),uniqueCount)==0) &&
            (!triangleCount || std::memcmp(triangles.data(),strip.nativeTriangleOrder.data(),triangleCount)==0);
    }
    void Capture(const EditorMarkerSolidGeometry::Strip& strip) {
        count=strip.positions.size();uniqueCount=strip.nativeUniqueOrder.size();
        triangleCount=strip.nativeTriangleOrder.size();preparedCount=strip.nativeTopologyCount;
        disableMask=strip.drawDisableMask;preparedMask=strip.nativeTopologyMask;
        if(uniqueCount)std::memcpy(unique.data(),strip.nativeUniqueOrder.data(),uniqueCount);
        if(triangleCount)std::memcpy(triangles.data(),strip.nativeTriangleOrder.data(),triangleCount);
    }
};

VkSolidTopology DecodeNativeSolidTopology(const EditorMarkerSolidGeometry::Strip& strip,bool lines=false)
{
    const auto count=strip.positions.size();
    Require(count<=48 && strip.nativeUniqueOrder.size()<=48 && strip.nativeTriangleOrder.size()<=138,
        "Native strip topology exceeds its source packet bound");
    VkSolidTopology result;std::array<std::uint8_t,48> decoded{};std::uint64_t mask{};
    const auto vertex=[&](std::size_t index) {
        Require(index<count && result.count<48,"Native strip vertex ordinal is invalid");
        decoded[index]=result.count;result.sourceOrder[result.count++]=static_cast<std::uint8_t>(index);
        mask|=std::uint64_t(1)<<index;
    };
    if(lines) {
        // PAL AttachMicroCode selects GS LINE_STRIP, not triangle outlines.
        // XYZ with ADC1 still advances the vertex FIFO but suppresses its
        // draw kick. Explicit pairs preserve that exact FIFO/ADC sequence.
        for(std::size_t current=1;current<count;++current) {
            if(strip.drawDisableMask&(std::uint64_t(1)<<current))continue;
            for(const auto index:{current-1,current}) {
                if(!(mask&(std::uint64_t(1)<<index)))vertex(index);
                result.indices[result.indexCount++]=decoded[index];
            }
        }
    } else if(strip.nativeTopologyCount==count && strip.nativeTopologyMask==strip.drawDisableMask) {
        for(const auto index:strip.nativeUniqueOrder)vertex(index);
        for(const auto index:strip.nativeTriangleOrder) {
            Require(index<count && (mask&(std::uint64_t(1)<<index)),
                "Native triangle references an absent source vertex");
            result.indices[result.indexCount++]=decoded[index];
        }
    } else {
        for(std::size_t triangle=2;triangle<count;++triangle) {
            if(strip.drawDisableMask&(std::uint64_t(1)<<triangle))continue;
            const std::size_t corners[]={triangle-2+(triangle&1u),triangle-1-(triangle&1u),triangle};
            for(const auto index:corners) {
                if(!(mask&(std::uint64_t(1)<<index)))vertex(index);
                result.indices[result.indexCount++]=decoded[index];
            }
        }
    }
    return result;
}

// Immutable source geometry only. Lighting, reflection direction/sphere UV,
// material alpha, scroll and unit-vector input are evaluated by the GPU from
// a separately captured draw record, including on cache-capacity misses.
void PrepareNativeSolidStripVertices(const VkSolidStripJob& job,VkVertex* output)
{
    const auto& strip=*job.Strip();
    for(std::size_t ordinal=0;ordinal<job.count;++ordinal) {
        const auto index=job.sourceOrder[ordinal];const auto packed=strip.colors[index];
        auto& vertex=output[job.destination+ordinal];
        vertex={{{strip.positions[index][0],strip.positions[index][1],strip.positions[index][2],1.0f}},
            {{strip.textureCoordinates[index][0],strip.textureCoordinates[index][1],1.0f}},
            {{static_cast<float>(packed&31u)/16.0f,static_cast<float>((packed>>5)&31u)/16.0f,
              static_cast<float>((packed>>10)&31u)/16.0f,1.0f}},job.lod,job.glyphBoundsIndex};
        if(index<strip.normals.size())vertex.normal=strip.normals[index];
        for(const auto value:vertex.position)
            if(!std::isfinite(value))throw std::runtime_error("Nonfinite original vertex position");
        for(const auto value:vertex.uvq)
            if(!std::isfinite(value))throw std::runtime_error("Nonfinite original texture coordinate");
        for(const auto value:vertex.normal)
            if(!std::isfinite(value))throw std::runtime_error("Nonfinite original vertex normal");
    }
}

// Only topology/strip metadata remain in the key. Exact source bytes below
// invalidate position/normal/UV/color changes, including live animation and
// address reuse after unload. All passes share raw geometry, never final RGB.
struct VkResidentGeometryKey {
    std::array<std::uint32_t,3> words{};
    bool operator==(const VkResidentGeometryKey& other) const noexcept {return words==other.words;}
};

bool NativeResidentGeometryKey(const VkSolidStripJob& job,VkResidentGeometryKey& key)
{
    key.words[0]=job.lineTopology ? 1u:0u;
    std::memcpy(&key.words[1],job.lod.data()+1,sizeof(float));
    key.words[2]=job.glyphBoundsIndex;
    return true;
}

// Frame-owned immutable inputs share the existing fenced vertex/fragment
// SSBO. Its offsets never enter resident geometry. Each decoded material is
// snapshotted once per frame; FE and IG variants retain their actual tables.
class VkNativeFrameShading {
    using Record=std::array<std::array<float,4>,19>;
    using Key=std::array<std::uint32_t,76>;
    struct Input {
        const EditorMarkerLightMaterial* material{};
        std::uint32_t flags{},mode{},index{};
        float alpha{};
        std::array<float,2> scroll{};
        std::array<float,4> unit{};
        std::array<float,16> coefficients{};
        SceneLightContext context;
        bool valid{};
        bool Matches(const VkSolidStripJob& job,std::uint32_t requestedMode) const noexcept {
            const auto& draw=*job.draw;
            if(!valid || flags!=draw.drawFlags || mode!=requestedMode ||
                std::memcmp(&alpha,&draw.alphaScale,sizeof(alpha)) ||
                std::memcmp(scroll.data(),job.scroll.data(),sizeof(scroll)) ||
                std::memcmp(unit.data(),eUnitVector4,sizeof(unit)))return false;
            if(!(job.reflection || (draw.drawFlags&0xc0u)))return true;
            if(material!=draw.lightMaterial || !draw.lightMaterial || !draw.LightContext())return false;
            const auto& light=*draw.LightContext();
            return std::memcmp(coefficients.data(),draw.lightMaterial->NativeCoefficients(),sizeof(coefficients))==0 &&
                std::memcmp(context.colorMatrix.data(),light.colorMatrix.data(),sizeof(context.colorMatrix))==0 &&
                std::memcmp(context.directionMatrix.data(),light.directionMatrix.data(),sizeof(context.directionMatrix))==0 &&
                std::memcmp(context.environmentMatrix.data(),light.environmentMatrix.data(),sizeof(context.environmentMatrix))==0 &&
                std::memcmp(context.localEye.data(),light.localEye.data(),sizeof(context.localEye))==0;
        }
        void Capture(const VkSolidStripJob& job,std::uint32_t requestedMode,std::uint32_t first) noexcept {
            const auto& draw=*job.draw;
            flags=draw.drawFlags;mode=requestedMode;alpha=draw.alphaScale;
            scroll=job.scroll;std::copy_n(eUnitVector4,unit.size(),unit.begin());index=first;
            if(job.reflection || (draw.drawFlags&0xc0u)) {
                material=draw.lightMaterial;context=*draw.LightContext();
                std::copy_n(draw.lightMaterial->NativeCoefficients(),coefficients.size(),coefficients.begin());
            } else material=nullptr;
            valid=true;
        }
    };
    struct RecordSlot {
        std::uint64_t hash{};
        std::uint32_t first{};
    };
public:
    void Clear() {
        materials_.clear();recordCount_=0;lastIndex_=0;
        for(auto& input:immutableInputs_)input.valid=false;
        std::fill(records_.begin(),records_.end(),RecordSlot{});
        for(auto& input:inputs_)input.valid=false;
        lastInput_=inputs_.size();
    }
    std::uint32_t CaptureImmutable(const VkSolidStripJob& job,std::vector<std::array<float,4>>& data) {
        // Gather alone uses this cache: its sealed lighting snapshots and
        // materials cannot mutate. Other callers retain Capture's byte checks.
        const auto& draw=*job.draw;
        const auto bits=[](float value) {std::uint32_t result;std::memcpy(&result,&value,sizeof(result));return result;};
        const bool lighting=job.reflection || (draw.drawFlags&0xc0u);
        const std::array<std::uintptr_t,7> key{{lighting ? reinterpret_cast<std::uintptr_t>(draw.LightContext()):0u,
            lighting ? reinterpret_cast<std::uintptr_t>(draw.lightMaterial):0u,draw.drawFlags,
            static_cast<std::uintptr_t>(job.reflection)|(static_cast<std::uintptr_t>(job.targetSample)<<1),
            bits(draw.alphaScale),bits(job.scroll[0]),bits(job.scroll[1])}};
        std::uintptr_t hash=1469598103934665603ull;
        for(const auto word:key)hash=(hash^word)*1099511628211ull;
        auto& cached=immutableInputs_[(hash^(hash>>32))&(immutableInputs_.size()-1)];
        if(cached.valid && cached.key==key)return cached.index;
        const auto index=Capture(job,data);cached={key,index,true};return index;
    }
    std::uint32_t Capture(const VkSolidStripJob& job,std::vector<std::array<float,4>>& data) {
        const auto& draw=*job.draw;
        const auto mode=(job.reflection ? 1u:0u)|(job.targetSample ? 2u:0u);
        // Commands refer to immutable frame-owned lighting snapshots.
        // Compare the consumed source bits before rebuilding the same record
        // for every strip. Snapshots also detect changes when a diagnostic
        // caller reuses the same draw object. Nothing survives Clear().
        if(lastInput_<inputs_.size() && inputs_[lastInput_].Matches(job,mode))return inputs_[lastInput_].index;
        const auto inputSlot=InputSlot(job,mode);
        if(inputs_[inputSlot].Matches(job,mode)) {
            lastInput_=inputSlot;return inputs_[inputSlot].index;
        }
        const auto remember=[&](std::uint32_t first) {
            inputs_[inputSlot].Capture(job,mode,first);lastInput_=inputSlot;return first;
        };
        Record record{};
        const auto finite=[](float value) {
            if(!std::isfinite(value))throw std::runtime_error("Native GPU shading input is nonfinite");
        };
        finite(draw.alphaScale);for(const auto value:job.scroll)finite(value);
        record[1]={{draw.alphaScale,job.scroll[0],job.scroll[1],0}};
        for(std::size_t axis=0;axis<4;++axis) {finite(eUnitVector4[axis]);record[2][axis]=eUnitVector4[axis];}
        std::uint32_t materialIndex=0;
        if(job.reflection || (draw.drawFlags&0xc0u)) {
            Require(draw.LightContext() && draw.lightMaterial,"Native GPU shading lost its immutable inputs");
            const auto& context=*draw.LightContext();
            materialIndex=Material(*draw.lightMaterial,data);
            record[3]=context.localEye;
            for(std::size_t column=0;column<4;++column) {
                std::copy_n(context.directionMatrix.data()+column*4,4,record[4+column].data());
                std::copy_n(context.environmentMatrix.data()+column*4,4,record[8+column].data());
            }
            // Products are constant for this draw; per-vertex dot products,
            // normalization, response lookup, accumulation and quantization
            // remain on the GPU in the original precise arithmetic order.
            const auto lighting=PrepareNativeVertexLighting(context,*draw.lightMaterial,draw.drawFlags);
            record[12]=lighting.ambient;
            for(std::size_t light=0;light<3;++light)for(std::size_t axis=0;axis<4;++axis) {
                record[13+light][axis]=lighting.diffuse[axis][light];
                record[16+light][axis]=lighting.specular[axis][light];
            }
            for(std::size_t at=3;at<record.size();++at)for(const auto value:record[at])finite(value);
        }
        std::memcpy(&record[0][0],&draw.drawFlags,sizeof(draw.drawFlags));
        std::memcpy(&record[0][1],&mode,sizeof(mode));
        std::memcpy(&record[0][2],&materialIndex,sizeof(materialIndex));
        Key key{};
        static_assert(sizeof(record)==sizeof(key),"Native shading record packing changed");
        std::memcpy(key.data(),record.data(),sizeof(record));
        if(lastIndex_ && key==lastKey_)return remember(lastIndex_);
        const auto hash=RecordHash(key);
        if(!records_.empty()) {
            auto slot=static_cast<std::size_t>(hash)&(records_.size()-1);
            while(records_[slot].hash) {
                const auto& entry=records_[slot];
                // Hash collisions never establish equality. The retained
                // frame table supplies all 304 exact bytes without a second
                // large key allocation or a pointer tree rebuilt each frame.
                if(entry.hash==hash && std::memcmp(data.data()+entry.first,record.data(),sizeof(record))==0) {
                    lastKey_=key;lastIndex_=entry.first;return remember(lastIndex_);
                }
                slot=(slot+1)&(records_.size()-1);
            }
        }
        Require(data.size()<=UINT32_MAX-record.size(),"Native GPU shading table exceeds32-bit addressing");
        ReserveRecord();
        const auto first=static_cast<std::uint32_t>(data.size());
        data.insert(data.end(),record.begin(),record.end());
        auto slot=static_cast<std::size_t>(hash)&(records_.size()-1);
        while(records_[slot].hash)slot=(slot+1)&(records_.size()-1);
        records_[slot]={hash,first};++recordCount_;
        lastKey_=key;lastIndex_=first;return remember(first);
    }
private:
    struct ImmutableInput {std::array<std::uintptr_t,7> key{};std::uint32_t index{};bool valid{};};
    std::array<ImmutableInput,512> immutableInputs_{};
    std::size_t InputSlot(const VkSolidStripJob& job,std::uint32_t mode) const noexcept {
        const auto& draw=*job.draw;
        const auto bits=[](float value) {std::uint32_t result;std::memcpy(&result,&value,sizeof(result));return result;};
        auto hash=static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(draw.lightMaterial));
        hash=(hash>>4)^(hash>>20)^draw.drawFlags^(static_cast<std::uint64_t>(mode)<<16);
        hash=(hash^bits(draw.alphaScale))*1099511628211ull;
        hash=(hash^bits(job.scroll[0]))*1099511628211ull;
        if((job.reflection || (draw.drawFlags&0xc0u)) && draw.LightContext()) {
            hash=(hash^bits(draw.LightContext()->localEye[0]))*1099511628211ull;
            hash=(hash^bits(draw.LightContext()->localEye[2]))*1099511628211ull;
        }
        return static_cast<std::size_t>(hash^(hash>>32))&(inputs_.size()-1);
    }
    static std::uint64_t RecordHash(const Key& key) noexcept {
        std::uint64_t first=1469598103934665603ull,second=1099511628211ull;
        for(std::size_t index=0;index<key.size();index+=2) {
            first=(first^key[index])*1099511628211ull;
            second=(second^key[index+1])*1099511628211ull;
        }
        const auto hash=first^(second+(first<<6)+(first>>2));
        return hash ? hash:1u;
    }
    void ReserveRecord() {
        if(recordCount_<records_.size()/2)return;
        std::vector<RecordSlot> next(std::max<std::size_t>(128,records_.size()*2));
        for(const auto& entry:records_)if(entry.hash) {
            auto slot=static_cast<std::size_t>(entry.hash)&(next.size()-1);
            while(next[slot].hash)slot=(slot+1)&(next.size()-1);
            next[slot]=entry;
        }
        records_.swap(next);
    }
    std::uint32_t Material(const EditorMarkerLightMaterial& material,std::vector<std::array<float,4>>& data) {
        const auto found=materials_.find(&material);if(found!=materials_.end())return found->second;
        constexpr std::size_t tableVectors=(EditorMarkerLightMaterial::kNativeResponseSamples+3)/4;
        constexpr std::size_t materialVectors=5+2*tableVectors;
        static_assert(EditorMarkerLightMaterial::kNativeResponseSamples==1025 && tableVectors==257,
            "Native GPU response-table addressing differs from the authored material");
        Require(data.size()<=UINT32_MAX-materialVectors,"Native GPU material table exceeds32-bit addressing");
        const auto first=static_cast<std::uint32_t>(data.size());
        data.resize(data.size()+materialVectors);
        const auto* coefficients=material.NativeCoefficients();
        for(std::size_t index=0;index<16;++index) {
            if(!std::isfinite(coefficients[index]))throw std::runtime_error("Native GPU material coefficient is nonfinite");
            data[first+index/4][index%4]=coefficients[index];
        }
        data[first+4][0]=material.nativeSpecularReady ? 1.0f:0.0f;
        if(material.nativeSpecularReady)for(std::size_t table=0;table<2;++table)
            for(std::size_t index=0;index<EditorMarkerLightMaterial::kNativeResponseSamples;++index) {
                const auto value=material.nativeSpecularResponse[table][index];
                if(!std::isfinite(value))throw std::runtime_error("Native GPU specular response sample is nonfinite");
                data[first+5+table*tableVectors+index/4][index%4]=value;
            }
        materials_.emplace(&material,first);return first;
    }
    std::unordered_map<const EditorMarkerLightMaterial*,std::uint32_t> materials_;
    std::vector<RecordSlot> records_;
    std::size_t recordCount_{};
    std::array<Input,256> inputs_{};
    std::size_t lastInput_{inputs_.size()};
    Key lastKey_{};
    std::uint32_t lastIndex_{};
};

struct VkResidentGeometrySource {
    const EditorMarkerSolidGeometry::Strip* token{};
    std::uint64_t validatedGather{},generation{},queuedValidationGather{},vertexRevision{};
    std::size_t queuedValidation{};
    std::size_t count{},normalCount{},uniqueCount{},triangleCount{},topologyCount{};
    std::uint64_t disableMask{},topologyMask{};
    std::array<std::array<float,3>,48> positions{},normals{};
    std::array<std::array<float,2>,48> coordinates{};
    std::array<std::uint16_t,48> colors{};
    std::array<std::uint8_t,48> unique{};
    std::array<std::uint8_t,138> triangles{};
    std::array<std::uint32_t,4> variants{};
    std::size_t variantCount{};
    VkSolidTopology topology;
    VkSolidTopology lineTopology;

    bool Matches(const EditorMarkerSolidGeometry::Strip& strip) const {
        if(count!=strip.positions.size() || normalCount!=strip.normals.size() ||
            uniqueCount!=strip.nativeUniqueOrder.size() || triangleCount!=strip.nativeTriangleOrder.size() ||
            topologyCount!=strip.nativeTopologyCount || disableMask!=strip.drawDisableMask ||
            topologyMask!=strip.nativeTopologyMask)return false;
        const auto equal=[&](const void* a,const void* b,std::size_t bytes) {
            return !bytes || std::memcmp(a,b,bytes)==0;
        };
        return equal(positions.data(),strip.positions.data(),count*sizeof(positions[0])) &&
            equal(coordinates.data(),strip.textureCoordinates.data(),count*sizeof(coordinates[0])) &&
            equal(colors.data(),strip.colors.data(),count*sizeof(colors[0])) &&
            equal(normals.data(),strip.normals.data(),std::min<std::size_t>(normalCount,48)*sizeof(normals[0])) &&
            equal(unique.data(),strip.nativeUniqueOrder.data(),uniqueCount) &&
            equal(triangles.data(),strip.nativeTriangleOrder.data(),triangleCount);
    }
    void Capture(const EditorMarkerSolidGeometry::Strip& strip) {
        const auto cooked=DecodeNativeSolidTopology(strip);
        const auto cookedLines=DecodeNativeSolidTopology(strip,true);
        count=strip.positions.size();normalCount=strip.normals.size();
        uniqueCount=strip.nativeUniqueOrder.size();triangleCount=strip.nativeTriangleOrder.size();
        topologyCount=strip.nativeTopologyCount;disableMask=strip.drawDisableMask;topologyMask=strip.nativeTopologyMask;
        const auto copy=[](void* to,const void* from,std::size_t bytes) {if(bytes)std::memcpy(to,from,bytes);};
        copy(positions.data(),strip.positions.data(),count*sizeof(positions[0]));
        copy(coordinates.data(),strip.textureCoordinates.data(),count*sizeof(coordinates[0]));
        copy(colors.data(),strip.colors.data(),count*sizeof(colors[0]));
        copy(normals.data(),strip.normals.data(),std::min<std::size_t>(normalCount,48)*sizeof(normals[0]));
        copy(unique.data(),strip.nativeUniqueOrder.data(),uniqueCount);
        copy(triangles.data(),strip.nativeTriangleOrder.data(),triangleCount);
        topology=cooked;lineTopology=cookedLines;++generation;
    }
};

// A resident hit reads this header without walking through the 3 KiB
// vertex shadow and index payload. Payload bytes and the GPU slot layout
// are unchanged; the small counts retain their source packet bounds.
struct VkResidentGeometryEntry {
    const EditorMarkerSolidGeometry::Strip* source{};
    std::uint64_t sourceGeneration{},lastGather{},indexToken{};
    std::list<std::uint32_t>::iterator recency;
    VkResidentGeometryKey key;
    std::uint32_t slot{};
    std::uint16_t indexCount{};
    std::uint8_t count{};
    bool prepared{},uploaded{};
    std::array<VkVertex,48> shadow{};
    std::array<std::uint32_t,138> indices{};
};

class VkResidentGeometryCache {
    struct Validation {
        const VkResidentGeometrySource* source{};
        const EditorMarkerSolidGeometry::Strip* token{};
        bool matches{};
    };
public:
    static constexpr std::size_t VerticesPerSlot=48;
    static constexpr std::size_t SlotBytes=VerticesPerSlot*sizeof(VkVertex);

    void Configure(std::size_t count) {
        Require(entries_.empty(),"Resident geometry capacity cannot change while entries exist");
        entries_.resize(count);free_.reserve(count);
        for(std::size_t at=count;at;--at)free_.push_back(static_cast<std::uint32_t>(at-1));
    }
    std::size_t Capacity() const noexcept {return entries_.size();}
    std::size_t Size() const noexcept {return recency_.size();}
    const std::vector<std::uint32_t>& Active() const noexcept {return active_;}
    VkResidentGeometryEntry& Entry(std::uint32_t slot) {return *entries_.at(slot);}
    void Begin(std::uint64_t gather) {
        // These entries and shadows are CPU-owned. A fully cached frame can
        // prepare them while the GPU reads the separate native buffers; the
        // presenter still waits before any GPU allocation, upload or reuse.
        // No current-Gather slot is recycled, even under cache pressure.
        if(gather<=gather_) {
            sources_.clear();recency_.clear();free_.clear();frameSources_.fill(nullptr);
            for(std::size_t at=entries_.size();at;--at) {
                entries_[at-1].reset();free_.push_back(static_cast<std::uint32_t>(at-1));
            }
        }
        gather_=gather;active_.clear();frameEntries_.fill(nullptr);
        validations_.clear();validationsReady_=false;
        while(!recency_.empty() && gather_-entries_[recency_.front()]->lastGather>600)
            Evict(recency_.front());
    }
    std::size_t PreparedValidationCount() const noexcept {return validationsReady_ ? validations_.size():0;}
    void ValidateSources(const std::vector<EcstasyDrawCommand>& commands,
        const std::vector<const EditorMarkerSolidGeometry::Strip*>& runStrips,unsigned workers) {
        if(workers<2 || commands.size()<1024 || sources_.empty())return;
        // This is optional parallel prevalidation, never the correctness check.
        // Acquire still validates inline when this prescan is skipped.
        if(validateLastQueued_<128 && (++validateSkipped_&15u)!=0)return;
        // Resolve and deduplicate all borrowed sources on the owner. The
        // workers only compare immutable bytes with separate result slots;
        // they never insert/erase cache entries or publish a generation.
        for(const auto& draw:commands) {
            if(draw.kind!=EcstasyDrawKind::SolidStrip && draw.kind!=EcstasyDrawKind::SolidReflectionStrip &&
                draw.kind!=EcstasyDrawKind::SolidSpecularStrip)continue;
          const auto runCount=draw.sceneryRunCount ? draw.sceneryRunCount:1u;
          for(std::uint32_t at=0;at<runCount;++at) {
            const auto* token=draw.sceneryRunCount ? runStrips[draw.sceneryRunFirst+at]:draw.strip;
            if(!token || token->nativeVertexRevision)continue;
            // Malformed or cropped-out commands keep their existing Gather
            // validation point. Do not add a failure for a draw that would
            // never reach Acquire after its authored scissor is applied.
            const auto count=token->positions.size();
            if(count>48 || token->textureCoordinates.size()!=count || token->colors.size()!=count)continue;
            auto* source=FindSource(token);
            if(!source || source->validatedGather==gather_ || source->queuedValidationGather==gather_)continue;
            const auto index=validations_.size();validations_.push_back({source,token,false});
            source->queuedValidation=index;source->queuedValidationGather=gather_;
          }
        }
        validateLastQueued_=validations_.size();
        if(validations_.size()<512)return;
        RunNativeSceneJobs(validations_.size(),[&](std::size_t index) {
            auto& validation=validations_[index];
            validation.matches=validation.source->generation && validation.source->Matches(*validation.token);
        },512,workers);
        // RunNativeSceneJobs drains every reader, including its exception
        // path, before the owner can evict a snapshot or unwind the frame.
        validationsReady_=true;
    }
    VkResidentGeometryEntry* Acquire(VkSolidStripJob& job,bool& prepare) {
        prepare=false;VkResidentGeometryKey key;
        if(!Capacity() || !NativeResidentGeometryKey(job,key))return nullptr;
        const auto* token=job.Strip();
        const auto identity=reinterpret_cast<std::uintptr_t>(token);
        const auto hash=(identity>>4)^(identity>>12)^(identity>>20)^
            (static_cast<std::size_t>(key.words[1])*0x9e3779b9u)^key.words[0]^key.words[2];
        auto& cached=frameEntries_[hash&(frameEntries_.size()-1)];
        // Only an acquired current-Gather entry enters this table. It has
        // already passed the exact source-byte/topology validation and is
        // protected against eviction until this Gather finishes. This skips
        // repeated map/variant traversal for another pass of the same strip,
        // not the mandatory validation at its first use in each frame.
        if(cached && cached->source==token && cached->key==key) {
            job.count=cached->count;Touch(*cached);return cached;
        }
        auto* resolved=FindSource(token);
        if(!resolved) {
            if(free_.empty() && (!recency_.empty() && entries_[recency_.front()]->lastGather==gather_)) {
                return nullptr;
            }
            resolved=sources_.emplace(token,std::make_unique<VkResidentGeometrySource>()).first->second.get();
            resolved->token=token;FrameSource(token)=resolved;
        }
        auto& source=*resolved;
        if(source.validatedGather!=gather_) {
            const auto revision=token->nativeVertexRevision;
            const bool compared=validationsReady_ && source.queuedValidationGather==gather_;
            const bool sameRevision=revision!=0 && revision==source.vertexRevision;
            const bool matches=sameRevision || (compared ? validations_[source.queuedValidation].matches:
                source.generation && source.Matches(*token));
            if(!matches)source.Capture(*token);
            source.vertexRevision=revision;
            // Publication stays at the original first used strip. A
            // completed comparison alone never marks source bytes valid.
            source.validatedGather=gather_;
        }
        for(std::size_t at=0;at<source.variantCount;++at) {
            auto& entry=*entries_[source.variants[at]];
            if(entry.sourceGeneration==source.generation && entry.key==key) {
                job.count=entry.count;prepare=!entry.prepared && entry.lastGather!=gather_;
                if(prepare)job.sourceOrder=(job.lineTopology ? source.lineTopology:source.topology).sourceOrder;
                Touch(entry);cached=&entry;return &entry;
            }
        }
        const auto& topology=job.lineTopology ? source.lineTopology:source.topology;
        job.count=topology.count;
        if(!job.count) {
            if(!source.variantCount)ForgetSource(token);
            return nullptr;
        }
        job.sourceOrder=topology.sourceOrder;
        if(source.variantCount==source.variants.size()) {
            auto victim=source.variants[0];
            for(std::size_t at=1;at<source.variantCount;++at)
                if(entries_[source.variants[at]]->lastGather<entries_[victim]->lastGather)victim=source.variants[at];
            if(entries_[victim]->lastGather==gather_) {return nullptr;}
            // A changed strip metadata value needs new vertex bytes, not
            // a new allocation or a new identity for identical GPU indices.
            // This variant has not been referenced by this Gather. Its CPU
            // shadow can be prepared without invalidating a current shade
            // copy; native-buffer writes remain behind the preceding fence.
            auto& entry=*entries_[victim];
            const auto first=entry.slot*static_cast<std::uint32_t>(VerticesPerSlot);
            bool sameIndices=entry.indexCount==topology.indexCount;
            for(std::size_t index=0;sameIndices && index<topology.indexCount;++index)
                sameIndices=entry.indices[index]==first+topology.indices[index];
            if(!sameIndices)Require(nextIndexToken_!=std::numeric_limits<std::uint64_t>::max(),
                "Native geometry index token exhausted");
            entry.sourceGeneration=source.generation;entry.key=key;entry.count=job.count;
            if(!sameIndices) {
                entry.indexCount=static_cast<std::uint16_t>(topology.indexCount);entry.indexToken=++nextIndexToken_;
                for(std::size_t index=0;index<entry.indexCount;++index)
                    entry.indices[index]=first+topology.indices[index];

            }
            entry.prepared=false;entry.uploaded=false;
            Touch(entry);prepare=true;cached=&entry;return &entry;
        }
        if(free_.empty()) {
            if(recency_.empty() || entries_[recency_.front()]->lastGather==gather_) {
                if(!source.variantCount)ForgetSource(token);
                return nullptr;
            }
            Evict(recency_.front());
        }
        const auto slot=free_.back();free_.pop_back();
        auto owned=std::make_unique<VkResidentGeometryEntry>();auto& entry=*owned;
        entry.source=token;entry.sourceGeneration=source.generation;entry.key=key;
        entry.slot=slot;entry.count=job.count;
        Require(nextIndexToken_!=std::numeric_limits<std::uint64_t>::max(),"Native geometry index token exhausted");
        entry.indexToken=++nextIndexToken_;entry.indexCount=static_cast<std::uint16_t>(topology.indexCount);
        const auto first=slot*static_cast<std::uint32_t>(VerticesPerSlot);
        for(std::size_t index=0;index<entry.indexCount;++index)entry.indices[index]=first+topology.indices[index];
        recency_.push_back(slot);entry.recency=std::prev(recency_.end());
        entries_[slot]=std::move(owned);source.variants[source.variantCount++]=slot;
        Touch(entry);prepare=true;cached=&entry;return &entry;
    }
    void CompletePreparation() {
        for(const auto slot:active_)entries_[slot]->prepared=true;
    }
    void PublishUploads(const std::vector<std::uint32_t>& slots) {
        for(const auto slot:slots)entries_[slot]->uploaded=true;
    }
    void InvalidateUploads() {
        for(auto& entry:entries_)if(entry)entry->uploaded=false;
    }
private:
    VkResidentGeometrySource*& FrameSource(const EditorMarkerSolidGeometry::Strip* token) noexcept {
        const auto identity=reinterpret_cast<std::uintptr_t>(token);
        const auto hash=(identity>>4)^(identity>>12)^(identity>>20);
        return frameSources_[hash&(frameSources_.size()-1)];
    }
    VkResidentGeometrySource* FindSource(const EditorMarkerSolidGeometry::Strip* token) {
        auto& cached=FrameSource(token);
        if(cached && cached->token==token)return cached;
        const auto found=sources_.find(token);
        if(found==sources_.end())return nullptr;
        cached=found->second.get();return cached;
    }
    void ForgetSource(const EditorMarkerSolidGeometry::Strip* token) {
        auto& cached=FrameSource(token);
        if(cached && cached->token==token)cached=nullptr;
        sources_.erase(token);
    }
    void Touch(VkResidentGeometryEntry& entry) {
        if(entry.lastGather==gather_)return;
        active_.push_back(entry.slot);entry.lastGather=gather_;
        recency_.splice(recency_.end(),recency_,entry.recency);
    }
    void Evict(std::uint32_t slot) {
        auto& entry=*entries_[slot];
        Require(entry.lastGather!=gather_,"Cannot recycle resident geometry referenced by the current frame");
        auto found=sources_.find(entry.source);
        if(found!=sources_.end()) {
            auto& source=*found->second;
            for(std::size_t at=0;at<source.variantCount;++at)if(source.variants[at]==slot) {
                source.variants[at]=source.variants[--source.variantCount];break;
            }
            if(!source.variantCount && source.validatedGather!=gather_)ForgetSource(entry.source);
        }
        recency_.erase(entry.recency);entries_[slot].reset();free_.push_back(slot);
    }
    std::uint64_t gather_{};
    std::uint64_t nextIndexToken_{};
    std::vector<std::unique_ptr<VkResidentGeometryEntry>> entries_;
    std::array<VkResidentGeometryEntry*,8192> frameEntries_{};
    std::array<VkResidentGeometrySource*,8192> frameSources_{};
    std::vector<Validation> validations_;
    bool validationsReady_{};
    std::size_t validateLastQueued_{~std::size_t(0)};
    std::uint32_t validateSkipped_{};
    std::vector<std::uint32_t> free_,active_;
    std::list<std::uint32_t> recency_;
    std::unordered_map<const EditorMarkerSolidGeometry::Strip*,std::unique_ptr<VkResidentGeometrySource>> sources_;
};

// An index token identifies one immutable sequence of absolute GPU indices.
// Updating vertex bytes in the same slot preserves it only while that exact
// index sequence is unchanged. Tokens are never reassigned to other indices.
// A merged draw is keyed by their exact ordered tokens, not a hash alone.
// The cache retains only tokens and index bytes, never geometry pointers.
struct VkResidentIndexEntry {
    std::vector<std::uint64_t> tokens;
    std::vector<std::uint32_t> shadow;
    std::uint64_t hash{},lastGather{};
    std::uint32_t first{},allocated{};
    bool uploaded{};
};

class VkResidentIndexCache {
public:
    void Configure(std::uint32_t capacity) {
        Require(entries_.empty(),"Resident index capacity cannot change while entries exist");
        capacity_=capacity&~std::uint32_t(63);free_.clear();
        if(capacity_)free_.emplace(0,capacity_);
    }
    std::uint32_t Capacity() const noexcept {return capacity_;}
    std::size_t Size() const noexcept {return entries_.size();}
    const std::vector<VkResidentIndexEntry*>& Active() const noexcept {return active_;}
    void Begin(std::uint64_t gather) {
        if(gather<=gather_) {
            entries_.clear();lookup_.clear();free_.clear();
            if(capacity_)free_.emplace(0,capacity_);
        }
        gather_=gather;active_.clear();singles_={};
        while(!entries_.empty() && gather_-entries_.front().lastGather>600)Evict(entries_.begin());
    }
    VkResidentIndexEntry* Acquire(const std::vector<const VkResidentGeometryEntry*>& spans,
        std::uint32_t first,std::uint32_t count)
    {
        Require(first<=spans.size() && count<=spans.size()-first,"Resident index spans exceed their frame owner");
        Single* single=count==1 ? &singles_[spans[first]->indexToken&(singles_.size()-1)]:nullptr;
        if(single && single->entry && single->token==spans[first]->indexToken)return single->entry;
        const auto remember=[&](VkResidentIndexEntry* entry) {
            if(single)*single={spans[first]->indexToken,entry};
            return entry;
        };
        std::uint64_t hash=1469598103934665603ull;std::uint64_t indices=0;
        for(std::size_t at=first;at<static_cast<std::size_t>(first)+count;++at) {
            const auto& span=*spans[at];indices+=span.indexCount;
            hash=(hash^span.indexToken)*1099511628211ull;
        }
        if(!indices || indices>capacity_) {return nullptr;}
        const auto candidates=lookup_.equal_range(hash);
        for(auto found=candidates.first;found!=candidates.second;++found) {
            auto entry=found->second;
            if(entry->tokens.size()!=count)continue;
            bool equal=true;
            for(std::size_t at=0;at<count;++at)
                if(entry->tokens[at]!=spans[first+at]->indexToken) {equal=false;break;}
            if(!equal)continue;
            Touch(entry);return remember(&*entry);
        }
        const auto needed=(static_cast<std::uint32_t>(indices)+63u)&~std::uint32_t(63);
        auto range=Find(needed);
        while(range==free_.end()) {
            if(entries_.empty() || entries_.front().lastGather==gather_) {return nullptr;}
            Evict(entries_.begin());range=Find(needed);
        }
        // Allocate payload before consuming a free range, so allocation
        // failures cannot leave a partially published GPU index entry.
        VkResidentIndexEntry value;value.hash=hash;value.first=range->first;value.allocated=needed;
        value.tokens.reserve(count);value.shadow.reserve(static_cast<std::size_t>(indices));
        for(std::size_t at=first;at<static_cast<std::size_t>(first)+count;++at) {
            const auto& span=*spans[at];value.tokens.push_back(span.indexToken);
            value.shadow.insert(value.shadow.end(),span.indices.begin(),span.indices.begin()+span.indexCount);
        }
        const auto remaining=range->second-needed;const auto after=range->first+needed;
        // Publish both associative owners before removing the available range.
        entries_.push_back(std::move(value));auto entry=std::prev(entries_.end());
        try {lookup_.emplace(hash,entry);}catch(...) {entries_.erase(entry);throw;}
        if(remaining) {
            try {free_.emplace(after,remaining);}catch(...) {
                EraseLookup(entry);entries_.erase(entry);throw;
            }
        }
        free_.erase(range);Touch(entry);
        return remember(&*entry);
    }
    void InvalidateUploads() {for(auto& entry:entries_)entry.uploaded=false;}
    void PublishUploads(const std::vector<VkResidentIndexEntry*>& entries) {
        for(auto* entry:entries)entry->uploaded=true;
    }
private:
    struct Single {std::uint64_t token{};VkResidentIndexEntry* entry{};};
    std::array<Single,1024> singles_{};
    using Entries=std::list<VkResidentIndexEntry>;
    using Ranges=std::map<std::uint32_t,std::uint32_t>;
    Ranges::iterator Find(std::uint32_t count) {
        return std::find_if(free_.begin(),free_.end(),[&](const auto& range){return range.second>=count;});
    }
    void Touch(Entries::iterator entry) {
        if(entry->lastGather==gather_)return;
        active_.push_back(&*entry);entry->lastGather=gather_;
        entries_.splice(entries_.end(),entries_,entry);
    }
    void EraseLookup(Entries::iterator entry) {
        const auto candidates=lookup_.equal_range(entry->hash);
        for(auto at=candidates.first;at!=candidates.second;++at)if(at->second==entry) {lookup_.erase(at);return;}
    }
    void Evict(Entries::iterator entry) {
        Require(entry->lastGather!=gather_,"Cannot recycle resident indices referenced by the current frame");
        auto first=entry->first;auto count=entry->allocated;
        auto next=free_.lower_bound(first);
        if(next!=free_.begin()) {
            auto previous=std::prev(next);
            if(previous->first+previous->second==first) {
                first=previous->first;count+=previous->second;free_.erase(previous);
            }
        }
        next=free_.lower_bound(first);
        if(next!=free_.end() && first+count==next->first) {count+=next->second;free_.erase(next);}
        free_.emplace(first,count);EraseLookup(entry);entries_.erase(entry);
    }
    std::uint64_t gather_{};
    std::uint32_t capacity_{};
    Entries entries_;
    Ranges free_;
    std::unordered_multimap<std::uint64_t,Entries::iterator> lookup_;
    std::vector<VkResidentIndexEntry*> active_;
};

struct VkNativeBuffer {VkBuffer buffer{};VkDeviceMemory memory{};VkDeviceSize size{};void* mapped{};};
struct VkNativeImage {VkImage image{};VkDeviceMemory memory{};VkImageView view{};};
struct VkNativeTextureKey {
    const TextureInfo* source{};
    bool repeatedPadding{true};
    bool operator==(const VkNativeTextureKey& other) const noexcept
    {return source==other.source && repeatedPadding==other.repeatedPadding;}
    bool operator<(const VkNativeTextureKey& other) const noexcept
    {return source!=other.source ? std::less<const TextureInfo*>{}(source,other.source):repeatedPadding<other.repeatedPadding;}
};
struct VkNativeTextureKeyHash {
    std::size_t operator()(const VkNativeTextureKey& key) const noexcept
    {return std::hash<const TextureInfo*>{}(key.source)^(key.repeatedPadding ? std::size_t(0x9e3779b9u):0u);}
};
bool NativeDrawClampsTexture(const EcstasyDrawCommand& draw) noexcept
{
    return !draw.sampledTarget && draw.kind!=EcstasyDrawKind::ScreenFilterPolygon &&
        draw.kind!=EcstasyDrawKind::RenderTargetStrip && draw.kind!=EcstasyDrawKind::DestinationFilterPass &&
        (draw.nativeRenderEggState&EcstasyRenderEggClampTopLeft)!=0;
}
VkNativeTextureKey NativeTextureKey(const TextureInfo& texture,bool forcedClamp)
{
    const auto* descriptor=texture.descriptor;
    Require(descriptor && descriptor->authoredRecord && descriptor->authoredRecordSize>=164,
        "Native texture context lost its retained descriptor");
    const auto* wire=descriptor->authoredRecord;
    Require(wire[0x48]<=14 && wire[0x49]<=14,"Native texture context has invalid dimensions");
    const bool repeatNpot=((wire[0x4c]&1u) && ReadU16(wire+0x24)<(1u<<wire[0x48])) ||
        ((wire[0x4c]&2u) && ReadU16(wire+0x26)<(1u<<wire[0x49]));
    // The same retained texture can be drawn in both source contexts. A
    // forced region-clamp uses the previous padded image byte-for-byte;
    // only a repeating NPOT context gets the repaired native extension.
    return {&texture,!(forcedClamp && repeatNpot)};
}
void CollectNativeTextureReferences(std::vector<VkNativeTextureKey>& referenced,
    const std::vector<EcstasyDrawCommand>& commands)
{
    std::array<std::byte,32768> localStorage;
    std::pmr::monotonic_buffer_resource scratch(localStorage.data(),localStorage.size());
    std::pmr::unordered_set<VkNativeTextureKey,VkNativeTextureKeyHash> seen{&scratch};
    if(!referenced.empty())seen.reserve(referenced.size());
    referenced.clear();
    const TextureInfo* lastTexture=nullptr;
    bool lastClamp=false;
    for(const auto& draw:commands) {
        if(draw.kind==EcstasyDrawKind::FogPass || draw.kind==EcstasyDrawKind::FocusMaskPass ||
            draw.kind==EcstasyDrawKind::DepthOfFieldPass || draw.kind==EcstasyDrawKind::BlackAndWhitePass ||
            draw.kind==EcstasyDrawKind::SceneHistoryBoundary || draw.kind==EcstasyDrawKind::SceneHistorySource)continue;
        if(draw.sampledTarget) {
            Require(!draw.texture,"Target-sampled draw has conflicting image owners");continue;
        }
        Require(draw.texture,"Vulkan draw lost its actual texture");
        const bool forcedClamp=NativeDrawClampsTexture(draw);
        if(draw.texture==lastTexture && forcedClamp==lastClamp)continue;
        lastTexture=draw.texture;lastClamp=forcedClamp;
        const auto key=NativeTextureKey(*draw.texture,forcedClamp);
        if(seen.insert(key).second)referenced.push_back(key);
    }
    std::sort(referenced.begin(),referenced.end());
}
// CPU scratch for one sealed frame only. Collection stays at its original
// first-use point, preserving preflight short-circuit/error/fence ordering.
// The view owns no resource and never survives this Render invocation.
class VkNativeFrameTextureReferences {
public:
    VkNativeFrameTextureReferences(const std::vector<EcstasyDrawCommand>& commands,
        std::vector<VkNativeTextureKey>& scratch) noexcept
        :commands_(commands),keys_(scratch) {}
    const std::vector<VkNativeTextureKey>& Get() const {
        if(!collected_) {
            CollectNativeTextureReferences(keys_,commands_);
            collected_=true;
        }
        return keys_;
    }
private:
    const std::vector<EcstasyDrawCommand>& commands_;
    std::vector<VkNativeTextureKey>& keys_;
    mutable bool collected_{};
};

[[maybe_unused]] bool NativeTextureReferenced(const std::vector<VkNativeTextureKey>& referenced,VkNativeTextureKey key)
{return std::binary_search(referenced.begin(),referenced.end(),key);}

struct VkDrawTexture {
    struct OpaqueSceneryState {
        std::uint32_t blend{};
        float blendConstant{},lodScale{};
        std::int32_t textureFunction{},minification{};
        bool depthWrite{},fullAlpha{};
        bool valid{};
        // Wireframe, texturing, clamp, depth-write and alpha-test variants.
        // Pipelines remain owned by Storage::pipelines.
        std::array<VkPipeline,32> pipelines{};
    } scenery;
    VkNativeImage image;VkSampler sampler{},magnifiedSampler{},uiSampler{};VkDescriptorSet descriptor{};
    std::uint32_t width{},height{},levels{};
    // Identity is only an associative token. It is never dereferenced after
    // its source frame. Reuse requires exact descriptors and either the
    // same published immutable byte range or a fresh byte comparison.
    // Escaped writable pointers and borrowed movie planes always use the
    // latter path. No game resource owner is retained here.
    const TextureInfo* source{};
    bool repeatedPadding{true};
    std::array<std::uint8_t,164> sourceDescriptor{};
    std::vector<std::uint8_t> sourcePixels,sourcePalette;
    std::int32_t sourcePaletteBytes{};
    // Weak lifetime witnesses keep no track/menu resource alive. A texture
    // absent from one alternating environment face is still reusable while
    // its actual pack metadata and loaded bytes remain owned by the game.
    std::weak_ptr<const TextureMetadataStorage> metadataOwner;
    std::weak_ptr<TexturePixelStorage> pixelOwner,paletteOwner;
    std::size_t sourcePixelOffset{},sourcePaletteOffset{};
    bool hasPaletteOwner{},sourcePaletteLinear{};
    std::uint64_t lastReferencedFrame{};
    std::uint64_t generation{};
    std::uint64_t validatedGather{};
    bool uploadCompleted{};
    bool OwnersAlive() const noexcept
    {
        return !metadataOwner.expired() && !pixelOwner.expired() &&
            (!hasPaletteOwner || !paletteOwner.expired());
    }
    void CaptureOwners(const TextureInfo& texture)
    {
        metadataOwner=textureMetadataOwner(texture.descriptor);
        pixelOwner=texture.pixels.borrowed ? std::weak_ptr<TexturePixelStorage>{}:texture.pixels.owner;
        paletteOwner=texture.palette.borrowed ? std::weak_ptr<TexturePixelStorage>{}:texture.palette.owner;
        sourcePixelOffset=texture.pixels.offset;sourcePaletteOffset=texture.palette.offset;
        sourcePaletteLinear=texture.palette.nativeLinearPalette;
        hasPaletteOwner=!sourcePalette.empty();
    }
    bool Matches(const TextureInfo& texture) const noexcept
    {
        const auto* textureDescriptor=texture.descriptor;
        if(!uploadCompleted ||
#ifndef HP2_ENABLE_DEKO3D
            !image.image ||
#endif
            !textureDescriptor || !textureDescriptor->authoredRecord ||
            textureDescriptor->authoredRecordSize<sourceDescriptor.size() ||
            std::memcmp(textureDescriptor->authoredRecord,sourceDescriptor.data(),sourceDescriptor.size()) ||
            !texture.pixels.Data() || texture.pixels.size<sourcePixels.size() ||
            texture.paletteBytes!=sourcePaletteBytes || texture.palette.nativeLinearPalette!=sourcePaletteLinear ||
            (!sourcePalette.empty() && (!texture.palette.Data() || texture.palette.size<sourcePalette.size())))return false;
        const auto sameBytes=[&](const TextureByteView& view,
            const std::weak_ptr<TexturePixelStorage>& owner,std::size_t offset,
            const std::vector<std::uint8_t>& bytes) {
            if(!view.borrowed && view.owner && view.offset==offset &&
                view.owner->PublishedReadOnly() && owner.lock()==view.owner) {
                return true;
            }

            return std::memcmp(view.Data(),bytes.data(),bytes.size())==0;
        };
        return sameBytes(texture.pixels,pixelOwner,sourcePixelOffset,sourcePixels) &&
            (sourcePalette.empty() || sameBytes(texture.palette,paletteOwner,sourcePaletteOffset,sourcePalette));
    }
};
VkDrawTexture::OpaqueSceneryState& ResolveOpaqueSceneryMaterial(
    VkDrawTexture& texture,const std::uint8_t* wire,EcstasyTextureFilter filter)
{
    auto& material=texture.scenery;
    if(!material.valid) {
        const auto alpha=wire[0x76];
        material.blend=(alpha&3u)|(((alpha>>2)&3u)<<8)|
            (((alpha>>4)&3u)<<16)|(((alpha>>6)&3u)<<24);
        material.blendConstant=static_cast<float>(wire[0x77])/128.0f;
        material.lodScale=static_cast<float>(1u<<wire[0x71]);
        material.textureFunction=wire[0x4e];
        material.minification=filter==EcstasyTextureFilter::Authored?wire[0x70]:-2;
        material.depthWrite=wire[0x50]!=0;
        material.fullAlpha=wire[0x4f]!=0;
        material.valid=true;
    }
    return material;
}

struct VkDrawTarget {
    VkNativeImage color,depth,previous;
    VkImageView reflectionSampleView{},previousReflectionSampleView{};
    // Current-stage snapshot, never aliases previous-frame history.
    VkNativeImage feedback;
    VkDescriptorPool feedbackPool{};
    VkDescriptorSet feedbackDescriptor{},filterFeedbackDescriptor{};
    bool feedbackInitialized{};
    VkFramebuffer framebuffer{};
    VkSampler sampler{},magnifiedSampler{};
    VkDescriptorPool descriptorPool{};
    VkDescriptorSet descriptor{},previousDescriptor{};
    std::uint32_t width{},height{};
    bool initialized{};
};

// Timing only contiguous category runs avoids a clock call per strip.
// Detailed packet timing is enabled on one submission in32.
class NativeGatherCategoryTimer {
    using Clock=std::chrono::steady_clock;
    EcstasyVulkanRenderProfile* profile_{};
    std::size_t active_{6};
    Clock::time_point started_{};
public:
    explicit NativeGatherCategoryTimer(EcstasyVulkanRenderProfile* profile):profile_(profile) {}
    void Enter(const EcstasyDrawCommand& draw) {
        if(!profile_)return;
        const auto category=Category(draw);
        ++profile_->gatherCategoryCommands[category];
        if(category==active_)return;
        const auto now=Clock::now();
        if(active_<6)profile_->gatherCategoryMilliseconds[active_]+=
            std::chrono::duration<double,std::milli>(now-started_).count();
        active_=category;started_=now;
    }
    void Finish() {
        if(!profile_ || active_>=6)return;
        profile_->gatherCategoryMilliseconds[active_]+=
            std::chrono::duration<double,std::milli>(Clock::now()-started_).count();
        active_=6;
    }
    static std::size_t Category(const EcstasyDrawCommand& draw) noexcept {
        if(draw.cachedOpaqueScenery)return 0;
        switch(draw.kind) {
        case EcstasyDrawKind::SolidStrip:case EcstasyDrawKind::SolidReflectionStrip:
        case EcstasyDrawKind::SolidSpecularStrip:return 1;
        case EcstasyDrawKind::ParticleGroup:return 2;
        case EcstasyDrawKind::WorldPolygon:case EcstasyDrawKind::WorldStrip:return 3;
        case EcstasyDrawKind::FlailerPolygon:case EcstasyDrawKind::RenderTargetPolygon:
        case EcstasyDrawKind::MirrorOverlayPolygon:case EcstasyDrawKind::ScreenPolygon:return 4;
        default:return 5;
        }
    }
};

struct VkNativeTransformKeyHash {
    std::size_t operator()(const std::array<std::uint32_t,22>& key) const noexcept {
        std::size_t hash=1469598103934665603ull;
        for(const auto word:key)hash=(hash^word)*1099511628211ull;
        return hash;
    }
};

struct VkDrawBatch {
    NativeRenderCategory diagnosticCategory{NativeRenderCategory::Other};
    std::uint32_t first{},count{};
    bool indexed{};
    bool cachedOpaqueScenery{};
    bool residentGeometry{};
    bool residentIndices{};
    std::uint32_t nativeSpanFirst{},nativeSpanCount{};
    std::size_t texture{};
    std::int32_t target{},sampledTarget{-1};
    std::uint32_t feedbackGroup{};
    bool sampledPreviousFrame{};
    std::uint32_t blend{};
    float blendConstant{};
    bool depth{};
    bool depthWrite{};
    bool postProcess{};
    bool showcaseEnvironmentBlend{};
    bool wireframe{},untextured{},clampTopLeft{};
    VkRect2D scissor{};
    VkViewport viewport{};
    std::int32_t textureFunction{},alphaTest{};
    float lodScale{1.0f};
    std::int32_t minification{};
    std::uint32_t focusFirst{};
    std::int32_t focusPassCount{};
    float focusBlend{};
    // This model-owned transform is no longer redundantly applied to every
    // source vertex on the CPU. GPU push constants affect draw continuity:
    // different instances must never merge even with identical materials.
    bool nativeGpuPosition{},nativeIndirectTransform{};
    std::uint32_t nativeTransformIndex{},nativeShadingIndex{},nativeInstanceCount{1};
    float nativeTextureQScale{};
    std::array<float,16> nativeLocalToClip{};
    std::array<float,4> nativeClipMapping{{1.0f,1.0f,0.0f,0.0f}};
    bool SameDrawState(const VkDrawBatch& previous) const noexcept
    {
        return residentGeometry==previous.residentGeometry && residentIndices==previous.residentIndices &&
            nativeGpuPosition==previous.nativeGpuPosition && nativeIndirectTransform==previous.nativeIndirectTransform &&
            indexed==previous.indexed && texture==previous.texture &&
            target==previous.target && sampledTarget==previous.sampledTarget &&
            feedbackGroup==previous.feedbackGroup &&
            sampledPreviousFrame==previous.sampledPreviousFrame && blend==previous.blend &&
            blendConstant==previous.blendConstant && depth==previous.depth && depthWrite==previous.depthWrite &&
            postProcess==previous.postProcess && showcaseEnvironmentBlend==previous.showcaseEnvironmentBlend &&
            wireframe==previous.wireframe &&
            untextured==previous.untextured && clampTopLeft==previous.clampTopLeft &&
            textureFunction==previous.textureFunction && alphaTest==previous.alphaTest &&
            focusFirst==previous.focusFirst && focusPassCount==previous.focusPassCount && focusBlend==previous.focusBlend &&
            lodScale==previous.lodScale && minification==previous.minification &&
            scissor.offset.x==previous.scissor.offset.x && scissor.offset.y==previous.scissor.offset.y &&
            scissor.extent.width==previous.scissor.extent.width && scissor.extent.height==previous.scissor.extent.height &&
            viewport.x==previous.viewport.x && viewport.y==previous.viewport.y &&
            viewport.width==previous.viewport.width && viewport.height==previous.viewport.height &&
            viewport.minDepth==previous.viewport.minDepth && viewport.maxDepth==previous.viewport.maxDepth;
    }
    bool Continues(const VkDrawBatch& previous) const noexcept
    {
        return SameDrawState(previous) && previous.first+previous.count==first &&
            (!residentGeometry || previous.nativeSpanFirst+previous.nativeSpanCount==nativeSpanFirst) &&
            (!nativeGpuPosition || (nativeIndirectTransform ? nativeTransformIndex==previous.nativeTransformIndex :
                nativeLocalToClip==previous.nativeLocalToClip && nativeClipMapping==previous.nativeClipMapping &&
                nativeTextureQScale==previous.nativeTextureQScale && nativeShadingIndex==previous.nativeShadingIndex));
    }
    bool CanBatchIndirectly(const VkDrawBatch& previous) const noexcept
    {
        // Only geometry ranges and per-subdraw transforms may differ. All
        // raster/material/resource/pass state and original order stay intact.
        return indexed && nativeIndirectTransform && previous.nativeIndirectTransform && SameDrawState(previous);
    }
};

class VkSceneryPacketCache {
    struct Entry {
        std::uint64_t indexToken{},geometryGeneration{},textureGeneration{};
        VkResidentGeometryKey geometryKey;
        std::uint32_t flags{};
        VkDrawBatch batch;
        bool Matches(const VkResidentGeometryEntry& resident,std::uint64_t texture,
            std::uint32_t state) const noexcept {
            return indexToken && indexToken==resident.indexToken &&
                geometryGeneration==resident.sourceGeneration && geometryKey==resident.key &&
                textureGeneration==texture && flags==state;
        }
    };
public:
    void Configure(std::size_t count) {entries_.resize(count);}
    const VkDrawBatch* Find(const VkResidentGeometryEntry& resident,
        std::uint64_t texture,std::uint32_t flags) const noexcept {
        const auto& entry=entries_[resident.slot];
        return entry.Matches(resident,texture,flags) ? &entry.batch:nullptr;
    }
    void Store(const VkResidentGeometryEntry& resident,std::uint64_t texture,
        std::uint32_t flags,const VkDrawBatch& batch) noexcept {
        auto& entry=entries_[resident.slot];
        entry.batch=batch;
        entry.geometryKey=resident.key;entry.indexToken=resident.indexToken;
        entry.geometryGeneration=resident.sourceGeneration;
        entry.textureGeneration=texture;entry.flags=flags;
    }
private:
    // One packet per bounded resident slot avoids conflicts in large scenes.
    // This cache owns no texture, source geometry, Vulkan handle or resource lifetime.
    std::vector<Entry> entries_;
};

struct VkFogDepthPlan {
    std::size_t first{},last{};
    bool present{},direct{};
};

[[maybe_unused]] VkFogDepthPlan PlanFogDepth(const std::vector<VkDrawBatch*>& packets)
{
    VkFogDepthPlan plan;
    for(std::size_t index=0;index<packets.size();++index) {
        const auto function=packets[index]->textureFunction;
        if(function!=5 && function!=6)continue;
        if(!plan.present)plan.first=index;
        plan.last=index;plan.present=true;
    }
    if(!plan.present)return plan;
    plan.direct=true;
    // All source views share the resolved main Z image. A later view must
    // still read the FIRST fog stage's snapshot if an authored packet uses
    // depth between readers. That stream needs the original separate copy.
    // Otherwise omit the depth attachment entirely while sampling it: even
    // a depth-disabled attachment STORE/resolve may write the same image.
    for(auto index=plan.first;index<=plan.last;++index) {
        const auto& packet=*packets[index];
        if(packet.depth || packet.depthWrite) {plan.direct=false;break;}
    }
    return plan;
}

void ResolveNativeResidentIndices(VkResidentIndexCache& cache,
    const std::vector<const VkResidentGeometryEntry*>& spans,std::vector<std::uint32_t>& indices,
    std::vector<VkDrawBatch>& batches)
{
    for(auto& batch:batches) {
        if(!batch.residentGeometry)continue;
        if(auto* entry=cache.Acquire(spans,batch.nativeSpanFirst,batch.nativeSpanCount)) {
            Require(entry->shadow.size()==batch.count,"Resident merged index extent changed during Gather");
            batch.residentIndices=true;batch.first=entry->first;
        } else {
            // Capacity pressure changes only transport; preserve one indexed
            // draw and the exact same triangle order in the frame buffer.
            Require(indices.size()+batch.count<=std::numeric_limits<std::uint32_t>::max(),
                "Native streamed frame index count exceeds32-bit draw range");
            batch.first=static_cast<std::uint32_t>(indices.size());
            for(std::size_t at=batch.nativeSpanFirst;at<static_cast<std::size_t>(batch.nativeSpanFirst)+batch.nativeSpanCount;++at) {
                const auto& source=*spans[at];
                indices.insert(indices.end(),source.indices.begin(),source.indices.begin()+source.indexCount);
            }
        }
    }
}


std::array<float,4> vulkanColor(std::uint32_t color,float alphaScale)
{
    return {static_cast<float>(color&255u)/128.0f,static_cast<float>((color>>8)&255u)/128.0f,
        static_cast<float>((color>>16)&255u)/128.0f,static_cast<float>(color>>24)*alphaScale/128.0f};
}
