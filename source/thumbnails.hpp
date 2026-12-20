#pragma once

#include "texture.hpp"
#include <iris/rect.hpp>
#include <array>
#include <future>

namespace ifap
{
    // One GPU atlas per browser. The indexer only appends within a directory.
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
        struct Job
        {
            size_t index = size_t(-1);
            std::future<std::unique_ptr<mango::image::Bitmap>> decode;
            std::unique_ptr<mango::image::Bitmap> ready;
        };
        std::array<Slot, across * across> slots {};
        std::array<Job, 2> jobs {};
        mango::ConcurrentQueue workers { "IFAP thumbnails" };
        size_t tick = 0;
        TextureHandle atlas = 0;

        static std::unique_ptr<mango::image::Bitmap> load(
            std::shared_ptr<mango::filesystem::Path> path, std::string name);
    public:
        void reset();
        bool update(VKRenderer& renderer, const TextureCache& cache, size_t first, size_t end);
        const iris::Rect* find(size_t index) const;
        TextureHandle texture() const { return atlas; }
    };
}
