#pragma once

#ifdef __SWITCH2__
#define HP2_NX_INSTALL_DIRECTORY "sdmc:/switch/NFSHP2-Switch2"
#else
#define HP2_NX_INSTALL_DIRECTORY "sdmc:/switch/NFSHP2-Switch"
#endif

namespace hp2::nx {
#ifdef __SWITCH2__
inline constexpr int renderWidth=1920,renderHeight=1080;
inline constexpr int defaultFrameLimit=60,maximumFrameLimit=120;
#else
inline constexpr int renderWidth=1280,renderHeight=720;
inline constexpr int defaultFrameLimit=30,maximumFrameLimit=60;
#endif
inline constexpr char installDirectory[]=HP2_NX_INSTALL_DIRECTORY;
inline constexpr bool PresentationVsync(bool requested,bool gameplay) noexcept {
#ifdef HP2_ENABLE_DEKO3D
    (void)requested;
    // Switch 1 uses mailbox during gameplay. Its software cap must remain
    // active even at 60 FPS. Keep the existing synchronized menu policy.
    return !gameplay;
#else
    (void)gameplay;
    return requested;
#endif
}
inline constexpr int SoftwarePresentationLimit(int requested,bool synchronized) noexcept {
#ifdef HP2_ENABLE_DEKO3D
    (void)synchronized;
    return requested;
#elif defined(__SWITCH__) && !defined(__SWITCH2__)
    // FIFO already paces Switch 1 at 60 Hz. A second 60 FPS deadline can
    // discard captures between logical updates; use the native pacer alone.
    if(requested==60 && synchronized)return 0;
#else
    (void)synchronized;
#endif
    return requested;
}
}
