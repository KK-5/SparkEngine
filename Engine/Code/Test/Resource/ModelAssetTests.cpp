#include <gtest/gtest.h>

#include <filesystem>

#include <Resource/AssetManager.h>
#include <VFS/MountTable.h>
#include <VFS/VFSSystem.h>
#include <Resource/Bus/AssetBus.h>
#include <Resource/Cache/AssetCache.h>
#include <Resource/Image/ImageAsset.h>
#include <Resource/Material/MaterialAsset.h>
#include <Resource/Model/ModelAsset.h>
#include <Resource/Model/ModelAssetLoader.h>
#include <Resource/Model/ModelAssetCompiler.h>

using namespace Spark;
using namespace Spark::Resource;

// Both mounts the Resource tests need. Kept non-overlapping: IMAGE_ASSET_DIR used to nest
// inside ENGINE_ASSET_DIR, and MODEL_ASSET_DIR inside TEST_RESOURCE_DIR, which the mount
// table now rejects.
static void SetUpMounts(Spark::FileSystem& table)
{
    table.Mount("engine", ENGINE_ASSET_DIR);
    table.Mount("test", TEST_RESOURCE_DIR);
}

class ModelAssetTestFixture : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_vfs = CreateSystem<VFSSystem>();
        m_vfs->Init();
        SetUpMounts(*m_vfs);

        m_assetManager = CreateSystem<SparkAssetManager>();
        m_assetManager->Init();
    }

    void TearDown() override
    {
        m_assetManager.reset();
        m_vfs.reset();
    }

    SystemUniquePtr<VFSSystem>         m_vfs;
    SystemUniquePtr<SparkAssetManager> m_assetManager;
};

// ===== Loader unit tests =====

TEST(ModelAssetLoaderTest, LoadMissingFileReturnsNull)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/non_existent.glb");
    LoadFailure failure = LoadFailure::Invalid;
    EXPECT_EQ(loader.Load(id, fileSystem, failure), nullptr);
    EXPECT_EQ(failure, LoadFailure::Missing);
}

TEST(ModelAssetLoaderTest, LoadCubeGLB)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    LoadFailure failure = LoadFailure::Invalid;
    auto data = loader.Load(id, fileSystem, failure);
    ASSERT_NE(data, nullptr);

    auto* modelData = static_cast<ModelAssetRawData*>(data.get());
    EXPECT_FALSE(modelData->GetResolvedPath().empty());

    // Cube 至少有 1 个 mesh
    EXPECT_GE(modelData->GetMeshCount(), 1u);

    // 第一个 mesh 有名字且有至少 1 个 primitive
    const Mesh* mesh = modelData->GetMesh(0);
    ASSERT_NE(mesh, nullptr);
    EXPECT_FALSE(mesh->name.empty());
    EXPECT_GE(mesh->primitives.size(), 1u);

    // Primitive 有顶点和索引数据
    const Primitive& prim = mesh->primitives[0];
    EXPECT_GT(prim.vertexBuffer.size(), 0u);
    EXPECT_GT(prim.indexBuffer.size(), 0u);

    // 索引数量应该是 3 的倍数（triangle list）
    const size_t indexCount = prim.indexBuffer.size() / sizeof(uint32_t);
    EXPECT_EQ(indexCount % 3, 0u);
    EXPECT_GE(indexCount, 3u);

    // 应有 POSITION attribute
    bool hasPosition = false;
    for (const auto& attr : prim.layout.attributes)
    {
        if (attr.semantic == "POSITION")
        {
            hasPosition = true;
            EXPECT_EQ(attr.format, RHI::Format::R32G32B32_FLOAT);
            break;
        }
    }
    EXPECT_TRUE(hasPosition);

    // Vertex buffer 大小应等于 vertexCount * stride
    const size_t vertexCount = prim.vertexBuffer.size() / prim.layout.stride;
    EXPECT_EQ(prim.vertexBuffer.size(), vertexCount * prim.layout.stride);
    EXPECT_GT(vertexCount, 0u);

    // 索引值应在合法范围内
    const uint32_t* indices = reinterpret_cast<const uint32_t*>(prim.indexBuffer.data());
    for (size_t i = 0; i < indexCount; ++i)
    {
        EXPECT_LT(indices[i], static_cast<uint32_t>(vertexCount));
    }

    // Global bounds 应有效
    const Math::AABB& bounds = modelData->GetBounds();
    EXPECT_LE(bounds.min.x, bounds.max.x);
    EXPECT_LE(bounds.min.y, bounds.max.y);
    EXPECT_LE(bounds.min.z, bounds.max.z);
}

