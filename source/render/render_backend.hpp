/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include "context.hpp"

#include <cstdint>
#include <vulkan/vulkan.h>

namespace ifap
{

    enum class TextureFilter
    {
        NEAREST,
        BILINEAR,
        BICUBIC,
        CATMULL_ROM,
        LANCZOS
    };

    enum class HistogramMode { Auto, Linear, Log };
    enum class AlphaMode { Auto, Straight, Premultiplied };

    struct Adjustments
    {
        float exposure = 0;
        float sharpen = 0;
        float headroom = 3;
        bool clipping = false;
    };

    struct ViewOptions
    {
        TextureFilter filter = TextureFilter::BILINEAR;
        AlphaMode alpha = AlphaMode::Auto;
        bool blend = true;
        bool mask = false;
        bool actualSize = false;
        int quarterTurns = 0; // Clockwise, relative to EXIF.
        bool mirrorX = false;
        bool mirrorY = false;
        uint64_t exposureId = 1;
        bool autoExposure = false;
        bool meterPending = true;

        void setExposureMode(bool automatic, bool detect = false)
        {
            ++exposureId;
            autoExposure = automatic;
            meterPending = automatic || detect;
            adjustments.exposure = 0;
        }

        void resetOrientation()
        {
            quarterTurns = 0;
            mirrorX = mirrorY = false;
        }
        Adjustments adjustments;
        HistogramMode histogramMode = HistogramMode::Auto;
    };

    enum class PixelFormat
    {
        RGBA8_UNORM,
        RGBA8_SRGB,
        RGBA16F,
        RGBA32F,
    };

    using TextureHandle = uint64_t;

    // Map display coordinates back to stored pixels. Swap first, then reflect.
    struct Orientation
    {
        bool transpose = false;
        bool flipX = false;
        bool flipY = false;

        constexpr Orientation rotated(int turns, bool mirrorX = false, bool mirrorY = false) const
        {
            Orientation result = *this;
            // A clockwise turn maps (u, v) to (v, 1-u) before the EXIF mapping.
            for (int i = 0; i < turns; ++i)
            {
                bool& flip = result.transpose ? result.flipX : result.flipY;
                flip = !flip;
                result.transpose = !result.transpose;
            }
            // Screen-axis reflections precede the mapping to stored pixels.
            result.flipX ^= result.transpose ? mirrorY : mirrorX;
            result.flipY ^= result.transpose ? mirrorX : mirrorY;
            return result;
        }
    };

    struct GpuTexture
    {
        TextureHandle handle = 0;
        int width = 0;
        int height = 0;
        int sample_width = 0;
        int sample_height = 0;
        PixelFormat format = PixelFormat::RGBA8_UNORM;
        bool linear = false;
        bool needs_tonemap = false;

        explicit operator bool () const
        {
            return handle != 0;
        }
    };

    struct ImageDrawRequest
    {
        Orientation orientation;
        TextureHandle texture = 0;
        int width = 0;
        int height = 0;
        bool linear = false;
        bool needs_tonemap = false;

        float32x2 translate;
        float32x2 scale;

        bool showAlpha = false;
        bool checker = false;
        bool premultiplied = false;
        bool hasAlpha = false;
        float opacity = 1.0f;
        Adjustments adjustments;
        HistogramMode histogramMode = HistogramMode::Auto;
        uint64_t meterId = 0;
        bool forceMeter = false;
        VkRect2D tile {}; // temporary preview in an atlas page
        VkViewport histogram {};
        VkViewport viewport {};
        TextureFilter filter = TextureFilter::BILINEAR;
    };

    struct TextureRegionUpload
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        const void* pixels = nullptr;
    };

} // namespace ifap
