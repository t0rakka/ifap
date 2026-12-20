/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#include "app_view.hpp"

#include <string>
#include <filesystem>

namespace ifap
{

    AppView::AppView(Window& window, VKRenderer& renderer)
        : m_window(window)
        , m_renderer(renderer)
        , m_texture_cache(renderer,
            [this] { requestRedraw(); },
            [this] { return isExitRequested(); })
    {
        resetTransformation();
    }

    AppView::~AppView()
    {
        shutdown();
    }

    bool AppView::isExitRequested() const
    {
        if (m_shutdown)
        {
            return true;
        }

        // Abort background work only after the event loop has actually run. VulkanWindow
        // calls onFrame() from presentInitialFrame() before running is set, so treating
        // !isRunning() as exit there would abort the first image prepare/decode.
        return m_event_loop_running && !m_window.isRunning();
    }

    void AppView::shutdown()
    {
        if (m_shutdown)
        {
            return;
        }

        m_shutdown = true;
        m_browser.interruptIdle();
        m_texture_cache.shutdown();
    }

    void AppView::startup(std::string_view initial_path, bool debug)
    {
        m_left_time = 0;
        m_right_time = 0;
        setUsageGraph(debug);

        requestRedraw();
        if (initial_path.empty())
            mode(Mode::Grid);
        else
        {
            FileIndex index;
            index.emplace(std::string(initial_path));
            onDropFiles(index);
        }
    }

    void AppView::interruptIdle()
    {
        m_browser.interruptIdle();
        m_idleTimer = false;
        m_idleAfter = mango::Time::ms() + 500;
    }

    void AppView::warmGrid()
    {
        const ImageFileIndexer& files = m_texture_cache;
        if (m_browser.mode == Mode::Grid || files.isRunning() || m_awaiting_display || m_nav_pending ||
            m_nav_was_held || m_listKey != KEYCODE_NONE || m_mouse_translate.enable ||
            m_mouse_scale.enable || m_texture_cache.activeDecodeCount())
            return;

        const u64 now = mango::Time::ms();
        if (now >= m_idleAfter)
        {
            if (!m_browser.warmGrid(m_renderer, m_texture_cache))
                return;
            m_idleAfter = now + 50;
        }
        // The graph already drives its own timer. Don't replace its deadline.
        if (!m_debug)
        {
            m_idleTimer = true;
            m_window.requestFrameIn(double(m_idleAfter - now) / 1000.0);
        }
    }

    void AppView::commitNavigation(size_t index)
    {
        interruptIdle();
        const ImageFileIndexer& indexer = m_texture_cache;
        const size_t count = indexer.size();
        if (!count)
        {
            return;
        }

        if (m_browser.mode == Mode::List && index != m_current_index)
        {
            m_nav_direction = index < m_current_index ? -1 : 1;
            m_texture_cache.setPrefetchDirection(m_nav_direction);
        }
        m_current_index = modulo(index, count);
        m_nav_pending = false;
        m_pending_nav_index = m_current_index;
        m_last_nav_commit_ms = mango::Time::ms();

        // Hold-to-scroll: title index races ahead, but do not abort in-flight
        // prepares every latch — that left zero Ready frames for findDisplayTask
        // until key-up. Soft commit lets trail images land and paint mid-journey.
        const bool nav_held = m_browser.mode == Mode::View && (
            m_window.isKeyPressed(KEYCODE_LEFT) || m_window.isKeyPressed(KEYCODE_Q) ||
            m_window.isKeyPressed(KEYCODE_RIGHT) || m_window.isKeyPressed(KEYCODE_W));
        m_current_task = m_texture_cache.getTexture(m_current_index, true, /*abort_others=*/!nav_held);

        resetTransformation();
        m_awaiting_display = true;
    }

    void AppView::tryCommitNavigation(bool force)
    {
        if (!m_nav_pending)
        {
            return;
        }

        const u64 now = mango::Time::ms();
        const bool due = (now - m_last_nav_commit_ms) >= nav_latch_interval_ms;
        const bool quiet = (now - m_last_nav_input_ms) >= nav_latch_interval_ms;
        if (!force && !due && !quiet)
        {
            return;
        }

        if (m_pending_nav_index == m_current_index)
        {
            if (force || quiet)
            {
                m_nav_pending = false;
            }
            return;
        }

        commitNavigation(m_pending_nav_index);
    }

