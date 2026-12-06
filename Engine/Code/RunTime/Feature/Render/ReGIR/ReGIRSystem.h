#pragma once

#include <RHI/Context/RHIContext.h>
#include <Staging/StagingBuffer.h>

#include "ReGIRParameters.h"

namespace Spark::Render
{
    class ReGIRSystem
    {
    public:
        void Init(RHI::Device& device);

        //! Writes and tags the current frame's parameter buffer.
        void Update(RHI::RHIContext& context);
        void Shutdown();

    private:
        ReGIRParameters m_parameters;
        StagingBuffer   m_parameterBuffer;
    };
}
