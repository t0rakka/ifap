/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include "context.hpp"
#include "image_badges.hpp"
#include "indexer.hpp"
#include "render/vk/vk_renderer.hpp"

#include <mango/core/buffer.hpp>
#include <mango/image/inspect.hpp>
#include <mango/vulkan/texture_decoder.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <unordered_map>
#include <vector>

namespace ifap
{
    using namespace mango;
    using namespace mango::filesystem;
    using namespace mango::image;

    inline Orientation readOrientation(ImageDecoder& decoder)
    {
        const auto data = decoder.exif();
        if (!data.size)
            return {};
        const auto code = Exif(data).Orientation;
        return {code >= 5 && code <= 8, code == 2 || code == 3 || code == 7 || code == 8,
                code == 3 || code == 4 || code == 6 || code == 7};
    }

    enum class PrepareState
    {
        Preparing,  // file read or decode in flight
        Ready,      // texture on the GPU
        Failed,
    };

    struct DecodeTask
    {
        // Captured on the UI thread at request time so the worker has a stable path to
        // open even if the user changes folder while this prepare is queued.
        ImageSource source;
        size_t index = 0; // UI thread only. Workers use the stable path and name.

        std::atomic<PrepareState> prepare_state { PrepareState::Preparing };

        // TextureDecoder handle while the decode is in flight (0 before decode() and
        // after the callback). The task's deleter cancels it.
        std::atomic<u64> decode_handle { 0 };

        // Header dimensions published by the worker right after decode() returns, so
        // the placeholder takes the image's aspect before the pixels arrive. Promoted
        // into `texture` on the UI thread.
        size_t file_bytes = 0;
        double read_ms = 0;
        ImageInspect details;
        Orientation orientation;
        bool premultiplied = false;
        bool hasAlpha = false;
        bool animated = false;
        int header_width = 0;
        int header_height = 0;
        std::atomic<bool> header_ready { false };

        // UI thread only.
        GpuTexture texture;
        ImageBadges badges;
        std::string iccDescription;
        std::string iccHandling;
        bool gpu_texture_ready = false;
        bool thumbnailPending = false;
        int present_settle_frames = 0;

        // The worker publishes the fitted texture size with header_ready.
        // The UI thread replaces the estimate with the allocation cost on completion.
        size_t fitted_bytes = 0;
        size_t image_bytes = 0;

        bool isDecoding() const
        {
            return prepare_state.load() == PrepareState::Preparing;
        }

        size_t estimatedBytes() const
        {
            if (image_bytes)
                return image_bytes;

            return header_ready.load() ? fitted_bytes : 0;
        }
    };

    class TextureCache
    {
    protected:
        VKRenderer& m_renderer;
        friend class AnimationPlayer;
        size_t m_playbackBytes = 0;
        const size_t m_budget;
        size_t m_gridCenter = 0;
        bool m_grid = false;
        std::function<void()> m_on_content_changed;
        std::function<bool()> m_should_abort;

        std::atomic<bool> m_shutdown { false };

        // Decodes every format into a VkImage: JPEG on Vulkan compute, the rest on
        // the CPU, colour conversion and downscaling included. process() runs from
        // update() on the UI thread, which owns the graphics queue.
        std::unique_ptr<mango::vulkan::TextureDecoder> m_decoder;

        // Callbacks fired since the last update(), so update() can report progress.
        int m_completed = 0;
        std::vector<size_t> m_decoded;

        // Only enforceMemoryBudget evicts by bytes. A second limit inside
        // insert() would discard a decode before the atlas can sample it.
        LRUCache<size_t, std::shared_ptr<DecodeTask>> m_cache { size_t(-1) };

        // Pinned overlay: the current image plus the prefetch window. Entries here
        // are never evicted. As navigation moves the window, entries that fall out
        // are migrated back into m_cache (still resident, now evictable) and ones
        // that enter are pulled out of m_cache. A task lives in exactly one store.
        std::unordered_map<size_t, std::shared_ptr<DecodeTask>> m_pinned;
        std::vector<size_t> m_pin_set;

        // Largest decoded/header footprint seen in the current folder. Drives the
        // live prefetch/inflight clamps; reset in setCurrentPath(). Atomic so the
        // file-read worker can bump it from a huge compressed size before header.
        std::atomic<size_t> m_typical_image_bytes { 0 };

        // Last Ready task chosen for painting. Survives budget eviction so hold-
        // to-scroll still has a mid-journey frame when the live index is gray.
        mutable std::shared_ptr<DecodeTask> m_display_holdout;

        ImageFileIndexer m_indexer;

        std::shared_ptr<Path> m_current_path;

        // File read lane: maps archive members or buffers loose files and hands data
        // to the decoder. One file at a time keeps spinning disks sequential.
        std::thread m_worker;
        std::mutex m_worker_mutex;
        std::condition_variable m_worker_cv;
        bool m_worker_running = true;
        std::deque<std::shared_ptr<DecodeTask>> m_worker_jobs;

