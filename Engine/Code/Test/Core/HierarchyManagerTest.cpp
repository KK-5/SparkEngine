#include <gtest/gtest.h>
#include <EASTL/array.h>

#include <ECS/WorldContext.h>
#include <ECS/ExecuteContext.h>
#include <ECS/Common.h>
#include <ECS/Tag.h>
#include <Service/Service.h>
#include <Log/ILogSystem.h>

#include <Hierarchy/HierarchyComponent.h>
#include <Hierarchy/IHierarchy.h>
#include <Hierarchy/HierarchyManager.h>

using namespace Spark;

class HierarchyManagerTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() {

    }

    static void TearDownTestSuite() {

    }

    void SetUp() override {
        WorldExecuteContext::Push(context);
        hierarchyManager = CreateSystem<HierarchyManager>();
        hierarchyManager->Init();
    }

    void TearDown() override {
        hierarchyManager.reset();
        WorldExecuteContext::Pop();
        context.Clear();
    }

    SystemUniquePtr<HierarchyManager> hierarchyManager;
    WorldContext context;
};

void CheckHierarchy(WorldContext& context, Entity entity, Entity p, Entity f, Entity prev, Entity next)
{
    ASSERT_TRUE(context.Has<Hierarchy>(entity));
    auto hier = context.Get<Hierarchy>(entity);
    EXPECT_EQ(hier.parent, p);
    EXPECT_EQ(hier.firstChild, f);
    EXPECT_EQ(hier.prevSibling, prev);
    EXPECT_EQ(hier.nextSibling, next);
}

namespace
{
    void AddPlace(WorldContext& context, Entity entity, Entity parent = NullEntity, Entity prevSibling = NullEntity)
    {
        context.AddOrReplace<PendingHierarchy>(entity, PendingHierarchy::Place(parent, prevSibling));
    }

    void AddRemove(WorldContext& context, Entity entity)
    {
        context.AddOrReplace<PendingHierarchy>(entity, PendingHierarchy::Remove());
    }

    void FlushOrFail(WorldContext& context)
    {
        auto* hierarchy = Service<IHierarchy>::Get();
        ASSERT_TRUE(hierarchy);
        ASSERT_TRUE(hierarchy->Flush());
    }

    void AddRootCommitted(WorldContext& context, Entity entity)
    {
        AddPlace(context, entity);
        FlushOrFail(context);
    }

    void PlaceCommitted(WorldContext& context, Entity entity, Entity parent, Entity prevSibling = NullEntity)
    {
        if (!context.Has<Hierarchy>(parent))
        {
            AddPlace(context, parent);
        }
        if (prevSibling != NullEntity && !context.Has<Hierarchy>(prevSibling))
        {
            AddPlace(context, prevSibling);
        }
        AddPlace(context, entity, parent, prevSibling);
        FlushOrFail(context);
    }

    void RemoveCommitted(WorldContext& context, Entity entity)
    {
        AddRemove(context, entity);
        FlushOrFail(context);
    }
}


TEST_F(HierarchyManagerTest, AddAndRemove)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 0u);

    AddPlace(context, entities[0]);
    AddPlace(context, entities[1]);
    AddPlace(context, entities[2]);
    FlushOrFail(context);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3u);

    AddRemove(context, entities[0]);
    FlushOrFail(context);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2u);

    context.DestoryEntity(entities[1]);
    context.DestoryEntity(entities[2]);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 0u);
}

TEST_F(HierarchyManagerTest, PendingIsInvisibleUntilFlush)
{
    const Entity ent = context.CreateEntity();
    ASSERT_TRUE(Service<IHierarchy>::Get());

    EXPECT_FALSE(context.Has<Hierarchy>(ent));

    AddPlace(context, ent);
    EXPECT_FALSE(context.Has<Hierarchy>(ent));

    FlushOrFail(context);
    EXPECT_TRUE(context.Has<Hierarchy>(ent));

    AddRemove(context, ent);
    EXPECT_TRUE(context.Has<Hierarchy>(ent));

    FlushOrFail(context);
    EXPECT_FALSE(context.Has<Hierarchy>(ent));
}

