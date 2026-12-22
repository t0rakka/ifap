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
        }
    }

    void ImageFileIndexer::folder(const std::shared_ptr<Path>& path, const std::shared_ptr<Path>& owner,
                                  size_t rootLength, bool archived)
    {
        std::vector<std::pair<std::string, u64>> names;
        std::vector<std::pair<std::string, bool>> subfolders;
        {
            std::lock_guard lock(filesystem_mutex);
            for (const auto& info : *path)
            {
                if (m_stop)
                    return;
                if (info.isEncrypted())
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
            for (const auto& [name, bytes] : names)
                m_files.push_back({owner, prefix + name, offset, archived, bytes});
        }

        for (const auto& [name, container] : subfolders)
        {
            if (m_stop)
                return;
            std::shared_ptr<Path> child;
            try
            {
                std::lock_guard lock(filesystem_mutex);
                child = std::make_shared<Path>(*path, name);
            }
            catch (const std::exception& e)
            {
                printLine(Print::Warning, "Skipping {}{}: {}", path->pathname(), name, e.what());
                continue;
            }
            // Mango keeps the parent mapper and backing memory alive. Ordinary
            // directories share the same owner, even deep inside an archive.
            folder(child, container ? child : owner, rootLength, archived || container);
        }
    }

    bool ImageFileIndexer::isRunning() const
    {
        return m_running;
    }

    void ImageFileIndexer::start(std::shared_ptr<Path> root)
    {
        reset();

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
                continue;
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
