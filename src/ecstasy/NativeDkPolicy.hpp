#pragma once

#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <algorithm>
#include <array>
#include <vector>
#include <stdexcept>

namespace hp2::nativeDk {
// Use only padding-free scalar/array keys, never SDK state structs with
// bitfields or padding. Invalidate when commands outside Draw change a slot.
template<class T> struct NativeDkValueCache {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    bool valid{};
    bool Changed(const T& next) noexcept {
        if(valid && std::memcmp(&value,&next,sizeof(T))==0)return false;
        std::memcpy(&value,&next,sizeof(T));valid=true;return true;
    }
};

struct NativeDkDirtyRange {
    std::uint32_t first{std::numeric_limits<std::uint32_t>::max()},last{};
    bool Empty() const noexcept {return first>=last;}
    void Include(std::uint32_t offset,std::uint32_t bytes) noexcept {
        if(!bytes)return;
        if(offset<first)first=offset;
        if(offset+bytes>last)last=offset+bytes;
    }
    void Clear() noexcept {*this={};}
};

// Keep sparse persistent-buffer writes separate. Contiguous uploads coalesce
// immediately; sorting is deferred until publication, once per command list.
class NativeDkDirtyRanges {
    std::vector<NativeDkDirtyRange> ranges_;
public:
    bool Empty() const noexcept {return ranges_.empty();}
    void Include(std::uint32_t offset,std::uint32_t bytes) {
        if(!bytes)return;
        if(!ranges_.empty()) {
            auto& back=ranges_.back();
            if(offset<=back.last && offset+bytes>=back.first) {
                back.first=std::min(back.first,offset);back.last=std::max(back.last,offset+bytes);return;
            }
        }
        ranges_.push_back({offset,offset+bytes});
    }
    template<class Flush> std::uint32_t Publish(Flush&& flush) {
        if(Empty())return 0;
        std::sort(ranges_.begin(),ranges_.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        auto range=ranges_.front();std::uint32_t total=0;
        const auto publish=[&] {flush(range.first,range.last-range.first);total+=range.last-range.first;};
        for(std::size_t i=1;i<ranges_.size();++i) {
            const auto& next=ranges_[i];
            // A small gap costs less to flush than another SDK/kernel call.
            if(next.first<=range.last || next.first-range.last<=4096)range.last=std::max(range.last,next.last);
            else {publish();range=next;}
        }
        publish();ranges_.clear();return total;
    }
};

// Stable partitioning matches the renderer's existing per-target dependency
// walk. It exposes adjacent compatible packets hidden by other cameras without
// sorting alpha geometry or changing order within any render target.
template<class Batch,class Span> void NativeDkCoalesceTargets(
    std::vector<Batch>& batches,std::vector<Span>& spans,
    std::vector<Batch>& scratch,std::vector<Span>& spanScratch) {
    std::array<std::size_t,15> counts{},offsets{};
    int previous=-1;bool interleaved=false;
    for(const auto& batch:batches) {
        auto& count=counts.at(static_cast<std::size_t>(batch.target));
        if(batch.target!=previous && count)interleaved=true;
        ++count;previous=batch.target;
    }
    if(!interleaved)return;
    for(std::size_t i=1;i<counts.size();++i)offsets[i]=offsets[i-1]+counts[i-1];
    scratch.resize(batches.size());auto next=offsets;
    for(const auto& batch:batches)scratch[next[static_cast<std::size_t>(batch.target)]++]=batch;
    spanScratch.clear();spanScratch.reserve(spans.size());
    std::size_t output=0;std::uint32_t residentFirst=0;
    for(std::size_t i=0;i<scratch.size();++i) {
        auto batch=scratch[i];
        if(batch.residentGeometry) {
            const auto begin=spans.begin()+batch.nativeSpanFirst;
            batch.nativeSpanFirst=static_cast<std::uint32_t>(spanScratch.size());
            spanScratch.insert(spanScratch.end(),begin,begin+batch.nativeSpanCount);
            batch.first=residentFirst;residentFirst+=batch.count;
        }
        if(output && batch.count && scratch[output-1].count && batch.Continues(scratch[output-1])) {
            scratch[output-1].count+=batch.count;
            scratch[output-1].nativeSpanCount+=batch.nativeSpanCount;
        } else scratch[output++]=batch;
    }
    scratch.resize(output);batches.swap(scratch);spans.swap(spanScratch);
}

// Repeated adjacent scenery geometry can share a hardware instanced draw.
// Each instance consumes six frame-owned vec4s; resident vertices/index ranges
// remain unchanged and no material/alpha or camera ordering is sorted.
template<class Batch> void NativeDkInstanceScenery(std::vector<Batch>& batches,
    std::vector<std::array<float,4>>& data) {
    std::size_t output=0;
    for(std::size_t first=0;first<batches.size();) {
        std::size_t end=first+1;
        const auto& source=batches[first];
        if(source.count && source.cachedOpaqueScenery && source.residentGeometry && source.indexed &&
            source.nativeGpuPosition && !source.nativeIndirectTransform) {
            while(end<batches.size() && batches[end].cachedOpaqueScenery &&
                batches[end].first==source.first && batches[end].count==source.count &&
                batches[end].SameDrawState(source))++end;
        }
        auto batch=source;
        if(end-first>1) {
            if(data.size()>UINT32_MAX || end-first>(UINT32_MAX-data.size())/6)
                throw std::overflow_error("Native scenery instance table exceeds32-bit addressing");
            batch.nativeIndirectTransform=true;batch.nativeTransformIndex=static_cast<std::uint32_t>(data.size());
            batch.nativeInstanceCount=static_cast<std::uint32_t>(end-first);
            for(std::size_t i=first;i<end;++i) {
                const auto& instance=batches[i];
                for(std::size_t column=0;column<4;++column) {
                    std::array<float,4> matrix;
                    std::copy_n(instance.nativeLocalToClip.data()+column*4,4,matrix.data());data.push_back(matrix);
                }
                data.push_back(instance.nativeClipMapping);
                std::array<float,4> parameters{{instance.nativeTextureQScale,0,0,0}};
                std::memcpy(&parameters[1],&instance.nativeShadingIndex,sizeof(instance.nativeShadingIndex));
                data.push_back(parameters);
            }
        }
        batches[output++]=batch;first=end;
    }
    batches.resize(output);
}

// Six ordinary texture variants, three untextured variants, and the generic
// program for postprocessing, rare texture equations and showcase blending.
inline constexpr int NativeDkFragmentVariant(int function,int alpha,bool untextured,bool showcase) noexcept {
    if(showcase || alpha<0 || alpha>2 || function<0 || function>3)return -1;
    if(untextured)return 6+alpha;
    return function<2 ? function*3+alpha:-1;
}

enum class NativeDkHistoryAction {Unused,Rotate,Alias,Copy};
inline constexpr NativeDkHistoryAction NativeDkAuxiliaryHistory(bool initialized,bool readPrevious,bool willRender,
    bool preserveContents=false) noexcept {
    if(!initialized || !readPrevious)return NativeDkHistoryAction::Unused;
    // Partial environment updates need the last completed image both as the
    // destination's retained contents and as immutable previous-frame input.
    if(willRender && preserveContents)return NativeDkHistoryAction::Copy;
    return willRender ? NativeDkHistoryAction::Rotate:NativeDkHistoryAction::Alias;
}
}