TEST_F(HierarchyManagerTest, HierarchyComponentConstruct)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto ent0 = entities[0];
    auto ent1 = entities[1];
    auto ent2 = entities[2];

    // invalid component
    Hierarchy invalid;
    invalid.parent = ent0;
    context.Add<Hierarchy>(ent1, invalid);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 0);
    EXPECT_FALSE(context.Has<Hierarchy>(ent0));
    EXPECT_FALSE(context.Has<Hierarchy>(ent1));
    context.Remove<Hierarchy>(ent1);

    // valid component
    Hierarchy com0;
    context.Add<Hierarchy>(ent0, com0);
    Hierarchy com1;
    com1.parent = ent0;
    context.Add<Hierarchy>(ent1, com1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, NullEntity, NullEntity, NullEntity);

    // invalid conponent
    Hierarchy invalidCom2;
    invalidCom2.parent = ent0;
    context.Add<Hierarchy>(ent2, invalidCom2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_FALSE(context.Has<Hierarchy>(ent2));
    context.Remove<Hierarchy>(ent2);

    Hierarchy com2;
    com2.parent = ent0;
    com2.nextSibling = ent1;
    context.Add<Hierarchy>(ent2, com2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, NullEntity, ent2, NullEntity);
    CheckHierarchy(context, ent2, ent0, NullEntity, NullEntity, ent1);

    context.Remove<Hierarchy>(ent2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_FALSE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, NullEntity, NullEntity, NullEntity);

    com2.parent = ent1;
    com2.nextSibling = NullEntity;
    context.Add<Hierarchy>(ent2, com2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent1, NullEntity, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, HierarchyComponentUpdate)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto ent0 = entities[0];
    auto ent1 = entities[1];
    auto ent2 = entities[2];

    Hierarchy com0;
    context.Add<Hierarchy>(ent0, com0);
    Hierarchy com1;
    com1.parent = ent0;
    context.Add<Hierarchy>(ent1, com1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, NullEntity, NullEntity, NullEntity);

    Hierarchy newCom1;
    newCom1.parent = NullEntity;
    context.Replace<Hierarchy>(ent1, newCom1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    CheckHierarchy(context, ent0, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, NullEntity, NullEntity, NullEntity, NullEntity);

    Hierarchy com2;
    com2.parent = ent0;
    context.Add<Hierarchy>(ent2, com2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent0, NullEntity, NullEntity, NullEntity);

    Hierarchy newCom2;
    com2.parent = ent1;
    context.Replace<Hierarchy>(ent2, com2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent1, NullEntity, NullEntity, NullEntity);

    Hierarchy newerCom2;
    context.Replace<Hierarchy>(ent2, newerCom2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, NullEntity, NullEntity, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, HierarchyComponentDestory)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto ent0 = entities[0];
    auto ent1 = entities[1];
    auto ent2 = entities[2];
    auto ent3 = entities[3];

    Hierarchy com0;
    context.Add<Hierarchy>(ent0, com0);
    Hierarchy com1;
    com1.parent = ent0;
    context.Add<Hierarchy>(ent1, com1);
    Hierarchy com2;
    com2.parent = ent1;
    context.Add<Hierarchy>(ent2, com2);
    Hierarchy com3;
    com3.parent = ent1;
    com3.prevSibling = ent2;
    context.Add<Hierarchy>(ent3, com3);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 4);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent1));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    EXPECT_TRUE(context.Has<Hierarchy>(ent3));
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent1, NullEntity, NullEntity, ent3);
    CheckHierarchy(context, ent3, ent1, NullEntity, ent2, NullEntity);

    context.Remove<Hierarchy>(ent1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    EXPECT_TRUE(context.Has<Hierarchy>(ent3));
    CheckHierarchy(context, ent0, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent0, NullEntity, NullEntity, ent3);
    CheckHierarchy(context, ent3, ent0, NullEntity, ent2, NullEntity);

    context.Remove<Hierarchy>(ent3);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 2);
    EXPECT_TRUE(context.Has<Hierarchy>(ent0));
    EXPECT_TRUE(context.Has<Hierarchy>(ent2));
    CheckHierarchy(context, ent0, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent0, NullEntity, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, SetParent)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    const Entity ent0 = entities[0];
    const Entity ent1 = entities[1];
    const Entity ent2 = entities[2];
    const Entity ent3 = entities[3];

    PlaceCommitted(context, ent1, ent0);
    PlaceCommitted(context, ent2, ent1);
    PlaceCommitted(context, ent3, ent1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 4u);
    CheckHierarchy(context, ent0, NullEntity, ent1, NullEntity, NullEntity);
    CheckHierarchy(context, ent1, ent0, ent3, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent1, NullEntity, ent3, NullEntity);
    CheckHierarchy(context, ent3, ent1, NullEntity, NullEntity, ent2);

    RemoveCommitted(context, ent1);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3u);
    CheckHierarchy(context, ent0, NullEntity, ent3, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent0, NullEntity, ent3, NullEntity);
    CheckHierarchy(context, ent3, ent0, NullEntity, NullEntity, ent2);

    PlaceCommitted(context, ent3, ent2);
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3u);
    CheckHierarchy(context, ent0, NullEntity, ent2, NullEntity, NullEntity);
    CheckHierarchy(context, ent2, ent0, ent3, NullEntity, NullEntity);
    CheckHierarchy(context, ent3, ent2, NullEntity, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, MoveNodeKeepsItsChildren)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());

    const Entity oldParent = entities[0];
    const Entity node = entities[1];
    const Entity child = entities[2];
    const Entity newParent = entities[3];

    PlaceCommitted(context, child, node);
    PlaceCommitted(context, node, oldParent);
    PlaceCommitted(context, node, newParent);

    CheckHierarchy(context, oldParent, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, node, newParent, child, NullEntity, NullEntity);
    CheckHierarchy(context, child, node, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, newParent, NullEntity, node, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, RemoveFirstChildWithNextSiblingPromotesChildren)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());

    const Entity parent = entities[0];
    const Entity node = entities[1];
    const Entity child = entities[2];
    const Entity next = entities[3];

    PlaceCommitted(context, child, node);
    PlaceCommitted(context, node, parent);
    PlaceCommitted(context, next, parent, node);

    CheckHierarchy(context, parent, NullEntity, node, NullEntity, NullEntity);
    CheckHierarchy(context, node, parent, child, NullEntity, next);
    CheckHierarchy(context, child, node, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, next, parent, NullEntity, node, NullEntity);

    RemoveCommitted(context, node);

    CheckHierarchy(context, parent, NullEntity, child, NullEntity, NullEntity);
    CheckHierarchy(context, child, parent, NullEntity, NullEntity, next);
    CheckHierarchy(context, next, parent, NullEntity, child, NullEntity);
}

