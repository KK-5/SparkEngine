#pragma once

#include <EASTL/vector.h>

#include "InputEvent.h"

namespace Spark::Input
{
    //! The single input event queue component living on an entity in WorldContext.
    //! Platform capture writes to it; InputRouterSystem drains it.
    struct InputEventQueue
    {
        eastl::vector<InputEvent> m_events;
    };
}
