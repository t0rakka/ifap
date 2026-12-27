#include "browser.hpp"
#include "assets.hpp"
#include "theme.hpp"
#include <mango/filesystem/file.hpp>

#include <algorithm>
#include <cmath>

namespace ifap
{
    using iris::Rect;

    void Browser::reset(size_t index)
    {
        thumbnails.reset();
        area = preview = {};
        scrollbar = {};
        tags.clear();
        order.clear();
        positions.clear();
        notice.clear();
        gridRow = targetRow = 0;
        anchorY = -1;
        shift = wheel = sizeWheel = 0;
        lastUpdate = 0;
        count = firstRow = 0;
        selected = index;
        reveal = true;
    }

    void Browser::restore(const ImageFileIndexer& files, size_t index, size_t row)
    {
        count = files.size();
        if (mode == Mode::List && order.size() != count)
            sortList(files);
        selected = index;
        folders.selected.reset();
        firstRow = row;
        gridRow = targetRow = double(row);
        reveal = true;
    }

    void Browser::switchTo(Mode next)
    {
        const Mode from = clean ? returnMode : mode;
        if (next != from)
            previous = from;
        show(next);
    }

    void Browser::show(Mode next)
    {
        if (next == Mode::View)
            folders.selected.reset();
        preview = {};
        dragging = -1;
        resizing = false;
        scrollbar = {};
        mode = next;
        clean = false;
        reveal = true;
        anchorY = -1;
        shift = wheel = sizeWheel = 0;
        lastUpdate = 0;
    }

    void Browser::toggle()
    {
        if (clean)
            show(returnMode);
        else
        {
            returnMode = mode;
            show(Mode::View);
            clean = true;
        }
    }

    namespace
    {
        constexpr int minPlotHeight = 76;
        constexpr int minImageHeight = 80;
        constexpr int plotBottomPad = 10;

        // Narrow windows stack all three sliders above the plot.
        int plotOffset(int width, float dpi)
        {
            return int(std::round((width < 540 * dpi ? 138 : 32) * dpi));
        }
    }

    Rect Browser::viewport(int width, int height, float dpi) const
    {
        if (mode != Mode::View || clean)
            return { 0, 0, width, height };
        auto px = [dpi](float n) { return int(std::round(n * dpi)); };
        const int left = std::min(px(208), width / 3);
        const int top = std::min(px(52), height / 3);
        const int fixed = plotOffset(width - left, dpi) + px(plotBottomPad);
        const int available = height - top - px(minImageHeight) - fixed;
        const int strip = available < px(minPlotHeight) || width - left < px(220) ? 0
                        : fixed + std::min(available, px(plotHeight));
        return { left, top, width - left, height - top - strip };
    }

    Rect Browser::histogram(Rect image, int height) const
    {
        const int pad = int(std::round(14 * scale));
        const int left = image.w < 540 * scale ? pad : std::min(int(480 * scale), image.w / 2);
        const int width = std::clamp(image.w - left - pad, 1, int(560 * scale));
        const int top = image.y + image.h + plotOffset(image.w, scale);
        return {image.x + left, top, width, height - top - int(std::round(plotBottomPad * scale))};
    }

    namespace
    {
        struct Slider
        {
            float Adjustments::*field;
            float low, high, step;
        };
        constexpr Slider controls[] = {
            {&Adjustments::exposure, -16, 16, 0.05f},
            {&Adjustments::sharpen, 0, 2, 0.05f},
            {&Adjustments::headroom, 0, 7, 0.1f},
        };
    }

    bool Browser::overAdjustments() const
    {
        if (clean || mode != Mode::View)
            return false;
        for (int i = 0; i < 3; ++i)
            if (sliders[i].contains(x,y) || values[i].contains(x,y))
                return true;
        return exposureButton.contains(x,y) || clipButton.contains(x,y) || divider.contains(x,y) ||
               histogramScale.contains(x,y) || alphaModeButton.contains(x,y);
    }

    bool Browser::drag(ViewOptions& options)
    {
        if (resizing)
        {
            const int pixels = std::clamp(resizeOrigin - y, int(std::round(minPlotHeight * scale)), resizeLimit);
            plotHeight = pixels / scale;
            return true;
        }
        if (dragging < 0 || options.mask)
            return false;
        const auto& s = controls[dragging];
        auto r = sliders[dragging];
        float t = std::clamp(float(x - r.x) / std::max(1, r.w), 0.0f, 1.0f);
        if (dragging == 0)
            options.autoExposure = options.meterPending = false;
        options.adjustments.*s.field = std::round((s.low + t * (s.high - s.low)) / s.step) * s.step;
        return true;
    }

    bool Browser::adjust(ViewOptions& options, MouseButton button, int count)
    {
        if (visible() && mode == Mode::View && button == MOUSEBUTTON_WHEEL && sidebar.contains(x, y))
        {
            sidebarOffset = std::clamp(sidebarOffset - int(std::round(count * scale * 0.4f)), 0, sidebarLimit);
            return true;
        }
        if (button == MOUSEBUTTON_LEFT && count == 0 && (dragging >= 0 || resizing))
        {
            dragging = -1;
            resizing = false;
            return true;
        }
        if (visible() && mode == Mode::View && button == MOUSEBUTTON_LEFT && count && divider.contains(x, y))
        {
            resizing = count == 1;
            if (resizing)
                resizeOrigin = y + renderedPlotHeight;
            else
                plotHeight = defaultPlotHeight;
            return true;
        }
        if (visible() && mode == Mode::View && button == MOUSEBUTTON_LEFT && count && histogramScale.contains(x,y))
        {
            if (count == 1)
                options.histogramMode = HistogramMode((int(options.histogramMode) + 1) % 3);
            return true;
        }
        if (!overAdjustments() || options.mask)
            return false;
        if (alphaModeButton.contains(x, y))
        {
            if (button == MOUSEBUTTON_LEFT && count == 1 && options.blend)
                options.alpha = AlphaMode((int(options.alpha) + 1) % 3);
            return count != 0;
        }
        if (exposureButton.contains(x,y))
        {
            if (button == MOUSEBUTTON_LEFT && count == 1)
                options.setExposureMode(!options.autoExposure);
            return count != 0;
        }
        auto& a = options.adjustments;
        if (button == MOUSEBUTTON_LEFT && count == 1 && clipButton.contains(x,y))
            a.clipping = !a.clipping;
        for (int i = 0; i < 3; ++i)
        {
            if (!sliders[i].contains(x,y) && !values[i].contains(x,y))
                continue;
            const auto& s = controls[i];
            if (i == 0 && (button == MOUSEBUTTON_WHEEL || (button == MOUSEBUTTON_LEFT && count)))
                options.autoExposure = options.meterPending = false;
            float& value = a.*s.field;
            if (button == MOUSEBUTTON_WHEEL)
                value = std::clamp(value + count / 120.0f * s.step, s.low, s.high);
            if (button == MOUSEBUTTON_LEFT && count > 0)
            {
                if (values[i].contains(x,y) || count == 2)
                    value = Adjustments{}.*s.field;
                else
                {
                    dragging = i;
                    drag(options);
                }
            }
        }
        return count != 0;
    }

