#pragma once

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <ShObjIdl.h>
#include <combaseapi.h>

#include <filesystem>
#include <string>

#include <EASTL/string.h>

//! Opens the native folder picker and writes the chosen directory into `out`.
//! TODO_EditorFileBrowser.md: temporary Win32 picker; replace with the editor's own file browser.
inline bool ChooseDirectory(eastl::string& out, const wchar_t* title = L"Open Project")
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool shouldUninitialize = SUCCEEDED(initialized);
    bool chosen = false;

    IFileOpenDialog* dialog = nullptr;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(result) && dialog != nullptr)
    {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options)))
        {
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(title);

        result = dialog->Show(GetActiveWindow());
        if (SUCCEEDED(result))
        {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item != nullptr)
            {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr)
                {
                    const std::filesystem::path directory(path);
                    CoTaskMemFree(path);

                    const std::string text = directory.generic_u8string();
                    out = eastl::string(text.c_str(), text.size());
                    chosen = true;
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (shouldUninitialize)
    {
        CoUninitialize();
    }
    return chosen;
}