TEST(ModelAssetLoaderTest, LoadCubeGLBHasNodes)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    LoadFailure failure = LoadFailure::Invalid;
    auto data = loader.Load(id, fileSystem, failure);
    ASSERT_NE(data, nullptr);

    auto* modelData = static_cast<ModelAssetRawData*>(data.get());
    EXPECT_GT(modelData->GetNodeCount(), 0u);

    // Root node 应该 parent == -1
    const Node* root = modelData->GetNode(0);
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->parent, -1);
    EXPECT_FALSE(root->name.empty());

    // 根节点应该有 mesh 引用
    EXPECT_GE(root->meshIndex, 0);
}

// ===== Compiler unit tests =====

TEST(ModelAssetCompilerTest, CompileCube)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    LoadFailure failure = LoadFailure::Invalid;
    auto rawData = loader.Load(id, fileSystem, failure);
    ASSERT_NE(rawData, nullptr);

    auto* rawModel = static_cast<ModelAssetRawData*>(rawData.get());
    const size_t meshCountBefore  = rawModel->GetMeshCount();
    size_t primCountBefore = 0;
    for (size_t m = 0; m < meshCountBefore; ++m)
    {
        primCountBefore += rawModel->GetMesh(m)->primitives.size();
    }

    ModelAssetCompiler compiler;
    auto compiledData = compiler.Compile(id, *rawData);
    ASSERT_NE(compiledData, nullptr);

    auto* modelData = static_cast<ModelAssetData*>(compiledData.get());
    EXPECT_EQ(modelData->GetMeshCount(), meshCountBefore);

    // Primitive 数量应保持不变
    size_t primCountAfter = 0;
    for (size_t m = 0; m < modelData->GetMeshCount(); ++m)
    {
        primCountAfter += modelData->GetMesh(m)->primitives.size();
    }
    EXPECT_EQ(primCountAfter, primCountBefore);

    // 编译后 vertex/index buffer 仍存在
    const Mesh* mesh = modelData->GetMesh(0);
    ASSERT_NE(mesh, nullptr);
    ASSERT_GE(mesh->primitives.size(), 1u);

    const Primitive& prim = mesh->primitives[0];
    EXPECT_GT(prim.vertexBuffer.size(), 0u);
    EXPECT_GT(prim.indexBuffer.size(), 0u);
    EXPECT_FLOAT_EQ(prim.localSurfaceArea, 24.0f); // Cube.glb has six faces of area 4.

    // 优化后 vertex 数量不增（meshoptimizer 可能移除 unused vertices）
    const size_t idxCount = prim.indexBuffer.size() / sizeof(uint32_t);
    const size_t vtxCount = prim.vertexBuffer.size() / prim.layout.stride;
    EXPECT_GE(idxCount, 3u);
    EXPECT_GT(vtxCount, 0u);

    // 索引仍在合法范围内
    const uint32_t* indices = reinterpret_cast<const uint32_t*>(prim.indexBuffer.data());
    for (size_t i = 0; i < idxCount; ++i)
    {
        EXPECT_LT(indices[i], static_cast<uint32_t>(vtxCount));
    }
}

// ===== Full pipeline tests (AssetManager) =====

TEST_F(ModelAssetTestFixture, LoadModelAssetSync)
{
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    Ptr<Asset> asset = m_assetManager->LoadAsset(id);

    ASSERT_NE(asset, nullptr);
    EXPECT_TRUE(asset->IsReady());
    EXPECT_EQ(asset->GetAssetType(), AssetType::Model);

    auto* modelData = asset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);

    EXPECT_GE(modelData->GetMeshCount(), 1u);
    EXPECT_FALSE(modelData->GetResolvedPath().empty());
}

