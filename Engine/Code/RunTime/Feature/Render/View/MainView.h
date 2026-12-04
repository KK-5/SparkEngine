#pragma once

#include <RHI/Context/RHIContext.h>

#include <CoreComponents/Tags.h>

#include "ViewTags.h"

namespace Spark::Render
{
    //! The main view's T (e.g. its ViewTemporalAA settings), or null when it has none. The
    //! first main view only: passes that read one view's settings assume a single main view.
    template<typename T>
    const T* FindMainViewComponent(RHI::RHIContext& ctx)
    {
        for (auto [view, component] : ctx.GetView<MainViewTag, T>().each())
        {
            return &component;
        }
        return nullptr;
    }

    //! The first live view of type ViewTag carrying T (e.g. its ViewportRenderSettings), or
    //! null when none does. Dead and inactive views are skipped: a pass reads the settings of
    //! a frame that is being drawn, not of a view that is on its way out. Still the first one
    //! only, for the same reason FindMainViewComponent reads one view's settings.
    template<typename ViewTag, typename T>
    const T* FindFirstViewComponent(RHI::RHIContext& ctx)
    {
        for (auto [view, component] : ctx.GetView<ViewTag, T>(Exclude<DeadTag, ViewInactiveTag>).each())
        {
            return &component;
        }
        return nullptr;
    }
}
