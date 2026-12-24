#pragma once

#include <ECS/Entity.h>
#include <ECS/ComponentTraits.h>

namespace Spark
{
    /// @brief The Hierarchy component is used to represent the hierarchical information of an Entity. 
    /// It records the Entity's parent node, previous sibling node, next sibling node, and first child node. 
    /// If you want to directly add this component to an Entity, you must ensure that the information within 
    /// it is correct (for example, sibling nodes must share the same parent node as this node). 
    /// 
    /// If you provide incorrect information, this information will be reported to the Scene for ignoring, 
    /// but the component will not be modified or removed.
    ///
    /// It is recommended to use the interfaces provided in IHierarchy, as they automatically manage 
    /// the Hierarchy component.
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