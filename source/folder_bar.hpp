#pragma once

#include "indexer.hpp"
#include <iris/widgets.hpp>
#include <optional>

namespace ifap
{
    // Folders form a prefix of the displayed entries. Image indices stay
    // independent of it, including in the tag set and thumbnail cache.
    struct FolderBar
    {
        enum class Action { Up, Open, Recursive, Hidden, Browse };

        std::string path, parent, highlight;
        IndexOptions options;
        std::shared_ptr<const std::vector<Directory>> children;
        std::optional<size_t> selected;
        size_t restoreRow = 0;
        iris::Rect up {}, scope {}, hidden {};

        std::optional<Action> actionAt(int x, int y) const
        {
            if (!parent.empty() && up.contains(x, y))
                return Action::Up;
            if (scope.contains(x, y))
                return Action::Recursive;
            if (hidden.contains(x, y))
                return Action::Hidden;
            return {};
        }

        void reset(const std::string& root, IndexOptions settings);
        void update(const ImageFileIndexer& files);
        size_t size() const { return (parent.empty() ? 0 : 1) + (children ? children->size() : 0); }
        bool isParent(size_t row) const { return !parent.empty() && row == 0; }
        const Directory& child(size_t row) const { return (*children)[row - (parent.empty() ? 0 : 1)]; }
        void draw(iris::Widgets& ui, int width);
        // Returns the bottom edge for a caption directly below the icon.
        int drawIcon(iris::Widgets& ui, iris::Rect box, size_t row) const;
    };
}