TEST_F(HierarchyManagerTest, RemoveRootPromotesChildren)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());

    const Entity root = entities[0];
    const Entity first = entities[1];
    const Entity second = entities[2];

    AddRootCommitted(context, root);
    PlaceCommitted(context, first, root);
    PlaceCommitted(context, second, root, first);

    RemoveCommitted(context, root);

    CheckHierarchy(context, first, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, second, NullEntity, NullEntity, NullEntity, NullEntity);
    EXPECT_TRUE(context.Has<HierarchyRootTag>(first));
    EXPECT_TRUE(context.Has<HierarchyRootTag>(second));
}

TEST_F(HierarchyManagerTest, PendingSequenceFollowsWriteOrder)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    const PendingHierarchy pending = PendingHierarchy::Place(NullEntity);

    context.Add<PendingHierarchy>(entities[0], pending);
    context.Add<PendingHierarchy>(entities[1], pending);
    context.Add<PendingHierarchy>(entities[2], pending);

    const uint64_t first = context.Get<PendingHierarchy>(entities[0]).sequence;
    const uint64_t second = context.Get<PendingHierarchy>(entities[1]).sequence;
    const uint64_t third = context.Get<PendingHierarchy>(entities[2]).sequence;
    EXPECT_LT(first, second);
    EXPECT_LT(second, third);

    context.AddOrReplace<PendingHierarchy>(entities[0], pending);
    EXPECT_GT(context.Get<PendingHierarchy>(entities[0]).sequence, third);

    eastl::array<Entity, 2> batch;
    context.CreateEntity(batch.begin(), batch.end());
    context.Add<PendingHierarchy>(batch.begin(), batch.end(), pending);
    EXPECT_LT(context.Get<PendingHierarchy>(batch[0]).sequence,
              context.Get<PendingHierarchy>(batch[1]).sequence);
}

