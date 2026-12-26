#pragma once

#include "thumbnails.hpp"
#include "folder_bar.hpp"
#include <unordered_set>
#include <mango/window/window.hpp>

namespace ifap
{
    enum class Mode { View, Grid, List };

    enum class PreviewState { Pending, Loading, Ready, Failed };

    class Browser
    {
        Thumbnails thumbnails;
        ImageDrawRequest welcome;
        bool welcomeLoaded = false;
        iris::Rect instructionBox {};
        std::unordered_set<size_t> tags;
        // List rows are a permutation. Selection, tags and caches always use file indices.
        enum class Sort { Name, Size, Type };
        Sort sort = Sort::Name;
        bool descending = false;
        iris::Rect sortButtons[3] {};
        std::vector<size_t> order, positions;
        void sortList(const ImageFileIndexer& files);
        size_t fileAt(size_t row) const { return mode == Mode::List && row < order.size() ? order[row] : row; }
        size_t entryCount() const { return folders.size() + count; }
        size_t entryPosition() const { return folders.selected.value_or(folders.size() + position()); }
        size_t firstRow = 0;
        size_t count = 0;
        int wheel = 0;
        bool reveal = true;
        int gridSize = 1;
        int sizeWheel = 0;
        int anchorY = -1;
        iris::Rect smaller {}, larger {};
        void setGridSize(int size);
        double gridRow = 0;
        double targetRow = 0;
        u64 lastUpdate = 0;
        int shift = 0;
        float scale = 1.0f;
        size_t visibleEnd() const;
        std::string notice;
        Mode returnMode = Mode::View;
        Mode previous = Mode::Grid;
        void show(Mode next);
        bool clean = false;
        int columns = 1;
        int rows = 1;
        int cellWidth = 0;
        int cellHeight = 0;
        iris::Rect area {};
        iris::Rect preview {};
        FolderStats folderStats;
        iris::Rect sliders[3] {}, values[3] {}, clipButton {}, exposureButton {};
        int dragging = -1;
        iris::Rect divider {}, histogramScale {};
        static constexpr float defaultPlotHeight = 160;
        float plotHeight = defaultPlotHeight;
        bool resizing = false;
        int renderedPlotHeight = 0;
        int resizeOrigin = 0;
        int resizeLimit = 0;
        int sidebarOffset = 0;
        int sidebarLimit = 0;
        iris::Rect sidebar {};
        iris::Scrollbar scrollbar {};
        void drawAdjustments(iris::Widgets& ui, iris::Rect image, int height, const ViewOptions& options, bool hdr);
        iris::Rect tabs[3] {};
        iris::Rect filters[5] {};
        iris::Rect graphButton {}, alphaButton {}, alphaModeButton {}, blendButton {}, fitButton {}, actualButton {};
        iris::Rect rotateCCW {}, rotateCW {}, flipX {}, flipY {};
        void drawFiles(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files, PreviewState previewState, const DecodeTask* task);
        void selectUnderPointer();
        size_t lastRow() const;
        iris::Rect cell(size_t index) const;

    public:
        FolderBar folders;
        Mode mode = Mode::View;
        size_t selected = 0;
        int x = -1;
        int y = -1;

        size_t position() const { return mode == Mode::List && selected < positions.size() ? positions[selected] : selected; }
        bool clickSort(const ImageFileIndexer& files);
        void reset(size_t index);
        size_t scrollRow() const { return firstRow; }
        void restore(const ImageFileIndexer& files, size_t index, size_t row);
        void folderError() { notice = "Cannot open folder"; }
        void interruptIdle() { thumbnails.interrupt(); }
        bool warmGrid(VKRenderer& renderer, const TextureCache& cache);
        bool takeBadgeChange() { return thumbnails.takeBadgeChange(); }
        void switchTo(Mode next);
        Mode backTarget() const { return clean ? returnMode : previous; }
        void point(int px, int py);
        iris::Rect histogram(iris::Rect image, int height) const;
        bool adjust(ViewOptions& options, MouseButton button, int count);
        bool drag(ViewOptions& options);
        bool overAdjustments() const;
        void toggle();
        iris::Rect viewport(int width, int height, float dpi) const;
        bool trashTagged(TextureCache& cache);
        void scroll(int delta);
        bool overScrollbar() const { return visible() && scrollbar.hot(x, y); }
        bool scrollInput(iris::Scrollbar::Event event);
        bool gridSizeKey(Keycode key);
        bool gridSizeMouse(MouseButton button, int count, bool control);
        void step(Keycode key);
        void toggleTag();
        bool overPreview() const { return mode == Mode::List && !folders.selected && preview.contains(x, y); }
        size_t hit() const;
        void selectEntry(size_t entry);
        int tab() const;
        int filter() const;
        Keycode control() const;
        bool overGraph() const { return visible() && mode == Mode::View && graphButton.contains(x, y); }
        bool visible() const { return !clean; }
        bool hasThumbnail(size_t index) const
        {
            auto* r = thumbnails.find(index);
            return r && r->w;
        }
        bool thumbnail(size_t index, ImageDrawRequest& request, int direction, size_t limit) const
        {
            return thumbnails.preview(index, request, count, direction, mode == Mode::List ? 1 : limit);
        }
        TextureHandle atlas() const { return mode == Mode::Grid ? thumbnails.texture() : 0; }
        bool prepare(VKRenderer& renderer, TextureCache& cache, float dpi);
        bool showWelcome() const { return !count && mode != Mode::View && folders.path.empty(); }
        void drawWelcome(VKRenderer& renderer);
        bool drawThumbnails(VKRenderer& renderer, const TextureCache& cache) { return thumbnails.draw(renderer, cache); }
        void draw(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files,
                  const ViewOptions& options, float zoom, const DecodeTask* current, PreviewState previewState, bool graphEnabled, bool hdr);
    };
}