    void AppView::nextImage(int direction, bool latch)
    {
        if (!direction)
        {
            return;
        }

        const ImageFileIndexer& indexer = m_texture_cache;
        const size_t count = indexer.size();
        if (!count)
        {
            return;
        }

        m_nav_direction = direction;
        m_texture_cache.setPrefetchDirection(direction);
        m_last_nav_input_ms = mango::Time::ms();

        if (latch)
        {
            const size_t base = m_nav_pending ? m_pending_nav_index : m_current_index;
            m_pending_nav_index = modulo(base + direction, count);
            m_nav_pending = true;
            tryCommitNavigation(false);
        }
        else
        {
            const size_t index = modulo(m_current_index + direction, count);
            commitNavigation(index);
        }
    }

    void AppView::resetTransformation()
    {
        m_translate = float32x2(0.0f, 0.0f);
        m_scale = 1.0f;
    }

    float32x2 AppView::computeAspect() const
    {
        const auto view = viewport();
        int32x2 window_size(view.w, view.h);
        window_size.x = std::max(1, window_size.x);
        window_size.y = std::max(1, window_size.y);

        auto display = m_texture_cache.findDisplayTask(m_current_index, m_nav_direction);
        if (!display)
            display = m_current_task;

        int32x2 image_size;
        image_size.x = std::max(1, display ? display->texture.width : 1);
        image_size.y = std::max(1, display ? display->texture.height : 1);

        float32x2 aspect;
        aspect.x = float(window_size.x) / float(image_size.x);
        aspect.y = float(window_size.y) / float(image_size.y);

        if (aspect.x < aspect.y)
        {
            aspect.y = aspect.x / aspect.y;
            aspect.x = 1.0f;
        }
        else
        {
            aspect.x = aspect.y / aspect.x;
            aspect.y = 1.0f;
        }

        return aspect;
    }

    float32x2 AppView::computeTranslate() const
    {
        const auto view = viewport();
        int32x2 window_size(view.w, view.h);
        window_size.x = std::max(1, window_size.x);
        window_size.y = std::max(1, window_size.y);

        float dx = m_mouse_translate.delta.x / float(window_size.x) * 2.0f;
        float dy = m_mouse_translate.delta.y / float(window_size.y) * 2.0f;
        return float32x2(dx, dy);
    }

    float AppView::computeScale() const
    {
        const auto view = viewport();
        int32x2 window_size(view.w, view.h);
        window_size.y = std::max(1, window_size.y);

        float s = m_scale - m_scale * (m_mouse_scale.delta.y / float(window_size.y) * 4.0f);
        s = std::max(0.3f, s);
        return s;
    }

    ImageDrawRequest AppView::makeDrawRequest() const
    {
        float32x2 aspect = computeAspect();
        float32x2 scale = aspect * computeScale();
        float32x2 translate = m_translate + computeTranslate() / scale;

        ImageDrawRequest request;
        auto display = m_texture_cache.findDisplayTask(m_current_index, m_nav_direction);
        if (!display)
            display = m_current_task;
        if (display)
        {
            const GpuTexture& texture = display->texture;
            request.texture = texture.handle;
            request.width = texture.sample_width;
            request.height = texture.sample_height;
            request.linear = texture.linear;
            request.needs_tonemap = texture.needs_tonemap;
        }
        request.translate = translate;
        request.scale = scale;
        request.filter = m_texture_filter;

        return request;
    }

    void AppView::onClose()
    {
        shutdown();
    }

    void AppView::requestRedraw()
    {
        if (isExitRequested())
        {
            return;
        }

        m_window.invalidate();
        m_window.requestFrameIn(0);
    }

    void AppView::scheduleNextFrame()
    {
        if (isExitRequested())
        {
            return;
        }

        // Prefer an immediate wake so a finished decode is not delayed until the
        // next vsync; fall back to the refresh interval only as a heartbeat.
        m_window.requestFrameIn(0);
    }

    void AppView::setUsageGraph(bool enabled)
    {
        m_debug = enabled;
        m_debug_overlay.reset();
        m_debug_next_sample_ms = 0;
    }

    void AppView::updateUsageGraph()
    {
        const u64 now = mango::Time::ms();
        if (now >= m_debug_next_sample_ms)
        {
            m_debug_overlay.tick();
            m_debug_next_sample_ms = now + 1000 / WorkerUtilizationOverlay::kSampleHz;
        }
        // Avoid measuring the load of a continuous redraw loop on an idle image.
        m_window.requestFrameIn(double(m_debug_next_sample_ms - now) / 1000.0);
    }