TEST_F(HierarchyManagerTest, FlushPlacesPendingEntitiesInSequenceOrder)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity root = entities[0];
    const Entity first = entities[1];
    const Entity second = entities[2];

    context.Add<PendingHierarchy>(root, PendingHierarchy::Place(NullEntity));
    context.Add<PendingHierarchy>(first, PendingHierarchy::Place(root));
    context.Add<PendingHierarchy>(second, PendingHierarchy::Place(root));

    EXPECT_FALSE(context.Has<Hierarchy>(root));
    EXPECT_EQ(context.GetView<Hierarchy>().size(), 0u);

    ASSERT_TRUE(hierarchy->Flush());

    EXPECT_EQ(context.GetView<Hierarchy>().size(), 3u);
    CheckHierarchy(context, root, NullEntity, second, NullEntity, NullEntity);
    CheckHierarchy(context, first, root, NullEntity, second, NullEntity);
    CheckHierarchy(context, second, root, NullEntity, NullEntity, first);
    EXPECT_TRUE(context.Has<HierarchyRootTag>(root));
    EXPECT_FALSE(context.Has<HierarchyRootTag>(first));
    EXPECT_FALSE(context.Has<HierarchyRootTag>(second));
    EXPECT_FALSE(context.Has<PendingHierarchy>(root));
    EXPECT_FALSE(context.Has<PendingHierarchy>(first));
    EXPECT_FALSE(context.Has<PendingHierarchy>(second));
}

TEST_F(HierarchyManagerTest, FlushMovesNodeWithChildren)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity oldParent = entities[0];
    const Entity node = entities[1];
    const Entity child = entities[2];
    const Entity newParent = entities[3];

    PlaceCommitted(context, child, node);
    PlaceCommitted(context, node, oldParent);
    AddRootCommitted(context, newParent);

    context.Add<PendingHierarchy>(node, PendingHierarchy::Place(newParent));
    ASSERT_TRUE(hierarchy->Flush());

    CheckHierarchy(context, oldParent, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, node, newParent, child, NullEntity, NullEntity);
    CheckHierarchy(context, child, node, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, newParent, NullEntity, node, NullEntity, NullEntity);
}

TEST_F(HierarchyManagerTest, FlushRemovesNodeAndPromotesChildren)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity parent = entities[0];
    const Entity node = entities[1];
    const Entity child = entities[2];
    const Entity next = entities[3];

    PlaceCommitted(context, child, node);
    PlaceCommitted(context, node, parent);
    PlaceCommitted(context, next, parent, node);

    context.Add<PendingHierarchy>(node, PendingHierarchy::Remove());
    ASSERT_TRUE(hierarchy->Flush());

    CheckHierarchy(context, parent, NullEntity, child, NullEntity, NullEntity);
    CheckHierarchy(context, child, parent, NullEntity, NullEntity, next);
    CheckHierarchy(context, next, parent, NullEntity, child, NullEntity);
    EXPECT_FALSE(context.Has<Hierarchy>(node));
    EXPECT_FALSE(context.Has<PendingHierarchy>(node));
}

TEST_F(HierarchyManagerTest, FlushRemovesRootAndPromotesChildren)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity root = entities[0];
    const Entity first = entities[1];
    const Entity second = entities[2];

    PlaceCommitted(context, first, root);
    PlaceCommitted(context, second, root, first);

    context.Add<PendingHierarchy>(root, PendingHierarchy::Remove());
    ASSERT_TRUE(hierarchy->Flush());

    CheckHierarchy(context, first, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, second, NullEntity, NullEntity, NullEntity, NullEntity);
    EXPECT_TRUE(context.Has<HierarchyRootTag>(first));
    EXPECT_TRUE(context.Has<HierarchyRootTag>(second));
    EXPECT_FALSE(context.Has<Hierarchy>(root));
    EXPECT_FALSE(context.Has<HierarchyRootTag>(root));
}

