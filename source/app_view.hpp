/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include <string_view>

#include "context.hpp"
#include "animation.hpp"
#include "browser.hpp"
#include "debug_overlay.hpp"
#include "render/vk/vk_renderer.hpp"

#include <mango/window/window.hpp>

namespace ifap
{
    using namespace mango;
    using namespace mango::math;
    using namespace mango::image;

    struct MouseCapture
    {
        bool enable;
        int32x2 origin;
        int32x2 delta;

        MouseCapture()
        {
            enable = false;
            origin = int32x2(0, 0);
            delta = int32x2(0, 0);
        }

        void begin(int x, int y)
        {
            enable = true;
            origin = int32x2(x, y);
        }

        void end()
        {
            enable = false;
            origin = int32x2(0, 0);
            delta = int32x2(0, 0);
        }

        void update(int x, int y)
        {
            if (enable)
            {
                delta = int32x2(x, y) - origin;
            }
        }
    };

    class AppView
    {
    protected:
        Window& m_window;
        VKRenderer& m_renderer;

        TextureCache m_texture_cache;
        AnimationPlayer m_animation;
        Browser m_browser;
        struct FolderPosition
        {
            std::shared_ptr<filesystem::Path> root;
            size_t row;
        };
        std::vector<FolderPosition> m_parents;
        std::string m_restoreFile;
        size_t m_restoreRow = 0;
        void folderAction(FolderBar::Action action);
        bool loadPath(const std::string& path, IndexOptions options, size_t& index,
                      std::shared_ptr<filesystem::Path> base = {});
        u64 m_idleAfter = 0;
        bool m_idleTimer = false;
        void interruptIdle();
        void warmGrid();
        bool m_enterDown = false;
        bool m_tabDown = false;
        bool m_backspaceDown = false;
        bool m_debugDown = false;
        bool m_deleteDown = false;
        bool m_spaceDown = false;
        Keycode m_browserKey = KEYCODE_NONE;
        u64 m_browserRepeatAt = 0;
        void stepBrowser(Keycode code);
        bool scrollInput(iris::Scrollbar::Event event);
        void mode(Mode next, bool toggle = false);
        iris::Rect viewport() const;

        ViewOptions m_options;
        iris::Rect m_overview {}, m_visible {};
        u64 m_until = 0;
        bool m_dragOverview = false;
        int32x2 m_offset {0, 0};
        void navigate(int x, int y);
        void drawNavigator(const ImageDrawRequest& request);

        MouseCapture m_mouse_translate;
        MouseCapture m_mouse_scale;

        float32x2 m_translate;
        float m_scale;

        u64 m_leftRepeatAt = 0;
        u64 m_rightRepeatAt = 0;

        bool m_nav_pending = false;
        size_t m_pending_nav_index = 0;
        u64 m_last_nav_input_ms = 0;
        u64 m_last_nav_commit_ms = 0;

        std::shared_ptr<DecodeTask> m_current_task;
        size_t m_current_index = 0;
        int m_nav_direction = 1; // last scroll sign; display walks the opposite trail
        bool m_nav_was_held = false;

        bool m_loop_active = false;
        bool m_event_loop_running = false;
        bool m_shutdown = false;
        bool m_awaiting_display = false;
        bool m_debug = false;
        WorkerUtilizationOverlay m_debug_overlay;
        u64 m_debug_next_sample_ms = 0;

        void commitNavigation(size_t index);
        void tryCommitNavigation(bool force = false);
        void nextImage(int direction, bool latch = false);
        void resetTransformation();

        ImageDrawRequest sourceImage() const;
        ImageDrawRequest displayImage() const;
        float32x2 computeAspect(int width = 0, int height = 0) const;
        float32x2 computeTranslate() const;
        float32x2 zoomTranslate(int x, int y, float32x2 translate, float oldScale, float newScale) const;
        float32x2 viewTranslate() const;
        float computeScale() const;

        ImageDrawRequest makeDrawRequest() const;

        bool renderFrame();
        void requestRedraw();
        void scheduleNextFrame();
        void setUsageGraph(bool enabled);
        void updateUsageGraph();
        bool needsContinuousUpdate() const;
        bool isContentDisplayed() const;
        bool isExitRequested() const;
        void shutdown();

    public:
        AppView(Window& window, VKRenderer& renderer);
        ~AppView();

        void startup(std::string_view initial_path = {}, bool debug = false);

        void onClose();
        void onMouseMove(int x, int y);
        void onMouseClick(int x, int y, MouseButton button, int count);
        void onKeyPress(Keycode code, u32 mask);
        void onKeyRelease(Keycode code);
        void onDropFiles(const FileIndex& index);
        void onResize(int width, int height);
        void onFrame(const FrameInfo& info);
    };

} // namespace ifap