    void Browser::drawAdjustments(iris::Widgets& ui, Rect image, int height, const ViewOptions& options, bool hdr)
    {
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        const auto& a = options.adjustments;
        auto& canvas = ui.canvas;
        int top = image.y + image.h;
        if (top == height)
        {
            for (auto& r : sliders) r = {};
            for (auto& r : values) r = {};
            exposureButton = clipButton = {};
            divider = {};
            histogramScale = {};
            resizing = false;
            dragging = -1;
            return;
        }

        // The histogram is rendered into the scene. Frame it without covering it.
        Rect h = histogram(image, height);
        int right = image.x + image.w;
        canvas.draw({image.x, top, image.w, h.y - top}, c.panel);
        canvas.draw({image.x, h.y, h.x - image.x, h.h}, c.panel);
        canvas.draw({h.x + h.w, h.y, right - h.x - h.w, h.h}, c.panel);
        canvas.draw({image.x, h.y + h.h, image.w, height - h.y - h.h}, c.panel);
        divider = {image.x, top, image.w, px(9)};
        renderedPlotHeight = h.h;
        resizeLimit = h.h + image.h - px(minImageHeight);
        const bool hot = resizing || ui.hot(divider);
        canvas.draw({image.x, top, image.w, px(1)}, hot ? theme::sky : c.hover);
        canvas.draw({image.x + (image.w - px(54)) / 2, top + px(3), px(54), px(3)}, hot ? theme::sky : c.muted);
        const bool automatic = options.histogramMode == HistogramMode::Auto;
        const int buttonWidth = px(automatic ? 132 : 58);
        histogramScale = {h.x + h.w - buttonWidth, h.y - px(22), buttonWidth, px(20)};
        if (automatic)
        {
            auto text = theme::buttonFace(ui, histogramScale, theme::sky, false, true);
            const int y = histogramScale.y + histogramScale.h / 2;
            ui.label(histogramScale.x + px(22), y, "Auto", text, 12, true);
            // In View the scene doubles as the Iris atlas. The histogram
            // shader puts each light's color just above the plot.
            const int size = px(10);
            const int inset = std::max(1, px(1));
            for (int i = 0; i < 2; ++i)
            {
                int x = histogramScale.x + px(46 + i * 42);
                int top = y - size / 2;
                canvas.draw({x, top, size, size}, c.ink);
                canvas.atlas({x + inset, top + inset, size - 2 * inset, size - 2 * inset},
                             {h.x + i, h.y - 1, 1, 1});
                ui.label(x + size + px(4), y, i ? "Log" : "Lin", text, 11);
            }
        }
        else
            theme::button(ui, histogramScale, options.histogramMode == HistogramMode::Log ? "Log" : "Linear",
                          theme::sky, true);
        const int space = histogramScale.x - h.x - px(6);
        const bool whiteLabel = hdr && !options.mask && space > px(222);
        const int titleWidth = space - (whiteLabel ? px(88) : 0);
        const char* title = options.mask ? "Alpha   0 – 1" : hdr ? "View RGB   −12 … +8 EV" : "View RGB   sRGB  0 – 255";
        if (titleWidth < px(140) && !options.mask)
            title = hdr ? "−12 … +8 EV" : "sRGB  0 – 255";
        ui.caption({h.x, h.y - px(25), titleWidth, px(24)}, title, c.muted, 11);
        if (whiteLabel)
            ui.label(histogramScale.x - px(48), h.y - px(13), "0 EV   White", c.yellow, 11, true);

        const int left = image.x + px(12);
        const int end = (image.w < 540 * scale ? right : h.x) - px(14);
        for (int i = 0; i < 3; ++i)
        {
            const int y = top + px(11 + 34 * i);
            Rect label {left, y, px(78), px(26)};
            if (i == 0)
            {
                exposureButton = label;
                theme::toggle(ui, label, "Auto EV", theme::butter, options.autoExposure, !options.mask);
            }
            else if (i == 2)
            {
                clipButton = label;
                theme::toggle(ui, label, "Clipping", theme::coral, a.clipping, !options.mask);
            }
            else
                ui.caption(label, "Sharpen", options.mask ? c.muted : c.white, 12);
            const auto& s = controls[i];
            float value = a.*s.field;
            Rect v {end - px(73), y, px(73), label.h};
            Rect r {left + px(88), y, std::max(1, v.x - left - px(98)), label.h};
            values[i] = v;
            sliders[i] = r;
            auto accent = options.mask ? c.quiet : i == 0 ? c.yellow : c.lavender;
            int center = y + r.h / 2;
            int handle = r.x + int(r.w * ((value - s.low) / (s.high - s.low)));
            int zero = r.x + (i == 0 ? r.w / 2 : 0);
            canvas.draw({r.x, center - px(2), r.w, px(4)}, ui.hot(r) ? c.hover : c.idle);
            if (handle != zero)
                canvas.draw({std::min(handle, zero), center - px(2), std::abs(handle - zero), px(4)}, accent);
            canvas.draw({handle - px(3), center - px(8), px(6), px(16)}, accent);
            auto text = i == 1 ? fmt::format("{:.0f}%", value * 100)
                               : fmt::format("{:+.{}f} EV", value, i == 0 ? 2 : 1);
            theme::button(ui, v, text, i == 0 ? theme::butter : c.lavender, false, !options.mask, 12);
        }
    }

