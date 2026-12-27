/* The renderer's rsx_d3d12_overlay_stage, for the port's C++ (rsx_d3d12_backend.h needs the runtime's types). */
#pragma once
struct RsxOverlayStage {
    float left, up;          /* how far the picture moves, in parts of its height */
    float side, low, ask;    /* how dark, 0..1: the right side, the lower part, the lower part of a question */
    float all;               /* the whole picture */
};
extern "C" void rsx_d3d12_overlay_stage(const RsxOverlayStage* to, int now);
