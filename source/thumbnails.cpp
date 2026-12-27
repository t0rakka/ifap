#include "thumbnails.hpp"
#include "render/vk/vk_renderer.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <thread>

namespace ifap
{
    using namespace mango;
    using namespace mango::image;

    Thumbnails::IdleImage Thumbnails::decodeIdle(const ImageSource& input, std::stop_token stop)
    {
        const auto& name = input.name;
        try
        {
            if (stop.stop_requested())
                return {};
            // Mapping may use a shared archive mapper. Release its lock before
            // decoding and keep the mapping alive for the lifetime of the decoder.
            // Wait for the lock: several idle jobs can map at once, and a failed
            // try would drop the thumbnail instead of retrying it.
            if (!input.path)
                return {};
            std::unique_lock lock(filesystem_mutex);
            // Navigation can cancel the job while another worker unpacks a
            // member. Check again before starting another expensive map.
            if (stop.stop_requested())
                return {};
            filesystem::File file(*input.path, input.member());
            lock.unlock();
            if (stop.stop_requested())
                return {};
            ConstMemory data = file;
            ImageDecoder decoder(data, name);
            std::stop_callback cancel(stop, [&] { decoder.cancel(); });
            auto header = decoder.header();
            if (!header || header.width <= 0 || header.height <= 0)
                return {};

            const auto orientation = readOrientation(decoder);
            ImageDecodeOptions options;
            options.multithread = false;
            auto ext = detectImageFormatExtension(data);
            if (ext.empty())
                ext = mango::toLower(filesystem::getExtension(name));
            const bool jpeg = ext == ".jpg";
            const bool gainMap = (jpeg || ext == ".avif") && header.format.isFloat();
            if (jpeg && !header.format.isFloat())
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
            if (stop.stop_requested() || u64(w) * h * (fmt.bits / 8) > (192ull << 20))
                return {};
            Bitmap source(w, h, fmt);
            if (stop.stop_requested() || !decoder.decode(source, options) || stop.stop_requested())
                return {};

            // Bound the color conversion cost. Average four taps in linear light.
            const int size = std::min(side, std::max(w, h));
            int tw = std::max(1, int(s64(w) * size / std::max(w, h)));
            int th = std::max(1, int(s64(h) * size / std::max(w, h)));
            if (orientation.transpose)
            {
                std::swap(tw, th);
                std::swap(header.width, header.height);
            }
            Bitmap samples(tw * 2, th * 2, fmt);
            for (int y = 0; y < samples.height; ++y)
            {
                if (stop.stop_requested())
                    return {};
                const int v = int((2LL * y + 1) * (orientation.transpose ? w : h) / (2 * samples.height));
                for (int x = 0; x < samples.width; ++x)
                {
                    const int u = int((2LL * x + 1) * (orientation.transpose ? h : w) / (2 * samples.width));
                    int sx = orientation.transpose ? v : u;
                    int sy = orientation.transpose ? u : v;
                    if (orientation.flipX) sx = w - 1 - sx;
                    if (orientation.flipY) sy = h - 1 - sy;
                    std::memcpy(samples.address(x, y), source.address(sx, sy), fmt.bits / 8);
                }
            }
            // Idle thumbnails have no source VkImage. Apply the profile only
            // to the sampled pixels, before filtering in linear light.
            const bool associated = header.premultiplied || header.format.isPreMultiplied();
            ColorInfo color = header.color;
            const auto icc = decoder.icc();
            if (icc.size && !gainMap && transformToSRGB(samples, icc, associated))
            {
                color = {};
                color.primaries = ColorPrimaries::BT709;
                color.transfer = TransferFunction::sRGB;
            }
            Bitmap linear(samples.width, samples.height, full);
            linearize(linear, samples, color);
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
            const auto transfer = header.color.transfer;
            const bool hdr = header.format.isFloat() || header.linear ||
                transfer == TransferFunction::PQ || transfer == TransferFunction::HLG;
            auto details = decoder.inspect();
            details.format = formatDisplayName(ext);
            return { std::move(result), header.width, header.height, hdr, imageBadges(details) };
        }
        catch (const std::exception& e)
        {
            printLine(Print::Warning, "Thumbnail {}: {}", name, e.what());
            return {};
        }
    }

    size_t Thumbnails::idleLimit()
    {
        const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
        if (cores >= 12)
            return 4;
        if (cores >= 8)
            return 2;
        return 1;
    }

    bool Thumbnails::idleBusy(size_t index) const
    {
        // Cancelled jobs still count against concurrency while draining,
        // but their indices may already refer to a different folder.
        for (const auto& job : idleJobs)
            if (!job.stop.stop_requested() && job.index == index)
                return true;
        return false;
    }

