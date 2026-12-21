#include "thumbnails.hpp"
#include "render/vk/vk_renderer.hpp"
#include <algorithm>
#include <cstring>

namespace ifap
{
    using namespace mango;
    using namespace mango::image;

    std::unique_ptr<Bitmap> Thumbnails::decodeIdle(std::shared_ptr<filesystem::Path> path,
                                                    std::string name, std::stop_token stop)
    {
        try
        {
            if (stop.stop_requested())
                return {};
            // Mapping may use a shared archive mapper. Release its lock before
            // decoding and keep the mapping alive for the lifetime of the decoder.
            std::unique_lock lock(filesystem_mutex, std::try_to_lock);
            if (!lock || !path)
                return {};
            filesystem::File file(*path, name);
            lock.unlock();
            if (stop.stop_requested())
                return {};
            ConstMemory data = file;
            ImageDecoder decoder(data, name);
            std::stop_callback cancel(stop, [&] { decoder.cancel(); });
            auto header = decoder.header();
            if (!header || header.width <= 0 || header.height <= 0)
                return {};

            ImageDecodeOptions options;
            options.multithread = false;
            if (data.size >= 2 && data.address[0] == 0xff && data.address[1] == 0xd8 && !header.format.isFloat())
            {
                const auto info = decoder.inspect();
                // Reduced IDCT is for 8-bit DCT JPEGs. Progressive decoding
                // still stores full-resolution coefficients.
                if (info.progressive == InspectTriState::Yes && u64(header.width) * header.height > (32ull << 20))
                    return {};
                while (info.bit_depth == 8 && info.lossless == InspectTriState::No &&
                       options.jpeg_idct_scale < 8 &&
                       std::max(header.width, header.height) >= side * 2 * options.jpeg_idct_scale)
                    options.jpeg_idct_scale *= 2;
            }
            const int factor = options.jpeg_idct_scale;
            const int w = (header.width - 1) / factor + 1;
            const int h = (header.height - 1) / factor + 1;
            const Format half(64, Format::FLOAT16, Format::RGBA, 16, 16, 16, 16);
            const Format full(128, Format::FLOAT32, Format::RGBA, 32, 32, 32, 32);
            const Format rgba(32, Format::UNORM, Format::RGBA, 8, 8, 8, 8);
            const Format fmt = header.format.isFloat() || header.format.bits > 32 ? half : rgba;
            if (u64(w) * h * (fmt.bits / 8) > (192ull << 20))
                return {};
            Bitmap source(w, h, fmt);
            if (stop.stop_requested() || !decoder.decode(source, options) || stop.stop_requested())
                return {};

            // Bound the color conversion cost. Average four taps in linear light.
            const int size = std::min(side, std::max(w, h));
            const int tw = std::max(1, int(s64(w) * size / std::max(w, h)));
            const int th = std::max(1, int(s64(h) * size / std::max(w, h)));
            Bitmap samples(tw * 2, th * 2, fmt);
            for (int y = 0; y < samples.height; ++y)
            {
                if (stop.stop_requested())
                    return {};
                const int sy = int((2LL * y + 1) * h / (2 * samples.height));
                for (int x = 0; x < samples.width; ++x)
                {
                    const int sx = int((2LL * x + 1) * w / (2 * samples.width));
                    std::memcpy(samples.address(x, y), source.address(sx, sy), fmt.bits / 8);
                }
            }
            Bitmap linear(samples.width, samples.height, full);
            linearize(linear, samples, header.color);
            const bool associated = header.premultiplied || header.format.isPreMultiplied();
            Bitmap small(tw, th, full);
            for (int y = 0; y < th; ++y)
            {
                auto a = linear.address<float>(0, y * 2);
                auto b = linear.address<float>(0, y * 2 + 1);
                auto dst = small.address<float>(0, y);
                for (int x = 0; x < tw; ++x, a += 8, b += 8)
                {
                    const float alpha = a[3] + a[7] + b[3] + b[7];
                    for (int c = 0; c < 3; ++c)
                    {
                        const float sum = associated ? a[c] + a[c+4] + b[c] + b[c+4]
                            : a[c]*a[3] + a[c+4]*a[7] + b[c]*b[3] + b[c+4]*b[7];
                        *dst++ = sum / std::max(alpha, 1e-6f);
                    }
                    *dst++ = alpha * 0.25f;
                }
            }
            auto result = std::make_unique<Bitmap>(tw, th, half, tw * 8);
            result->blit(0, 0, small);
            return result;
        }
        catch (const std::exception& e)
        {
            printLine(Print::Warning, "Thumbnail {}: {}", name, e.what());
            return {};
        }
    }

    void Thumbnails::interrupt()
    {
        idleStop.request_stop();
        idleCursor = 0;
    }

    bool Thumbnails::warm(VKRenderer& renderer, const TextureCache& cache, size_t selected)
    {
        if (!atlas || !pending.empty())
            return false;
        const ImageFileIndexer& files = cache;
        if (selected >= files.size())
            return false;

        auto slot = std::find_if(slots.begin(), slots.end(),
            [](const Slot& s) { return s.index == size_t(-1); });
        if (slot == slots.end())
            return false;

        if (idleResult.valid())
        {
            if (idleResult.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return true;
            auto image = idleResult.get();
            if (image && !idleStop.stop_requested() && !find(idleIndex) && !cache.peekTask(idleIndex))
            {
                const int n = int(slot - slots.begin());
                iris::Rect r { n % across * side, n / across * side, image->width, image->height };
                TextureRegionUpload upload { r.x, r.y, r.w, r.h, image->image };
                if (renderer.uploadTextureRegions(atlas, PixelFormat::RGBA16F, &upload, 1))
                {
                    *slot = { idleIndex, ++tick, r };
                    printLine(Print::Info, "[idle] {}", files[idleIndex]);
                }
                else
                {
                    --idleCursor;
                    return true;
                }
                if (std::next(slot) == slots.end())
                    return false;
            }
        }

        // Walk outward from the selection. Bound the search even for folders
        // with thousands of unsupported or oversized files.
        while (idleCursor < slots.size() * 2)
        {
            const size_t distance = idleCursor / 2 + 1;
            const bool previous = (idleCursor++ % 2) != 0;
            if (previous && distance > selected)
                continue;
            const size_t index = previous ? selected - distance : selected + distance;
            if (index >= files.size() || find(index) || cache.peekTask(index))
                continue;
            idleIndex = index;
            idleStop = std::stop_source();
            auto job = std::make_shared<std::packaged_task<std::unique_ptr<Bitmap>()>>(
                [path = cache.path(), name = files[index], stop = idleStop.get_token()] {
                    return decodeIdle(path, name, stop);
                });
            idleResult = job->get_future();
            idleQueue.enqueue([job] { (*job)(); });
            return true;
        }
        return false;
    }

    void Thumbnails::reset()
    {
        interrupt();
        slots = {};
        pending.clear();
    }

    void Thumbnails::remap(const IndexRemap& map)
    {
        interrupt(); // Discard the outstanding idle result under its old index.
        for (auto& slot : slots)
        {
            slot.index = map[slot.index];
            if (slot.index == IndexRemap::removed)
                slot = {};
        }
        map.apply(pending);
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
                if (!renderer.drawThumbnail(atlas, image.handle, region, task->header_ready.load() && task->premultiplied))
                    return true; // descriptor budget exhausted, continue next frame
            }
            *slot = { index, tick, region };
            pending.pop_back();
        }
        return false;
    }
}
