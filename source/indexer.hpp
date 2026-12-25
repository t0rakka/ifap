/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include <functional>
#include <memory>
#include <unordered_map>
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

    struct IndexOptions
    {
        bool recursive = true;
        bool showHidden = false;
    };

    struct Directory
    {
        std::string name;
        bool archive;
    };

    struct FolderStats
    {
        enum State { Counting, Ready, Unavailable } state = Counting;
        size_t images = 0;
        mango::u64 bytes = 0;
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
        std::shared_ptr<const std::vector<Directory>> m_directories;
        IndexOptions m_options;
        std::unordered_map<std::string, FolderStats> m_stats;
        std::string m_requestedFolder;

        bool visible(const mango::filesystem::FileInfo& info) const;

        void reset();
        void folder(const std::shared_ptr<Path>& path, const std::shared_ptr<Path>& owner,
                    size_t rootLength, bool archived);

    public:
        ImageFileIndexer();
        ~ImageFileIndexer();

        bool isRunning() const;

        void start(std::shared_ptr<Path> root, IndexOptions options);
        std::shared_ptr<const std::vector<Directory>> directories() const;
        FolderStats folderStats(const std::shared_ptr<Path>& root, const std::string& name,
                                const std::function<void()>& wake);
        void stop();
        IndexRemap forget(const std::set<size_t>& indices);

        ImageSource source(size_t index) const;
        size_t size() const;
        size_t find(const std::string& name) const;
        std::string operator [] (size_t index) const;
    };

} // namespace ifap
