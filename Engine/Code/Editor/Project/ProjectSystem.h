#pragma once

#include <cstdint>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ECS/ISystem.h>
#include <Service/Service.h>
#include <Tick/TickBus.h>

namespace Editor
{
    struct ProjectInfo
    {
        eastl::string m_root;
        eastl::string m_assetRoot;
        eastl::string m_name;

        bool IsValid() const
        {
            return !m_root.empty();
        }
    };

    class IProjectSystem
    {
    public:
        virtual ~IProjectSystem() = default;

        //! All project changes are queued; ProjectSystem applies them at a safe boundary.
        virtual void RequestOpenProject(eastl::string_view projectRoot) = 0;

        //! Queue a close for the next tick.
        virtual void RequestCloseProject() = 0;

        virtual bool IsRequestPending() const = 0;

        virtual bool HasProject() const = 0;
        virtual const ProjectInfo& GetCurrentProject() const = 0;
        virtual const eastl::vector<ProjectInfo>& GetRecentProjects() const = 0;

        //! Changes whenever the current project changes; lets UI detect an open/close.
        virtual uint64_t GetGeneration() const = 0;
    };

    class SparkEditor;

    class ProjectSystem final : public Spark::ISystem,
                                public Spark::Service<IProjectSystem>::Handler,
                                public Spark::TickBus::Handler
    {
        friend class SparkEditor;
    public:
        // ISystem
        void InitInternal() override;
        void ShutdownInternal() override;
        eastl::vector<Spark::HashString> Request() const override { return {"LogSystem"_hs}; }
        Spark::HashString GetName() const override { return "ProjectSystem"_hs; }

        // TickBus
        void OnTick(const Spark::FrameTime& time) override;
        unsigned int GetTickOrder() const override;

        // IProjectSystem
        void RequestOpenProject(eastl::string_view projectRoot) override;
        void RequestCloseProject() override;
        bool IsRequestPending() const override;
        bool HasProject() const override;
        const ProjectInfo& GetCurrentProject() const override;
        const eastl::vector<ProjectInfo>& GetRecentProjects() const override;
        uint64_t GetGeneration() const override;

    private:
        //! Called from Start before the first frame and from tick afterwards; never from a UI callback.
        void ProcessPendingRequests();
        bool OpenProjectNow(eastl::string_view projectRoot);
        bool CloseProjectNow();
        void LoadRecent();
        void SaveRecent();
        void UpdateRecent(const ProjectInfo& project);

        eastl::string m_pendingOpen;
        bool m_pendingClose = false;
        ProjectInfo m_current;
        eastl::vector<ProjectInfo> m_recent;
        uint64_t m_generation = 0;
    };
}
