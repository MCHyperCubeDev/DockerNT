// The part of Direct3D's driver interface this driver needs: Direct3D 11.1 and what WDDM 2.0 adds, as Microsoft
// documents it for user-mode display drivers (d3d10umddi.h, dxgiddi.h, d3dumddi.h).
#pragma once
#include <windows.h>

struct Handle {  // D3D10DDI_H*: what the runtime calls an object, or the driver's memory for it
    void* p;
};

// D3D11DDI_DEVICEFUNCS, by position.
// The documentation lists ResetPrimitiveID and SetVertexPipelineOutput after ResourceConvertRegion; the
// runtime's table does not have them.
enum Fn {
    DefaultConstantBufferUpdateSubresourceUP, VsSetConstantBuffers, PsSetShaderResources, PsSetShader, PsSetSamplers, VsSetShader,
    DrawIndexed, Draw, DynamicIABufferMapNoOverwrite, DynamicIABufferUnmap, DynamicConstantBufferMapDiscard, DynamicIABufferMapDiscard,
    DynamicConstantBufferUnmap, PsSetConstantBuffers, IaSetInputLayout, IaSetVertexBuffers, IaSetIndexBuffer, DrawIndexedInstanced,
    DrawInstanced, DynamicResourceMapDiscard, DynamicResourceUnmap, GsSetConstantBuffers, GsSetShader, IaSetTopology, StagingResourceMap,
    StagingResourceUnmap, VsSetShaderResources, VsSetSamplers, GsSetShaderResources, GsSetSamplers, SetRenderTargets,
    ShaderResourceViewReadAfterWriteHazard, ResourceReadAfterWriteHazard, SetBlendState, SetDepthStencilState, SetRasterizerState, QueryEnd,
    QueryBegin, ResourceCopyRegion, ResourceUpdateSubresourceUP, SoSetTargets, DrawAuto, SetViewports, SetScissorRects,
    ClearRenderTargetView, ClearDepthStencilView, SetPredication, QueryGetData, Flush, GenMips, ResourceCopy, ResourceResolveSubresource,
    ResourceMap, ResourceUnmap, ResourceIsStagingBusy, RelocateDeviceFuncs, CalcPrivateResourceSize, CalcPrivateOpenedResourceSize,
    CreateResource, OpenResource, DestroyResource, CalcPrivateShaderResourceViewSize, CreateShaderResourceView, DestroyShaderResourceView,
    CalcPrivateRenderTargetViewSize, CreateRenderTargetView, DestroyRenderTargetView, CalcPrivateDepthStencilViewSize,
    CreateDepthStencilView, DestroyDepthStencilView, CalcPrivateElementLayoutSize, CreateElementLayout, DestroyElementLayout,
    CalcPrivateBlendStateSize, CreateBlendState, DestroyBlendState, CalcPrivateDepthStencilStateSize, CreateDepthStencilState,
    DestroyDepthStencilState, CalcPrivateRasterizerStateSize, CreateRasterizerState, DestroyRasterizerState, CalcPrivateShaderSize,
    CreateVertexShader, CreateGeometryShader, CreatePixelShader, CalcPrivateGeometryShaderWithStreamOutput,
    CreateGeometryShaderWithStreamOutput, DestroyShader, CalcPrivateSamplerSize, CreateSampler, DestroySampler, CalcPrivateQuerySize,
    CreateQuery, DestroyQuery, CheckFormatSupport, CheckMultisampleQualityLevels, CheckCounterInfo, CheckCounter, DestroyDevice,
    SetTextFilterSize, ResourceConvert, ResourceConvertRegion, DrawIndexedInstancedIndirect,
    DrawInstancedIndirect, CommandListExecute, HsSetShaderResources, HsSetShader, HsSetSamplers, HsSetConstantBuffers, DsSetShaderResources,
    DsSetShader, DsSetSamplers, DsSetConstantBuffers, CreateHullShader, CreateDomainShader, CheckDeferredContextHandleSizes,
    CalcDeferredContextHandleSize, CalcPrivateDeferredContextSize, CreateDeferredContext, AbandonCommandList, CalcPrivateCommandListSize,
    CreateCommandList, DestroyCommandList, CalcPrivateTessellationShaderSize, PsSetShaderWithIfaces, VsSetShaderWithIfaces,
    GsSetShaderWithIfaces, HsSetShaderWithIfaces, DsSetShaderWithIfaces, CsSetShaderWithIfaces, CreateComputeShader, CsSetShader,
    CsSetShaderResources, CsSetSamplers, CsSetConstantBuffers, CalcPrivateUnorderedAccessViewSize, CreateUnorderedAccessView,
    DestroyUnorderedAccessView, ClearUnorderedAccessViewUint, ClearUnorderedAccessViewFloat, CsSetUnorderedAccessViews, Dispatch,
    DispatchIndirect, SetResourceMinLOD, CopyStructureCount, RecycleCommandList, RecycleCreateCommandList, RecycleCreateDeferredContext,
    RecycleDestroyCommandList,
    // Direct3D 11.1
    Discard, AssignDebugBinary, DynamicConstantBufferMapNoOverwrite, CheckDirectFlipSupport, ClearView, kFunctions11_1,
    // WDDM 1.3
    UpdateTileMappings = kFunctions11_1, CopyTileMappings, CopyTiles, UpdateTiles, TiledResourceBarrier, GetMipPacking, ResizeTilePool,
    SetMarker, SetMarkerMode,
    // WDDM 2.0. It also changes some of those above: views, queries and the state of the rasterizer have more at their end, and a
    // flush says for which kind of context.
    SetHardwareProtection, GetResourceLayout, RetrieveShaderComment, SetHardwareProtectionState, kFunctions
};
static_assert(kFunctions11_1 == 155 && kFunctions == 168);