TEST_F(HierarchyManagerTest, FlushFailureDiscardsWholeBatch)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity node = entities[0];
    const Entity target = entities[1];
    const Entity outsider = entities[2];
    const Entity child = entities[3];

    AddRootCommitted(context, node);
    AddRootCommitted(context, target);

    context.Add<PendingHierarchy>(node, PendingHierarchy::Place(target));
    context.Add<PendingHierarchy>(child, PendingHierarchy::Place(outsider));

    ASSERT_FALSE(hierarchy->Flush());

    CheckHierarchy(context, node, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, target, NullEntity, NullEntity, NullEntity, NullEntity);
    EXPECT_TRUE(context.Has<HierarchyRootTag>(node));
    EXPECT_TRUE(context.Has<HierarchyRootTag>(target));
    EXPECT_FALSE(context.Has<Hierarchy>(child));
    EXPECT_FALSE(context.Has<PendingHierarchy>(node));
    EXPECT_FALSE(context.Has<PendingHierarchy>(child));
}

TEST_F(HierarchyManagerTest, FlushRejectsUnsequencedPending)
{
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity entity = context.CreateEntity();
    context.Add<PendingHierarchy>(entity, PendingHierarchy::Place(NullEntity));
    context.Get<PendingHierarchy>(entity).sequence = 0;

    ASSERT_FALSE(hierarchy->Flush());
    EXPECT_FALSE(context.Has<PendingHierarchy>(entity));
    EXPECT_FALSE(context.Has<Hierarchy>(entity));
}

TEST_F(HierarchyManagerTest, FlushRejectsForeignPrevSibling)
{
    eastl::array<Entity, 4> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity parentA = entities[0];
    const Entity parentB = entities[1];
    const Entity childOfB = entities[2];
    const Entity newcomer = entities[3];

    AddRootCommitted(context, parentA);
    PlaceCommitted(context, childOfB, parentB);

    context.Add<PendingHierarchy>(newcomer, PendingHierarchy::Place(parentA, childOfB));

    ASSERT_FALSE(hierarchy->Flush());

    CheckHierarchy(context, parentA, NullEntity, NullEntity, NullEntity, NullEntity);
    CheckHierarchy(context, parentB, NullEntity, childOfB, NullEntity, NullEntity);
    CheckHierarchy(context, childOfB, parentB, NullEntity, NullEntity, NullEntity);
    EXPECT_FALSE(context.Has<Hierarchy>(newcomer));
    EXPECT_FALSE(context.Has<PendingHierarchy>(newcomer));
}

TEST_F(HierarchyManagerTest, FlushRejectsCycle)
{
    eastl::array<Entity, 3> entities;
    context.CreateEntity(entities.begin(), entities.end());
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity parent = entities[0];
    const Entity node = entities[1];
    const Entity child = entities[2];

    PlaceCommitted(context, node, parent);
    PlaceCommitted(context, child, node);

    context.Add<PendingHierarchy>(parent, PendingHierarchy::Place(child));

    ASSERT_FALSE(hierarchy->Flush());

    CheckHierarchy(context, parent, NullEntity, node, NullEntity, NullEntity);
    CheckHierarchy(context, node, parent, child, NullEntity, NullEntity);
    CheckHierarchy(context, child, node, NullEntity, NullEntity, NullEntity);
    EXPECT_FALSE(context.Has<PendingHierarchy>(parent));
}

TEST_F(HierarchyManagerTest, FlushRemoveWithoutHierarchyIsNoOp)
{
    auto hierarchy = Service<IHierarchy>::Get();
    ASSERT_TRUE(hierarchy);

    const Entity entity = context.CreateEntity();
    context.Add<PendingHierarchy>(entity, PendingHierarchy::Remove());

    ASSERT_TRUE(hierarchy->Flush());
    EXPECT_FALSE(context.Has<Hierarchy>(entity));
    EXPECT_FALSE(context.Has<PendingHierarchy>(entity));
}