TEST_F(ModelAssetTestFixture, LoadSameModelReturnsCached)
{
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    Ptr<Asset> asset1 = m_assetManager->LoadAsset(id);
    Ptr<Asset> asset2 = m_assetManager->LoadAsset(id);

    ASSERT_NE(asset1, nullptr);
    EXPECT_EQ(asset1.get(), asset2.get());
}

TEST_F(ModelAssetTestFixture, LoadNonExistentModelReturnsError)
{
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/non_existent.glb");
    Ptr<Asset> asset = m_assetManager->LoadAsset(id);

    ASSERT_NE(asset, nullptr);
    EXPECT_TRUE(asset->IsError());
}

TEST_F(ModelAssetTestFixture, FindAssetBeforeLoadReturnsNull)
{
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    Ptr<Asset> asset = m_assetManager->FindAsset(id);
    EXPECT_EQ(asset, nullptr);
}

// ===== Embedded image (.glb) — Loader 层 =====

TEST(ModelAssetLoaderTest, LoadCubeTexturedGLB_HasEmbeddedImage)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    LoadFailure failure = LoadFailure::Invalid;
    auto data = loader.Load(id, fileSystem, failure);
    ASSERT_NE(data, nullptr);

    auto* model = static_cast<ModelAssetRawData*>(data.get());
    ASSERT_EQ(model->GetRawImageCount(), 1u);

    const RawImageEntry* entry = model->GetRawImage(0);
    ASSERT_NE(entry, nullptr);
    EXPECT_FALSE(entry->data.empty());         // 内嵌：data 非空
    EXPECT_TRUE(entry->externalUri.empty());   // 内嵌：URI 空
    EXPECT_GT(entry->data.size(), 1024u);      // 至少有压缩图字节
}

// ===== External image (.gltf) — Loader 层 =====

TEST(ModelAssetLoaderTest, LoadCubeTexturedGLTF_HasExternalImage)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;

    AssetId id = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.gltf");
    LoadFailure failure = LoadFailure::Invalid;
    auto data = loader.Load(id, fileSystem, failure);
    ASSERT_NE(data, nullptr);

    auto* model = static_cast<ModelAssetRawData*>(data.get());
    ASSERT_EQ(model->GetRawImageCount(), 1u);

    const RawImageEntry* entry = model->GetRawImage(0);
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->data.empty());                                    // 外部：data 空
    EXPECT_EQ(entry->externalUri, "Textures/stone_wall_04_diff_1k.jpg"); // 外部：URI 是相对路径
    EXPECT_EQ(entry->name, "stone_wall_04_diff_1k");
}

// ===== Embedded image (.glb) — Builder 派发 + m_imageAssetIds =====

TEST_F(ModelAssetTestFixture, LoadCubeTexturedGLB_DispatchesEmbeddedImage)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    Ptr<Asset> modelAsset = m_assetManager->LoadAsset(modelId);

    ASSERT_NE(modelAsset, nullptr);
    EXPECT_TRUE(modelAsset->IsReady());

    auto* modelData = modelAsset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);

    // m_imageAssetIds 跟 gltf.images[] 对齐
    ASSERT_EQ(modelData->GetImageAssetCount(), 1u);
    const AssetId& imgId = modelData->GetImageAssetId(0);
    EXPECT_TRUE(imgId.IsValid());

    // 子资产应该被注册到 db 且 Ready
    Ptr<Asset> imgAsset = m_assetManager->FindAsset(imgId);
    ASSERT_NE(imgAsset, nullptr);
    EXPECT_EQ(imgAsset->GetAssetType(), AssetType::Image);
    EXPECT_TRUE(imgAsset->IsReady());

    // 内嵌图的 subId 形态：(parentPath, "image/<index>/<name>")。索引恒在前是为了去重
    // ——glTF 允许多张图重名（或都为空名），只靠 name 会塌成同一个 AssetId。
    EXPECT_EQ(imgId.GetPath(), "test://Asset/CubeTextured.glb");
    EXPECT_EQ(imgId.GetSubLabel(), "image/0/stone_wall_04_diff_1k");
}

// ===== External image (.gltf) — Builder 派发 + m_imageAssetIds =====

