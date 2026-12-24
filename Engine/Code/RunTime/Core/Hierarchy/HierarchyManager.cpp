#include "HierarchyManager.h"
#include "HierarchyUtility.h"

#include <Log/ILogSystem.h>
#include <ECS/Tag.h>
#include <ECS/WorldContext.h>
#include <ECS/ExecuteContext.h>
#include <ECS/Common.h>
#include <ECS/Merge/MergeComponents.h>
#include <Reflection/RTTI.h>

namespace Spark
{
    namespace HierarchyInternal
    {
        struct HierarchyDraft : Hierarchy {};
        struct HierarchyDraftRemoved {};

        template<>
        HierarchyDraft& GetNode<HierarchyDraft>(ContextStorage<Entity>& storage, Entity entity)
        {
            if (!storage.Has<HierarchyDraft>(entity))
            {
                HierarchyDraft draft;
                static_cast<Hierarchy&>(draft) = storage.Get<Hierarchy>(entity);
                storage.Add<HierarchyDraft>(entity, draft);
            }
            return storage.Get<HierarchyDraft>(entity);
        }
    }

    namespace
    {
        using HierarchyInternal::HierarchyDraft;
        using HierarchyInternal::HierarchyDraftRemoved;
        using HierarchyInternal::DetachNodeImpl;
        using HierarchyInternal::AttachNodeImpl;
        using HierarchyInternal::GetNode;

        bool DraftHas(ContextStorage<Entity>& storage, Entity entity)
        {
            if (storage.Has<HierarchyDraft>(entity))
            {
                return true;
            }
            if (storage.Has<HierarchyDraftRemoved>(entity))
            {
                return false;
            }
            return storage.Has<Hierarchy>(entity);
        }

        Hierarchy& DraftGet(ContextStorage<Entity>& storage, Entity entity)
        {
            return static_cast<Hierarchy&>(GetNode<HierarchyDraft>(storage, entity));
        }

        void DraftCreate(ContextStorage<Entity>& storage, Entity entity)
        {
            if (storage.Has<HierarchyDraftRemoved>(entity))
            {
                storage.Remove<HierarchyDraftRemoved>(entity);
            }
            if (!storage.Has<HierarchyDraft>(entity))
            {
                storage.Add<HierarchyDraft>(entity, HierarchyDraft{});
            }
            static_cast<Hierarchy&>(storage.Get<HierarchyDraft>(entity)) = Hierarchy{};
        }

        void DraftRemove(ContextStorage<Entity>& storage, Entity entity)
        {
            if (storage.Has<HierarchyDraft>(entity))
            {
                storage.Remove<HierarchyDraft>(entity);
            }
            if (!storage.Has<HierarchyDraftRemoved>(entity))
            {
                storage.Add<HierarchyDraftRemoved>(entity);
            }
        }

        void ClearDrafts(ContextStorage<Entity>& storage)
        {
            storage.Clear<HierarchyDraft>();
            storage.Clear<HierarchyDraftRemoved>();
        }
    }

    void HierarchyManager::InitInternal()
    {
        auto& context = *WorldExecuteContext::Current();
        context.RegisterEventOnEntityRemove<Hierarchy>();
        ComponentEventBus::Handler::BusConnect(GetTypeId<Hierarchy>());

        ContextStorage<Entity>& storage = context;
        uint64_t nextSequence = 1;
        for (Entity entity : storage.GetView<PendingHierarchy>())
        {
            const uint64_t sequence = storage.Get<PendingHierarchy>(entity).sequence;
            if (sequence >= nextSequence)
            {
                nextSequence = sequence + 1;
            }
        }
        m_pendingHierarchyHandler.SetNextSequence(nextSequence);
        m_pendingHierarchyHandler.BusConnect(GetTypeId<PendingHierarchy>());
    }

    void HierarchyManager::ShutdownInternal()
    {
        m_pendingHierarchyHandler.BusDisconnect(GetTypeId<PendingHierarchy>());
        ComponentEventBus::Handler::BusDisconnect(GetTypeId<Hierarchy>());
    }

