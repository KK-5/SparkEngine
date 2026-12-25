#include "ProjectSystem.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <nlohmann/json.hpp>

#include <Log/ILogSystem.h>
#include <Resource/AssetManagerInterface.h>
#include <Serialization/Json.h>
#include <VFS/FileSystem.h>

#include "Platform/Windows/UserDataPath.h"

namespace Editor
{
    using namespace Spark;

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
            return FromStd(path.lexically_normal().generic_u8string());
        }

        bool HasProjectMount(const Spark::FileSystem& fileSystem)
        {
            for (const eastl::string& mount : fileSystem.GetMountNames())
            {
                if (mount == "project")
                {
                    return true;
                }
            }
            return false;
        }

        fs::path SettingsPath()
        {
            const eastl::string directory = UserDataDirectory();
            if (directory.empty())
            {
                return {};
            }
            return fs::path(ToStd(directory)) / "settings.json";
        }

        bool MakeProjectInfo(const std::string& rootText, ProjectInfo& out)
        {
            if (rootText.empty())
            {
                return false;
            }

            std::error_code error;
            const fs::path root = fs::absolute(fs::path(rootText), error).lexically_normal();
            if (error)
            {
                return false;
            }

            const fs::path assetRoot = root / "Asset";
            if (!fs::is_directory(assetRoot, error))
            {
                return false;
            }

            out.m_root = PathString(root);
            out.m_assetRoot = PathString(assetRoot);
            std::string name = root.filename().generic_u8string();
            if (name.empty())
            {
                name = root.generic_u8string();
            }
            out.m_name = FromStd(name);
            return true;
        }
    }

    void ProjectSystem::InitInternal()
    {
        Spark::TickBus::Handler::BusConnect();
        LoadRecent();
    }

    void ProjectSystem::ShutdownInternal()
    {
        Spark::TickBus::Handler::BusDisconnect();

        if (HasProject())
        {
            if (auto* fileSystem = Spark::Service<Spark::FileSystem>::Get())
            {
                fileSystem->Unmount("project");
            }
            m_current = ProjectInfo{};
        }
    }

    void ProjectSystem::OnTick(const Spark::FrameTime& /*time*/)
    {
        ProcessPendingRequests();
    }

    void ProjectSystem::ProcessPendingRequests()
    {
        if (m_pendingClose)
        {
            m_pendingClose = false;
            CloseProjectNow();
        }

        if (!m_pendingOpen.empty())
        {
            const eastl::string projectRoot = eastl::move(m_pendingOpen);
            m_pendingOpen.clear();
            OpenProjectNow(projectRoot);
        }
    }

    unsigned int ProjectSystem::GetTickOrder() const
    {
        return static_cast<unsigned int>(Spark::TickOrder::TICK_LAST + 1);
    }

    bool ProjectSystem::OpenProjectNow(eastl::string_view projectRoot)
    {
        if (projectRoot.empty())
        {
            LOG_ERROR("[ProjectSystem] Project root is empty.");
            return false;
        }

        std::error_code error;
        const fs::path root = fs::absolute(fs::path(ToStd(projectRoot)), error).lexically_normal();
        if (error)
        {
            LOG_ERROR("[ProjectSystem] Could not resolve project root '{}': {}.",
                ToStd(projectRoot).c_str(), error.message());
            return false;
        }

        if (HasProject() && m_current.m_root == PathString(root))
        {
            UpdateRecent(m_current);
            ++m_generation;
            return true;
        }

        const fs::path assetRoot = root / "Asset";
        if (!fs::is_directory(assetRoot, error))
        {
            LOG_ERROR("[ProjectSystem] '{}' is not a project: missing Asset directory.",
                root.generic_u8string().c_str());
            return false;
        }

        auto* fileSystem = Spark::Service<Spark::FileSystem>::Get();
        auto* assetManager = Spark::Service<Spark::Resource::AssetManager>::Get();
        if (fileSystem == nullptr || assetManager == nullptr)
        {
            LOG_ERROR("[ProjectSystem] Cannot open a project before the file system and asset manager exist.");
            return false;
        }

        const bool hadProject = HasProject();
        const eastl::string previousAssetRoot = m_current.m_assetRoot;

        if (hadProject)
        {
            fileSystem->Unmount("project");
        }

        fileSystem->Mount("project", PathString(assetRoot));
        if (!HasProjectMount(*fileSystem))
        {
            LOG_ERROR("[ProjectSystem] Could not mount project at '{}'.", assetRoot.generic_u8string().c_str());
            if (hadProject)
            {
                fileSystem->Mount("project", previousAssetRoot);
            }
            return false;
        }

        ProjectInfo next;
        next.m_root = PathString(root);
        next.m_assetRoot = PathString(assetRoot);
        next.m_name = FromStd(root.filename().generic_u8string());
        if (next.m_name.empty())
        {
            next.m_name = next.m_root;
        }

        if (hadProject)
        {
            assetManager->ResetRegistry();
        }
        else
        {
            assetManager->AssetRegistry();
        }

        m_current = next;
        UpdateRecent(m_current);
        ++m_generation;
        LOG_INFO("[ProjectSystem] Opened project '{}' from {}.", m_current.m_name.c_str(),
            m_current.m_root.c_str());
        return true;
    }

    void ProjectSystem::RequestOpenProject(eastl::string_view projectRoot)
    {
        m_pendingOpen.assign(projectRoot.data(), projectRoot.size());
        m_pendingClose = false;
    }

    void ProjectSystem::RequestCloseProject()
    {
        m_pendingOpen.clear();
        m_pendingClose = true;
    }

    bool ProjectSystem::CloseProjectNow()
    {
        if (!HasProject())
        {
            return true;
        }

        if (auto* fileSystem = Spark::Service<Spark::FileSystem>::Get())
        {
            fileSystem->Unmount("project");
        }
        if (auto* assetManager = Spark::Service<Spark::Resource::AssetManager>::Get())
        {
            assetManager->ResetRegistry();
        }

        m_current = ProjectInfo{};
        ++m_generation;
        LOG_INFO("[ProjectSystem] Closed project.");
        return true;
    }

    bool ProjectSystem::IsRequestPending() const
    {
        return !m_pendingOpen.empty() || m_pendingClose;
    }

    bool ProjectSystem::HasProject() const
    {
        return m_current.IsValid();
    }

    const ProjectInfo& ProjectSystem::GetCurrentProject() const
    {
        return m_current;
    }

    const eastl::vector<ProjectInfo>& ProjectSystem::GetRecentProjects() const
    {
        return m_recent;
    }

    uint64_t ProjectSystem::GetGeneration() const
    {
        return m_generation;
    }

    void ProjectSystem::LoadRecent()
    {
        const fs::path path = SettingsPath();
        if (path.empty())
        {
            LOG_WARN("[ProjectSystem] No user data directory; recent projects will not persist.");
            return;
        }

        std::error_code existsError;
        if (!fs::exists(path, existsError))
        {
            if (existsError)
            {
                LOG_WARN("[ProjectSystem] Could not inspect editor settings '{}': {}.",
                    path.generic_u8string().c_str(), existsError.message());
            }
            return;
        }

        errno = 0;
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            LOG_WARN("[ProjectSystem] Could not read editor settings '{}': {}.",
                path.generic_u8string().c_str(), std::strerror(errno));
            return;
        }

        const JsonValue json = JsonValue::parse(file, nullptr, false);
        if (json.is_discarded() || !json.is_object())
        {
            LOG_WARN("[ProjectSystem] Could not read editor settings '{}'.", path.generic_u8string().c_str());
            return;
        }

        const auto recent = json.find("recentProjects");
        if (recent == json.end() || !recent->is_array())
        {
            return;
        }

        eastl::vector<ProjectInfo> loaded;
        for (const JsonValue& entry : *recent)
        {
            if (!entry.is_string())
            {
                continue;
            }

            ProjectInfo project;
            if (!MakeProjectInfo(entry.get<std::string>(), project))
            {
                continue;
            }

            bool duplicate = false;
            for (const ProjectInfo& existing : loaded)
            {
                if (existing.m_root == project.m_root)
                {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate || loaded.size() >= 10)
            {
                continue;
            }
            loaded.push_back(eastl::move(project));
        }
        m_recent = eastl::move(loaded);
    }

    void ProjectSystem::SaveRecent()
    {
        const fs::path path = SettingsPath();
        if (path.empty())
        {
            return;
        }

        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        if (error)
        {
            LOG_WARN("[ProjectSystem] Could not create settings directory '{}': {}.",
                path.parent_path().generic_u8string().c_str(), error.message());
            return;
        }

        JsonValue json;
        json["recentProjects"] = JsonValue::array();
        for (const ProjectInfo& project : m_recent)
        {
            json["recentProjects"].push_back(ToStd(project.m_root));
        }

        errno = 0;
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            LOG_WARN("[ProjectSystem] Could not write editor settings '{}': {}.",
                path.generic_u8string().c_str(), std::strerror(errno));
            return;
        }
        file << json.dump(2) << '\n';
    }

    void ProjectSystem::UpdateRecent(const ProjectInfo& project)
    {
        eastl::vector<ProjectInfo> next;
        next.push_back(project);
        for (const ProjectInfo& recent : m_recent)
        {
            if (next.size() >= 10)
            {
                break;
            }
            if (recent.m_root == project.m_root)
            {
                continue;
            }
            next.push_back(recent);
        }
        m_recent = eastl::move(next);
        SaveRecent();
    }
}