TEST_F(ModelAssetTestFixture, LoadCubeTexturedGLTF_DispatchesExternalImage)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.gltf");
    Ptr<Asset> modelAsset = m_assetManager->LoadAsset(modelId);

    ASSERT_NE(modelAsset, nullptr);
    EXPECT_TRUE(modelAsset->IsReady());

    auto* modelData = modelAsset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);

    ASSERT_EQ(modelData->GetImageAssetCount(), 1u);
    const AssetId& imgId = modelData->GetImageAssetId(0);
    EXPECT_TRUE(imgId.IsValid());

    // 外部图不是 sub，用的是把 glTF 相对 URI 词法解析到父模型虚拟目录下的结果
    EXPECT_EQ(imgId.GetPath(), "test://Asset/Textures/stone_wall_04_diff_1k.jpg");
    EXPECT_FALSE(imgId.IsSubAsset());

    Ptr<Asset> imgAsset = m_assetManager->FindAsset(imgId);
    ASSERT_NE(imgAsset, nullptr);
    EXPECT_EQ(imgAsset->GetAssetType(), AssetType::Image);
    EXPECT_TRUE(imgAsset->IsReady());
}

// ===== 每个 glTF 材质发布成一个材质子资产 =====

TEST_F(ModelAssetTestFixture, EveryEmbeddedMaterialBecomesASubAsset)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    Ptr<Asset> modelAsset = m_assetManager->LoadAsset(modelId);
    ASSERT_NE(modelAsset, nullptr);

    auto* modelData = modelAsset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);
    ASSERT_GE(modelData->GetMaterialAssetCount(), 1u);

    for (size_t i = 0; i < modelData->GetMaterialAssetCount(); ++i)
    {
        const AssetId& id = modelData->GetMaterialAssetId(i);
        EXPECT_TRUE(id.IsValid()) << "material " << i;
        EXPECT_TRUE(id.IsSubAsset()) << "material " << i;
        EXPECT_EQ(id.GetPath(), modelId.GetPath());
        EXPECT_EQ(id.GetAssetType(), AssetType::Material);

        Ptr<Asset> published = m_assetManager->FindAsset(id);
        ASSERT_NE(published, nullptr) << "material " << i;
        EXPECT_EQ(published->GetStatus(), AssetStatus::Ready) << "material " << i;
    }
}

//! CubeTextured.glb 只有一个材质，其 glTF 原文为：
//! {"doubleSided":true, "name":"Material", "pbrMetallicRoughness":{
//!   "baseColorTexture":{"index":0}, "metallicFactor":0, "roughnessFactor":0.5}}
TEST_F(ModelAssetTestFixture, AMaterialSubAssetCarriesTheGltfMaterial)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    Ptr<Asset> modelAsset = m_assetManager->LoadAsset(modelId);
    ASSERT_NE(modelAsset, nullptr);

    auto* modelData = modelAsset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);
    ASSERT_GE(modelData->GetImageAssetCount(), 1u);

    Ptr<Asset> published = m_assetManager->FindAsset(modelData->GetMaterialAssetId(0));
    ASSERT_NE(published, nullptr);
    const auto* material = static_cast<MaterialAsset*>(published.get())->GetMaterialData();
    ASSERT_NE(material, nullptr);

    const StandardPBR& params = material->GetParams();
    EXPECT_FLOAT_EQ(params.m_metallic, 0.0f);
    EXPECT_FLOAT_EQ(params.m_roughness, 0.5f);
    EXPECT_FLOAT_EQ(params.m_baseColor.r, 1.0f);   // baseColorFactor 缺省
    EXPECT_FLOAT_EQ(params.m_baseColor.a, 1.0f);

    // baseColorTexture 的 glTF image 索引解析成了已派发的 image 子资产。
    using Slot = MaterialTexSlot;
    EXPECT_EQ(params.m_textures[static_cast<size_t>(Slot::BaseColor)],
              modelData->GetImageAssetId(0));
    EXPECT_FALSE(params.m_textures[static_cast<size_t>(Slot::Normal)].IsValid());

    EXPECT_EQ(material->GetState().m_alphaMode, AlphaMode::Opaque);
    EXPECT_FLOAT_EQ(material->GetState().m_alphaCutoff, 0.5f);
    EXPECT_TRUE(material->GetState().m_doubleSided);
}

