/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#include "app_view.hpp"
#include "theme.hpp"

#include <cmath>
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
        , m_animation(renderer, m_texture_cache, window)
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
        m_animation.shutdown();
        m_texture_cache.shutdown();
    }

    void AppView::startup(std::string_view initial_path, bool debug)
    {
        m_leftRepeatAt = 0;
        m_rightRepeatAt = 0;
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
        if (files.isRunning() || m_awaiting_display || m_nav_pending ||
            m_nav_was_held || m_browserKey != KEYCODE_NONE || m_mouse_translate.enable ||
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
        if (!m_current_task || m_current_index != modulo(index, count))
            m_options.setExposureMode(false, true);
        m_current_index = modulo(index, count);
        m_options.resetOrientation();
        m_nav_pending = false;
        m_pending_nav_index = m_current_index;
        m_last_nav_commit_ms = mango::Time::ms();

        // Hold-to-scroll: title index races ahead, but do not abort in-flight
        // prepares every latch — that left zero Ready frames for findDisplayTask
        // until key-up. Soft commit lets trail images land and paint mid-journey.
        const bool nav_held = m_browser.mode == Mode::View && (
            m_window.isKeyPressed(KEYCODE_LEFT) ||
            m_window.isKeyPressed(KEYCODE_RIGHT));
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
        m_options.actualSize = false;
        m_until = 0;
        m_overview = {};
        m_dragOverview = false;
    }

    float32x2 AppView::computeAspect(int width, int height) const
    {
        const auto view = viewport();
        int32x2 window_size(view.w, view.h);
        window_size.x = std::max(1, window_size.x);
        window_size.y = std::max(1, window_size.y);

        if (!width || !height)
        {
            auto image = displayImage();
            width = image.width;
            height = image.height;
        }
        int32x2 image_size(std::max(1, width), std::max(1, height));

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

    float32x2 AppView::zoomTranslate(int x, int y, float32x2 translate, float oldScale, float newScale) const
    {
        const auto view = viewport();
        if (view.w < 1 || view.h < 1 || oldScale <= 0.0f || newScale <= 0.0f)
            return translate;

        float32x2 pointer(2.0f * (x - view.x) / view.w - 1.0f, 2.0f * (y - view.y) / view.h - 1.0f);
        auto aspect = computeAspect();
        translate += pointer / aspect * (1.0f / newScale - 1.0f / oldScale);
        // Keep the anchor until a fitted edge is reached.
        auto limit = max(float32x2(0.0f), float32x2(1.0f) - float32x2(1.0f) / (aspect * newScale));
        return min(max(translate, -limit), limit);
    }

    float32x2 AppView::viewTranslate() const
    {
        if (!m_mouse_scale.enable)
            return m_translate;
        return zoomTranslate(m_mouse_scale.origin.x, m_mouse_scale.origin.y, m_translate, m_scale, computeScale());
    }

    float AppView::computeScale() const
    {
        const auto view = viewport();
        int32x2 window_size(view.w, view.h);
        window_size.y = std::max(1, window_size.y);

        if (m_options.actualSize)
        {
            auto image = displayImage();
            if (image.width && image.height)
                return std::max(float(image.width) / std::max(view.w, 1),
                                float(image.height) / window_size.y);
        }
        float exponent = -4.0f * m_mouse_scale.delta.y / window_size.y;
        return std::clamp(m_scale * std::exp2(exponent), std::min(m_scale, 0.3f), 65536.0f);
    }

    ImageDrawRequest AppView::displayImage() const
    {
        auto request = sourceImage();
        if (m_browser.mode == Mode::View)
        {
            request.orientation = request.orientation.rotated(m_options.quarterTurns, m_options.mirrorX, m_options.mirrorY);
            if (m_options.quarterTurns & 1)
                std::swap(request.width, request.height);
        }
        return request;
    }

    ImageDrawRequest AppView::sourceImage() const
    {
        ImageDrawRequest request;
        request.showAlpha = m_options.mask;
        request.checker = m_options.blend;
        if (m_animation.texture() && m_current_task && m_current_task->index == m_current_index)
        {
            request.texture = m_animation.texture();
            request.width = m_current_task->header_width;
            request.height = m_current_task->header_height;
            request.orientation = m_current_task->orientation;
            request.hasAlpha = true;
            request.premultiplied = m_options.alpha == AlphaMode::Premultiplied;
            return request;
        }
        auto display = m_texture_cache.findDisplayTask(m_current_index, m_nav_direction);
        const ImageFileIndexer& files = m_texture_cache;
        size_t count = files.size();
        if (m_current_index < count)
        {
            size_t limit = count;
            if (display && display->gpu_texture_ready && display->index < count)
                limit = m_nav_direction < 0 ? (display->index + count - m_current_index) % count
                                            : (m_current_index + count - display->index) % count;
            if (limit && m_browser.thumbnail(m_current_index, request, m_nav_direction, limit))
                return request;
        }
        if (!display)
            display = m_current_task;
        if (display)
        {
            const GpuTexture& texture = display->texture;
            request.texture = texture.handle;
            if (display->gpu_texture_ready)
                request.orientation = display->orientation;
            request.width = texture.sample_width;
            request.height = texture.sample_height;
            bool ready = display->header_ready.load();
            request.hasAlpha = (ready && display->hasAlpha) || m_options.alpha == AlphaMode::Straight;
            request.premultiplied = m_options.alpha == AlphaMode::Premultiplied ||
                (m_options.alpha == AlphaMode::Auto && ready && display->premultiplied);
            request.linear = texture.linear;
            request.needs_tonemap = texture.needs_tonemap;
        }
        return request;
    }

    ImageDrawRequest AppView::makeDrawRequest() const
    {
        auto request = displayImage();
        float32x2 scale = computeAspect(request.width, request.height) * computeScale();
        float32x2 translate = viewTranslate() + computeTranslate() / scale;
        if (m_options.actualSize && request.width && request.height)
        {
            const auto view = viewport();
            scale = float32x2(float(request.width) / std::max(view.w, 1),
                              float(request.height) / std::max(view.h, 1));
            // Align texel boundaries even for odd-sized viewports.
            float32x2 size(float(request.width), float(request.height));
            float32x2 offset = (float32x2(float(view.w), float(view.h)) - size + translate * size) * 0.5f;
            translate += (round(offset) - offset) * 2.0f / size;
        }
        request.translate = translate;
        request.scale = scale;
        request.filter = m_options.filter;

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
        // Debug mode keeps presenting so the HUD can show the unrestricted frame rate.
        requestRedraw();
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

        if (m_window.isKeyPressed(KEYCODE_LEFT) ||
            m_window.isKeyPressed(KEYCODE_RIGHT))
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
        if (next == Mode::View && m_browser.mode != Mode::View)
        {
            const ImageFileIndexer& files = m_texture_cache;
            if (!files.size())
                return;
            m_restoreFile.clear();
        }
        if (m_browser.mode == Mode::View)
            m_browser.selected = m_current_index;
        m_dragOverview = false;
        m_overview = {};
        m_mouse_translate.end();
        m_mouse_scale.end();
        m_browserKey = KEYCODE_NONE;
        m_nav_pending = false;
        if (toggle)
            m_browser.toggle();
        else
            m_browser.switchTo(next);
        if (m_browser.mode == Mode::List)
            m_texture_cache.setPrefetchDirection(m_nav_direction);
        if (m_browser.mode != Mode::Grid && !m_browser.folders.selected && (!m_current_task || m_current_index != m_browser.selected))
            commitNavigation(m_browser.selected);
        requestRedraw();
    }

    bool AppView::scrollInput(iris::Scrollbar::Event event)
    {
        if (!m_browser.scrollInput(event))
            return false;
        if (m_browser.mode == Mode::List && !m_browser.folders.selected && m_browser.selected != m_current_index)
            commitNavigation(m_browser.selected);
        requestRedraw();
        return true;
    }

    void AppView::onMouseMove(int x, int y)
    {
        auto overControl = [&] {
            return (m_browser.mode != Mode::View && m_browser.folders.actionAt(m_browser.x, m_browser.y)) ||
                   m_browser.overScrollbar() || m_browser.tab() >= 0 || m_browser.filter() >= 0 ||
                   m_browser.control() != KEYCODE_NONE || m_browser.overGraph() || m_browser.overAdjustments();
        };
        bool wasOverControl = overControl();
        m_browser.point(x, y);
        if (scrollInput(iris::Scrollbar::Event::Move))
            return;
        if (wasOverControl || m_browser.mode == Mode::Grid || overControl())
            requestRedraw();
        if (m_browser.mode != Mode::View)
            return;
        if (m_browser.drag(m_options))
        {
            requestRedraw();
            return;
        }
        if (m_dragOverview)
        {
            navigate(x, y);
            return;
        }
        if (m_overview.contains(x, y) || m_mouse_translate.enable || m_mouse_scale.enable)
        {
            m_until = Time::ms() + 1500;
            requestRedraw();
        }
        m_mouse_translate.update(x, y);
        m_mouse_scale.update(x, y);
    }

    void AppView::onMouseClick(int x, int y, MouseButton button, int count)
    {
        interruptIdle();
        m_browser.point(x, y);
        // Side back button matches Tab: return to the previous mode.
        if (button == MOUSEBUTTON_X1 && count > 0)
        {
            mode(m_browser.backTarget());
            return;
        }
        if (m_browser.mode != Mode::View && button == MOUSEBUTTON_LEFT && count == 1)
        {
            if (auto action = m_browser.folders.actionAt(x, y))
            {
                folderAction(*action);
                return;
            }
        }
        if (button == MOUSEBUTTON_LEFT &&
            scrollInput(count > 0 ? iris::Scrollbar::Event::Press : iris::Scrollbar::Event::Release))
            return;
        if (m_browser.gridSizeMouse(button, count, button == MOUSEBUTTON_WHEEL && m_window.isKeyPressed(KEYCODE_CONTROL)) ||
            m_browser.adjust(m_options, button, count))
        {
            requestRedraw();
            return;
        }
        if (button == MOUSEBUTTON_LEFT && count > 0)
        {
            if (int tab = m_browser.tab(); tab >= 0)
            {
                mode(Mode(tab));
                return;
            }
            if (auto key = m_browser.control(); key != KEYCODE_NONE)
            {
                if (count == 1)
                    onKeyPress(key, 0);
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
                m_options.filter = TextureFilter(filter);
                requestRedraw();
                return;
            }
        }
        if (m_browser.mode != Mode::View)
        {
            if (count)
                m_restoreFile.clear();
            if (button == MOUSEBUTTON_WHEEL)
            {
                m_browser.scroll(count);
                if (m_browser.mode == Mode::List && !m_browser.folders.selected && m_browser.selected != m_current_index)
                    commitNavigation(m_browser.selected);
            }
            if (button == MOUSEBUTTON_LEFT && count == 1)
            {
                if (m_browser.clickSort(m_texture_cache))
                {
                    requestRedraw();
                    return;
                }
                const size_t entry = m_browser.hit();
                if (entry != size_t(-1))
                {
                    m_browser.selectEntry(entry);
                    if (m_browser.folders.selected)
                        folderAction(FolderBar::Action::Open);
                    else if (m_browser.mode == Mode::Grid)
                        mode(Mode::View);
                    else if (m_browser.selected != m_current_index)
                        commitNavigation(m_browser.selected);
                }
                else if (m_browser.overPreview())
                    mode(Mode::View);
            }
            requestRedraw();
            return;
        }
        if (button == MOUSEBUTTON_LEFT && (m_dragOverview || (count && m_overview.contains(x, y))))
        {
            m_dragOverview = count != 0;
            if (count)
            {
                m_offset = m_visible.contains(x, y) ?
                    int32x2(x - m_visible.x - m_visible.w / 2, y - m_visible.y - m_visible.h / 2) : int32x2(0, 0);
                navigate(x, y);
            }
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
                    m_scale = computeScale();
                    m_options.actualSize = false;
                    m_mouse_scale.begin(x, y);
                    requestRedraw();
                }
                else
                {
                    const float next = computeScale();
                    m_translate = zoomTranslate(m_mouse_scale.origin.x, m_mouse_scale.origin.y, m_translate, m_scale, next);
                    m_scale = next;
                    m_mouse_scale.end();
                    requestRedraw();
                }
                break;

            case MOUSEBUTTON_WHEEL:
            {
                float old = computeScale();
                m_options.actualSize = false;
                m_scale = std::clamp(old * std::pow(1.166667f, count / 120.0f), std::min(old, 0.3f), 65536.0f);
                m_translate = zoomTranslate(x, y, m_translate, old, m_scale);
                m_until = Time::ms() + 1500;
                requestRedraw();
                break;
            }

            default:
                break;
        }
    }

    void AppView::stepBrowser(Keycode code)
    {
        m_restoreFile.clear();
        m_browser.step(code);
        // Grid needs only the highlighted tile. Open the full image on demand.
        if (m_browser.mode == Mode::List && !m_browser.folders.selected && m_browser.selected != m_current_index)
            commitNavigation(m_browser.selected);
    }

    static bool isDeleteKey(Keycode code)
    {
#if defined(__APPLE__)
        // The key labeled Delete sends Backspace. Fn changes it to forward Delete.
        if (code == KEYCODE_BACKSPACE)
            return true;
#endif
        return code == KEYCODE_DELETE;
    }

    void AppView::onKeyRelease(Keycode code)
    {
        if (code == m_browserKey)
        {
            m_browserKey = KEYCODE_NONE;
            requestRedraw();
        }
        if (code == KEYCODE_SPACE) m_spaceDown = false;
        if (code == KEYCODE_TAB) m_tabDown = false;
        if (code == KEYCODE_BACKSPACE) m_backspaceDown = false;
        if (code == KEYCODE_D) m_debugDown = false;
        if (code == KEYCODE_RETURN || code == KEYCODE_ENTER) m_enterDown = false;
        if (isDeleteKey(code)) m_deleteDown = false;
    }

    void AppView::onKeyPress(Keycode code, u32 mask)
    {
        interruptIdle();
        if (m_browser.mode != Mode::View && !mask && code == KEYCODE_O && m_browser.folders.path.empty())
        {
            folderAction(FolderBar::Action::Browse);
            return;
        }
        if (m_browser.gridSizeKey(code))
        {
            requestRedraw();
            return;
        }
        if (m_browser.mode != Mode::View && isDeleteKey(code) && (mask & KEYMASK_CONTROL))
        {
            if (m_deleteDown)
                return;
            m_deleteDown = true;
            if (m_browser.trashTagged(m_texture_cache))
            {
                m_nav_pending = false;
                m_options.setExposureMode(false, true);
                m_current_index = m_browser.selected;
                m_options.resetOrientation();
                m_current_task = m_texture_cache.peekTask(m_current_index);
                m_awaiting_display = false;
                // Grid only needs the atlas. List needs the selected preview,
                // but must not cancel surviving decodes just to update indices.
                if (m_browser.mode == Mode::List && !m_current_task)
                    m_current_task = m_texture_cache.getTexture(m_current_index, true, false);
                if (m_browser.mode == Mode::List)
                    m_awaiting_display = bool(m_current_task);
                resetTransformation();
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
                    if (code == m_browserKey)
                        return;
                    m_browserKey = KEYCODE_NONE;
                    if (code != KEYCODE_HOME && code != KEYCODE_END)
                    {
                        m_browserKey = code;
                        m_browserRepeatAt = mango::Time::ms() + repeat_hold_ms;
                    }
                    stepBrowser(code);
                    requestRedraw();
                    return;
                default: break;
            }
        }
        switch (code)
        {
            case KEYCODE_BACKSPACE:
                if (!mask && !m_backspaceDown)
                {
                    m_backspaceDown = true;
                    if (m_browser.mode != Mode::View && !m_browser.folders.parent.empty())
                        folderAction(FolderBar::Action::Up);
                }
                break;
            case KEYCODE_TAB:
                if (!mask && !m_tabDown)
                {
                    m_tabDown = true;
                    mode(m_browser.backTarget());
                }
                break;
            case KEYCODE_G: mode(Mode::Grid); break;
            case KEYCODE_L: mode(Mode::List); break;
            case KEYCODE_X:
            case KEYCODE_Y:
            case KEYCODE_Q:
            case KEYCODE_W:
                if (!mask && m_browser.mode == Mode::View && m_current_task)
                {
                    if (code == KEYCODE_X)
                    {
                        m_options.mirrorX = !m_options.mirrorX;
                        m_translate.x = -m_translate.x;
                    }
                    else if (code == KEYCODE_Y)
                    {
                        m_options.mirrorY = !m_options.mirrorY;
                        m_translate.y = -m_translate.y;
                    }
                    else
                    {
                        const bool clockwise = code == KEYCODE_W;
                        m_options.quarterTurns = (m_options.quarterTurns + (clockwise ? 1 : 3)) % 4;
                        std::swap(m_options.mirrorX, m_options.mirrorY);
                        m_translate = clockwise ? float32x2(-m_translate.y, m_translate.x)
                                                : float32x2(m_translate.y, -m_translate.x);
                    }
                    m_overview = {};
                    m_dragOverview = false;
                    m_until = Time::ms() + 1500;
                    requestRedraw();
                }
                break;
            case KEYCODE_ENTER: case KEYCODE_RETURN:
                if (!m_enterDown)
                {
                    m_enterDown = true;
                    if (m_browser.mode != Mode::View && m_browser.folders.selected)
                        folderAction(FolderBar::Action::Open);
                    else
                        mode(Mode::View, true);
                }
                break;
            case KEYCODE_V:
                mode(Mode::View);
                break;
            case KEYCODE_SPACE:
                if (!m_spaceDown && m_browser.mode != Mode::View && !m_browser.folders.selected)
                {
                    m_spaceDown = true;
                    m_browser.toggleTag();
                    if (m_browser.mode == Mode::List)
                    {
                        stepBrowser(KEYCODE_DOWN);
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

            case KEYCODE_LEFT:
                m_leftRepeatAt = mango::Time::ms() + repeat_hold_ms;
                nextImage(-1);
                requestRedraw();
                break;

            case KEYCODE_RIGHT:
                m_rightRepeatAt = mango::Time::ms() + repeat_hold_ms;
                nextImage(1);
                requestRedraw();
                break;

            case KEYCODE_1:
                m_options.filter = TextureFilter::NEAREST;
                requestRedraw();
                break;
            case KEYCODE_2:
                m_options.filter = TextureFilter::BILINEAR;
                requestRedraw();
                break;
            case KEYCODE_3:
                m_options.filter = TextureFilter::BICUBIC;
                requestRedraw();
                break;

            case KEYCODE_4:
            case KEYCODE_5:
                m_options.filter = code == KEYCODE_4 ? TextureFilter::CATMULL_ROM : TextureFilter::LANCZOS;
                requestRedraw();
                break;

            case KEYCODE_0:
            case KEYCODE_Z:
                resetTransformation();
                m_options.actualSize = code == KEYCODE_Z;
                m_until = Time::ms() + 1500;
                requestRedraw();
                break;

            case KEYCODE_D:
                if (!mask && !m_debugDown && m_browser.mode == Mode::View)
                {
                    m_debugDown = true;
                    setUsageGraph(!m_debug);
                    requestRedraw();
                }
                break;

            case KEYCODE_A:
                m_options.mask = !m_options.mask;
                requestRedraw();
                break;

            case KEYCODE_B:
                if (!m_options.mask)
                    m_options.blend = !m_options.blend;
                requestRedraw();
                break;

            default:
                break;
        }
    }

    bool AppView::loadPath(const std::string& path, IndexOptions options, size_t& index,
                           std::shared_ptr<filesystem::Path> base)
    {
        interruptIdle();
        try
        {
            index = m_texture_cache.setCurrentPath(path, options, std::move(base));
        }
        catch (const std::exception& e)
        {
            printLine(Print::Warning, "Opening {}: {}", path, e.what());
            m_browser.folderError();
            requestRedraw();
            return false;
        }
        m_restoreFile.clear();
        m_options.setExposureMode(false, true);
        m_current_task.reset();
        m_options.resetOrientation();
        resetTransformation();
        m_browser.reset(index == -1u ? 0 : index);
        m_browser.folders.reset(m_texture_cache.path()->pathname(), options);
        m_current_index = 0;
        m_awaiting_display = false;
        m_nav_pending = false;
        m_browserKey = KEYCODE_NONE;
        requestRedraw();
        return true;
    }

    void AppView::folderAction(FolderBar::Action action)
    {
        using Action = FolderBar::Action;
        const auto& bar = m_browser.folders;
        if (action == Action::Open && bar.isParent(*bar.selected))
            action = Action::Up;
        auto options = bar.options;
        const bool rescan = action == Action::Recursive || action == Action::Hidden;
        if (action == Action::Recursive)
            options.recursive = !options.recursive;
        if (action == Action::Hidden)
            options.showHidden = !options.showHidden;
        if (rescan && bar.path.empty())
        {
            m_browser.folders.options = options;
            requestRedraw();
            return;
        }

        FolderPosition here {m_texture_cache.path(), m_browser.scrollRow()};
        std::shared_ptr<filesystem::Path> base;
        std::string path, highlight, file;
        const bool returning = action == Action::Up && !m_parents.empty();
        switch (action)
        {
            case Action::Open:
                base = here.root;
                path = bar.child(*bar.selected).name;
                break;
            case Action::Up:
                highlight = bar.path.substr(bar.parent.size());
                if (returning)
                    base = m_parents.back().root;
                else
                    path = bar.parent;
                break;
            case Action::Recursive:
            case Action::Hidden:
                base = here.root;
                if (bar.selected)
                    highlight = bar.isParent(*bar.selected) ? ".." : bar.child(*bar.selected).name;
                else
                    file = static_cast<const ImageFileIndexer&>(m_texture_cache)[m_browser.selected];
                break;
            case Action::Browse: path = "./"; break;
        }
        size_t index;
        if (!loadPath(path, options, index, std::move(base)))
            return;
        if (action == Action::Open)
            m_parents.push_back(std::move(here));
        if (returning)
        {
            m_browser.folders.restoreRow = m_parents.back().row;
            m_parents.pop_back();
        }
        if (rescan)
        {
            m_restoreFile = std::move(file);
            m_restoreRow = here.row;
            m_browser.folders.restoreRow = here.row;
        }
        m_browser.folders.highlight = std::move(highlight);
    }

    void AppView::onDropFiles(const FileIndex& fileIndex)
    {
        namespace fs = std::filesystem;
        if (fileIndex.empty() || fileIndex[0].name.empty())
            return;

        std::string name = fileIndex[0].name;
        auto nativePath = [](const std::string& path)
        {
            fs::path p(std::u8string(path.begin(), path.end()));
            if (p.empty())
                return fs::path(".");
            return p.has_filename() ? p : p.parent_path();
        };
        const auto dropped = nativePath(name);
        std::error_code ec;
        const bool directory = fs::is_directory(dropped, ec);
        if (directory || name.back() == '/' || name.back() == '\\' ||
            filesystem::Mapper::isCustomMapper(name))
        {
            // Compare before interrupting idle work or resetting any UI state.
            // A specific image in the current folder still selects that image.
            if (auto current = m_texture_cache.path())
            {
                const auto root = nativePath(current->pathname());
                if (dropped == root || fs::equivalent(dropped, root, ec))
                    return;
            }
            if (directory && name.back() != '/' && name.back() != '\\')
                name += '/';
        }

        const bool folder = directory || name.back() == '/' || name.back() == '\\' ||
            filesystem::Mapper::isCustomMapper(name);
        auto options = m_browser.folders.options;
        // An explicitly opened dotfile must be present in the image index.
        if (!folder && filesystem::removePath(name).starts_with('.'))
            options.showHidden = true;
        size_t index;
        if (!loadPath(name, options, index))
        {
            if (!m_texture_cache.path())
                mode(Mode::Grid);
            return;
        }
        m_parents.clear();
        if (folder || index == -1u)
            mode(Mode::Grid);
        else
        {
            // mode(View) copies m_current_index into the selection while already viewing.
            if (m_browser.mode != Mode::View)
                mode(Mode::View);
            m_browser.selected = index;
            commitNavigation(index);
            m_window.dispatchFrame();
        }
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

    void AppView::navigate(int x, int y)
    {
        if (!m_overview.w || !m_overview.h)
            return;
        auto scale = computeAspect() * computeScale();
        auto pan = [](int pos, int extent, float zoom)
        {
            float limit = std::max(0.0f, 1 - 1 / zoom);
            return std::clamp(1 - 2.0f * pos / extent, -limit, limit);
        };
        m_translate.x = pan(x - m_offset.x - m_overview.x, m_overview.w, scale.x);
        m_translate.y = pan(y - m_offset.y - m_overview.y, m_overview.h, scale.y);
        m_until = Time::ms() + 1500;
        requestRedraw();
    }

    void AppView::drawNavigator(const ImageDrawRequest& request)
    {
        const auto now = Time::ms();
        if ((!m_dragOverview && now >= m_until) || (request.scale.x <= 1 && request.scale.y <= 1))
            return;

        auto view = viewport();
        const float dpi = m_window.getContentScale();
        int pad = int(14 * dpi);
        auto extent = [](int size, int minimum)
        {
            return std::min(size / 3, std::max(minimum, size * 22 / 100));
        };
        auto box = iris::Rect{0, 0, extent(view.w, int(209 * dpi)),
                                   extent(view.h, int(149 * dpi))}.fit(request.width, request.height);
        if (box.w < 2 || box.h < 2)
            return;
        box.x = view.x + view.w - pad - box.w;
        box.y = view.y + view.h - pad - box.h;
        m_overview = box;

        ImageDrawRequest mini = request;
        mini.histogram = {};
        mini.viewport = {float(box.x), float(box.y), float(box.w), float(box.h), 0, 1};
        mini.scale = float32x2(1.0f);
        mini.translate = float32x2(0.0f);
        mini.filter = TextureFilter::BILINEAR;
        mini.opacity = m_dragOverview ? 1.0f : std::min(1.0f, float(m_until - now) / 200);
        m_renderer.drawImage(mini);

        auto edge = [](float t, float s, int extent, int sign)
        {
            return int(std::round(std::clamp((1 - t + sign / s) * 0.5f, 0.0f, 1.0f) * extent));
        };
        int l = edge(request.translate.x, request.scale.x, box.w, -1);
        int r = edge(request.translate.x, request.scale.x, box.w, 1);
        int t = edge(request.translate.y, request.scale.y, box.h, -1);
        int b = edge(request.translate.y, request.scale.y, box.h, 1);
        auto rect = [&](int x, int y, int w, int h, bool outline = false)
        {
            const float value = outline ? 1.0f : 0.0f;
            m_renderer.drawSolidRect(box.x + x, m_renderer.swapchainHeight() - box.y - y - h,
                w, h, value, value, value, mini.opacity * (outline ? 1 : 0.58f));
        };
        rect(0, 0, box.w, t);
        rect(0, b, box.w, box.h - b);
        rect(0, t, l, b - t);
        rect(r, t, box.w - r, b - t);
        int line = std::max(2, int(std::round(1.5f * dpi)));
        m_visible = {box.x + l, box.y + t, r - l, b - t};
        rect(l - line, t - line, r - l + 2 * line, line, true);
        rect(l - line, b, r - l + 2 * line, line, true);
        rect(l - line, t, line, b - t, true);
        rect(r, t, line, b - t, true);
    }

    bool AppView::renderFrame()
    {
        if (m_browser.mode == Mode::View)
            m_browser.selected = m_current_index;
        const ImageFileIndexer& files = m_texture_cache;
        const int beforeWidth = m_renderer.swapchainWidth();
        const int beforeHeight = m_renderer.swapchainHeight();
        const bool updatingGrid = m_browser.prepare(m_renderer, m_texture_cache, m_window.getContentScale());

        const float background = m_browser.showWelcome() ? 0.0f : theme::background;
        const bool frame_active = m_renderer.beginFrame(background, background, background, 1.0f);

        if (frame_active && (beforeWidth != m_renderer.swapchainWidth() || beforeHeight != m_renderer.swapchainHeight()))
            requestRedraw();

        if (frame_active && m_browser.drawThumbnails(m_renderer, m_texture_cache))
            requestRedraw();

        float zoom = 0;
        bool hdr = false;
        PreviewState preview = PreviewState::Pending;
        m_overview = {};
        if (frame_active && m_browser.showWelcome())
            m_browser.drawWelcome(m_renderer);
        else if (frame_active && m_browser.mode != Mode::Grid && !m_browser.folders.selected)
        {
            ImageDrawRequest request = makeDrawRequest();
            hdr = request.needs_tonemap;
            if (m_browser.mode == Mode::List)
            {
                // Presentation settling keeps frames running after upload. The
                // selected texture can be shown as soon as it is drawable.
                if (request.tile.extent.width || m_animation.texture())
                    preview = PreviewState::Ready;
                else if (m_current_task && m_current_task->index == m_browser.selected &&
                    m_current_task->gpu_texture_ready && request.texture &&
                    request.texture == m_current_task->texture.handle &&
                    m_renderer.isTextureLayoutReady(request.texture))
                    preview = PreviewState::Ready;
                else if (m_current_task && m_current_task->prepare_state == PrepareState::Failed)
                    preview = PreviewState::Failed;
                else if (mango::Time::ms() - m_last_nav_commit_ms >= 150)
                    preview = PreviewState::Loading;

                request.scale = computeAspect(request.width, request.height);
                request.translate = float32x2(0.0f);
            }
            const auto view = viewport();
            if (m_browser.mode == Mode::View)
            {
                request.adjustments = m_options.adjustments;
                // Navigation can briefly show an atlas tile or a nearby file.
                // Neither may decide the exposure of the selected image.
                if (m_options.meterPending && !request.showAlpha && request.texture &&
                    !request.tile.extent.width && m_current_task && m_current_task->index == m_current_index &&
                    (request.texture == m_current_task->texture.handle || request.texture == m_animation.texture()))
                {
                    float ev = 0;
                    if (!request.needs_tonemap && !m_options.autoExposure)
                        m_options.meterPending = false;
                    else if (m_renderer.readExposure(m_options.exposureId, ev))
                    {
                        m_options.meterPending = false;
                        m_options.autoExposure |= ev != 0;
                        request.adjustments.exposure = m_options.adjustments.exposure = ev;
                    }
                    else
                    {
                        request.meterId = m_options.exposureId;
                        request.forceMeter = m_options.autoExposure;
                        requestRedraw();
                    }
                }
                if (!request.tile.extent.width && view.y + view.h < m_renderer.swapchainHeight())
                {
                    auto h = m_browser.histogram(view, m_renderer.swapchainHeight());
                    request.histogramMode = m_options.histogramMode;
                    request.histogram = {float(h.x), float(h.y), float(h.w), float(h.h), 0, 1};
                }
            }
            request.viewport = {float(view.x), float(view.y), float(view.w), float(view.h), 0.0f, 1.0f};
            if (request.texture && view.w > 0 && view.h > 0)
            {
                if (request.width > 0)
                    zoom = request.scale.x * view.w / request.width;
                m_renderer.drawImage(request);
                if (m_browser.mode == Mode::View)
                    drawNavigator(request);
            }
        }

        const auto view = viewport();
        const bool usage = m_debug && m_browser.mode == Mode::View;
        if (frame_active && usage)
        {
            m_debug_overlay.noteFrame(mango::Time::us());
            m_debug_overlay.draw(m_renderer, view, m_renderer.swapchainWidth(), m_renderer.swapchainHeight(),
                                 m_window.getContentScale());
        }

        if (frame_active && (m_browser.visible() || usage))
        {
            m_renderer.endFrame(m_browser.atlas(), m_browser.x, m_browser.y,
                [&](iris::Widgets& ui, VkExtent2D extent)
                {
                    if (m_browser.visible())
                        m_browser.draw(ui, extent, files, m_options, zoom, m_current_task.get(),
                                       preview, m_debug, hdr);
                    else if (usage)
                    {
                        // Image-only mode skips the browser chrome, which normally
                        // copies the scene into the UI target. Without that copy the
                        // overlay starts from its opaque clear, so the image and the
                        // graph drawn under the legend disappear.
                        ui.canvas.preview({ 0, 0, int(extent.width), int(extent.height) }, extent);
                    }
                    if (usage)
                        m_debug_overlay.drawLegend(ui, view, int(extent.width), int(extent.height),
                                                   m_window.getContentScale());
                });
        }
        else
            m_renderer.endFrame();
        return updatingGrid;
    }

    void AppView::onFrame(const FrameInfo& info)
    {
        // Idle CPU jobs only need the owner thread to submit an atlas upload.
        // Leave the displayed image alone unless a real repaint was requested.
        if (std::exchange(m_idleTimer, false) && info.trigger == FrameTrigger::Timed &&
            mango::Time::ms() >= m_idleAfter && !isExitRequested())
        {
            warmGrid();
            // List also needs a repaint when a visible file gains badges.
            if (m_browser.mode != Mode::Grid && !m_browser.takeBadgeChange())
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

        // A scan can publish the first image after the List preview check
        // but before drawing the rows. Keep a follow-up frame in that case.
        const bool scanning = indexer.isRunning();
        if (!m_restoreFile.empty() && !scanning)
        {
            const size_t index = indexer.find(m_restoreFile);
            if (index != -1u)
                m_browser.restore(indexer, index, m_restoreRow);
            m_restoreFile.clear();
        }
        if (m_browser.mode == Mode::List && !m_browser.folders.selected && indexer.size() &&
            (!m_current_task || m_current_index != m_browser.selected))
            commitNavigation(m_browser.selected);

        const auto& folders = m_browser.folders;
        if (folders.selected)
        {
            const size_t row = *folders.selected;
            m_window.setTitle(folders.isParent(row) ? folders.parent : folders.path + folders.child(row).name);
        }
        else if (indexer.size() > 0 && m_current_index < indexer.size())
        {
            std::string filename = indexer[m_current_index];
            std::string title = fmt::format("[{} / {}] {}",
                (m_browser.mode == Mode::List ? m_browser.position() : m_current_index) + 1, indexer.size(), filename);
            m_window.setTitle(title);
        }
        else
        {
            m_window.setTitle("iFap Image Viewer");
        }

        // The window has one deadline. Keep the earliest timed update.
        u64 wake = 0;
        auto wakeAt = [&wake](u64 time) {
            if (time && (!wake || time < wake))
                wake = time;
        };
        const u64 current_time = mango::Time::ms();
        // Keep the cadence across frame boundaries, dropping missed repeats after a stall.
        auto repeatDue = [current_time](u64& deadline, u64 interval) {
            if (current_time < deadline)
                return false;
            deadline += interval;
            if (deadline <= current_time)
                deadline = current_time + interval;
            return true;
        };
        if (m_browser.mode != Mode::View && m_browserKey != KEYCODE_NONE)
        {
            if (!m_window.isKeyPressed(m_browserKey))
                m_browserKey = KEYCODE_NONE;
            else
            {
                if (repeatDue(m_browserRepeatAt, list_repeat_ms))
                    stepBrowser(m_browserKey);
                wakeAt(m_browserRepeatAt * 1000);
            }
        }

        const bool viewing = m_browser.mode == Mode::View;
        const bool nav_left = viewing && m_window.isKeyPressed(KEYCODE_LEFT);
        const bool nav_right = viewing && m_window.isKeyPressed(KEYCODE_RIGHT);

        if (nav_left && repeatDue(m_leftRepeatAt, view_repeat_ms))
            nextImage(-1, true);
        if (nav_right && repeatDue(m_rightRepeatAt, view_repeat_ms))
            nextImage(1, true);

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

        const bool play = (viewing || (m_browser.mode == Mode::List && !m_browser.folders.selected)) &&
                          m_current_task && m_current_task->index == m_current_index && !m_nav_pending;
        wakeAt(m_animation.update(play ? m_current_task : nullptr));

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
            pending_bytes < (256ull << 20) && !m_browser.hasThumbnail(m_current_index);
        if (m_debug)
            updateUsageGraph();
        if (!defer_present && renderFrame())
            wakeAt(Time::us() + 8000);
        if (scanning)
            wakeAt(Time::us() + (indexer.isRunning() ? 60000 : 0));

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
        else if (!isExitRequested() && !m_debug)
        {
            if (m_overview.w && !m_dragOverview)
            {
                const u64 now = Time::ms();
                const u64 fade = (m_until > now + 200 ? m_until - 200 : now + 16) * 1000;
                wakeAt(fade);
            }
            if (wake)
                m_window.requestFrameAt(wake);
            else
                warmGrid();
        }
    }

} // namespace ifap
