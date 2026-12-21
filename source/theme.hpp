#pragma once

#include <iris/widgets.hpp>

namespace ifap::theme
{
    // Linear RGB, relative to reference white. Keep the same accent in
    // the widgets, histogram and navigator on SDR and HDR surfaces.
    inline const iris::Color accent {0.80f, 0.648f, 0.004f, 1};
    inline constexpr float background = 0.008f;

    inline void apply(iris::Palette& colors)
    {
        colors.ink = iris::Color(0.004f, 0.005f, 0.007f, 1);
        colors.panel = iris::Color(0.014f, 0.015f, 0.020f, 1);
        colors.idle = iris::Color(0.042f, 0.046f, 0.056f, 1);
        colors.hover = iris::Color(0.095f, 0.104f, 0.126f, 1);
        colors.quiet = iris::Color(0.20f, 0.21f, 0.24f, 1);
        colors.muted = iris::Color(0.43f, 0.45f, 0.51f, 1);
        colors.white = iris::Color(0.86f, 0.88f, 0.92f, 1);
        colors.yellow = accent; // Iris active button and tag fill
        colors.lavender = iris::Color(0.52f, 0.51f, 0.78f, 1);
        colors.disabledField = colors.lavender * 0.22f + colors.panel * 0.78f;
    }

    inline constexpr const char* font = IFAP_DATA_DIR "/fonts/IBMPlexSans-Regular.ttf";
    inline constexpr const char* icons[] = {
        IFAP_DATA_DIR "/icons/nearest.png",
        IFAP_DATA_DIR "/icons/bilinear.png",
        IFAP_DATA_DIR "/icons/bicubic.png",
        IFAP_DATA_DIR "/icons/catmull.png",
        IFAP_DATA_DIR "/icons/lanczos.png",
        IFAP_DATA_DIR "/icons/usage.png",
        IFAP_DATA_DIR "/icons/alpha.png",
        IFAP_DATA_DIR "/icons/color.png",
    };
}
