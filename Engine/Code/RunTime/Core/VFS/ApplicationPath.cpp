#include "ApplicationPath.h"

#include <filesystem>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace Spark
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string ToStd(eastl::string_view value)
        {
            return std::string(value.data(), value.size());
        }

        eastl::string FromStd(std::string value)
        {
            return eastl::string(value.c_str(), value.size());
        }

        eastl::string PathString(const fs::path& path)
        {
            const std::string text = path.lexically_normal().generic_u8string();
            return FromStd(text);
        }
    }

    eastl::string ExecutableDirectory()
    {
#if defined(_WIN32)
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                static_cast<DWORD>(buffer.size()));
            if (length == 0)
            {
                return {};
            }
            if (length < buffer.size())
            {
                buffer.resize(length);
                break;
            }
            if (buffer.size() >= 32768)
            {
                return {};
            }
            buffer.resize(buffer.size() * 2);
        }
        return PathString(fs::path(buffer).parent_path());
#elif defined(__linux__)
        std::error_code ec;
        const fs::path executable = fs::read_symlink("/proc/self/exe", ec);
        if (ec || executable.empty())
        {
            return {};
        }
        return PathString(executable.parent_path());
#else
        return {};
#endif
    }

    eastl::string ExecutableRelativePath(eastl::string_view relativePath)
    {
        const fs::path relative(ToStd(relativePath));
        if (relative.empty())
        {
            return {};
        }

        const eastl::string executableDirectory = ExecutableDirectory();
        if (executableDirectory.empty())
        {
            return {};
        }
        return PathString(fs::path(ToStd(executableDirectory)) / relative);
    }
}
