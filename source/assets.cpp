/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#include "assets.hpp"

#include <mango/core/print.hpp>
#include <mango/filesystem/path.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
#else
#include <unistd.h>
#endif

namespace ifap::assets
{
    namespace
    {
        std::unique_ptr<mango::filesystem::Path> g_data;

        std::string executablePath()
        {
#if defined(_WIN32)
            std::wstring wide(MAX_PATH, L'\0');
            for (;;)
            {
                const DWORD n = GetModuleFileNameW(nullptr, wide.data(), DWORD(wide.size()));
                if (!n)
                    return {};
                if (n < wide.size())
                {
                    wide.resize(n);
                    break;
                }
                wide.resize(wide.size() * 2);
            }

            const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()),
                nullptr, 0, nullptr, nullptr);
            std::string utf8(size_t(std::max(bytes, 0)), '\0');
            if (bytes > 0)
            {
                WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()),
                    utf8.data(), bytes, nullptr, nullptr);
            }
            return utf8;
#elif defined(__APPLE__)
            uint32_t size = 0;
            _NSGetExecutablePath(nullptr, &size);
            std::string path(size, '\0');
            if (_NSGetExecutablePath(path.data(), &size) != 0)
                return {};
            path.resize(std::strlen(path.c_str()));
            std::error_code error;
            const auto resolved = std::filesystem::weakly_canonical(path, error);
            return error ? path : resolved.string();
#else
            std::string path(4096, '\0');
            const ssize_t n = readlink("/proc/self/exe", path.data(), path.size() - 1);
            if (n <= 0)
                return {};
            path.resize(size_t(n));
            return path;
#endif
        }

        std::string withSlash(std::string path)
        {
            for (char& c : path)
            {
                if (c == '\\')
                    c = '/';
            }
            if (path.empty() || path.back() != '/')
                path.push_back('/');
            return path;
        }

        bool fileExists(const std::string& filename)
        {
            std::error_code error;
            return std::filesystem::is_regular_file(filename, error);
        }
    }

    void initialize()
    {
        const std::string exe = executablePath();
        const std::string exeDir = withSlash(mango::filesystem::getPath(exe));
        const std::string archive = exeDir + "ifap.hbs";

        std::string root;
        if (fileExists(archive))
        {
            root = archive + "/";
        }
        else
        {
            std::error_code error;
            const auto folder = std::filesystem::weakly_canonical(std::filesystem::path(exeDir) / ".." / "data", error);
            root = withSlash(error ? (exeDir + "../data") : folder.string());
        }

        g_data = std::make_unique<mango::filesystem::Path>(root);
        mango::printLine(mango::Print::Info, "Assets: {}", g_data->pathname());
    }

    const mango::filesystem::Path& data()
    {
        return *g_data;
    }
}