TEST_F(ModelAssetTestFixture, AMaterialSubAssetCannotBeBuiltOnItsOwn)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    Ptr<Asset> orphan = m_assetManager->LoadAsset(
        MaterialAsset::MakeSubId(modelId, "material/0"));

    ASSERT_NE(orphan, nullptr);
    EXPECT_EQ(orphan->GetStatus(), AssetStatus::Error);
}

// ===== Build unit: sub-assets become visible before the root =====

namespace
{
    //! Records the order OnAssetReady fires in, for one asset type.
    class ReadyOrderRecorder : public AssetBus::Handler
    {
    public:
        ReadyOrderRecorder(AssetType type, eastl::vector<AssetId>& log)
            : m_log(log)
        {
            BusConnect(type);
        }

        ~ReadyOrderRecorder() override
        {
            BusDisconnect();
        }

        void OnAssetReady(Asset& asset) override
        {
            m_log.push_back(asset.GetAssetId());
        }

    private:
        eastl::vector<AssetId>& m_log;
    };
}

//! What the two-phase publish buys: sub-assets are built while nothing is visible, then
//! made visible before the root. Anyone woken by the model's Ready finds its images there.
TEST_F(ModelAssetTestFixture, AnEmbeddedImageGoesReadyBeforeItsModel)
{
    eastl::vector<AssetId> order;
    ReadyOrderRecorder images(AssetType::Image, order);
    ReadyOrderRecorder models(AssetType::Model, order);

    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    Ptr<Asset> modelAsset = m_assetManager->LoadAsset(modelId);
    ASSERT_TRUE(modelAsset && modelAsset->IsReady());

    auto* modelData = modelAsset->GetData<ModelAssetData>();
    ASSERT_NE(modelData, nullptr);
    ASSERT_EQ(modelData->GetImageAssetCount(), 1u);

    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], modelData->GetImageAssetId(0));
    EXPECT_EQ(order[1], modelId);
}

//! A sub-asset is not independently buildable: its bytes are inside its parent's file. The
//! ask is refused by name, rather than reaching a builder that would read the .glb as an
//! image and report a corrupt file.
TEST_F(ModelAssetTestFixture, ASubAssetCannotBeBuiltOnItsOwn)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");
    AssetId subId   = ImageAsset::MakeSubId(
        modelId, "image/0/stone_wall_04_diff_1k", ImageUsage::Texture2D);

    Ptr<Asset> asset = m_assetManager->LoadAsset(subId);
    ASSERT_NE(asset, nullptr);
    EXPECT_TRUE(asset->IsError());

    // Loading the parent is what makes it, and it is the same id.
    ASSERT_TRUE(m_assetManager->LoadAsset(modelId)->IsReady());
    Ptr<Asset> published = m_assetManager->FindAsset(subId);
    ASSERT_NE(published, nullptr);
    EXPECT_TRUE(published->IsReady());
}

// ===== 同一外部图被多次加载应该 dedup =====

TEST_F(ModelAssetTestFixture, ExternalImageDedupAcrossModelLoads)
{
    AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.gltf");

    Ptr<Asset> first  = m_assetManager->LoadAsset(modelId);
    Ptr<Asset> second = m_assetManager->LoadAsset(modelId);
    EXPECT_EQ(first.get(), second.get());  // model 本身已 dedup

    auto* modelData = first->GetData<ModelAssetData>();
    const AssetId& imgId = modelData->GetImageAssetId(0);

    Ptr<Asset> imgA = m_assetManager->FindAsset(imgId);
    Ptr<Asset> imgB = m_assetManager->FindAsset(imgId);
    EXPECT_EQ(imgA.get(), imgB.get());     // image 也指向同一实例
}

// ===== Cook cache =====

class ModelCacheTestFixture : public ModelAssetTestFixture
{
protected:
    void SetUp() override
    {
        m_cacheDir = std::filesystem::temp_directory_path()
                   / "SparkModelCache"
                   / ::testing::UnitTest::GetInstance()->current_test_info()->name();

        std::error_code ec;
        std::filesystem::remove_all(m_cacheDir, ec);
        std::filesystem::create_directories(m_cacheDir, ec);

        m_vfs = CreateSystem<VFSSystem>();
        m_vfs->Init();
        SetUpMounts(*m_vfs);
        m_vfs->Mount(kCacheMountName, eastl::string(m_cacheDir.generic_string().c_str()));

        m_assetManager = CreateSystem<SparkAssetManager>();
        m_assetManager->Init();
    }