    bool AppView::isContentDisplayed() const
    {
        if (!m_current_task)
        {
            return false;
        }

        const DecodeTask& task = *m_current_task;

        // Nothing more will arrive for a failed image; the placeholder is final.
        if (task.prepare_state == PrepareState::Failed)
        {
            return true;
        }

        if (task.prepare_state != PrepareState::Ready || !task.gpu_texture_ready)
        {
            return false;
        }

        if (!task.texture.handle || !m_renderer.isTextureLayoutReady(task.texture.handle))
        {
            return false;
        }

        if (task.present_settle_frames > 0)
        {
            return false;
        }

        return true;
    }

    bool AppView::needsContinuousUpdate() const
    {
        if (isExitRequested())
        {
            return false;
        }

        if (m_awaiting_display)
        {
            return true;
        }

        if (m_mouse_translate.enable || m_mouse_scale.enable)
        {
            return true;
        }

        if (m_window.isKeyPressed(KEYCODE_LEFT) || m_window.isKeyPressed(KEYCODE_Q) ||
            m_window.isKeyPressed(KEYCODE_RIGHT) || m_window.isKeyPressed(KEYCODE_W))
        {
            return true;
        }

        // Decodes in flight need no frames: the decoder's wake hook requests one
        // when a texture is ready.
        if (m_current_task && m_current_task->present_settle_frames > 0)
        {
            return true;
        }

        return false;
    }

    iris::Rect AppView::viewport() const
    {
        return m_browser.viewport(m_renderer.swapchainWidth(), m_renderer.swapchainHeight(), m_window.getContentScale());
    }

    void AppView::mode(Mode next, bool toggle)
    {
        interruptIdle();
        if (m_browser.mode == Mode::View)
            m_browser.selected = m_current_index;
        m_mouse_translate.end();
        m_mouse_scale.end();
        m_listKey = KEYCODE_NONE;
        m_nav_pending = false;
        if (toggle)
            m_browser.toggle();
        else
            m_browser.switchTo(next);
        if (m_browser.mode == Mode::List)
            m_texture_cache.setPrefetchDirection(m_nav_direction);
        if (m_browser.mode != Mode::Grid && m_current_index != m_browser.selected)
            commitNavigation(m_browser.selected);
        requestRedraw();
    }

    void AppView::onMouseMove(int x, int y)
    {
        const bool overControl = m_browser.tab() >= 0 || m_browser.filter() >= 0 || m_browser.overGraph();
        m_browser.point(x, y);
        if (overControl || m_browser.mode == Mode::Grid || m_browser.tab() >= 0 || m_browser.filter() >= 0 || m_browser.overGraph())
            requestRedraw();
        if (m_browser.mode != Mode::View)
            return;
        m_mouse_translate.update(x, y);
        m_mouse_scale.update(x, y);

        if (m_mouse_translate.enable || m_mouse_scale.enable)
        {
            requestRedraw();
        }
    }

    void AppView::onMouseClick(int x, int y, MouseButton button, int count)
    {
        interruptIdle();
        m_browser.point(x, y);
        if (button == MOUSEBUTTON_LEFT && count > 0)
        {
            if (int tab = m_browser.tab(); tab >= 0)
            {
                mode(Mode(tab));
                return;
            }
            if (m_browser.overGraph())
            {
                if (count == 1)
                    setUsageGraph(!m_debug);
                requestRedraw();
                return;
            }
            if (int filter = m_browser.filter(); filter >= 0)
            {
                m_texture_filter = TextureFilter(filter);
                requestRedraw();
                return;
            }
        }
        if (m_browser.mode != Mode::View)
        {
            if (button == MOUSEBUTTON_WHEEL)
            {
                m_browser.scroll(count);
                if (m_browser.mode == Mode::List && m_browser.selected != m_current_index)
                    commitNavigation(m_browser.selected);
            }
            if (button == MOUSEBUTTON_LEFT && count == 1)
                m_browser.toggleTag(m_browser.hit());
            requestRedraw();
            return;
        }
        if (count && !viewport().contains(x, y))
            return;
        if (!count && button == MOUSEBUTTON_LEFT && !m_mouse_translate.enable)
            return;
        switch (button)
        {
            case MOUSEBUTTON_LEFT:
                switch (count)
                {
                case 0:
                    m_translate += computeTranslate() / (computeAspect() * computeScale());
                    m_mouse_translate.end();
                    requestRedraw();
                    break;

                case 1:
                    m_mouse_translate.begin(x, y);
                    requestRedraw();
                    break;

                case 2:
                    m_window.toggleFullscreen();
                    break;

                default:
                    break;
                }
                break;

            case MOUSEBUTTON_RIGHT:
                if (count)
                {
                    m_mouse_scale.begin(x, y);
                    requestRedraw();
                }
                else
                {
                    m_scale = computeScale();
                    m_mouse_scale.end();
                    requestRedraw();
                }
                break;

            case MOUSEBUTTON_WHEEL:
                m_scale += count / 120.0f * m_scale / 6.0f;
                m_scale = std::max(0.3f, m_scale);
                requestRedraw();
                break;

            default:
                break;
        }
    }

