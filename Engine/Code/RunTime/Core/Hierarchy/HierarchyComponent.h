#pragma once

#include <ECS/Entity.h>
#include <ECS/ComponentTraits.h>

namespace Spark
{
    /// @brief Committed hierarchy links: parent, children and sibling order.
    ///
    /// Normal edits write PendingHierarchy and commit with IHierarchy::Flush. Writing Hierarchy directly
    /// is the import/direct exception and requires the caller to keep the whole tree consistent.
    struct Hierarchy
    {
        Entity parent {NullEntity};
        Entity firstChild {NullEntity};
        Entity prevSibling {NullEntity};
        Entity nextSibling {NullEntity};
    };

    SPARK_COMPONENT_TRAITS(Hierarchy,
        static constexpr ComponentFlags flags = ComponentFlags::Persistent;
        static constexpr ComponentEventMask componentEvents = ComponentEventMask::All;
        static constexpr auto entityRefs = EntityRefs<&Hierarchy::parent, &Hierarchy::firstChild, &Hierarchy::prevSibling, &Hierarchy::nextSibling>;
    )

    struct PendingHierarchy
    {
        enum class Operation : uint8_t
        {
            Place,
            Remove
        };

        Operation operation{Operation::Place};
        Entity parent{NullEntity};
        Entity prevSibling{NullEntity};
        uint64_t sequence{0};

        static PendingHierarchy Place(Entity parent, Entity prevSibling = NullEntity)
        {
            PendingHierarchy pending;
            pending.parent = parent;
            pending.prevSibling = prevSibling;
            return pending;
        }

        static PendingHierarchy Remove()
        {
            PendingHierarchy pending;
            pending.operation = Operation::Remove;
            return pending;
        }
    };

    SPARK_COMPONENT_TRAITS(PendingHierarchy,
        static constexpr ComponentEventMask componentEvents = ComponentEventMask::Create | ComponentEventMask::Updated;
    )

    /// @brief Mark an entity is hierarchy tag.
    struct HierarchyRootTag {};
}