#include "animation.hpp"
#include <stdexcept>

namespace ifap
{
    struct AnimationPlayer::Stream
    {
        enum State { Decoding, Ready, Failed };
        std::atomic<State> state {Decoding};
        std::atomic<bool> cancelled {false}, waiting {false};
        ImageSource source;
        std::unique_ptr<File> file;
        std::unique_ptr<ImageDecoder> decoder;
        std::vector<u8> pixels;
        std::vector<u8> display;
        bool associated = false;
        int width = 0, height = 0, frames = 0, index = 0;
        u64 delay = 0;

        void open()
        {
            {
                std::lock_guard lock(filesystem_mutex);
                file = std::make_unique<File>(*source.path, source.member());
            }
            ConstMemory data = *file;
            decoder = std::make_unique<ImageDecoder>(data, source.name);
            auto header = decoder->header();
            if (!header || header.width != width || header.height != height || header.frames < 2)
                throw std::runtime_error("Animation header changed");
            associated = header.premultiplied || header.format.isPreMultiplied();
            frames = header.frames;
            pixels.resize(size_t(width) * height * 4);
        }

        void next()
        {
            if (!file)
                open();

            // Some decoders consume a trailer on an extra decode call.
            // Restart at the advertised frame count without displaying it.
            if (!index && !decoder)
                decoder = std::make_unique<ImageDecoder>(*file, source.name);
            Surface canvas(width, height, Format(32, Format::UNORM, Format::RGBA, 8, 8, 8, 8),
                           size_t(width) * 4, pixels.data());
            const auto status = decoder->decode(canvas);
            if (!status)
                throw std::runtime_error(status.info);
            // Subsequent frames can blend with the decoder canvas. Keep it
            // in source space and color-correct only the upload copy.
            const auto icc = decoder->icc();
            if (icc.size)
            {
                display = pixels;
                Surface frame(width, height, canvas.format, canvas.stride, display.data());
                if (!transformToSRGB(frame, icc, associated))
                    display.clear();
            }
            else
                display.clear();
            delay = status.frame_delay_denominator > 0 && status.frame_delay_numerator > 0
                ? u64(status.frame_delay_numerator) * 1000000 / status.frame_delay_denominator : 0;
            if (index + 1 == frames && status.next_frame_index != 0)
                decoder.reset();
            if (!delay)
                delay = 10000;
            index = (index + 1) % frames;
        }
    };

    AnimationPlayer::AnimationPlayer(VKRenderer& renderer, TextureCache& cache, Window& window)
        : m_renderer(renderer), m_cache(cache), m_window(window)
    {
    }

    AnimationPlayer::~AnimationPlayer()
    {
        shutdown();
    }

    void AnimationPlayer::shutdown()
    {
        stop();
        m_worker.wait();
    }

    void AnimationPlayer::stop()
    {
        if (m_stream)
        {
            m_stream->cancelled = true;
            m_worker.cancel();
            const size_t bytes = size_t(m_stream->width) * m_stream->height * 4;
            for (auto handle : {m_front, m_back})
                if (handle)
                    m_cache.queueGpuDestroy(handle, bytes);
            m_cache.m_playbackBytes = 0;
            m_stream.reset();
        }
        m_task.reset();
        m_front = m_back = 0;
        m_deadline = 0;
        m_allocationRetries = 0;
        m_uploaded = false;
    }

    void AnimationPlayer::decode()
    {
        m_stream->state = Stream::Decoding;
        m_worker.enqueue([this, stream = m_stream] {
            try
            {
                stream->next();
                stream->state = Stream::Ready;
            }
            catch (const std::exception& e)
            {
                printLine(Print::Warning, "Animation {}: {}", stream->source.name, e.what());
                stream->state = Stream::Failed;
            }
            if (stream->waiting && !stream->cancelled)
                m_window.invalidate();
        });
    }

    u64 AnimationPlayer::update(const std::shared_ptr<DecodeTask>& task)
    {
        if (!task || !task->header_ready || !task->animated || !task->gpu_texture_ready)
        {
            if (m_stream || !m_task.expired())
                stop();
            return 0;
        }
        if (m_task.lock() != task)
        {
            stop();
            m_task = task;
            const int w = task->orientation.transpose ? task->header_height : task->header_width;
            const int h = task->orientation.transpose ? task->header_width : task->header_height;
            // Budget for the static poster and two RGBA8 playback textures.
            constexpr size_t bytesPerPixel = 3 * 4;
            if (w <= 0 || h <= 0 || std::max(w, h) > m_renderer.getMaxTextureDimension() ||
                u64(w) * h > m_cache.m_budget / bytesPerPixel)
                return 0;
            m_stream = std::make_shared<Stream>();
            m_stream->source = task->source;
            m_stream->width = w;
            m_stream->height = h;
            decode();
        }
        if (!m_stream)
            return 0;

        if (m_uploaded)
        {
            const u64 now = Time::us();
            if (now < m_deadline)
                return m_deadline;
            if (!m_renderer.isTextureUploadComplete(m_back))
                return now + 1000;

            std::swap(m_front, m_back);
            m_uploaded = false;
            // Accumulate deadlines to avoid drift, rebasing after a stall.
            if (!m_deadline || now - m_deadline >= m_duration)
                m_deadline = now;
            m_deadline += m_duration;
        }

        // Request a notification before checking readiness so completion
        // cannot race the window going to sleep.
        m_stream->waiting = true;
        const auto& s = *m_stream;
        if (s.state == Stream::Decoding)
            return 0;
        m_stream->waiting = false;
        if (s.state == Stream::Failed)
        {
            stop();
            m_task = task;
            return 0;
        }
        constexpr auto format = PixelFormat::RGBA8_SRGB;
        const TextureRegionUpload region {0, 0, s.width, s.height, s.display.empty() ? s.pixels.data() : s.display.data()};
        if (!m_back)
        {
            m_back = m_renderer.createTexture(s.width, s.height, format, region.pixels);
            if (!m_back)
            {
                // A busy staging ring is transient, persistent allocation
                // failures should fall back to the poster without spinning.
                if (++m_allocationRetries <= 4)
                    return Time::us() + 16000;
                stop();
                m_task = task;
                return 0;
            }
            m_allocationRetries = 0;
            m_cache.m_playbackBytes += s.pixels.size();
        }
        else if (!m_renderer.uploadTextureRegions(m_back, format, &region, 1))
            return Time::us() + 2000;
        m_uploaded = true;
        m_duration = s.delay;

        // Upload submission has copied the canvas into Vulkan staging.
        // Decode again while the back image waits for its deadline. On
        // flip the freed image can be filled immediately, with no extra
        // repaint for a decode that finished ahead of time.
        decode();
        return m_front ? m_deadline : Time::us() + 1000;
    }
}
