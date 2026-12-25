#include "ProjectSystem.h"

#include <filesystem>
#include <string>
#include <system_error>

#include <Log/ILogSystem.h>
#include <Resource/AssetManagerInterface.h>
#include <VFS/FileSystem.h>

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
    }

    void ProjectSystem::InitInternal()
    {
        Spark::TickBus::Handler::BusConnect();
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

    void ProjectSystem::UpdateRecent(const ProjectInfo& project)
    {
        eastl::vector<ProjectInfo> next;
        next.push_back(project);
        for (const ProjectInfo& recent : m_recent)
        {
            if (recent.m_root == project.m_root || next.size() >= 10)
            {
                continue;
            }
            next.push_back(recent);
        }
        m_recent = eastl::move(next);
    }
}
