#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <ShlObj.h>
#include <KnownFolders.h>
#include <combaseapi.h>

#include <filesystem>
#include <string>

#include <EASTL/string.h>

//! Per-user directory for editor settings; not created here.
inline eastl::string UserDataDirectory()
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool shouldUninitialize = SUCCEEDED(initialized);

    eastl::string result;
    PWSTR localAppData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData))
        && localAppData != nullptr)
    {
        const std::filesystem::path directory = std::filesystem::path(localAppData) / "SparkEditor";
        const std::string text = directory.generic_u8string();
        result = eastl::string(text.c_str(), text.size());
        CoTaskMemFree(localAppData);
    }

    if (shouldUninitialize)
    {
        CoUninitialize();
    }
    return result;
}

#else

#include <EASTL/string.h>

//! No persistent editor location on this platform yet.
inline eastl::string UserDataDirectory()
{
    return {};
}

#endif
