#pragma once

#include "texture.hpp"
#include <iris/rect.hpp>
#include <array>

namespace ifap
{
    class Thumbnails
    {
        static constexpr int side = 256;
        static constexpr int across = 16;
        struct Slot
        {
            size_t index = size_t(-1);
            size_t used = 0;
            iris::Rect region {};
        };
        std::array<Slot, across * across> slots {};
        size_t tick = 0;
        TextureHandle atlas = 0;
        std::vector<size_t> pending;

    public:
        void reset();
        bool update(VKRenderer& renderer, TextureCache& cache, size_t first = 0, size_t end = 0);
        bool draw(VKRenderer& renderer, const TextureCache& cache);
        const iris::Rect* find(size_t index) const;
        TextureHandle texture() const { return atlas; }
    };
}
