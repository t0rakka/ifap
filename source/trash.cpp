#include "browser.hpp"
#include <algorithm>
#include <filesystem>
#include <set>

#if defined(_WIN32)
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#elif defined(__linux__)
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace ifap
{
    namespace fs = std::filesystem;

#if defined(__APPLE__)
    bool moveToTrash(const fs::path& path);
#else
    static bool moveToTrash(const fs::path& path)
    {
#if defined(_WIN32)
        using Microsoft::WRL::ComPtr;
        struct Apartment
        {
            HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
        } com;
        if (FAILED(com.status))
            return false;
        ComPtr<IFileOperation> operation;
        ComPtr<IShellItem> item;
        BOOL aborted = TRUE;
        return SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(operation.GetAddressOf()))) &&
               SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.GetAddressOf()))) &&
               SUCCEEDED(operation->SetOperationFlags(FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE |
                         FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING)) &&
               SUCCEEDED(operation->DeleteItem(item.Get(), nullptr)) &&
               SUCCEEDED(operation->PerformOperations()) &&
               SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted;
#elif defined(__linux__)
        // No shell interpolation and no permanent-delete fallback.
        std::string file = path.native();
        char program[] = "/usr/bin/gio", command[] = "trash", separator[] = "--";
        char* argv[] = { program, command, separator, file.data(), nullptr };
        pid_t pid;
        if (posix_spawn(&pid, program, nullptr, nullptr, argv, environ) != 0)
            return false;
        int status = 0;
        while (waitpid(pid, &status, 0) < 0)
            if (errno != EINTR)
                return false;
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#else
        return false;
#endif
    }
#endif

    static fs::path localPath(const std::string& name)
    {
        return fs::path(std::u8string(name.begin(), name.end()));
    }

    static bool trashLocal(const fs::path& root, const std::string& name)
    {
        // Virtual archive members, traversal and symlinks are never deletion targets.
        const auto relative = localPath(name);
        if (relative.empty() || relative.has_root_path())
            return false;
        std::error_code ec;
        auto file = root;
        for (const auto& part : relative)
        {
            if (part == ".." || part == ".")
                return false;
            file /= part;
            if (fs::is_symlink(fs::symlink_status(file, ec)) || ec)
                return false;
        }
        if (!fs::is_regular_file(file, ec) || ec || !moveToTrash(file))
            return false;
        return !fs::exists(file, ec) && !ec;
    }

    bool Browser::trashTagged(TextureCache& cache)
    {
        if (tags.empty() || !cache.path())
            return false;
        const ImageFileIndexer& files = cache;
        const auto path = localPath(cache.path()->pathname());
        std::error_code ec;
        const auto root = fs::canonical(path.empty() ? fs::path(".") : path, ec);
        std::set<size_t> removed;
        if (!ec && fs::is_directory(root, ec))
        {
            for (size_t index : tags)
            {
                auto source = files.source(index);
                if (source.path && !source.archived && trashLocal(root, source.name))
                    removed.insert(index);
            }
        }
        const size_t failed = tags.size() - removed.size();
        notice = fmt::format("{} moved to trash", removed.size());
        if (failed)
            notice += fmt::format("   ·   {} could not be moved", failed);
        if (removed.empty())
            return false;

        // Compact all index-based state together. Failed entries remain tagged.
        const auto map = cache.forget(removed);
        thumbnails.remap(map);
        std::unordered_set<size_t> remaining;
        for (size_t index : tags)
            if (map[index] != IndexRemap::removed)
                remaining.insert(map[index]);
        tags.swap(remaining);

        // Choose a surviving neighbor in display order before compacting list rows.
        if (mode == Mode::List && map[selected] == IndexRemap::removed)
        {
            size_t row = position();
            while (row + 1 < count && map[fileAt(row)] == IndexRemap::removed)
                ++row;
            while (row && map[fileAt(row)] == IndexRemap::removed)
                --row;
            selected = fileAt(row);
        }
        order.clear();
        positions.clear();

        // Keep the selected file, or advance over deleted neighbors.
        while (selected < map.indices.size() && map[selected] == IndexRemap::removed)
            ++selected;
        count = files.size();
        selected = count ? std::min(map[selected], count - 1) : 0;
        reveal = true;
        return true;
    }
}