    void AppView::stepList(Keycode code)
    {
        m_browser.step(code);
        if (m_browser.selected != m_current_index)
            commitNavigation(m_browser.selected);
    }

    void AppView::onKeyRelease(Keycode code)
    {
        if (code == m_listKey)
        {
            m_listKey = KEYCODE_NONE;
            requestRedraw();
        }
        if (code == KEYCODE_SPACE) m_spaceDown = false;
        if (code == KEYCODE_RETURN || code == KEYCODE_ENTER) m_enterDown = false;
        if (code == KEYCODE_DELETE) m_deleteDown = false;
    }

    void AppView::onKeyPress(Keycode code, u32 mask)
    {
        interruptIdle();
        if (m_browser.mode != Mode::View && code == KEYCODE_DELETE && (mask & KEYMASK_CONTROL))
        {
            if (m_deleteDown)
                return;
            m_deleteDown = true;
            if (m_browser.trashTagged(m_texture_cache))
            {
                m_nav_pending = false;
                m_current_task.reset();
                m_awaiting_display = false;
                m_current_index = 0;
                commitNavigation(m_browser.selected);
            }
            requestRedraw();
            return;
        }

        if (m_browser.mode != Mode::View)
        {
            switch (code)
            {
                case KEYCODE_LEFT: case KEYCODE_RIGHT: case KEYCODE_UP: case KEYCODE_DOWN:
                case KEYCODE_HOME: case KEYCODE_END: case KEYCODE_PAGE_UP: case KEYCODE_PAGE_DOWN:
                    if (m_browser.mode == Mode::Grid || code == m_listKey)
                        return;
                    m_listKey = KEYCODE_NONE;
                    if (code != KEYCODE_HOME && code != KEYCODE_END)
                    {
                        m_listKey = code;
                        m_listRepeatAt = mango::Time::ms() + repeat_treshold;
                    }
                    stepList(code);
                    requestRedraw();
                    return;
                case KEYCODE_Q: case KEYCODE_W:
                    return;
                default: break;
            }
        }
        switch (code)
        {
            case KEYCODE_BACKSPACE:
                if (m_browser.mode == Mode::View && !mask)
                    mode(Mode::Grid);
                break;
            case KEYCODE_G: mode(Mode::Grid); break;
            case KEYCODE_L: mode(Mode::List); break;
            case KEYCODE_TAB: mode(Mode((int(m_browser.mode) + 1) % 3)); break;
            case KEYCODE_ENTER: case KEYCODE_RETURN:
                if (!m_enterDown)
                {
                    m_enterDown = true;
                    mode(Mode::View, true);
                }
                break;
            case KEYCODE_V:
                mode(Mode::View);
                break;
            case KEYCODE_SPACE:
                if (!m_spaceDown && m_browser.mode != Mode::View)
                {
                    m_spaceDown = true;
                    m_browser.toggleTag(m_browser.selected);
                    if (m_browser.mode == Mode::List)
                    {
                        stepList(KEYCODE_DOWN);
                    }
                    requestRedraw();
                }
                break;
            case KEYCODE_ESC:
                shutdown();
                m_window.requestQuit();
                break;

            case KEYCODE_F11:
            case KEYCODE_F:
                m_window.toggleFullscreen();
                break;

            case KEYCODE_Q:
            case KEYCODE_LEFT:
                m_left_time = mango::Time::ms();
                nextImage(-1);
                requestRedraw();
                break;

            case KEYCODE_W:
            case KEYCODE_RIGHT:
                m_right_time = mango::Time::ms();
                nextImage(1);
                requestRedraw();
                break;

            case KEYCODE_1:
                m_texture_filter = TextureFilter::NEAREST;
                requestRedraw();
                break;
            case KEYCODE_2:
                m_texture_filter = TextureFilter::BILINEAR;
                requestRedraw();
                break;
            case KEYCODE_3:
                m_texture_filter = TextureFilter::BICUBIC;
                requestRedraw();
                break;

            case KEYCODE_B:
                m_alpha_blend = !m_alpha_blend;
                requestRedraw();
                break;

            default:
                break;
        }
    }

