#include "src/ecstasy/NativeDkPolicy.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>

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
