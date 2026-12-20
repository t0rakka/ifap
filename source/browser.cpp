#include "browser.hpp"

#include <algorithm>
#include <cmath>

namespace ifap
{
    using iris::Rect;

    void Browser::reset(size_t index)
    {
        thumbnails.reset();
        tags.clear();
        notice.clear();
        gridRow = targetRow = 0;
        shift = wheel = 0;
        lastUpdate = 0;
        count = firstRow = 0;
        selected = index;
        reveal = true;
    }

    void Browser::switchTo(Mode next)
    {
        mode = next;
        clean = false;
        reveal = true;
        shift = wheel = 0;
        lastUpdate = 0;
    }

    void Browser::toggle()
    {
        if (clean)
            switchTo(returnMode);
        else
        {
            returnMode = mode;
            switchTo(Mode::View);
            clean = true;
        }
    }

    Rect Browser::viewport(int width, int height, float dpi) const
    {
        if (mode != Mode::View || clean)
            return { 0, 0, width, height };
        const int left = std::min(int(std::round(208 * dpi)), width / 3);
        const int top = std::min(int(std::round(52 * dpi)), height / 3);
        return { left, top, width - left, height - top };
    }

    size_t Browser::visibleEnd() const
    {
        return std::min(count, (firstRow + rows + (shift != 0)) * columns);
    }

    size_t Browser::lastRow() const
    {
        size_t total = (count + columns - 1) / columns;
        return total > size_t(rows) ? total - rows : 0;
    }

    void Browser::point(int px, int py)
    {
        x = px;
        y = py;
        if (mode == Mode::Grid)
            selectUnderPointer();
    }

    void Browser::selectUnderPointer()
    {
        const size_t index = hit();
        if (index < count)
            selected = index;
    }

    void Browser::scroll(int delta)
    {
        if (mode == Mode::Grid)
        {
            targetRow = std::clamp(targetRow - delta / 160.0, 0.0, double(lastRow()));
            reveal = false;
            return;
        }
        wheel += delta;
        const int steps = wheel / 60;
        wheel %= 60;
        firstRow = size_t(std::clamp<s64>(s64(firstRow) - steps, 0, lastRow()));
        if (count)
            selected = std::clamp(selected, firstRow, std::min(count, firstRow + rows) - 1);
        reveal = false;
    }

    void Browser::step(Keycode key)
    {
        if (!count)
            return;
        s64 next = selected;
        switch (key)
        {
            case KEYCODE_LEFT:  --next; break;
            case KEYCODE_RIGHT: ++next; break;
            case KEYCODE_UP:    next -= columns; break;
            case KEYCODE_DOWN:  next += columns; break;
            case KEYCODE_PAGE_UP:   next -= rows * columns; break;
            case KEYCODE_PAGE_DOWN: next += rows * columns; break;
            case KEYCODE_HOME: next = 0; break;
            case KEYCODE_END: next = count - 1; break;
            default: return;
        }
        selected = size_t(std::clamp<s64>(next, 0, count - 1));
        reveal = true;
    }

    void Browser::toggleTag(size_t index)
    {
        if (mode == Mode::View || index >= count)
            return;
        notice.clear();
        if (!tags.erase(index))
            tags.insert(index);
    }

    Rect Browser::cell(size_t index) const
    {
        return { area.x + int(index % columns) * cellWidth,
                 area.y + int(index / columns - firstRow) * cellHeight - shift, cellWidth, cellHeight };
    }

    size_t Browser::hit() const
    {
        if (mode == Mode::View || !area.contains(x, y) || !cellWidth || !cellHeight)
            return size_t(-1);
        const size_t index = (firstRow + (y - area.y + shift) / cellHeight) * columns + (x - area.x) / cellWidth;
        return index < count ? index : size_t(-1);
    }

    int Browser::tab() const
    {
        for (int i = 0; i < 3; ++i)
            if (visible() && tabs[i].contains(x, y))
                return i;
        return -1;
    }

