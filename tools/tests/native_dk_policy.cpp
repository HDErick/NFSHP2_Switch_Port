#include "src/ecstasy/NativeDkPolicy.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {
struct Packet {
    int target{},state{},transform{};
    std::uint32_t first{},count{},nativeSpanFirst{},nativeSpanCount{};
    bool residentGeometry{};
    bool cachedOpaqueScenery{true},indexed{true},nativeGpuPosition{true},nativeIndirectTransform{};
    std::uint32_t nativeTransformIndex{},nativeInstanceCount{1},nativeShadingIndex{};
    float nativeTextureQScale{};
    std::array<float,16> nativeLocalToClip{};
    std::array<float,4> nativeClipMapping{};
    bool SameDrawState(const Packet& other) const {
        return target==other.target && state==other.state && residentGeometry==other.residentGeometry &&
            indexed==other.indexed && nativeGpuPosition==other.nativeGpuPosition &&
            nativeIndirectTransform==other.nativeIndirectTransform;
    }
    bool Continues(const Packet& other) const {
        return target==other.target && state==other.state && transform==other.transform &&
            residentGeometry==other.residentGeometry && first==other.first+other.count &&
            (!residentGeometry || nativeSpanFirst==other.nativeSpanFirst+other.nativeSpanCount);
    }
};
using Primitive=std::tuple<int,int,int>;
std::array<std::vector<Primitive>,15> expand(const std::vector<Packet>& packets,const std::vector<int>& spans) {
    std::array<std::vector<Primitive>,15> result;
    for(const auto& packet:packets) {
        if(!packet.count)result[packet.target].emplace_back(packet.state,packet.transform,-1);
        else if(packet.residentGeometry)for(unsigned i=0;i<packet.nativeSpanCount;++i)
            result[packet.target].emplace_back(packet.state,packet.transform,spans[packet.nativeSpanFirst+i]);
        else for(unsigned i=0;i<packet.count;++i)
            result[packet.target].emplace_back(packet.state,packet.transform,static_cast<int>(packet.first+i));
    }
    return result;
}
using Instance=std::tuple<int,int,unsigned,unsigned,std::array<float,16>,std::array<float,4>,float,unsigned>;
std::vector<Instance> instances(const std::vector<Packet>& packets,const std::vector<std::array<float,4>>& data) {
    std::vector<Instance> result;
    for(const auto& packet:packets)for(unsigned instance=0;instance<packet.nativeInstanceCount;++instance) {
        auto matrix=packet.nativeLocalToClip;auto clip=packet.nativeClipMapping;
        auto q=packet.nativeTextureQScale;auto shading=packet.nativeShadingIndex;
        if(packet.nativeIndirectTransform) {
            const auto first=packet.nativeTransformIndex+instance*6;
            for(unsigned column=0;column<4;++column)std::copy_n(data.at(first+column).data(),4,matrix.data()+column*4);
            clip=data.at(first+4);q=data.at(first+5)[0];std::memcpy(&shading,&data.at(first+5)[1],sizeof(shading));
        }
        result.emplace_back(packet.target,packet.state,packet.first,packet.count,matrix,clip,q,shading);
    }
    return result;
}
}

