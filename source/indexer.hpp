/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include <memory>
#include <set>
#include <vector>
#include <mango/core/thread.hpp>
#include <mango/filesystem/path.hpp>

namespace ifap
{

    // Produced while compacting the file list. All consumers use the same
    // old indices, even if the indexer is still appending another folder.
    struct IndexRemap
    {
        static constexpr size_t removed = size_t(-1);
        std::vector<size_t> indices;

        size_t operator[](size_t old) const
        {
            return old < indices.size() ? indices[old] : removed;
        }

        void apply(std::vector<size_t>& entries) const;
    };

    // The UI uses a root-relative name. File opens start at the innermost
    // container and skip the prefix that its mapper has already consumed.
    struct ImageSource
    {
        std::shared_ptr<mango::filesystem::Path> path;
        std::string name;
        size_t offset = 0;
        bool archived = false;
        mango::u64 bytes = 0;

        std::string member() const { return name.substr(offset); }
    };

    class ImageFileIndexer
    {
    protected:
        using Path = mango::filesystem::Path;

        mango::SerialQueue m_queue;
        std::atomic<bool> m_running { false };
        std::atomic<bool> m_stop { false };
        mutable std::mutex m_mutex;

        std::vector<ImageSource> m_files;

        void reset();
        void folder(const std::shared_ptr<Path>& path, const std::shared_ptr<Path>& owner,
                    size_t rootLength, bool archived);

    public:
        ImageFileIndexer();
        ~ImageFileIndexer();

        bool isRunning() const;

        void start(std::shared_ptr<Path> root);
        void stop();
        IndexRemap forget(const std::set<size_t>& indices);

        ImageSource source(size_t index) const;
        size_t size() const;
        std::string operator [] (size_t index) const;
    };

} // namespace ifap
