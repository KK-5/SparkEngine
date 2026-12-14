#pragma once

#include <Base.h>

#include <RHI/Attachment/AttachmentEnums.h>
#include <RHI/Format.h>
#include <RHI/HardwareQueue.h>
#include <RHI/Resource/Image/ImageDescriptor.h>

//! The per-pixel ReSTIR DI reservoir as GPU resources. Lib/Sample/ReSTIRDIReservoir.hlsli
//! owns the record layout and its bit packing; this header owns the names and formats, so a
//! pass declares the images without knowing how the fields are split.
//!
//! A reservoir is two images: the sample it selected (light slot, triangle, emitter
//! coordinates, candidate count) and the weights that value it (target score, final
//! multiplier, source PDF and visibility, hit distance). Only the final pair crosses frames.
namespace Spark::Render::ReSTIRDIReservoirs
{
    //! lightData, primitiveIndex, uvData, asuint(M) for fractional confidence.
    constexpr RHI::Format kSampleFormat = RHI::Format::R32G32B32A32_UINT;
    //! targetPdf, weight, packedSourcePdfAndVisibility, hitT.
    constexpr RHI::Format kWeightsFormat = RHI::Format::R32G32B32A32_UINT;

    inline const RHI::AttachmentId InitialSample("ReservoirInitialSample");
    inline const RHI::AttachmentId InitialWeights("ReservoirInitialWeights");
    inline const RHI::AttachmentId TemporalSample("ReservoirTemporalSample");
    inline const RHI::AttachmentId TemporalWeights("ReservoirTemporalWeights");
    inline const RHI::AttachmentId TemporalSamplePositions("TemporalSamplePositions");
    inline const RHI::AttachmentId TemporalWinner("ReSTIRDITemporalWinner");
    inline const RHI::AttachmentId FinalSample("ReservoirFinalSample");
    inline const RHI::AttachmentId FinalWeights("ReservoirFinalWeights");

    //! Both images are written as UAVs by one pass and read as SRVs by the next, never as a
    //! color target, so they need neither the Color flag nor a clear value. Every pass that
    //! touches them runs on the graphics queue.
    inline RHI::ImageDescriptor MakeDescriptor(uint32_t width, uint32_t height, RHI::Format format)
    {
        RHI::ImageDescriptor descriptor =
            RHI::ImageDescriptor::Create2D(RHI::ImageBindFlags::ShaderReadWrite, width, height, format);
        descriptor.m_sharedQueueMask = RHI::HardwareQueueClassMask::Graphics;
        return descriptor;
    }

    inline RHI::ImageDescriptor SampleDescriptor(uint32_t width, uint32_t height)
    {
        return MakeDescriptor(width, height, kSampleFormat);
    }

    inline RHI::ImageDescriptor WeightsDescriptor(uint32_t width, uint32_t height)
    {
        return MakeDescriptor(width, height, kWeightsFormat);
    }
}
