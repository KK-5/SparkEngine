#pragma once

#include <EBus/EBus.h>

#include <Math/Vector3.h>

namespace Spark::Render
{
    //! A click's pick: a world-space ray, built by whoever asks, so a CPU-side query and the GPU
    //! trace use the same one.
    struct PickRequest
    {
        Math::Vector3 m_origin;
        Math::Vector3 m_direction;   //!< Normalized.
        float         m_maxDistance = 0.0f;
    };

    //! Ask for a pick; PickingSystem is the one handler. The answer is not an event: the picked
    //! entity is tagged SelectTag / ActiveTag, the scene being where a selection lives.
    struct PickingEvents : public EBusTraits
    {
        static constexpr EBusHandlerPolicy HandlerPolicy = EBusHandlerPolicy::Single;
        static constexpr EBusAddressPolicy AddressPolicy = EBusAddressPolicy::Single;

        virtual void OnPickRequest(const PickRequest& request) {}
    };

    using PickingBus = EBus<PickingEvents>;
}
