#include "HierarchyManager.h"
#include "HierarchyUtility.h"

#include <Log/ILogSystem.h>
#include <ECS/WorldContext.h>
#include <ECS/ExecuteContext.h>
#include <ECS/Common.h>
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
        m_nextSequence = nextSequence;
        ComponentEventBus::Handler::BusConnect(GetTypeId<PendingHierarchy>());
        EntityEventBus::Handler::BusConnect();
    }

    void HierarchyManager::ShutdownInternal()
    {
        EntityEventBus::Handler::BusDisconnect();
        ComponentEventBus::Handler::BusDisconnect(GetTypeId<PendingHierarchy>());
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

    void HierarchyManager::OnEntityDestory(Entity entity)
    {
        WorldContext* world = WorldExecuteContext::Current();
        if (world == nullptr || !world->Has<Hierarchy>(entity))
        {
            return;
        }

        ContextStorage<Entity>& storage = *world;
        const Hierarchy hierarchy = storage.Get<Hierarchy>(entity);

        if (hierarchy.parent == NullEntity)
        {
            for (Entity child = hierarchy.firstChild; child != NullEntity && storage.Has<Hierarchy>(child);)
            {
                const Entity next = storage.Get<Hierarchy>(child).nextSibling;
                if (!storage.Has<HierarchyRootTag>(child))
                {
                    storage.Add<HierarchyRootTag>(child);
                }
                child = next;
            }
        }

        DetachNodeImpl<Hierarchy>(storage, entity, hierarchy, true);

        if (storage.Has<HierarchyRootTag>(entity))
        {
            storage.Remove<HierarchyRootTag>(entity);
        }
    }

    void HierarchyManager::OnComponentConstruct(Entity entity)
    {
        AssignSequence(entity);
    }

    void HierarchyManager::OnComponentUpdated(Entity entity)
    {
        AssignSequence(entity);
    }

    void HierarchyManager::AssignSequence(Entity entity)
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