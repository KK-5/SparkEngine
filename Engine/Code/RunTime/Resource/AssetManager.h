#pragma once

#include <EASTL/vector.h>
#include <EASTL/queue.h>
#include <EASTL/string.h>
#include <thread>
#include <mutex>
#include <condition_variable>

#include <Service/Service.h>
#include <VFS/FileEventBus.h>

#include "Asset.h"
#include "AssetManagerInterface.h"

namespace Spark { class FileSystem; }

namespace Spark::Resource
{
    class AssetCache;
    class AssetBuildContext;
    class AssetDataBase;
    struct CacheUnit;
    class ImageAssetBuilder;
    class ShaderAssetBuilder;
    class ModelAssetBuilder;
    class MaterialAssetBuilder;

    //! A sub-asset that is built but not yet visible. Holding the Asset object rather than
    //! just its id is what makes the second phase of publishing unable to fail.
    struct PendingPublish
    {
        Ptr<Asset>           asset;
        UniquePtr<AssetData> data;
    };

    class SparkAssetManager final : public Service<AssetManager>::Handler,
                                    public FileEventBus::Handler
    {
    public:
        SparkAssetManager();
        ~SparkAssetManager() override;

        // ISystem
        void InitInternal() override;
        void ShutdownInternal() override;
        eastl::vector<HashString> Request() const override;
        HashString GetName() const override;

        // AssetManager
        Ptr<Asset> LoadAsset(const AssetId& id) override;
        Ptr<Asset> RequestAsset(const AssetId& id) override;
        Ptr<Asset> FindAsset(const AssetId& id) const override;

        eastl::vector<AssetId> GetRegisteredAssetIds() const override;

        AssetType GetSupportAssetType(eastl::string_view file) override;

        AssetId MakeAssetId(eastl::string_view virtualPath) override;

        void AssetRegistry() override;
        void ResetRegistry() override;

        AssetId SaveAsset(const Asset& asset, eastl::string_view virtualPath) override;

        void ReleaseAsset(const AssetId& id, const Asset* self) override;

        // Removed is deliberately not handled: the database never evicts. Modified does not
        // reload an asset that built either -- that needs dependency edges which do not
        // exist yet -- it only retries one that failed, see the definition.
        void OnFileAdded(eastl::string virtualPath) override;
        void OnFileModified(eastl::string virtualPath) override;
        void OnFileWatchOverflow() override;

        //! Opt-in, main-thread setup of the image compiler's GPU EnvironmentBaker.
        //! Call after Init(), before any cubemap asset is requested
        //! (see ImageAssetBuilder::InitEnvironmentBaker). 
        bool InitEnvironmentBaker();

    private:
        //! Bytes at a path, registered. SaveAsset's last step, and private because on its
        //! own it is a way past the type's veto and its format.
        AssetId WriteAssetFile(eastl::string_view virtualPath, const uint8_t* data, size_t size);

        //! One file into the database, if its extension names an asset type we build and it
        //! is not already there. Shared by the startup walk and the watcher.
        bool RegisterFile(eastl::string_view virtualPath);

        Ptr<Asset> CreateAsset(const AssetId& id);

        void EnqueueForProcessing(Asset& asset);

        void ProcessAsset(Asset& asset);

        //! Compile every sub-asset the root declared, publishing none. False if any one of
        //! them fails, which fails the whole unit: a sub-asset's bytes come from the root's
        //! file, so "the root built but one sub-asset did not" is not a state worth having.
        bool BuildSubAssets(AssetBuildContext& ctx, eastl::vector<PendingPublish>& out);

        //! The same, from a cache hit instead of a build. False if any payload is rejected,
        //! which sends the whole unit back to being rebuilt.
        bool RestoreSubAssets(CacheUnit& unit, eastl::vector<PendingPublish>& out);

        //! Register a built sub-asset and announce it. Cannot fail -- everything that could
        //! already happened in BuildSubAssets.
        void Publish(PendingPublish& entry);

        void ProcessThread();

        AssetId MakeAssetIdForType(eastl::string_view virtualPath, AssetType type);

        mutable std::mutex      m_queueMutex;     ///< 保护 pendingQueue
        std::condition_variable m_cv;
        std::condition_variable m_idleCv;
        bool                    m_shutdown{false};
        bool                    m_processing{false};
        std::thread             m_processThread;
        eastl::queue<Asset*>    m_pendingQueue;

        //! Resolved once at Init. Its own lock covers concurrent use from the worker thread.
        const FileSystem* m_fileSystem{nullptr};

        //! Stateless past construction, so ProcessAsset uses it from either thread.
        UniquePtr<AssetCache> m_cache;

        SystemUniquePtr<AssetDataBase>       m_db;

        SystemUniquePtr<ImageAssetBuilder>   m_imageBuilder;
        SystemUniquePtr<ShaderAssetBuilder>  m_shaderBuilder;
        SystemUniquePtr<ModelAssetBuilder>   m_modelBuilder;
        SystemUniquePtr<MaterialAssetBuilder> m_materialBuilder;
    };
}
