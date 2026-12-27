#pragma once

#include <mango/image/inspect.hpp>
#include <mango/vulkan/texture_decoder.hpp>

namespace ifap
{
    // Kept with the atlas tile after its full-size texture has been evicted.
    struct ImageBadges
    {
        std::string blocks;
        std::string hdr;
        bool icc = false;

        int rows() const { return int(!blocks.empty()) + int(!hdr.empty()) + int(icc); }
    };

    ImageBadges imageBadges(const mango::image::ImageInspect& details,
                            const mango::vulkan::TextureReport* report = nullptr);
}