    bool HierarchyManager::Flush()
    {
        WorldContext* world = WorldExecuteContext::Current();
        if (world == nullptr)
        {
            return false;
        }

        ContextStorage<Entity>& storage = *world;

        if (storage.GetView<PendingHierarchy>().size() == 0)
        {
            return true;
        }

        storage.Sort<PendingHierarchy>([](const PendingHierarchy& lhs, const PendingHierarchy& rhs)
        {
            return lhs.sequence < rhs.sequence;
        });

        auto failBatch = [&]()
        {
            storage.Clear<PendingHierarchy>();
            ClearDrafts(storage);
            return false;
        };

        ClearDrafts(storage);

        for (Entity entity : storage.GetView<PendingHierarchy>())
        {
            const PendingHierarchy pending = storage.Get<PendingHierarchy>(entity);

            if (pending.sequence == 0)
            {
                LOG_ERROR("[HierarchyManager] Flush: pending hierarchy has no sequence.");
                return failBatch();
            }

            if (pending.operation == PendingHierarchy::Operation::Place)
            {
                const Entity parent = pending.parent;
                const Entity prevSibling = pending.prevSibling;

                if (parent == NullEntity && prevSibling != NullEntity)
                {
                    LOG_ERROR("[HierarchyManager] Flush: a root cannot have a sibling anchor.");
                    return failBatch();
                }

                if (parent != NullEntity)
                {
                    if (!DraftHas(storage, parent) || parent == entity)
                    {
                        LOG_ERROR("[HierarchyManager] Flush: invalid parent for pending hierarchy.");
                        return failBatch();
                    }

                    if (prevSibling != NullEntity)
                    {
                        if (prevSibling == entity || !DraftHas(storage, prevSibling)
                            || DraftGet(storage, prevSibling).parent != parent)
                        {
                            LOG_ERROR("[HierarchyManager] Flush: invalid prevSibling for pending hierarchy.");
                            return failBatch();
                        }
                    }

                    Entity ancestor = parent;
                    while (ancestor != NullEntity)
                    {
                        if (ancestor == entity)
                        {
                            LOG_ERROR("[HierarchyManager] Flush: pending hierarchy would create a cycle.");
                            return failBatch();
                        }
                        if (!DraftHas(storage, ancestor))
                        {
                            LOG_ERROR("[HierarchyManager] Flush: ancestor is missing from hierarchy.");
                            return failBatch();
                        }
                        ancestor = DraftGet(storage, ancestor).parent;
                    }
                }

                if (DraftHas(storage, entity))
                {
                    const Hierarchy previous = DraftGet(storage, entity);
                    DetachNodeImpl<HierarchyDraft>(storage, entity, previous, false);
                }
                else
                {
                    DraftCreate(storage, entity);
                }

                AttachNodeImpl<HierarchyDraft>(storage, entity, parent, prevSibling, NullEntity);
            }
            else if (DraftHas(storage, entity))
            {
                const Hierarchy previous = DraftGet(storage, entity);
                DetachNodeImpl<HierarchyDraft>(storage, entity, previous, true);
                DraftRemove(storage, entity);
            }
        }

        for (Entity entity : storage.GetView<HierarchyDraft>())
        {
            const Hierarchy& hierarchy = storage.Get<HierarchyDraft>(entity);
            if (storage.Has<Hierarchy>(entity))
            {
                storage.Get<Hierarchy>(entity) = hierarchy;
            }
            else
            {
                storage.Add<Hierarchy>(entity, hierarchy);
            }

            if (hierarchy.parent == NullEntity)
            {
                if (!storage.Has<HierarchyRootTag>(entity))
                {
                    storage.Add<HierarchyRootTag>(entity);
                }
            }
            else if (storage.Has<HierarchyRootTag>(entity))
            {
                storage.Remove<HierarchyRootTag>(entity);
            }
        }

        for (Entity entity : storage.GetView<HierarchyDraftRemoved>())
        {
            if (storage.Has<Hierarchy>(entity))
            {
                storage.Remove<Hierarchy>(entity);
            }
            if (storage.Has<HierarchyRootTag>(entity))
            {
                storage.Remove<HierarchyRootTag>(entity);
            }
        }

        storage.Clear<PendingHierarchy>();
        ClearDrafts(storage);
        return true;
    }