    int Browser::filter() const
    {
        for (int i = 0; i < 3; ++i)
            if (visible() && filters[i].contains(x, y))
                return i;
        return -1;
    }

    bool Browser::prepare(VKRenderer& renderer, TextureCache& cache, float dpi)
    {
        const ImageFileIndexer& files = cache;
        scale = dpi;
        count = files.size();
        if (mode != Mode::Grid)
            thumbnails.update(renderer, cache);
        if (mode == Mode::View)
            return false;

        auto px = [dpi](int n) { return int(std::round(n * dpi)); };
        const int width = renderer.swapchainWidth();
        const int height = renderer.swapchainHeight();
        const int w = std::max(1, width - px(36));
        const int h = std::max(1, height - px(108));
        const int oldColumns = columns;
        const int oldRows = rows;
        const bool grid = mode == Mode::Grid;
        columns = grid ? std::clamp(w / px(196), 1, 16) : 1;
        rows = std::clamp(h / px(grid ? 174 : 32), 1, grid ? 256 / columns - 1 : 256);
        cellWidth = grid ? w / columns : std::min(px(420), w * 2 / 5);
        cellHeight = h / rows;
        area = { px(14), px(64), cellWidth * columns, cellHeight * rows };
        if (reveal || oldColumns != columns || oldRows != rows)
        {
            const size_t row = selected / columns;
            if (row <= firstRow)
                firstRow = row;
            if (row >= firstRow + rows)
                firstRow = row + 1 - rows;
            gridRow = targetRow = double(std::min(firstRow, lastRow()));
            reveal = false;
        }
        firstRow = std::min(firstRow, lastRow());
        if (!grid)
            return false;

        // Ease toward the wheel target in fractional rows, independent of frame rate.
        const u64 now = Time::us();
        const double dt = lastUpdate ? std::min(0.032, (now - lastUpdate) * 1e-6) : 0.016;
        lastUpdate = now;
        targetRow = std::min(targetRow, double(lastRow()));
        gridRow += (targetRow - gridRow) * (1.0 - std::exp(-dt / 0.055));
        if (std::abs(targetRow - gridRow) * cellHeight < 0.5)
            gridRow = targetRow;
        const auto offset = size_t(std::llround(gridRow * cellHeight));
        firstRow = offset / cellHeight;
        shift = int(offset % cellHeight);
        // Inertial scrolling moves tiles under a stationary pointer.
        selectUnderPointer();
        const bool loading = thumbnails.update(renderer, cache, firstRow * columns, visibleEnd());
        return loading || gridRow != targetRow;
    }

    static std::string fileSize(size_t bytes)
    {
        if (bytes < 1024)
            return fmt::format("{} B", bytes);
        if (bytes < 1024 * 1024)
            return fmt::format("{:.1f} KiB", bytes / 1024.0);
        return fmt::format("{:.2f} MiB", bytes / 1048576.0);
    }