int main() {
    using namespace hp2::nativeDk;
    NativeDkValueCache<std::array<std::uint32_t,32>> state;
    std::array<std::uint32_t,32> reference{};
    bool referenceValid=false;
    std::uint32_t random=0x725d31;
    for(unsigned i=0;i<100000;++i) {
        random=random*1664525u+1013904223u;
        if((random&31u)==0) {state.valid=false;referenceValid=false;}
        auto next=reference;
        if(random&1u)next[(random>>8)%next.size()]=random;
        const bool expected=!referenceValid || reference!=next;
        assert(state.Changed(next)==expected);
        reference=next;referenceValid=true;
        assert(!state.Changed(next));
    }
    // A new command list and explicit clear/scissor commands must invalidate
    // the affected entry, including when the following draw repeats its key.
    state={};assert(state.Changed(reference));
    state.valid=false;assert(state.Changed(reference));

    NativeDkDirtyRange dirty;
    assert(dirty.Empty());dirty.Include(512,0);assert(dirty.Empty());
    std::array<bool,4096> written{};
    for(unsigned i=0;i<10000;++i) {
        random=random*1664525u+1013904223u;
        const auto first=random%4000,bytes=(random>>16)%96;
        dirty.Include(first,bytes);
        for(unsigned at=first;at<first+bytes;++at)written[at]=true;
        for(unsigned at=0;at<written.size();++at)
            if(written[at])assert(!dirty.Empty() && dirty.first<=at && at<dirty.last);
        if(i%31==0) {dirty.Clear();written.fill(false);assert(dirty.Empty());}
    }
    NativeDkDirtyRanges sparse;
    sparse.Include(128,128);sparse.Include(32u<<20,128);
    unsigned flushes=0;
    assert(sparse.Publish([&](auto,auto bytes){assert(bytes==128);++flushes;})==256 && flushes==2);
    // Compare publication against a byte-level reference through unordered,
    // overlapping writes. Exercise retained storage across many frames.
    constexpr unsigned extent=256u<<10;
    std::vector<bool> expectedBytes(extent),published(extent);
    for(unsigned frame=0;frame<100;++frame) {
        expectedBytes.assign(extent,false);published.assign(extent,false);
        for(unsigned i=0;i<150;++i) {
            random=random*1664525u+1013904223u;
            const auto first=random%(extent-512),bytes=(random>>18)%512;
            sparse.Include(first,bytes);
            for(unsigned at=first;at<first+bytes;++at)expectedBytes[at]=true;
        }
        unsigned previousEnd=0;
        const auto bytes=sparse.Publish([&](unsigned first,unsigned size) {
            assert(size && first>=previousEnd && first+size<=extent);
            previousEnd=first+size;
            for(unsigned at=first;at<first+size;++at)published[at]=true;
        });
        assert(bytes<=extent && sparse.Empty());
        for(unsigned at=0;at<extent;++at)assert(!expectedBytes[at] || published[at]);
    }
    // A failed SDK call leaves the writes pending for the error path/retry.
    sparse.Include(64,128);
    try {sparse.Publish([](auto,auto){throw std::runtime_error("flush");});assert(false);}catch(const std::runtime_error&) {}
    assert(!sparse.Empty());sparse.Publish([](auto,auto){});assert(sparse.Empty());

    std::vector<Packet> packets,scratch;
    std::vector<int> spans,spanScratch;
    for(unsigned frame=0;frame<100;++frame) {
        packets.clear();spans.clear();
        std::array<unsigned,15> streamed{};
        for(unsigned i=0;i<1000;++i) {
            random=random*1664525u+1013904223u;
            Packet packet;
            packet.target=(random>>8)%15;packet.state=(random>>16)%3;packet.transform=(random>>20)%3;
            packet.residentGeometry=(random&3)!=0;
            packet.count=(random>>24)%5;
            if(packet.residentGeometry) {
                packet.nativeSpanFirst=static_cast<unsigned>(spans.size());packet.nativeSpanCount=packet.count;
                for(unsigned at=0;at<packet.count;++at)spans.push_back(static_cast<int>(random+at));
            } else {packet.first=streamed[packet.target];streamed[packet.target]+=packet.count;}
            packets.push_back(packet);
        }
        const auto before=expand(packets,spans);
        NativeDkCoalesceTargets(packets,spans,scratch,spanScratch);
        assert(expand(packets,spans)==before);
        assert(packets.size()<=1000);
    }
    packets={{0,1,2,0,1,0,1,true},{7,9,9,1,1,1,1,true},{0,1,2,2,1,2,1,true}};
    spans={10,20,30};
    const auto before=expand(packets,spans);
    NativeDkCoalesceTargets(packets,spans,scratch,spanScratch);
    assert(packets.size()==2 && packets.front().count==2 && expand(packets,spans)==before);
    std::vector<std::array<float,4>> frameData;
    for(unsigned frame=0;frame<100;++frame) {
        packets.clear();frameData.assign(7,{});
        for(unsigned i=0;i<300;++i) {
            Packet packet;
            packet.residentGeometry=true;packet.first=(i/5)%4;packet.count=3;
            packet.target=(i/31)%3;packet.state=(i/17)%2;
            packet.nativeShadingIndex=i;packet.nativeTextureQScale=i*0.25f;
            packet.nativeClipMapping={{1,1,i*0.01f,-0.5f}};
            for(unsigned at=0;at<16;++at)packet.nativeLocalToClip[at]=static_cast<float>(i+at);
            if(i%29==0)packet.cachedOpaqueScenery=false;
            if(i%23==0)packet.indexed=false;
            packets.push_back(packet);
        }
        const auto beforeInstances=instances(packets,frameData);
        NativeDkInstanceScenery(packets,frameData);
        assert(packets.size()<300 && instances(packets,frameData)==beforeInstances);
    }
    for(int function=-1;function<13;++function)for(int alpha=-1;alpha<4;++alpha)
        for(bool untextured : {false,true})for(bool showcase : {false,true}) {
            const auto index=NativeDkFragmentVariant(function,alpha,untextured,showcase);
            if(showcase || alpha<0 || alpha>2 || function<0 || function>3)assert(index==-1);
            else if(untextured)assert(index==6+alpha);
            else if(function<2)assert(index==function*3+alpha);
            else assert(index==-1);
        }
    // Compare rotating/aliasing surfaces with an independent last-frame
    // value through skipped updates, unused histories and retained replays.
    auto color=std::make_unique<int>(-1),previous=std::make_unique<int>(-1);
    bool initialized=false;
    int lastRendered=-1;
    for(int frame=0;frame<10000;++frame) {
        random=random*1664525u+1013904223u;
        const bool read=(random&4u)!=0,render=(random&8u)!=0;
        const auto action=NativeDkAuxiliaryHistory(initialized,read,render);
        if(action==NativeDkHistoryAction::Rotate)std::swap(color,previous);
        const int* history=action==NativeDkHistoryAction::Alias ? color.get():previous.get();
        const auto expected=lastRendered;
        if(render) {*color=frame;initialized=true;lastRendered=frame;}
        if(read && expected>=0) {
            assert(action!=NativeDkHistoryAction::Unused && *history==expected);
            // Replaying this captured frame cannot move the history again.
            for(int replay=0;replay<3;++replay) {
                if(render)*color=frame;
                assert(*history==expected);
            }
        }
    }
    // A partial-update target cannot exchange its destination with a scratch
    // image. Preserve all untouched faces while publishing a separate snapshot
    // for earlier scene draws; read-only captures can still alias current.
    std::array<int,6> mapped{},snapshot{},expected{};
    initialized=false;
    for(int frame=0;frame<10000;++frame) {
        random=random*1664525u+1013904223u;
        const bool render=!initialized || (random&8u)!=0,read=(random&4u)!=0;
        const auto before=mapped;
        const bool hadPrevious=initialized;
        const auto action=NativeDkAuxiliaryHistory(initialized,read,render,true);
        assert(action!=NativeDkHistoryAction::Rotate);
        if(action==NativeDkHistoryAction::Copy)snapshot=mapped;
        if(render) {
            const auto face=static_cast<unsigned>(frame)%mapped.size();
            mapped[face]=frame;expected[face]=frame;initialized=true;
        }
        assert(mapped==expected);
        if(read && hadPrevious) {
            const auto& history=action==NativeDkHistoryAction::Alias ? mapped:snapshot;
            assert(history==before);
        }
    }
    std::puts("Native DK state/flush/variant/history and partial-map policies passed");
}