        // Texture handles released by tasks on any thread, destroyed on the UI thread
        // once the GPU no longer references them. Bytes are tracked separately because
        // a dropped DecodeTask no longer appears in residentBytes() while its VkImage
        // can sit here for several frames (tryDestroy waits on the timeline) — that
        // hole was letting extreme/ ramp to 60+ GB.
        struct PendingDestroy
        {
            TextureHandle handle = 0;
            size_t bytes = 0;
        };
        std::mutex m_gpu_destroy_mutex;
        std::deque<PendingDestroy> m_gpu_destroy_queue;
        std::atomic<size_t> m_pending_destroy_bytes { 0 };

        // One shared 1x1 placeholder texture, reused by every not-yet-ready image.
        TextureHandle m_placeholder = 0;

        int m_prefetch_direction = 1;

        // Partial reads use full names because removing a file shifts later indices.
        // The worker stashes a prefix when a chunked read is abandoned, and the next
        // prepare for that file picks it up. Bounded so fast scrolling cannot retain
        // an unbounded number of huge half-read buffers.
        struct PartialFileRead
        {
            std::unique_ptr<Buffer> buffer;
            size_t bytes = 0;
        };

        // Guarded by m_worker_mutex. A read already in flight during a
        // folder change must not repopulate the new folder's cache.
        size_t m_readGeneration = 0;
        std::unordered_map<std::string, PartialFileRead> m_partial_reads;

        void stashPartialRead(size_t generation, const std::string& key, std::unique_ptr<Buffer> buffer, size_t bytes);
        PartialFileRead takePartialRead(const std::string& key);
        void clearPartialReads();

        std::shared_ptr<DecodeTask> makeTask();
        void releaseTask(DecodeTask* task);
        void enqueuePrepare(std::shared_ptr<DecodeTask> task, bool front);
        void abortNonPriorityWork(size_t priority_index);
        void cancelStaleDecodes(size_t priority_index);

        // Pinned-overlay helpers (see m_pinned).
        bool isPinIndex(size_t index) const;
        std::shared_ptr<DecodeTask> lookupTask(size_t index);
        void storeTask(size_t index, const std::shared_ptr<DecodeTask>& task, bool pin_overlay = false);
        void repin(size_t priority_index, bool prefetch = true);
        void forEachTask(const std::function<void(size_t, std::shared_ptr<DecodeTask>&)>& fn);

        void clearIndexedTasks();
        void workerThreadMain();
        void runPrepare(const std::shared_ptr<DecodeTask>& task, size_t generation);
        void onDecoded(const std::weak_ptr<DecodeTask>& weak, const mango::vulkan::TextureResult& result);
        void drainGpuDestroys(bool force = false);
        void queueGpuDestroy(TextureHandle handle, size_t bytes);
        // UI thread only: wait out the timeline and free now (eviction under pressure).
        void reclaimTaskGpu(DecodeTask& task);
        void promoteHeader(DecodeTask& task);
        size_t countActiveDecodes() const;
        void tickPrefetch(size_t priority_index);
        bool isAborting() const;

        // Memory budget: clamp live window to m_budget.
        size_t prefetchLimit() const;
        size_t inflightLimit() const;
        size_t taskCost(const DecodeTask& task) const;
        size_t residentBytes() const;
        size_t pendingDestroyBytes() const;
        size_t pressureBytes() const;
        void observeImageBytes(size_t bytes);
        // keep_index: never drop this pin (visible / just-finished). size_t(-1) = cache only.
        void enforceMemoryBudget(size_t keep_index, size_t reserve = 0);

    public:
        explicit TextureCache(VKRenderer& renderer,
                              std::function<void()> on_content_changed = {},
                              std::function<bool()> should_abort = {});
        ~TextureCache();

        void shutdown();

        operator const ImageFileIndexer& () const;

        std::shared_ptr<mango::filesystem::Path> path() const { return m_current_path; }
        FolderStats folderStats(const std::string& name)
        {
            return m_indexer.folderStats(m_current_path, name, m_on_content_changed);
        }
        IndexRemap forget(const std::set<size_t>& indices);
        size_t setCurrentPath(const std::string& name, IndexOptions options, std::shared_ptr<Path> base = {});
        // priority: pin window + front-of-queue. abort_others: cancel sibling in-flight
        // prepares (tap / settle). Hold-to-scroll passes false so Ready frames keep
        // landing on the trail while the title index races ahead.
        std::shared_ptr<DecodeTask> getTexture(size_t index, bool priority = false, bool abort_others = true);
        void setPrefetchDirection(int direction);
        std::shared_ptr<DecodeTask> peekTask(size_t index) const;
        std::vector<size_t> takeDecoded() { return std::exchange(m_decoded, {}); }
        void setGridCenter(size_t index) { m_gridCenter = index; }
        bool requestGridImage(size_t index, bool speculative = false);
        size_t activeDecodeCount() const { return countActiveDecodes(); }
        size_t maxInflightDecodes() const { return inflightLimit(); }

        // Paint helper: prefer `index` when Ready, else walk the scroll trail
        // (opposite of scroll_direction) for the nearest Ready texture. Lets hold-
        // to-scroll show mid-journey frames while the live index catches up.
        std::shared_ptr<DecodeTask> findDisplayTask(size_t index, int scroll_direction) const;

        bool update(size_t priority_index, const std::shared_ptr<DecodeTask>& priority_task = {}, bool prefetch = true);

        // Owner thread: process() until every in-flight decode has fired its
        // callback. Used to keep a priority decode off the vsync present queue.
        void wait();
    };

} // namespace ifap
