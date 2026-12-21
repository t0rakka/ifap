#pragma once

#include "texture.hpp"
#include <iris/rect.hpp>
#include <array>
#include <future>
#include <stop_token>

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

        // Only one speculative CPU decode can be outstanding, even across
        // directory changes. Workers never touch the atlas or the texture cache.
        size_t idleCursor = 0;
        size_t idleIndex = 0;
        std::stop_source idleStop;
        std::future<std::unique_ptr<mango::image::Bitmap>> idleResult;
        mango::ConcurrentQueue idleQueue { "iFap idle thumbnails" };
        static std::unique_ptr<mango::image::Bitmap> decodeIdle(
            std::shared_ptr<mango::filesystem::Path> path, std::string name, std::stop_token stop);

    public:
        void reset();
        void remap(const IndexRemap& map);
        void interrupt();
        bool warm(VKRenderer& renderer, const TextureCache& cache, size_t selected);
        bool update(VKRenderer& renderer, TextureCache& cache, size_t first = 0, size_t end = 0);
        bool draw(VKRenderer& renderer, const TextureCache& cache);
        const iris::Rect* find(size_t index) const;
        TextureHandle texture() const { return atlas; }
    };
}
