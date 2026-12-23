/*
 * Modified by SparkEngine in 2025
 *  -- ConvertBarrierAccess / Sync / Layout: RHI AccessFlags and AttachmentStage to enhanced barriers.
 */

#include "Conversions.h"

#include <Math/Bit.h>
#include <Log/ILogSystem.h>
#include <Resource/Buffer/Buffer.h>
#include <Resource/Image/Image.h>
#include <RHI/RayTracing/RayTracingInstance.h>

namespace Spark::RHI::DX12
{
    static_assert(sizeof(RHI::RayTracingInstance) == sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
    static_assert(offsetof(RHI::RayTracingInstance, m_transform) == offsetof(D3D12_RAYTRACING_INSTANCE_DESC, Transform));
    static_assert(offsetof(RHI::RayTracingInstance, m_accelerationStructureAddress)
                  == offsetof(D3D12_RAYTRACING_INSTANCE_DESC, AccelerationStructure));

    DXGI_FORMAT ConvertFormat(RHI::Format format, [[maybe_unused]] bool raiseAsserts)
    {
        switch (format)
        {
        case RHI::Format::Unknown:
            return DXGI_FORMAT_UNKNOWN;
        case RHI::Format::R32G32B32A32_FLOAT:
            return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case RHI::Format::R32G32B32A32_UINT:
            return DXGI_FORMAT_R32G32B32A32_UINT;
        case RHI::Format::R32G32B32A32_SINT:
            return DXGI_FORMAT_R32G32B32A32_SINT;
        case RHI::Format::R32G32B32_FLOAT:
            return DXGI_FORMAT_R32G32B32_FLOAT;
        case RHI::Format::R32G32B32_UINT:
            return DXGI_FORMAT_R32G32B32_UINT;
        case RHI::Format::R32G32B32_SINT:
            return DXGI_FORMAT_R32G32B32_SINT;
        case RHI::Format::R16G16B16A16_FLOAT:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case RHI::Format::R16G16B16A16_UNORM:
            return DXGI_FORMAT_R16G16B16A16_UNORM;
        case RHI::Format::R16G16B16A16_UINT:
            return DXGI_FORMAT_R16G16B16A16_UINT;
        case RHI::Format::R16G16B16A16_SNORM:
            return DXGI_FORMAT_R16G16B16A16_SNORM;
        case RHI::Format::R16G16B16A16_SINT:
            return DXGI_FORMAT_R16G16B16A16_SINT;
        case RHI::Format::R32G32_FLOAT:
            return DXGI_FORMAT_R32G32_FLOAT;
        case RHI::Format::R32G32_UINT:
            return DXGI_FORMAT_R32G32_UINT;
        case RHI::Format::R32G32_SINT:
            return DXGI_FORMAT_R32G32_SINT;
        case RHI::Format::D32_FLOAT_S8X24_UINT:
            return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        case RHI::Format::R10G10B10A2_UNORM:
            return DXGI_FORMAT_R10G10B10A2_UNORM;
        case RHI::Format::R10G10B10A2_UINT:
            return DXGI_FORMAT_R10G10B10A2_UINT;
        case RHI::Format::R11G11B10_FLOAT:
            return DXGI_FORMAT_R11G11B10_FLOAT;
        case RHI::Format::R8G8B8A8_UNORM:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case RHI::Format::R8G8B8A8_UNORM_SRGB:
            return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case RHI::Format::R8G8B8A8_UINT:
            return DXGI_FORMAT_R8G8B8A8_UINT;
        case RHI::Format::R8G8B8A8_SNORM:
            return DXGI_FORMAT_R8G8B8A8_SNORM;
        case RHI::Format::R8G8B8A8_SINT:
            return DXGI_FORMAT_R8G8B8A8_SINT;
        case RHI::Format::R16G16_FLOAT:
            return DXGI_FORMAT_R16G16_FLOAT;
        case RHI::Format::R16G16_UNORM:
            return DXGI_FORMAT_R16G16_UNORM;
        case RHI::Format::R16G16_UINT:
            return DXGI_FORMAT_R16G16_UINT;
        case RHI::Format::R16G16_SNORM:
            return DXGI_FORMAT_R16G16_SNORM;
        case RHI::Format::R16G16_SINT:
            return DXGI_FORMAT_R16G16_SINT;
        case RHI::Format::D32_FLOAT:
            return DXGI_FORMAT_D32_FLOAT;
        case RHI::Format::R32_FLOAT:
            return DXGI_FORMAT_R32_FLOAT;
        case RHI::Format::R32_UINT:
            return DXGI_FORMAT_R32_UINT;
        case RHI::Format::R32_SINT:
            return DXGI_FORMAT_R32_SINT;
        case RHI::Format::D24_UNORM_S8_UINT:
            return DXGI_FORMAT_D24_UNORM_S8_UINT;
        case RHI::Format::R8G8_UNORM:
            return DXGI_FORMAT_R8G8_UNORM;
        case RHI::Format::R8G8_UINT:
            return DXGI_FORMAT_R8G8_UINT;
        case RHI::Format::R8G8_SNORM:
            return DXGI_FORMAT_R8G8_SNORM;
        case RHI::Format::R8G8_SINT:
            return DXGI_FORMAT_R8G8_SINT;
        case RHI::Format::R16_FLOAT:
            return DXGI_FORMAT_R16_FLOAT;
        case RHI::Format::D16_UNORM:
            return DXGI_FORMAT_D16_UNORM;
        case RHI::Format::R16_UNORM:
            return DXGI_FORMAT_R16_UNORM;
        case RHI::Format::R16_UINT:
            return DXGI_FORMAT_R16_UINT;
        case RHI::Format::R16_SNORM:
            return DXGI_FORMAT_R16_SNORM;
        case RHI::Format::R16_SINT:
            return DXGI_FORMAT_R16_SINT;
        case RHI::Format::R8_UNORM:
            return DXGI_FORMAT_R8_UNORM;
        case RHI::Format::R8_UINT:
            return DXGI_FORMAT_R8_UINT;
        case RHI::Format::R8_SNORM:
            return DXGI_FORMAT_R8_SNORM;
        case RHI::Format::R8_SINT:
            return DXGI_FORMAT_R8_SINT;
        case RHI::Format::A8_UNORM:
            return DXGI_FORMAT_A8_UNORM;
        case RHI::Format::R1_UNORM:
            return DXGI_FORMAT_R1_UNORM;
        case RHI::Format::R9G9B9E5_SHAREDEXP:
            return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
        case RHI::Format::R8G8_B8G8_UNORM:
            return DXGI_FORMAT_R8G8_B8G8_UNORM;
        case RHI::Format::G8R8_G8B8_UNORM:
            return DXGI_FORMAT_G8R8_G8B8_UNORM;
        case RHI::Format::BC1_UNORM:
            return DXGI_FORMAT_BC1_UNORM;
        case RHI::Format::BC1_UNORM_SRGB:
            return DXGI_FORMAT_BC1_UNORM_SRGB;
        case RHI::Format::BC2_UNORM:
            return DXGI_FORMAT_BC2_UNORM;
        case RHI::Format::BC2_UNORM_SRGB:
            return DXGI_FORMAT_BC2_UNORM_SRGB;
        case RHI::Format::BC3_UNORM:
            return DXGI_FORMAT_BC3_UNORM;
        case RHI::Format::BC3_UNORM_SRGB:
            return DXGI_FORMAT_BC3_UNORM_SRGB;
        case RHI::Format::BC4_UNORM:
            return DXGI_FORMAT_BC4_UNORM;
        case RHI::Format::BC4_SNORM:
            return DXGI_FORMAT_BC4_SNORM;
        case RHI::Format::BC5_UNORM:
            return DXGI_FORMAT_BC5_UNORM;
        case RHI::Format::BC5_SNORM:
            return DXGI_FORMAT_BC5_SNORM;
        case RHI::Format::B5G6R5_UNORM:
            return DXGI_FORMAT_B5G6R5_UNORM;
        case RHI::Format::B5G5R5A1_UNORM:
            return DXGI_FORMAT_B5G5R5A1_UNORM;
        case RHI::Format::B8G8R8A8_UNORM:
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        case RHI::Format::B8G8R8X8_UNORM:
            return DXGI_FORMAT_B8G8R8X8_UNORM;
        case RHI::Format::R10G10B10_XR_BIAS_A2_UNORM:
            return DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM;
        case RHI::Format::B8G8R8A8_UNORM_SRGB:
            return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        case RHI::Format::B8G8R8X8_UNORM_SRGB:
            return DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
        case RHI::Format::BC6H_UF16:
            return DXGI_FORMAT_BC6H_UF16;
        case RHI::Format::BC6H_SF16:
            return DXGI_FORMAT_BC6H_SF16;
        case RHI::Format::BC7_UNORM:
            return DXGI_FORMAT_BC7_UNORM;
        case RHI::Format::BC7_UNORM_SRGB:
            return DXGI_FORMAT_BC7_UNORM_SRGB;
        case RHI::Format::AYUV:
            return DXGI_FORMAT_AYUV;
        case RHI::Format::Y410:
            return DXGI_FORMAT_Y410;
        case RHI::Format::Y416:
            return DXGI_FORMAT_Y416;
        case RHI::Format::NV12:
            return DXGI_FORMAT_NV12;
        case RHI::Format::P010:
            return DXGI_FORMAT_P010;
        case RHI::Format::P016:
            return DXGI_FORMAT_P016;
        case RHI::Format::YUY2:
            return DXGI_FORMAT_YUY2;
        case RHI::Format::Y210:
            return DXGI_FORMAT_Y210;
        case RHI::Format::Y216:
            return DXGI_FORMAT_Y216;
        case RHI::Format::NV11:
            return DXGI_FORMAT_NV11;
        case RHI::Format::AI44:
            return DXGI_FORMAT_AI44;
        case RHI::Format::IA44:
            return DXGI_FORMAT_IA44;
        case RHI::Format::P8:
            return DXGI_FORMAT_P8;
        case RHI::Format::A8P8:
            return DXGI_FORMAT_A8P8;
        case RHI::Format::B4G4R4A4_UNORM:
            return DXGI_FORMAT_B4G4R4A4_UNORM;
        case RHI::Format::P208:
            return DXGI_FORMAT_P208;
        case RHI::Format::V208:
            return DXGI_FORMAT_V208;
        case RHI::Format::V408:
            return DXGI_FORMAT_V408;

        default:
            ASSERT(!raiseAsserts, "unhandled conversion in ConvertFormat");
            return DXGI_FORMAT_UNKNOWN;
        }
    }

    uint32_t GetFormatPlaneCount(RHI::Format format)
    {
        switch (format)
        {
        case RHI::Format::D24_UNORM_S8_UINT:
        case RHI::Format::D32_FLOAT_S8X24_UINT:
        case RHI::Format::NV12:
        case RHI::Format::P010:
        case RHI::Format::P016:
        case RHI::Format::NV11:
        case RHI::Format::P208:
            return 2;
        case RHI::Format::V208:
        case RHI::Format::V408:
            return 3;
        default:
            return 1;
        }
    }

    D3D12_COMMAND_LIST_TYPE ConvertHardwareQueueClass(RHI::HardwareQueueClass type)
    {
        static const D3D12_COMMAND_LIST_TYPE Table[] =
        {
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            D3D12_COMMAND_LIST_TYPE_COMPUTE,
            D3D12_COMMAND_LIST_TYPE_COPY
        };

        return Table[static_cast<size_t>(type)];
    }

    D3D12_RESOURCE_FLAGS ConvertBufferBindFlags(RHI::BufferBindFlags bufferFlags)
    {
        // Used as nothing: the other flags are its reserved buffers'.
        if (CheckBitsAny(bufferFlags, RHI::BufferBindFlags::TileBacking))
        {
            return D3D12_RESOURCE_FLAG_NONE;
        }

        D3D12_RESOURCE_FLAGS resourceFlags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        if (CheckBitsAny(bufferFlags, RHI::BufferBindFlags::ShaderWrite | RHI::BufferBindFlags::RayTracingScratchBuffer))
        {
            resourceFlags = SetBits(resourceFlags, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        }
        if (CheckBitsAny(bufferFlags, RHI::BufferBindFlags::RayTracingAccelerationStructure))
        {
            resourceFlags = SetBits(resourceFlags,
                D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        }
        if (CheckBitsAny(bufferFlags, RHI::BufferBindFlags::ShaderRead | RHI::BufferBindFlags::RayTracingAccelerationStructure
                                    | RHI::BufferBindFlags::RayTracingBuildInput))
        {
            resourceFlags = ResetBits(resourceFlags, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        }
        return resourceFlags;
    }

    void ConvertBufferDescriptor(const RHI::BufferDescriptor& descriptor, D3D12_RESOURCE_DESC& resourceDesc)
    {
        resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        resourceDesc.Alignment = 0;
        resourceDesc.Width = AlignUp(descriptor.m_byteCount, Alignment::CommittedBuffer);
        resourceDesc.Height = 1;
        resourceDesc.DepthOrArraySize = 1;
        resourceDesc.MipLevels = 1;
        resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
        resourceDesc.SampleDesc = DXGI_SAMPLE_DESC{ 1, 0 };
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        resourceDesc.Flags = ConvertBufferBindFlags(descriptor.m_bindFlags);
    }

    D3D12_RESOURCE_DIMENSION ConvertImageDimension(RHI::ImageDimension dimension)
    {
        switch (dimension)
        {
        case RHI::ImageDimension::Image1D:
            return D3D12_RESOURCE_DIMENSION_TEXTURE1D;
        case RHI::ImageDimension::Image2D:
            return D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        case RHI::ImageDimension::Image3D:
            return D3D12_RESOURCE_DIMENSION_TEXTURE3D;

        default:
            ASSERT(false, "failed to convert image type");
            return D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        }
    }

    D3D12_RESOURCE_FLAGS ConvertImageBindFlags(RHI::ImageBindFlags imageFlags)
    {
        // Used as nothing: the other flags are its reserved images'.
        if (CheckBitsAny(imageFlags, RHI::ImageBindFlags::TileBacking))
        {
            return D3D12_RESOURCE_FLAG_NONE;
        }

        D3D12_RESOURCE_FLAGS resourceFlags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        if (CheckBitsAll(imageFlags, RHI::ImageBindFlags::ShaderWrite))
        {
            resourceFlags = SetBits(resourceFlags, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        }
        if (CheckBitsAll(imageFlags, RHI::ImageBindFlags::ShaderRead))
        {
            resourceFlags = ResetBits(resourceFlags, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        }
        if (CheckBitsAll(imageFlags, RHI::ImageBindFlags::Color))
        {
            resourceFlags = SetBits(resourceFlags, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        }
        if (CheckBitsAny(imageFlags, RHI::ImageBindFlags::DepthStencil))
        {
            resourceFlags = SetBits(resourceFlags, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        }
        else
        {
            resourceFlags = ResetBits(resourceFlags, D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        }
        return resourceFlags;
    }

    D3D12_DESCRIPTOR_RANGE_TYPE ConvertShaderInputBufferAccess(RHI::ShaderInputBufferAccess access)
    {
        static const D3D12_DESCRIPTOR_RANGE_TYPE Table[] =
        {
            D3D12_DESCRIPTOR_RANGE_TYPE_CBV,
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
            D3D12_DESCRIPTOR_RANGE_TYPE_UAV
        };

        return Table[static_cast<size_t>(access)];
    }

    D3D12_DESCRIPTOR_RANGE_TYPE ConvertShaderInputImageAccess(RHI::ShaderInputImageAccess access)
    {
        static const D3D12_DESCRIPTOR_RANGE_TYPE Table[] =
        {
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
            D3D12_DESCRIPTOR_RANGE_TYPE_UAV
        };

        return Table[static_cast<size_t>(access)];
    }

    D3D12_SRV_DIMENSION ConvertSRVDimension(RHI::ShaderInputImageType type)
    {
        switch (type)
        {
        case RHI::ShaderInputImageType::Image1D:
            return D3D12_SRV_DIMENSION_TEXTURE1D;
        case RHI::ShaderInputImageType::Image1DArray:
            return D3D12_SRV_DIMENSION_TEXTURE1DARRAY;
        case RHI::ShaderInputImageType::Image2D:
            return D3D12_SRV_DIMENSION_TEXTURE2D;
        case RHI::ShaderInputImageType::Image2DArray:
            return D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        case RHI::ShaderInputImageType::Image2DMultisample:
            return D3D12_SRV_DIMENSION_TEXTURE2DMS;
        case RHI::ShaderInputImageType::Image2DMultisampleArray:
            return D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY;
        case RHI::ShaderInputImageType::Image3D:
            return D3D12_SRV_DIMENSION_TEXTURE3D;
        case RHI::ShaderInputImageType::ImageCube:
            return D3D12_SRV_DIMENSION_TEXTURECUBE;
        case RHI::ShaderInputImageType::ImageCubeArray:
            return D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        case RHI::ShaderInputImageType::Unknown:
            return D3D12_SRV_DIMENSION_UNKNOWN;
        }

        ASSERT(false, "Unknown enum in ConvertSRVDimension");
        return D3D12_SRV_DIMENSION_UNKNOWN;
    }

    D3D12_UAV_DIMENSION ConvertUAVDimension(RHI::ShaderInputImageType type)
    {
        switch (type)
        {
        case RHI::ShaderInputImageType::Image1D:
            return D3D12_UAV_DIMENSION_TEXTURE1D;
        case RHI::ShaderInputImageType::Image1DArray:
            return D3D12_UAV_DIMENSION_TEXTURE1DARRAY;
        case RHI::ShaderInputImageType::Image2D:
            return D3D12_UAV_DIMENSION_TEXTURE2D;
        case RHI::ShaderInputImageType::Image2DArray:
            return D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        case RHI::ShaderInputImageType::Image3D:
            return D3D12_UAV_DIMENSION_TEXTURE3D;
        case RHI::ShaderInputImageType::Unknown:
            return D3D12_UAV_DIMENSION_UNKNOWN;
        }

        ASSERT(false, "Unknown enum in ConvertUAVDimension");
        return D3D12_UAV_DIMENSION_UNKNOWN;
    }

    D3D12_SAMPLE_POSITION ConvertSamplePosition(const RHI::SamplePosition& position)
    {
        static const uint8_t offset = RHI::Limits::Pipeline::MultiSampleCustomLocationGridSize / 2;
        return D3D12_SAMPLE_POSITION{ static_cast<INT8>(position.m_x - offset), static_cast<INT8>(position.m_y - offset) };
    }

    void ConvertImageDescriptor(const RHI::ImageDescriptor& descriptor, D3D12_RESOURCE_DESC& resourceDesc)
    {
        resourceDesc.Dimension = ConvertImageDimension(descriptor.m_dimension);
        resourceDesc.Alignment = 0;
        resourceDesc.Width = descriptor.m_size.m_width;
        resourceDesc.Height = descriptor.m_size.m_height;
        resourceDesc.DepthOrArraySize = static_cast<uint16_t>(resourceDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? descriptor.m_size.m_depth : descriptor.m_arraySize);
        resourceDesc.MipLevels = descriptor.m_mipLevels;
        resourceDesc.Format = GetBaseFormat(ConvertFormat(descriptor.m_format));
        resourceDesc.SampleDesc = DXGI_SAMPLE_DESC{ descriptor.m_multisampleState.m_samples, descriptor.m_multisampleState.m_quality };
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        resourceDesc.Flags = ConvertImageBindFlags(descriptor.m_bindFlags);
    }

    D3D12_RESOURCE_DESC1 ConvertResourceDesc1(const D3D12_RESOURCE_DESC& resourceDesc)
    {
        D3D12_RESOURCE_DESC1 desc1{};
        desc1.Dimension        = resourceDesc.Dimension;
        desc1.Alignment        = resourceDesc.Alignment;
        desc1.Width            = resourceDesc.Width;
        desc1.Height           = resourceDesc.Height;
        desc1.DepthOrArraySize = resourceDesc.DepthOrArraySize;
        desc1.MipLevels        = resourceDesc.MipLevels;
        desc1.Format           = resourceDesc.Format;
        desc1.SampleDesc       = resourceDesc.SampleDesc;
        desc1.Layout           = resourceDesc.Layout;
        desc1.Flags            = resourceDesc.Flags;
        return desc1;
    }

    DXGI_FORMAT ConvertImageViewFormat(const Image& image, const RHI::ImageViewDescriptor& imageViewDescriptor)
    {
        /**
         * The format of the image is pulled from the base image or the view depending
         * on if the user overrides it in the view. It is legal for a view to have an unknown
         * format, which just means we're falling back to the image format.
         */
        return imageViewDescriptor.m_overrideFormat != RHI::Format::Unknown ?
            ConvertFormat(imageViewDescriptor.m_overrideFormat) :
            ConvertFormat(image.GetDescriptor().m_format);
    }

    uint16_t ConvertImageAspectToPlaneSlice(RHI::ImageAspect aspect)
    {
        switch (aspect)
        {
        case RHI::ImageAspect::Color:
        case RHI::ImageAspect::Depth:
            return 0;
        case RHI::ImageAspect::Stencil:
            return 1;
        default:
            ASSERT(false, "Invalid image aspect {}", static_cast<uint32_t>(aspect));
            return 0;
        }
    }

    RHI::ImageAspectFlags ConvertPlaneSliceToImageAspectFlags(uint16_t planeSlice)
    {
        if (planeSlice == 0)
        {
            return RHI::ImageAspectFlags::Depth | RHI::ImageAspectFlags::Color;
        }
        else if (planeSlice == 1)
        {
            return RHI::ImageAspectFlags::Stencil;
        }
        return RHI::ImageAspectFlags::None;
    }

    D3D12_CLEAR_VALUE ConvertClearValue(RHI::Format format, RHI::ClearValue clearValue)
    {
        switch (clearValue.m_type)
        {
        case RHI::ClearValueType::DepthStencil:
            return CD3DX12_CLEAR_VALUE(ConvertFormat(format), clearValue.m_depthStencil.m_depth, clearValue.m_depthStencil.m_stencil);
        case RHI::ClearValueType::Vector4Float:
        {
            float color[] =
            {
                clearValue.m_vector4Float[0],
                clearValue.m_vector4Float[1],
                clearValue.m_vector4Float[2],
                clearValue.m_vector4Float[3]
            };
            return CD3DX12_CLEAR_VALUE(ConvertFormat(format), color);
        }
        case RHI::ClearValueType::Vector4Uint:
            ASSERT(false, "Can't convert unsigned type to DX12 clear value. Use float instead.");
            return CD3DX12_CLEAR_VALUE{};
        }
        return CD3DX12_CLEAR_VALUE{};
    }

    D3D12_HEAP_TYPE ConvertHeapType(RHI::HeapMemoryLevel heapMemoryLevel, RHI::HostMemoryAccess hostMemoryAccess)
    {
        switch (heapMemoryLevel)
        {
        case RHI::HeapMemoryLevel::Host:
            switch (hostMemoryAccess)
            {
            case RHI::HostMemoryAccess::Write:
                return D3D12_HEAP_TYPE_UPLOAD;
            case RHI::HostMemoryAccess::Read:
                return D3D12_HEAP_TYPE_READBACK;
            };
        case RHI::HeapMemoryLevel::Device:
            return D3D12_HEAP_TYPE_DEFAULT;
        }
        ASSERT(false, "Invalid Heap Type");
        return D3D12_HEAP_TYPE_CUSTOM;
    }

    namespace
    {
        using RHI::AccessFlags;

        constexpr AccessFlags k_bufferOnlyAccess =
            AccessFlags::IndirectRead | AccessFlags::VertexIndexInput |
            AccessFlags::ConstantBufferRead | AccessFlags::PredicationRead |
            AccessFlags::AccelStructRead | AccessFlags::AccelStructWrite | AccessFlags::AccelStructBuildInputRead |
            AccessFlags::AccelStructScratch | AccessFlags::BufferFillWrite;

        constexpr AccessFlags k_imageOnlyAccess =
            AccessFlags::DepthStencilRead | AccessFlags::ColorAttachmentRead |
            AccessFlags::ResolveRead | AccessFlags::ShadingRateRead |
            AccessFlags::InputAttachmentRead | AccessFlags::ColorAttachmentWrite |
            AccessFlags::DepthStencilWrite | AccessFlags::ResolveWrite |
            AccessFlags::Present;

        constexpr AccessFlags k_graphicsOnlyAccess =
            AccessFlags::VertexIndexInput | AccessFlags::ConstantBufferRead |
            AccessFlags::DepthStencilRead | AccessFlags::ColorAttachmentRead |
            AccessFlags::ShadingRateRead | AccessFlags::ResolveRead |
            AccessFlags::InputAttachmentRead | AccessFlags::ColorAttachmentWrite |
            AccessFlags::DepthStencilWrite | AccessFlags::ResolveWrite |
            AccessFlags::Present;

        constexpr AccessFlags k_shaderRead = AccessFlags::ShaderSampledRead | AccessFlags::InputAttachmentRead;

        constexpr D3D12_BARRIER_SYNC k_graphicsOnlySync =
            D3D12_BARRIER_SYNC_DRAW | D3D12_BARRIER_SYNC_INDEX_INPUT | D3D12_BARRIER_SYNC_VERTEX_SHADING |
            D3D12_BARRIER_SYNC_PIXEL_SHADING | D3D12_BARRIER_SYNC_DEPTH_STENCIL |
            D3D12_BARRIER_SYNC_RENDER_TARGET | D3D12_BARRIER_SYNC_RESOLVE;

        D3D12_BARRIER_ACCESS ConvertBarrierAccess(AccessFlags access)
        {
            auto has = [access](AccessFlags bits) { return CheckBitsAny(access, bits); };

            D3D12_BARRIER_ACCESS a = D3D12_BARRIER_ACCESS_COMMON;
            if (has(AccessFlags::IndirectRead))       { a |= D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT; }
            if (has(AccessFlags::VertexIndexInput))   { a |= D3D12_BARRIER_ACCESS_VERTEX_BUFFER | D3D12_BARRIER_ACCESS_INDEX_BUFFER; }
            if (has(AccessFlags::ConstantBufferRead)) { a |= D3D12_BARRIER_ACCESS_CONSTANT_BUFFER; }
            if (has(k_shaderRead | AccessFlags::AccelStructBuildInputRead)) { a |= D3D12_BARRIER_ACCESS_SHADER_RESOURCE; }
            if (has(AccessFlags::ShaderStorageRead | AccessFlags::ShaderStorageWrite | AccessFlags::AccelStructScratch
                    | AccessFlags::BufferFillWrite)) { a |= D3D12_BARRIER_ACCESS_UNORDERED_ACCESS; }
            if (has(AccessFlags::DepthStencilRead))   { a |= D3D12_BARRIER_ACCESS_DEPTH_STENCIL_READ; }
            if (has(AccessFlags::DepthStencilWrite))  { a |= D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE; }
            if (has(AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite)) { a |= D3D12_BARRIER_ACCESS_RENDER_TARGET; }
            if (has(AccessFlags::TransferRead))       { a |= D3D12_BARRIER_ACCESS_COPY_SOURCE; }
            if (has(AccessFlags::TransferWrite))      { a |= D3D12_BARRIER_ACCESS_COPY_DEST; }
            if (has(AccessFlags::ResolveRead))        { a |= D3D12_BARRIER_ACCESS_RESOLVE_SOURCE; }
            if (has(AccessFlags::ResolveWrite))       { a |= D3D12_BARRIER_ACCESS_RESOLVE_DEST; }
            if (has(AccessFlags::PredicationRead))    { a |= D3D12_BARRIER_ACCESS_PREDICATION; }
            if (has(AccessFlags::ShadingRateRead))    { a |= D3D12_BARRIER_ACCESS_SHADING_RATE_SOURCE; }
            if (has(AccessFlags::AccelStructRead))    { a |= D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ; }
            if (has(AccessFlags::AccelStructWrite))   { a |= D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE; }

            // ACCESS_COMMON (0) means "whatever the layout allows"; None, Present and Undefined
            // access nothing.
            return a == D3D12_BARRIER_ACCESS_COMMON ? D3D12_BARRIER_ACCESS_NO_ACCESS : a;
        }
    }

    D3D12_BARRIER_ACCESS ConvertBufferBarrierAccess(RHI::AccessFlags access)
    {
        ASSERT(!CheckBitsAny(access, AccessFlags::Undefined),
            "[RHI DX12] ConvertBufferBarrierAccess - Undefined goes through a global barrier.");
        ASSERT(!CheckBitsAny(access, k_imageOnlyAccess),
            "[RHI DX12] ConvertBufferBarrierAccess - image-only access bits 0x{:x} on a buffer.",
            static_cast<uint32_t>(access & k_imageOnlyAccess));
        return ConvertBarrierAccess(access);
    }

    D3D12_BARRIER_ACCESS ConvertImageBarrierAccess(RHI::AccessFlags access)
    {
        // UNDEFINED as LayoutBefore takes NO_ACCESS; the previous occupant's accesses may be
        // any resource type's.
        if (CheckBitsAny(access, AccessFlags::Undefined))
        {
            return D3D12_BARRIER_ACCESS_NO_ACCESS;
        }
        ASSERT(!CheckBitsAny(access, k_bufferOnlyAccess),
            "[RHI DX12] ConvertImageBarrierAccess - buffer-only access bits 0x{:x} on an image.",
            static_cast<uint32_t>(access & k_bufferOnlyAccess));
        return ConvertBarrierAccess(access);
    }

    D3D12_BARRIER_ACCESS ConvertGlobalBarrierAccess(RHI::AccessFlags access)
    {
        return ConvertBarrierAccess(access);
    }

    D3D12_BARRIER_SYNC ConvertBarrierSync(
        RHI::AttachmentStage stage, RHI::AccessFlags access, RHI::HardwareQueueClass queue)
    {
        using RHI::AttachmentStage;

        if (queue != RHI::HardwareQueueClass::Graphics)
        {
            ASSERT(!CheckBitsAny(access, k_graphicsOnlyAccess),
                "[RHI DX12] ConvertBarrierSync - graphics-only access bits 0x{:x} on queue {}.",
                static_cast<uint32_t>(access & k_graphicsOnlyAccess),
                static_cast<uint32_t>(queue));
        }

        if (CheckBitsAll(stage, AttachmentStage::Any))
        {
            return D3D12_BARRIER_SYNC_ALL;
        }

        auto stageHas = [stage](AttachmentStage bits) { return CheckBitsAny(stage, bits); };

        D3D12_BARRIER_SYNC s = D3D12_BARRIER_SYNC_NONE;
        if (stageHas(AttachmentStage::VertexShader))     { s |= D3D12_BARRIER_SYNC_VERTEX_SHADING; }
        if (stageHas(AttachmentStage::FragmentShader | AttachmentStage::ShadingRate)) { s |= D3D12_BARRIER_SYNC_PIXEL_SHADING; }
        if (stageHas(AttachmentStage::ComputeShader))    { s |= D3D12_BARRIER_SYNC_COMPUTE_SHADING; }
        if (stageHas(AttachmentStage::RayTracingShader)) { s |= D3D12_BARRIER_SYNC_RAYTRACING; }
        if (stageHas(AttachmentStage::EarlyFragmentTest | AttachmentStage::LateFragmentTest)) { s |= D3D12_BARRIER_SYNC_DEPTH_STENCIL; }
        if (stageHas(AttachmentStage::Copy))             { s |= D3D12_BARRIER_SYNC_COPY; }
        if (stageHas(AttachmentStage::Predication))      { s |= D3D12_BARRIER_SYNC_PREDICATION; }
        if (stageHas(AttachmentStage::DrawIndirect))     { s |= D3D12_BARRIER_SYNC_EXECUTE_INDIRECT; }
        if (stageHas(AttachmentStage::VertexInput))      { s |= D3D12_BARRIER_SYNC_INDEX_INPUT | D3D12_BARRIER_SYNC_VERTEX_SHADING; }
        if (stageHas(AttachmentStage::AccelerationStructureBuild)) { s |= D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE; }
        if (stageHas(AttachmentStage::BufferFill))       { s |= D3D12_BARRIER_SYNC_CLEAR_UNORDERED_ACCESS_VIEW; }

        // Vulkan resolves inside COLOR_ATTACHMENT_OUTPUT; D3D12 resolve is its own sync scope,
        // and every sync bit must suit the access.
        const bool resolves = CheckBitsAny(access, AccessFlags::ResolveRead | AccessFlags::ResolveWrite);
        if (resolves)
        {
            s |= D3D12_BARRIER_SYNC_RESOLVE;
        }
        if (stageHas(AttachmentStage::ColorAttachmentOutput)
            && (!resolves || CheckBitsAny(access, AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite)))
        {
            s |= D3D12_BARRIER_SYNC_RENDER_TARGET;
        }

        ASSERT(queue != RHI::HardwareQueueClass::Compute || !CheckBitsAny(s, k_graphicsOnlySync),
            "[RHI DX12] ConvertBarrierSync - graphics stages 0x{:x} on the compute queue.",
            static_cast<uint32_t>(stage));
        ASSERT(queue != RHI::HardwareQueueClass::Copy || (s & ~D3D12_BARRIER_SYNC_COPY) == D3D12_BARRIER_SYNC_NONE,
            "[RHI DX12] ConvertBarrierSync - non-copy stages 0x{:x} on the copy queue.",
            static_cast<uint32_t>(stage));

        if (CheckBitsAny(access, AccessFlags::AccelStructRead)
            && stageHas(AttachmentStage::VertexShader | AttachmentStage::FragmentShader))
        {
            // AS reads cannot pair with the individual vertex/pixel shading sync bits.
            s &= ~(D3D12_BARRIER_SYNC_VERTEX_SHADING | D3D12_BARRIER_SYNC_PIXEL_SHADING);
            s |= D3D12_BARRIER_SYNC_ALL_SHADING;
        }

        // NO_ACCESS must pair with SYNC_NONE (bar a discard's UNDEFINED texture layout), and
        // an access needs a stage: a side without access has no stage and the reverse.
        const bool accesses = CheckBitsAny(access, AccessFlags::ReadMask | AccessFlags::WriteMask);
        ASSERT(accesses == (s != D3D12_BARRIER_SYNC_NONE),
            "[RHI DX12] ConvertBarrierSync - access 0x{:x} with stage 0x{:x}.",
            static_cast<uint32_t>(access), static_cast<uint32_t>(stage));
        return s;
    }

    namespace
    {
        D3D12_GPU_VIRTUAL_ADDRESS GetBuildInputAddress(const RHI::Buffer* buffer, uint64_t offset)
        {
            if (buffer == nullptr)
            {
                return 0;
            }
            return static_cast<const Buffer*>(buffer)->GetMemoryView().GetGpuAddress() + offset;
        }

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS ConvertAccelerationStructureBuildFlags(
            RHI::AccelerationStructureBuildFlags flags)
        {
            using RHI::AccelerationStructureBuildFlags;

            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS result = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
            if (CheckBitsAny(flags, AccelerationStructureBuildFlags::PreferFastTrace))
            {
                result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            }
            if (CheckBitsAny(flags, AccelerationStructureBuildFlags::PreferFastBuild))
            {
                result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
            }
            if (CheckBitsAny(flags, AccelerationStructureBuildFlags::AllowUpdate))
            {
                result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
            }
            if (CheckBitsAny(flags, AccelerationStructureBuildFlags::AllowCompaction))
            {
                result |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
            }
            return result;
        }

        DXGI_FORMAT ConvertIndexFormat(RHI::IndexFormat format)
        {
            switch (format)
            {
            case RHI::IndexFormat::UINT16:
                return DXGI_FORMAT_R16_UINT;
            case RHI::IndexFormat::UINT32:
                return DXGI_FORMAT_R32_UINT;
            default:
                return DXGI_FORMAT_UNKNOWN;
            }
        }
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS ConvertAccelerationStructureBuildInputs(
        const RHI::AccelerationStructureBuildInputs& inputs, RayTracingGeometryDescs& geometryDescs)
    {
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS result{};
        result.Flags       = ConvertAccelerationStructureBuildFlags(inputs.m_flags);
        result.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

        if (inputs.m_type == RHI::AccelerationStructureType::TopLevel)
        {
            result.Type          = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
            result.NumDescs      = inputs.m_instanceCount;
            result.InstanceDescs = GetBuildInputAddress(inputs.m_instanceBuffer, inputs.m_instanceOffset);
            return result;
        }

        geometryDescs.clear();
        for (const RHI::RayTracingGeometry& geometry : inputs.m_geometries)
        {
            D3D12_RAYTRACING_GEOMETRY_DESC& desc = geometryDescs.push_back();
            desc = {};
            desc.Type  = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            desc.Flags = geometry.m_opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;

            D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles = desc.Triangles;
            triangles.Transform3x4               = 0;
            triangles.IndexFormat                = ConvertIndexFormat(geometry.m_indexFormat);
            triangles.VertexFormat               = ConvertFormat(geometry.m_vertexFormat);
            triangles.IndexCount                 = geometry.m_indexCount;
            triangles.VertexCount                = geometry.m_vertexCount;
            triangles.IndexBuffer                = GetBuildInputAddress(geometry.m_indexBuffer, geometry.m_indexOffset);
            triangles.VertexBuffer.StartAddress  = GetBuildInputAddress(geometry.m_vertexBuffer, geometry.m_vertexOffset);
            triangles.VertexBuffer.StrideInBytes = geometry.m_vertexStride;
        }

        result.Type           = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        result.NumDescs       = static_cast<UINT>(geometryDescs.size());
        result.pGeometryDescs = geometryDescs.data();
        return result;
    }

    D3D12_BARRIER_LAYOUT ConvertBarrierLayout(
        RHI::AccessFlags access, RHI::HardwareQueueClass queue, RHI::HardwareQueueClassMask sharedQueueMask)
    {
        // Copy queues support textures only in COMMON.
        if (queue == RHI::HardwareQueueClass::Copy)
        {
            return D3D12_BARRIER_LAYOUT_COMMON;
        }
        if (CheckBitsAny(access, AccessFlags::Undefined))
        {
            return D3D12_BARRIER_LAYOUT_UNDEFINED;
        }
        ASSERT(!CheckBitsAny(access, k_bufferOnlyAccess),
            "[RHI DX12] ConvertBarrierLayout - buffer-only access bits 0x{:x} on an image.",
            static_cast<uint32_t>(access & k_bufferOnlyAccess));
        // Nothing accesses it: idle with its contents kept, or new and holding none yet.
        if (access == AccessFlags::None || access == AccessFlags::Initial)
        {
            return D3D12_BARRIER_LAYOUT_COMMON;
        }
        if (access == AccessFlags::Present)
        {
            return D3D12_BARRIER_LAYOUT_PRESENT;
        }

        // A layout follows from the state alone, whichever queue records the barrier into or out
        // of it: an image both queues use takes the version both accept; the Copy bit has no say.
        const bool shared = CheckBitsAll(sharedQueueMask, RHI::HardwareQueueClassMask::Graphics | RHI::HardwareQueueClassMask::Compute);
        const bool direct = (queue == RHI::HardwareQueueClass::Graphics);
        auto perQueue = [shared, direct](
            D3D12_BARRIER_LAYOUT sharedLayout, D3D12_BARRIER_LAYOUT directLayout, D3D12_BARRIER_LAYOUT computeLayout)
        {
            if (shared)
            {
                return sharedLayout;
            }
            return direct ? directLayout : computeLayout;
        };
        auto has = [access](AccessFlags bits) { return CheckBitsAny(access, bits); };

        D3D12_BARRIER_LAYOUT layout;
        AccessFlags allowed;
        if (has(AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite))
        {
            layout = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            allowed = AccessFlags::ColorAttachmentRead | AccessFlags::ColorAttachmentWrite;
        }
        else if (has(AccessFlags::DepthStencilWrite))
        {
            layout = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE;
            allowed = AccessFlags::DepthStencilRead | AccessFlags::DepthStencilWrite;
        }
        else if (has(AccessFlags::ShaderStorageRead | AccessFlags::ShaderStorageWrite))
        {
            layout = perQueue(D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_UNORDERED_ACCESS, D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_UNORDERED_ACCESS);
            allowed = AccessFlags::ShaderStorageRead | AccessFlags::ShaderStorageWrite;
        }
        else if (has(AccessFlags::TransferWrite))
        {
            layout = perQueue(D3D12_BARRIER_LAYOUT_COPY_DEST, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_COPY_DEST, D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_COPY_DEST);
            allowed = AccessFlags::TransferWrite;
        }
        else if (has(AccessFlags::ResolveWrite))
        {
            layout = D3D12_BARRIER_LAYOUT_RESOLVE_DEST;
            allowed = AccessFlags::ResolveWrite;
        }
        else
        {
            // DEPTH_STENCIL_READ admits no shader read: a depth test that is also sampled is a
            // combined read. GENERIC_READ covers SHADER_RESOURCE and COPY_SOURCE only; a
            // combination including a direct-only read (depth, resolve source, shading-rate
            // source) needs DIRECT_QUEUE_GENERIC_READ, which adds those on a direct queue.
            // That holds even for an image shared with Compute: a queue handoff goes through
            // COMMON (See CommandList::QueueRelease / QueueAcquire), never through this layout.
            allowed = AccessFlags::DepthStencilRead | k_shaderRead | AccessFlags::TransferRead
                | AccessFlags::ResolveRead | AccessFlags::ShadingRateRead;
            const uint32_t readKinds = static_cast<uint32_t>(has(AccessFlags::DepthStencilRead)) + has(k_shaderRead)
                + has(AccessFlags::TransferRead) + has(AccessFlags::ResolveRead) + has(AccessFlags::ShadingRateRead);
            if (readKinds > 1)
            {
                const bool directOnlyRead = has(AccessFlags::DepthStencilRead | AccessFlags::ResolveRead
                    | AccessFlags::ShadingRateRead);
                if (directOnlyRead)
                {
                    layout = D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ;
                }
                else
                {
                    layout = perQueue(D3D12_BARRIER_LAYOUT_GENERIC_READ, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ, D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_GENERIC_READ);
                }
            }
            else if (has(AccessFlags::DepthStencilRead))
            {
                layout = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_READ;
            }
            else if (has(k_shaderRead))
            {
                layout = perQueue(D3D12_BARRIER_LAYOUT_SHADER_RESOURCE, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_SHADER_RESOURCE, D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_SHADER_RESOURCE);
            }
            else if (has(AccessFlags::TransferRead))
            {
                layout = perQueue(D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_COPY_SOURCE, D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_COPY_SOURCE);
            }
            else if (has(AccessFlags::ResolveRead))
            {
                layout = D3D12_BARRIER_LAYOUT_RESOLVE_SOURCE;
            }
            else
            {
                layout = D3D12_BARRIER_LAYOUT_SHADING_RATE_SOURCE;
            }
        }

        ASSERT((access & ~allowed) == AccessFlags::None,
            "[RHI DX12] ConvertBarrierLayout - access 0x{:x} has no single layout.",
            static_cast<uint32_t>(access));
        return layout;
    }

    void ConvertBufferView(
        const Buffer& buffer,
        const RHI::BufferViewDescriptor& bufferViewDescriptor,
        D3D12_SHADER_RESOURCE_VIEW_DESC& shaderResourceView)
    {
        const uint32_t elementOffsetBase = static_cast<uint32_t>(buffer.GetMemoryView().GetOffset()) / bufferViewDescriptor.m_elementSize;
        const uint32_t elementOffset = elementOffsetBase + bufferViewDescriptor.m_elementOffset;

        if (elementOffsetBase * bufferViewDescriptor.m_elementSize != buffer.GetMemoryView().GetOffset())
        {
            LOG_ERROR("[RHI DX12] ConvertBufferView - SRV: buffer wasn't aligned with element size; buffer should be created"
                " with proper alignment");
        }

        shaderResourceView = {};
        shaderResourceView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

        shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        shaderResourceView.Format = ConvertFormat(bufferViewDescriptor.m_elementFormat);
        shaderResourceView.Buffer.FirstElement = elementOffset;
        shaderResourceView.Buffer.NumElements = bufferViewDescriptor.m_elementCount;

        if (bufferViewDescriptor.m_elementFormat == RHI::Format::R32_UINT)
        {
            shaderResourceView.Format = DXGI_FORMAT_R32_TYPELESS;
            shaderResourceView.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        }
        else if (shaderResourceView.Format == DXGI_FORMAT_UNKNOWN)
        {
            shaderResourceView.Buffer.StructureByteStride = bufferViewDescriptor.m_elementSize;
        }
    }

    void ConvertBufferView(
        const Buffer& buffer,
        const RHI::BufferViewDescriptor& bufferViewDescriptor,
        D3D12_UNORDERED_ACCESS_VIEW_DESC& unorderedAccessView)
    {
        const uint32_t elementOffsetBase = static_cast<uint32_t>(buffer.GetMemoryView().GetOffset()) / bufferViewDescriptor.m_elementSize;
        const uint32_t elementOffset = elementOffsetBase + bufferViewDescriptor.m_elementOffset;

        if (elementOffsetBase * bufferViewDescriptor.m_elementSize != buffer.GetMemoryView().GetOffset())
        {
            LOG_ERROR("[RHI DX12] ConvertBufferView - UAV: buffer wasn't aligned with element size; buffer should be created"
                " with proper alignment");
        }
        unorderedAccessView = {};
        unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        unorderedAccessView.Format = ConvertFormat(bufferViewDescriptor.m_elementFormat);
        unorderedAccessView.Buffer.FirstElement = elementOffset;
        unorderedAccessView.Buffer.NumElements = bufferViewDescriptor.m_elementCount;

        if (bufferViewDescriptor.m_elementFormat == RHI::Format::R32_UINT)
        {
            unorderedAccessView.Format = DXGI_FORMAT_R32_TYPELESS;
            unorderedAccessView.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
        }
        else if (unorderedAccessView.Format == DXGI_FORMAT_UNKNOWN)
        {
            unorderedAccessView.Buffer.StructureByteStride = bufferViewDescriptor.m_elementSize;
        }
    }

    void ConvertBufferView(
        const Buffer& buffer,
        const RHI::BufferViewDescriptor& bufferViewDescriptor,
        D3D12_CONSTANT_BUFFER_VIEW_DESC& constantBufferView)
    {
        ASSERT(IsAligned(buffer.GetMemoryView().GetGpuAddress(), Alignment::Constant),
            "Constant Buffer memory is not aligned.");

        const uint32_t bufferOffset = bufferViewDescriptor.m_elementOffset * bufferViewDescriptor.m_elementSize;
        if (!IsAligned(bufferOffset, Alignment::Constant))
        {
            LOG_ERROR("[RHI DX12] Buffer View offset is not aligned to {} bytes, the view won't have the appropiate alignment for Constant Buffer reads.", static_cast<uint32_t>(Alignment::Constant));
        }
        // In DX12 Constant data reads must be a multiple of 256 bytes.
        // It's not a problem if the actual buffer size is smaller since the heap (where the buffer resides) must be multiples of 64KB.
        // This means the buffer view will never go out of heap memory, it might read pass the Constant Buffer size, but it will never be used.
        const uint32_t bufferSize = AlignUp(bufferViewDescriptor.m_elementCount * bufferViewDescriptor.m_elementSize, static_cast<uint32_t>(Alignment::Constant));

        constantBufferView.BufferLocation = buffer.GetMemoryView().GetGpuAddress() + bufferOffset;
        constantBufferView.SizeInBytes = bufferSize;
    }

    void ConvertImageView(
        const Image& image,
        const RHI::ImageViewDescriptor& imageViewDescriptor,
        D3D12_SHADER_RESOURCE_VIEW_DESC& shaderResourceView)
    {
        const RHI::ImageDescriptor& imageDescriptor = image.GetDescriptor();

        shaderResourceView = {};
        shaderResourceView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shaderResourceView.Format = GetSRVFormat(ConvertImageViewFormat(image, imageViewDescriptor));

        const bool bIsArray = imageDescriptor.m_arraySize > 1 || imageViewDescriptor.m_isArray;;
        const bool bIsMsaa = imageDescriptor.m_multisampleState.m_samples > 1;
        const bool bIsCubemap = imageViewDescriptor.m_isCubemap != 0;

        const uint32_t ArraySize = RHI::GetArraySliceCount(imageDescriptor, imageViewDescriptor);

        ASSERT(imageViewDescriptor.m_mipSliceMax < imageDescriptor.m_mipLevels,
            "ImageViewDescriptor specifies a mipSliceMax of [{}], which must be strictly smaller than the mip level count [{}].",
            imageViewDescriptor.m_mipSliceMax, imageDescriptor.m_mipLevels);

        uint32_t mipLevelCount = (imageViewDescriptor.m_mipSliceMax - imageViewDescriptor.m_mipSliceMin) + 1;

        switch (imageDescriptor.m_dimension)
        {
        case RHI::ImageDimension::Image1D:
            if (bIsArray)
            {
                shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1DARRAY;
                shaderResourceView.Texture1DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                shaderResourceView.Texture1DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                shaderResourceView.Texture1DArray.MipLevels = mipLevelCount;
                shaderResourceView.Texture1DArray.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
            }
            else
            {
                shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
                shaderResourceView.Texture1D.MipLevels = mipLevelCount;
                shaderResourceView.Texture1D.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
            }
            break;
        case RHI::ImageDimension::Image2D:
            if (bIsArray)
            {
                if (bIsMsaa)
                {
                    shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY;
                    shaderResourceView.Texture2DMSArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    shaderResourceView.Texture2DMSArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                }
                else if (bIsCubemap)
                {
                    uint32_t cubeSliceCount = (ArraySize / 6);
                    if (cubeSliceCount > 1)
                    {
                        shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
                        shaderResourceView.TextureCubeArray.First2DArrayFace = imageViewDescriptor.m_arraySliceMin;
                        shaderResourceView.TextureCubeArray.MipLevels = mipLevelCount;
                        shaderResourceView.TextureCubeArray.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
                        shaderResourceView.TextureCubeArray.NumCubes = cubeSliceCount;
                    }
                    else
                    {
                        shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                        shaderResourceView.TextureCube.MipLevels = mipLevelCount;
                        shaderResourceView.TextureCube.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
                    }
                }
                else
                {
                    shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                    shaderResourceView.Texture2DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    shaderResourceView.Texture2DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                    shaderResourceView.Texture2DArray.MipLevels = mipLevelCount;
                    shaderResourceView.Texture2DArray.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
                }
            }
            else
            {
                if (bIsMsaa)
                {
                    shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
                }
                else
                {
                    shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    shaderResourceView.Texture2D.MipLevels = mipLevelCount;
                    shaderResourceView.Texture2D.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
                }
            }
            break;
        case RHI::ImageDimension::Image3D:
            shaderResourceView.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            shaderResourceView.Texture3D.MipLevels = mipLevelCount;
            shaderResourceView.Texture3D.MostDetailedMip = imageViewDescriptor.m_mipSliceMin;
            break;
        default:
            ASSERT(false, "Image dimension error {}", static_cast<uint32_t>(imageDescriptor.m_dimension));
        }
    }
    
    void ConvertImageView(
        const Image& image,
        const RHI::ImageViewDescriptor& imageViewDescriptor,
        D3D12_UNORDERED_ACCESS_VIEW_DESC& unorderedAccessView)
    {
        const RHI::ImageDescriptor& imageDescriptor = image.GetDescriptor();

        unorderedAccessView = {};
        unorderedAccessView.Format = GetUAVFormat(ConvertImageViewFormat(image, imageViewDescriptor));

        const bool bIsArray = imageDescriptor.m_arraySize > 1 || imageViewDescriptor.m_isArray;;
        const uint32_t ArraySize = RHI::GetArraySliceCount(imageDescriptor, imageViewDescriptor);

        switch (imageDescriptor.m_dimension)
        {
        case RHI::ImageDimension::Image1D:
            if (bIsArray)
            {
                unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE1DARRAY;
                unorderedAccessView.Texture1DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                unorderedAccessView.Texture1DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                unorderedAccessView.Texture1DArray.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            else
            {
                unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE1D;
                unorderedAccessView.Texture1D.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            break;
        case RHI::ImageDimension::Image2D:
            if (bIsArray)
            {
                unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
                unorderedAccessView.Texture2DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                unorderedAccessView.Texture2DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                unorderedAccessView.Texture2DArray.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            else
            {
                unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                unorderedAccessView.Texture2D.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            break;
        case RHI::ImageDimension::Image3D:
            unorderedAccessView.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            unorderedAccessView.Texture3D.MipSlice = imageViewDescriptor.m_mipSliceMin;
            unorderedAccessView.Texture3D.FirstWSlice = imageViewDescriptor.m_depthSliceMin;

            if (imageViewDescriptor.m_depthSliceMax == RHI::ImageViewDescriptor::HighestSliceIndex)
            {
                unorderedAccessView.Texture3D.WSize = eastl::numeric_limits<UINT>::max();
            }
            else
            {
                unorderedAccessView.Texture3D.WSize = (imageViewDescriptor.m_depthSliceMax - imageViewDescriptor.m_depthSliceMin) + 1;
            }
            break;
        default:
            ASSERT(false, "Image dimension error {}", static_cast<uint32_t>(imageDescriptor.m_dimension));
        }
    }

    void ConvertImageView(
        const Image& image,
        const RHI::ImageViewDescriptor& imageViewDescriptor,
        D3D12_RENDER_TARGET_VIEW_DESC& renderTargetView)
    {
        const RHI::ImageDescriptor& imageDescriptor = image.GetDescriptor();

        renderTargetView = {};
        renderTargetView.Format = ConvertImageViewFormat(image, imageViewDescriptor);

        const bool bIsArray = imageDescriptor.m_arraySize > 1 || imageViewDescriptor.m_isArray;
        const bool bIsMsaa = imageDescriptor.m_multisampleState.m_samples > 1;

        const uint32_t ArraySize = RHI::GetArraySliceCount(imageDescriptor, imageViewDescriptor);

        switch (imageDescriptor.m_dimension)
        {
        case RHI::ImageDimension::Image1D:
            if (bIsArray)
            {
                renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1DARRAY;
                renderTargetView.Texture1DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                renderTargetView.Texture1DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                renderTargetView.Texture1DArray.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            else
            {
                renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1D;
                renderTargetView.Texture1D.MipSlice = imageViewDescriptor.m_mipSliceMin;
            }
            break;
        case RHI::ImageDimension::Image2D:
            if (bIsArray)
            {
                if (bIsMsaa)
                {
                    renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY;
                    renderTargetView.Texture2DMSArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    renderTargetView.Texture2DMSArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                }
                else
                {
                    renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                    renderTargetView.Texture2DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    renderTargetView.Texture2DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                    renderTargetView.Texture2DArray.MipSlice = imageViewDescriptor.m_mipSliceMin;
                }
            }
            else
            {
                if (bIsMsaa)
                {
                    renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
                }
                else
                {
                    renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                    renderTargetView.Texture2D.MipSlice = imageViewDescriptor.m_mipSliceMin;
                }
            }
            break;
        case RHI::ImageDimension::Image3D:
            renderTargetView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
            renderTargetView.Texture3D.MipSlice = imageViewDescriptor.m_mipSliceMin;
            renderTargetView.Texture3D.FirstWSlice = imageViewDescriptor.m_depthSliceMin;

            if (imageViewDescriptor.m_depthSliceMax == RHI::ImageViewDescriptor::HighestSliceIndex)
            {
                renderTargetView.Texture3D.WSize = eastl::numeric_limits<UINT>::max();
            }
            else
            {
                renderTargetView.Texture3D.WSize = (imageViewDescriptor.m_depthSliceMax - imageViewDescriptor.m_depthSliceMin) + 1;
            }
            break;
        default:
            ASSERT(false, "Image dimension error {}", static_cast<uint32_t>(imageDescriptor.m_dimension));
        }
    }

    void ConvertImageView(
        const Image& image,
        const RHI::ImageViewDescriptor& imageViewDescriptor,
        D3D12_DEPTH_STENCIL_VIEW_DESC& depthStencilView)
    {
        const RHI::ImageDescriptor& imageDescriptor = image.GetDescriptor();

        depthStencilView = {};
        depthStencilView.Format = GetDSVFormat(ConvertImageViewFormat(image, imageViewDescriptor));

        const bool bIsArray = imageDescriptor.m_arraySize > 1 || imageViewDescriptor.m_isArray;;
        const bool bIsMsaa = imageDescriptor.m_multisampleState.m_samples > 1;

        const uint32_t ArraySize = RHI::GetArraySliceCount(imageDescriptor, imageViewDescriptor);

        switch (imageDescriptor.m_dimension)
        {
        case RHI::ImageDimension::Image2D:
            if (bIsArray)
            {
                if (bIsMsaa)
                {
                    depthStencilView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMSARRAY;
                    depthStencilView.Texture2DMSArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    depthStencilView.Texture2DMSArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                }
                else
                {
                    depthStencilView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                    depthStencilView.Texture2DArray.ArraySize = static_cast<uint16_t>(ArraySize);
                    depthStencilView.Texture2DArray.FirstArraySlice = imageViewDescriptor.m_arraySliceMin;
                    depthStencilView.Texture2DArray.MipSlice = imageViewDescriptor.m_mipSliceMin;
                }
            }
            else
            {
                if (bIsMsaa)
                {
                    depthStencilView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
                }
                else
                {
                    depthStencilView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                    depthStencilView.Texture2D.MipSlice = imageViewDescriptor.m_mipSliceMin;
                }
            }
            break;

        default:
            ASSERT(false, "unsupported");
        }
    }

    D3D12_FILTER_REDUCTION_TYPE ConvertReductionType(RHI::ReductionType reductionType)
    {
        switch (reductionType)
        {
        case RHI::ReductionType::Filter:
            return D3D12_FILTER_REDUCTION_TYPE_STANDARD;
        case RHI::ReductionType::Comparison:
            return D3D12_FILTER_REDUCTION_TYPE_COMPARISON;
        case RHI::ReductionType::Minimum:
            return D3D12_FILTER_REDUCTION_TYPE_MINIMUM;
        case RHI::ReductionType::Maximum:
            return D3D12_FILTER_REDUCTION_TYPE_MAXIMUM;
        }

        ASSERT(false, "bad conversion in ConvertReductionType");
        return D3D12_FILTER_REDUCTION_TYPE_STANDARD;
    }

    D3D12_FILTER_TYPE ConvertFilterMode(RHI::FilterMode mode)
    {
        switch (mode)
        {
        case RHI::FilterMode::Point:
            return D3D12_FILTER_TYPE_POINT;
        case RHI::FilterMode::Linear:
            return D3D12_FILTER_TYPE_LINEAR;
        }

        ASSERT(false, "bad conversion in ConvertFilterMode");
        return D3D12_FILTER_TYPE_POINT;
    }

    D3D12_TEXTURE_ADDRESS_MODE ConvertAddressMode(RHI::AddressMode addressMode)
    {
        switch (addressMode)
        {
        case RHI::AddressMode::Wrap:
            return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        case RHI::AddressMode::Clamp:
            return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        case RHI::AddressMode::Mirror:
            return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        case RHI::AddressMode::MirrorOnce:
            return D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE;
        case RHI::AddressMode::Border:
            return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        }

        ASSERT(false, "bad conversion in ConvertAddressMode");
        return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    }
    
    void ConvertBorderColor(RHI::BorderColor color, float outputColor[4])
    {
        switch (color)
        {
        case RHI::BorderColor::OpaqueBlack:
            outputColor[0] = outputColor[1] = outputColor[2] = 0.0f;
            outputColor[3] = 1.0f;
            return;
        case RHI::BorderColor::TransparentBlack:
            outputColor[0] = outputColor[1] = outputColor[2] = outputColor[3] = 0.0f;
            return;
        case RHI::BorderColor::OpaqueWhite:
            outputColor[0] = outputColor[1] = outputColor[2] = outputColor[3] = 1.0f;
            return;
        }
    }

    D3D12_STATIC_BORDER_COLOR ConvertBorderColor(RHI::BorderColor color)
    {
        switch (color)
        {
        case RHI::BorderColor::OpaqueBlack:
            return D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
        case RHI::BorderColor::TransparentBlack:
            return D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        case RHI::BorderColor::OpaqueWhite:
            return D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
        }
        return D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    }

    D3D12_COMPARISON_FUNC ConvertComparisonFunc(RHI::ComparisonFunc func)
    {
        static const D3D12_COMPARISON_FUNC table[] =
        {
            D3D12_COMPARISON_FUNC_NEVER,
            D3D12_COMPARISON_FUNC_LESS,
            D3D12_COMPARISON_FUNC_EQUAL,
            D3D12_COMPARISON_FUNC_LESS_EQUAL,
            D3D12_COMPARISON_FUNC_GREATER,
            D3D12_COMPARISON_FUNC_NOT_EQUAL,
            D3D12_COMPARISON_FUNC_GREATER_EQUAL,
            D3D12_COMPARISON_FUNC_ALWAYS
        };
        return table[(uint32_t)func];
    }

    void ConvertSamplerState(const RHI::SamplerState& state, D3D12_SAMPLER_DESC& samplerDesc)
    {
        D3D12_FILTER filter;
        D3D12_FILTER_REDUCTION_TYPE reduction = ConvertReductionType(state.m_reductionType);
        if (state.m_anisotropyEnable)
        {
            filter = D3D12_ENCODE_ANISOTROPIC_FILTER(reduction);
        }
        else
        {
            D3D12_FILTER_TYPE min = ConvertFilterMode(state.m_filterMin);
            D3D12_FILTER_TYPE mag = ConvertFilterMode(state.m_filterMag);
            D3D12_FILTER_TYPE mip = ConvertFilterMode(state.m_filterMip);
            filter = D3D12_ENCODE_BASIC_FILTER(min, mag, mip, reduction);
        }

        samplerDesc.AddressU = ConvertAddressMode(state.m_addressU);
        samplerDesc.AddressV = ConvertAddressMode(state.m_addressV);
        samplerDesc.AddressW = ConvertAddressMode(state.m_addressW);
        ConvertBorderColor(state.m_borderColor, samplerDesc.BorderColor);
        // ComparisonFunc is only meaningful for comparison filters. For non-comparison
        // samplers it must be NONE — any other value makes the D3D12 debug layer warn
        // that the comparison func will be ignored (CREATE_SAMPLER_COMPARISON_FUNC_IGNORED).
        samplerDesc.ComparisonFunc = (state.m_reductionType == RHI::ReductionType::Comparison)
            ? ConvertComparisonFunc(state.m_comparisonFunc)
            : D3D12_COMPARISON_FUNC_NONE;
        samplerDesc.Filter = filter;
        samplerDesc.MaxAnisotropy = uint8_t(state.m_anisotropyMax);
        samplerDesc.MaxLOD = uint8_t(state.m_mipLodMax);
        samplerDesc.MinLOD = uint8_t(state.m_mipLodMin);
        samplerDesc.MipLODBias = state.m_mipLodBias;
    }

    D3D12_SHADER_VISIBILITY ConvertShaderStageMask(RHI::ShaderStageMask mask)
    {
        // If more than one stage is in the mask, we return the visibility for all stages
        // since D3D12_SHADER_VISIBILITY is NOT a mask, but an enum per stage.
        if (CountBitsSet(static_cast<uint64_t>(mask)) > 1)
        {
            return D3D12_SHADER_VISIBILITY_ALL;
        }

        switch (mask)
        {
        case RHI::ShaderStageMask::None:
            // [GFX_TODO][ATOM-1696]The resource is unused. Not sure which stage to set here.
            return D3D12_SHADER_VISIBILITY_ALL;
        case RHI::ShaderStageMask::Vertex:
            return D3D12_SHADER_VISIBILITY_VERTEX;
        case RHI::ShaderStageMask::Geometry:
            return D3D12_SHADER_VISIBILITY_GEOMETRY;
        case RHI::ShaderStageMask::Fragment:
            return D3D12_SHADER_VISIBILITY_PIXEL;
        case RHI::ShaderStageMask::Compute:
            // Compute always uses D3D12_SHADER_VISIBILITY_ALL (since there is only one active stage)
            return D3D12_SHADER_VISIBILITY_ALL;
        case RHI::ShaderStageMask::RayTracing:
            return D3D12_SHADER_VISIBILITY_ALL;
        default:
            ASSERT(false, "Invalid shader stage mask %d", static_cast<uint32_t>(mask));
            return D3D12_SHADER_VISIBILITY_ALL;
        }
    }

    void ConvertStaticSampler(
        const RHI::SamplerState& state,
        uint32_t shaderRegister,
        uint32_t shaderRegisterSpace,
        D3D12_SHADER_VISIBILITY shaderVisibility,
        D3D12_STATIC_SAMPLER_DESC& staticSamplerDesc)
    {
        D3D12_SAMPLER_DESC samplerDesc;
        ConvertSamplerState(state, samplerDesc);

        staticSamplerDesc.AddressU = samplerDesc.AddressU;
        staticSamplerDesc.AddressV = samplerDesc.AddressV;
        staticSamplerDesc.AddressW = samplerDesc.AddressW;
        staticSamplerDesc.BorderColor = ConvertBorderColor(state.m_borderColor);
        staticSamplerDesc.ComparisonFunc = samplerDesc.ComparisonFunc;
        staticSamplerDesc.Filter = samplerDesc.Filter;
        staticSamplerDesc.MaxAnisotropy = samplerDesc.MaxAnisotropy;
        staticSamplerDesc.MaxLOD = samplerDesc.MaxLOD;
        staticSamplerDesc.MinLOD = samplerDesc.MinLOD;
        staticSamplerDesc.MipLODBias = samplerDesc.MipLODBias;
        staticSamplerDesc.ShaderRegister = shaderRegister;
        staticSamplerDesc.RegisterSpace = shaderRegisterSpace;
        staticSamplerDesc.ShaderVisibility = shaderVisibility;
    }

    eastl::vector<D3D12_INPUT_ELEMENT_DESC> ConvertInputElements(const RHI::InputStreamLayout& layout)
    {
        eastl::vector<D3D12_INPUT_ELEMENT_DESC> result;
        result.reserve(layout.GetStreamChannels().size());

        for (size_t i = 0; i < layout.GetStreamChannels().size(); ++i)
        {
            const RHI::StreamChannelDescriptor& channel = layout.GetStreamChannels()[i];
            const RHI::StreamBufferDescriptor& buffer = layout.GetStreamBuffers()[channel.m_bufferIndex];

            result.emplace_back();

            D3D12_INPUT_ELEMENT_DESC& desc = result.back();
            desc.SemanticName = channel.m_semantic.m_name.c_str();
            desc.SemanticIndex = channel.m_semantic.m_index;
            desc.AlignedByteOffset = channel.m_byteOffset;
            desc.InputSlot = channel.m_bufferIndex;
            desc.InputSlotClass = (buffer.m_stepFunction == RHI::StreamStepFunction::PerVertex) ? D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA : D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
            desc.InstanceDataStepRate = (buffer.m_stepFunction != RHI::StreamStepFunction::PerVertex) ? buffer.m_stepRate : 0;
            desc.Format = ConvertFormat(channel.m_format);
        }

        return result;
    }

    D3D12_PRIMITIVE_TOPOLOGY_TYPE ConvertToTopologyType(RHI::PrimitiveTopology topology)
    {
        switch(topology)
        {
        case RHI::PrimitiveTopology::PointList:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
        case RHI::PrimitiveTopology::LineList:
        case RHI::PrimitiveTopology::LineStrip:
        case RHI::PrimitiveTopology::LineStripAdj:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        case RHI::PrimitiveTopology::TriangleList:
        case RHI::PrimitiveTopology::TriangleListAdj:
        case RHI::PrimitiveTopology::TriangleStrip:
        case RHI::PrimitiveTopology::TriangleStripAdj:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        case RHI::PrimitiveTopology::PatchList:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
        case RHI::PrimitiveTopology::Undefined:
        default:
            return D3D12_PRIMITIVE_TOPOLOGY_TYPE_UNDEFINED;
        }
    }

    D3D12_BLEND_OP ConvertBlendOp(RHI::BlendOp op)
    {
        static const D3D12_BLEND_OP table[] =
        {
            D3D12_BLEND_OP_ADD,
            D3D12_BLEND_OP_SUBTRACT,
            D3D12_BLEND_OP_REV_SUBTRACT,
            D3D12_BLEND_OP_MIN,
            D3D12_BLEND_OP_MAX
        };

        return table[(uint32_t)op];
    }

    D3D12_BLEND ConvertBlendFactor(RHI::BlendFactor factor)
    {
        static const D3D12_BLEND table[] =
        {
            D3D12_BLEND_ZERO,
            D3D12_BLEND_ONE,
            D3D12_BLEND_SRC_COLOR,
            D3D12_BLEND_INV_SRC_COLOR,
            D3D12_BLEND_SRC_ALPHA,
            D3D12_BLEND_INV_SRC_ALPHA,
            D3D12_BLEND_DEST_ALPHA,
            D3D12_BLEND_INV_DEST_ALPHA,
            D3D12_BLEND_DEST_COLOR,
            D3D12_BLEND_INV_DEST_COLOR,
            D3D12_BLEND_SRC_ALPHA_SAT,
            D3D12_BLEND_BLEND_FACTOR,
            D3D12_BLEND_INV_BLEND_FACTOR,
            D3D12_BLEND_SRC1_COLOR,
            D3D12_BLEND_INV_SRC1_COLOR,
            D3D12_BLEND_SRC1_ALPHA,
            D3D12_BLEND_INV_SRC1_ALPHA
        };

        return table[(uint32_t)factor];
    }

    uint8_t ConvertColorWriteMask(uint8_t writeMask)
    {            
        uint8_t dflags = 0;
        if(writeMask == 0)
        {
            return dflags;
        }
        
        if(CheckBitsAll(writeMask, static_cast<uint8_t>(RHI::WriteChannelMask::ColorWriteMaskAll)))
        {
            return D3D12_COLOR_WRITE_ENABLE_ALL;
        }
        
        if (CheckBitsAny(writeMask, static_cast<uint8_t>(RHI::WriteChannelMask::ColorWriteMaskRed)))
        {
            dflags |= D3D12_COLOR_WRITE_ENABLE_RED;
        }
        if (CheckBitsAny(writeMask, static_cast<uint8_t>(RHI::WriteChannelMask::ColorWriteMaskGreen)))
        {
            dflags |= D3D12_COLOR_WRITE_ENABLE_GREEN;
        }
        if (CheckBitsAny(writeMask, static_cast<uint8_t>(RHI::WriteChannelMask::ColorWriteMaskBlue)))
        {
            dflags |= D3D12_COLOR_WRITE_ENABLE_BLUE;
        }
        if (CheckBitsAny(writeMask, static_cast<uint8_t>(RHI::WriteChannelMask::ColorWriteMaskAlpha)))
        {
            dflags |= D3D12_COLOR_WRITE_ENABLE_ALPHA;
        }
        return dflags;
    }

    D3D12_BLEND_DESC ConvertBlendState(const RHI::BlendState& blend)
    {
        D3D12_BLEND_DESC desc;
        desc.AlphaToCoverageEnable = blend.m_alphaToCoverageEnable;
        desc.IndependentBlendEnable = blend.m_independentBlendEnable;

        for (uint32_t i = 0; i < 8; ++i)
        {
            const RHI::TargetBlendState& src = blend.m_targets[i];
            D3D12_RENDER_TARGET_BLEND_DESC& dst = desc.RenderTarget[i];

            dst.BlendEnable = src.m_enable;
            dst.BlendOp = ConvertBlendOp(src.m_blendOp);
            dst.BlendOpAlpha = ConvertBlendOp(src.m_blendAlphaOp);
            dst.DestBlend = ConvertBlendFactor(src.m_blendDest);
            dst.DestBlendAlpha = ConvertBlendFactor(src.m_blendAlphaDest);
            dst.RenderTargetWriteMask = ConvertColorWriteMask(static_cast<uint8_t>(src.m_writeMask));
            dst.SrcBlend = ConvertBlendFactor(src.m_blendSource);
            dst.SrcBlendAlpha = ConvertBlendFactor(src.m_blendAlphaSource);
            dst.LogicOp = D3D12_LOGIC_OP_CLEAR;
            dst.LogicOpEnable = false;
        }
        return desc;
    }

    D3D12_CULL_MODE ConvertCullMode(RHI::CullMode mode)
    {
        static const D3D12_CULL_MODE table[] =
        {
            D3D12_CULL_MODE_NONE,
            D3D12_CULL_MODE_FRONT,
            D3D12_CULL_MODE_BACK
        };
        return table[(uint32_t)mode];
    }

    D3D12_FILL_MODE ConvertFillMode(RHI::FillMode mode)
    {
        static const D3D12_FILL_MODE table[] =
        {
            D3D12_FILL_MODE_SOLID,
            D3D12_FILL_MODE_WIREFRAME
        };
        return table[(uint32_t)mode];
    }

    D3D12_RASTERIZER_DESC ConvertRasterState(const RHI::RasterState& raster)
    {
        D3D12_RASTERIZER_DESC desc = {};
        desc.FrontCounterClockwise = true;
        desc.CullMode = ConvertCullMode(raster.m_cullMode);
        desc.DepthBias = raster.m_depthBias;
        desc.DepthBiasClamp = raster.m_depthBiasClamp;
        desc.SlopeScaledDepthBias = raster.m_depthBiasSlopeScale;
        desc.DepthClipEnable = raster.m_depthClipEnable;
        desc.FillMode = ConvertFillMode(raster.m_fillMode);
        desc.MultisampleEnable = raster.m_multisampleEnable;
        desc.ConservativeRaster = raster.m_conservativeRasterEnable ? D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON : D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        desc.ForcedSampleCount = raster.m_forcedSampleCount;
        return desc;
    }

    D3D12_STENCIL_OP ConvertStencilOp(RHI::StencilOp op)
    {
        static const D3D12_STENCIL_OP table[] =
        {
            D3D12_STENCIL_OP_KEEP,
            D3D12_STENCIL_OP_ZERO,
            D3D12_STENCIL_OP_REPLACE,
            D3D12_STENCIL_OP_INCR_SAT,
            D3D12_STENCIL_OP_DECR_SAT,
            D3D12_STENCIL_OP_INVERT,
            D3D12_STENCIL_OP_INCR,
            D3D12_STENCIL_OP_DECR
        };
        return table[(uint32_t)op];
    }

    D3D12_DEPTH_WRITE_MASK ConvertDepthWriteMask(RHI::DepthWriteMask mask)
    {
        static const D3D12_DEPTH_WRITE_MASK table[] =
        {
            D3D12_DEPTH_WRITE_MASK_ZERO,
            D3D12_DEPTH_WRITE_MASK_ALL
        };
        return table[(uint32_t)mask];
    }

    D3D12_DEPTH_STENCIL_DESC ConvertDepthStencilState(const RHI::DepthStencilState& depthStencil)
    {
        D3D12_DEPTH_STENCIL_DESC desc;
        desc.BackFace.StencilDepthFailOp = ConvertStencilOp(depthStencil.m_stencil.m_backFace.m_depthFailOp);
        desc.BackFace.StencilFailOp = ConvertStencilOp(depthStencil.m_stencil.m_backFace.m_failOp);
        desc.BackFace.StencilPassOp = ConvertStencilOp(depthStencil.m_stencil.m_backFace.m_passOp);
        desc.BackFace.StencilFunc = ConvertComparisonFunc(depthStencil.m_stencil.m_backFace.m_func);
        desc.FrontFace.StencilDepthFailOp = ConvertStencilOp(depthStencil.m_stencil.m_frontFace.m_depthFailOp);
        desc.FrontFace.StencilFailOp = ConvertStencilOp(depthStencil.m_stencil.m_frontFace.m_failOp);
        desc.FrontFace.StencilPassOp = ConvertStencilOp(depthStencil.m_stencil.m_frontFace.m_passOp);
        desc.FrontFace.StencilFunc = ConvertComparisonFunc(depthStencil.m_stencil.m_frontFace.m_func);
        desc.DepthEnable = depthStencil.m_depth.m_enable;
        desc.DepthFunc = ConvertComparisonFunc(depthStencil.m_depth.m_func);
        desc.DepthWriteMask = ConvertDepthWriteMask(depthStencil.m_depth.m_writeMask);
        desc.StencilEnable = depthStencil.m_stencil.m_enable;
        desc.StencilReadMask = static_cast<UINT8>(depthStencil.m_stencil.m_readMask);
        desc.StencilWriteMask = static_cast<UINT8>(depthStencil.m_stencil.m_writeMask);
        return desc;
    }

    DXGI_SCALING ConvertScaling(RHI::Scaling scaling)
    {
        switch(scaling)
        {
            case RHI::Scaling::None:
                return DXGI_SCALING_NONE;
            case RHI::Scaling::Stretch:
                return DXGI_SCALING_STRETCH;
            case RHI::Scaling::AspectRatioStretch:
                return DXGI_SCALING_ASPECT_RATIO_STRETCH;
            default:
                return DXGI_SCALING_STRETCH;
        }
    }

    D3D12_PREDICATION_OP ConvertPredicationOp(RHI::PredicationOp op)
    {
        static const D3D12_PREDICATION_OP table[] =
        {
            D3D12_PREDICATION_OP_EQUAL_ZERO,
            D3D12_PREDICATION_OP_NOT_EQUAL_ZERO
        };
        static_assert(static_cast<uint32_t>(RHI::PredicationOp::Count) == 2, "PredicationOp count does not match DX12 predication op type table size");
        ASSERT(static_cast<uint32_t>(op) < static_cast<uint32_t>(RHI::PredicationOp::Count), "Unsupported predication op");

        return table[static_cast<uint32_t>(op)];
    }

    D3D12_PRIMITIVE_TOPOLOGY ConvertTopology(RHI::PrimitiveTopology topology)
    {
        static const D3D12_PRIMITIVE_TOPOLOGY table[] =
        {
            D3D_PRIMITIVE_TOPOLOGY_UNDEFINED,
            D3D_PRIMITIVE_TOPOLOGY_POINTLIST,
            D3D_PRIMITIVE_TOPOLOGY_LINELIST,
            D3D_PRIMITIVE_TOPOLOGY_LINELIST_ADJ,
            D3D_PRIMITIVE_TOPOLOGY_LINESTRIP,
            D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ,
            D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST,
            D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ,
            D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP,
            D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ,
        };
        return table[(uint32_t)topology];
    }

    D3D12_SHADING_RATE_COMBINER ConvertShadingRateCombiner(RHI::ShadingRateCombinerOp op)
    {
        switch (op)
        {
        case RHI::ShadingRateCombinerOp::Passthrough:
            return D3D12_SHADING_RATE_COMBINER_PASSTHROUGH;
        case RHI::ShadingRateCombinerOp::Override:
            return D3D12_SHADING_RATE_COMBINER_OVERRIDE;
        case RHI::ShadingRateCombinerOp::Min:
            return D3D12_SHADING_RATE_COMBINER_MIN;
        case RHI::ShadingRateCombinerOp::Max:
            return D3D12_SHADING_RATE_COMBINER_MAX;
        default:
            ASSERT(false, "Invalid shading rate combiner operation {}", static_cast<uint32_t>(op));
            return D3D12_SHADING_RATE_COMBINER_PASSTHROUGH;
        }
    }

    D3D12_SHADING_RATE ConvertShadingRateEnum(RHI::ShadingRate rate)
    {
        static const D3D12_SHADING_RATE table[] =
        {
            D3D12_SHADING_RATE_1X1,
            D3D12_SHADING_RATE_1X2,
            D3D12_SHADING_RATE_2X1,
            D3D12_SHADING_RATE_2X2,
            D3D12_SHADING_RATE_2X4,
            D3D12_SHADING_RATE_4X2,
            D3D12_SHADING_RATE_4X4
        };
        return table[(uint32_t)rate];
    }

    D3D12_CLEAR_FLAGS ConvertDepthStencilClearFlags(RHI::DepthStencilClearFlags flags)
    {
        uint32_t d3d = 0;
        if (CheckBitsAny(flags, RHI::DepthStencilClearFlags::Depth))
        {
            d3d |= D3D12_CLEAR_FLAG_DEPTH;
        }
        if (CheckBitsAny(flags, RHI::DepthStencilClearFlags::Stencil))
        {
            d3d |= D3D12_CLEAR_FLAG_STENCIL;
        }
        return static_cast<D3D12_CLEAR_FLAGS>(d3d);
    }

    static D3D12_RENDER_PASS_BEGINNING_ACCESS ConvertLoadActionToBeginningAccess(
        RHI::Format format, RHI::AttachmentLoadAction loadAction, const RHI::ClearValue& clearValue)
    {
        D3D12_RENDER_PASS_BEGINNING_ACCESS access = {};
        switch (loadAction)
        {
        case RHI::AttachmentLoadAction::Load:
            access.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;
            break;
        case RHI::AttachmentLoadAction::Clear:
            access.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
            access.Clear.ClearValue = ConvertClearValue(format, clearValue);
            break;
        case RHI::AttachmentLoadAction::DontCare:
            access.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_DISCARD;
            break;
        case RHI::AttachmentLoadAction::None:
            access.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS;
            break;
        default:
            ASSERT(false, "Unhandled AttachmentLoadAction");
            access.Type = D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;
            break;
        }
        return access;
    }

    static D3D12_RENDER_PASS_ENDING_ACCESS ConvertStoreActionToEndingAccess(RHI::AttachmentStoreAction storeAction)
    {
        D3D12_RENDER_PASS_ENDING_ACCESS access = {};
        switch (storeAction)
        {
        case RHI::AttachmentStoreAction::Store:
            access.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
            break;
        case RHI::AttachmentStoreAction::DontCare:
            access.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_DISCARD;
            break;
        case RHI::AttachmentStoreAction::None:
            // Must pair with BEGINNING_ACCESS_TYPE_NO_ACCESS. Caller's responsibility.
            access.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS;
            break;
        default:
            ASSERT(false, "Unhandled AttachmentStoreAction");
            access.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
            break;
        }
        return access;
    }

    D3D12_RENDER_PASS_BEGINNING_ACCESS ConvertBeginningAccess(RHI::Format format, const RHI::AttachmentLoadStoreAction& action)
    {
        return ConvertLoadActionToBeginningAccess(format, action.m_loadAction, action.m_clearValue);
    }

    D3D12_RENDER_PASS_BEGINNING_ACCESS ConvertBeginningAccessStencil(RHI::Format format, const RHI::AttachmentLoadStoreAction& action)
    {
        return ConvertLoadActionToBeginningAccess(format, action.m_loadActionStencil, action.m_clearValue);
    }

    D3D12_RENDER_PASS_ENDING_ACCESS ConvertEndingAccess(const RHI::AttachmentLoadStoreAction& action)
    {
        return ConvertStoreActionToEndingAccess(action.m_storeAction);
    }

    D3D12_RENDER_PASS_ENDING_ACCESS ConvertEndingAccessStencil(const RHI::AttachmentLoadStoreAction& action)
    {
        return ConvertStoreActionToEndingAccess(action.m_storeActionStencil);
    }

}