    void AppView::onDropFiles(const FileIndex& fileIndex)
    {
        interruptIdle();
        if (fileIndex.empty())
        {
            return;
        }

        auto& object = fileIndex[0];

        std::string name = object.name;
        std::error_code ec;
        if (!name.empty() && name.back() != '/' && name.back() != '\\' &&
            std::filesystem::is_directory(std::filesystem::path(std::u8string(name.begin(), name.end())), ec))
            name += '/';
        const size_t index = m_texture_cache.setCurrentPath(name);
        m_browser.reset(index == -1u ? 0 : index);
        m_current_task.reset();
        m_current_index = 0;
        m_awaiting_display = false;
        m_nav_pending = false;
        requestRedraw();
        if (index != -1u)
        {
            commitNavigation(index);
            m_window.dispatchFrame();
        }
        else
            mode(Mode::Grid);
    }

    void AppView::onResize(int width, int height)
    {
        MANGO_UNREFERENCED(width);
        MANGO_UNREFERENCED(height);

        // Do not touch GPU resources here. Wayland dispatches onResize from
        // dispatchPendingResize() before the swapchain extent is updated; rebuilding
        // the processing target against a stale extent crashes RADV. Swapchain-sized
        // resources are synced in VKRenderer::beginFrame() via ensureProcessingTarget()
        // after beginDraw() has acquired a correctly-sized image (same pattern as vkbasic's
        // onSwapchainResize, which is driven from beginDraw(), not Window::onResize).
    }

    void AppView::renderFrame()
    {
        if (m_browser.mode == Mode::View)
            m_browser.selected = m_current_index;
        const ImageFileIndexer& files = m_texture_cache;
        const int beforeWidth = m_renderer.swapchainWidth();
        const int beforeHeight = m_renderer.swapchainHeight();
        if (m_browser.prepare(m_renderer, m_texture_cache, m_window.getContentScale()))
            m_window.requestFrameIn(0.008);
        else if (files.isRunning())
            m_window.requestFrameIn(0.060);

        const bool frame_active = m_renderer.beginFrame(0.06f, 0.06f, 0.06f, 1.0f, m_alpha_blend);

        if (frame_active && (beforeWidth != m_renderer.swapchainWidth() || beforeHeight != m_renderer.swapchainHeight()))
            requestRedraw();

        if (frame_active && m_browser.drawThumbnails(m_renderer, m_texture_cache))
            requestRedraw();

        PreviewState preview = PreviewState::Pending;
        if (frame_active && m_browser.mode != Mode::Grid)
        {
            ImageDrawRequest request = makeDrawRequest();
            if (m_browser.mode == Mode::List)
            {
                // Presentation settling keeps frames running after upload. The
                // selected texture can be shown as soon as it is drawable.
                if (m_current_task && m_current_task->index == m_browser.selected &&
                    m_current_task->gpu_texture_ready && request.texture &&
                    request.texture == m_current_task->texture.handle &&
                    m_renderer.isTextureLayoutReady(request.texture))
                    preview = PreviewState::Ready;
                else if (m_current_task && m_current_task->prepare_state == PrepareState::Failed)
                    preview = PreviewState::Failed;
                else if (mango::Time::ms() - m_last_nav_commit_ms >= 150)
                    preview = PreviewState::Loading;

                request.scale = computeAspect();
                request.translate = float32x2(0.0f);
            }
            const auto view = viewport();
            request.viewport = {float(view.x), float(view.y), float(view.w), float(view.h), 0.0f, 1.0f};
            if (request.texture && view.w > 0 && view.h > 0)
                m_renderer.drawImage(request);
        }

        if (frame_active && m_debug && m_browser.mode == Mode::View)
        {
            m_debug_overlay.draw(m_renderer, m_renderer.swapchainWidth(), m_renderer.swapchainHeight());
        }

        if (frame_active && m_browser.visible())
        {
            m_renderer.endFrame(m_browser.atlas(), m_browser.x, m_browser.y,
                [&](iris::Widgets& ui, VkExtent2D extent)
                {
                    m_browser.draw(ui, extent, files, m_texture_filter, m_current_task.get(),
                                   preview, m_debug);
                });
        }
        else
            m_renderer.endFrame();
    }