    static void fileInfo(iris::Widgets& ui, int width, int height, const std::string& name, const DecodeTask* task)
    {
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        const int left = px(14);
        int y = px(345);
        auto line = [&](std::string_view text, iris::Color color, int points)
        {
            if (y + px(22) <= height - px(42))
                ui.caption({left, y, width - 2 * left, px(22)}, text, color, points);
            y += px(22);
        };
        auto field = [&](std::string_view label, std::string_view value)
        {
            if (value.empty() || y + px(22) > height - px(42))
                return;
            ui.caption({left, y, px(67), px(22)}, label, c.muted, 12);
            ui.caption({px(82), y, width - px(88), px(22)}, value, c.white, 12);
            y += px(22);
        };

        line("FILE", c.muted, 11);
        line(filesystem::removePath(name), c.white, 13);
        if (!task || task->name != name || !task->header_ready.load())
        {
            line(task && task->prepare_state == PrepareState::Failed ? "Unavailable" : "Loading…", c.muted, 12);
            return;
        }
        const auto& info = task->details;
        field("Size", fileSize(task->file_bytes));
        field("Pixels", fmt::format("{} × {}", task->header_width, task->header_height));
        if (!info)
            return;
        field("Format", info.format);
        if (!info.encoding.empty())
            line(info.encoding, c.white, 12);
        field("Chroma", info.chroma_subsampling);
        if (info.lossless != InspectTriState::Unknown)
            field("Lossless", info.lossless == InspectTriState::Yes ? "Yes" : "No");
        y += px(10);
        line("COLOR", c.muted, 11);
        field("Primaries", info.primaries);
        field("Transfer", info.transfer);
        if (info.bit_depth > 0)
            field("Depth", fmt::format("{} bit{}", info.bit_depth, info.alpha ? " + alpha" : ""));
        field("EXIF", info.exif ? "Present" : "None");
        if (task->iccDescription.empty())
            field("ICC profile", info.icc ? "Present" : "None");
        else
            field("ICC profile", task->iccDescription);
    }

    void Browser::draw(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files,
                       TextureFilter filter, const DecodeTask* current, PreviewState previewState, bool graphEnabled)
    {
        const int width = int(extent.width), height = int(extent.height);
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        auto& canvas = ui.canvas;
        const int pad = px(5);
        if (mode == Mode::View)
        {
            canvas.preview({ 0, 0, width, height }, extent);
            const Rect image = viewport(width, height, scale);
            canvas.draw({ 0, 0, image.x, height }, c.panel);
            ui.caption({px(14), px(66), image.x - px(24), px(22)}, "FILTER", c.muted, 11);
            auto iconButton = [&](int y, int icon, const char* label, bool active)
            {
                Rect r { px(10), px(y), image.x - px(20), px(52) };
                canvas.draw(r, active ? c.yellow : ui.hot(r) ? c.hover : c.idle, std::max(1, px(1)));
                if (r.w >= px(48))
                    canvas.icon({r.x + pad, r.y + pad, px(42), px(42)}, icon);
                ui.caption({r.x + px(56), r.y, r.w - px(60), r.h}, label, active ? c.ink : c.white);
                return r;
            };
            const char* names[] = { "Nearest", "Bilinear", "Bicubic" };
            for (int i = 0; i < 3; ++i)
                filters[i] = iconButton(96 + i * 58, i, names[i], int(filter) == i);
            graphButton = iconButton(278, 3, "Usage graph", graphEnabled);
            if (selected < count)
                fileInfo(ui, image.x, height, files[selected], current);
            if (height > px(410))
                ui.caption({px(14), height - px(40), image.x - px(20), px(28)}, "Enter   Hide UI", c.muted, 12);
        }
        else
        {
            for (auto& r : filters)
                r = {};
        }

        if (mode != Mode::View)
            drawFiles(ui, extent, files, previewState);

        canvas.draw({ 0, 0, width, px(52) }, c.panel);
        canvas.draw({ px(15), px(16), px(4), px(20) }, c.yellow);
        ui.label(px(27), px(26), "iFap", c.white, 19);
        const char* labels[] = { "View", mode == Mode::View && width >= px(352) ? "← Grid" : "Grid", "List" };
        const int tabWidth = std::max(0, std::min(px(86), (width - px(94)) / 3));
        for (int i = 0; i < 3; ++i)
        {
            tabs[i] = { px(82) + tabWidth * i, px(11), tabWidth - px(3), px(30) };
            if (tabWidth >= px(37))
                ui.button(tabs[i], labels[i], int(mode) == i);
        }
        std::string summary = fmt::format("{} images    {} tagged", count, tags.size());
        if (mode == Mode::View)
            summary += "     ·     Backspace   Return to Grid";
        else if (!notice.empty())
            summary += "     ·     " + notice;
        else if (!tags.empty() && mode != Mode::View)
            summary += "     ·     Ctrl + Delete   Move tagged files to trash";
        ui.caption({px(362), 0, width - px(374), px(52)}, summary,
                   tags.empty() && notice.empty() ? c.muted : c.yellow);
    }

