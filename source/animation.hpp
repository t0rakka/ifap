#pragma once

#include "texture.hpp"
#include <mango/window/window.hpp>

namespace ifap
{
    // One active stream. DecodeTask keeps the static poster used by the atlas
    // and prefetch. Only the selected image owns playback resources.
    class AnimationPlayer
    {
        struct Stream;
        std::shared_ptr<Stream> m_stream;
        std::weak_ptr<DecodeTask> m_task;
        TextureHandle m_front = 0, m_back = 0;
        u64 m_deadline = 0, m_duration = 0;
        bool m_uploaded = false;
        int m_allocationRetries = 0;
        SerialQueue m_worker;
        VKRenderer& m_renderer;
        TextureCache& m_cache;
        Window& m_window;

        void decode();
        void stop();

    public:
        AnimationPlayer(VKRenderer& renderer, TextureCache& cache, Window& window);
        ~AnimationPlayer();
        void shutdown();
        // UI thread, before beginFrame. Returns the next absolute wake time
        // in microseconds, or zero when waiting for a worker notification.
        u64 update(const std::shared_ptr<DecodeTask>& task);
        TextureHandle texture() const { return m_front; }
    };
}
