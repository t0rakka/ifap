/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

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

    class ImageFileIndexer
    {
    protected:
        using Path = mango::filesystem::Path;

        mango::SerialQueue m_queue;
        std::atomic<bool> m_running { false };
        std::atomic<bool> m_stop { false };
        mutable std::mutex m_mutex;

        std::vector<std::string> m_filenames;

        void reset();
        void folder(const Path& path, const std::string& prefix, int depth);

    public:
        ImageFileIndexer();
        ~ImageFileIndexer();

        bool isRunning() const;

        void start(const std::string& pathname);
        void stop();
        IndexRemap forget(const std::set<size_t>& indices);

        size_t size() const;
        std::string operator [] (size_t index) const;
    };

} // namespace ifap
