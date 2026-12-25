#pragma once

#include "texture.hpp"
#include <iris/rect.hpp>
#include <unordered_map>
#include <future>
#include <stop_token>

namespace ifap
{
    class Thumbnails
    {
        static constexpr int side = 128;
        static constexpr int across = 4096 / side;

    public:
        static constexpr int capacity = across * across;

    private:
        struct IdleImage
        {
            std::unique_ptr<mango::image::Bitmap> bitmap;
            int width, height;
            bool hdr;
            ImageBadges badges;
        };
        struct Slot
        {
            size_t index = size_t(-1);
            size_t used = 0;
            iris::Rect region {};
            int width = 0, height = 0; // original dimensions, before IDCT scaling
            bool hdr = false;
            ImageBadges badges;
            double evictionWeight = 1;
        };
        std::vector<Slot> slots;
        std::unordered_map<size_t, size_t> locations;
        std::vector<TextureHandle> pages;
        TextureHandle scratch = 0;
        size_t pageLimit = 0;
        size_t tick = 0;
        size_t firstVisible = 0, endVisible = 0, center = 0;
        bool grow(VKRenderer& renderer);
        size_t victim() const;
        void store(size_t n, Slot tile);
        void promoteVisible(VKRenderer& renderer);
        static iris::Rect cell(size_t n);
        std::vector<size_t> pending;

        // Speculative CPU decodes. The count follows the machine: 1 below 8
        // cores, 2 from 8, and 4 from 12. Workers never touch the atlas or
        // the texture cache.
        struct IdleJob
        {
            size_t index = 0;
            std::stop_source stop;
            std::future<IdleImage> result;
        };
        struct IdleUpload
        {
            size_t index = 0;
            IdleImage image;
        };
        size_t idleCursor = 0;
        size_t listCursor = 0;
        bool badgesChanged = false;
        std::vector<IdleJob> idleJobs;
        std::vector<IdleUpload> idleUploads;
        mango::ConcurrentQueue idleQueue { "iFap idle thumbnails" };
        static size_t idleLimit();
        bool idleBusy(size_t index) const;
        static IdleImage decodeIdle(
            const ImageSource& input, std::stop_token stop);

    public:
        void reset();
        void remap(const IndexRemap& map);
        void interrupt();
        bool warm(VKRenderer& renderer, const TextureCache& cache, size_t selected, const std::vector<size_t>& visible);
        bool takeBadgeChange() { return std::exchange(badgesChanged, false); }
        bool update(VKRenderer& renderer, TextureCache& cache, size_t selected, size_t first = 0, size_t end = 0, size_t columns = 0);
        bool draw(VKRenderer& renderer, const TextureCache& cache);
        const ImageBadges* badges(size_t index) const;
        const iris::Rect* find(size_t index) const;
        TextureHandle texture() const { return pages.empty() ? 0 : pages.front(); }
        bool preview(size_t index, ImageDrawRequest& request, size_t count, int direction, size_t limit) const;
    };
}