    bool HierarchyManager::Valid(const ContextStorage<Entity>& context, const Hierarchy& hierarchy) const
    {
        if (hierarchy.parent != NullEntity && !context.Has<Hierarchy>(hierarchy.parent))
        {
            LOG_ERROR("[HierarchyManager] Valid: Entity has parent but the parent entity has no Hierarchy.");
            return false;
        }

        if (hierarchy.prevSibling != NullEntity && !context.Has<Hierarchy>(hierarchy.prevSibling))
        {
            LOG_ERROR("[HierarchyManager] Valid: Entity has prevSibling but the prevSibling entity has no Hierarchy.");
            return false;
        }

        if (hierarchy.nextSibling != NullEntity && !context.Has<Hierarchy>(hierarchy.nextSibling))
        {
            LOG_ERROR("[HierarchyManager] Valid: Entity has nextSibling but the nextSibling entity has no Hierarchy.");
            return false;
        }

        if (hierarchy.firstChild != NullEntity && !context.Has<Hierarchy>(hierarchy.firstChild))
        {
            LOG_ERROR("[HierarchyManager] Valid: Entity has firstChild but the firstChild entity has no Hierarchy.");
            return false;
        }

        if (hierarchy.nextSibling != NullEntity || hierarchy.prevSibling != NullEntity)
        { 
            if (hierarchy.parent == NullEntity)
            {
                LOG_ERROR("[HierarchyManager] Valid: Entity has sibling but it does not has a parent.");
                return false;
            }

            if (hierarchy.prevSibling != NullEntity)
            {
                Entity siblingParent = context.Get<Hierarchy>(hierarchy.prevSibling).parent;
                if (siblingParent != hierarchy.parent)
                {
                    LOG_ERROR("[HierarchyManager] Valid: Entity and its previous sibling has a different parent.");
                    return false;
                }
                Entity next = context.Get<Hierarchy>(hierarchy.prevSibling).nextSibling;
                if (next != hierarchy.nextSibling)
                {
                    LOG_ERROR("[HierarchyManager] Valid: The previous sibling has a next entity and it is different from the nextSibling in this Hierarchy.");
                    return false;
                }
            }

            if (hierarchy.nextSibling != NullEntity)
            {
                Entity siblingParent = context.Get<Hierarchy>(hierarchy.nextSibling).parent;
                if (siblingParent != hierarchy.parent)
                {
                    LOG_ERROR("[HierarchyManager] Valid: Entity and its next sibling has a different parent.");
                    return false;
                }
                Entity prev = context.Get<Hierarchy>(hierarchy.nextSibling).prevSibling;
                if (prev != hierarchy.prevSibling)
                {
                    LOG_ERROR("[HierarchyManager] Valid: The next sibling has a previous entity and it is different from the prevSibling in this Hierarchy.");
                    return false;
                }
            }

            if (hierarchy.prevSibling != NullEntity && hierarchy.nextSibling != NullEntity)
            {
                Entity next = context.Get<Hierarchy>(hierarchy.prevSibling).nextSibling;
                Entity prev = context.Get<Hierarchy>(hierarchy.nextSibling).prevSibling;
                if (next != prev)
                {
                    LOG_ERROR("[HierarchyManager] Valid: Hierarchy both set prevSibling and nextSibling but they are not adjacent now.");
                    return false;
                }
            }
        }
        else  // both prev and next are null
        {
            if (hierarchy.parent != NullEntity)
            {
                if (context.Get<Hierarchy>(hierarchy.parent).firstChild != NullEntity)
                {
                    LOG_ERROR("[HierarchyManager] Valid: The parent entity already has child, "
                        "but Hierarchy have not specified the insertion position for this entity."
                        "(Both prevSibling and nextSibling are null)");
                    return false;
                }
            }
        }

        return true;
    }

    void HierarchyManager::ForEachChild(const ContextStorage<Entity>& context, const Hierarchy& hierarchy,
        eastl::function<void(Entity entity)> func)
    {
        Entity cur = hierarchy.firstChild;
        while(cur != NullEntity && context.Has<Hierarchy>(cur))
        {
            func(cur);
            cur = context.Get<Hierarchy>(cur).nextSibling;
        }
    }

    void HierarchyManager::DetachNode(ContextStorage<Entity>& context, Entity entity, const Hierarchy& hierarchy,
        DetachPolicy policy)
    {
        DetachNodeImpl<Hierarchy>(context, entity, hierarchy, policy == DetachPolicy::PromoteChildren);
    }

    void HierarchyManager::AttachNode(ContextStorage<Entity>& context, Entity entity, Entity parent,
        Entity prevSibling, Entity nextSiblingHint)
    {
        AttachNodeImpl<Hierarchy>(context, entity, parent, prevSibling, nextSiblingHint);
    }

    void HierarchyManager::RemoveEntityInternal(ContextStorage<Entity>& context, Entity entity, Hierarchy hierarchy)
    {
        if (hierarchy.parent == NullEntity)
        {
            ForEachChild(context, hierarchy, [&](Entity child)
            {
                if (!context.Has<HierarchyRootTag>(child))
                {
                    context.Add<HierarchyRootTag>(child);
                }
            });
        }

        DetachNode(context, entity, hierarchy, DetachPolicy::PromoteChildren);
    }

