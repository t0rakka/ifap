#include "thumbnails.hpp"
#include "render/vk/vk_renderer.hpp"
#include <algorithm>
#include <cstring>

namespace ifap
{
    using namespace mango;
    using namespace mango::image;

    std::unique_ptr<Bitmap> Thumbnails::load(std::shared_ptr<filesystem::Path> path, std::string name)
    {
        try
        {
            Buffer bytes;
            {
                std::lock_guard lock(filesystem_mutex);
                filesystem::File file(*path, name);
                ConstMemory data = file;
                bytes.append(data.address, data.size);
            }
            ImageDecoder decoder(bytes, name);
            auto header = decoder.header();
            if (!header || header.width <= 0 || header.height <= 0)
                return {};

            ImageDecodeOptions options;
            ConstMemory data = bytes;
            if (data.size >= 2 && data.address[0] == 0xff && data.address[1] == 0xd8 && !header.format.isFloat())
            {
                while (options.jpeg_idct_scale < 8 &&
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
            if (u64(w) * h * (fmt.bits / 8) > (512ull << 20))
                return {};
            Bitmap source(w, h, fmt);
            if (!decoder.decode(source, options))
                return {};

            // Bound the color conversion cost. Average four taps in linear light.
            const int size = std::min(side, std::max(w, h));
            const int tw = std::max(1, int(s64(w) * size / std::max(w, h)));
            const int th = std::max(1, int(s64(h) * size / std::max(w, h)));
            Bitmap samples(tw * 2, th * 2, fmt);
            for (int y = 0; y < samples.height; ++y)
            {
                const int sy = int((2LL * y + 1) * h / (2 * samples.height));
                for (int x = 0; x < samples.width; ++x)
                {
                    const int sx = int((2LL * x + 1) * w / (2 * samples.width));
                    std::memcpy(samples.address(x, y), source.address(sx, sy), fmt.bits / 8);
                }
            }
            Bitmap linear(samples.width, samples.height, full);
            linearize(linear, samples, header.color);
            Bitmap small(tw, th, full);
            for (int y = 0; y < th; ++y)
            {
                auto a = linear.address<float>(0, y * 2);
                auto b = linear.address<float>(0, y * 2 + 1);
                auto dst = small.address<float>(0, y);
                for (int x = 0; x < tw; ++x, a += 8, b += 8)
                    for (int c = 0; c < 4; ++c)
                        *dst++ = (a[c] + a[c+4] + b[c] + b[c+4]) * 0.25f;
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

    void Thumbnails::reset()
    {
        slots = {};
        for (auto& job : jobs)
        {
            job.index = size_t(-1);
            job.ready.reset();
        }
    }

    const iris::Rect* Thumbnails::find(size_t index) const
    {
        for (const auto& slot : slots)
            if (slot.index == index)
                return &slot.region;
        return nullptr;
    }

    bool Thumbnails::update(VKRenderer& renderer, const TextureCache& cache, size_t first, size_t end)
    {
        if (first == end)
            return false;
        if (!atlas)
            atlas = renderer.createTexture(across * side, across * side, PixelFormat::RGBA16F, nullptr);
        if (!atlas)
            return false;

        const ImageFileIndexer& files = cache;
        ++tick;
        for (auto& slot : slots)
            if (slot.index >= first && slot.index < end)
                slot.used = tick;

        bool pending = false;
        for (auto& job : jobs)
        {
            if (job.decode.valid())
            {
                if (job.decode.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                {
                    pending = true;
                    continue;
                }
                job.ready = job.decode.get();
            }
            if (job.index >= first && job.index < end)
            {
                auto slot = std::min_element(slots.begin(), slots.end(),
                    [](const Slot& a, const Slot& b) { return a.used < b.used; });
                const int n = int(slot - slots.begin());
                iris::Rect rect {};
                if (auto* image = job.ready.get())
                {
                    rect = { n % across * side, n / across * side, image->width, image->height };
                    TextureRegionUpload upload { rect.x, rect.y, rect.w, rect.h, image->image };
                    if (!renderer.uploadTextureRegions(atlas, PixelFormat::RGBA16F, &upload, 1))
                    {
                        pending = true;
                        continue;
                    }
                }
                *slot = { job.index, tick, rect };
            }
            job.ready.reset();
            job.index = size_t(-1);
            for (size_t i = first; i < end; ++i)
            {
                if (find(i) || std::any_of(jobs.begin(), jobs.end(), [i](const Job& j) { return j.index == i; }))
                    continue;
                job.index = i;
                auto task = std::make_shared<std::packaged_task<std::unique_ptr<Bitmap>()>>(
                    [path = cache.path(), name = files[i]] { return load(path, name); });
                job.decode = task->get_future();
                workers.enqueue([task] { (*task)(); });
                pending = true;
                break;
            }
        }
        return pending;
    }
}
