#pragma once

#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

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
