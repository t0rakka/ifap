#pragma once

#include <algorithm>
#include <iris/widgets.hpp>

namespace ifap::theme
{
    // Linear RGB, relative to reference white. Keep the same accent in
    // the widgets and histogram on SDR and HDR surfaces.
    inline const iris::Color accent {0.80f, 0.648f, 0.004f, 1};
    inline const iris::Color sky {0.35f, 0.62f, 0.88f, 1};
    inline const iris::Color orchid {0.86f, 0.39f, 0.78f, 1};
    inline const iris::Color seafoam {0.25f, 0.82f, 0.61f, 1};
    inline const iris::Color green {0.12f, 0.94f, 0.28f, 1};
    inline const iris::Color butter {0.93f, 0.73f, 0.32f, 1};
    inline const iris::Color coral {0.95f, 0.42f, 0.34f, 1};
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
        colors.yellow = accent; // Tag fill and histogram reference
        colors.lavender = iris::Color(0.52f, 0.51f, 0.78f, 1);
        colors.disabledField = colors.lavender * 0.22f + colors.panel * 0.78f;
    }

    inline iris::Color buttonFace(iris::Widgets& ui, iris::Rect r, iris::Color tint, bool active, bool enabled)
    {
        const auto& c = ui.colors;
        const float strength = !enabled ? 0.025f : active ? 1.0f : ui.hot(r) ? 0.21f : 0.10f;
        const auto fill = c.panel * (1.0f - strength) + tint * strength;
        ui.canvas.draw(r, fill, std::max(1, ui.px(1)));
        return !enabled ? c.quiet : active ? c.ink : c.white;
    }

    inline void toggle(iris::Widgets& ui, iris::Rect r, std::string_view label, iris::Color tint,
                       bool active, bool enabled, int points = 12)
    {
        const auto text = buttonFace(ui, r, tint, false, enabled);
        const int size = ui.px(10);
        const int inset = std::max(1, ui.px(1));
        const int x = r.x + ui.px(6);
        const int y = r.y + (r.h - size) / 2;
        ui.canvas.draw({x, y, size, size}, ui.colors.ink);
        if (active && enabled)
            ui.canvas.draw({x + inset, y + inset, size - 2 * inset, size - 2 * inset}, green);
        const int offset = ui.px(22);
        ui.caption({r.x + offset, r.y, r.w - offset, r.h}, label, text, points);
    }

    inline void button(iris::Widgets& ui, iris::Rect r, std::string_view label, iris::Color tint,
                       bool active, bool enabled = true, int points = 12, int icon = -1)
    {
        const auto text = buttonFace(ui, r, tint, active, enabled);
        if (icon < 0)
        {
            ui.label(r.x + r.w / 2, r.y + r.h / 2, label, text, points, true);
            return;
        }

        const int inset = ui.px(2);
        const int size = r.h - 2 * inset;
        if (r.w >= r.h)
            ui.canvas.icon({r.x + inset, r.y + inset, size, size}, icon);
        const int offset = r.h + ui.px(5);
        ui.caption({r.x + offset, r.y, r.w - offset, r.h}, label, text, points);
    }

    inline constexpr const char* welcomeImage = "icons/ifap.jpg";
    inline constexpr const char* fontFile = "fonts/IBMPlexSans-Regular.ttf";
    // Each folder icon is followed by its prefiltered List version.
    enum class FolderIcon : size_t { Parent, Folder, Zip, SevenZip, Rar, Iso, Hbs };
    inline constexpr size_t folderIconBase = 8;
    inline constexpr const char* iconFiles[] = {
        "icons/nearest.png",
        "icons/bilinear.png",
        "icons/bicubic.png",
        "icons/catmull.png",
        "icons/lanczos.png",
        "icons/usage.png",
        "icons/alpha.png",
        "icons/color.png",
        "icons/parent.png", "icons/parent-small.png",
        "icons/folder.png", "icons/folder-small.png",
        "icons/zip.png", "icons/zip-small.png",
        "icons/7z.png", "icons/7z-small.png",
        "icons/rar.png", "icons/rar-small.png",
        "icons/iso.png", "icons/iso-small.png",
        "icons/hbs.png", "icons/hbs-small.png",
        "icons/blocks.png", "icons/hdr.png", "icons/icc.png",
    };
    inline constexpr size_t blocksIcon = std::size(iconFiles) - 3;
    inline constexpr size_t hdrIcon = blocksIcon + 1;
    inline constexpr size_t iccIcon = blocksIcon + 2;
}