    void TearDown() override
    {
        ModelAssetTestFixture::TearDown();

        std::error_code ec;
        std::filesystem::remove_all(m_cacheDir, ec);
    }

    void Restart()
    {
        m_assetManager.reset();
        m_assetManager = CreateSystem<SparkAssetManager>();
        m_assetManager->Init();
    }

    size_t CacheFileCount() const
    {
        size_t count = 0;
        std::error_code ec;
        for (auto it = std::filesystem::recursive_directory_iterator(m_cacheDir, ec),
                  end = std::filesystem::recursive_directory_iterator();
             it != end; it.increment(ec))
        {
            if (!it->is_directory(ec))
            {
                ++count;
            }
        }
        return count;
    }

    std::filesystem::path m_cacheDir;
};

TEST_F(ModelCacheTestFixture, ASecondRunRestoresTheGlbUnitFromCache)
{
    const AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.glb");

    size_t                 meshCount = 0, nodeCount = 0;
    eastl::vector<uint8_t> vertices, indices;
    uint32_t               indexCount = 0, stride = 0;
    float                  localSurfaceArea = 0.0f;
    Math::AABB             bounds;
    AssetId                imageId, materialId;
    StandardPBR            params;
    {
        Ptr<Asset> first = m_assetManager->LoadAsset(modelId);
        ASSERT_TRUE(first && first->IsReady());
        const auto* cooked = first->GetData<ModelAssetData>();
        ASSERT_NE(cooked, nullptr);
        ASSERT_GE(cooked->GetMeshCount(), 1u);
        ASSERT_GE(cooked->GetImageAssetCount(), 1u);
        ASSERT_GE(cooked->GetMaterialAssetCount(), 1u);

        meshCount = cooked->GetMeshCount();
        nodeCount = cooked->GetNodeCount();
        const Primitive& prim = cooked->GetMesh(0)->primitives[0];
        vertices   = prim.vertexBuffer;
        indices    = prim.indexBuffer;
        indexCount = prim.indexCount;
        stride     = prim.layout.stride;
        localSurfaceArea = prim.localSurfaceArea;
        ASSERT_GT(localSurfaceArea, 0.0f);
        bounds     = cooked->GetBounds();
        imageId    = cooked->GetImageAssetId(0);
        materialId = cooked->GetMaterialAssetId(0);

        Ptr<Asset> material = m_assetManager->FindAsset(materialId);
        ASSERT_NE(material, nullptr);
        params = static_cast<MaterialAsset*>(material.get())->GetMaterialData()->GetParams();
    }

    // Model + image + material payloads, plus the manifest.
    const size_t written = CacheFileCount();
    ASSERT_EQ(written, 4u);

    Restart();

    Ptr<Asset> restored = m_assetManager->LoadAsset(modelId);
    ASSERT_TRUE(restored && restored->IsReady());
    const auto* fromCache = restored->GetData<ModelAssetData>();
    ASSERT_NE(fromCache, nullptr);

    EXPECT_EQ(fromCache->GetMeshCount(), meshCount);
    EXPECT_EQ(fromCache->GetNodeCount(), nodeCount);
    const Primitive& prim = fromCache->GetMesh(0)->primitives[0];
    EXPECT_EQ(prim.vertexBuffer, vertices);
    EXPECT_EQ(prim.indexBuffer, indices);
    EXPECT_EQ(prim.indexCount, indexCount);
    EXPECT_EQ(prim.layout.stride, stride);
    EXPECT_FLOAT_EQ(prim.localSurfaceArea, localSurfaceArea);
    EXPECT_EQ(fromCache->GetBounds().min, bounds.min);
    EXPECT_EQ(fromCache->GetBounds().max, bounds.max);
    EXPECT_EQ(fromCache->GetImageAssetId(0), imageId);
    EXPECT_EQ(fromCache->GetMaterialAssetId(0), materialId);

    Ptr<Asset> image = m_assetManager->FindAsset(imageId);
    ASSERT_NE(image, nullptr);
    EXPECT_TRUE(image->IsReady());

    Ptr<Asset> material = m_assetManager->FindAsset(materialId);
    ASSERT_NE(material, nullptr);
    ASSERT_TRUE(material->IsReady());
    const StandardPBR& restoredParams =
        static_cast<MaterialAsset*>(material.get())->GetMaterialData()->GetParams();
    EXPECT_FLOAT_EQ(restoredParams.m_metallic, params.m_metallic);
    EXPECT_FLOAT_EQ(restoredParams.m_roughness, params.m_roughness);
    using Slot = MaterialTexSlot;
    EXPECT_EQ(restoredParams.m_textures[static_cast<size_t>(Slot::BaseColor)], imageId);

    // A hit writes nothing back.
    EXPECT_EQ(CacheFileCount(), written);
}