    void Thumbnails::interrupt()
    {
        for (auto& job : idleJobs)
            job.stop.request_stop();
        idleUploads.clear();
        idleCursor = listCursor = 0;
        badgesChanged = false;
    }

    bool Thumbnails::warm(VKRenderer& renderer, const TextureCache& cache, size_t selected, const std::vector<size_t>& visible)
    {
        if (!pending.empty())
            return false;
        const ImageFileIndexer& files = cache;
        if (selected >= files.size())
            return false;
        // List and View can sit idle before Grid has created the atlas.
        if (pages.empty() && !grow(renderer))
            return false;

        auto freeSlot = [&]() -> size_t
        {
            auto slot = std::find_if(slots.begin(), slots.end(),
                [](const Slot& s) { return s.index == size_t(-1); });
            return slot == slots.end() ? slots.size() : size_t(slot - slots.begin());
        };

        auto publish = [&](IdleUpload& upload) -> int
        {
            // 1 stored, 0 retry later, -1 atlas cannot take the tile.
            if (!upload.image.bitmap || find(upload.index) || cache.peekTask(upload.index))
                return 1;
            size_t n = freeSlot();
            if (n == slots.size())
            {
                if (!grow(renderer))
                    return -1;
                n = freeSlot();
            }
            auto r = cell(n);
            r.w = upload.image.bitmap->width;
            r.h = upload.image.bitmap->height;
            TextureRegionUpload region { r.x, r.y, r.w, r.h, upload.image.bitmap->image };
            if (!renderer.uploadTextureRegions(pages[n / capacity], PixelFormat::RGBA16F, &region, 1))
                return 0;
            if (upload.image.badges.rows() && std::find(visible.begin(), visible.end(), upload.index) != visible.end())
                badgesChanged = true;
            store(n, { upload.index, ++tick, r, upload.image.width, upload.image.height, upload.image.hdr, std::move(upload.image.badges) });
            printLine(Print::Info, "[idle] {}", files[upload.index]);
            return 1;
        };

        for (size_t i = 0; i < idleJobs.size(); )
        {
            auto& job = idleJobs[i];
            if (job.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            {
                ++i;
                continue;
            }
            IdleUpload upload { job.index, job.result.get() };
            const bool keep = upload.image.bitmap && !job.stop.stop_requested();
            idleJobs.erase(idleJobs.begin() + i);
            if (keep)
                idleUploads.push_back(std::move(upload));
        }

        // Keep completed bitmaps across polls if Vulkan staging is busy.
        // Drain them before scheduling any more work.
        while (!idleUploads.empty())
        {
            const int stored = publish(idleUploads.front());
            if (stored == 0)
                return true;
            if (stored < 0)
            {
                idleUploads.clear();
                return !idleJobs.empty();
            }
            idleUploads.erase(idleUploads.begin());
        }

        // Walk outward from the selection in Grid, List, and View. Bound the
        // search even for folders with thousands of unsupported files.
        const size_t limit = std::min(idleLimit(), pageLimit * capacity - locations.size());
        while (idleJobs.size() < limit && (listCursor < visible.size() || idleCursor < pageLimit * capacity * 2))
        {
            // Sorted List rows need not be near the selection in file order.
            size_t index;
            if (listCursor < visible.size())
            {
                index = visible[listCursor++];
            }
            else
            {
                const size_t distance = idleCursor / 2 + 1;
                const bool previous = (idleCursor++ % 2) != 0;
                if (previous && distance > selected)
                    continue;
                index = previous ? selected - distance : selected + distance;
            }
            if (index >= files.size() || find(index) || cache.peekTask(index) || idleBusy(index))
                continue;
            IdleJob job;
            job.index = index;
            auto task = std::make_shared<std::packaged_task<IdleImage()>>(
                [input = files.source(index), stop = job.stop.get_token()]() mutable {
                    // A completed future can sit unpolled while Grid is open.
                    // Release the worker's archive reference as soon as it exits.
                    auto source = std::move(input);
                    return decodeIdle(source, stop);
                });
            job.result = task->get_future();
            idleQueue.enqueue([task] { (*task)(); });
            idleJobs.push_back(std::move(job));
        }
        return !idleJobs.empty();
    }

    void Thumbnails::reset()
    {
        interrupt();
        std::fill(slots.begin(), slots.end(), Slot {});
        locations.clear();
        pending.clear();
    }

    void Thumbnails::remap(const IndexRemap& map)
    {
        interrupt(); // Discard outstanding results under their old indices.
        locations.clear();
        for (auto& slot : slots)
        {
            slot.index = map[slot.index];
            if (slot.index == IndexRemap::removed)
                slot = {};
            else
                locations[slot.index] = &slot - slots.data();
        }
        map.apply(pending);
    }

    iris::Rect Thumbnails::cell(size_t n)
    {
        int i = int(n % capacity);
        return { i % across * side, i / across * side, side, side };
    }

    bool Thumbnails::grow(VKRenderer& renderer)
    {
        if (!pageLimit)
            pageLimit = renderer.localHeapBytes() >= (16ull << 30) ? 4 : 2;
        if (pages.size() >= pageLimit)
            return false;
        if (!pages.empty() && !scratch)
            scratch = renderer.createTexture(side, side, PixelFormat::RGBA16F, nullptr);
        auto page = (scratch || pages.empty()) ?
            renderer.createTexture(across * side, across * side, PixelFormat::RGBA16F, nullptr) : 0;
        if (!page)
        {
            pageLimit = pages.size();
            return false;
        }
        pages.push_back(page);
        slots.resize(pages.size() * capacity);
        printLine(Print::Info, "[atlas] {} of {} pages, {} slots", pages.size(), pageLimit, slots.size());
        return true;
    }

    void Thumbnails::store(size_t n, Slot tile)
    {
        locations.erase(slots[n].index);
        // Use original pixel count even for scaled JPEGs. Log weighting
        // favors expensive files without making gigapixel photos permanent.
        const double megapixels = double(tile.width) * tile.height / 1e6;
        tile.evictionWeight = 1.0 / (1.0 + std::log2(1.0 + megapixels));
        slots[n] = tile;
        locations[tile.index] = n;
    }

    size_t Thumbnails::victim() const
    {
        size_t best = slots.size();
        double worst = -1;
        for (size_t i = 0; i < slots.size(); ++i)
        {
            const auto& slot = slots[i];
            if (slot.index == size_t(-1))
                return i;
            if (slot.used == tick)
                continue;
            double distance = std::abs(double(slot.index) - double(center));
            double score = (distance + double(tick - slot.used)) * slot.evictionWeight;
            if (score > worst)
            {
                worst = score;
                best = i;
            }
        }
        return best;
    }

    void Thumbnails::promoteVisible(VKRenderer& renderer)
    {
        if (pages.size() < 2)
            return;
        size_t front = 0;
        for (size_t index = firstVisible; index < endVisible; ++index)
        {
            auto pos = locations.find(index);
            if (pos == locations.end() || pos->second < capacity)
                continue;
            while (front < capacity && slots[front].index >= firstVisible && slots[front].index < endVisible)
                ++front;
            if (front == capacity)
                break;
            size_t back = pos->second;
            auto a = cell(front), b = cell(back);
            renderer.swapTiles(pages.front(), a, pages[back / capacity], b, scratch);
            std::swap(slots[front], slots[back]);
            auto relocate = [&](size_t n, iris::Rect r)
            {
                auto& slot = slots[n];
                slot.region.x = r.x;
                slot.region.y = r.y;
                if (slot.index != size_t(-1))
                    locations[slot.index] = n;
            };
            relocate(front++, a);
            relocate(back, b);
        }
    }

    const ImageBadges* Thumbnails::badges(size_t index) const
    {
        auto it = locations.find(index);
        return it == locations.end() ? nullptr : &slots[it->second].badges;
    }

    const iris::Rect* Thumbnails::find(size_t index) const
    {
        auto it = locations.find(index);
        return it == locations.end() ? nullptr : &slots[it->second].region;
    }

    bool Thumbnails::preview(size_t index, ImageDrawRequest& request, size_t count, int direction, size_t limit) const
    {
        auto it = locations.find(index);
        // Only View can show a nearby frame. List must match the selected name.
        if (limit > 1 && (it == locations.end() || !slots[it->second].region.w))
        {
            for (auto candidate = locations.begin(); candidate != locations.end(); ++candidate)
            {
                size_t i = candidate->first;
                if (i >= count || !slots[candidate->second].region.w)
                    continue;
                size_t distance = direction < 0 ? (i + count - index) % count : (index + count - i) % count;
                if (distance < limit)
                {
                    limit = distance;
                    it = candidate;
                }
            }
        }
        if (it == locations.end())
            return false;
        const auto& slot = slots[it->second];
        const auto& r = slot.region;
        if (!r.w)
            return false;
        request.texture = pages[it->second / capacity];
        request.tile = { { r.x, r.y }, { u32(r.w), u32(r.h) } };
        request.width = slot.width;
        request.height = slot.height;
        request.needs_tonemap = slot.hdr;
        request.hasAlpha = true;
        request.premultiplied = false;
        return true;
    }

    bool Thumbnails::update(VKRenderer& renderer, TextureCache& cache, size_t selected, size_t first, size_t end, size_t columns)
    {
        firstVisible = first;
        endVisible = end;
        center = first < end ? first + (end - first) / 2 : selected;
        cache.setGridCenter(center);
        // Queue indices in every mode. The atlas can retain a tile after
        // the full-resolution image is evicted without keeping it alive.
        for (size_t index : cache.takeDecoded())
        {
            if (auto* tile = find(index); !tile || !tile->w)
                pending.push_back(index);
            else if (auto task = cache.peekTask(index))
            {
                // A full decode can supersede an idle thumbnail without redrawing it.
                slots[locations.at(index)].badges = task->badges;
                task->thumbnailPending = false;
            }
        }

        if (pages.empty() && (first < end || !pending.empty()))
            grow(renderer);
        if (pages.empty())
        {
            for (size_t index : pending)
                if (auto task = cache.peekTask(index))
                    task->thumbnailPending = false;
            pending.clear();
            return false;
        }

        ++tick;
        if (auto it = locations.find(selected); it != locations.end())
            slots[it->second].used = tick;
        // Keep both neighboring rows while prefetching so they cannot
        // repeatedly evict one another among expensive distant images.
        if (end - first + 2 * columns > slots.size())
            columns = 0;
        for (size_t k = 0; k < columns; ++k)
        {
            if (auto it = locations.find(end + k); it != locations.end())
                slots[it->second].used = tick;
            if (first > k)
                if (auto it = locations.find(first - k - 1); it != locations.end())
                    slots[it->second].used = tick;
        }
        bool missing = false;
        bool canQueue = true;
        for (size_t i = first; i < end; ++i)
        {
            if (auto it = locations.find(i); it != locations.end())
            {
                slots[it->second].used = tick;
                continue;
            }
            missing = true;
            if (auto task = cache.peekTask(i))
            {
                if (!task->isDecoding() && std::find(pending.begin(), pending.end(), i) == pending.end())
                    pending.push_back(i);
            }
            else if (canQueue)
                canQueue = cache.requestGridImage(i);
        }
        // Once visible images are ready, look one row each way. Never
        // displace full images or start a burst of speculative decodes.
        if (columns && !missing && pending.empty() && !cache.activeDecodeCount())
        {
            const ImageFileIndexer& files = cache;
            auto prefetch = [&](size_t i)
            {
                if (i >= files.size() || find(i))
                    return false;
                if (auto task = cache.peekTask(i))
                {
                    if (!task->isDecoding())
                        pending.push_back(i);
                    return true;
                }
                return cache.requestGridImage(i, true);
            };
            for (size_t k = 0; k < columns; ++k)
            {
                if (prefetch(end + k) || (first > k && prefetch(first - k - 1)))
                {
                    missing = true;
                    break;
                }
            }
        }
        // Texture creation submits a clear. Do it before beginFrame reserves
        // its timeline value, never while recording the frame.
        if (locations.size() + pending.size() > slots.size())
            grow(renderer);
        return missing;
    }

    bool Thumbnails::draw(VKRenderer& renderer, const TextureCache& cache)
    {
        if (pages.empty())
            return false;
        while (!pending.empty())
        {
            const size_t index = pending.back();
            auto task = cache.peekTask(index);
            auto* old = find(index);
            if (task)
                task->thumbnailPending = false;
            if (!task || task->isDecoding() || (old && old->w))
            {
                pending.pop_back();
                continue;
            }
            const size_t n = old ? locations.at(index) : victim();
            if (n == slots.size())
            {
                pending.pop_back();
                continue;
            }

            iris::Rect region {};
            const auto& image = task->texture;
            if (task->gpu_texture_ready && image.handle)
            {
                const int longest = std::max({side, image.sample_width, image.sample_height});
                region = cell(n);
                region.w = std::max(1, int(s64(image.sample_width) * side / longest));
                region.h = std::max(1, int(s64(image.sample_height) * side / longest));
                if (!renderer.drawThumbnail(pages[n / capacity], image.handle, region,
                                            task->header_ready.load() && task->premultiplied, task->orientation))
                {
                    task->thumbnailPending = true;
                    break;
                }
            }
            store(n, { index, tick, region, image.width, image.height, image.needs_tonemap, task->badges });
            pending.pop_back();
        }
        promoteVisible(renderer);
        return !pending.empty();
    }
}