    void Browser::sortList(const ImageFileIndexer& files)
    {
        const size_t old = entryPosition();
        const size_t offset = old >= firstRow && old - firstRow < size_t(rows) ? old - firstRow : 0;
        struct Entry
        {
            std::string name, type;
            u64 bytes;
        };
        std::vector<Entry> keys;
        keys.reserve(count);
        order.resize(count);
        positions.resize(count);
        for (size_t i = 0; i < count; ++i)
        {
            const auto file = files.source(i);
            keys.push_back({toLower(file.name), sort == Sort::Type ? toLower(filesystem::getExtension(file.name)) : "", file.bytes});
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b)
        {
            const auto& left = keys[a];
            const auto& right = keys[b];
            if (sort == Sort::Size && left.bytes != right.bytes)
                return descending ? left.bytes > right.bytes : left.bytes < right.bytes;
            if (sort == Sort::Type && left.type != right.type)
                return descending ? left.type > right.type : left.type < right.type;
            if (left.name == right.name)
                return a < b;
            return sort == Sort::Name && descending ? left.name > right.name : left.name < right.name;
        });
        for (size_t row = 0; row < count; ++row)
            positions[order[row]] = row;
        firstRow = entryPosition() > offset ? entryPosition() - offset : 0;
        reveal = true;
    }

    bool Browser::clickSort(const ImageFileIndexer& files)
    {
        if (mode != Mode::List)
            return false;
        for (int i = 0; i < 3; ++i)
        {
            if (sortButtons[i].contains(x, y))
            {
                descending = sort == Sort(i) ? !descending : Sort(i) == Sort::Size;
                sort = Sort(i);
                sortList(files);
                return true;
            }
        }
        return false;
    }

    size_t Browser::visibleEnd() const
    {
        return std::min(entryCount(), (firstRow + rows + (shift != 0)) * columns);
    }

    size_t Browser::lastRow() const
    {
        size_t total = (entryCount() + columns - 1) / columns;
        return total > size_t(rows) ? total - rows : 0;
    }

    void Browser::point(int px, int py)
    {
        const bool moved = px != x || py != y;
        x = px;
        y = py;
        if (mode == Mode::Grid && moved && !scrollbar.held)
            selectUnderPointer();
    }

    void Browser::selectUnderPointer()
    {
        selectEntry(hit());
    }

    void Browser::selectEntry(size_t entry)
    {
        if (entry >= entryCount())
            return;
        if (entry < folders.size())
            folders.selected = entry;
        else
        {
            folders.selected.reset();
            selected = fileAt(entry - folders.size());
        }
    }

    void Browser::setGridSize(int size)
    {
        size = std::clamp(size, 0, 2);
        if (size == gridSize)
            return;
        // Reflow only the destination cells. Preserve the active file and
        // its vertical position while the column count changes.
        if (anchorY < 0 && entryPosition() < entryCount() && !reveal && cellHeight > 0)
        {
            int center = cell(entryPosition()).y + cellHeight / 2;
            anchorY = std::clamp(area.contains(x, y) ? y : center, area.y, area.y + area.h);
        }
        gridSize = size;
    }

    bool Browser::gridSizeKey(Keycode key)
    {
        if (mode != Mode::Grid)
            return false;
        switch (key)
        {
            case KEYCODE_1: setGridSize(0); break;
            case KEYCODE_2: setGridSize(1); break;
            case KEYCODE_3: setGridSize(2); break;
            case KEYCODE_SUBTRACT: setGridSize(gridSize - 1); break;
            case KEYCODE_ADDITION: setGridSize(gridSize + 1); break;
            default: return false;
        }
        return true;
    }

    bool Browser::gridSizeMouse(MouseButton button, int count, bool control)
    {
        if (mode != Mode::Grid)
            return false;
        if (button == MOUSEBUTTON_WHEEL && control)
        {
            // Accumulate small trackpad deltas, one size per wheel detent.
            if ((count < 0) != (sizeWheel < 0))
                sizeWheel = 0;
            sizeWheel += count;
            if (std::abs(sizeWheel) >= 60)
            {
                setGridSize(gridSize + (sizeWheel > 0 ? 1 : -1));
                sizeWheel = 0;
            }
            return true;
        }
        sizeWheel = 0;
        if (button != MOUSEBUTTON_LEFT || count <= 0)
            return false;
        if (smaller.contains(x, y) || larger.contains(x, y))
        {
            setGridSize(gridSize + (larger.contains(x, y) ? 1 : -1));
            return true;
        }
        selectUnderPointer();
        return false;
    }

    bool Browser::scrollInput(iris::Scrollbar::Event event)
    {
        if (clean || !scrollbar.input(event, x, y))
            return false;
        if (event == iris::Scrollbar::Event::Release)
            return true;

        reveal = false;
        if (mode == Mode::View)
            sidebarOffset = int(std::lround(scrollbar.offset));
        else if (mode == Mode::Grid)
            gridRow = targetRow = scrollbar.offset;
        else
        {
            firstRow = size_t(std::llround(scrollbar.offset));
            if (entryCount())
                selectEntry(std::clamp(entryPosition(), firstRow, std::min(entryCount(), firstRow + rows) - 1));
        }
        return true;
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
        if (entryCount())
            selectEntry(std::clamp(entryPosition(), firstRow, std::min(entryCount(), firstRow + rows) - 1));
        reveal = false;
    }

    void Browser::step(Keycode key)
    {
        const size_t total = entryCount();
        if (!total)
            return;
        s64 next = entryPosition();
        switch (key)
        {
            case KEYCODE_LEFT:  --next; break;
            case KEYCODE_RIGHT: ++next; break;
            case KEYCODE_UP:
                if (next >= columns)
                    next -= columns;
                break;
            case KEYCODE_DOWN:
                if (next + columns < s64(total))
                    next += columns;
                break;
            case KEYCODE_PAGE_UP:   next -= rows * columns; break;
            case KEYCODE_PAGE_DOWN: next += rows * columns; break;
            case KEYCODE_HOME: next = 0; break;
            case KEYCODE_END: next = total - 1; break;
            default: return;
        }
        selectEntry(size_t(std::clamp<s64>(next, 0, total - 1)));
        reveal = true;
    }

    void Browser::toggleTag()
    {
        const size_t index = selected;
        if (mode == Mode::View || folders.selected || index >= count)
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
        return index < entryCount() ? index : size_t(-1);
    }

    int Browser::tab() const
    {
        for (int i = 0; i < 3; ++i)
            if (visible() && tabs[i].contains(x, y))
                return i;
        return -1;
    }

    Keycode Browser::control() const
    {
        if (visible() && mode == Mode::View)
        {
            if (alphaButton.contains(x, y)) return KEYCODE_A;
            if (blendButton.contains(x, y)) return KEYCODE_B;
            if (fitButton.contains(x, y)) return KEYCODE_0;
            if (actualButton.contains(x, y)) return KEYCODE_Z;
            if (rotateCCW.contains(x, y)) return KEYCODE_Q;
            if (rotateCW.contains(x, y)) return KEYCODE_W;
            if (flipX.contains(x, y)) return KEYCODE_X;
            if (flipY.contains(x, y)) return KEYCODE_Y;
        }
        return KEYCODE_NONE;
    }

    int Browser::filter() const
    {
        for (int i = 0; i < 5; ++i)
            if (visible() && mode == Mode::View && filters[i].contains(x, y))
                return i;
        return -1;
    }

    void Browser::drawWelcome(VKRenderer& renderer)
    {
        const int width = renderer.swapchainWidth();
        const int height = renderer.swapchainHeight();
        const Rect content {0, area.y, width, area.h};
        const Rect art = content.fit(welcome.width, welcome.height);
        if (welcome.texture && art.w && art.h)
        {
            welcome.viewport = {float(art.x), float(art.y), float(art.w), float(art.h), 0, 1};
            renderer.drawImage(welcome);
        }

        // Leave the wordmark clear and place the instructions across the horizon.
        const int w = std::min(int(340 * scale), width - int(24 * scale));
        const int h = std::min(int(52 * scale), content.h / 3);
        const int y = content.y + int(content.h * 0.78f) - h / 2;
        instructionBox = {(width - w) / 2, y, w, h};
        renderer.drawSolidRect(instructionBox.x, height - y - h, w, h, 0.009f, 0.010f, 0.018f, 0.84f);
    }

    bool Browser::prepare(VKRenderer& renderer, TextureCache& cache, float dpi)
    {
        const ImageFileIndexer& files = cache;
        scale = dpi;
        const bool scanning = files.isRunning();
        count = files.size();
        const bool waiting = !folders.children;
        folders.update(files);
        const bool justListed = waiting && folders.children;
        if (justListed)
        {
            if (folders.selected)
                firstRow = folders.restoreRow;
            reveal = true;
        }
        if (!count && !folders.selected && folders.size() && mode != Mode::View && !scanning)
            folders.selected = 0;
        // Keep newly discovered files usable while scanning. Sort once at completion.
        if (mode == Mode::List && !scanning && order.size() != count)
            sortList(files);
        if (showWelcome() && !welcomeLoaded)
        {
            using namespace mango;
            welcomeLoaded = true;
            try
            {
                const image::Format format(32, image::Format::UNORM, image::Format::RGBA, 8, 8, 8, 8);
                image::Bitmap bitmap(filesystem::File(assets::data(), theme::welcomeImage), format);
                welcome.width = bitmap.width;
                welcome.height = bitmap.height;
                welcome.scale = float32x2(1.0f);
                welcome.translate = float32x2(0.0f);
                welcome.texture = renderer.createTexture(bitmap.width, bitmap.height, PixelFormat::RGBA8_SRGB, bitmap.image);
            }
            catch (const std::exception& e)
            {
                printLine(Print::Warning, "Welcome image: {}", e.what());
            }
        }
        if (mode != Mode::Grid)
            thumbnails.update(renderer, cache, selected);
        if (mode == Mode::View)
            return false;

        auto px = [dpi](int n) { return int(std::round(n * dpi)); };
        const int width = renderer.swapchainWidth();
        const int height = renderer.swapchainHeight();
        const int w = std::max(1, width - px(36));
        const int h = std::max(1, height - px(146));
        const int oldColumns = columns;
        const int oldRows = rows;
        const bool grid = mode == Mode::Grid;
        // Scale the tile targets, then fit whole cells within the atlas budget.
        constexpr double factors[] = {2.0 / 3.0, 1.0, 1.5};
        auto tile = [&](int units) { return std::max(1, int(std::round(units * dpi * factors[gridSize]))); };
        columns = grid ? std::clamp(w / tile(196), 1, 16) : 1;
        int rowHeight = grid ? tile(174) : std::max(1, px(32));
        rows = std::clamp(h / rowHeight, 1, grid ? Thumbnails::capacity / columns - 1 : 256);
        // Start at the top when folders alone fill the first screen.
        if (justListed && !folders.selected && selected == 0 && !firstRow && folders.size() >= size_t(rows * columns))
            folders.selected = 0;
        cellWidth = grid ? w / columns : std::min(px(500), w * 9 / 20);
        cellHeight = h / rows;
        area = { px(14), px(102), cellWidth * columns, cellHeight * rows };
        if (!grid && folders.selected && !folders.isParent(*folders.selected))
            folderStats = cache.folderStats(folders.child(*folders.selected).name);
        if (grid && anchorY >= 0)
        {
            int offset = std::clamp(anchorY - area.y - cellHeight / 2, 0, area.h - cellHeight);
            double anchored = double(entryPosition() / columns) - double(offset) / cellHeight;
            gridRow = targetRow = std::clamp(anchored, 0.0, double(lastRow()));
            anchorY = -1;
            reveal = false;
        }
        else if (reveal || oldColumns != columns || oldRows != rows)
        {
            const size_t row = entryPosition() / columns;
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
        const bool scrolling = gridRow != targetRow;
        gridRow += (targetRow - gridRow) * (1.0 - std::exp(-dt / 0.055));
        if (std::abs(targetRow - gridRow) * cellHeight < 0.5)
            gridRow = targetRow;
        const auto offset = size_t(std::llround(gridRow * cellHeight));
        firstRow = offset / cellHeight;
        shift = int(offset % cellHeight);
        // A reflow can move the selected file to a different column. Keep
        // it active until the pointer moves, clicks or scrolls again.
        if (scrolling)
            selectUnderPointer();
        // The atlas only sees the image portion of the visible entries.
        const size_t prefix = folders.size();
        const size_t firstImage = std::max(firstRow * columns, prefix) - prefix;
        const size_t endImage = std::max(visibleEnd(), prefix) - prefix;
        const bool loading = thumbnails.update(renderer, cache, selected, firstImage, endImage, columns);
        return loading || gridRow != targetRow;
    }

    bool Browser::warmGrid(VKRenderer& renderer, const TextureCache& cache)
    {
        std::vector<size_t> visible;
        if (mode == Mode::List)
        {
            for (size_t row = std::max(firstRow, folders.size()); row < visibleEnd(); ++row)
                visible.push_back(fileAt(row - folders.size()));
        }
        return thumbnails.warm(renderer, cache, selected, visible);
    }

    static std::string fileSize(u64 bytes)
    {
        if (bytes < 1024)
            return fmt::format("{} B", bytes);
        if (bytes < 1024 * 1024)
            return fmt::format("{:.1f} KiB", bytes / 1024.0);
        if (bytes < (1ull << 30))
            return fmt::format("{:.2f} MiB", bytes / 1048576.0);
        return fmt::format("{:.2f} GiB", bytes / 1073741824.0);
    }

    // Both replaceable badges use a 88 × 40 canvas.
    static int badgeWidth(int height)
    {
        return (height * 88 + 20) / 40;
    }

    static int badgeLabelWidth(iris::Widgets& ui, int height, const std::string& label)
    {
        return badgeWidth(height) + ui.px(10 + int(label.size()) * 6);
    }

    static void badge(iris::Widgets& ui, Rect r, size_t icon, const std::string& label, bool overlay, int textOffset = 6)
    {
        if (overlay)
            ui.canvas.draw(r, ui.colors.ink);
        const int inset = ui.px(1);
        const int height = r.h - 2 * inset;
        const int width = badgeWidth(height);
        ui.canvas.icon({r.x + inset, r.y + inset, width, height}, icon);
        const int offset = width + ui.px(textOffset);
        Rect text {r.x + offset, r.y, r.w - offset - ui.px(3), r.h};
        const auto color = icon == theme::hdrIcon ? theme::butter : icon == theme::iccIcon ? ui.colors.lavender : theme::seafoam;
        // Keep the sampling path readable on narrower grid tiles.
        const auto path = label.find(" (");
        if (overlay && path != std::string::npos && r.w < badgeLabelWidth(ui, r.h, label))
        {
            const std::string_view value = label;
            text.h /= 2;
            ui.caption(text, value.substr(0, path), color, 12);
            text.y += text.h;
            ui.caption(text, value.substr(path + 1), color, 11);
        }
        else
            ui.caption(text, label, color, 12);
    }

    static void badgeIcons(iris::Widgets& ui, Rect r, const ImageBadges& badges, bool list = false)
    {
        const int gap = ui.px(4);
        // List keeps two fixed slots. The preview can show all three.
        const int count = list ? std::min(2, badges.rows()) : badges.rows();
        if (!count || r.w <= gap * count)
            return;
        const int width = std::min(badgeWidth(r.h), r.w / count - gap);
        const int height = (width * 40 + 44) / 88;
        const int y = r.y + (r.h - height) / 2;
        int x = r.x;
        auto draw = [&](size_t icon)
        {
            ui.canvas.icon({x, y, width, height}, icon);
            x += width + gap;
        };
        if (!badges.blocks.empty())
            draw(theme::blocksIcon);
        if (badges.icc && count == badges.rows())
            draw(theme::iccIcon);
        if (!badges.hdr.empty())
            draw(theme::hdrIcon);
    }

    static int listIndexWidth(iris::Widgets& ui, size_t count)
    {
        int digits = 1;
        for (; count >= 10; count /= 10)
            ++digits;
        return ui.px(10 + 7 * digits);
    }

    static void listCaption(iris::Widgets& ui, Rect r, int indexWidth, const ImageBadges* badges,
                            std::string_view name, iris::Color ink)
    {
        const int left = r.x + indexWidth;
        const int available = r.w - indexWidth - ui.px(6);
        // Reserve both slots even before the thumbnail metadata arrives.
        const int height = std::min(r.h, ui.px(15));
        const int slots = 2 * (badgeWidth(height) + ui.px(4));
        const bool showBadges = available >= slots + ui.px(60);
        const int column = showBadges ? slots : std::max(0, ui.px(38) - indexWidth);
        if (showBadges && badges)
            badgeIcons(ui, {left, r.y + (r.h - height) / 2, column, height}, *badges, true);
        ui.caption({left + column, r.y, available - column, r.h}, name, ink);
    }

    static void photoBadges(iris::Widgets& ui, Rect photo, const ImageBadges* badges,
                            bool small = false, Rect clip = {})
    {
        if (!badges || !badges->rows())
            return;
        const int pad = ui.px(4);
        const int height = ui.px(small ? 24 : 28);
        if (photo.h < height + 2 * pad)
            return;
        const int row = height + 2 * ui.px(1);
        const int gap = ui.px(2);
        const int stack = (row + gap) * badges->rows() - gap;
        // Anchor grid badges above the filename. The list preview keeps its
        // top-left overlay. Text is composited last, outside the canvas clip.
        const bool grid = clip.h > 0;
        const int bottom = photo.y + photo.h;
        int y = grid ? bottom - stack : photo.y + pad;
        const bool clipped = grid && (y < clip.y || bottom > clip.y + clip.h);
        if (small || clipped || photo.w < ui.px(175) || stack + 2 * pad > photo.h)
        {
            badgeIcons(ui, {photo.x + pad, grid ? bottom - height : y, photo.w - pad, height}, *badges);
            return;
        }
        auto draw = [&](size_t icon, const std::string& text)
        {
            if (text.empty())
                return;
            const int width = std::min(photo.w - 2 * pad, badgeLabelWidth(ui, row, text));
            badge(ui, {photo.x + pad, y, width, row}, icon, text, true, grid ? 3 : 6);
            y += row + gap;
        };
        draw(theme::blocksIcon, badges->blocks);
        if (badges->icc)
        {
            ui.canvas.icon({photo.x + pad, y + ui.px(1), badgeWidth(height), height}, theme::iccIcon);
            y += row + gap;
        }
        draw(theme::hdrIcon, badges->hdr);
    }

    static void fileInfo(iris::Widgets& ui, int width, int height, int y, const std::string& name, const DecodeTask* task, bool swapAxes)
    {
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        const int left = px(14);
        auto line = [&](std::string_view text, iris::Color color, int points)
        {
            if (y >= px(52) && y + px(19) <= height - px(34))
                ui.caption({left, y, width - 2 * left, px(19)}, text, color, points);
            y += px(19);
        };
        auto field = [&](std::string_view label, std::string_view value)
        {
            if (value.empty())
                return;
            if (y < px(52) || y + px(19) > height - px(34))
            {
                y += px(19);
                return;
            }
            ui.caption({left, y, px(67), px(19)}, label, c.muted, 12);
            ui.caption({px(82), y, width - px(88), px(19)}, value, c.white, 12);
            y += px(19);
        };

        line(filesystem::removePath(name), c.white, 13);
        if (!task || task->source.name != name || !task->header_ready.load())
        {
            line(task && task->prepare_state == PrepareState::Failed ? "Unavailable" : "Loading…", c.muted, 12);
            return;
        }
        auto detailBadge = [&](size_t icon, const std::string& label)
        {
            if (label.empty())
                return;
            if (y >= px(52) && y + px(22) <= height - px(34))
                badge(ui, {left, y, width - 2 * left, px(22)}, icon, label, false);
            y += px(23);
        };
        detailBadge(theme::blocksIcon, task->badges.blocks);
        if (task->badges.icc)
            detailBadge(theme::iccIcon, task->iccDescription.empty() ? "Embedded profile" : task->iccDescription);
        detailBadge(theme::hdrIcon, task->badges.hdr);
        const auto& info = task->details;
        field("Size", fileSize(task->file_bytes));
        int w = task->header_width, h = task->header_height;
        if (swapAxes)
            std::swap(w, h);
        field("Pixels", fmt::format("{} × {}", w, h));
        if (!info)
            return;
        field("Format", info.format);
        std::string_view encoding = info.encoding;
        // The badge already identifies the block encoding. Basis describes
        // the source before transcoding and can differ from the GPU format.
        if (encoding == info.format || (!task->badges.blocks.empty() && !encoding.starts_with("Basis ")))
            encoding = {};
        else if (!info.format.empty() && encoding.starts_with(info.format) && encoding[info.format.size()] == ' ')
            encoding.remove_prefix(info.format.size() + 1);
        field("Encoding", encoding);
        field("Chroma", info.chroma_subsampling);
        if (info.lossless != InspectTriState::Unknown)
            field("Lossless", info.lossless == InspectTriState::Yes ? "Yes" : "No");
        y += px(6);
        line("COLOR", c.muted, 11);
        field("Primaries", info.primaries);
        field("Transfer", info.transfer);
        if (info.bit_depth > 0)
            field("Depth", fmt::format("{} bit{}", info.bit_depth, info.alpha ? " + alpha" : ""));
        field("EXIF", info.exif ? "Present" : "None");
        if (!task->badges.icc)
            field("ICC profile", info.icc ? "Present" : "None");
        if (!task->iccHandling.empty())
            field("ICC transform", task->iccHandling);
    }

    void Browser::draw(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files,
                       const ViewOptions& options, float zoom, const DecodeTask* current, PreviewState previewState, bool graphEnabled, bool hdr)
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
            drawAdjustments(ui, image, height, options, hdr);
            canvas.draw({ 0, 0, image.x, height }, c.panel);
            const int gap = px(6);
            const int badgeHeight = current ? current->badges.rows() * px(23) : 0;
            const int fixedHeight = badgeHeight + px(82) + px(32) + 4 * px(29) + 3 * gap + pad + 13 * px(19) + px(6) + px(36);
            const int row = std::clamp((height - fixedHeight) / 6, px(30), px(40));
            sidebar = {0, px(52), image.x, std::max(0, height - px(52))};
            // Reserve room for all 13 file and color rows, including optional fields.
            const int content = fixedHeight + 6 * row;
            sidebarLimit = std::max(0, content - height);
            sidebarOffset = std::min(sidebarOffset, sidebarLimit);
            if (sidebarOffset <= px(4))
                ui.caption({px(14), px(56) - sidebarOffset, image.x - px(24), px(22)}, "FILTER", c.muted, 11);
            int top = px(82) - sidebarOffset;
            auto visibleButton = [&](Rect r) {
                return r.y >= sidebar.y && r.y + r.h <= height - px(34);
            };
            auto button = [&](Rect r, const char* label, iris::Color tint, bool active = false,
                              bool enabled = true, int points = 12, int icon = -1)
            {
                if (!visibleButton(r))
                    return Rect {};
                theme::button(ui, r, label, tint, active, enabled, points, icon);
                return r;
            };
            auto toggle = [&](Rect r, const char* label, iris::Color tint, bool active,
                              bool enabled = true, int points = 12)
            {
                if (!visibleButton(r))
                    return Rect {};
                theme::toggle(ui, r, label, tint, active, enabled, points);
                return r;
            };
            const int left = px(10);
            const int width = image.x - 2 * left;
            const int half = (width - pad) / 2;
            const int right = left + half + pad;
            const char* names[] = { "Nearest", "Bilinear", "Bicubic", "Catmull-Rom", "Lanczos 3" };
            for (int i = 0; i < 5; ++i, top += row)
                filters[i] = button({left, top, width, row - px(3)}, names[i], theme::sky,
                                    int(options.filter) == i, true, 12, i);

            top += gap;
            alphaButton = button({left, top, width, px(29)}, options.mask ? "Alpha (A)" : "Color (A)",
                                 theme::orchid, options.mask, true, 12, options.mask ? 6 : 7);
            top += px(32);
            const bool premul = current && current->header_ready.load() && current->premultiplied;
            const char* label = options.alpha == AlphaMode::Auto ? (premul ? "Auto (premul)" : "Auto (straight)") :
                                options.alpha == AlphaMode::Straight ? "Straight" : "Premultiplied";
            const int toggleWidth = std::min(half, px(76));
            const bool blend = options.blend && !options.mask;
            blendButton = toggle({left, top, toggleWidth, px(26)}, "Blend", theme::orchid, blend, !options.mask);
            alphaModeButton = button({left + toggleWidth + pad, top, width - pad - toggleWidth, px(26)},
                                     label, theme::orchid, false, blend);

            top += px(29) + gap;
            fitButton = button({left, top, half, px(26)}, "Fit", theme::butter);
            actualButton = button({right, top, half, px(26)}, "1:1", theme::butter, options.actualSize);
            top += px(29);
            rotateCCW = button({left, top, half, px(26)}, "↺  Q", theme::butter, false, true, 17);
            rotateCW = button({right, top, half, px(26)}, "↻  W", theme::butter, false, true, 17);

            top += px(29);
            flipX = toggle({left, top, half, px(26)}, "↔  X", theme::butter, options.mirrorX, true, 16);
            flipY = toggle({right, top, half, px(26)}, "↕  Y", theme::butter, options.mirrorY, true, 16);

            top += px(29) + gap;
            graphButton = button({left, top, width, row - px(3)}, "Usage graph", theme::seafoam,
                                 graphEnabled, true, 12, 5);
            if (selected < count)
                fileInfo(ui, image.x, height, top + row + pad, files[selected], current, options.quarterTurns & 1);
            ui.scrollbar(scrollbar, { sidebar.x + sidebar.w - px(8), sidebar.y, px(6), sidebar.h },
                         sidebarOffset, sidebar.h, sidebarLimit);
            if (height > px(410))
                ui.caption({px(14), height - px(32), image.x - px(20), px(28)}, "Enter   Hide UI", c.muted, 12);
        }
        else
        {
            for (auto& r : filters)
                r = {};
        }

        if (mode != Mode::View)
        {
            drawFiles(ui, extent, files, previewState, current);
            folders.draw(ui, width);
        }

        canvas.draw({ 0, 0, width, px(52) }, c.panel);
        canvas.draw({ px(15), px(16), px(4), px(20) }, c.yellow);
        ui.label(px(27), px(26), "iFap", c.white, 19);
        const char* labels[] = { "View", "Grid", "List" };
        const char* backLabels[] = { "→| View", "→| Grid", "→| List" };
        const int back = int(backTarget());
        const int tabWidth = std::max(0, std::min(px(86), (width - px(94)) / 3));
        for (int i = 0; i < 3; ++i)
        {
            tabs[i] = { px(82) + tabWidth * i, px(11), tabWidth - px(3), px(30) };
            if (tabWidth >= px(37))
                theme::button(ui, tabs[i], i == back && tabWidth >= px(60) ? backLabels[i] : labels[i], c.lavender, int(mode) == i, true, 13);
        }
        std::string summary = fmt::format("{} images    {} tagged", count, tags.size());
        if (mode == Mode::View)
        {
            if (zoom > 0)
                summary += fmt::format("     ·     {:.1f}%", zoom * 100);
            summary += fmt::format("     ·     Tab   Return to {}", labels[back]);
        }
        else if (!notice.empty())
            summary += "     ·     " + notice;
        else if (!tags.empty() && mode != Mode::View)
            summary += "     ·     Ctrl + Delete   Move tagged files to trash";
        smaller = larger = {};
        int summaryEnd = width - px(12);
        if (mode == Mode::List)
        {
            const char* names[] = {"Name", "Size", "Type"};
            const int w = std::clamp((width - px(356)) / 3, 0, px(82));
            for (int i = 0; i < 3; ++i)
            {
                const bool active = sort == Sort(i);
                auto& button = sortButtons[i];
                button = {};
                if (w < px(52))
                    continue;
                button = {width - px(12) - (3 - i) * w, px(11), w - px(3), px(30)};
                const char* arrow = active ? (descending ? " ↓" : " ↑") : "";
                theme::button(ui, button, fmt::format("{}{}", names[i], arrow), theme::sky, active, true, 12);
            }
            if (sortButtons[0].w)
                summaryEnd = sortButtons[0].x - px(8);
        }
        if (mode == Mode::Grid && width >= px(422))
        {
            const char* sizes[] = { "Small", "Medium", "Large" };
            int gap = width >= px(504) ? px(76) : px(4);
            larger = {width - px(44), px(11), px(32), px(30)};
            smaller = {larger.x - gap - px(32), larger.y, larger.w, larger.h};
            theme::button(ui, smaller, "−", theme::sky, false, gridSize > 0, 17);
            theme::button(ui, larger, "+", theme::sky, false, gridSize < 2, 17);
            if (gap > px(4))
                ui.label(larger.x - gap / 2, px(26), sizes[gridSize], c.white, 13, true);
            summaryEnd = smaller.x - px(8);
        }
        // Small cells keep their image area. Expand the selected tile's
        // badges here when the header has room.
        if (mode == Mode::Grid && gridSize == 0 && !folders.selected && notice.empty())
        {
            if (auto badges = thumbnails.badges(selected))
            {
                auto expand = [&](size_t icon, const std::string& text)
                {
                    if (text.empty())
                        return;
                    const int w = badgeLabelWidth(ui, px(24), text);
                    if (summaryEnd - w >= px(362))
                    {
                        summaryEnd -= w;
                        badge(ui, {summaryEnd, px(14), w, px(24)}, icon, text, false, 3);
                    }
                };
                expand(theme::blocksIcon, badges->blocks);
                expand(theme::hdrIcon, badges->hdr);
                if (badges->icc && summaryEnd - badgeWidth(px(22)) - px(6) >= px(362))
                {
                    summaryEnd -= badgeWidth(px(22)) + px(6);
                    canvas.icon({summaryEnd, px(15), badgeWidth(px(22)), px(22)}, theme::iccIcon);
                }
            }
        }
        ui.caption({px(362), 0, summaryEnd - px(362), px(52)}, summary,
                   tags.empty() && notice.empty() ? c.muted : c.yellow);
    }

    void Browser::drawFiles(iris::Widgets& ui, VkExtent2D extent, const ImageFileIndexer& files, PreviewState previewState, const DecodeTask* task)
    {
        const int width = int(extent.width), height = int(extent.height);
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        auto& canvas = ui.canvas;
        const bool grid = mode == Mode::Grid;
        if (showWelcome())
        {
            canvas.preview({0, 0, width, height}, extent);
            const Rect box = instructionBox;
            ui.label(width / 2, box.y + box.h / 2, "Drop an image, folder or archive",
                     c.white, std::clamp(int(box.w / (19 * scale)), 10, 16), true);
        }

        if (!entryCount() && !showWelcome())
        {
            ui.label(width / 2, area.y + area.h / 2, files.isRunning() ? "Reading folder…" :
                     folders.children ? "No images or subfolders." : "Cannot read folder",
                     c.muted, 14, true);
        }
        auto badgesFor = [&](size_t index) -> const ImageBadges*
        {
            if (task && task->index == index && task->gpu_texture_ready)
                return &task->badges;
            return thumbnails.badges(index);
        };
        const bool small = grid && gridSize == 0;
        const int pad = px(small ? 3 : grid && gridSize == 2 ? 8 : 5);
        const size_t end = visibleEnd();
        const int indexWidth = grid ? 0 : listIndexWidth(ui, count);
        for (size_t row = firstRow * columns; row < end; ++row)
        {
            const bool folder = row < folders.size();
            const size_t i = folder ? size_t(-1) : fileAt(row - folders.size());
            Rect r = cell(row);
            const bool tagged = !folder && tags.contains(i);
            const bool current = row == entryPosition();
            const auto background = tagged ? c.yellow : grid ? c.ink : current ? c.hover : c.panel;
            const auto ink = tagged ? c.ink : c.white;
            if (current)
                canvas.draw({r.x, r.y, r.w, r.h - px(1)}, c.lavender);
            const int gap = grid ? pad : px(2);
            r = { r.x + gap, r.y + gap, r.w - 2 * gap, r.h - 2 * gap };
            canvas.draw(r, background);
            std::string name = folder ? (folders.isParent(row) ? ".." : folders.child(row).name) : files[i];
            if (folder && name.ends_with('/'))
                name.pop_back();
            if (grid)
            {
                Rect photo { r.x + pad, r.y + pad, r.w - 2 * pad, r.h - px(small ? 23 : 36) };
                if (tagged)
                    canvas.draw(photo, c.ink);
                auto region = folder ? nullptr : thumbnails.find(i);
                if (folder)
                    folders.drawIcon(ui, photo, row);
                else if (region && region->w)
                {
                    canvas.atlas(photo, *region);
                    photoBadges(ui, photo, badgesFor(i), small, area);
                }
                else if (photo.y + photo.h / 2 >= area.y && photo.y + photo.h / 2 < area.y + area.h)
                    ui.label(photo.x + photo.w / 2, photo.y + photo.h / 2,
                             region ? "No preview" : "…", c.muted, 12, true);
                const int labelHeight = px(small ? 16 : 18);
                const int labelY = photo.y + photo.h;
                const int inset = pad + px(4);
                if (labelY >= area.y && labelY + labelHeight <= area.y + area.h)
                    ui.caption({ r.x + inset, labelY, r.w - 2 * inset, labelHeight },
                               folder ? name : filesystem::removePath(name), ink, small ? 11 : 13);
            }
            else
            {
                if (folder)
                    folders.drawIcon(ui, {r.x + pad, r.y + px(3), px(29), r.h - px(6)}, row);
                else
                    ui.label(r.x + pad, r.y + r.h / 2, fmt::format("{}", row - folders.size() + 1), tagged ? ink : c.muted, 11);
                listCaption(ui, r, indexWidth, folder ? nullptr : badgesFor(i), name, ink);
            }
        }
        if (grid)
        {
            canvas.draw({0, 0, width, area.y}, c.ink);
            canvas.draw({0, area.y + area.h, width, height - area.y - area.h}, c.ink);
        }
        const int trackX = std::min(area.x + area.w + px(4), std::max(0, width - px(12)));
        ui.scrollbar(scrollbar, { trackX, area.y, px(8), area.h },
                     grid ? gridRow : double(firstRow), rows, double(lastRow()));
        preview = {};
        if (!grid && folders.selected)
        {
            const size_t row = *folders.selected;
            const int left = area.x + area.w + px(20);
            const int w = width - left - px(14);
            const bool parent = folders.isParent(row);
            const int summaryHeight = parent ? 0 : px(32);
            const int bottom = folders.drawIcon(ui, {left, area.y, w, area.h - px(36) - summaryHeight}, row);
            if (!parent && bottom > area.y)
            {
                const auto& stats = folderStats;
                const auto summary = stats.state == FolderStats::Counting ? "Counting images…" :
                                     stats.state == FolderStats::Unavailable ? "Size unavailable" :
                                     fmt::format("{} {}  ·  {}", stats.images, stats.images == 1 ? "image" : "images",
                                                 fileSize(stats.bytes));
                ui.label(left + w / 2, bottom + summaryHeight / 2, summary, c.lavender, 14, true);
            }
            ui.caption({left, area.y + area.h - px(32), w, px(32)},
                       parent ? folders.parent : folders.child(row).name, c.white, 14);
        }
        else if (!grid && count)
        {
            const int left = area.x + area.w + px(20);
            preview = { left, area.y, width - left - px(14), area.h - px(36) };
            if (previewState == PreviewState::Ready)
            {
                canvas.preview(preview, extent);
                photoBadges(ui, preview, badgesFor(selected));
            }
            else if (previewState != PreviewState::Pending)
                ui.label(left + preview.w / 2, preview.y + preview.h / 2,
                         previewState == PreviewState::Failed ? "Unavailable" : "Loading…", c.muted, 13, true);
            const auto file = files.source(selected);
            const int top = area.y + area.h - px(32);
            const int sizeWidth = std::min(preview.w, px(98));
            ui.caption({left, top, preview.w - sizeWidth - px(12), px(32)}, file.name, c.white, 14);
            ui.caption({left + preview.w - sizeWidth, top, sizeWidth, px(32)}, fileSize(file.bytes), c.lavender, 14);
        }
        canvas.draw({0, height - px(32), width, px(32)}, c.panel);
        ui.caption({px(16), height - px(32), width - px(32), px(32)},
                   grid ? "Click or Enter   Open folder     ·     U   Up     ·     1 2 3   Size     ·     Ctrl + wheel   Resize     ·     Click   View     ·     Space   Toggle tag     ·     Enter   Image only     ·     V   View     ·     L   List"
                        : "Click or Enter   Open folder     ·     U   Up     ·     ↑ ↓ or click   Select     ·     Click preview   View     ·     Space   Tag and advance     ·     Enter   Image only     ·     G   Grid",
                   c.muted, 12);
    }
}