TEST_F(ModelCacheTestFixture, ASecondRunLoadsExternalTexturesFromACachedGltf)
{
    const AssetId modelId = AssetId::Of<ModelAsset>("test://Asset/CubeTextured.gltf");
    const size_t colorSlot = static_cast<size_t>(MaterialTexSlot::BaseColor);
    AssetId imageId;
    AssetId materialId;
    {
        const Ptr<Asset> model = m_assetManager->LoadAsset(modelId);
        ASSERT_TRUE(model && model->IsReady());
        const auto* data = model->GetData<ModelAssetData>();
        ASSERT_EQ(data->GetImageAssetCount(), 1u);
        ASSERT_EQ(data->GetMaterialAssetCount(), 1u);
        imageId = data->GetImageAssetId(0);
        materialId = data->GetMaterialAssetId(0);
        const Ptr<Asset> image = m_assetManager->FindAsset(imageId);
        ASSERT_TRUE(image && image->IsReady());
    }

    const AssetCache cache(*m_vfs);
    const CacheEntry entry = cache.EntryFor(modelId);
    CacheUnit cached;
    ASSERT_TRUE(cache.ReadUnit(entry, cached));
    const FileStamp before = m_vfs->GetFileStamp(entry.path);
    ASSERT_TRUE(before.IsValid());

    Restart();

    EXPECT_FALSE(m_assetManager->FindAsset(imageId));
    const Ptr<Asset> model = m_assetManager->LoadAsset(modelId);
    ASSERT_TRUE(model && model->IsReady());
    const Ptr<Asset> material = m_assetManager->FindAsset(materialId);
    ASSERT_TRUE(material && material->IsReady());
    const auto& params = material->GetData<MaterialAssetData>()->GetParams();
    EXPECT_EQ(params.m_textures[colorSlot], imageId);
    const Ptr<Asset> image = m_assetManager->FindAsset(imageId);
    EXPECT_TRUE(image && image->IsReady());
    EXPECT_EQ(m_vfs->GetFileStamp(entry.path).m_modifiedTime, before.m_modifiedTime);
}

// ===== The standard vertex format =====

namespace
{
    VertexLayout MakeLayout(bool tangent, bool texCoord)
    {
        VertexLayout layout;
        auto add = [&](const char* semantic, RHI::Format format, uint32_t byteCount)
        {
            VertexAttribute attribute;
            attribute.semantic   = semantic;
            attribute.format     = format;
            attribute.byteOffset = layout.stride;
            layout.attributes.push_back(attribute);
            layout.stride += byteCount;
        };

        add(VertexSemantic::Position, RHI::Format::R32G32B32_FLOAT, 12);
        add(VertexSemantic::Normal,   RHI::Format::R32G32B32_FLOAT, 12);
        if (tangent)
        {
            add(VertexSemantic::Tangent, RHI::Format::R32G32B32A32_FLOAT, 16);
        }
        if (texCoord)
        {
            add(VertexSemantic::TexCoord, RHI::Format::R32G32_FLOAT, 8);
        }
        return layout;
    }
}

TEST(StandardVertexTest, OnlyTheFullInterleavedFormatIsStandard)
{
    EXPECT_TRUE(IsStandardVertexLayout(MakeLayout(true, true)));

    // What the loader hands the compiler before tangents are generated, and what a source
    // without UVs used to come out as.
    EXPECT_FALSE(IsStandardVertexLayout(MakeLayout(false, true)));
    EXPECT_FALSE(IsStandardVertexLayout(MakeLayout(false, false)));
    EXPECT_FALSE(IsStandardVertexLayout(MakeLayout(true, false)));
    EXPECT_FALSE(IsStandardVertexLayout(VertexLayout{}));
}