// D3D11_1DDI_VIDEODEVICEFUNCS, by position: those that have to say something. A driver without them gets no device for a
// program that asks for D3D11_CREATE_DEVICE_VIDEO_SUPPORT, as video players do.
enum VideoFn {
    VideoDecoderProfileCount, VideoDecoderProfile, CheckVideoDecoderFormat, VideoDecoderConfigCount, VideoDecoderConfig,
    VideoDecoderBufferTypeCount, VideoDecoderBufferInfo, CalcPrivateVideoDecoderSize, CreateVideoDecoder, DestroyVideoDecoder,
    VideoDecoderBeginFrame = 11, VideoDecoderEndFrame, VideoDecoderSubmitBuffers, CalcPrivateVideoProcessorEnumSize,
    CreateVideoProcessorEnum, DestroyVideoProcessorEnum, CheckVideoProcessorFormat, VideoProcessorCaps, VideoProcessorRateConversionCaps,
    CalcPrivateVideoProcessorSize = 22, CreateVideoProcessor, DestroyVideoProcessor, VideoProcessorSetOutputTargetRect,
    VideoProcessorSetOutputBackgroundColor, VideoProcessorSetOutputColorSpace, VideoProcessorSetStreamColorSpace = 34,
    VideoProcessorSetStreamSourceRect = 36, VideoProcessorSetStreamDestRect, VideoProcessorBlt = 47, CalcPrivateVideoDecoderOutputViewSize,
    CreateVideoDecoderOutputView, DestroyVideoDecoderOutputView, CalcPrivateVideoProcessorInputViewSize, CreateVideoProcessorInputView,
    DestroyVideoProcessorInputView, CalcPrivateVideoProcessorOutputViewSize, CreateVideoProcessorOutputView, DestroyVideoProcessorOutputView,
    ContentProtectionCaps = 58, CalcPrivateCryptoSessionSize = 60, CalcPrivateAuthenticatedChannelSize = 71, kVideoFunctions = 81,
    QueryVideoCapabilities = 84, CheckVideoProcessorFormatConversion = 85,
    VideoProcessorSetStreamColorSpace1 = 90, GetCryptoSessionPrivateDataSize = 93, kVideoFunctions2 = 94  // WDDM 2.0
};

struct DecoderDesc { GUID profile; UINT width, height, format; };  // D3D11_1DDI_VIDEO_DECODER_DESC
struct DecoderConfig {                                             // D3D11_1DDI_VIDEO_DECODER_CONFIG
    GUID encryption[3];
    UINT raw, other[11];
    USHORT min_targets, specific;
};
struct DecoderBufferInfo { UINT type, size, usage; };
struct DecoderBuffer {  // D3D11_1DDI_VIDEO_DECODER_BUFFER_DESC
    Handle resource;
    UINT type, index, offset, size, first_block, blocks, width, height, stride, reserved;
    void* iv;
    UINT iv_size;
    BOOL partial;
    UINT encrypted[3];
};
static_assert(sizeof(void*) != 8 || sizeof(DecoderBuffer) == 80);
struct BeginFrameArgs { Handle view; const void* key; UINT key_size; };
struct DecoderViewArgs { Handle resource; GUID profile; UINT mip, layer, layers; };
struct ProcessorInputArgs { Handle resource, processors; UINT four_cc, mip, layer, layers; };
struct ProcessorOutputArgs { Handle resource, processors; UINT mip, layer, layers; };
struct ProcessorStream {  // D3D11_1DDI_VIDEO_PROCESSOR_STREAM
    BOOL enable;
    UINT output, input, past, future;
    void* past_views;
    Handle view;
    void *future_views, *past_right;
    Handle right;
    void* future_right;
};

struct AdapterFuncs {  // D3D10_2DDI_ADAPTERFUNCS
    SIZE_T (WINAPI* CalcPrivateDeviceSize)(Handle adapter, const UINT* versions);
    HRESULT (WINAPI* CreateDevice)(Handle adapter, struct CreateDeviceArgs*);
    HRESULT (WINAPI* CloseAdapter)(Handle adapter);
    HRESULT (WINAPI* GetSupportedVersions)(Handle adapter, UINT32* count, UINT64* versions);
    HRESULT (WINAPI* GetCaps)(Handle adapter, const struct CapsArgs*);
};
struct OpenAdapterArgs {  // D3D10DDIARG_OPENADAPTER
    Handle runtime, adapter;
    UINT interface_version, version;
    const void* callbacks;
    AdapterFuncs* funcs;
};
struct CapsArgs {  // D3D10_2DDIARG_GETCAPS
    UINT type;
    void *info, *data;
    UINT size;
};
struct DxgiArgs {  // DXGI_DDI_BASE_ARGS
    void** callbacks;
    void** funcs;
};
struct CreateDeviceArgs {  // D3D10DDIARG_CREATEDEVICE
    Handle runtime;
    UINT interface_version, version;
    void* const* kernel;  // D3DDDI_DEVICECALLBACKS
    void** funcs;
    Handle device;
    DxgiArgs dxgi;
    Handle core;
    void* const* core_callbacks;  // D3D11DDI_CORELAYER_DEVICECALLBACKS
    UINT flags;
    void* sub_object;
};
