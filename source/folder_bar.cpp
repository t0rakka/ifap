#include "folder_bar.hpp"
#include "theme.hpp"
#include <filesystem>
#include <mango/core/string.hpp>


namespace ifap
{
    using namespace mango;

    void FolderBar::reset(const std::string& root, IndexOptions settings)
    {
        *this = {};
        options = settings;
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path input(std::u8string(root.begin(), root.end()));
        auto dir = fs::absolute(input.empty() ? fs::path(".") : input, ec);
        if (ec)
            return;
        dir = dir.lexically_normal();
        if (!dir.has_filename())
            dir = dir.parent_path();
        auto directoryName = [](const fs::path& p) {
            auto text = p.generic_u8string();
            if (!text.empty() && text.back() != u8'/')
                text += u8'/';
            return std::string(text.begin(), text.end());
        };
        path = directoryName(dir);
        if (dir != dir.root_path())
            parent = directoryName(dir.parent_path());
    }

    void FolderBar::update(const ImageFileIndexer& files)
    {
        if (path.empty() || children)
            return;
        children = files.directories();
        if (children && !highlight.empty())
        {
            if (highlight == ".." && !parent.empty())
                selected = 0;
            for (size_t i = 0; i < children->size(); ++i)
            {
                if ((*children)[i].name == highlight)
                {
                    selected = i + (parent.empty() ? 0 : 1);
                    break;
                }
            }
            highlight.clear();
        }
    }

    void FolderBar::draw(iris::Widgets& ui, int width)
    {
        auto px = [&](int n) { return ui.px(n); };
        const auto& c = ui.colors;
        ui.canvas.draw({0, px(52), width, px(38)}, c.panel);
        scope = {width - px(116), px(53), px(102), px(28)};
        theme::toggle(ui, scope, "Recursive", theme::seafoam, options.recursive, true);
        hidden = {scope.x - px(88), scope.y, px(84), scope.h};
        theme::toggle(ui, hidden, "Hidden", theme::seafoam, options.showHidden, true);
        up = {};
        int left = px(14);
        if (!path.empty() && hidden.x >= px(80))
        {
            up = {left, scope.y, px(56), scope.h};
            theme::button(ui, up, "↑ Up", theme::sky, false, !parent.empty(), 13);
            left += up.w + px(8);
        }
        const int available = hidden.x - left - px(10);
        if (path.empty())
        {
            ui.caption({left, scope.y, available, scope.h}, "O   Browse working directory", c.muted, 13);
            return;
        }
        // Keep the current folder visible when the parent path is long.
        const size_t capacity = std::max(0, available - px(16)) / std::max(1, px(8));
        std::string_view tail = path;
        while (tail.size() > capacity)
        {
            size_t slash = tail.find('/');
            if (slash == tail.npos || slash + 1 == tail.size())
                break;
            tail.remove_prefix(slash + 1);
        }
        ui.caption({left, scope.y, available, scope.h},
                   tail.size() == path.size() ? path : "…/" + std::string(tail), c.white, 13);
    }

    static theme::FolderIcon folderIcon(const Directory& entry)
    {
        using Icon = theme::FolderIcon;
        if (!entry.archive)
            return Icon::Folder;

        std::string_view name = entry.name;
        if (name.ends_with('/'))
            name.remove_suffix(1);
        const auto ext = toLower(filesystem::getExtension(name));
        if (ext == ".zip" || ext == ".cbz" || ext == ".apk" || ext == ".zipx" || ext == ".pk3")
            return Icon::Zip;
        if (ext == ".7z" || ext == ".cb7")
            return Icon::SevenZip;
        if (ext == ".rar" || ext == ".cbr")
            return Icon::Rar;
        if (ext == ".iso")
            return Icon::Iso;
        if (ext == ".hbs")
            return Icon::Hbs;
        return Icon::Folder;
    }

    int FolderBar::drawIcon(iris::Widgets& ui, iris::Rect box, size_t row) const
    {
        const auto icon = isParent(row) ? theme::FolderIcon::Parent : folderIcon(child(row));
        const int size = std::min({box.w, box.h, ui.px(192), 320});
        if (size <= 0)
            return box.y;
        const size_t index = theme::folderIconBase + 2 * size_t(icon) + (size <= 64);
        const int top = box.y + (box.h - size) / 2;
        ui.canvas.icon({box.x + (box.w - size) / 2, top, size, size}, index);
        return top + size;
    }
}