    void Browser::drawFiles(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files, PreviewState previewState)
    {
        const int width = int(extent.width), height = int(extent.height);
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        auto& canvas = ui.canvas;
        const bool grid = mode == Mode::Grid;
        if (!count)
            ui.label(width / 2, height / 2, "Drop an image, folder or archive", c.muted, 16, true);

        const int pad = px(5);
        const size_t end = visibleEnd();
        for (size_t i = firstRow * columns; i < end; ++i)
        {
            Rect r = cell(i);
            const bool tagged = tags.contains(i);
            const bool current = i == selected;
            const auto background = tagged ? c.yellow : current ? c.hover : c.panel;
            const auto ink = tagged ? c.ink : c.white;
            if (current)
                canvas.draw({r.x, r.y, r.w, r.h - px(1)}, c.lavender);
            const int gap = grid ? pad : px(2);
            r = { r.x + gap, r.y + gap, r.w - 2 * gap, r.h - 2 * gap };
            canvas.draw(r, background);
            auto name = files[i];
            if (grid)
            {
                Rect photo { r.x + pad, r.y + pad, r.w - 2 * pad, r.h - px(36) };
                canvas.draw(photo, c.ink);
                auto region = thumbnails.find(i);
                if (region && region->w)
                    canvas.atlas(photo, *region);
                else if (photo.y + photo.h / 2 >= area.y && photo.y + photo.h / 2 < area.y + area.h)
                    ui.label(photo.x + photo.w / 2, photo.y + photo.h / 2,
                             region ? "No preview" : "…", c.muted, 12, true);
                if (r.y + r.h >= area.y + px(28) && r.y + r.h <= area.y + area.h)
                    ui.caption({ r.x + px(9), r.y + r.h - px(30), r.w - px(18), px(30) },
                           filesystem::removePath(name), ink);
            }
            else
            {
                ui.label(r.x + pad, r.y + r.h / 2, fmt::format("{}", i + 1), tagged ? ink : c.muted, 11);
                ui.caption({ r.x + px(50), r.y, r.w - px(60), r.h }, name, ink);
            }
        }
        if (grid)
        {
            canvas.draw({0, 0, width, area.y}, c.ink);
            canvas.draw({0, area.y + area.h, width, height - area.y - area.h}, c.ink);
        }
        if (lastRow())
        {
            const int thumb = std::min(area.h, std::max(px(20), int(area.h * double(rows) / (lastRow()+rows))));
            const int top = area.y + int((area.h - thumb) * (grid ? gridRow : double(firstRow)) / lastRow());
            canvas.draw({ area.x + area.w + px(4), top, px(4), thumb }, c.muted);
        }
        if (!grid && count)
        {
            const int left = area.x + area.w + px(20);
            Rect preview { left, area.y, width - left - px(14), area.h - px(36) };
            if (previewState == PreviewState::Ready)
                canvas.preview(preview, extent);
            else if (previewState != PreviewState::Pending)
                ui.label(left + preview.w / 2, preview.y + preview.h / 2,
                         previewState == PreviewState::Failed ? "Unavailable" : "Loading…", c.muted, 13, true);
            ui.caption({left, area.y + area.h - px(32), preview.w, px(32)}, files[selected], c.white, 14);
        }
        canvas.draw({0, height - px(32), width, px(32)}, c.panel);
        ui.caption({px(16), height - px(32), width - px(32), px(32)},
                   grid ? "Point   Select     ·     Click or Space   Toggle tag     ·     Enter   Image only     ·     V   View     ·     L   List"
                        : "↑ ↓   Select     ·     Click   Toggle tag     ·     Space   Tag and advance     ·     Enter   Image only     ·     G   Grid",
                   c.muted, 12);
    }
}
