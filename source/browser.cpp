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

    void Browser::switchTo(Mode next)
    {
        const Mode from = clean ? returnMode : mode;
        if (next != from)
            previous = from;
        show(next);
    }

    void Browser::show(Mode next)
    {
        preview = {};
        dragging = -1;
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

    Rect Browser::viewport(int width, int height, float dpi) const
    {
        if (mode != Mode::View || clean)
            return { 0, 0, width, height };
        const int left = std::min(int(std::round(208 * dpi)), width / 3);
        const int top = std::min(int(std::round(52 * dpi)), height / 3);
        int strip = int(std::round((width - left < 540 * dpi ? 202 : 116) * dpi));
        if (height - top < strip + 80 * dpi)
            strip = 0;
        return { left, top, width - left, height - top - strip };
    }

    Rect Browser::histogram(Rect image) const
    {
        const int pad = int(std::round(14 * scale));
        bool stacked = image.w < 540 * scale;
        int left = stacked ? pad : std::min(int(480 * scale), image.w / 2);
        int width = image.w - left - pad;
        // Fullscreen stretches the strip with the window. Keep a readable plot.
        const int maxWidth = int(std::round((stacked ? 512 : 560) * scale));
        width = std::clamp(width, 1, maxWidth);
        return {image.x + left, image.y + image.h + int((stacked ? 132 : 29) * scale),
                width, int((stacked ? 60 : 76) * scale)};
    }

    namespace
    {
        struct Slider
        {
            float Adjustments::*field;
            float low, high, step;
        };
        constexpr Slider controls[] = {
            {&Adjustments::exposure, -10, 10, 0.1f},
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
        return clipButton.contains(x,y);
    }

    bool Browser::drag(ViewOptions& options)
    {
        if (dragging < 0 || options.mask)
            return false;
        const auto& s = controls[dragging];
        auto r = sliders[dragging];
        float t = std::clamp(float(x - r.x) / std::max(1, r.w), 0.0f, 1.0f);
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
        if (button == MOUSEBUTTON_LEFT && count == 0 && dragging >= 0)
        {
            dragging = -1;
            return true;
        }
        if (!overAdjustments() || options.mask)
            return false;
        auto& a = options.adjustments;
        if (button == MOUSEBUTTON_LEFT && count == 1 && clipButton.contains(x,y))
            a.clipping = !a.clipping;
        for (int i = 0; i < 3; ++i)
        {
            if (!sliders[i].contains(x,y) && !values[i].contains(x,y))
                continue;
            const auto& s = controls[i];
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
            clipButton = {};
            return;
        }

        // The histogram is rendered into the scene. Frame it without covering it.
        Rect h = histogram(image);
        int right = image.x + image.w;
        canvas.draw({image.x, top, image.w, h.y - top}, c.panel);
        canvas.draw({image.x, h.y, h.x - image.x, h.h}, c.panel);
        canvas.draw({h.x + h.w, h.y, right - h.x - h.w, h.h}, c.panel);
        canvas.draw({image.x, h.y + h.h, image.w, height - h.y - h.h}, c.panel);
        ui.caption({h.x, h.y - px(25), h.w, px(24)},
            options.mask ? "ALPHA     0 – 1" : hdr ? "RGB     −12 … +8 EV" : "RGB     sRGB   0 – 255", c.muted, 11);
        if (hdr && !options.mask && h.w > px(275))
            ui.label(h.x + h.w - px(73), h.y - px(13), "0 EV   White", c.yellow, 11);

        const int left = image.x + px(12);
        const int end = (image.w < 540 * scale ? right : h.x) - px(14);
        for (int i = 0; i < 3; ++i)
        {
            int y = top + px(10 + 34 * i);
            Rect label {left, y, px(78), px(26)};
            if (i == 2)
            {
                clipButton = label;
                ui.button(label, "Clipping", a.clipping && !options.mask, !options.mask, 12);
            }
            else
                ui.caption(label, i == 0 ? "Exposure" : "Sharpen", options.mask ? c.muted : c.white, 12);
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
            auto text = i == 1 ? fmt::format("{:.0f}%", value * 100) : fmt::format("{:+.1f} EV", value);
            ui.button(v, text, false, !options.mask, 12);
        }
    }

    void Browser::sortList(const ImageFileIndexer& files)
    {
        const size_t old = position();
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
        firstRow = position() > offset ? position() - offset : 0;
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
        return std::min(count, (firstRow + rows + (shift != 0)) * columns);
    }

    size_t Browser::lastRow() const
    {
        size_t total = (count + columns - 1) / columns;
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
        const size_t index = hit();
        if (index < count)
            selected = index;
    }

    void Browser::setGridSize(int size)
    {
        size = std::clamp(size, 0, 2);
        if (size == gridSize)
            return;
        // Reflow only the destination cells. Preserve the active file and
        // its vertical position while the column count changes.
        if (anchorY < 0 && selected < count && !reveal && cellHeight > 0)
        {
            int center = cell(selected).y + cellHeight / 2;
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
            if (count)
                selected = fileAt(std::clamp(position(), firstRow, std::min(count, firstRow + rows) - 1));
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
        if (count)
            selected = fileAt(std::clamp(position(), firstRow, std::min(count, firstRow + rows) - 1));
        reveal = false;
    }

    void Browser::step(Keycode key)
    {
        if (!count)
            return;
        s64 next = position();
        switch (key)
        {
            case KEYCODE_LEFT:
            case KEYCODE_RIGHT:
                if (mode == Mode::Grid)
                {
                    // Left from the first cell of a row lands on the last cell
                    // of the previous row. Right from the last cell lands on
                    // the first cell of the next row. The first and last images
                    // stop the move.
                    next += key == KEYCODE_LEFT ? -1 : 1;
                }
                else
                    next += key == KEYCODE_LEFT ? -1 : 1;
                break;
            case KEYCODE_UP:
                if (next >= columns)
                    next -= columns;
                break;
            case KEYCODE_DOWN:
                if (next + columns < s64(count))
                    next += columns;
                break;
            case KEYCODE_PAGE_UP:   next -= rows * columns; break;
            case KEYCODE_PAGE_DOWN: next += rows * columns; break;
            case KEYCODE_HOME: next = 0; break;
            case KEYCODE_END: next = count - 1; break;
            default: return;
        }
        selected = fileAt(size_t(std::clamp<s64>(next, 0, count - 1)));
        reveal = true;
    }

    void Browser::toggleTag()
    {
        const size_t index = selected;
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
        return index < count ? fileAt(index) : size_t(-1);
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
            if (checkerButton.contains(x, y)) return KEYCODE_B;
            if (associationButton.contains(x, y)) return KEYCODE_P;
            if (fitButton.contains(x, y)) return KEYCODE_0;
            if (actualButton.contains(x, y)) return KEYCODE_Z;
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
        const int h = std::max(1, height - px(108));
        const int oldColumns = columns;
        const int oldRows = rows;
        const bool grid = mode == Mode::Grid;
        // Scale the tile targets, then fit whole cells within the atlas budget.
        constexpr double factors[] = {2.0 / 3.0, 1.0, 1.5};
        auto tile = [&](int units) { return std::max(1, int(std::round(units * dpi * factors[gridSize]))); };
        columns = grid ? std::clamp(w / tile(196), 1, 16) : 1;
        int rowHeight = grid ? tile(174) : std::max(1, px(32));
        rows = std::clamp(h / rowHeight, 1, grid ? Thumbnails::capacity / columns - 1 : 256);
        cellWidth = grid ? w / columns : std::min(px(420), w * 2 / 5);
        cellHeight = h / rows;
        area = { px(14), px(64), cellWidth * columns, cellHeight * rows };
        if (grid && anchorY >= 0)
        {
            int offset = std::clamp(anchorY - area.y - cellHeight / 2, 0, area.h - cellHeight);
            double anchored = double(selected / columns) - double(offset) / cellHeight;
            gridRow = targetRow = std::clamp(anchored, 0.0, double(lastRow()));
            anchorY = -1;
            reveal = false;
        }
        else if (reveal || oldColumns != columns || oldRows != rows)
        {
            const size_t row = position() / columns;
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
        const bool loading = thumbnails.update(renderer, cache, selected, firstRow * columns, visibleEnd(), columns);
        return loading || gridRow != targetRow;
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

    static void fileInfo(iris::Widgets& ui, int width, int height, int y, const std::string& name, const DecodeTask* task)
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

        line("FILE", c.muted, 11);
        line(filesystem::removePath(name), c.white, 13);
        if (!task || task->source.name != name || !task->header_ready.load())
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
        y += px(6);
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
            const int row = std::clamp((height - px(494)) / 6, px(30), px(40));
            sidebar = {0, px(52), image.x, std::max(0, height - px(52))};
            // Reserve room for all 14 file and color rows, including optional fields.
            int content = px(82) + 6 * row + px(32) + 2 * px(29) + pad + 14 * px(19) + px(6) + px(36);
            sidebarLimit = std::max(0, content - height);
            sidebarOffset = std::min(sidebarOffset, sidebarLimit);
            if (sidebarOffset <= px(4))
                ui.caption({px(14), px(56) - sidebarOffset, image.x - px(24), px(22)}, "FILTER", c.muted, 11);
            int top = px(82) - sidebarOffset;
            auto visibleButton = [&](Rect r) {
                return r.y >= sidebar.y && r.y + r.h <= height - px(34);
            };
            auto button = [&](Rect& r, const char* text, bool active, bool enabled = true, int points = 12) {
                if (visibleButton(r))
                    ui.button(r, text, active, enabled, points);
                else
                    r = {};
            };
            const int width = image.x - px(20);
            const int half = (width - pad) / 2;
            auto iconButton = [&](Rect r, int icon, const char* label, bool active)
            {
                if (!visibleButton(r))
                    return Rect {};
                canvas.draw(r, active ? c.yellow : ui.hot(r) ? c.hover : c.idle, std::max(1, px(1)));
                const int inset = px(2);
                const int size = r.h - 2 * inset;
                if (r.w >= r.h)
                    canvas.icon({r.x + inset, r.y + inset, size, size}, icon);
                const int points = active && ui.px(12) < 16 ? 13 : 12;
                ui.caption({r.x + r.h + pad, r.y, r.w - r.h - pad, r.h}, label, active ? c.ink : c.white, points);
                return r;
            };
            const char* names[] = { "Nearest", "Bilinear", "Bicubic", "Catmull-Rom", "Lanczos 3" };
            for (int i = 0; i < 5; ++i, top += row)
                filters[i] = iconButton({px(10), top, width, row - px(3)}, i, names[i], int(options.filter) == i);

            alphaButton = iconButton({px(10), top, half, px(29)},
                                     options.mask ? 6 : 7, options.mask ? "Alpha" : "Color", false);
            checkerButton = {px(10) + half + pad, top, half, px(29)};
            button(checkerButton, "Checker", options.checker && !options.mask, !options.mask, 12);
            top += px(32);
            associationButton = {px(10), top, width, px(26)};
            bool premul = current && current->header_ready.load() && current->premultiplied;
            const char* label = options.alpha == AlphaMode::Auto ? (premul ? "Auto (premultiplied)" : "Auto (straight)") :
                                options.alpha == AlphaMode::Straight ? "Straight" : "Premultiplied";
            button(associationButton, label, false, options.checker && !options.mask, 12);
            top += px(29);
            fitButton = {px(10), top, half, px(26)};
            actualButton = {px(10) + half + pad, top, half, px(26)};
            button(fitButton, "Fit", false, true, 12);
            button(actualButton, "1:1", options.actualSize, true, 12);
            top += px(29);
            graphButton = iconButton({px(10), top, width, row - px(3)}, 5, "Usage graph", graphEnabled);
            if (selected < count)
                fileInfo(ui, image.x, height, top + row + pad, files[selected], current);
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
            drawFiles(ui, extent, files, previewState);

        canvas.draw({ 0, 0, width, px(52) }, c.panel);
        canvas.draw({ px(15), px(16), px(4), px(20) }, c.yellow);
        ui.label(px(27), px(26), "iFap", c.white, 19);
        const char* labels[] = { "View", "Grid", "List" };
        const char* backLabels[] = { "← View", "← Grid", "← List" };
        const int back = int(backTarget());
        const int tabWidth = std::max(0, std::min(px(86), (width - px(94)) / 3));
        for (int i = 0; i < 3; ++i)
        {
            tabs[i] = { px(82) + tabWidth * i, px(11), tabWidth - px(3), px(30) };
            if (tabWidth >= px(37))
                ui.button(tabs[i], i == back && tabWidth >= px(60) ? backLabels[i] : labels[i], int(mode) == i);
        }
        std::string summary = fmt::format("{} images    {} tagged", count, tags.size());
        if (mode == Mode::View)
        {
            if (zoom > 0)
                summary += fmt::format("     ·     {:.1f}%", zoom * 100);
            summary += fmt::format("     ·     Backspace   Return to {}", labels[back]);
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
                ui.button(button, fmt::format("{}{}", names[i], arrow), active, true, 12);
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
            ui.button(smaller, "−", false, gridSize > 0, 17);
            ui.button(larger, "+", false, gridSize < 2, 17);
            if (gap > px(4))
                ui.label(larger.x - gap / 2, px(26), sizes[gridSize], c.white, 13, true);
            summaryEnd = smaller.x - px(8);
        }
        ui.caption({px(362), 0, summaryEnd - px(362), px(52)}, summary,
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
        {
            canvas.preview({0, 0, width, height}, extent);
            const Rect box = instructionBox;
            ui.label(width / 2, box.y + box.h / 2, "Drop an image, folder or archive",
                     c.white, std::clamp(int(box.w / (19 * scale)), 10, 16), true);
        }

        const bool small = grid && gridSize == 0;
        const int pad = px(small ? 3 : grid && gridSize == 2 ? 8 : 5);
        const size_t end = visibleEnd();
        for (size_t row = firstRow * columns; row < end; ++row)
        {
            const size_t i = fileAt(row);
            Rect r = cell(row);
            const bool tagged = tags.contains(i);
            const bool current = i == selected;
            const auto background = tagged ? c.yellow : grid ? c.ink : current ? c.hover : c.panel;
            const auto ink = tagged ? c.ink : c.white;
            if (current)
                canvas.draw({r.x, r.y, r.w, r.h - px(1)}, c.lavender);
            const int gap = grid ? pad : px(2);
            r = { r.x + gap, r.y + gap, r.w - 2 * gap, r.h - 2 * gap };
            canvas.draw(r, background);
            auto name = files[i];
            if (grid)
            {
                Rect photo { r.x + pad, r.y + pad, r.w - 2 * pad, r.h - px(small ? 23 : 36) };
                if (tagged)
                    canvas.draw(photo, c.ink);
                auto region = thumbnails.find(i);
                if (region && region->w)
                    canvas.atlas(photo, *region);
                else if (photo.y + photo.h / 2 >= area.y && photo.y + photo.h / 2 < area.y + area.h)
                    ui.label(photo.x + photo.w / 2, photo.y + photo.h / 2,
                             region ? "No preview" : "…", c.muted, 12, true);
                int labelHeight = px(small ? 20 : 30);
                int inset = px(small ? 4 : 9);
                if (r.y + r.h >= area.y + labelHeight && r.y + r.h <= area.y + area.h)
                    ui.caption({ r.x + inset, r.y + r.h - labelHeight, r.w - 2 * inset, labelHeight },
                               filesystem::removePath(name), ink, small ? 11 : 13);
            }
            else
            {
                ui.label(r.x + pad, r.y + r.h / 2, fmt::format("{}", row + 1), tagged ? ink : c.muted, 11);
                ui.caption({ r.x + px(50), r.y, r.w - px(60), r.h }, name, ink);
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
        if (!grid && count)
        {
            const int left = area.x + area.w + px(20);
            preview = { left, area.y, width - left - px(14), area.h - px(36) };
            if (previewState == PreviewState::Ready)
                canvas.preview(preview, extent);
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
                   grid ? "1 2 3   Size     ·     Ctrl + wheel   Resize     ·     Click   View     ·     Space   Toggle tag     ·     Enter   Image only     ·     V   View     ·     L   List"
                        : "↑ ↓ or click   Select     ·     Click preview   View     ·     Space   Tag and advance     ·     Enter   Image only     ·     G   Grid",
                   c.muted, 12);
    }
}