//! Cube.glb carries no tangents: the compiler has to bring it to the one format.
TEST(StandardVertexTest, ACompiledModelIsInTheStandardFormat)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/Cube.glb");
    LoadFailure failure = LoadFailure::Invalid;
    auto rawData = loader.Load(id, fileSystem, failure);
    ASSERT_NE(rawData, nullptr);

    ModelAssetCompiler compiler;
    auto compiledData = compiler.Compile(id, *rawData);
    ASSERT_NE(compiledData, nullptr);

    auto* modelData = static_cast<ModelAssetData*>(compiledData.get());
    ASSERT_GE(modelData->GetMeshCount(), 1u);
    for (size_t m = 0; m < modelData->GetMeshCount(); ++m)
    {
        ASSERT_GE(modelData->GetMesh(m)->primitives.size(), 1u);
        for (const Primitive& prim : modelData->GetMesh(m)->primitives)
        {
            EXPECT_TRUE(IsStandardVertexLayout(prim.layout));
            EXPECT_EQ(prim.layout.stride, StandardVertex::Stride);
            EXPECT_EQ(prim.indexFormat, RHI::IndexFormat::UINT32);
        }
    }
}

//! A surface with no texture laid on it: position and normal only.
TEST(StandardVertexTest, APrimitiveWithoutUVIsFilledIn)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/TriangleNoUV.gltf");
    LoadFailure failure = LoadFailure::Invalid;
    auto rawData = loader.Load(id, fileSystem, failure);
    ASSERT_NE(rawData, nullptr);

    ModelAssetCompiler compiler;
    auto compiledData = compiler.Compile(id, *rawData);
    ASSERT_NE(compiledData, nullptr);

    auto* modelData = static_cast<ModelAssetData*>(compiledData.get());
    ASSERT_EQ(modelData->GetMeshCount(), 1u);
    ASSERT_EQ(modelData->GetMesh(0)->primitives.size(), 1u);

    const Primitive& prim = modelData->GetMesh(0)->primitives[0];
    ASSERT_TRUE(IsStandardVertexLayout(prim.layout));
    ASSERT_EQ(prim.vertexBuffer.size(), 3u * StandardVertex::Stride);
    EXPECT_EQ(prim.indexCount, 3u);

    for (size_t v = 0; v < 3; ++v)
    {
        const uint8_t* vertex = prim.vertexBuffer.data() + v * StandardVertex::Stride;
        float normal[3], tangent[4], uv[2];
        memcpy(normal,  vertex + StandardVertex::NormalOffset,   sizeof(normal));
        memcpy(tangent, vertex + StandardVertex::TangentOffset,  sizeof(tangent));
        memcpy(uv,      vertex + StandardVertex::TexCoordOffset, sizeof(uv));

        EXPECT_EQ(uv[0], 0.0f);
        EXPECT_EQ(uv[1], 0.0f);

        // A placeholder, but one a shader can normalize and build a frame from.
        const float lengthSquared = tangent[0] * tangent[0] + tangent[1] * tangent[1] + tangent[2] * tangent[2];
        const float alongNormal   = tangent[0] * normal[0] + tangent[1] * normal[1] + tangent[2] * normal[2];
        EXPECT_NEAR(lengthSquared, 1.0f, 1e-4f);
        EXPECT_NEAR(alongNormal, 0.0f, 1e-4f);
        EXPECT_EQ(fabsf(tangent[3]), 1.0f);
    }
}

//! Nothing stands in for a normal, so the primitive is refused and its mesh is left out.
TEST(StandardVertexTest, APrimitiveWithoutNormalIsRejected)
{
    MountTable fileSystem;
    SetUpMounts(fileSystem);

    ModelAssetLoader loader;
    AssetId id = AssetId::Of<ModelAsset>("test://Asset/TriangleNoNormal.gltf");
    LoadFailure failure = LoadFailure::Invalid;
    auto rawData = loader.Load(id, fileSystem, failure);
    ASSERT_NE(rawData, nullptr);

    EXPECT_EQ(static_cast<ModelAssetRawData*>(rawData.get())->GetMeshCount(), 0u);
}