    void HierarchyManager::AddEntityInternal(ContextStorage<Entity>& context, Entity entity)
    {
        const auto hier = context.Get<Hierarchy>(entity);

        AttachNode(context, entity, hier.parent, hier.prevSibling, hier.nextSibling);

        if (hier.parent != NullEntity && context.Has<HierarchyRootTag>(entity))
        {
            context.Remove<HierarchyRootTag>(entity);
        }

        bool isFirst = true;
        ForEachChild(context, hier, [&](Entity child){
            auto& curHier = context.Get<Hierarchy>(child);
            curHier.parent = entity;
            if (context.Has<HierarchyRootTag>(child))
            {
                context.Remove<HierarchyRootTag>(child);
            }

            if (isFirst)
            {
                Entity prev = curHier.prevSibling;
                if (prev != NullEntity)
                {
                    context.Get<Hierarchy>(prev).nextSibling = NullEntity;
                }
                curHier.prevSibling = NullEntity;
                isFirst = false;
            }
        });
    }

    void HierarchyManager::OnComponentConstruct(Entity entity)
    {
        auto& context = *WorldExecuteContext::Current();
        const auto& hier = context.Get<Hierarchy>(entity);
        if (!Valid(context, hier))
        {
            LOG_ERROR("[HierarchyManager] OnComponentConstruct: Hierarchy is invalid, will remove the hierarchy");
            ComponentEventBus::Handler::BusDisconnect();
            context.Remove<Hierarchy>(entity);
            ComponentEventBus::Handler::BusConnect(GetTypeId<Hierarchy>());
            return;
        }
        
        AddEntityInternal(context, entity);

        if (hier.parent == NullEntity && !context.Has<HierarchyRootTag>(entity))
        {
            context.Add<HierarchyRootTag>(entity);
        }
    }

    void HierarchyManager::OnComponentsConstruct(eastl::span<const Entity> entities)
    {
        auto& context = *WorldExecuteContext::Current();

        for (Entity entity : entities)
        {
            const auto& hier = context.Get<Hierarchy>(entity);

            // References inside the batch already form a consistent tree; only edges that leave it
            // need linking in. An entity carrying MergedFrom is one of the arrivals.
            const bool parentInBatch = hier.parent != NullEntity && context.Has<MergedFrom<Entity>>(hier.parent);
            if (!parentInBatch)
            {
                if (!Valid(context, hier))
                {
                    LOG_ERROR("[HierarchyManager] OnComponentsConstruct: Hierarchy is invalid, will remove the hierarchy");
                    ComponentEventBus::Handler::BusDisconnect();
                    context.Remove<Hierarchy>(entity);
                    ComponentEventBus::Handler::BusConnect(GetTypeId<Hierarchy>());
                    continue;
                }

                AddEntityInternal(context, entity);
            }

            if (hier.parent == NullEntity && !context.Has<HierarchyRootTag>(entity))
            {
                context.Add<HierarchyRootTag>(entity);
            }
        }
    }

    void HierarchyManager::OnComponentWillUpdate(Entity entity)
    {
        auto& context = *WorldExecuteContext::Current();
        const auto oldHier = context.Get<Hierarchy>(entity);

        DetachNode(context, entity, oldHier, DetachPolicy::KeepChildren);
    }

    void HierarchyManager::OnComponentUpdated(Entity entity)
    {
        auto& context = *WorldExecuteContext::Current();
        const auto& hier = context.Get<Hierarchy>(entity);
        if (!Valid(context, hier))
        {
            LOG_ERROR("[HierarchyManager] OnComponentUpdated: Hierarchy is invalid, will remove the hierarchy");
            ComponentEventBus::Handler::BusDisconnect();
            context.Remove<Hierarchy>(entity);
            ComponentEventBus::Handler::BusConnect(GetTypeId<Hierarchy>());
            return;
        }

        AddEntityInternal(context, entity);
        if (hier.parent == NullEntity && !context.Has<HierarchyRootTag>(entity))
        {
            context.Add<HierarchyRootTag>(entity);
        }
    }

    void HierarchyManager::OnComponentDestory(Entity entity)
    {
        auto& context = *WorldExecuteContext::Current();
        RemoveEntityInternal(context, entity, context.Get<Hierarchy>(entity));

        if (context.Has<HierarchyRootTag>(entity))
        {
            context.Remove<HierarchyRootTag>(entity);
        }
    }

    void HierarchyManager::PendingHierarchyHandler::OnComponentConstruct(Entity entity)
    {
        AssignSequence(entity);
    }

    void HierarchyManager::PendingHierarchyHandler::OnComponentUpdated(Entity entity)
    {
        AssignSequence(entity);
    }

    void HierarchyManager::PendingHierarchyHandler::SetNextSequence(uint64_t nextSequence)
    {
        m_nextSequence = nextSequence;
    }

    void HierarchyManager::PendingHierarchyHandler::AssignSequence(Entity entity)
    {
        WorldContext* world = WorldExecuteContext::Current();
        if (world == nullptr)
        {
            return;
        }

        if (auto* pending = world->TryGet<PendingHierarchy>(entity))
        {
            pending->sequence = m_nextSequence++;
        }
    }
}