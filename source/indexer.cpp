/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2025 Twilight 3D Finland Oy. All rights reserved.
*/
#include <mango/core/timer.hpp>
#include <mango/core/string.hpp>
#include <mango/core/system.hpp>
#include <mango/image/decoder.hpp>
#include "context.hpp"
#include "indexer.hpp"

namespace ifap
{
    using namespace mango;

    // -----------------------------------------------------------------------
    // ImageFileIndexer
    // -----------------------------------------------------------------------

    ImageFileIndexer::ImageFileIndexer()
    {
    }

    ImageFileIndexer::~ImageFileIndexer()
    {
        reset();
    }

    void ImageFileIndexer::reset()
    {
        stop();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_files.clear();
            m_directories.reset();
            m_stats.clear();
            m_requestedFolder.clear();
        }
    }

    bool ImageFileIndexer::visible(const filesystem::FileInfo& info) const
    {
        return !info.isEncrypted() && (m_options.showHidden || !info.name.starts_with('.'));
    }

    void ImageFileIndexer::folder(const std::shared_ptr<Path>& path, const std::shared_ptr<Path>& owner,
                                  size_t rootLength, bool archived)
    {
        std::vector<std::pair<std::string, u64>> names;
        std::vector<Directory> subfolders;
        {
            std::lock_guard lock(filesystem_mutex);
            // A restored local Path may have cached entries that have since
            // moved to trash. Containers are read-only and can reuse the index.
            filesystem::FileIndex fresh;
            const bool refresh = !archived && path->pathname().size() == rootLength;
            if (refresh)
            {
                filesystem::Mapper& mapper = *path;
                mapper.getIndex(fresh, mapper.basepath());
            }
            for (const auto& info : refresh ? fresh : path->getIndex())
            {
                if (m_stop)
                    return;
                if (!visible(info))
                    continue;
                if (info.isDirectory())
                    subfolders.emplace_back(info.name, info.isContainer());
                else if (image::isImageDecoder(info.name))
                    names.emplace_back(info.name, info.size);
            }
        }

        if (!names.empty())
        {
            std::sort(names.begin(), names.end());
            const auto prefix = path->pathname().substr(rootLength);
            const size_t offset = owner->pathname().size() - rootLength;
            std::lock_guard lock(m_mutex);
            // Account for each batch under its first child, including nested archives.
            FolderStats* stats = prefix.empty() ? nullptr : &m_stats[prefix.substr(0, prefix.find('/') + 1)];
            for (const auto& [name, bytes] : names)
            {
                m_files.push_back({owner, prefix + name, offset, archived, bytes});
                if (stats)
                {
                    ++stats->images;
                    stats->bytes += bytes;
                }
            }
        }

        if (path->pathname().size() == rootLength)
        {
            // Publish direct children even for an empty folder. Preserve the
            // original traversal order for the recursive image collection.
            auto children = std::make_shared<std::vector<Directory>>(subfolders);
            std::sort(children->begin(), children->end(), [](const auto& a, const auto& b) {
                return a.name < b.name;
            });
            std::lock_guard lock(m_mutex);
            m_directories = std::move(children);
        }
        if (!m_options.recursive)
            return;

        for (const auto& [name, container] : subfolders)
        {
            if (m_stop)
                return;
            try
            {
                std::shared_ptr<Path> child;
                {
                    std::lock_guard lock(filesystem_mutex);
                    child = std::make_shared<Path>(*path, name);
                }
                // Ordinary directories share the enclosing archive's owner.
                folder(child, container ? child : owner, rootLength, archived || container);
            }
            catch (const std::exception& e)
            {
                printLine(Print::Warning, "Skipping {}{}: {}", path->pathname(), name, e.what());
                const auto relative = path->pathname().substr(rootLength) + name;
                std::lock_guard lock(m_mutex);
                m_stats[relative.substr(0, relative.find('/') + 1)].state = FolderStats::Unavailable;
                continue;
            }
            if (path->pathname().size() == rootLength)
            {
                std::lock_guard lock(m_mutex);
                auto& stats = m_stats[name];
                if (stats.state == FolderStats::Counting)
                    stats.state = FolderStats::Ready;
            }
        }
    }

    FolderStats ImageFileIndexer::folderStats(const std::shared_ptr<Path>& root, const std::string& name,
                                              const std::function<void()>& wake)
    {
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_stats.find(name); it != m_stats.end())
                return it->second;
            if (m_options.recursive)
                return {m_running ? FolderStats::Counting : FolderStats::Unavailable};
            if (m_requestedFolder == name)
                return {};
            m_requestedFolder = name;
        }

        // Without recursive indexing only inspect the selected child. Skip
        // queued rows the user has already moved past.
        m_queue.enqueue([this, root, name, wake] {
            {
                std::lock_guard lock(m_mutex);
                if (m_requestedFolder != name || m_stats.contains(name))
                    return;
            }
            FolderStats stats {FolderStats::Ready};
            try
            {
                std::lock_guard lock(filesystem_mutex);
                Path child(*root, name);
                for (const auto& info : child.getIndex())
                {
                    if (m_stop)
                        return;
                    if (visible(info) && !info.isDirectory() && image::isImageDecoder(info.name))
                    {
                        ++stats.images;
                        stats.bytes += info.size;
                    }
                }
            }
            catch (const std::exception&)
            {
                stats.state = FolderStats::Unavailable;
            }
            {
                std::lock_guard lock(m_mutex);
                m_stats[name] = stats;
            }
            if (wake && !m_stop)
                wake();
        });
        return {};
    }

    bool ImageFileIndexer::isRunning() const
    {
        return m_running;
    }

    std::shared_ptr<const std::vector<Directory>> ImageFileIndexer::directories() const
    {
        std::lock_guard lock(m_mutex);
        return m_directories;
    }

    void ImageFileIndexer::start(std::shared_ptr<Path> root, IndexOptions options)
    {
        reset();
        m_options = options;

        m_running = true;
        m_stop = false;

        m_queue.enqueue([this, root = std::move(root)]
        {
            u64 time0 = mango::Time::ms();
            printLine(Print::Info, "Indexer: start.");

            try
            {
                // For an explicit path inside an archive, Mango has already
                // consumed the container prefix before indexing starts.
                const filesystem::Mapper& mapper = *root;
                folder(root, root, root->pathname().size(), mapper.basepath() != root->pathname());
            }
            catch (const std::exception& e)
            {
                printLine(Print::Warning, "Indexing {}: {}", root->pathname(), e.what());
            }

            u64 time1 = mango::Time::ms();
            printLine(Print::Info, "Indexer: complete {} ms.", time1 - time0);

            m_running = false;
        });
    }

    void ImageFileIndexer::stop()
    {
        m_stop = true;
        m_queue.cancel();
        m_queue.wait();
    }

    void IndexRemap::apply(std::vector<size_t>& entries) const
    {
        size_t write = 0;
        for (size_t old : entries)
        {
            size_t index = (*this)[old];
            if (index != removed)
                entries[write++] = index;
        }
        entries.resize(write);
    }

    IndexRemap ImageFileIndexer::forget(const std::set<size_t>& indices)
    {
        std::lock_guard lock(m_mutex);
        IndexRemap remap;
        remap.indices.resize(m_files.size(), IndexRemap::removed);
        size_t write = 0;
        for (size_t i = 0; i < m_files.size(); ++i)
        {
            if (indices.contains(i))
            {
                const auto& file = m_files[i];
                if (const auto slash = file.name.find('/'); slash != std::string::npos)
                {
                    auto& stats = m_stats.at(file.name.substr(0, slash + 1));
                    --stats.images;
                    stats.bytes -= file.bytes;
                }
                continue;
            }
            remap.indices[i] = write;
            if (write != i)
                m_files[write] = std::move(m_files[i]);
            ++write;
        }
        m_files.resize(write);
        return remap;
    }

    size_t ImageFileIndexer::size() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_files.size();
    }

    size_t ImageFileIndexer::find(const std::string& name) const
    {
        std::lock_guard lock(m_mutex);
        for (size_t i = 0; i < m_files.size(); ++i)
            if (m_files[i].name == name)
                return i;
        return -1u;
    }

    ImageSource ImageFileIndexer::source(size_t index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (index >= m_files.size())
        {
            return {};
        }
        return m_files[index];
    }

    std::string ImageFileIndexer::operator [] (size_t index) const
    {
        std::lock_guard lock(m_mutex);
        return index < m_files.size() ? m_files[index].name : std::string();
    }

} // namespace ifap
