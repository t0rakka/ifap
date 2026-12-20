#include "thumbnails.hpp"
#include "render/vk/vk_renderer.hpp"
#include <algorithm>

namespace ifap
{
    void Thumbnails::reset()
    {
        slots = {};
        pending.clear();
    }

    const iris::Rect* Thumbnails::find(size_t index) const
    {
        for (const auto& slot : slots)
            if (slot.index == index)
                return &slot.region;
        return nullptr;
    }

    bool Thumbnails::update(VKRenderer& renderer, TextureCache& cache, size_t first, size_t end)
    {
        // Queue indices in every mode. The atlas can retain a tile after
        // the full-resolution image is evicted without keeping it alive.
        for (size_t index : cache.takeDecoded())
            if (auto* tile = find(index); !tile || !tile->w)
                pending.push_back(index);

        if (!atlas && (first < end || !pending.empty()))
            atlas = renderer.createTexture(across * side, across * side, PixelFormat::RGBA16F, nullptr);
        if (!atlas)
            return false;

        ++tick;
        for (auto& slot : slots)
            if (slot.index >= first && slot.index < end)
                slot.used = tick;

        bool missing = false;
        bool canQueue = true;
        for (size_t i = first; i < end; ++i)
        {
            if (find(i))
                continue;
            missing = true;
            if (auto task = cache.peekTask(i))
            {
                if (!task->isDecoding() && std::find(pending.begin(), pending.end(), i) == pending.end())
                    pending.push_back(i);
            }
            else if (canQueue)
                canQueue = cache.requestGridImage(i);
        }
        return missing;
    }

    bool Thumbnails::draw(VKRenderer& renderer, const TextureCache& cache)
    {
        if (!atlas)
            return false;
        while (!pending.empty())
        {
            const size_t index = pending.back();
            auto task = cache.peekTask(index);
            auto* old = find(index);
            if (!task || task->isDecoding() || (old && old->w))
            {
                pending.pop_back();
                continue;
            }
            // Replace previous failures in place, otherwise use the oldest slot.
            auto slot = std::find_if(slots.begin(), slots.end(),
                [index](const Slot& s) { return s.index == index; });
            if (slot == slots.end())
                slot = std::min_element(slots.begin(), slots.end(),
                    [](const Slot& a, const Slot& b) { return a.used < b.used; });
            if (slot->used == tick && slot->index != index)
            {
                pending.pop_back();
                continue;
            }

            iris::Rect region {};
            const auto& image = task->texture;
            if (task->gpu_texture_ready && image.handle)
            {
                const int n = int(slot - slots.begin());
                const int longest = std::max({side, image.sample_width, image.sample_height});
                region = { n % across * side, n / across * side,
                           std::max(1, image.sample_width * side / longest),
                           std::max(1, image.sample_height * side / longest) };
                if (!renderer.drawThumbnail(atlas, image.handle, region))
                    return true; // descriptor budget exhausted, continue next frame
            }
            *slot = { index, tick, region };
            pending.pop_back();
        }
        return false;
    }
}