    void AppView::onFrame(const FrameInfo& info)
    {
        // Idle CPU jobs only need the owner thread to submit an atlas upload.
        // Leave the displayed image alone unless a real repaint was requested.
        if (std::exchange(m_idleTimer, false) && info.trigger == FrameTrigger::Timed &&
            mango::Time::ms() >= m_idleAfter && !isExitRequested())
        {
            warmGrid();
            return;
        }

        m_loop_active = true;

        if (m_window.isRunning())
        {
            m_event_loop_running = true;
        }

        if (!m_window.isRunning())
        {
            // presentInitialFrame() invokes onFrame() before the event loop sets running.
            return;
        }

        const ImageFileIndexer& indexer = m_texture_cache;

        if (indexer.size() > 0 && m_current_index < indexer.size())
        {
            std::string filename = indexer[m_current_index];
            std::string title = fmt::format("[{} / {}] {}",
                m_current_index + 1, indexer.size(), filename);
            m_window.setTitle(title);
        }
        else
        {
            m_window.setTitle("iFap Image Viewer");
        }

        u64 current_time = mango::Time::ms();
        if (m_browser.mode == Mode::List && m_listKey != KEYCODE_NONE)
        {
            if (!m_window.isKeyPressed(m_listKey))
                m_listKey = KEYCODE_NONE;
            else
            {
                if (current_time >= m_listRepeatAt)
                {
                    stepList(m_listKey);
                    m_listRepeatAt = current_time + repeat_delay;
                }
                m_window.requestFrameIn(double(m_listRepeatAt - current_time) / 1000.0);
            }
        }

        const bool viewing = m_browser.mode == Mode::View;
        const bool nav_left = viewing && (m_window.isKeyPressed(KEYCODE_LEFT) || m_window.isKeyPressed(KEYCODE_Q));
        const bool nav_right = viewing && (m_window.isKeyPressed(KEYCODE_RIGHT) || m_window.isKeyPressed(KEYCODE_W));

        if (nav_left)
        {
            if (current_time - m_left_time > repeat_treshold)
            {
                m_left_time = current_time - (repeat_treshold - repeat_delay);
                nextImage(-1, true);
            }
        }

        if (nav_right)
        {
            if (current_time - m_right_time > repeat_treshold)
            {
                m_right_time = current_time - (repeat_treshold - repeat_delay);
                nextImage(1, true);
            }
        }

        const bool nav_held = nav_left || nav_right;
        if (!nav_held)
        {
            tryCommitNavigation(true);
            // Key-up: abort trail prepares and focus the live index so the final
            // frame catches up immediately (hold path intentionally left them alone).
            if (m_nav_was_held)
            {
                m_current_task = m_texture_cache.getTexture(m_current_index, true, true);
                m_awaiting_display = true;
            }
        }
        m_nav_was_held = nav_held;

        // Input and texture work before swapchain acquire so event handling stays
        // responsive even when the GPU is busy decoding/uploading.
        const bool texture_progress = m_texture_cache.update(m_current_index, m_current_task, m_browser.mode != Mode::Grid);

        // Compute shares the graphics queue with the swapchain. Presenting while
        // a decode is in flight parks the decode behind a vsync wait (~one refresh
        // of READY latency) — worth it for small JPEGs that finish in a frame or
        // two. Hold-to-scroll on extreme/ keeps isDecoding() true for hundreds of
        // ms per 16k (and aborts/restarts each latch), so deferring present freezes
        // the HUD with a live titlebar index. Keep painting while keys are held or
        // the frame is huge; the wake hook still pumps when decode completes.
        const size_t pending_bytes = m_current_task ? m_current_task->estimatedBytes() : 0;
        const bool defer_present = viewing && m_awaiting_display && m_current_task &&
            m_current_task->isDecoding() && !nav_held &&
            pending_bytes < (256ull << 20);
        if (m_debug)
            updateUsageGraph();
        if (!defer_present)
            renderFrame();

        if (m_current_task && m_current_task->present_settle_frames > 0)
        {
            --m_current_task->present_settle_frames;
        }

        if (m_awaiting_display && isContentDisplayed())
        {
            m_awaiting_display = false;
        }

        if (m_awaiting_display)
        {
            scheduleNextFrame();
        }

        if (texture_progress || needsContinuousUpdate())
            requestRedraw();
        else if (!isExitRequested())
            warmGrid();
    }

} // namespace ifap
