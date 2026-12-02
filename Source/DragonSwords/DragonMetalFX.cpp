#include "DragonMetalFX.h"

#if PLATFORM_MAC

#ifndef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#endif

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SWindow.h"
#include "GenericPlatform/GenericWindow.h"
#include "SceneViewExtension.h"
#include "SceneView.h"
#include "SceneTexturesConfig.h"
#include "ScreenPass.h"
#include "TemporalUpscaler.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "UnrealClient.h"
#include "IMetalDynamicRHI.h"

#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <AppKit/AppKit.h>
#import <MetalFX/MetalFX.h>
#import <objc/runtime.h>

#include <sys/event.h>
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <thread>

#if __has_feature(objc_arc)
#define DRAGON_OBJC_BRIDGE(Type, Expr) ((__bridge Type)(Expr))
#define DRAGON_OBJC_TRANSFER_TO_PERSISTENT_POOL(Obj) ((__bridge_retained void*)(Obj))
#define DRAGON_OBJC_RELEASE(Obj) do { (Obj) = nil; } while (0)
#define DRAGON_OBJC_RETAIN(Obj) (Obj)
#else
#define DRAGON_OBJC_BRIDGE(Type, Expr) ((Type)(Expr))
#define DRAGON_OBJC_TRANSFER_TO_PERSISTENT_POOL(Obj) ((void*)(Obj))
#define DRAGON_OBJC_RELEASE(Obj) do { if (Obj) { [(Obj) release]; (Obj) = nil; } } while (0)
#define DRAGON_OBJC_RETAIN(Obj) ([(Obj) retain])
#endif

@protocol DragonCAMetalLayerSPI <NSObject>
- (BOOL)isDrawableAvailable;
@end

@interface NSObject (DragonMTLFXDescriptorVersion)
- (NSUInteger)version;
- (void)setVersion:(NSUInteger)v;
@end

namespace
{
template <typename ObjCType>
struct TObjCRetained
{
    ObjCType Ptr = nil;
    TObjCRetained() = default;
    explicit TObjCRetained(ObjCType InPtr) : Ptr(InPtr ? DRAGON_OBJC_RETAIN(InPtr) : nil) {}
    TObjCRetained(const TObjCRetained& Other) : Ptr(Other.Ptr ? DRAGON_OBJC_RETAIN(Other.Ptr) : nil) {}
    TObjCRetained(TObjCRetained&& Other) noexcept : Ptr(Other.Ptr) { Other.Ptr = nil; }
    TObjCRetained& operator=(const TObjCRetained& Other)
    {
        if (this != &Other)
        {
            ObjCType NewPtr = Other.Ptr ? DRAGON_OBJC_RETAIN(Other.Ptr) : nil;
            DRAGON_OBJC_RELEASE(Ptr);
            Ptr = NewPtr;
        }
        return *this;
    }
    TObjCRetained& operator=(TObjCRetained&& Other) noexcept
    {
        if (this != &Other)
        {
            DRAGON_OBJC_RELEASE(Ptr);
            Ptr = Other.Ptr;
            Other.Ptr = nil;
        }
        return *this;
    }
    ~TObjCRetained()
    {
        DRAGON_OBJC_RELEASE(Ptr);
    }
    static TObjCRetained Adopt(ObjCType& InOutOwnedPtr)
    {
        TObjCRetained Out;
        Out.Ptr = InOutOwnedPtr;
        InOutOwnedPtr = nil;
        return Out;
    }
    ObjCType Get() const { return Ptr; }
    explicit operator bool() const { return Ptr != nil; }
};

using FKeepAliveBagRef = TSharedRef<TArray<TObjCRetained<id>>, ESPMode::ThreadSafe>;

static FKeepAliveBagRef MakeKeepAliveBag()
{
    FKeepAliveBagRef Bag = MakeShared<TArray<TObjCRetained<id>>, ESPMode::ThreadSafe>();
    Bag->Reserve(10);
    return Bag;
}

static void AddKeepAlive(const FKeepAliveBagRef& Bag, id Obj)
{
    if (Obj != nil)
    {
        Bag->Emplace(Obj);
    }
}

// MetalCommandBuffer's internal MTLDispatchList is LIFO, so user completion handlers registered AFTER
// -[MTLFXTemporalScaler encodeToCommandBuffer:] run BEFORE MetalFX's own internal completion block calls
// _Block_release on IOGPUNotificationQueue. Waiting until CFGetRetainCount <= 1 guarantees that MetalFX
// / MPSGraph -dealloc NEVER executes concurrently on IOGPUNotificationQueue while another scaler specializes
// MLIR operations on the shared MFXDevice/MLIRContext.
static void WaitUntilSoleOwnerObjC(id Obj, double MaxWaitSec = 0.50)
{
    if (!Obj)
    {
        return;
    }
    const double Deadline = FPlatformTime::Seconds() + MaxWaitSec;
    while (CFGetRetainCount(DRAGON_OBJC_BRIDGE(CFTypeRef, Obj)) > 1 &&
           FPlatformTime::Seconds() < Deadline)
    {
        FPlatformProcess::SleepNoStats(0.0002f);
    }
}

template <typename FuncType>
static void EnqueueOnMetalQueue(FRHICommandListImmediate& RHICmdList, const TCHAR* Label, FuncType&& InFn)
{
    if (RHICmdList.Bypass())
    {
        RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
        GetIMetalDynamicRHI()->RHIRunOnQueue([Fn = Forward<FuncType>(InFn)](MTL::CommandQueue* RawQueue)
        {
            Fn(RawQueue);
        }, /*bWaitForSubmission=*/ true);
        return;
    }

    // 1) Close all preceding RHI translate chains (including parallel RDG pass sets such as SlateUI) and enqueue
    //    their Submit_SubmitToGPU -> RHISubmitCommandLists -> SubmitPayloads task on SubmitPipe WITHOUT stalling
    //    RenderThread and WITHOUT triggering mid-frame DeleteRHIResources purges.
    FGraphEventRef PriorSubmitDone = GRHICommandList.Submit({}, ERHISubmitFlags::SubmitToGPU);
    if (PriorSubmitDone.IsValid())
    {
        // Enforce TaskGraph ordering so our translate lambda below never runs before SubmitPipe has handed all
        // preceding UE FMetalPayloads into PendingPayloadsForSubmission (deadlock-free even if SingleTranslatePipe
        // and SubmitPipe share ENamedThreads::RHIThread or if SupportsConcurrentTranslateAndSubmit is enabled).
        RHICmdList.AddDispatchPrerequisite(PriorSubmitDone);
    }

    // 2) EThreadFence::Enabled sets GRHICommandList.LastMutate so NO subsequent single-threaded or parallel RHI
    //    translation can begin until RHIRunOnQueue(..., /*bWaitForSubmission=*/ true) has flushed all prior UE
    //    FMetalCommandBuffers and committed our MetalFX MTLCommandBuffer onto MTLCommandQueue in strict FIFO order.
    RHICmdList.EnqueueLambda(
        FRHICommandListBase::EThreadFence::Enabled,
        Label,
        [Fn = Forward<FuncType>(InFn)](FRHICommandListImmediate&)
        {
            GetIMetalDynamicRHI()->RHIRunOnQueue([Fn](MTL::CommandQueue* RawQueue)
            {
                Fn(RawQueue);
            }, /*bWaitForSubmission=*/ true);
        });

    // 3) Dispatch our fenced MetalFX submission immediately.
    GRHICommandList.Submit({}, ERHISubmitFlags::SubmitToGPU);
}

static constexpr const TCHAR* GDragonMetalFXDebugName = TEXT("DragonMetalFXTemporal");

static TAutoConsoleVariable<float> CVarDragonMetalFXSharpness(
    TEXT("r.DragonMetalFX.Sharpness"),
    0.45f,
    TEXT("HDR-safe Contrast Adaptive Sharpening strength after MetalFX Temporal Scaler (0.0 = off, 0.45 = default, 1.0 = max)."),
    ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarDragonMetalFXJitterSign(
    TEXT("r.DragonMetalFX.JitterSign"),
    1.0f,
    TEXT("Sign applied to UE View.TemporalJitterPixels for MTLFXTemporalScaler/FrameInterpolator (+1.0 = UE5 left-handed +Z clip convention, -1.0 = legacy inverted diagnostic)."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarDragonMetalFXAutoExposure(
    TEXT("r.DragonMetalFX.AutoExposure"),
    0,
    TEXT("Whether MTLFXTemporalScaler uses internal autoExposureEnabled (0 = use UE EyeAdaptationTexture 1x1 R16F [default], 1 = MetalFX autoExposure)."),
    ECVF_RenderThreadSafe);

static constexpr NSUInteger kDragonMetalFXPureMetalScalerVersion = 0x10004; // _MFXTemporalScalingEffectBBR

static TAutoConsoleVariable<int32> CVarDragonMetalFXExecutionBackend(
    TEXT("r.DragonMetalFX.ExecutionBackend"),
    0,
    TEXT("Execution backend for MetalFX TemporalScaler (0 = pure Metal 3 Compute/Tile _MFXTemporalScalingEffectBBR [version 0x10004, default: zero MPSGraph/MLIR/ANE], 1 = system default V4)."),
    ECVF_RenderThreadSafe);

// Scrub any legacy MTLFX_FORCE_GPU env var so downstream frameworks are never affected, and return true
// when pure Metal 3 Compute/Tile mode (version 0x10004 -> _MFXTemporalScalingEffectBBR) is active.
static bool EnsureCrashSafeMetalFXBackendEnv()
{
    unsetenv("MTLFX_FORCE_GPU");
    return CVarDragonMetalFXExecutionBackend.GetValueOnAnyThread() == 0;
}

static bool IsPureMetalGpuBackendActive()
{
    return CVarDragonMetalFXExecutionBackend.GetValueOnAnyThread() == 0;
}

static void InspectTemporalScalerBackend(
    id<MTLFXTemporalScaler> Scaler,
    FString& OutClassName,
    bool& bOutInspected,
    bool& bOutUseANE,
    bool& bOutHasAsyncQueue)
{
    OutClassName.Reset();
    bOutInspected = false;
    bOutUseANE = false;
    bOutHasAsyncQueue = false;
    if (!Scaler)
    {
        return;
    }
    Class Cls = object_getClass((id)Scaler);
    if (!Cls)
    {
        return;
    }
    const char* RawClsName = class_getName(Cls);
    if (RawClsName)
    {
        OutClassName = UTF8_TO_TCHAR(RawClsName);
    }
    if (OutClassName == TEXT("_MFXTemporalScalingEffectBBR") ||
        OutClassName == TEXT("_MFXTemporalScalingEffectNRS"))
    {
        // Pure Metal 3 Compute/Tile temporal scalers contain zero MPSGraph, zero ANE, and zero async GCD queues.
        bOutInspected = true;
        bOutUseANE = false;
        bOutHasAsyncQueue = false;
        return;
    }
    Ivar UseANEIvar = class_getInstanceVariable(Cls, "_useANE");
    if (UseANEIvar)
    {
        const char* Enc = ivar_getTypeEncoding(UseANEIvar);
        if (Enc && (Enc[0] == 'B' || Enc[0] == 'c' || Enc[0] == 'C'))
        {
            const uint8* BasePtr = reinterpret_cast<const uint8*>(DRAGON_OBJC_BRIDGE(const void*, Scaler));
            bOutUseANE = (*(BasePtr + ivar_getOffset(UseANEIvar)) != 0);
            bOutInspected = true;
        }
    }
    Ivar AsyncQueueIvar = class_getInstanceVariable(Cls, "_asyncQueue");
    if (AsyncQueueIvar)
    {
        const char* Enc = ivar_getTypeEncoding(AsyncQueueIvar);
        if (Enc && Enc[0] == '@')
        {
            id QueueObj = object_getIvar((id)Scaler, AsyncQueueIvar);
            bOutHasAsyncQueue = (QueueObj != nil);
            bOutInspected = true;
        }
    }
}

static bool ValidateMetalTextureForMetalFX(
    id<MTLTexture> Tex,
    NSUInteger MinW,
    NSUInteger MinH,
    MTLPixelFormat ExpectedFmt,
    MTLTextureUsage RequiredUsage,
    const TCHAR* DebugLabel,
    FString& OutReason)
{
    if (!Tex)
    {
        OutReason = FString::Printf(TEXT("%s_nil"), DebugLabel);
        return false;
    }
    if (Tex.storageMode != MTLStorageModePrivate)
    {
        OutReason = FString::Printf(TEXT("%s_not_private_storage_%lu"), DebugLabel, (unsigned long)Tex.storageMode);
        return false;
    }
    if (Tex.width < MinW || Tex.height < MinH)
    {
        OutReason = FString::Printf(TEXT("%s_too_small_%lux%lu_need_%lux%lu"),
            DebugLabel, (unsigned long)Tex.width, (unsigned long)Tex.height, (unsigned long)MinW, (unsigned long)MinH);
        return false;
    }
    if (ExpectedFmt != MTLPixelFormatInvalid && Tex.pixelFormat != ExpectedFmt)
    {
        OutReason = FString::Printf(TEXT("%s_format_mismatch_%lu_expected_%lu"),
            DebugLabel, (unsigned long)Tex.pixelFormat, (unsigned long)ExpectedFmt);
        return false;
    }
    if ((Tex.usage & RequiredUsage) != RequiredUsage)
    {
        OutReason = FString::Printf(TEXT("%s_missing_usage_0x%lx_need_0x%lx"),
            DebugLabel, (unsigned long)Tex.usage, (unsigned long)RequiredUsage);
        return false;
    }
    return true;
}

struct FPrepareParamsMSL
{
    FVector4f ClipToPrevCol0{0.f, 0.f, 0.f, 0.f};
    FVector4f ClipToPrevCol1{0.f, 0.f, 0.f, 0.f};
    FVector4f ClipToPrevCol2{0.f, 0.f, 0.f, 0.f};
    FVector4f ClipToPrevCol3{0.f, 0.f, 0.f, 0.f};
    uint32 InputWidth = 0;
    uint32 InputHeight = 0;
    uint32 ColorMinX = 0;
    uint32 ColorMinY = 0;
    uint32 DepthMinX = 0;
    uint32 DepthMinY = 0;
    uint32 VelMinX = 0;
    uint32 VelMinY = 0;
    uint32 HasVelocity = 0;
    uint32 CopyColor = 0;
    uint32 HasEyeAdaptation = 0;
    float FallbackExposure = 1.0f;
};

struct FCopyScene3DParamsMSL
{
    uint32 SrcMinX = 0;
    uint32 SrcMinY = 0;
    uint32 SrcWidth = 0;
    uint32 SrcHeight = 0;
    uint32 DstWidth = 0;
    uint32 DstHeight = 0;
    uint32 Pad0 = 0;
    uint32 Pad1 = 0;
};

struct FSharpenCASParamsMSL
{
    uint32 Width = 0;
    uint32 Height = 0;
    float Sharpness = 0.45f;
    float PreExposure = 1.0f;
    float InvPreExposure = 1.0f;
    float Pad0 = 0.0f;
    float Pad1 = 0.0f;
    float Pad2 = 0.0f;
};

static NSString* const GDragonMetalFXMSLSource = @R"MSL(
#include <metal_stdlib>
using namespace metal;

struct PrepareParams {
    float4 clipToPrevCol0;
    float4 clipToPrevCol1;
    float4 clipToPrevCol2;
    float4 clipToPrevCol3;
    uint inputWidth;
    uint inputHeight;
    uint colorMinX;
    uint colorMinY;
    uint depthMinX;
    uint depthMinY;
    uint velMinX;
    uint velMinY;
    uint hasVelocity;
    uint copyColor;
    uint hasEyeAdaptation;
    float fallbackExposure;
};

struct CopyScene3DParams {
    uint srcMinX;
    uint srcMinY;
    uint srcWidth;
    uint srcHeight;
    uint dstWidth;
    uint dstHeight;
    uint pad0;
    uint pad1;
};

struct SharpenCASParams {
    uint width;
    uint height;
    float sharpness;
    float preExposure;
    float invPreExposure;
    float pad0;
    float pad1;
    float pad2;
};

inline float2 DecodeUEVelocity(float4 encodedV) {
    const float invDiv = 1.0f / (0.499f * 0.5f);
    float2 v = encodedV.xy * invDiv - (32767.0f / 65535.0f) * invDiv;
    // SF_METAL_SM6 uses VELOCITY_ENCODE_GAMMA == 1
    v = (v * abs(v)) * 0.5f;
    return v;
}

inline int2 ClampRect(int2 p, int2 rectMin, int2 rectMax) {
    return clamp(p, rectMin, rectMax);
}

inline half4 SanitizeHDRSceneColor(float4 c) {
    float3 rgb = select(float3(0.0f), c.xyz, isfinite(c.xyz));
    rgb = clamp(rgb, float3(0.0f), float3(65000.0f));
    float a = isfinite(c.w) ? clamp(c.w, 0.0f, 65000.0f) : 1.0f;
    return half4(half3(rgb), half(a));
}

inline half ComputeSafeExposureHalf(texture2d<float, access::read> eyeAdaptation, uint hasEyeAdaptation, float fallbackExposure) {
    float expVal = (isfinite(fallbackExposure) && fallbackExposure > 0.0f) ? fallbackExposure : 1.0f;
    if (hasEyeAdaptation != 0u) {
        const float sampled = eyeAdaptation.read(uint2(0u, 0u)).x;
        if (isfinite(sampled) && sampled > 0.0f) {
            expVal = sampled;
        }
    }
    expVal = clamp(expVal, 6.10352e-5f, 65000.0f);
    return half(expVal);
}

kernel void DragonPrepareMetalFXInputsDepth(
    depth2d<float, access::read> sceneDepth [[texture(0)]],
    texture2d<float, access::read> sceneVel [[texture(1)]],
    texture2d<float, access::read> sceneColor [[texture(2)]],
    texture2d<float, access::write> outDepth [[texture(3)]],
    texture2d<half, access::write> outMotion [[texture(4)]],
    texture2d<half, access::write> outColor [[texture(5)]],
    texture2d<float, access::read> eyeAdaptation [[texture(6)]],
    texture2d<half, access::write> outExposure [[texture(7)]],
    constant PrepareParams& params [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= params.inputWidth || tid.y >= params.inputHeight) {
        return;
    }

    const int2 dMin = int2(int(params.depthMinX), int(params.depthMinY));
    const int2 dMax = dMin + int2(int(params.inputWidth) - 1, int(params.inputHeight) - 1);
    const int2 dCenterPos = dMin + int2(tid);

    const float centerDepthRaw = sceneDepth.read(uint2(dCenterPos));
    const float centerDepth = isfinite(centerDepthRaw) ? clamp(centerDepthRaw, 0.0f, 1.0f) : 0.0f;
    outDepth.write(float4(centerDepth, 0.0f, 0.0f, 1.0f), tid);

    // 3x3 cross dilation to foreground (reversed-Z: larger depth is closer).
    int2 bestOffset = int2(0, 0);
    float bestDepth = centerDepth;
    const int2 offsets[4] = { int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1) };
    for (int i = 0; i < 4; ++i) {
        int2 samplePos = ClampRect(dCenterPos + offsets[i], dMin, dMax);
        float dRaw = sceneDepth.read(uint2(samplePos));
        float d = isfinite(dRaw) ? clamp(dRaw, 0.0f, 1.0f) : 0.0f;
        if (d > bestDepth) {
            bestDepth = d;
            bestOffset = samplePos - dCenterPos;
        }
    }

    const float2 uv = (float2(tid) + 0.5f) / float2(float(params.inputWidth), float(params.inputHeight));
    const float2 screenPos = float2(2.0f * uv.x - 1.0f, 1.0f - 2.0f * uv.y);
    const float4 thisClip = float4(screenPos, bestDepth, 1.0f);
    const float4 prevClip = float4(
        dot(thisClip, params.clipToPrevCol0),
        dot(thisClip, params.clipToPrevCol1),
        dot(thisClip, params.clipToPrevCol2),
        dot(thisClip, params.clipToPrevCol3));
    const float invW = 1.0f / max(abs(prevClip.w), 1e-6f);
    const float2 prevScreen = prevClip.xy * (prevClip.w < 0.0f ? -invW : invW);
    float2 vel = screenPos - prevScreen;

    if (params.hasVelocity != 0u) {
        const int2 vMin = int2(int(params.velMinX), int(params.velMinY));
        const int2 vMax = vMin + int2(int(params.inputWidth) - 1, int(params.inputHeight) - 1);
        const int2 vPos = ClampRect(vMin + int2(tid) + bestOffset, vMin, vMax);
        const float4 enc = sceneVel.read(uint2(vPos));
        if (isfinite(enc.x) && isfinite(enc.y) && enc.x > 0.0f) {
            vel = DecodeUEVelocity(enc);
        }
    }

    // Convert UE NDC velocity (ScreenPos - PrevScreen, +Y up) to MetalFX pixel offset (PrevPixel - CurPixel, +Y down).
    float2 motionPixels = float2(
        -0.5f * vel.x * float(params.inputWidth),
         0.5f * vel.y * float(params.inputHeight));
    motionPixels = select(float2(0.0f), clamp(motionPixels, float2(-16384.0f), float2(16384.0f)), isfinite(motionPixels));
    outMotion.write(half4(half2(motionPixels), half(0.0), half(0.0)), tid);

    if (params.copyColor != 0u) {
        const uint2 cPos = uint2(params.colorMinX + tid.x, params.colorMinY + tid.y);
        outColor.write(SanitizeHDRSceneColor(sceneColor.read(cPos)), tid);
        if (tid.x == 0u && tid.y == 0u) {
            const half expH = ComputeSafeExposureHalf(eyeAdaptation, params.hasEyeAdaptation, params.fallbackExposure);
            outExposure.write(half4(expH, half(0.0), half(0.0), half(1.0)), uint2(0u, 0u));
        }
    }
}

kernel void DragonPrepareMetalFXInputsFloat(
    texture2d<float, access::read> sceneDepth [[texture(0)]],
    texture2d<float, access::read> sceneVel [[texture(1)]],
    texture2d<float, access::read> sceneColor [[texture(2)]],
    texture2d<float, access::write> outDepth [[texture(3)]],
    texture2d<half, access::write> outMotion [[texture(4)]],
    texture2d<half, access::write> outColor [[texture(5)]],
    texture2d<float, access::read> eyeAdaptation [[texture(6)]],
    texture2d<half, access::write> outExposure [[texture(7)]],
    constant PrepareParams& params [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= params.inputWidth || tid.y >= params.inputHeight) {
        return;
    }

    const int2 dMin = int2(int(params.depthMinX), int(params.depthMinY));
    const int2 dMax = dMin + int2(int(params.inputWidth) - 1, int(params.inputHeight) - 1);
    const int2 dCenterPos = dMin + int2(tid);

    const float centerDepthRaw = sceneDepth.read(uint2(dCenterPos)).x;
    const float centerDepth = isfinite(centerDepthRaw) ? clamp(centerDepthRaw, 0.0f, 1.0f) : 0.0f;
    outDepth.write(float4(centerDepth, 0.0f, 0.0f, 1.0f), tid);

    int2 bestOffset = int2(0, 0);
    float bestDepth = centerDepth;
    const int2 offsets[4] = { int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1) };
    for (int i = 0; i < 4; ++i) {
        int2 samplePos = ClampRect(dCenterPos + offsets[i], dMin, dMax);
        float dRaw = sceneDepth.read(uint2(samplePos)).x;
        float d = isfinite(dRaw) ? clamp(dRaw, 0.0f, 1.0f) : 0.0f;
        if (d > bestDepth) {
            bestDepth = d;
            bestOffset = samplePos - dCenterPos;
        }
    }

    const float2 uv = (float2(tid) + 0.5f) / float2(float(params.inputWidth), float(params.inputHeight));
    const float2 screenPos = float2(2.0f * uv.x - 1.0f, 1.0f - 2.0f * uv.y);
    const float4 thisClip = float4(screenPos, bestDepth, 1.0f);
    const float4 prevClip = float4(
        dot(thisClip, params.clipToPrevCol0),
        dot(thisClip, params.clipToPrevCol1),
        dot(thisClip, params.clipToPrevCol2),
        dot(thisClip, params.clipToPrevCol3));
    const float invW = 1.0f / max(abs(prevClip.w), 1e-6f);
    const float2 prevScreen = prevClip.xy * (prevClip.w < 0.0f ? -invW : invW);
    float2 vel = screenPos - prevScreen;

    if (params.hasVelocity != 0u) {
        const int2 vMin = int2(int(params.velMinX), int(params.velMinY));
        const int2 vMax = vMin + int2(int(params.inputWidth) - 1, int(params.inputHeight) - 1);
        const int2 vPos = ClampRect(vMin + int2(tid) + bestOffset, vMin, vMax);
        const float4 enc = sceneVel.read(uint2(vPos));
        if (isfinite(enc.x) && isfinite(enc.y) && enc.x > 0.0f) {
            vel = DecodeUEVelocity(enc);
        }
    }

    float2 motionPixels = float2(
        -0.5f * vel.x * float(params.inputWidth),
         0.5f * vel.y * float(params.inputHeight));
    motionPixels = select(float2(0.0f), clamp(motionPixels, float2(-16384.0f), float2(16384.0f)), isfinite(motionPixels));
    outMotion.write(half4(half2(motionPixels), half(0.0), half(0.0)), tid);

    if (params.copyColor != 0u) {
        const uint2 cPos = uint2(params.colorMinX + tid.x, params.colorMinY + tid.y);
        outColor.write(SanitizeHDRSceneColor(sceneColor.read(cPos)), tid);
        if (tid.x == 0u && tid.y == 0u) {
            const half expH = ComputeSafeExposureHalf(eyeAdaptation, params.hasEyeAdaptation, params.fallbackExposure);
            outExposure.write(half4(expH, half(0.0), half(0.0), half(1.0)), uint2(0u, 0u));
        }
    }
}

kernel void DragonCopyScene3DCS(
    texture2d<float, access::sample> srcTex [[texture(0)]],
    texture2d<float, access::write> dstTex [[texture(1)]],
    constant CopyScene3DParams& params [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= params.dstWidth || tid.y >= params.dstHeight) {
        return;
    }
    constexpr sampler linSampler(coord::pixel, address::clamp_to_edge, filter::linear);
    const float2 scale = float2(float(params.srcWidth) / float(max(params.dstWidth, 1u)),
                                float(params.srcHeight) / float(max(params.dstHeight, 1u)));
    const float2 srcCoord = float2(float(params.srcMinX), float(params.srcMinY)) + (float2(tid) + 0.5f) * scale;
    float4 c = srcTex.sample(linSampler, srcCoord);
    c = select(float4(0.0f, 0.0f, 0.0f, 1.0f), c, isfinite(c));
    c.w = 1.0f;
    dstTex.write(saturate(c), tid);
}

kernel void DragonUpscaleFallbackHDRCS(
    texture2d<float, access::read> srcTex [[texture(0)]],
    texture2d<float, access::write> dstTex [[texture(1)]],
    constant CopyScene3DParams& params [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= params.dstWidth || tid.y >= params.dstHeight) {
        return;
    }
    const float2 uv = (float2(tid) + 0.5f) / float2(float(max(params.dstWidth, 1u)), float(max(params.dstHeight, 1u)));
    const float2 srcPos = uv * float2(float(max(params.srcWidth, 1u)), float(max(params.srcHeight, 1u))) - 0.5f;
    const int2 base = int2(floor(srcPos));
    const float2 frac = srcPos - float2(base);
    const int2 sMin = int2(int(params.srcMinX), int(params.srcMinY));
    const int2 sMax = sMin + int2(max(int(params.srcWidth) - 1, 0), max(int(params.srcHeight) - 1, 0));

    const float4 c00 = float4(SanitizeHDRSceneColor(srcTex.read(uint2(ClampRect(base + sMin, sMin, sMax)))));
    const float4 c10 = float4(SanitizeHDRSceneColor(srcTex.read(uint2(ClampRect(base + int2(1, 0) + sMin, sMin, sMax)))));
    const float4 c01 = float4(SanitizeHDRSceneColor(srcTex.read(uint2(ClampRect(base + int2(0, 1) + sMin, sMin, sMax)))));
    const float4 c11 = float4(SanitizeHDRSceneColor(srcTex.read(uint2(ClampRect(base + int2(1, 1) + sMin, sMin, sMax)))));
    const float4 topRow = mix(c00, c10, frac.x);
    const float4 botRow = mix(c01, c11, frac.x);
    dstTex.write(mix(topRow, botRow, frac.y), tid);
}

inline half3 DragonToPerceptualHalf(float3 hdr, float preExp) {
    float3 x = clamp(max(hdr, float3(0.0f)) * preExp, float3(0.0f), float3(65000.0f));
    return half3(x / (1.0f + x));
}

inline float3 DragonFromPerceptualHalf(half3 p, float invPreExp) {
    float3 clamped = clamp(float3(p), float3(0.0f), float3(1.0f - 1e-5f));
    return (clamped / (1.0f - clamped)) * invPreExp;
}

kernel void DragonSharpenCASCS(
    texture2d<float, access::read> srcTex [[texture(0)]],
    texture2d<float, access::write> dstTex [[texture(1)]],
    constant SharpenCASParams& params [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= params.width || tid.y >= params.height) {
        return;
    }
    const uint maxX = params.width - 1u;
    const uint maxY = params.height - 1u;
    const float4 center4 = srcTex.read(tid);
    const half3 e = DragonToPerceptualHalf(center4.xyz, params.preExposure);
    const half3 b = DragonToPerceptualHalf(srcTex.read(uint2(tid.x, tid.y > 0u ? tid.y - 1u : 0u)).xyz, params.preExposure);
    const half3 h = DragonToPerceptualHalf(srcTex.read(uint2(tid.x, min(tid.y + 1u, maxY))).xyz, params.preExposure);
    const half3 d = DragonToPerceptualHalf(srcTex.read(uint2(tid.x > 0u ? tid.x - 1u : 0u, tid.y)).xyz, params.preExposure);
    const half3 f = DragonToPerceptualHalf(srcTex.read(uint2(min(tid.x + 1u, maxX), tid.y)).xyz, params.preExposure);

    const half3 mnRGB = min(min(min(d, e), min(f, b)), h);
    const half3 mxRGB = max(max(max(d, e), max(f, b)), h);
    const half3 rcpMRGB = half(1.0h) / max(mxRGB, half3(1e-4h));
    const half3 ampRGB = sqrt(clamp(min(mnRGB, half(2.0h) - mxRGB) * rcpMRGB, half3(0.0h), half3(1.0h)));
    const half peak = half(-1.0f / mix(8.0f, 5.0f, clamp(params.sharpness, 0.0f, 1.0f)));
    const half3 wRGB = ampRGB * peak;
    const half3 rcpWeightRGB = half(1.0h) / (half(1.0h) + half(4.0h) * wRGB);
    const half3 outP = clamp(((b + d + f + h) * wRGB + e) * rcpWeightRGB, mnRGB, mxRGB);
    const float3 outHDR = DragonFromPerceptualHalf(outP, params.invPreExposure);
    dstTex.write(float4(outHDR, center4.w), tid);
}

kernel void DragonHeavyLoadSelfTestCS(
    device uint* outBuf [[buffer(0)]],
    constant uint& spinIters [[buffer(1)]],
    uint tid [[thread_position_in_grid]])
{
    uint v = tid ^ 0x9e3779b9u;
    for (uint i = 0u; i < spinIters; ++i) {
        v = (v ^ (v >> 16u)) * 0x45d9f3bu + i;
    }
    if (tid == 0u) {
        outBuf[0] = v;
    }
}

struct UiSelfTestParams {
    uint inWidth;
    uint inHeight;
    uint outWidth;
    uint outHeight;
    uint frameIndex;
    float bgStepPx;
    float orbStepPx;
    uint pad0;
};

kernel void DragonSynthUiTest3DCS(
    texture2d<half, access::write> outColorHDR [[texture(0)]],
    texture2d<float, access::write> outDepth [[texture(1)]],
    texture2d<half, access::write> outMotion [[texture(2)]],
    texture2d<half, access::write> outExp [[texture(3)]],
    constant UiSelfTestParams& p [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= p.inWidth || tid.y >= p.inHeight) {
        return;
    }
    if (tid.x == 0u && tid.y == 0u) {
        outExp.write(half4(half(1.0h), half(0.0h), half(0.0h), half(1.0h)), uint2(0u, 0u));
    }

    const float fx = float(tid.x) + 0.5f;
    const float fy = float(tid.y) + 0.5f;
    const float scrollX = float(p.frameIndex) * p.bgStepPx;
    const float wave = 0.5f + 0.5f * sin((fx - scrollX) * 0.075f + sin(fy * 0.045f) * 1.4f);
    // Warm volcanic lava background (R >> G >> B) matching Ch10_TacticalMap lava palette.
    float3 hdr = mix(float3(0.18f, 0.05f, 0.02f), float3(1.15f, 0.34f, 0.03f), wave);
    float depth = 0.25f;
    float2 motion = float2(-p.bgStepPx, 0.0f);

    // High-contrast moving HDR emissive spell orb to verify _MFXTemporalScalingEffectBBR (0x10004) stability.
    const float orbPeriod = max(float(p.inWidth) - 96.0f, 64.0f);
    const float orbCenterX = 48.0f + fmod(float(p.frameIndex) * p.orbStepPx, orbPeriod);
    const float orbCenterY = float(p.inHeight) * 0.50f;
    const float prevOrbCenterX = 48.0f + fmod(max(float(int(p.frameIndex) - 1), 0.0f) * p.orbStepPx, orbPeriod);
    const float2 dOrb = float2(fx - orbCenterX, fy - orbCenterY);
    const float r2 = dot(dOrb, dOrb);
    const float orbRadius = 22.0f;
    if (r2 < orbRadius * orbRadius) {
        const float falloff = exp(-r2 / (2.0f * 9.5f * 9.5f));
        hdr += float3(6.20f, 3.10f, 0.65f) * (0.35f + 0.65f * falloff);
        depth = 0.78f;
        motion = float2(prevOrbCenterX - orbCenterX, 0.0f);
    } else if (r2 < (orbRadius * 2.1f) * (orbRadius * 2.1f)) {
        // Translucent additive spell aura around the orb core (depth stays background, high contrast glow).
        const float aura = exp(-r2 / (2.0f * 16.0f * 16.0f));
        hdr += float3(2.40f, 1.05f, 0.22f) * aura;
    }

    outColorHDR.write(half4(half3(hdr), half(1.0h)), tid);
    outDepth.write(float4(depth, 0.0f, 0.0f, 1.0f), tid);
    outMotion.write(half4(half2(motion), half(0.0h), half(0.0h)), tid);
}

kernel void DragonTonemapUiTest3DCS(
    texture2d<float, access::sample> inUpscaledHDR [[texture(0)]],
    texture2d<float, access::write> outSharedBackBuffer [[texture(1)]],
    constant UiSelfTestParams& p [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= p.outWidth || tid.y >= p.outHeight) {
        return;
    }
    constexpr sampler linSamp(coord::normalized, address::clamp_to_edge, filter::linear);
    const float2 uv = (float2(tid) + 0.5f) / float2(float(p.outWidth), float(p.outHeight));
    const float3 hdr = max(inUpscaledHDR.sample(linSamp, uv).xyz, float3(0.0f));
    const float3 mapped = hdr / (1.0f + hdr);
    const float3 srgb = pow(clamp(mapped, float3(0.0f), float3(1.0f)), float3(1.0f / 2.2f));
    outSharedBackBuffer.write(float4(srgb, 1.0f), tid);
}

kernel void DragonDrawUiTestOverlayCS(
    texture2d<float, access::read> inBackBuffer3D [[texture(0)]],
    texture2d<float, access::write> outBackBufferWithUI [[texture(1)]],
    constant UiSelfTestParams& p [[buffer(0)]],
    uint2 tid [[thread_position_in_grid]])
{
    if (tid.x >= p.outWidth || tid.y >= p.outHeight) {
        return;
    }
    float3 col = inBackBuffer3D.read(tid).xyz;

    // 1) Top-right opaque turn banner box ("我方回合 第1回合"): [outW-220..outW-20, 16..80]
    const bool inTR = (tid.x + 220u >= p.outWidth && tid.x + 20u < p.outWidth && tid.y >= 16u && tid.y < 80u);
    if (inTR) {
        const uint lx = tid.x - (p.outWidth - 220u);
        const uint ly = tid.y - 16u;
        const bool isBorder = (lx < 3u || lx >= 197u || ly < 3u || ly >= 61u);
        const bool isGlyph = (lx >= 24u && lx < 176u && ly >= 18u && ly < 46u) &&
                             (((lx / 6u) % 2u == 0u) && ((ly / 5u) % 2u == 0u));
        if (isBorder) {
            col = float3(0.62f, 0.80f, 0.98f);
        } else if (isGlyph) {
            col = float3(0.95f, 0.96f, 0.99f);
        } else {
            col = float3(0.05f, 0.13f, 0.38f);
        }
    }

    // 2) Bottom-left semi-transparent terrain panel ("A +5% D +0%"): [20..220, outH-96..outH-16]
    const bool inBL = (tid.x >= 20u && tid.x < 220u && tid.y + 96u >= p.outHeight && tid.y + 16u < p.outHeight);
    if (inBL) {
        const uint lx = tid.x - 20u;
        const uint ly = tid.y - (p.outHeight - 96u);
        const bool isBorder = (lx < 3u || lx >= 197u || ly < 3u || ly >= 77u);
        const bool isGlyph = (lx >= 96u && lx < 184u && ((ly >= 16u && ly < 32u) || (ly >= 46u && ly < 62u))) &&
                             (((lx / 5u) % 2u == 0u));
        if (isBorder) {
            col = float3(0.58f, 0.78f, 0.98f);
        } else if (isGlyph) {
            col = float3(0.96f, 0.97f, 1.00f);
        } else {
            // Semi-transparent dark blue panel (alpha = 0.88) blended over lava background!
            col = mix(col, float3(0.04f, 0.11f, 0.34f), 0.88f);
        }
    }

    outBackBufferWithUI.write(float4(col, 1.0f), tid);
}
)MSL";

BEGIN_SHADER_PARAMETER_STRUCT(FDragonMetalFXTemporalPassParams, )
    RDG_TEXTURE_ACCESS(SceneColor, ERHIAccess::SRVCompute)
    RDG_TEXTURE_ACCESS(SceneDepth, ERHIAccess::SRVCompute)
    RDG_TEXTURE_ACCESS(SceneVelocity, ERHIAccess::SRVCompute)
    RDG_TEXTURE_ACCESS(EyeAdaptation, ERHIAccess::SRVCompute)
    RDG_TEXTURE_ACCESS(OutputTexture, ERHIAccess::UAVCompute)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FDragonMetalFXBeforeDOFPassParams, )
    RDG_TEXTURE_ACCESS(SceneDepth, ERHIAccess::SRVCompute)
    RDG_TEXTURE_ACCESS(SceneVelocity, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FDragonMetalFXTonemapCaptureParams, )
    RDG_TEXTURE_ACCESS(PostTonemapColor, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

class FDragonMetalFXHistory final : public UE::Renderer::Private::ITemporalUpscaler::IHistory
{
public:
    FMatrix PrevTranslatedWorldToClipNoAA = FMatrix::Identity;
    FVector PrevPreViewTranslation = FVector::ZeroVector;
    FIntPoint InputSize = FIntPoint::ZeroValue;
    FIntPoint OutputSize = FIntPoint::ZeroValue;
    uint64 ApproxBytes = 0;

    virtual const TCHAR* GetDebugName() const override
    {
        return GDragonMetalFXDebugName;
    }

    virtual uint64 GetGPUSizeBytes() const override
    {
        return ApproxBytes;
    }

    virtual void AddRef() const override
    {
        ++NumRefs;
    }

    virtual FReturnedRefCountValue Release() const override
    {
        const int32 Refs = --NumRefs;
        if (Refs == 0)
        {
            delete this;
        }
        return FReturnedRefCountValue{ uint32(Refs) };
    }

    virtual FReturnedRefCountValue GetRefCount() const override
    {
        return FReturnedRefCountValue{ uint32(NumRefs.load()) };
    }

private:
    mutable std::atomic<int32> NumRefs{0};
};

struct FPreparedFrameSlot
{
    id<MTLTexture> DepthTex = nil;
    id<MTLTexture> MotionTex = nil;
    id<MTLTexture> ColorTex = nil;
    id<MTLTexture> ExposureTex = nil;
    id<MTLTexture> TSRawOutTex = nil;
    NSUInteger PrepW = 0;
    NSUInteger PrepH = 0;
    NSUInteger TSRawW = 0;
    NSUInteger TSRawH = 0;
    MTLPixelFormat TSRawFmt = MTLPixelFormatInvalid;
    MTLTextureUsage TSRawUsage = MTLTextureUsageUnknown;
    uint64 RenderFrame = UINT64_MAX;
    bool bTemporalResetThisFrame = false;
};

struct FDeferredRetirementItem
{
    TObjCRetained<id> Object;
    uint64 RetireAfterTicket = 0;
};

struct FScalerPoolKey
{
    const void* DevPtr = nullptr;
    uint32 InW = 0;
    uint32 InH = 0;
    uint32 OutW = 0;
    uint32 OutH = 0;
    uint32 ColorFmt = 0;
    uint32 OutFmt = 0;
    bool bAutoExposure = false;

    bool operator==(const FScalerPoolKey& Other) const
    {
        return DevPtr == Other.DevPtr &&
               InW == Other.InW &&
               InH == Other.InH &&
               OutW == Other.OutW &&
               OutH == Other.OutH &&
               ColorFmt == Other.ColorFmt &&
               OutFmt == Other.OutFmt &&
               bAutoExposure == Other.bAutoExposure;
    }
};

FORCEINLINE uint32 GetTypeHash(const FScalerPoolKey& Key)
{
    uint32 H = PointerHash(Key.DevPtr);
    H = HashCombineFast(H, Key.InW);
    H = HashCombineFast(H, Key.InH);
    H = HashCombineFast(H, Key.OutW);
    H = HashCombineFast(H, Key.OutH);
    H = HashCombineFast(H, Key.ColorFmt);
    H = HashCombineFast(H, Key.OutFmt);
    H = HashCombineFast(H, Key.bAutoExposure ? 1u : 0u);
    return H;
}

// Clear external nullable texture bindings before parking a scaler in PersistentScalerPool
// so idle pooled scalers retain ZERO external RDG or intermediate GPU textures (leave internal fence intact).
static void DetachTemporalScalerBindings(id<MTLFXTemporalScaler> TS)
{
    if (!TS)
    {
        return;
    }
    TS.colorTexture = nil;
    TS.depthTexture = nil;
    TS.motionTexture = nil;
    TS.exposureTexture = nil;
    TS.reactiveMaskTexture = nil;
    TS.outputTexture = nil;
    TS.reset = YES;
}

// 3-slot FIFO paired presentation scheduler aligned with Apple WWDC25 PresentThread:
// guarantees strict 1:1 (InterpolatedFrame, RealFrame) FIFO delivery without ever cancelling
// an unpresented real frame when the next CPU/RHI frame arrives early under heavy GPU load.
class FDragonMetalFXPresentPacer
{
public:
    static constexpr int32 kSlotCount = 3;
    static constexpr uintptr_t kWakeUserIdent = 99u;

    struct FSlotLease
    {
        FDragonMetalFXPresentPacer* Owner = nullptr;
        int32 SlotIndex = -1;
        FKeepAliveBagRef KeepAlive;

        FSlotLease(FDragonMetalFXPresentPacer* InOwner, int32 InSlotIndex, const FKeepAliveBagRef& InKeepAlive)
            : Owner(InOwner)
            , SlotIndex(InSlotIndex)
            , KeepAlive(InKeepAlive)
        {
        }

        FSlotLease(const FSlotLease&) = delete;
        FSlotLease& operator=(const FSlotLease&) = delete;

        ~FSlotLease()
        {
            if (Owner && SlotIndex >= 0 && SlotIndex < kSlotCount)
            {
                Owner->ReleaseSlotLease(SlotIndex);
            }
        }
    };

    using FSlotLeasePtr = TSharedPtr<FSlotLease, ESPMode::ThreadSafe>;

    struct FPairedWorkItem
    {
        int32 SlotIndex = 0;
        uint32 SequenceIndex = 0;
        uint64 GpuReadyVal = 0;
        uint64 PaceMidVal = 0;
        uint64 PaceRealVal = 0;
        uint64 ItemEpoch = 0;
        double FrameDtSec = 1.0 / 60.0;
        double MinPresentDurationSec = 0.0;
        NSUInteger HostW = 0;
        NSUInteger HostH = 0;
        MTLPixelFormat HostFmt = MTLPixelFormatInvalid;
        NSUInteger OutMinX = 0;
        NSUInteger OutMinY = 0;
        NSUInteger InterpW = 0;
        NSUInteger InterpH = 0;
        bool bStandaloneLayer = false;
        bool bRealOnly = false;
        TObjCRetained<CAMetalLayer*> LayerRef;
        TObjCRetained<id<MTLTexture>> InterpTexRef;
        TObjCRetained<id<MTLTexture>> RealTexRef;
        FSlotLeasePtr Lease;
    };

    struct FPaceTickItem
    {
        uint64 PaceMidVal = 0;
        uint64 PaceRealVal = 0;
        uint64 ItemEpoch = 0;
        double FrameDtSec = 1.0 / 60.0;
        bool bRealOnly = false;
    };

    TFunction<bool(const FPairedWorkItem&)> CanPresentCallback;
    TFunction<void()> OnScheduledVisibleCallback;
    TFunction<void(id<MTLDrawable>, bool /*bIntermediate*/, uint32 /*SeqIdx*/)> OnDrawablePresentedCallback;
    TFunction<uint64()> RegisterTicketCallback;
    TFunction<void(uint64)> CompleteTicketCallback;
    TFunction<void()> OnDrawableAcquireSkippedCallback;

    std::atomic<int32> SlotsInFlight{0};
    std::atomic<int32> PresentCmdsInFlight{0};
    std::atomic<bool> bPresentWorkerBusy{false};
    std::atomic<uint64> CurrentEpoch{1};

    std::atomic<uint64> PairedEnqueued{0};
    std::atomic<uint64> PairedCompleted{0};
    std::atomic<uint64> SubmittedInterpolatedDrawables{0};
    std::atomic<uint64> CompletedRealDrawables{0};
    std::atomic<uint64> EpochAborts{0};
    std::atomic<uint64> BackpressureDrops{0};

    ~FDragonMetalFXPresentPacer()
    {
        ShutdownAndRelease();
    }

    id<MTLCommandQueue> GetPresentQueue() const { return PresentQueue; }
    id<MTLSharedEvent> GetGpuReadyEvent() const { return GpuReadyEvent; }

    bool EnsureStarted(id<MTLDevice> InDevice)
    {
        if (!InDevice)
        {
            return false;
        }
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            if (bWorkersRunning && PacerDevice == InDevice && PresentQueue && GpuReadyEvent && PaceGateEvent && KQueueFd >= 0)
            {
                return true;
            }
        }

        ShutdownAndRelease();

        id<MTLCommandQueue> NewQueue = [InDevice newCommandQueueWithMaxCommandBufferCount:32];
        id<MTLSharedEvent> NewGpuReady = [InDevice newSharedEvent];
        id<MTLSharedEvent> NewPaceGate = [InDevice newSharedEvent];
        const int NewKq = kqueue();
        if (!NewQueue || !NewGpuReady || !NewPaceGate || NewKq < 0)
        {
            if (NewKq >= 0)
            {
                close(NewKq);
            }
            DRAGON_OBJC_RELEASE(NewPaceGate);
            DRAGON_OBJC_RELEASE(NewGpuReady);
            DRAGON_OBJC_RELEASE(NewQueue);
            return false;
        }

        NewQueue.label = @"DragonMetalFX.PacedPresentQueue";
        {
            struct kevent64_s RegUser{};
            EV_SET64(&RegUser, kWakeUserIdent, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, 0, 0, 0);
            kevent64(NewKq, &RegUser, 1, nullptr, 0, 0, nullptr);
        }

        mach_timebase_info(&TimebaseInfo);
        if (TimebaseInfo.numer == 0 || TimebaseInfo.denom == 0)
        {
            TimebaseInfo.numer = 1;
            TimebaseInfo.denom = 1;
        }

        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            PacerDevice = InDevice;
            PresentQueue = NewQueue;
            GpuReadyEvent = NewGpuReady;
            PaceGateEvent = NewPaceGate;
            KQueueFd = NewKq;
            bStopRequested = false;
            bWorkersRunning = true;
            WriteCursor = 0;
            NextGpuReadyVal = 0;
            NextPaceVal = 0;
            for (int32 Idx = 0; Idx < kSlotCount; ++Idx)
            {
                bSlotBusy[Idx] = false;
            }
            SlotsInFlight.store(0, std::memory_order_release);
            bPresentWorkerBusy.store(false, std::memory_order_release);
        }

        PacingWorker = std::thread(&FDragonMetalFXPresentPacer::PacingWorkerMain, this);
        PresentWorker = std::thread(&FDragonMetalFXPresentPacer::PresentWorkerMain, this);
        return true;
    }

    int32 PickNonBusySlotUnlocked() const
    {
        for (int32 Offset = 0; Offset < kSlotCount; ++Offset)
        {
            const int32 Cand = (WriteCursor + Offset) % kSlotCount;
            if (!bSlotBusy[Cand])
            {
                return Cand;
            }
        }
        return WriteCursor % kSlotCount;
    }

    int32 PickAvailableSlotForOffscreen()
    {
        std::lock_guard<std::mutex> Lock(PacerMutex);
        const int32 Chosen = PickNonBusySlotUnlocked();
        WriteCursor = (Chosen + 1) % kSlotCount;
        return Chosen;
    }

    bool AcquireSlotWithBackpressure(
        int32 MaxInFlightSlots,
        double MaxWaitSec,
        const FKeepAliveBagRef& InKeepAlive,
        int32& OutSlotIndex,
        uint64& OutGpuReadyVal,
        uint64& OutPaceMidVal,
        uint64& OutPaceRealVal,
        uint64& OutEpoch,
        FSlotLeasePtr& OutLease)
    {
        std::unique_lock<std::mutex> Lock(PacerMutex);
        if (!bWorkersRunning || bStopRequested)
        {
            return false;
        }

        const int32 ClampedMax = FMath::Clamp(MaxInFlightSlots, 1, kSlotCount - 1);
        const int32 CandSlot = WriteCursor % kSlotCount;
        if (SlotsInFlight.load(std::memory_order_acquire) >= ClampedMax || bSlotBusy[CandSlot])
        {
            const auto WaitDur = std::chrono::duration<double>(FMath::Max(0.001, MaxWaitSec));
            ScheduleCV.wait_for(Lock, WaitDur, [&]() {
                return bStopRequested ||
                       (SlotsInFlight.load(std::memory_order_acquire) < ClampedMax && !bSlotBusy[CandSlot]);
            });
        }

        if (bStopRequested || bSlotBusy[CandSlot] || SlotsInFlight.load(std::memory_order_acquire) >= kSlotCount)
        {
            BackpressureDrops.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        WriteCursor = (CandSlot + 1) % kSlotCount;
        bSlotBusy[CandSlot] = true;
        SlotsInFlight.fetch_add(1, std::memory_order_acq_rel);

        OutSlotIndex = CandSlot;
        OutGpuReadyVal = ++NextGpuReadyVal;
        OutPaceMidVal = ++NextPaceVal;
        OutPaceRealVal = ++NextPaceVal;
        OutEpoch = CurrentEpoch.load(std::memory_order_acquire);
        OutLease = MakeShared<FSlotLease, ESPMode::ThreadSafe>(this, CandSlot, InKeepAlive);
        return true;
    }

    void NotifyRenderFrameGpuCompleted(
        uint64 InPaceMidVal,
        uint64 InPaceRealVal,
        uint64 InEpoch,
        double InFrameDtSec,
        bool bInRealOnly = false)
    {
        if (InEpoch != CurrentEpoch.load(std::memory_order_acquire))
        {
            ForceAdvanceGatesTo(0, InPaceRealVal);
            return;
        }
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            if (!bWorkersRunning || bStopRequested)
            {
                return;
            }
            PaceQueue.push_back(FPaceTickItem{ InPaceMidVal, InPaceRealVal, InEpoch, InFrameDtSec, bInRealOnly });
        }
        PaceCV.notify_one();
    }

    void ForceAdvanceGatesTo(uint64 MinGpuVal, uint64 MinPaceVal)
    {
        if (GpuReadyEvent && MinGpuVal > 0 && GpuReadyEvent.signaledValue < MinGpuVal)
        {
            GpuReadyEvent.signaledValue = MinGpuVal;
        }
        if (PaceGateEvent && MinPaceVal > 0 && PaceGateEvent.signaledValue < MinPaceVal)
        {
            PaceGateEvent.signaledValue = MinPaceVal;
        }
    }

    void EnqueuePairedPresent(FPairedWorkItem&& InItem)
    {
        bool bAccepted = false;
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            if (bWorkersRunning && !bStopRequested && InItem.ItemEpoch == CurrentEpoch.load(std::memory_order_acquire))
            {
                PresentWorkQueue.push_back(MoveTemp(InItem));
                bAccepted = true;
            }
        }
        if (bAccepted)
        {
            PairedEnqueued.fetch_add(1, std::memory_order_relaxed);
            PresentCV.notify_one();
        }
        else
        {
            EpochAborts.fetch_add(1, std::memory_order_relaxed);
            // InItem destructs outside PacerMutex, releasing its FSlotLease cleanly.
        }
    }

    void InvalidateEpoch(bool bDrainGpuQueue)
    {
        std::deque<FPairedWorkItem> DroppedPresentItems;
        std::deque<FPaceTickItem> DroppedPaceItems;
        uint64 FlushGpuVal = 0;
        uint64 FlushPaceVal = 0;
        id<MTLCommandQueue> QueueForDrain = nil;
        bool bWasRunning = false;

        CurrentEpoch.fetch_add(1, std::memory_order_acq_rel);
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            PresentWorkQueue.swap(DroppedPresentItems);
            PaceQueue.swap(DroppedPaceItems);
            FlushGpuVal = NextGpuReadyVal;
            FlushPaceVal = NextPaceVal;
            bWasRunning = bWorkersRunning;
            if (bDrainGpuQueue && PresentQueue)
            {
                QueueForDrain = DRAGON_OBJC_RETAIN(PresentQueue);
            }
        }

        if (!DroppedPresentItems.empty())
        {
            EpochAborts.fetch_add(uint64(DroppedPresentItems.size()), std::memory_order_relaxed);
        }
        // Destroy dropped items outside PacerMutex so ~FSlotLease never re-enters PacerMutex!
        DroppedPresentItems.clear();
        DroppedPaceItems.clear();

        ForceAdvanceGatesTo(FlushGpuVal, FlushPaceVal);
        TriggerKQueueWake();
        PresentCV.notify_all();
        PaceCV.notify_all();
        ScheduleCV.notify_all();

        if (bDrainGpuQueue && bWasRunning)
        {
            {
                std::unique_lock<std::mutex> Lock(PacerMutex);
                ScheduleCV.wait_for(Lock, std::chrono::milliseconds(500), [&]() {
                    return PresentWorkQueue.empty() && !bPresentWorkerBusy.load(std::memory_order_acquire);
                });
            }
            // Re-flush gates in case PresentWorker committed one final command buffer right as Epoch changed.
            {
                std::lock_guard<std::mutex> Lock(PacerMutex);
                FlushGpuVal = NextGpuReadyVal;
                FlushPaceVal = NextPaceVal;
            }
            ForceAdvanceGatesTo(FlushGpuVal, FlushPaceVal);

            if (QueueForDrain)
            {
                id<MTLCommandBuffer> DrainBuf = [QueueForDrain commandBuffer];
                if (DrainBuf)
                {
                    DrainBuf.label = @"DragonMetalFX.DrainPacerPresentQueue";
                    [DrainBuf commit];
                    [DrainBuf waitUntilCompleted];
                }
            }

            {
                std::unique_lock<std::mutex> Lock(PacerMutex);
                ScheduleCV.wait_for(Lock, std::chrono::milliseconds(500), [&]() {
                    return SlotsInFlight.load(std::memory_order_acquire) == 0 &&
                           PresentCmdsInFlight.load(std::memory_order_acquire) == 0;
                });
            }
        }
        DRAGON_OBJC_RELEASE(QueueForDrain);
    }

    void WaitUntilAllQueuedPresented(double MaxWaitSec)
    {
        std::unique_lock<std::mutex> Lock(PacerMutex);
        const auto WaitDur = std::chrono::duration<double>(FMath::Max(0.01, MaxWaitSec));
        ScheduleCV.wait_for(Lock, WaitDur, [&]() {
            return PresentWorkQueue.empty() &&
                   PaceQueue.empty() &&
                   !bPresentWorkerBusy.load(std::memory_order_acquire) &&
                   SlotsInFlight.load(std::memory_order_acquire) == 0 &&
                   PresentCmdsInFlight.load(std::memory_order_acquire) == 0;
        });
    }

    void ShutdownAndRelease()
    {
        bool bNeedJoin = false;
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            bNeedJoin = bWorkersRunning;
        }
        if (bNeedJoin)
        {
            InvalidateEpoch(/*bDrainGpuQueue=*/ true);
            {
                std::lock_guard<std::mutex> Lock(PacerMutex);
                bStopRequested = true;
            }
            TriggerKQueueWake();
            PresentCV.notify_all();
            PaceCV.notify_all();
            ScheduleCV.notify_all();

            if (PresentWorker.joinable())
            {
                PresentWorker.join();
            }
            if (PacingWorker.joinable())
            {
                PacingWorker.join();
            }
        }

        int OldKq = -1;
        id<MTLCommandQueue> OldQueue = nil;
        id<MTLSharedEvent> OldGpuEv = nil;
        id<MTLSharedEvent> OldPaceEv = nil;
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            bWorkersRunning = false;
            bStopRequested = false;
            PacerDevice = nil;
            OldKq = KQueueFd;
            KQueueFd = -1;
            OldQueue = PresentQueue;
            PresentQueue = nil;
            OldGpuEv = GpuReadyEvent;
            GpuReadyEvent = nil;
            OldPaceEv = PaceGateEvent;
            PaceGateEvent = nil;
        }
        if (OldKq >= 0)
        {
            close(OldKq);
        }
        DRAGON_OBJC_RELEASE(OldPaceEv);
        DRAGON_OBJC_RELEASE(OldGpuEv);
        DRAGON_OBJC_RELEASE(OldQueue);
    }

private:
    id<MTLDevice> PacerDevice = nil;
    id<MTLCommandQueue> PresentQueue = nil;
    id<MTLSharedEvent> GpuReadyEvent = nil;
    id<MTLSharedEvent> PaceGateEvent = nil;
    int KQueueFd = -1;
    mach_timebase_info_data_t TimebaseInfo{1, 1};

    mutable std::mutex PacerMutex;
    std::condition_variable ScheduleCV;
    std::condition_variable PresentCV;
    std::condition_variable PaceCV;
    std::thread PresentWorker;
    std::thread PacingWorker;
    std::deque<FPairedWorkItem> PresentWorkQueue;
    std::deque<FPaceTickItem> PaceQueue;

    bool bWorkersRunning = false;
    bool bStopRequested = false;
    bool bSlotBusy[kSlotCount] = { false, false, false };
    int32 WriteCursor = 0;
    uint64 NextGpuReadyVal = 0;
    uint64 NextPaceVal = 0;

    uint64 SecondsToMachUnits(double Sec) const
    {
        const double ClampedNs = FMath::Max(0.0, Sec) * 1.0e9;
        return uint64(ClampedNs * double(TimebaseInfo.denom) / double(FMath::Max<uint32>(1u, TimebaseInfo.numer)));
    }

    void TriggerKQueueWake() const
    {
        if (KQueueFd >= 0)
        {
            struct kevent64_s WakeEv{};
            EV_SET64(&WakeEv, kWakeUserIdent, EVFILT_USER, 0, NOTE_TRIGGER, 0, 0, 0, 0);
            kevent64(KQueueFd, &WakeEv, 1, nullptr, 0, 0, nullptr);
        }
    }

    void ReleaseSlotLease(int32 InSlotIndex)
    {
        {
            std::lock_guard<std::mutex> Lock(PacerMutex);
            bSlotBusy[InSlotIndex] = false;
            SlotsInFlight.fetch_sub(1, std::memory_order_acq_rel);
        }
        ScheduleCV.notify_all();
    }

    bool IsItemStillValid(const FPairedWorkItem& Item) const
    {
        if (bStopRequested || Item.ItemEpoch != CurrentEpoch.load(std::memory_order_acquire))
        {
            return false;
        }
        if (CanPresentCallback && !CanPresentCallback(Item))
        {
            return false;
        }
        return true;
    }

    id<CAMetalDrawable> AcquireDrawableBounded(const FPairedWorkItem& Item, double /*MaxWaitSec*/) const
    {
        if (!IsItemStillValid(Item))
        {
            return nil;
        }
        CAMetalLayer* TargetLayer = Item.LayerRef.Get();
        if (!TargetLayer)
        {
            return nil;
        }
        // Call -[CAMetalLayer nextDrawable] directly on our dedicated PresentThread (matching UE 5.8
        // MetalViewport.cpp GMetalNonBlockingPresent==0): polling private -isDrawableAvailable does NOT invoke
        // CAImageQueueCollect when command buffers wait on MTLSharedEvent, causing false starvation timeouts
        // and PresentLayer.hidden ping-pong! allowsNextDrawableTimeout=YES guarantees bounded kernel wait.
        id<CAMetalDrawable> Drawable = [TargetLayer nextDrawable];
        if (!IsItemStillValid(Item))
        {
            return nil;
        }
        return Drawable;
    }

    void PacingWorkerMain()
    {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        @autoreleasepool
        {
            NSThread* CurThread = [NSThread currentThread];
            [CurThread setName:@"DragonMetalFX.PacingThread"];
            [CurThread setQualityOfService:NSQualityOfServiceUserInteractive];
        }

        uint64 LastGateMach = 0;
        uint64 PrevGpuDoneMach = 0;

        for (;;)
        {
            FPaceTickItem Req{};
            {
                std::unique_lock<std::mutex> Lock(PacerMutex);
                PaceCV.wait(Lock, [&]() { return bStopRequested || !PaceQueue.empty(); });
                if (bStopRequested && PaceQueue.empty())
                {
                    break;
                }
                Req = PaceQueue.front();
                PaceQueue.pop_front();
            }

            if (bStopRequested || Req.ItemEpoch != CurrentEpoch.load(std::memory_order_acquire))
            {
                ForceAdvanceGatesTo(0, Req.PaceRealVal);
                continue;
            }

            uint64 NowMach = mach_absolute_time();
            if (Req.bRealOnly)
            {
                PrevGpuDoneMach = NowMach;
                ForceAdvanceGatesTo(0, Req.PaceRealVal);
                LastGateMach = NowMach;
                continue;
            }

            const double SafeDtSec = FMath::Clamp(Req.FrameDtSec, 1.0 / 240.0, 0.100);
            const uint64 NominalDeltaMach = SecondsToMachUnits(SafeDtSec);
            const uint64 MeasuredDeltaMach = (PrevGpuDoneMach > 0 && NowMach > PrevGpuDoneMach)
                ? FMath::Min<uint64>(NowMach - PrevGpuDoneMach, SecondsToMachUnits(0.100))
                : NominalDeltaMach;
            PrevGpuDoneMach = NowMach;

            // Prevent Mid_N from colliding with Real_{N-1} if GPU load suddenly drops between consecutive frames.
            const uint64 MinHalfStepMach = SecondsToMachUnits(FMath::Clamp(SafeDtSec * 0.44, 0.002, 0.040));
            if (LastGateMach > 0 && NowMach < LastGateMach + MinHalfStepMach &&
                !bStopRequested && Req.ItemEpoch == CurrentEpoch.load(std::memory_order_acquire))
            {
                struct kevent64_s TimerEv{}, OutEv{};
                struct timespec TimeoutTs{ 0, 50000000 };
                EV_SET64(&TimerEv, 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT | EV_ENABLE,
                         NOTE_CRITICAL | NOTE_LEEWAY | NOTE_MACHTIME | NOTE_ABSOLUTE,
                         int64_t(LastGateMach + MinHalfStepMach), 0, 0, 0);
                kevent64(KQueueFd, &TimerEv, 1, &OutEv, 1, 0, &TimeoutTs);
                NowMach = mach_absolute_time();
            }

            ForceAdvanceGatesTo(0, Req.PaceMidVal);
            LastGateMach = NowMach;

            if (!bStopRequested && Req.ItemEpoch == CurrentEpoch.load(std::memory_order_acquire))
            {
                // Apple WWDC25 precision half-frame cadence: ~48.4% of frame interval ((delta * 31) >> 6).
                const uint64 BlendedDeltaMach = (MeasuredDeltaMach + NominalDeltaMach) / 2ull;
                const uint64 HalfStepMach = (BlendedDeltaMach * 31ull) >> 6;
                const uint64 TargetRealMach = LastGateMach + HalfStepMach;

                struct kevent64_s TimerEv{}, OutEv{};
                struct timespec TimeoutTs{ 0, 100000000 };
                EV_SET64(&TimerEv, 2, EVFILT_TIMER, EV_ADD | EV_ONESHOT | EV_ENABLE,
                         NOTE_CRITICAL | NOTE_LEEWAY | NOTE_MACHTIME | NOTE_ABSOLUTE,
                         int64_t(TargetRealMach), 0, 0, 0);
                kevent64(KQueueFd, &TimerEv, 1, &OutEv, 1, 0, &TimeoutTs);
            }

            ForceAdvanceGatesTo(0, Req.PaceRealVal);
            LastGateMach = mach_absolute_time();
        }
    }

    void PresentWorkerMain()
    {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        @autoreleasepool
        {
            NSThread* CurThread = [NSThread currentThread];
            [CurThread setName:@"DragonMetalFX.PresentThread"];
            [CurThread setQualityOfService:NSQualityOfServiceUserInteractive];
        }

        for (;;)
        {
            FPairedWorkItem Item{};
            {
                std::unique_lock<std::mutex> Lock(PacerMutex);
                bPresentWorkerBusy.store(false, std::memory_order_release);
                ScheduleCV.notify_all();
                PresentCV.wait(Lock, [&]() { return bStopRequested || !PresentWorkQueue.empty(); });
                if (bStopRequested && PresentWorkQueue.empty())
                {
                    break;
                }
                Item = MoveTemp(PresentWorkQueue.front());
                PresentWorkQueue.pop_front();
                bPresentWorkerBusy.store(true, std::memory_order_release);
            }

            if (!IsItemStillValid(Item) || !PresentQueue || !GpuReadyEvent || !PaceGateEvent)
            {
                EpochAborts.fetch_add(1, std::memory_order_relaxed);
                continue;
            }

            @autoreleasepool
            {
                id<MTLTexture> InterpSrc = Item.InterpTexRef.Get();
                id<MTLTexture> RealSrc = Item.RealTexRef.Get();
                if (!RealSrc || (!Item.bRealOnly && !InterpSrc))
                {
                    EpochAborts.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }

                FDragonMetalFXPresentPacer* PacerSelf = this;
                const uint32 SeqIdx = Item.SequenceIndex;

                if (!Item.bRealOnly)
                {
                    // Step 1: Acquire first drawable and encode interpolated frame (N - 0.5).
                    id<CAMetalDrawable> MidDrawable = AcquireDrawableBounded(Item, 0.080);
                    if (!MidDrawable || !MidDrawable.texture ||
                        MidDrawable.texture.width != Item.HostW ||
                        MidDrawable.texture.height != Item.HostH ||
                        MidDrawable.texture.pixelFormat != Item.HostFmt)
                    {
                        if (!IsItemStillValid(Item))
                        {
                            EpochAborts.fetch_add(1, std::memory_order_relaxed);
                        }
                        else if (OnDrawableAcquireSkippedCallback)
                        {
                            OnDrawableAcquireSkippedCallback();
                        }
                        continue;
                    }

                    id<MTLCommandBuffer> MidCmd = [PresentQueue commandBuffer];
                    if (!MidCmd)
                    {
                        continue;
                    }
                    MidCmd.label = @"DragonMetalFX.PresentPairedInterpolated";
                    [MidCmd encodeWaitForEvent:GpuReadyEvent value:Item.GpuReadyVal];

                    id<MTLBlitCommandEncoder> MidBlit = [MidCmd blitCommandEncoder];
                    MidBlit.label = @"DragonMetalFX.BlitPairedInterpolated";
                    const bool bFullCover = (Item.OutMinX == 0 && Item.OutMinY == 0 &&
                                             Item.InterpW == Item.HostW && Item.InterpH == Item.HostH);
                    if (!bFullCover)
                    {
                        [MidBlit copyFromTexture:RealSrc
                                     sourceSlice:0
                                     sourceLevel:0
                                    sourceOrigin:MTLOriginMake(0, 0, 0)
                                      sourceSize:MTLSizeMake(Item.HostW, Item.HostH, 1)
                                       toTexture:MidDrawable.texture
                                destinationSlice:0
                                destinationLevel:0
                               destinationOrigin:MTLOriginMake(0, 0, 0)];
                    }
                    [MidBlit copyFromTexture:InterpSrc
                                 sourceSlice:0
                                 sourceLevel:0
                                sourceOrigin:MTLOriginMake(0, 0, 0)
                                  sourceSize:MTLSizeMake(Item.InterpW, Item.InterpH, 1)
                                   toTexture:MidDrawable.texture
                            destinationSlice:0
                            destinationLevel:0
                           destinationOrigin:MTLOriginMake(Item.OutMinX, Item.OutMinY, 0)];
                    [MidBlit endEncoding];

                    [MidCmd encodeWaitForEvent:PaceGateEvent value:Item.PaceMidVal];

                    PresentCmdsInFlight.fetch_add(1, std::memory_order_acq_rel);
                    const uint64 MidTicket = RegisterTicketCallback ? RegisterTicketCallback() : 0ull;
                    FSlotLeasePtr MidLeaseCopy = Item.Lease;
                    TObjCRetained<id<CAMetalDrawable>> RetainedMid(MidDrawable);

                    [MidDrawable addPresentedHandler:^(id<MTLDrawable> PresentedDrw) {
                        if (PacerSelf->OnDrawablePresentedCallback)
                        {
                            PacerSelf->OnDrawablePresentedCallback(PresentedDrw, true, SeqIdx);
                        }
                    }];
                    [MidCmd addScheduledHandler:^(id<MTLCommandBuffer>) {
                        if (PacerSelf->OnScheduledVisibleCallback)
                        {
                            PacerSelf->OnScheduledVisibleCallback();
                        }
                    }];
                    if (Item.MinPresentDurationSec > 0.0)
                    {
                        [MidCmd presentDrawable:MidDrawable afterMinimumDuration:Item.MinPresentDurationSec];
                    }
                    else
                    {
                        [MidCmd presentDrawable:MidDrawable];
                    }
                    [MidCmd addCompletedHandler:^(id<MTLCommandBuffer> DoneMid) {
                        (void)MidLeaseCopy;
                        (void)RetainedMid;
                        PacerSelf->PresentCmdsInFlight.fetch_sub(1, std::memory_order_acq_rel);
                        if (MidTicket != 0ull && PacerSelf->CompleteTicketCallback)
                        {
                            PacerSelf->CompleteTicketCallback(MidTicket);
                        }
                        if (DoneMid.status == MTLCommandBufferStatusCompleted && DoneMid.error == nil)
                        {
                            PacerSelf->SubmittedInterpolatedDrawables.fetch_add(1, std::memory_order_relaxed);
                        }
                        PacerSelf->ScheduleCV.notify_all();
                    }];
                    [MidCmd commit];
                }

                // Step 2: Strictly 1:1 pair the real frame (N) right after MidCmd (or standalone on camera cut / refresh cap) in the same FIFO turn!
                id<CAMetalDrawable> RealDrawable = AcquireDrawableBounded(Item, 0.100);
                if (!RealDrawable || !RealDrawable.texture ||
                    RealDrawable.texture.width != Item.HostW ||
                    RealDrawable.texture.height != Item.HostH ||
                    RealDrawable.texture.pixelFormat != Item.HostFmt)
                {
                    if (!IsItemStillValid(Item))
                    {
                        EpochAborts.fetch_add(1, std::memory_order_relaxed);
                    }
                    else if (Item.bRealOnly && OnDrawableAcquireSkippedCallback)
                    {
                        OnDrawableAcquireSkippedCallback();
                    }
                    else
                    {
                        EpochAborts.fetch_add(1, std::memory_order_relaxed);
                    }
                    continue;
                }

                id<MTLCommandBuffer> RealCmd = [PresentQueue commandBuffer];
                if (!RealCmd)
                {
                    EpochAborts.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                RealCmd.label = @"DragonMetalFX.PresentPairedReal";
                [RealCmd encodeWaitForEvent:GpuReadyEvent value:Item.GpuReadyVal];

                id<MTLBlitCommandEncoder> RealBlit = [RealCmd blitCommandEncoder];
                RealBlit.label = @"DragonMetalFX.BlitPairedReal";
                [RealBlit copyFromTexture:RealSrc
                              sourceSlice:0
                              sourceLevel:0
                             sourceOrigin:MTLOriginMake(0, 0, 0)
                               sourceSize:MTLSizeMake(Item.HostW, Item.HostH, 1)
                                toTexture:RealDrawable.texture
                         destinationSlice:0
                         destinationLevel:0
                        destinationOrigin:MTLOriginMake(0, 0, 0)];
                [RealBlit endEncoding];

                [RealCmd encodeWaitForEvent:PaceGateEvent value:Item.PaceRealVal];

                PresentCmdsInFlight.fetch_add(1, std::memory_order_acq_rel);
                const uint64 RealTicket = RegisterTicketCallback ? RegisterTicketCallback() : 0ull;
                FSlotLeasePtr RealLeaseCopy = Item.Lease;
                TObjCRetained<id<CAMetalDrawable>> RetainedReal(RealDrawable);

                [RealDrawable addPresentedHandler:^(id<MTLDrawable> PresentedDrw) {
                    if (PacerSelf->OnDrawablePresentedCallback)
                    {
                        PacerSelf->OnDrawablePresentedCallback(PresentedDrw, false, SeqIdx);
                    }
                }];
                [RealCmd addScheduledHandler:^(id<MTLCommandBuffer>) {
                    if (PacerSelf->OnScheduledVisibleCallback)
                    {
                        PacerSelf->OnScheduledVisibleCallback();
                    }
                }];
                if (Item.MinPresentDurationSec > 0.0)
                {
                    [RealCmd presentDrawable:RealDrawable afterMinimumDuration:Item.MinPresentDurationSec];
                }
                else
                {
                    [RealCmd presentDrawable:RealDrawable];
                }
                [RealCmd addCompletedHandler:^(id<MTLCommandBuffer> DoneReal) {
                    (void)RealLeaseCopy;
                    (void)RetainedReal;
                    PacerSelf->PresentCmdsInFlight.fetch_sub(1, std::memory_order_acq_rel);
                    if (RealTicket != 0ull && PacerSelf->CompleteTicketCallback)
                    {
                        PacerSelf->CompleteTicketCallback(RealTicket);
                    }
                    if (DoneReal.status == MTLCommandBufferStatusCompleted && DoneReal.error == nil)
                    {
                        PacerSelf->CompletedRealDrawables.fetch_add(1, std::memory_order_relaxed);
                        PacerSelf->PairedCompleted.fetch_add(1, std::memory_order_relaxed);
                    }
                    PacerSelf->ScheduleCV.notify_all();
                }];
                [RealCmd commit];
            }
        }
    }
};

struct FDragonMetalFXState
{
    static constexpr int32 kPrepSlotCount = 3;
    static constexpr int32 kMaxInFlightCmdBuffers = 8;

    FCriticalSection Mutex;
    FCriticalSection EncodeMutex;
    FCriticalSection DiagMutex;
    FCriticalSection RetirementMutex;
    FCriticalSection ScalerPoolMutex;

    // Process-lifetime persistent pool of specialized MTLFXTemporalScaler instances (+1 retained raw void*).
    // On macOS 27.0 (26A428), -[MPSGraphExecutable dealloc] (+1772) deletes self->_mlirContext BEFORE
    // [super dealloc] (+2056) runs -[MPSGraphExecutable .cxx_destruct] -> ~MPSGraphSpecializationCache()
    // -> ConstantOp::deleteProperties, which under UE5's FMallocMimalloc immediately dereferences the
    // poisoned freelist header 0xff000000ff000088. Keeping specialized scalers in PersistentScalerPool
    // (with external texture bindings detached when idle, and reclaimed atomically by XNU on process exit)
    // eliminates 100% of -dealloc UAFs while making repeat resolution switches 0ms instant!
    TMap<FScalerPoolKey, void*> PersistentScalerPool;
    std::atomic<uint32> PersistentScalerPoolSize{0};

    std::atomic<bool> bInitialized{false};
    std::atomic<bool> bTemporalSupported{false};
    std::atomic<bool> bFrameInterpSupported{false};
    std::atomic<bool> bTemporalEnabled{false};
    std::atomic<bool> bFrameInterpEnabled{false};

    float MinScaleFactor = 1.0f;
    float MaxScaleFactor = 3.0f;
    FString DeviceName;
    FString ActiveScalerClass = TEXT("_MFXTemporalScalingEffectBBR");
    FString LastError;

    // Telemetry & crash-guard counters
    std::atomic<uint64> TemporalEncodedFrames{0};
    std::atomic<uint64> TemporalCompletedFrames{0};
    std::atomic<uint64> TemporalGpuErrors{0};
    std::atomic<uint64> TemporalFallbacks{0};
    std::atomic<uint64> FrameInterpEncodedFrames{0};
    std::atomic<uint64> FrameInterpCompletedFrames{0};
    std::atomic<uint64> FrameInterpPresentedDrawables{0};
    std::atomic<uint64> FrameInterpPacedRealDrawables{0};
    std::atomic<uint64> FrameInterpGpuErrors{0};
    std::atomic<uint64> FrameInterpFallbacks{0};
    std::atomic<uint64> ValidationRejections{0};
    std::atomic<uint64> CaughtObjCExceptions{0};
    std::atomic<uint32> LastInputW{0};
    std::atomic<uint32> LastInputH{0};
    std::atomic<uint32> LastOutputW{0};
    std::atomic<uint32> LastOutputH{0};

    std::atomic<bool> bScalerBackendInspected{false};
    std::atomic<bool> bActiveScalerUseANE{false};
    std::atomic<bool> bActiveScalerHasAsyncQueue{false};
    std::atomic<bool> bActiveScalerSyncInit{true};

    // Ticket-gated deferred retirement tracking across all Metal command queues
    uint64 NextCmdTicket = 0;
    uint64 SafeCompletedTicket = 0;
    TArray<uint64> ActiveTickets;
    TArray<FDeferredRetirementItem> PendingRetirements;
    std::atomic<int32> InFlightCmdBuffers{0};
    std::atomic<uint64> DeferredRetiredTotal{0};
    std::atomic<uint64> DeferredRetiredPending{0};

    // Metal pipelines & reusable GPU resources (accessed solely on Metal submission callback)
    id<MTLDevice> Device = nil;
    id<MTLLibrary> ShaderLib = nil;
    id<MTLComputePipelineState> PrepareDepthPSO = nil;
    id<MTLComputePipelineState> PrepareFloatPSO = nil;
    id<MTLComputePipelineState> CopyScene3DPSO = nil;
    id<MTLComputePipelineState> UpscaleFallbackPSO = nil;
    id<MTLComputePipelineState> SharpenCASPSO = nil;
    id<MTLTexture> DummyReadTex = nil;
    id<MTLTexture> DummyWriteHalfTex = nil;

    // Cached Temporal Scaler & 3-slot prepared input texture ring
    id<MTLFXTemporalScaler> TemporalScaler = nil;
    NSUInteger TSInW = 0;
    NSUInteger TSInH = 0;
    NSUInteger TSOutW = 0;
    NSUInteger TSOutH = 0;
    MTLPixelFormat TSColorFmt = MTLPixelFormatInvalid;
    MTLPixelFormat TSOutFmt = MTLPixelFormatInvalid;
    bool bTSAutoExposure = false;
    std::atomic<bool> bTSForceReset{true};

    FPreparedFrameSlot PrepSlots[kPrepSlotCount];
    int32 ActivePrepSlot = 0;
    int32 LastPreparedSlot = -1;
    NSUInteger LastPrepW = 0;
    NSUInteger LastPrepH = 0;
    uint64 PreparedRenderFrame = UINT64_MAX;

    // Standalone camera history for when TemporalScaler is OFF while FrameInterpolator is ON
    bool bHasStandalonePrevCam = false;
    FMatrix StandalonePrevTranslatedWorldToClipNoAA = FMatrix::Identity;
    FVector StandalonePrevPreViewTranslation = FVector::ZeroVector;
    FIntPoint StandalonePrevInputSize = FIntPoint::ZeroValue;

    // Cached Frame Interpolator & ping-pong UI-less 3D scene color history
    id<NSObject> FrameInterpolatorObj = nil; // id<MTLFXFrameInterpolator> on macOS 26+
    NSUInteger FIInW = 0;
    NSUInteger FIInH = 0;
    NSUInteger FIOutW = 0;
    NSUInteger FIOutH = 0;
    MTLPixelFormat FIPresentFmt = MTLPixelFormatRGB10A2Unorm;
    bool bFIBoundWithScaler = false;
    std::atomic<bool> bFIForceReset{true};

    id<MTLTexture> Scene3DTex[2] = { nil, nil };
    NSUInteger Scene3DW = 0;
    NSUInteger Scene3DH = 0;
    MTLPixelFormat Scene3DFmt = MTLPixelFormatInvalid;
    int32 CurScene3DSlot = 0;
    uint32 ValidScene3DCount = 0;

    id<MTLTexture> InterpolatedOutRing[kPrepSlotCount] = { nil, nil, nil };
    int32 CurInterpOutSlot = 0;
    NSUInteger InterpOutW = 0;
    NSUInteger InterpOutH = 0;
    MTLPixelFormat InterpOutFmt = MTLPixelFormatInvalid;

    // Pending frame data captured at Tonemap pass for FrameInterpolator
    bool bPendingFrameForFI = false;
    uint64 PendingFrameCounter = UINT64_MAX;
    int32 PendingPrepSlot = -1;
    uint32 PendingOutMinX = 0;
    uint32 PendingOutMinY = 0;
    float PendingFOVDeg = 60.0f;
    float PendingAspect = 16.0f / 9.0f;
    float PendingNear = 10.0f;
    float PendingFar = 1000000.0f;
    float PendingDeltaTime = 1.0f / 60.0f;
    float PendingJitterX = 0.0f;
    float PendingJitterY = 0.0f;
    bool PendingCameraCut = false;
    double LastCaptureWallTime = 0.0;
    float SmoothedFrameDt = 1.0f / 60.0f;
    std::atomic<uint32> ConsecutiveSkippedPresents{0};
    uint32 NextPairedSequenceIndex = 0;

    // Dedicated 3-slot isolated UI snapshot ring & 3-slot paced real-frame ring (never bind UE's single shared BackBufferMTL directly to FI.uiTexture!)
    id<MTLTexture> SlotUITex[kPrepSlotCount] = { nil, nil, nil };
    NSUInteger SlotUIW = 0;
    NSUInteger SlotUIH = 0;
    MTLPixelFormat SlotUIFmt = MTLPixelFormatInvalid;
    MTLTextureUsage SlotUIUsage = MTLTextureUsageUnknown;

    id<MTLTexture> PacedRealFrameTex[3] = { nil, nil, nil };
    NSUInteger PacedRealW = 0;
    NSUInteger PacedRealH = 0;
    MTLPixelFormat PacedRealFmt = MTLPixelFormatInvalid;
    MTLTextureUsage PacedRealUsage = MTLTextureUsageUnknown;

    FDragonMetalFXPresentPacer Pacer;
    bool bPacerCallbacksBound = false;

    // Dedicated child CAMetalLayer overlay & window geometry tracking
    void* LastOSWindowHandle = nullptr;
    uint32 LastWindowSyncW = 0;
    uint32 LastWindowSyncH = 0;
    uint64 PeriodicWindowSyncTick = 0;
    CAMetalLayer* HostMetalLayer = nil;
    CAMetalLayer* PresentLayer = nil;
    std::atomic<bool> bWindowVisible{false};
    std::atomic<bool> bPresentLayerReady{false};
    std::atomic<bool> bPresentLayerWantedVisible{false};
    std::atomic<uint32> HostDrawW{0};
    std::atomic<uint32> HostDrawH{0};
    std::atomic<uint32> HostPixelFmt{0};
    std::atomic<int32> ScreenMaxFPS{240};
    FCriticalSection DisplayedMutex;
    uint64 DisplayedIntermediateFrames = 0;
    uint64 DisplayedRealFrames = 0;
    TArray<double> DisplayedTimes;

    std::atomic<int32> CutPresentCmdsInFlight{0};

    FDelegateHandle BackBufferReadyHandle;
    TSharedPtr<class FDragonMetalFXViewExtension, ESPMode::ThreadSafe> ViewExtension;

    void RecordError(const FString& InErr)
    {
        FScopeLock DiagLock(&DiagMutex);
        LastError = InErr;
    }

    void SetDeviceNameThreadSafe(const FString& InName)
    {
        FScopeLock DiagLock(&DiagMutex);
        DeviceName = InName;
    }

    void SetActiveScalerClassThreadSafe(const FString& InClassName)
    {
        if (InClassName.IsEmpty())
        {
            return;
        }
        FScopeLock DiagLock(&DiagMutex);
        ActiveScalerClass = InClassName;
    }

    void GetDiagStringsThreadSafe(FString& OutDeviceName, FString& OutScalerClass, FString& OutLastError)
    {
        FScopeLock DiagLock(&DiagMutex);
        OutDeviceName = DeviceName;
        OutScalerClass = ActiveScalerClass;
        OutLastError = LastError;
    }

    uint64 RegisterInFlightTicket()
    {
        FScopeLock RetireLock(&RetirementMutex);
        const uint64 Ticket = ++NextCmdTicket;
        ActiveTickets.Add(Ticket);
        InFlightCmdBuffers.store(ActiveTickets.Num(), std::memory_order_release);
        return Ticket;
    }

    void CompleteInFlightTicket(uint64 Ticket)
    {
        FScopeLock RetireLock(&RetirementMutex);
        ActiveTickets.RemoveSingleSwap(Ticket, EAllowShrinking::No);
        if (ActiveTickets.IsEmpty())
        {
            SafeCompletedTicket = NextCmdTicket;
        }
        else
        {
            uint64 MinActive = ActiveTickets[0];
            for (int32 Idx = 1; Idx < ActiveTickets.Num(); ++Idx)
            {
                if (ActiveTickets[Idx] < MinActive)
                {
                    MinActive = ActiveTickets[Idx];
                }
            }
            SafeCompletedTicket = MinActive - 1ull;
        }
        InFlightCmdBuffers.store(ActiveTickets.Num(), std::memory_order_release);
    }

    template <typename ObjCType>
    void RetireObjC(ObjCType& InOutObj)
    {
        if (!InOutObj)
        {
            return;
        }
        id RawId = (id)InOutObj;
        InOutObj = nil;
        TObjCRetained<id> Adopted = TObjCRetained<id>::Adopt(RawId);
        {
            FScopeLock RetireLock(&RetirementMutex);
            PendingRetirements.Add(FDeferredRetirementItem{ MoveTemp(Adopted), NextCmdTicket });
            DeferredRetiredPending.store(uint64(PendingRetirements.Num()), std::memory_order_relaxed);
        }
        DeferredRetiredTotal.fetch_add(1, std::memory_order_relaxed);
    }

    void PurgeCompletedRetirements(bool bForceAll = false)
    {
        TArray<TObjCRetained<id>> ReadyToFree;
        {
            FScopeLock RetireLock(&RetirementMutex);
            const uint64 Completed = (bForceAll || ActiveTickets.IsEmpty()) ? NextCmdTicket : SafeCompletedTicket;
            const uint64 Cutoff = bForceAll ? UINT64_MAX : Completed;
            for (int32 Idx = PendingRetirements.Num() - 1; Idx >= 0; --Idx)
            {
                id Candidate = PendingRetirements[Idx].Object.Get();
                const bool bSoleOwner = !Candidate ||
                    (CFGetRetainCount(DRAGON_OBJC_BRIDGE(CFTypeRef, Candidate)) <= 1);
                if (PendingRetirements[Idx].RetireAfterTicket <= Cutoff && (bForceAll || bSoleOwner))
                {
                    ReadyToFree.Add(MoveTemp(PendingRetirements[Idx].Object));
                    PendingRetirements.RemoveAtSwap(Idx, 1, EAllowShrinking::No);
                }
            }
            DeferredRetiredPending.store(uint64(PendingRetirements.Num()), std::memory_order_relaxed);
        }
        if (bForceAll)
        {
            for (const TObjCRetained<id>& Item : ReadyToFree)
            {
                WaitUntilSoleOwnerObjC(Item.Get(), 0.25);
            }
        }
        // ReadyToFree destructs outside RetirementMutex on the serialized EncodeMutex thread.
    }

    // _MFXTemporalScalingEffectV4 instances on macOS 27 share internal MFXDevice / MPSGraphExecutable / MLIR
    // state per MTLDevice: overlapping an in-flight old scaler on the GPU or IOGPUNotificationQueue with creation
    // or MLIR specialization of a new scaler causes GPU page faults (0000000b) and concurrent MLIRContext heap
    // corruption. Whenever recreating or tearing down FrameInterpolator / TemporalScaler across resolution or
    // format transitions, synchronously drain queues and release old effects as sole owner on this thread first.
    void DrainQueuesAndDestroyEffects(id<MTLCommandQueue> CmdQueue, bool bDestroyTemporalScaler)
    {
        bPendingFrameForFI = false;
        PendingPrepSlot = -1;
        bFIForceReset.store(true, std::memory_order_release);
        SetPresentLayerWantedVisible(false);

        const bool bNeedQueueDrain =
            (FrameInterpolatorObj != nil) ||
            (bDestroyTemporalScaler && TemporalScaler != nil) ||
            (InFlightCmdBuffers.load(std::memory_order_acquire) > 0) ||
            (Pacer.SlotsInFlight.load(std::memory_order_acquire) > 0) ||
            (Pacer.PresentCmdsInFlight.load(std::memory_order_acquire) > 0) ||
            (CutPresentCmdsInFlight.load(std::memory_order_acquire) > 0);

        if (bNeedQueueDrain)
        {
            Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ true);
            if (CmdQueue)
            {
                id<MTLCommandBuffer> MainDrain = [CmdQueue commandBuffer];
                if (MainDrain)
                {
                    MainDrain.label = @"DragonMetalFX.DrainBeforeSwitch";
                    [MainDrain commit];
                    [MainDrain waitUntilCompleted];
                }
            }
            WaitForAllInFlight(2.0);
        }

        // Release FrameInterpolator FIRST so it drops its internal reference to TemporalScaler.
        // (_MFXFrameInterpolatorEffect contains no MPSGraphExecutable and releases cleanly.)
        if (FrameInterpolatorObj)
        {
            WaitUntilSoleOwnerObjC(FrameInterpolatorObj, 0.50);
            DRAGON_OBJC_RELEASE(FrameInterpolatorObj);
            DeferredRetiredTotal.fetch_add(1, std::memory_order_relaxed);
        }
        RetireInterpolatedOutRing();
        FIInW = 0;
        FIInH = 0;
        FIOutW = 0;
        FIOutH = 0;
        bFIBoundWithScaler = false;

        if (bDestroyTemporalScaler && TemporalScaler)
        {
            // Wait until PersistentScalerPool is the sole remaining owner (CFGetRetainCount <= 1),
            // detach all external texture bindings so zero RDG/intermediate VRAM is held, and park
            // the scaler in PersistentScalerPool WITHOUT ever calling -release/-dealloc!
            WaitUntilSoleOwnerObjC((id)TemporalScaler, 0.50);
            DetachTemporalScalerBindings(TemporalScaler);
            TemporalScaler = nil;
            TSInW = 0;
            TSInH = 0;
            TSOutW = 0;
            TSOutH = 0;
            TSColorFmt = MTLPixelFormatInvalid;
            TSOutFmt = MTLPixelFormatInvalid;
        }

        PurgeCompletedRetirements(true);
    }

    id<MTLFXTemporalScaler> AcquireOrCreatePersistentTemporalScaler(
        id<MTLDevice> InDev,
        NSUInteger InW,
        NSUInteger InH,
        NSUInteger OutW,
        NSUInteger OutH,
        MTLPixelFormat ColorFmt,
        MTLPixelFormat OutFmt,
        bool bAutoExposure,
        bool& bOutCreatedFresh)
    {
        bOutCreatedFresh = false;
        if (!InDev)
        {
            return nil;
        }

        const FScalerPoolKey PoolKey{
            DRAGON_OBJC_BRIDGE(const void*, InDev),
            uint32(InW),
            uint32(InH),
            uint32(OutW),
            uint32(OutH),
            uint32(ColorFmt),
            uint32(OutFmt),
            bAutoExposure
        };

        {
            FScopeLock PoolLock(&ScalerPoolMutex);
            if (void** ExistingRaw = PersistentScalerPool.Find(PoolKey))
            {
                id<MTLFXTemporalScaler> PooledTS = DRAGON_OBJC_BRIDGE(id<MTLFXTemporalScaler>, *ExistingRaw);
                if (PooledTS)
                {
                    DetachTemporalScalerBindings(PooledTS);
                    return PooledTS;
                }
            }
        }

        const bool bUsePureMetalBBR = EnsureCrashSafeMetalFXBackendEnv();

        // Select Apple's pure Metal 3 Compute/Tile temporal scaler (_MFXTemporalScalingEffectBBR /
        // BBRNet_Filter<MFXDevice3>, version 0x10004): zero MPSGraph, zero MLIRContext, zero ANE, zero
        // IOSurfaceSharedEvent Mach port allocations, full 1.0x..3.0x scale support, and exact HDR output
        // (note: version 0x10001 _MFXTemporalScalingEffectNRS outputs 0/3.68M all-black pixels on M3 Ultra
        // AGXG15D and returns nil above 2.0x).
        MTLFXTemporalScalerDescriptor* Desc = [[MTLFXTemporalScalerDescriptor alloc] init];
        Desc.colorTextureFormat = ColorFmt;
        Desc.depthTextureFormat = MTLPixelFormatR32Float;
        Desc.motionTextureFormat = MTLPixelFormatRG16Float;
        Desc.outputTextureFormat = OutFmt;
        Desc.inputWidth = InW;
        Desc.inputHeight = InH;
        Desc.outputWidth = OutW;
        Desc.outputHeight = OutH;
        Desc.autoExposureEnabled = bAutoExposure ? YES : NO;
        Desc.requiresSynchronousInitialization = YES;
        if (bUsePureMetalBBR && [Desc respondsToSelector:@selector(setVersion:)])
        {
            [Desc setVersion:kDragonMetalFXPureMetalScalerVersion];
        }
        const bool bSyncInitSet = (Desc.requiresSynchronousInitialization == YES);

        id<MTLFXTemporalScaler> CreatedTS = nil;
        @try
        {
            CreatedTS = [Desc newTemporalScalerWithDevice:InDev];
        }
        @catch (NSException* Ex)
        {
            CaughtObjCExceptions.fetch_add(1, std::memory_order_relaxed);
            RecordError(FString::Printf(TEXT("TSCreateException(%s): %s"),
                UTF8_TO_TCHAR([[Ex name] UTF8String]),
                Ex.reason ? UTF8_TO_TCHAR([[Ex reason] UTF8String]) : TEXT("nil")));
            CreatedTS = nil;
        }
        DRAGON_OBJC_RELEASE(Desc);

        if (!CreatedTS)
        {
            return nil;
        }

        bActiveScalerSyncInit.store(bSyncInitSet, std::memory_order_relaxed);
        DetachTemporalScalerBindings(CreatedTS);

        {
            FScopeLock PoolLock(&ScalerPoolMutex);
            if (void** ExistingRaw = PersistentScalerPool.Find(PoolKey))
            {
                // Never trigger -[MPSGraphExecutable dealloc] even on a theoretical duplicate creation.
                (void)DRAGON_OBJC_TRANSFER_TO_PERSISTENT_POOL(CreatedTS);
                return DRAGON_OBJC_BRIDGE(id<MTLFXTemporalScaler>, *ExistingRaw);
            }
            void* LeakedPoolHandle = DRAGON_OBJC_TRANSFER_TO_PERSISTENT_POOL(CreatedTS);
            PersistentScalerPool.Add(PoolKey, LeakedPoolHandle);
            PersistentScalerPoolSize.store(uint32(PersistentScalerPool.Num()), std::memory_order_release);
            bOutCreatedFresh = true;
            return DRAGON_OBJC_BRIDGE(id<MTLFXTemporalScaler>, LeakedPoolHandle);
        }
    }

    void ThrottleInFlightIfNeeded(int32 MaxAllowed, double MaxWaitSec)
    {
        if (InFlightCmdBuffers.load(std::memory_order_acquire) < MaxAllowed)
        {
            return;
        }
        const double Deadline = FPlatformTime::Seconds() + MaxWaitSec;
        while (InFlightCmdBuffers.load(std::memory_order_acquire) >= MaxAllowed &&
               FPlatformTime::Seconds() < Deadline)
        {
            FPlatformProcess::SleepNoStats(0.0005f);
        }
        PurgeCompletedRetirements(false);
    }

    void WaitForAllInFlight(double MaxWaitSec)
    {
        const double Deadline = FPlatformTime::Seconds() + MaxWaitSec;
        while ((InFlightCmdBuffers.load(std::memory_order_acquire) > 0 ||
                Pacer.SlotsInFlight.load(std::memory_order_acquire) > 0 ||
                Pacer.PresentCmdsInFlight.load(std::memory_order_acquire) > 0 ||
                CutPresentCmdsInFlight.load(std::memory_order_acquire) > 0) &&
               FPlatformTime::Seconds() < Deadline)
        {
            FPlatformProcess::SleepNoStats(0.001f);
        }
        PurgeCompletedRetirements(false);
    }

    void RetireInterpolatedOutRing()
    {
        for (int32 Idx = 0; Idx < kPrepSlotCount; ++Idx)
        {
            RetireObjC(InterpolatedOutRing[Idx]);
        }
        InterpOutW = 0;
        InterpOutH = 0;
        InterpOutFmt = MTLPixelFormatInvalid;
        CurInterpOutSlot = 0;
    }

    void RecordDisplayed(id<MTLDrawable> Drawable, bool bIntermediate)
    {
        const double Time = Drawable.presentedTime;
        if (Time <= 0.) return;
        FScopeLock DispLock(&DisplayedMutex);
        if (bIntermediate) ++DisplayedIntermediateFrames;
        else ++DisplayedRealFrames;
        if (DisplayedTimes.Num() == 256) DisplayedTimes.RemoveAt(0, 1, EAllowShrinking::No);
        DisplayedTimes.Add(Time);
    }

    void SetPresentLayerWantedVisible(bool bVisible)
    {
        if (!bVisible)
        {
            const bool bWasVisible = bPresentLayerWantedVisible.exchange(false, std::memory_order_acq_rel);
            if (bWasVisible || Pacer.SlotsInFlight.load(std::memory_order_acquire) > 0)
            {
                Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ false);
            }
            if (!bWasVisible)
            {
                return;
            }
        }
        else
        {
            if (bPresentLayerWantedVisible.exchange(true, std::memory_order_acq_rel))
            {
                return;
            }
        }

        if (!PresentLayer)
        {
            return;
        }
        TObjCRetained<CAMetalLayer*> LayerRef(PresentLayer);
        FDragonMetalFXState* Self = this;
        dispatch_async(dispatch_get_main_queue(), ^{
            CAMetalLayer* L = LayerRef.Get();
            if (!L)
            {
                return;
            }
            const bool bWantVis = Self->bPresentLayerWantedVisible.load(std::memory_order_acquire);
            const BOOL DesiredHidden = bWantVis ? NO : YES;
            if (L.hidden != DesiredHidden)
            {
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                L.hidden = DesiredHidden;
                [CATransaction commit];
            }
        });
    }

    bool CanAcquirePresentDrawable(CAMetalLayer* Layer) const
    {
        if (!Layer || !bPresentLayerReady.load(std::memory_order_acquire))
        {
            return false;
        }
        if (CutPresentCmdsInFlight.load(std::memory_order_acquire) >= 2)
        {
            return false;
        }
        if ([Layer respondsToSelector:@selector(isDrawableAvailable)])
        {
            return [(id<DragonCAMetalLayerSPI>)Layer isDrawableAvailable] == YES;
        }
        return false;
    }

    bool EnsurePacerReady(id<MTLDevice> InDevice)
    {
        if (!bPacerCallbacksBound)
        {
            FDragonMetalFXState* Self = this;
            Pacer.CanPresentCallback = [Self](const FDragonMetalFXPresentPacer::FPairedWorkItem& Item) -> bool {
                return Self->bFrameInterpEnabled.load(std::memory_order_relaxed) &&
                       Self->bWindowVisible.load(std::memory_order_relaxed) &&
                       Self->bPresentLayerReady.load(std::memory_order_acquire) &&
                       Self->HostDrawW.load(std::memory_order_acquire) == uint32(Item.HostW) &&
                       Self->HostDrawH.load(std::memory_order_acquire) == uint32(Item.HostH) &&
                       (MTLPixelFormat)Self->HostPixelFmt.load(std::memory_order_acquire) == Item.HostFmt;
            };
            Pacer.OnScheduledVisibleCallback = [Self]() {
                Self->ConsecutiveSkippedPresents.store(0, std::memory_order_relaxed);
                Self->SetPresentLayerWantedVisible(true);
            };
            Pacer.OnDrawablePresentedCallback = [Self](id<MTLDrawable> Drawable, bool bIntermediate, uint32) {
                Self->RecordDisplayed(Drawable, bIntermediate);
            };
            Pacer.RegisterTicketCallback = [Self]() -> uint64 {
                return Self->RegisterInFlightTicket();
            };
            Pacer.CompleteTicketCallback = [Self](uint64 Ticket) {
                Self->CompleteInFlightTicket(Ticket);
            };
            Pacer.OnDrawableAcquireSkippedCallback = [Self]() {
                if (Self->ConsecutiveSkippedPresents.fetch_add(1, std::memory_order_acq_rel) + 1u >= 16u)
                {
                    Self->SetPresentLayerWantedVisible(false);
                }
            };
            bPacerCallbacksBound = true;
        }
        return Pacer.EnsureStarted(InDevice);
    }

    bool EnsureSlotUITextures(id<MTLDevice> InDevice, NSUInteger W, NSUInteger H, MTLPixelFormat Fmt, MTLTextureUsage ExtraUsage)
    {
        const MTLTextureUsage DesiredUsage = ExtraUsage | MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        if (SlotUIW != W || SlotUIH != H || SlotUIFmt != Fmt ||
            (SlotUIUsage & DesiredUsage) != DesiredUsage ||
            !SlotUITex[0] || !SlotUITex[1] || !SlotUITex[2])
        {
            for (int32 Idx = 0; Idx < kPrepSlotCount; ++Idx)
            {
                RetireObjC(SlotUITex[Idx]);
                MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Fmt width:W height:H mipmapped:NO];
                TD.storageMode = MTLStorageModePrivate;
                TD.usage = DesiredUsage;
                SlotUITex[Idx] = [InDevice newTextureWithDescriptor:TD];
            }
            SlotUIW = W;
            SlotUIH = H;
            SlotUIFmt = Fmt;
            SlotUIUsage = DesiredUsage;
        }
        return SlotUITex[0] != nil && SlotUITex[1] != nil && SlotUITex[2] != nil;
    }

    bool EnsurePacedRealBuffers(
        id<MTLDevice> InDevice,
        NSUInteger W,
        NSUInteger H,
        MTLPixelFormat Fmt,
        MTLTextureUsage ExtraUsage = MTLTextureUsageUnknown)
    {
        const MTLTextureUsage DesiredUsage = ExtraUsage | MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        if (PacedRealW != W || PacedRealH != H || PacedRealFmt != Fmt ||
            (PacedRealUsage & DesiredUsage) != DesiredUsage ||
            !PacedRealFrameTex[0] || !PacedRealFrameTex[1] || !PacedRealFrameTex[2])
        {
            Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ true);
            for (int32 Idx = 0; Idx < 3; ++Idx)
            {
                RetireObjC(PacedRealFrameTex[Idx]);
                MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Fmt width:W height:H mipmapped:NO];
                TD.storageMode = MTLStorageModePrivate;
                TD.usage = DesiredUsage;
                PacedRealFrameTex[Idx] = [InDevice newTextureWithDescriptor:TD];
            }
            PacedRealW = W;
            PacedRealH = H;
            PacedRealFmt = Fmt;
            PacedRealUsage = DesiredUsage;
        }
        return PacedRealFrameTex[0] != nil && PacedRealFrameTex[1] != nil && PacedRealFrameTex[2] != nil;
    }

    bool EnsurePipelines(id<MTLDevice> InDevice)
    {
        if (!InDevice)
        {
            return false;
        }
        if (Device == InDevice && ShaderLib && PrepareDepthPSO && PrepareFloatPSO &&
            CopyScene3DPSO && UpscaleFallbackPSO && SharpenCASPSO && DummyReadTex && DummyWriteHalfTex)
        {
            return true;
        }
        Device = InDevice;
        if (!ShaderLib)
        {
            NSError* Err = nil;
            MTLCompileOptions* Opts = [[MTLCompileOptions alloc] init];
            ShaderLib = [InDevice newLibraryWithSource:GDragonMetalFXMSLSource options:Opts error:&Err];
            DRAGON_OBJC_RELEASE(Opts);
            if (!ShaderLib)
            {
                const FString ErrMsg = Err ? FString(UTF8_TO_TCHAR([[Err localizedDescription] UTF8String])) : TEXT("unknown");
                RecordError(FString::Printf(TEXT("MSLCompileFailed: %s"), *ErrMsg));
                UE_LOG(LogTemp, Error, TEXT("DragonMetalFX: Failed to compile MSL library: %s"), *ErrMsg);
                return false;
            }
        }

        auto MakePSO = [&](NSString* FnName) -> id<MTLComputePipelineState>
        {
            id<MTLFunction> Fn = [ShaderLib newFunctionWithName:FnName];
            if (!Fn) return nil;
            NSError* PsoErr = nil;
            id<MTLComputePipelineState> PSO = [InDevice newComputePipelineStateWithFunction:Fn error:&PsoErr];
            DRAGON_OBJC_RELEASE(Fn);
            if (!PSO)
            {
                const FString ErrMsg = PsoErr ? FString(UTF8_TO_TCHAR([[PsoErr localizedDescription] UTF8String])) : TEXT("unknown");
                RecordError(FString::Printf(TEXT("PSOCreateFailed(%s): %s"), UTF8_TO_TCHAR([FnName UTF8String]), *ErrMsg));
                UE_LOG(LogTemp, Error, TEXT("DragonMetalFX: Failed to create PSO %s: %s"),
                       UTF8_TO_TCHAR([FnName UTF8String]), *ErrMsg);
            }
            return PSO;
        };

        if (!PrepareDepthPSO)    PrepareDepthPSO    = MakePSO(@"DragonPrepareMetalFXInputsDepth");
        if (!PrepareFloatPSO)    PrepareFloatPSO    = MakePSO(@"DragonPrepareMetalFXInputsFloat");
        if (!CopyScene3DPSO)     CopyScene3DPSO     = MakePSO(@"DragonCopyScene3DCS");
        if (!UpscaleFallbackPSO) UpscaleFallbackPSO = MakePSO(@"DragonUpscaleFallbackHDRCS");
        if (!SharpenCASPSO)      SharpenCASPSO      = MakePSO(@"DragonSharpenCASCS");

        if (!DummyReadTex)
        {
            MTLTextureDescriptor* D = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
            D.storageMode = MTLStorageModePrivate;
            D.usage = MTLTextureUsageShaderRead;
            DummyReadTex = [InDevice newTextureWithDescriptor:D];
        }
        if (!DummyWriteHalfTex)
        {
            MTLTextureDescriptor* D = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:1 height:1 mipmapped:NO];
            D.storageMode = MTLStorageModePrivate;
            D.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            DummyWriteHalfTex = [InDevice newTextureWithDescriptor:D];
        }

        return PrepareDepthPSO && PrepareFloatPSO && CopyScene3DPSO && UpscaleFallbackPSO &&
               SharpenCASPSO && DummyReadTex && DummyWriteHalfTex;
    }

    bool EnsureSlotSharpenOutputBuffer(
        id<MTLDevice> InDevice,
        FPreparedFrameSlot& Slot,
        NSUInteger W,
        NSUInteger H,
        MTLPixelFormat Fmt,
        MTLTextureUsage RequiredUsage)
    {
        const MTLTextureUsage DesiredUsage = RequiredUsage | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
        if (!Slot.TSRawOutTex || Slot.TSRawW != W || Slot.TSRawH != H || Slot.TSRawFmt != Fmt ||
            (Slot.TSRawUsage & DesiredUsage) != DesiredUsage)
        {
            RetireObjC(Slot.TSRawOutTex);
            MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Fmt width:W height:H mipmapped:NO];
            TD.storageMode = MTLStorageModePrivate;
            TD.usage = DesiredUsage;
            Slot.TSRawOutTex = [InDevice newTextureWithDescriptor:TD];
            Slot.TSRawW = W;
            Slot.TSRawH = H;
            Slot.TSRawFmt = Fmt;
            Slot.TSRawUsage = DesiredUsage;
        }
        return Slot.TSRawOutTex != nil;
    }

    bool EnsurePreparedSlot(
        id<MTLCommandQueue> CmdQueue,
        id<MTLDevice> InDevice,
        int32 SlotIdx,
        NSUInteger W,
        NSUInteger H,
        bool bNeedColorCopy)
    {
        if (SlotIdx < 0 || SlotIdx >= kPrepSlotCount)
        {
            return false;
        }
        if (LastPrepW != W || LastPrepH != H)
        {
            // Synchronously drain queues and tear down FrameInterpolator + TemporalScaler whenever input
            // resolution changes so two _MFXTemporalScalingEffectV4 instances never overlap on MFXDevice/MLIR.
            ValidScene3DCount = 0;
            DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ true);
            LastPrepW = W;
            LastPrepH = H;
        }

        FPreparedFrameSlot& Slot = PrepSlots[SlotIdx];
        if (Slot.PrepW != W || Slot.PrepH != H || !Slot.DepthTex || !Slot.MotionTex)
        {
            RetireObjC(Slot.DepthTex);
            RetireObjC(Slot.MotionTex);
            RetireObjC(Slot.ColorTex);

            MTLTextureDescriptor* DD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:W height:H mipmapped:NO];
            DD.storageMode = MTLStorageModePrivate;
            DD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            Slot.DepthTex = [InDevice newTextureWithDescriptor:DD];

            MTLTextureDescriptor* MD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Float width:W height:H mipmapped:NO];
            MD.storageMode = MTLStorageModePrivate;
            MD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            Slot.MotionTex = [InDevice newTextureWithDescriptor:MD];

            Slot.PrepW = W;
            Slot.PrepH = H;
            Slot.RenderFrame = UINT64_MAX;
            Slot.bTemporalResetThisFrame = false;
        }
        if (!Slot.ExposureTex)
        {
            MTLTextureDescriptor* ED = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Float width:1 height:1 mipmapped:NO];
            ED.storageMode = MTLStorageModePrivate;
            ED.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            Slot.ExposureTex = [InDevice newTextureWithDescriptor:ED];
        }
        if (bNeedColorCopy && !Slot.ColorTex)
        {
            MTLTextureDescriptor* CD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:W height:H mipmapped:NO];
            CD.storageMode = MTLStorageModePrivate;
            CD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            Slot.ColorTex = [InDevice newTextureWithDescriptor:CD];
        }
        return Slot.DepthTex != nil && Slot.MotionTex != nil && Slot.ExposureTex != nil &&
               (!bNeedColorCopy || Slot.ColorTex != nil);
    }

    bool EnsureInterpolatedOutRing(id<MTLDevice> InDevice, NSUInteger W, NSUInteger H, MTLPixelFormat Fmt, MTLTextureUsage ExtraUsage)
    {
        const MTLTextureUsage DesiredUsage = ExtraUsage | MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        if (InterpOutW != W || InterpOutH != H || InterpOutFmt != Fmt ||
            !InterpolatedOutRing[0] || !InterpolatedOutRing[1] || !InterpolatedOutRing[2])
        {
            RetireInterpolatedOutRing();
            for (int32 Idx = 0; Idx < kPrepSlotCount; ++Idx)
            {
                MTLTextureDescriptor* OutTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Fmt width:W height:H mipmapped:NO];
                OutTD.storageMode = MTLStorageModePrivate;
                OutTD.usage = DesiredUsage;
                InterpolatedOutRing[Idx] = [InDevice newTextureWithDescriptor:OutTD];
            }
            InterpOutW = W;
            InterpOutH = H;
            InterpOutFmt = Fmt;
            CurInterpOutSlot = 0;
        }
        return InterpolatedOutRing[0] != nil && InterpolatedOutRing[1] != nil && InterpolatedOutRing[2] != nil;
    }

    void EncodePreparePass(
        id<MTLCommandBuffer> CmdBuf,
        const FPreparedFrameSlot& Slot,
        id<MTLTexture> InDepthTex,
        id<MTLTexture> InVelTex,
        id<MTLTexture> InColorTex,
        id<MTLTexture> InEyeAdaptTex,
        const FPrepareParamsMSL& Params)
    {
        const MTLPixelFormat DepthFmt = InDepthTex.pixelFormat;
        const bool bIsDepthFormat = (DepthFmt == MTLPixelFormatDepth32Float ||
                                     DepthFmt == MTLPixelFormatDepth32Float_Stencil8 ||
                                     DepthFmt == MTLPixelFormatDepth16Unorm);
        id<MTLComputePipelineState> PSO = bIsDepthFormat ? PrepareDepthPSO : PrepareFloatPSO;

        id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
        Enc.label = @"DragonMetalFX.PrepareInputs";
        [Enc setComputePipelineState:PSO];
        [Enc setTexture:InDepthTex atIndex:0];
        [Enc setTexture:(InVelTex ? InVelTex : DummyReadTex) atIndex:1];
        [Enc setTexture:((Params.CopyColor && InColorTex) ? InColorTex : DummyReadTex) atIndex:2];
        [Enc setTexture:Slot.DepthTex atIndex:3];
        [Enc setTexture:Slot.MotionTex atIndex:4];
        [Enc setTexture:((Params.CopyColor && Slot.ColorTex) ? Slot.ColorTex : DummyWriteHalfTex) atIndex:5];
        [Enc setTexture:((Params.HasEyeAdaptation && InEyeAdaptTex) ? InEyeAdaptTex : DummyReadTex) atIndex:6];
        [Enc setTexture:Slot.ExposureTex atIndex:7];
        [Enc setBytes:&Params length:sizeof(FPrepareParamsMSL) atIndex:0];

        const MTLSize ThreadgroupSize = MTLSizeMake(16, 16, 1);
        const MTLSize Threadgroups = MTLSizeMake((Params.InputWidth + 15) / 16, (Params.InputHeight + 15) / 16, 1);
        [Enc dispatchThreadgroups:Threadgroups threadsPerThreadgroup:ThreadgroupSize];
        [Enc endEncoding];
    }

    void EncodeUpscaleFallbackPass(
        id<MTLCommandBuffer> CmdBuf,
        id<MTLTexture> InColorTex,
        id<MTLTexture> OutColorTex,
        int32 SrcMinX,
        int32 SrcMinY,
        NSUInteger InW,
        NSUInteger InH,
        NSUInteger OutW,
        NSUInteger OutH)
    {
        if (!UpscaleFallbackPSO || !InColorTex || !OutColorTex || OutW == 0 || OutH == 0)
        {
            return;
        }
        FCopyScene3DParamsMSL FallbackParams{};
        FallbackParams.SrcMinX = uint32(FMath::Max(0, SrcMinX));
        FallbackParams.SrcMinY = uint32(FMath::Max(0, SrcMinY));
        FallbackParams.SrcWidth = uint32(FMath::Max<NSUInteger>(1, InW));
        FallbackParams.SrcHeight = uint32(FMath::Max<NSUInteger>(1, InH));
        FallbackParams.DstWidth = uint32(OutW);
        FallbackParams.DstHeight = uint32(OutH);

        id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
        Enc.label = @"DragonMetalFX.UpscaleFallbackHDR";
        [Enc setComputePipelineState:UpscaleFallbackPSO];
        [Enc setTexture:InColorTex atIndex:0];
        [Enc setTexture:OutColorTex atIndex:1];
        [Enc setBytes:&FallbackParams length:sizeof(FCopyScene3DParamsMSL) atIndex:0];
        [Enc dispatchThreadgroups:MTLSizeMake((OutW + 15) / 16, (OutH + 15) / 16, 1)
            threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
        [Enc endEncoding];
    }

    void EncodeFrameInterpolatorPassOnQueue(
        id<MTLCommandQueue> CmdQueue,
        id<MTLTexture> OptionalUITex,
        bool bAllowDrawablePresent,
        bool bForceOffscreenSlotCapture = false)
    {
        PurgeCompletedRetirements(false);

        if (!bPendingFrameForFI)
        {
            if (bAllowDrawablePresent && bPresentLayerWantedVisible.load(std::memory_order_relaxed))
            {
                SetPresentLayerWantedVisible(false);
            }
            return;
        }
        bPendingFrameForFI = false;
        const int32 SlotIdx = PendingPrepSlot;
        PendingPrepSlot = -1;

        if (!bFrameInterpEnabled.load(std::memory_order_relaxed) || !bFrameInterpSupported.load(std::memory_order_relaxed))
        {
            if (bAllowDrawablePresent)
            {
                SetPresentLayerWantedVisible(false);
            }
            return;
        }

        if (@available(macOS 26.0, *))
        {
            if (!Device || SlotIdx < 0 || SlotIdx >= kPrepSlotCount)
            {
                if (bAllowDrawablePresent)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }
            const FPreparedFrameSlot& Slot = PrepSlots[SlotIdx];
            if (!Slot.DepthTex || !Slot.MotionTex ||
                Slot.PrepW < 32 || Slot.PrepH < 32 || Scene3DW < Slot.PrepW || Scene3DH < Slot.PrepH ||
                Slot.DepthTex.width != Slot.PrepW || Slot.DepthTex.height != Slot.PrepH ||
                Slot.MotionTex.width != Slot.PrepW || Slot.MotionTex.height != Slot.PrepH ||
                Slot.RenderFrame != PendingFrameCounter)
            {
                if (bAllowDrawablePresent)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }

            const FDragonMetalFX::FScaleValidationResult ScaleCheck = FDragonMetalFX::ValidateScalePair(
                uint32(Slot.PrepW), uint32(Slot.PrepH), uint32(Scene3DW), uint32(Scene3DH),
                MinScaleFactor, MaxScaleFactor);
            if (!ScaleCheck.bValid)
            {
                ValidationRejections.fetch_add(1, std::memory_order_relaxed);
                FrameInterpFallbacks.fetch_add(1, std::memory_order_relaxed);
                if (bAllowDrawablePresent)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }

            id<MTLTexture> CurColor = Scene3DTex[CurScene3DSlot];
            id<MTLTexture> PrevColor = Scene3DTex[1 - CurScene3DSlot];
            if (!CurColor || !PrevColor ||
                CurColor.width != Scene3DW || CurColor.height != Scene3DH ||
                PrevColor.width != Scene3DW || PrevColor.height != Scene3DH)
            {
                if (bAllowDrawablePresent)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }

            // Smooth engine frame interval. When native engine FPS approaches the display refresh ceiling,
            // route frames as bRealOnly=true through the SAME PresentLayer FIFO rather than toggling PresentLayer.hidden!
            SmoothedFrameDt = FMath::Lerp(SmoothedFrameDt, FMath::Clamp(PendingDeltaTime, 1.0f / 500.0f, 0.25f), 0.20f);
            const float MaxHz = float(FMath::Clamp(ScreenMaxFPS.load(std::memory_order_relaxed), 30, 480));
            const bool bNearRefreshCap = (SmoothedFrameDt < (1.08f / MaxHz));

            // Adapt FIPresentFmt for next frame if BackBuffer uses a different pixel format than initial default.
            if (OptionalUITex != nil && OptionalUITex.pixelFormat != FIPresentFmt &&
                (OptionalUITex.pixelFormat == MTLPixelFormatRGB10A2Unorm ||
                 OptionalUITex.pixelFormat == MTLPixelFormatBGRA8Unorm ||
                 OptionalUITex.pixelFormat == MTLPixelFormatRGBA16Float))
            {
                FIPresentFmt = OptionalUITex.pixelFormat;
            }

            // Hard UI invariant: whenever OptionalUITex is supplied, NEVER fall back to encoding FI with uiTexture=nil
            // (which would produce a 100% UI-less frame on format/bounds mismatch).
            if (OptionalUITex != nil)
            {
                const bool bCompatibleUI = (OptionalUITex.storageMode == MTLStorageModePrivate &&
                                            OptionalUITex.pixelFormat == Scene3DFmt &&
                                            NSUInteger(PendingOutMinX) + Scene3DW <= OptionalUITex.width &&
                                            NSUInteger(PendingOutMinY) + Scene3DH <= OptionalUITex.height);
                if (!bCompatibleUI)
                {
                    return;
                }
            }

            const bool bWantScalerLink = bTemporalEnabled.load(std::memory_order_relaxed) &&
                                         TemporalScaler != nil &&
                                         TSInW == Slot.PrepW && TSInH == Slot.PrepH &&
                                         TSOutW == Scene3DW && TSOutH == Scene3DH;

            if (!FrameInterpolatorObj ||
                FIInW != Slot.PrepW || FIInH != Slot.PrepH ||
                FIOutW != Scene3DW || FIOutH != Scene3DH ||
                InterpOutFmt != Scene3DFmt ||
                bFIBoundWithScaler != bWantScalerLink)
            {
                DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ false);

                Class FIDescCls = NSClassFromString(@"MTLFXFrameInterpolatorDescriptor");
                if (!FIDescCls)
                {
                    return;
                }
                EnsureCrashSafeMetalFXBackendEnv();
                MTLFXFrameInterpolatorDescriptor* FIDesc = [[FIDescCls alloc] init];
                FIDesc.colorTextureFormat = Scene3DFmt;
                FIDesc.outputTextureFormat = Scene3DFmt;
                FIDesc.uiTextureFormat = Scene3DFmt;
                FIDesc.depthTextureFormat = MTLPixelFormatR32Float;
                FIDesc.motionTextureFormat = MTLPixelFormatRG16Float;
                FIDesc.inputWidth = Slot.PrepW;
                FIDesc.inputHeight = Slot.PrepH;
                FIDesc.outputWidth = Scene3DW;
                FIDesc.outputHeight = Scene3DH;
                if (bWantScalerLink)
                {
                    FIDesc.scaler = TemporalScaler;
                }

                id<MTLFXFrameInterpolator> CreatedFI = nil;
                @try
                {
                    CreatedFI = [FIDesc newFrameInterpolatorWithDevice:Device];
                }
                @catch (NSException* Ex)
                {
                    CaughtObjCExceptions.fetch_add(1, std::memory_order_relaxed);
                    FrameInterpFallbacks.fetch_add(1, std::memory_order_relaxed);
                    RecordError(FString::Printf(TEXT("FICreateException(%s): %s"),
                        UTF8_TO_TCHAR([[Ex name] UTF8String]),
                        Ex.reason ? UTF8_TO_TCHAR([[Ex reason] UTF8String]) : TEXT("nil")));
                    CreatedFI = nil;
                }
                DRAGON_OBJC_RELEASE(FIDesc);
                if (!CreatedFI)
                {
                    if (bAllowDrawablePresent)
                    {
                        SetPresentLayerWantedVisible(false);
                    }
                    return;
                }
                FrameInterpolatorObj = CreatedFI;
                FIInW = Slot.PrepW;
                FIInH = Slot.PrepH;
                FIOutW = Scene3DW;
                FIOutH = Scene3DH;
                bFIBoundWithScaler = bWantScalerLink;
                bFIForceReset.store(true, std::memory_order_release);

                EnsureInterpolatedOutRing(Device, Scene3DW, Scene3DH, Scene3DFmt, CreatedFI.outputTextureUsage);
            }

            id<MTLFXFrameInterpolator> FI = (id<MTLFXFrameInterpolator>)FrameInterpolatorObj;
            if (!FI || !EnsureInterpolatedOutRing(Device, Scene3DW, Scene3DH, Scene3DFmt, FI.outputTextureUsage))
            {
                if (bAllowDrawablePresent)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }

            const bool bForcedFIReset = bFIForceReset.exchange(false, std::memory_order_acq_rel);
            const bool bReset = bForcedFIReset || PendingCameraCut || Slot.bTemporalResetThisFrame || (ValidScene3DCount < 2);

            const NSUInteger HostW = bAllowDrawablePresent ? NSUInteger(HostDrawW.load(std::memory_order_acquire)) : 0;
            const NSUInteger HostH = bAllowDrawablePresent ? NSUInteger(HostDrawH.load(std::memory_order_acquire)) : 0;
            const MTLPixelFormat HostFmt = bAllowDrawablePresent
                ? (MTLPixelFormat)HostPixelFmt.load(std::memory_order_acquire)
                : MTLPixelFormatInvalid;
            const bool bHostMatches = bAllowDrawablePresent &&
                                      bWindowVisible.load(std::memory_order_relaxed) &&
                                      bPresentLayerReady.load(std::memory_order_acquire) &&
                                      PresentLayer != nil &&
                                      OptionalUITex != nil &&
                                      HostW == OptionalUITex.width &&
                                      HostH == OptionalUITex.height &&
                                      HostFmt == InterpOutFmt &&
                                      NSUInteger(PendingOutMinX) + InterpOutW <= HostW &&
                                      NSUInteger(PendingOutMinY) + InterpOutH <= HostH;

            if (bAllowDrawablePresent && !bHostMatches)
            {
                SetPresentLayerWantedVisible(false);
            }

            FKeepAliveBagRef KeepAlive = MakeKeepAliveBag();
            int32 ChosenSlot = 0;
            uint64 GpuReadyVal = 0;
            uint64 PaceMidVal = 0;
            uint64 PaceRealVal = 0;
            uint64 CapturedEpoch = 0;
            FDragonMetalFXPresentPacer::FSlotLeasePtr SlotLease;
            bool bPairedWindowPresent = false;
            const bool bItemRealOnly = bReset || bNearRefreshCap;

            if (bHostMatches)
            {
                if (EnsurePacerReady(Device) && EnsurePacedRealBuffers(Device, HostW, HostH, HostFmt, FI.uiTextureUsage))
                {
                    // Generous 100ms 2-in-flight FIFO backpressure: never overwrite an unpresented slot, and never
                    // toggle PresentLayer.hidden or abort mid-flight frame pairs on transient frame spikes or bReset!
                    bPairedWindowPresent = Pacer.AcquireSlotWithBackpressure(
                        /*MaxInFlightSlots=*/ 2,
                        /*MaxWaitSec=*/ 0.100,
                        KeepAlive,
                        ChosenSlot,
                        GpuReadyVal,
                        PaceMidVal,
                        PaceRealVal,
                        CapturedEpoch,
                        SlotLease);
                }
                if (!bPairedWindowPresent)
                {
                    ChosenSlot = Pacer.PickAvailableSlotForOffscreen();
                }
            }
            else
            {
                if (bForceOffscreenSlotCapture && OptionalUITex != nil)
                {
                    EnsurePacedRealBuffers(Device, OptionalUITex.width, OptionalUITex.height, Scene3DFmt, FI.uiTextureUsage);
                }
                ChosenSlot = Pacer.PickAvailableSlotForOffscreen();
            }

            const bool bCaptureRealSlot = bPairedWindowPresent ||
                                          (bForceOffscreenSlotCapture && OptionalUITex != nil &&
                                           PacedRealFrameTex[ChosenSlot] != nil);
            id<MTLTexture> RealSlotTex = bCaptureRealSlot ? PacedRealFrameTex[ChosenSlot] : nil;

            const bool bCanReuseRealSlotForUI = (OptionalUITex != nil &&
                                                 RealSlotTex != nil &&
                                                 PendingOutMinX == 0 &&
                                                 PendingOutMinY == 0 &&
                                                 Scene3DW == RealSlotTex.width &&
                                                 Scene3DH == RealSlotTex.height);
            bool bUseSlotUITex = false;
            if (OptionalUITex != nil && !bCanReuseRealSlotForUI)
            {
                if (!EnsureSlotUITextures(Device, Scene3DW, Scene3DH, Scene3DFmt, FI.uiTextureUsage))
                {
                    return;
                }
                bUseSlotUITex = true;
            }

            CurInterpOutSlot = ChosenSlot;
            id<MTLTexture> InterpOutTex = InterpolatedOutRing[ChosenSlot];
            id<MTLTexture> UITexForFI = (OptionalUITex == nil)
                ? nil
                : (bCanReuseRealSlotForUI ? RealSlotTex : SlotUITex[ChosenSlot]);

            FString TexErr;
            if (!ValidateMetalTextureForMetalFX(CurColor, Scene3DW, Scene3DH, Scene3DFmt, FI.colorTextureUsage, TEXT("FICurColor"), TexErr) ||
                !ValidateMetalTextureForMetalFX(PrevColor, Scene3DW, Scene3DH, Scene3DFmt, FI.colorTextureUsage, TEXT("FIPrevColor"), TexErr) ||
                !ValidateMetalTextureForMetalFX(Slot.DepthTex, Slot.PrepW, Slot.PrepH, MTLPixelFormatR32Float, FI.depthTextureUsage, TEXT("FIDepth"), TexErr) ||
                !ValidateMetalTextureForMetalFX(Slot.MotionTex, Slot.PrepW, Slot.PrepH, MTLPixelFormatRG16Float, FI.motionTextureUsage, TEXT("FIMotion"), TexErr) ||
                !ValidateMetalTextureForMetalFX(InterpOutTex, Scene3DW, Scene3DH, Scene3DFmt, FI.outputTextureUsage, TEXT("FIOut"), TexErr) ||
                (UITexForFI != nil && !ValidateMetalTextureForMetalFX(UITexForFI, Scene3DW, Scene3DH, Scene3DFmt, FI.uiTextureUsage, TEXT("FIUI"), TexErr)))
            {
                ValidationRejections.fetch_add(1, std::memory_order_relaxed);
                FrameInterpFallbacks.fetch_add(1, std::memory_order_relaxed);
                RecordError(FString::Printf(TEXT("FIValidationRejected: %s"), *TexErr));
                if (bAllowDrawablePresent && !bHostMatches)
                {
                    SetPresentLayerWantedVisible(false);
                }
                return;
            }

            ThrottleInFlightIfNeeded(kMaxInFlightCmdBuffers, 0.050);
            id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
            if (!CmdBuf)
            {
                return;
            }
            CmdBuf.label = @"DragonMetalFX.FrameInterpolator";

            // Snapshot UE's single shared BackBufferMTL into our 3-slot isolated ring at the VERY BEGINNING of CmdBuf
            // so Frame N+1 can never overwrite UI pixels while FrameInterpolator or PresentPacer is reading them!
            if (bCaptureRealSlot && RealSlotTex && OptionalUITex)
            {
                id<MTLBlitCommandEncoder> RealBlit = [CmdBuf blitCommandEncoder];
                RealBlit.label = @"DragonMetalFX.SnapshotPacedRealAndUI";
                [RealBlit copyFromTexture:OptionalUITex
                              sourceSlice:0
                              sourceLevel:0
                             sourceOrigin:MTLOriginMake(0, 0, 0)
                               sourceSize:MTLSizeMake(OptionalUITex.width, OptionalUITex.height, 1)
                                toTexture:RealSlotTex
                         destinationSlice:0
                         destinationLevel:0
                        destinationOrigin:MTLOriginMake(0, 0, 0)];
                [RealBlit endEncoding];
            }
            if (bUseSlotUITex && UITexForFI && OptionalUITex)
            {
                id<MTLBlitCommandEncoder> UIBlit = [CmdBuf blitCommandEncoder];
                UIBlit.label = @"DragonMetalFX.SnapshotSlotUI";
                [UIBlit copyFromTexture:OptionalUITex
                            sourceSlice:0
                            sourceLevel:0
                           sourceOrigin:MTLOriginMake(PendingOutMinX, PendingOutMinY, 0)
                             sourceSize:MTLSizeMake(Scene3DW, Scene3DH, 1)
                              toTexture:UITexForFI
                       destinationSlice:0
                       destinationLevel:0
                      destinationOrigin:MTLOriginMake(0, 0, 0)];
                [UIBlit endEncoding];
            }

            const float SafeDt = FMath::IsFinite(PendingDeltaTime) ? FMath::Clamp(PendingDeltaTime, 1.0f / 240.0f, 0.25f) : (1.0f / 60.0f);
            const float SafeNear = FMath::IsFinite(PendingNear) ? FMath::Max(PendingNear, 0.1f) : 10.0f;
            const float SafeFar = FMath::IsFinite(PendingFar) ? FMath::Max(PendingFar, SafeNear + 100.0f) : (SafeNear + 100000.0f);
            const float SafeFOV = FMath::IsFinite(PendingFOVDeg) ? FMath::Clamp(PendingFOVDeg, 10.0f, 160.0f) : 60.0f;
            const float SafeAspect = FMath::IsFinite(PendingAspect) ? FMath::Max(PendingAspect, 0.25f) : (16.0f / 9.0f);
            const float RawJitterSign = CVarDragonMetalFXJitterSign.GetValueOnAnyThread();
            const float SafeJitterSign = FMath::IsFinite(RawJitterSign) ? RawJitterSign : 1.0f;
            const float SafeJitterX = FMath::IsFinite(PendingJitterX) ? (PendingJitterX * SafeJitterSign) : 0.0f;
            const float SafeJitterY = FMath::IsFinite(PendingJitterY) ? (PendingJitterY * SafeJitterSign) : 0.0f;

            // Preserve FD2 pure-3D CurColor/PrevColor + lossless 2D UI separation (uiTextureComposited = YES)
            // so 4K portraits and CC fonts remain 100% crisp with zero optical-flow jelly distortion.
            FI.colorTexture = CurColor;
            FI.prevColorTexture = bReset ? CurColor : PrevColor;
            FI.depthTexture = Slot.DepthTex;
            FI.motionTexture = Slot.MotionTex;
            FI.uiTexture = UITexForFI;
            FI.uiTextureComposited = (UITexForFI != nil) ? YES : NO;
            FI.outputTexture = InterpOutTex;
            FI.motionVectorScaleX = 1.0f;
            FI.motionVectorScaleY = 1.0f;
            FI.deltaTime = SafeDt;
            FI.nearPlane = SafeNear;
            FI.farPlane = SafeFar;
            FI.fieldOfView = SafeFOV;
            FI.aspectRatio = SafeAspect;
            FI.jitterOffsetX = SafeJitterX;
            FI.jitterOffsetY = SafeJitterY;
            FI.depthReversed = YES;
            FI.shouldResetHistory = bReset ? YES : NO;

            bool bFIEncodeSucceeded = true;
            @try
            {
                [FI encodeToCommandBuffer:CmdBuf];
            }
            @catch (NSException* Ex)
            {
                bFIEncodeSucceeded = false;
                CaughtObjCExceptions.fetch_add(1, std::memory_order_relaxed);
                FrameInterpFallbacks.fetch_add(1, std::memory_order_relaxed);
                RecordError(FString::Printf(TEXT("FIEncodeException(%s): %s"),
                    UTF8_TO_TCHAR([[Ex name] UTF8String]),
                    Ex.reason ? UTF8_TO_TCHAR([[Ex reason] UTF8String]) : TEXT("nil")));
                FIInW = 0;
                bFIForceReset.store(true, std::memory_order_release);
            }

            AddKeepAlive(KeepAlive, (id)FI);
            if (bWantScalerLink)
            {
                AddKeepAlive(KeepAlive, (id)TemporalScaler);
            }
            AddKeepAlive(KeepAlive, (id)CurColor);
            AddKeepAlive(KeepAlive, (id)PrevColor);
            AddKeepAlive(KeepAlive, (id)Slot.DepthTex);
            AddKeepAlive(KeepAlive, (id)Slot.MotionTex);
            AddKeepAlive(KeepAlive, (id)UITexForFI);
            AddKeepAlive(KeepAlive, (id)RealSlotTex);
            AddKeepAlive(KeepAlive, (id)OptionalUITex);
            AddKeepAlive(KeepAlive, (id)InterpOutTex);

            if (!bFIEncodeSucceeded)
            {
                if (bPairedWindowPresent)
                {
                    Pacer.ForceAdvanceGatesTo(GpuReadyVal, PaceRealVal);
                }
                const uint64 AbortTicket = RegisterInFlightTicket();
                FDragonMetalFXState* AbortStatePtr = this;
                [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer>) {
                    (void)KeepAlive;
                    AbortStatePtr->CompleteInFlightTicket(AbortTicket);
                }];
                [CmdBuf commit];
                return;
            }

            const float PacedDt = SmoothedFrameDt;
            if (bPairedWindowPresent)
            {
                if (id<MTLSharedEvent> GpuEv = Pacer.GetGpuReadyEvent())
                {
                    [CmdBuf encodeSignalEvent:GpuEv value:GpuReadyVal];
                }
            }

            FrameInterpEncodedFrames.fetch_add(1, std::memory_order_relaxed);
            const uint64 CmdTicket = RegisterInFlightTicket();
            FDragonMetalFXState* StatePtr = this;

            [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer> DoneBuf) {
                (void)KeepAlive;
                const bool bOk = (DoneBuf.status == MTLCommandBufferStatusCompleted && DoneBuf.error == nil);
                if (bOk)
                {
                    StatePtr->FrameInterpCompletedFrames.fetch_add(1, std::memory_order_relaxed);
                    if (bPairedWindowPresent)
                    {
                        StatePtr->Pacer.NotifyRenderFrameGpuCompleted(PaceMidVal, PaceRealVal, CapturedEpoch, double(PacedDt), bItemRealOnly);
                    }
                }
                else
                {
                    StatePtr->FrameInterpGpuErrors.fetch_add(1, std::memory_order_relaxed);
                    if (DoneBuf.error)
                    {
                        StatePtr->RecordError(FString::Printf(TEXT("FIGpuError: %s"),
                            UTF8_TO_TCHAR([[DoneBuf.error localizedDescription] UTF8String])));
                    }
                    if (bPairedWindowPresent)
                    {
                        StatePtr->Pacer.ForceAdvanceGatesTo(GpuReadyVal, PaceRealVal);
                    }
                }
                StatePtr->CompleteInFlightTicket(CmdTicket);
            }];
            [CmdBuf commit];

            if (bPairedWindowPresent && RealSlotTex)
            {
                const int32 DisplayMaxHz = FMath::Clamp(ScreenMaxFPS.load(std::memory_order_relaxed), 30, 480);
                // Enforce >=70% of 1 VSync minimum hold on >=100Hz displays so Mid and Real never collapse into
                // the same VSync, while leaving 30% headroom against fractional ProMotion/VRR crystal jitter.
                const double MinHoldSec = (!bItemRealOnly && DisplayMaxHz >= 100) ? (0.70 / double(DisplayMaxHz)) : 0.0;

                FDragonMetalFXPresentPacer::FPairedWorkItem WorkItem{};
                WorkItem.SlotIndex = ChosenSlot;
                WorkItem.SequenceIndex = ++NextPairedSequenceIndex;
                WorkItem.GpuReadyVal = GpuReadyVal;
                WorkItem.PaceMidVal = PaceMidVal;
                WorkItem.PaceRealVal = PaceRealVal;
                WorkItem.ItemEpoch = CapturedEpoch;
                WorkItem.FrameDtSec = double(PacedDt);
                WorkItem.MinPresentDurationSec = MinHoldSec;
                WorkItem.HostW = HostW;
                WorkItem.HostH = HostH;
                WorkItem.HostFmt = HostFmt;
                WorkItem.OutMinX = NSUInteger(PendingOutMinX);
                WorkItem.OutMinY = NSUInteger(PendingOutMinY);
                WorkItem.InterpW = InterpOutW;
                WorkItem.InterpH = InterpOutH;
                WorkItem.bStandaloneLayer = false;
                WorkItem.bRealOnly = bItemRealOnly;
                WorkItem.LayerRef = TObjCRetained<CAMetalLayer*>(PresentLayer);
                WorkItem.InterpTexRef = TObjCRetained<id<MTLTexture>>(InterpOutTex);
                WorkItem.RealTexRef = TObjCRetained<id<MTLTexture>>(RealSlotTex);
                WorkItem.Lease = MoveTemp(SlotLease);

                Pacer.EnqueuePairedPresent(MoveTemp(WorkItem));
            }
        }
    }

    void ReleaseGPUResources()
    {
        bPresentLayerReady.store(false, std::memory_order_release);
        bPresentLayerWantedVisible.store(false, std::memory_order_release);

        Pacer.ShutdownAndRelease();
        WaitForAllInFlight(2.0);

        if (PresentLayer)
        {
            TObjCRetained<CAMetalLayer*> LayerToRemove(PresentLayer);
            DRAGON_OBJC_RELEASE(PresentLayer);
            if ([NSThread isMainThread])
            {
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                LayerToRemove.Get().hidden = YES;
                [LayerToRemove.Get() removeFromSuperlayer];
                [CATransaction commit];
            }
            else
            {
                dispatch_async(dispatch_get_main_queue(), ^{
                    [CATransaction begin];
                    [CATransaction setDisableActions:YES];
                    LayerToRemove.Get().hidden = YES;
                    [LayerToRemove.Get() removeFromSuperlayer];
                    [CATransaction commit];
                });
            }
        }
        HostMetalLayer = nil;
        LastOSWindowHandle = nullptr;
        LastWindowSyncW = 0;
        LastWindowSyncH = 0;
        PeriodicWindowSyncTick = 0;
        HostDrawW.store(0, std::memory_order_relaxed);
        HostDrawH.store(0, std::memory_order_relaxed);
        HostPixelFmt.store(0, std::memory_order_relaxed);

        for (int32 Idx = 0; Idx < kPrepSlotCount; ++Idx)
        {
            RetireObjC(SlotUITex[Idx]);
        }
        SlotUIW = 0;
        SlotUIH = 0;
        SlotUIFmt = MTLPixelFormatInvalid;
        SlotUIUsage = MTLTextureUsageUnknown;

        for (int32 Idx = 0; Idx < 3; ++Idx)
        {
            RetireObjC(PacedRealFrameTex[Idx]);
        }
        PacedRealW = 0;
        PacedRealH = 0;
        PacedRealFmt = MTLPixelFormatInvalid;
        PacedRealUsage = MTLTextureUsageUnknown;

        // Always release FrameInterpolator BEFORE TemporalScaler as sole owner after queue drain.
        DrainQueuesAndDestroyEffects(nil, /*bDestroyTemporalScaler=*/ true);

        RetireObjC(Scene3DTex[0]);
        RetireObjC(Scene3DTex[1]);
        Scene3DW = 0;
        Scene3DH = 0;
        Scene3DFmt = MTLPixelFormatInvalid;
        CurScene3DSlot = 0;
        ValidScene3DCount = 0;

        for (int32 Idx = 0; Idx < kPrepSlotCount; ++Idx)
        {
            FPreparedFrameSlot& Slot = PrepSlots[Idx];
            RetireObjC(Slot.TSRawOutTex);
            RetireObjC(Slot.DepthTex);
            RetireObjC(Slot.MotionTex);
            RetireObjC(Slot.ColorTex);
            RetireObjC(Slot.ExposureTex);
            Slot = FPreparedFrameSlot{};
        }
        ActivePrepSlot = 0;
        LastPreparedSlot = -1;
        LastPrepW = 0;
        LastPrepH = 0;
        PreparedRenderFrame = UINT64_MAX;
        bPendingFrameForFI = false;
        PendingPrepSlot = -1;

        PurgeCompletedRetirements(true);

        DRAGON_OBJC_RELEASE(DummyReadTex);
        DRAGON_OBJC_RELEASE(DummyWriteHalfTex);
        DRAGON_OBJC_RELEASE(PrepareDepthPSO);
        DRAGON_OBJC_RELEASE(PrepareFloatPSO);
        DRAGON_OBJC_RELEASE(CopyScene3DPSO);
        DRAGON_OBJC_RELEASE(UpscaleFallbackPSO);
        DRAGON_OBJC_RELEASE(SharpenCASPSO);
        DRAGON_OBJC_RELEASE(ShaderLib);
        Device = nil;
    }
};

static FDragonMetalFXState GMetalFX;

static bool IsPrimaryGameView(const FSceneView& View)
{
    if (!View.Family || !View.Family->Scene)
    {
        return false;
    }
    const FEngineShowFlags& Flags = View.Family->EngineShowFlags;
    if (!Flags.Rendering || Flags.HitProxies || Flags.Wireframe)
    {
        return false;
    }
    if (View.bIsSceneCapture || View.bIsPlanarReflection || View.bIsReflectionCapture)
    {
        return false;
    }
    return true;
}

static FMatrix44f BuildClipToPrevClip(
    const FSceneView& View,
    bool bHasPrev,
    const FMatrix& PrevTranslatedWorldToClipNoAA,
    const FVector& PrevPreViewTranslation,
    FMatrix& OutCurTranslatedWorldToClipNoAA,
    FVector& OutCurPreViewTranslation)
{
    OutCurTranslatedWorldToClipNoAA = View.ViewMatrices.GetTranslatedViewMatrix() * View.ViewMatrices.ComputeProjectionNoAAMatrix();
    OutCurPreViewTranslation = View.ViewMatrices.GetPreViewTranslation();

    if (!bHasPrev || View.bCameraCut)
    {
        return FMatrix44f::Identity;
    }

    const FMatrix ClipToTranslatedWorldNoAA = OutCurTranslatedWorldToClipNoAA.Inverse();
    const FVector DeltaPreView = PrevPreViewTranslation - OutCurPreViewTranslation;
    const FMatrix ClipToPrev = ClipToTranslatedWorldNoAA * FTranslationMatrix(DeltaPreView) * PrevTranslatedWorldToClipNoAA;
    return FMatrix44f(ClipToPrev);
}

static void FillMatrixColumns(const FMatrix44f& M, FPrepareParamsMSL& OutParams)
{
    OutParams.ClipToPrevCol0 = FVector4f(M.M[0][0], M.M[1][0], M.M[2][0], M.M[3][0]);
    OutParams.ClipToPrevCol1 = FVector4f(M.M[0][1], M.M[1][1], M.M[2][1], M.M[3][1]);
    OutParams.ClipToPrevCol2 = FVector4f(M.M[0][2], M.M[1][2], M.M[2][2], M.M[3][2]);
    OutParams.ClipToPrevCol3 = FVector4f(M.M[0][3], M.M[1][3], M.M[2][3], M.M[3][3]);
}

class FDragonMetalFXTemporalUpscaler final : public UE::Renderer::Private::ITemporalUpscaler
{
public:
    virtual const TCHAR* GetDebugName() const override
    {
        return GDragonMetalFXDebugName;
    }

    virtual float GetMinUpsampleResolutionFraction() const override
    {
        return 1.0f / FMath::Max(GMetalFX.MaxScaleFactor, 1.0f);
    }

    virtual float GetMaxUpsampleResolutionFraction() const override
    {
        return 1.0f / FMath::Max(GMetalFX.MinScaleFactor, 0.5f);
    }

    virtual ITemporalUpscaler* Fork_GameThread(const FSceneViewFamily&) const override
    {
        return new FDragonMetalFXTemporalUpscaler();
    }

    virtual FOutputs AddPasses(
        FRDGBuilder& GraphBuilder,
        const FSceneView& View,
        const FInputs& Inputs) const override
    {
        const FIntPoint InputSize = Inputs.SceneColor.ViewRect.Size();
        const FIntPoint OutputSize = Inputs.OutputViewRect.Size();

        FRDGTextureDesc OutDesc = FRDGTextureDesc::Create2D(
            Inputs.OutputViewRect.Max,
            Inputs.SceneColor.Texture->Desc.Format,
            FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);
        FRDGTextureRef OutputRDG = GraphBuilder.CreateTexture(OutDesc, TEXT("DragonMetalFX.TemporalOutput"));

        const FDragonMetalFXHistory* PrevHist = nullptr;
        if (Inputs.PrevHistory.IsValid() && Inputs.PrevHistory->GetDebugName() == GDragonMetalFXDebugName)
        {
            PrevHist = static_cast<const FDragonMetalFXHistory*>(Inputs.PrevHistory.GetReference());
        }

        const bool bValidPrev = PrevHist != nullptr &&
                                PrevHist->InputSize == InputSize &&
                                PrevHist->OutputSize == OutputSize &&
                                !View.bCameraCut;

        FMatrix CurTranslatedWorldToClipNoAA = FMatrix::Identity;
        FVector CurPreViewTranslation = FVector::ZeroVector;
        const FMatrix44f ClipToPrev = BuildClipToPrevClip(
            View,
            bValidPrev,
            PrevHist ? PrevHist->PrevTranslatedWorldToClipNoAA : FMatrix::Identity,
            PrevHist ? PrevHist->PrevPreViewTranslation : FVector::ZeroVector,
            CurTranslatedWorldToClipNoAA,
            CurPreViewTranslation);

        TRefCountPtr<FDragonMetalFXHistory> NewHist = new FDragonMetalFXHistory();
        NewHist->PrevTranslatedWorldToClipNoAA = CurTranslatedWorldToClipNoAA;
        NewHist->PrevPreViewTranslation = CurPreViewTranslation;
        NewHist->InputSize = InputSize;
        NewHist->OutputSize = OutputSize;
        NewHist->ApproxBytes = uint64(OutputSize.X) * uint64(OutputSize.Y) * 8ull;

        FDragonMetalFXTemporalPassParams* PassParams = GraphBuilder.AllocParameters<FDragonMetalFXTemporalPassParams>();
        PassParams->SceneColor = Inputs.SceneColor.Texture;
        PassParams->SceneDepth = Inputs.SceneDepth.Texture;
        PassParams->SceneVelocity = Inputs.SceneVelocity.Texture;
        PassParams->EyeAdaptation = Inputs.EyeAdaptationTexture;
        PassParams->OutputTexture = OutputRDG;

        const FIntPoint ColorMin = Inputs.SceneColor.ViewRect.Min;
        const FIntPoint DepthMin = Inputs.SceneDepth.ViewRect.Min;
        const FIntPoint VelMin = Inputs.SceneVelocity.IsValid() ? Inputs.SceneVelocity.ViewRect.Min : FIntPoint::ZeroValue;
        const bool bHasVel = Inputs.SceneVelocity.IsValid() &&
                             Inputs.SceneVelocity.Texture != nullptr &&
                             Inputs.SceneVelocity.Texture->Desc.Extent != FIntPoint(1, 1) &&
                             Inputs.SceneVelocity.ViewRect.Min.X >= 0 &&
                             Inputs.SceneVelocity.ViewRect.Min.Y >= 0 &&
                             Inputs.SceneVelocity.ViewRect.Max.X <= Inputs.SceneVelocity.Texture->Desc.Extent.X &&
                             Inputs.SceneVelocity.ViewRect.Max.Y <= Inputs.SceneVelocity.Texture->Desc.Extent.Y;
        const bool bHasEyeAdapt = Inputs.EyeAdaptationTexture != nullptr;
        const FVector2f Jitter = Inputs.TemporalJitterPixels;
        const float PreExposure = FMath::IsFinite(Inputs.PreExposure) && Inputs.PreExposure > 1e-4f ? Inputs.PreExposure : 1.0f;
        const bool bReset = !bValidPrev;
        const uint64 RenderFrame = GFrameCounterRenderThread;

        GMetalFX.LastInputW.store(uint32(FMath::Max(0, InputSize.X)), std::memory_order_relaxed);
        GMetalFX.LastInputH.store(uint32(FMath::Max(0, InputSize.Y)), std::memory_order_relaxed);
        GMetalFX.LastOutputW.store(uint32(FMath::Max(0, OutputSize.X)), std::memory_order_relaxed);
        GMetalFX.LastOutputH.store(uint32(FMath::Max(0, OutputSize.Y)), std::memory_order_relaxed);

        GraphBuilder.AddPass(
            RDG_EVENT_NAME("DragonMetalFX::TemporalUpscale %dx%d -> %dx%d", InputSize.X, InputSize.Y, OutputSize.X, OutputSize.Y),
            PassParams,
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
            [PassParams, InputSize, OutputSize, ColorMin, DepthMin, VelMin, bHasVel, bHasEyeAdapt, ClipToPrev, Jitter, PreExposure, bReset, RenderFrame](FRHICommandListImmediate& RHICmdList)
            {
                FTextureRHIRef ColorRHI = PassParams->SceneColor ? PassParams->SceneColor->GetRHI() : nullptr;
                FTextureRHIRef DepthRHI = PassParams->SceneDepth ? PassParams->SceneDepth->GetRHI() : nullptr;
                FTextureRHIRef VelRHI = (bHasVel && PassParams->SceneVelocity) ? PassParams->SceneVelocity->GetRHI() : nullptr;
                FTextureRHIRef EyeRHI = (bHasEyeAdapt && PassParams->EyeAdaptation) ? PassParams->EyeAdaptation->GetRHI() : nullptr;
                FTextureRHIRef OutRHI = PassParams->OutputTexture ? PassParams->OutputTexture->GetRHI() : nullptr;
                if (!ColorRHI.IsValid() || !DepthRHI.IsValid() || !OutRHI.IsValid() || !IsRHIMetal())
                {
                    return;
                }

                static const bool bIsRenderOffscreen = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));

                EnqueueOnMetalQueue(RHICmdList, TEXT("DragonMetalFX::TemporalUpscale"), [=](MTL::CommandQueue* RawQueue)
                {
                    @autoreleasepool
                    {
                        id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                        id<MTLDevice> Dev = CmdQueue ? CmdQueue.device : nil;
                        id<MTLTexture> InColorMTL = ColorRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, ColorRHI->GetNativeResource()) : nil;
                        id<MTLTexture> InDepthMTL = DepthRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, DepthRHI->GetNativeResource()) : nil;
                        id<MTLTexture> InVelMTL = VelRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, VelRHI->GetNativeResource()) : nil;
                        id<MTLTexture> InEyeMTL = EyeRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, EyeRHI->GetNativeResource()) : nil;
                        id<MTLTexture> OutMTL = OutRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, OutRHI->GetNativeResource()) : nil;
                        if (!CmdQueue || !Dev || !InColorMTL || !InDepthMTL || !OutMTL)
                        {
                            return;
                        }

                        FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
                        GMetalFX.PurgeCompletedRetirements(false);
                        if (!GMetalFX.EnsurePipelines(Dev))
                        {
                            return;
                        }

                        // Flush prior offscreen FrameInterpolator pass while prior frame's slot & TemporalScaler are still coherent.
                        if (bIsRenderOffscreen && GMetalFX.bPendingFrameForFI)
                        {
                            GMetalFX.EncodeFrameInterpolatorPassOnQueue(CmdQueue, nil, false);
                        }

                        const NSUInteger InW = NSUInteger(FMath::Max(1, InputSize.X));
                        const NSUInteger InH = NSUInteger(FMath::Max(1, InputSize.Y));
                        const NSUInteger OutW = NSUInteger(FMath::Max(1, OutputSize.X));
                        const NSUInteger OutH = NSUInteger(FMath::Max(1, OutputSize.Y));

                        auto SubmitFallbackUpscale = [&](const FString& Reason)
                        {
                            GMetalFX.TemporalFallbacks.fetch_add(1, std::memory_order_relaxed);
                            if (!Reason.IsEmpty())
                            {
                                GMetalFX.RecordError(Reason);
                            }
                            GMetalFX.ThrottleInFlightIfNeeded(FDragonMetalFXState::kMaxInFlightCmdBuffers, 0.050);
                            id<MTLCommandBuffer> FallbackBuf = [CmdQueue commandBuffer];
                            if (!FallbackBuf)
                            {
                                return;
                            }
                            FallbackBuf.label = @"DragonMetalFX.TemporalFallback";
                            GMetalFX.EncodeUpscaleFallbackPass(FallbackBuf, InColorMTL, OutMTL, ColorMin.X, ColorMin.Y, InW, InH, OutW, OutH);
                            FKeepAliveBagRef KeepAlive = MakeKeepAliveBag();
                            AddKeepAlive(KeepAlive, (id)InColorMTL);
                            AddKeepAlive(KeepAlive, (id)OutMTL);
                            const uint64 FallbackTicket = GMetalFX.RegisterInFlightTicket();
                            [FallbackBuf addCompletedHandler:^(id<MTLCommandBuffer>) {
                                (void)KeepAlive;
                                GMetalFX.CompleteInFlightTicket(FallbackTicket);
                            }];
                            [FallbackBuf commit];
                        };

                        const NSUInteger ReqColorW = NSUInteger(FMath::Max(0, ColorMin.X)) + InW;
                        const NSUInteger ReqColorH = NSUInteger(FMath::Max(0, ColorMin.Y)) + InH;
                        const NSUInteger ReqDepthW = NSUInteger(FMath::Max(0, DepthMin.X)) + InW;
                        const NSUInteger ReqDepthH = NSUInteger(FMath::Max(0, DepthMin.Y)) + InH;
                        if (InColorMTL.width < ReqColorW || InColorMTL.height < ReqColorH ||
                            InDepthMTL.width < ReqDepthW || InDepthMTL.height < ReqDepthH ||
                            OutMTL.width < OutW || OutMTL.height < OutH)
                        {
                            GMetalFX.ValidationRejections.fetch_add(1, std::memory_order_relaxed);
                            SubmitFallbackUpscale(TEXT("TSInputSubRectOutOfBounds"));
                            return;
                        }

                        const FDragonMetalFX::FScaleValidationResult ScaleCheck = FDragonMetalFX::ValidateScalePair(
                            uint32(InW), uint32(InH), uint32(OutW), uint32(OutH),
                            GMetalFX.MinScaleFactor, GMetalFX.MaxScaleFactor);
                        if (!ScaleCheck.bValid)
                        {
                            GMetalFX.ValidationRejections.fetch_add(1, std::memory_order_relaxed);
                            SubmitFallbackUpscale(FString::Printf(TEXT("TSScaleRejected: %s"), *ScaleCheck.Reason));
                            return;
                        }

                        const int32 SlotIdx = (GMetalFX.ActivePrepSlot + 1) % FDragonMetalFXState::kPrepSlotCount;
                        GMetalFX.ActivePrepSlot = SlotIdx;
                        if (!GMetalFX.EnsurePreparedSlot(CmdQueue, Dev, SlotIdx, InW, InH, /*bNeedColorCopy=*/ true))
                        {
                            SubmitFallbackUpscale(TEXT("TSPreparedSlotAllocFailed"));
                            return;
                        }
                        FPreparedFrameSlot& Slot = GMetalFX.PrepSlots[SlotIdx];

                        const MTLPixelFormat ColorFmt = MTLPixelFormatRGBA16Float;
                        const MTLPixelFormat OutFmt = OutMTL.pixelFormat;
                        const bool bAutoExposure = (CVarDragonMetalFXAutoExposure.GetValueOnAnyThread() != 0);

                        if (!GMetalFX.TemporalScaler ||
                            GMetalFX.TSInW != InW || GMetalFX.TSInH != InH ||
                            GMetalFX.TSOutW != OutW || GMetalFX.TSOutH != OutH ||
                            GMetalFX.TSColorFmt != ColorFmt || GMetalFX.TSOutFmt != OutFmt ||
                            GMetalFX.bTSAutoExposure != bAutoExposure)
                        {
                            // Synchronously drain queues, release FrameInterpolator, and detach prior TemporalScaler
                            // back into PersistentScalerPool before acquiring/creating the target resolution scaler.
                            GMetalFX.DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ true);

                            bool bCreatedFreshTS = false;
                            id<MTLFXTemporalScaler> AcquiredTS = GMetalFX.AcquireOrCreatePersistentTemporalScaler(
                                Dev, InW, InH, OutW, OutH, ColorFmt, OutFmt, bAutoExposure, bCreatedFreshTS);

                            GMetalFX.TemporalScaler = AcquiredTS;
                            GMetalFX.TSInW = InW;
                            GMetalFX.TSInH = InH;
                            GMetalFX.TSOutW = OutW;
                            GMetalFX.TSOutH = OutH;
                            GMetalFX.TSColorFmt = ColorFmt;
                            GMetalFX.TSOutFmt = OutFmt;
                            GMetalFX.bTSAutoExposure = bAutoExposure;
                            GMetalFX.bTSForceReset.store(true, std::memory_order_release);

                            FString InspectedCls;
                            bool bInspected = false, bUseANE = false, bHasAsyncQueue = false;
                            InspectTemporalScalerBackend(AcquiredTS, InspectedCls, bInspected, bUseANE, bHasAsyncQueue);
                            GMetalFX.SetActiveScalerClassThreadSafe(InspectedCls);
                            GMetalFX.bScalerBackendInspected.store(bInspected, std::memory_order_relaxed);
                            GMetalFX.bActiveScalerUseANE.store(bUseANE, std::memory_order_relaxed);
                            GMetalFX.bActiveScalerHasAsyncQueue.store(bHasAsyncQueue, std::memory_order_relaxed);
                        }

                        id<MTLFXTemporalScaler> TS = GMetalFX.TemporalScaler;
                        if (!TS)
                        {
                            SubmitFallbackUpscale(TEXT("TSTemporalScalerNil"));
                            return;
                        }

                        const float Sharpness = FMath::Clamp(CVarDragonMetalFXSharpness.GetValueOnAnyThread(), 0.0f, 1.0f);
                        const float RawJitterSign = CVarDragonMetalFXJitterSign.GetValueOnAnyThread();
                        const float SafeJitterSign = FMath::IsFinite(RawJitterSign) ? RawJitterSign : 1.0f;
                        const bool bUseCAS = (Sharpness > 0.001f) &&
                                             GMetalFX.SharpenCASPSO != nil &&
                                             GMetalFX.EnsureSlotSharpenOutputBuffer(Dev, Slot, OutW, OutH, OutFmt, TS.outputTextureUsage);
                        id<MTLTexture> TargetTSOut = bUseCAS ? Slot.TSRawOutTex : OutMTL;

                        FString TexValidationErr;
                        if (!ValidateMetalTextureForMetalFX(Slot.ColorTex, InW, InH, ColorFmt, TS.colorTextureUsage, TEXT("TSColor"), TexValidationErr) ||
                            !ValidateMetalTextureForMetalFX(Slot.DepthTex, InW, InH, MTLPixelFormatR32Float, TS.depthTextureUsage, TEXT("TSDepth"), TexValidationErr) ||
                            !ValidateMetalTextureForMetalFX(Slot.MotionTex, InW, InH, MTLPixelFormatRG16Float, TS.motionTextureUsage, TEXT("TSMotion"), TexValidationErr) ||
                            (!bAutoExposure && !ValidateMetalTextureForMetalFX(Slot.ExposureTex, 1, 1, MTLPixelFormatR16Float, MTLTextureUsageShaderRead, TEXT("TSExposure"), TexValidationErr)) ||
                            !ValidateMetalTextureForMetalFX(TargetTSOut, OutW, OutH, OutFmt, TS.outputTextureUsage, TEXT("TSOutput"), TexValidationErr))
                        {
                            GMetalFX.ValidationRejections.fetch_add(1, std::memory_order_relaxed);
                            SubmitFallbackUpscale(FString::Printf(TEXT("TSTextureValidationFailed: %s"), *TexValidationErr));
                            return;
                        }

                        const bool bValidVelMTL = InVelMTL != nil &&
                                                  (InVelMTL.width > 1 || InVelMTL.height > 1) &&
                                                  uint32(FMath::Max(0, VelMin.X)) + uint32(InW) <= uint32(InVelMTL.width) &&
                                                  uint32(FMath::Max(0, VelMin.Y)) + uint32(InH) <= uint32(InVelMTL.height);

                        FPrepareParamsMSL Params{};
                        FillMatrixColumns(ClipToPrev, Params);
                        Params.InputWidth = uint32(InW);
                        Params.InputHeight = uint32(InH);
                        Params.ColorMinX = uint32(FMath::Max(0, ColorMin.X));
                        Params.ColorMinY = uint32(FMath::Max(0, ColorMin.Y));
                        Params.DepthMinX = uint32(FMath::Max(0, DepthMin.X));
                        Params.DepthMinY = uint32(FMath::Max(0, DepthMin.Y));
                        Params.VelMinX = uint32(FMath::Max(0, VelMin.X));
                        Params.VelMinY = uint32(FMath::Max(0, VelMin.Y));
                        Params.HasVelocity = bValidVelMTL ? 1u : 0u;
                        Params.CopyColor = 1u;
                        Params.HasEyeAdaptation = InEyeMTL != nil ? 1u : 0u;
                        Params.FallbackExposure = PreExposure;

                        GMetalFX.ThrottleInFlightIfNeeded(FDragonMetalFXState::kMaxInFlightCmdBuffers, 0.050);
                        id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
                        if (!CmdBuf)
                        {
                            return;
                        }
                        CmdBuf.label = @"DragonMetalFX.TemporalScaler";

                        GMetalFX.EncodePreparePass(CmdBuf, Slot, InDepthMTL, bValidVelMTL ? InVelMTL : nil, InColorMTL, InEyeMTL, Params);

                        const bool bForcedReset = GMetalFX.bTSForceReset.exchange(false, std::memory_order_acq_rel);
                        const bool bActualReset = bReset || bForcedReset;
                        const float SafeJitterX = FMath::IsFinite(Jitter.X) ? (Jitter.X * SafeJitterSign) : 0.0f;
                        const float SafeJitterY = FMath::IsFinite(Jitter.Y) ? (Jitter.Y * SafeJitterSign) : 0.0f;

                        // Set all scaler properties BEFORE encodeToCommandBuffer: and NEVER overwrite or nil them
                        // immediately afterwards, because FrameInterpolator linked via FIDesc.scaler reads TS.reset,
                        // TS.inputContentWidth/Height, and TS.dilatedMotionVectors later in the same frame.
                        TS.colorTexture = Slot.ColorTex;
                        TS.depthTexture = Slot.DepthTex;
                        TS.motionTexture = Slot.MotionTex;
                        TS.exposureTexture = bAutoExposure ? nil : Slot.ExposureTex;
                        TS.outputTexture = TargetTSOut;
                        TS.inputContentWidth = InW;
                        TS.inputContentHeight = InH;
                        TS.preExposure = PreExposure;
                        TS.jitterOffsetX = SafeJitterX;
                        TS.jitterOffsetY = SafeJitterY;
                        TS.motionVectorScaleX = 1.0f;
                        TS.motionVectorScaleY = 1.0f;
                        TS.depthReversed = YES;
                        TS.reset = bActualReset ? YES : NO;

                        bool bTSEncodedOk = true;
                        @try
                        {
                            [TS encodeToCommandBuffer:CmdBuf];
                        }
                        @catch (NSException* Ex)
                        {
                            bTSEncodedOk = false;
                            GMetalFX.CaughtObjCExceptions.fetch_add(1, std::memory_order_relaxed);
                            GMetalFX.TemporalFallbacks.fetch_add(1, std::memory_order_relaxed);
                            GMetalFX.RecordError(FString::Printf(TEXT("TSEncodeException(%s): %s"),
                                UTF8_TO_TCHAR([[Ex name] UTF8String]),
                                Ex.reason ? UTF8_TO_TCHAR([[Ex reason] UTF8String]) : TEXT("nil")));
                            GMetalFX.TSInW = 0;
                            GMetalFX.bTSForceReset.store(true, std::memory_order_release);
                            GMetalFX.bFIForceReset.store(true, std::memory_order_release);
                            GMetalFX.EncodeUpscaleFallbackPass(CmdBuf, InColorMTL, OutMTL, ColorMin.X, ColorMin.Y, InW, InH, OutW, OutH);
                        }

                        if (bTSEncodedOk)
                        {
                            Slot.RenderFrame = RenderFrame;
                            Slot.bTemporalResetThisFrame = bActualReset;
                            GMetalFX.PreparedRenderFrame = RenderFrame;
                            GMetalFX.LastPreparedSlot = SlotIdx;

                            if (bUseCAS)
                            {
                                FSharpenCASParamsMSL CasParams{};
                                CasParams.Width = uint32(OutW);
                                CasParams.Height = uint32(OutH);
                                CasParams.Sharpness = Sharpness;
                                CasParams.PreExposure = PreExposure;
                                CasParams.InvPreExposure = 1.0f / FMath::Max(PreExposure, 1e-4f);

                                id<MTLComputeCommandEncoder> CasEnc = [CmdBuf computeCommandEncoder];
                                CasEnc.label = @"DragonMetalFX.SharpenCAS";
                                [CasEnc setComputePipelineState:GMetalFX.SharpenCASPSO];
                                [CasEnc setTexture:Slot.TSRawOutTex atIndex:0];
                                [CasEnc setTexture:OutMTL atIndex:1];
                                [CasEnc setBytes:&CasParams length:sizeof(FSharpenCASParamsMSL) atIndex:0];
                                [CasEnc dispatchThreadgroups:MTLSizeMake((OutW + 15) / 16, (OutH + 15) / 16, 1)
                                       threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                                [CasEnc endEncoding];
                            }

                            GMetalFX.TemporalEncodedFrames.fetch_add(1, std::memory_order_relaxed);
                        }

                        FKeepAliveBagRef KeepAlive = MakeKeepAliveBag();
                        AddKeepAlive(KeepAlive, (id)TS);
                        AddKeepAlive(KeepAlive, (id)InColorMTL);
                        AddKeepAlive(KeepAlive, (id)InDepthMTL);
                        AddKeepAlive(KeepAlive, (id)InVelMTL);
                        AddKeepAlive(KeepAlive, (id)InEyeMTL);
                        AddKeepAlive(KeepAlive, (id)Slot.ColorTex);
                        AddKeepAlive(KeepAlive, (id)Slot.DepthTex);
                        AddKeepAlive(KeepAlive, (id)Slot.MotionTex);
                        AddKeepAlive(KeepAlive, (id)Slot.ExposureTex);
                        AddKeepAlive(KeepAlive, (id)Slot.TSRawOutTex);
                        AddKeepAlive(KeepAlive, (id)OutMTL);

                        const uint64 CmdTicket = GMetalFX.RegisterInFlightTicket();
                        [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer> DoneBuf) {
                            (void)KeepAlive;
                            if (DoneBuf.status == MTLCommandBufferStatusCompleted && DoneBuf.error == nil)
                            {
                                if (bTSEncodedOk)
                                {
                                    GMetalFX.TemporalCompletedFrames.fetch_add(1, std::memory_order_relaxed);
                                }
                            }
                            else
                            {
                                GMetalFX.TemporalGpuErrors.fetch_add(1, std::memory_order_relaxed);
                                if (DoneBuf.error)
                                {
                                    GMetalFX.RecordError(FString::Printf(TEXT("TSGpuError: %s"),
                                        UTF8_TO_TCHAR([[DoneBuf.error localizedDescription] UTF8String])));
                                }
                            }
                            GMetalFX.CompleteInFlightTicket(CmdTicket);
                        }];
                        [CmdBuf commit];
                    }
                });
            });

        FOutputs Outputs;
        Outputs.FullRes = FScreenPassTexture(OutputRDG, Inputs.OutputViewRect);
        Outputs.NewHistory = NewHist;
        return Outputs;
    }
};

class FDragonMetalFXViewExtension final : public FSceneViewExtensionBase
{
public:
    FDragonMetalFXViewExtension(const FAutoRegister& AutoReg)
        : FSceneViewExtensionBase(AutoReg)
    {
    }

    virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext&) const override
    {
        return GMetalFX.bTemporalEnabled.load(std::memory_order_relaxed) ||
               GMetalFX.bFrameInterpEnabled.load(std::memory_order_relaxed);
    }

    virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override
    {
        if (!GMetalFX.bTemporalEnabled.load(std::memory_order_relaxed) ||
            !GMetalFX.bTemporalSupported.load(std::memory_order_relaxed))
        {
            return;
        }
        if (!InViewFamily.Scene || InViewFamily.Views.Num() != 1 || !InViewFamily.EngineShowFlags.TemporalAA)
        {
            return;
        }
        if (InViewFamily.GetTemporalUpscalerInterface() != nullptr ||
            InViewFamily.GetPrimarySpatialUpscalerInterface() != nullptr)
        {
            return;
        }
        const FSceneView* FirstView = InViewFamily.Views[0];
        if (!FirstView || !IsPrimaryGameView(*FirstView))
        {
            return;
        }
        InViewFamily.SetTemporalUpscalerInterface(new FDragonMetalFXTemporalUpscaler());
    }

    virtual void SubscribeToPostProcessingPass(
        EPostProcessingPass Pass,
        const FSceneView& InView,
        FPostProcessingPassDelegateArray& InOutPassCallbacks,
        bool bIsPassEnabled) override
    {
        (void)bIsPassEnabled;
        if (!GMetalFX.bFrameInterpEnabled.load(std::memory_order_relaxed) ||
            !GMetalFX.bFrameInterpSupported.load(std::memory_order_relaxed))
        {
            return;
        }
        if (!IsPrimaryGameView(InView) || !InView.Family || InView.Family->Views.Num() == 0 || InView.Family->Views[0] != &InView)
        {
            return;
        }

        // When TemporalScaler is OFF (TSR active), prepare depth + motion at BeforeDOF before TSR upscales SceneColor.
        if (Pass == EPostProcessingPass::BeforeDOF && !GMetalFX.bTemporalEnabled.load(std::memory_order_relaxed))
        {
            InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FDragonMetalFXViewExtension::OnBeforeDOF_RenderThread));
        }
        else if (Pass == EPostProcessingPass::Tonemap)
        {
            // Prefer PostRenderViewFamily_RenderThread whenever ViewFamily.RenderTarget is valid so Scene3DTex captures
            // BL_SceneColorAfterTonemapping (e.g. tactical chibi outlines) and SecondaryUpscale in the exact swapchain format.
            const bool bHasViewFamilyRT = InView.Family && InView.Family->RenderTarget &&
                                          (InView.Family->RenderTarget->GetRenderTargetTexture() != nullptr);
            if (!bHasViewFamilyRT)
            {
                InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FDragonMetalFXViewExtension::OnAfterTonemap_RenderThread));
            }
        }
    }

    virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override
    {
        if (!GMetalFX.bFrameInterpEnabled.load(std::memory_order_relaxed) ||
            !GMetalFX.bFrameInterpSupported.load(std::memory_order_relaxed))
        {
            return;
        }
        if (!InViewFamily.RenderTarget || InViewFamily.Views.Num() == 0 || !InViewFamily.Views[0])
        {
            return;
        }
        const FSceneView& FirstView = *InViewFamily.Views[0];
        if (!IsPrimaryGameView(FirstView))
        {
            return;
        }
        FRDGTextureRef ViewFamilyTex = TryCreateViewFamilyTexture(GraphBuilder, InViewFamily);
        if (!ViewFamilyTex)
        {
            return;
        }
        const FIntRect FullExtentRect(FIntPoint::ZeroValue, ViewFamilyTex->Desc.Extent);
        const FIntRect FinalRect = (FirstView.UnscaledViewRect.Width() >= 64 && FirstView.UnscaledViewRect.Height() >= 64)
            ? FirstView.UnscaledViewRect
            : FullExtentRect;
        AddCaptureFinal3DPass_RenderThread(
            GraphBuilder,
            FirstView,
            ViewFamilyTex,
            FinalRect,
            FinalRect,
            /*bSyncPresentFormatFromSrc=*/ true);
    }

private:
    FScreenPassTexture OnBeforeDOF_RenderThread(
        FRDGBuilder& GraphBuilder,
        const FSceneView& View,
        const FPostProcessMaterialInputs& Inputs)
    {
        FScreenPassTexture OutSceneColor = Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
        if (!Inputs.SceneTextures.SceneTextures)
        {
            return OutSceneColor;
        }

        const auto& ST = Inputs.SceneTextures.SceneTextures->GetParameters();
        if (!ST->SceneDepthTexture)
        {
            return OutSceneColor;
        }

        const FIntRect ViewRect = Inputs.GetInput(EPostProcessMaterialInput::SceneColor).ViewRect;
        const FIntPoint InputSize = ViewRect.Size();
        if (InputSize.X < 64 || InputSize.Y < 64)
        {
            return OutSceneColor;
        }

        const bool bValidPrev = GMetalFX.bHasStandalonePrevCam &&
                                GMetalFX.StandalonePrevInputSize == InputSize &&
                                !View.bCameraCut;

        FMatrix CurTranslatedWorldToClipNoAA = FMatrix::Identity;
        FVector CurPreViewTranslation = FVector::ZeroVector;
        const FMatrix44f ClipToPrev = BuildClipToPrevClip(
            View,
            bValidPrev,
            GMetalFX.StandalonePrevTranslatedWorldToClipNoAA,
            GMetalFX.StandalonePrevPreViewTranslation,
            CurTranslatedWorldToClipNoAA,
            CurPreViewTranslation);

        GMetalFX.bHasStandalonePrevCam = true;
        GMetalFX.StandalonePrevTranslatedWorldToClipNoAA = CurTranslatedWorldToClipNoAA;
        GMetalFX.StandalonePrevPreViewTranslation = CurPreViewTranslation;
        GMetalFX.StandalonePrevInputSize = InputSize;
        GMetalFX.LastInputW.store(uint32(InputSize.X), std::memory_order_relaxed);
        GMetalFX.LastInputH.store(uint32(InputSize.Y), std::memory_order_relaxed);
        GMetalFX.LastOutputW.store(uint32(View.UnscaledViewRect.Width()), std::memory_order_relaxed);
        GMetalFX.LastOutputH.store(uint32(View.UnscaledViewRect.Height()), std::memory_order_relaxed);

        FDragonMetalFXBeforeDOFPassParams* PassParams = GraphBuilder.AllocParameters<FDragonMetalFXBeforeDOFPassParams>();
        PassParams->SceneDepth = ST->SceneDepthTexture;
        PassParams->SceneVelocity = ST->GBufferVelocityTexture;

        const FIntPoint DepthMin = ViewRect.Min;
        const bool bResetCam = !bValidPrev;
        const uint64 RenderFrame = GFrameCounterRenderThread;

        GraphBuilder.AddPass(
            RDG_EVENT_NAME("DragonMetalFX::PrepareStandaloneFIInputs %dx%d", InputSize.X, InputSize.Y),
            PassParams,
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
            [PassParams, InputSize, DepthMin, ClipToPrev, bResetCam, RenderFrame](FRHICommandListImmediate& RHICmdList)
            {
                FTextureRHIRef DepthRHI = PassParams->SceneDepth ? PassParams->SceneDepth->GetRHI() : nullptr;
                FTextureRHIRef VelRHI = PassParams->SceneVelocity ? PassParams->SceneVelocity->GetRHI() : nullptr;
                if (!DepthRHI.IsValid() || !IsRHIMetal())
                {
                    return;
                }

                static const bool bIsRenderOffscreen = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));

                EnqueueOnMetalQueue(RHICmdList, TEXT("DragonMetalFX::PrepareStandaloneFIInputs"), [=](MTL::CommandQueue* RawQueue)
                {
                    @autoreleasepool
                    {
                        id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                        id<MTLDevice> Dev = CmdQueue ? CmdQueue.device : nil;
                        id<MTLTexture> InDepthMTL = DepthRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, DepthRHI->GetNativeResource()) : nil;
                        id<MTLTexture> InVelMTL = VelRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, VelRHI->GetNativeResource()) : nil;
                        if (!CmdQueue || !Dev || !InDepthMTL)
                        {
                            return;
                        }

                        FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
                        if (!GMetalFX.EnsurePipelines(Dev))
                        {
                            return;
                        }

                        GMetalFX.PurgeCompletedRetirements(false);
                        if (bIsRenderOffscreen && GMetalFX.bPendingFrameForFI)
                        {
                            GMetalFX.EncodeFrameInterpolatorPassOnQueue(CmdQueue, nil, false);
                        }

                        const NSUInteger InW = NSUInteger(InputSize.X);
                        const NSUInteger InH = NSUInteger(InputSize.Y);
                        if (uint32(FMath::Max(0, DepthMin.X)) + uint32(InW) > uint32(InDepthMTL.width) ||
                            uint32(FMath::Max(0, DepthMin.Y)) + uint32(InH) > uint32(InDepthMTL.height))
                        {
                            return;
                        }

                        const int32 SlotIdx = (GMetalFX.ActivePrepSlot + 1) % FDragonMetalFXState::kPrepSlotCount;
                        GMetalFX.ActivePrepSlot = SlotIdx;
                        if (!GMetalFX.EnsurePreparedSlot(CmdQueue, Dev, SlotIdx, InW, InH, /*bNeedColorCopy=*/ false))
                        {
                            return;
                        }
                        FPreparedFrameSlot& Slot = GMetalFX.PrepSlots[SlotIdx];

                        const bool bValidVelMTL = InVelMTL != nil &&
                                                  (InVelMTL.width > 1 || InVelMTL.height > 1) &&
                                                  uint32(FMath::Max(0, DepthMin.X)) + uint32(InW) <= uint32(InVelMTL.width) &&
                                                  uint32(FMath::Max(0, DepthMin.Y)) + uint32(InH) <= uint32(InVelMTL.height);

                        FPrepareParamsMSL Params{};
                        FillMatrixColumns(ClipToPrev, Params);
                        Params.InputWidth = uint32(InW);
                        Params.InputHeight = uint32(InH);
                        Params.DepthMinX = uint32(FMath::Max(0, DepthMin.X));
                        Params.DepthMinY = uint32(FMath::Max(0, DepthMin.Y));
                        Params.VelMinX = uint32(FMath::Max(0, DepthMin.X));
                        Params.VelMinY = uint32(FMath::Max(0, DepthMin.Y));
                        Params.HasVelocity = bValidVelMTL ? 1u : 0u;
                        Params.CopyColor = 0u;

                        id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
                        if (!CmdBuf)
                        {
                            return;
                        }
                        CmdBuf.label = @"DragonMetalFX.PrepareStandaloneFI";
                        GMetalFX.EncodePreparePass(CmdBuf, Slot, InDepthMTL, bValidVelMTL ? InVelMTL : nil, nil, nil, Params);
                        Slot.RenderFrame = RenderFrame;
                        Slot.bTemporalResetThisFrame = bResetCam;
                        GMetalFX.PreparedRenderFrame = RenderFrame;
                        GMetalFX.LastPreparedSlot = SlotIdx;

                        FKeepAliveBagRef KeepAlive = MakeKeepAliveBag();
                        AddKeepAlive(KeepAlive, (id)InDepthMTL);
                        AddKeepAlive(KeepAlive, (id)InVelMTL);
                        AddKeepAlive(KeepAlive, (id)Slot.DepthTex);
                        AddKeepAlive(KeepAlive, (id)Slot.MotionTex);
                        AddKeepAlive(KeepAlive, (id)Slot.ExposureTex);
                        const uint64 CmdTicket = GMetalFX.RegisterInFlightTicket();
                        [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer>) {
                            (void)KeepAlive;
                            GMetalFX.CompleteInFlightTicket(CmdTicket);
                        }];
                        [CmdBuf commit];
                    }
                });
            });

        return OutSceneColor;
    }

    void AddCaptureFinal3DPass_RenderThread(
        FRDGBuilder& GraphBuilder,
        const FSceneView& View,
        FRDGTextureRef PostTonemapRDG,
        const FIntRect& SrcRect,
        const FIntRect& OutRect,
        bool bSyncPresentFormatFromSrc)
    {
        const FIntPoint OutSize = OutRect.Size();
        const FIntPoint OutMin = OutRect.Min;
        if (!PostTonemapRDG || OutSize.X < 64 || OutSize.Y < 64)
        {
            return;
        }

        const float RawFOV = View.ViewMatrices.IsPerspectiveProjection()
            ? FMath::RadiansToDegrees(2.0f * float(View.ViewMatrices.ComputeHalfFieldOfViewPerAxis().Y))
            : 50.0f;
        const float VerticalFOVDeg = FMath::IsFinite(RawFOV) ? FMath::Clamp(RawFOV, 10.0f, 160.0f) : 50.0f;
        const float Aspect = float(OutSize.X) / float(FMath::Max(1, OutSize.Y));
        const float NearPlane = float(View.NearClippingDistance > 0.0f ? View.NearClippingDistance : GNearClippingPlane);
        const FVector2D ProjJitter = View.ViewMatrices.GetTemporalAAJitter();
        const float JitterPixelsX = float(ProjJitter.X) * 0.5f * float(FMath::Max(1u, GMetalFX.LastInputW.load(std::memory_order_relaxed)));
        const float JitterPixelsY = float(-ProjJitter.Y) * 0.5f * float(FMath::Max(1u, GMetalFX.LastInputH.load(std::memory_order_relaxed)));
        const bool bCameraCut = View.bCameraCut;
        const uint64 RenderFrame = GFrameCounterRenderThread;
        static const bool bIsRenderOffscreen = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));

        FDragonMetalFXTonemapCaptureParams* PassParams = GraphBuilder.AllocParameters<FDragonMetalFXTonemapCaptureParams>();
        PassParams->PostTonemapColor = PostTonemapRDG;

        GraphBuilder.AddPass(
            RDG_EVENT_NAME("DragonMetalFX::CapturePostTonemap3D %dx%d", OutSize.X, OutSize.Y),
            PassParams,
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
            [PassParams, SrcRect, OutSize, OutMin, VerticalFOVDeg, Aspect, NearPlane, JitterPixelsX, JitterPixelsY, bCameraCut, RenderFrame, bSyncPresentFormatFromSrc](FRHICommandListImmediate& RHICmdList)
            {
                FTextureRHIRef SrcRHI = PassParams->PostTonemapColor ? PassParams->PostTonemapColor->GetRHI() : nullptr;
                if (!SrcRHI.IsValid() || !IsRHIMetal())
                {
                    return;
                }

                EnqueueOnMetalQueue(RHICmdList, TEXT("DragonMetalFX::CapturePostTonemap3D"), [=](MTL::CommandQueue* RawQueue)
                {
                    @autoreleasepool
                    {
                        id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                        id<MTLDevice> Dev = CmdQueue ? CmdQueue.device : nil;
                        id<MTLTexture> SrcMTL = SrcRHI.IsValid() ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, SrcRHI->GetNativeResource()) : nil;
                        if (!CmdQueue || !Dev || !SrcMTL)
                        {
                            return;
                        }

                        FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
                        if (!GMetalFX.EnsurePipelines(Dev))
                        {
                            return;
                        }

                        GMetalFX.PurgeCompletedRetirements(false);

                        // In headless -RenderOffscreen mode, if Slate didn't present an OS window swapchain for the prior frame,
                        // flush the pending offscreen FrameInterpolator pass before advancing the 3D scene ring.
                        if (bIsRenderOffscreen && GMetalFX.bPendingFrameForFI)
                        {
                            GMetalFX.EncodeFrameInterpolatorPassOnQueue(CmdQueue, nil, false);
                        }

                        if (bSyncPresentFormatFromSrc && SrcMTL.pixelFormat != GMetalFX.FIPresentFmt &&
                            (SrcMTL.pixelFormat == MTLPixelFormatRGB10A2Unorm ||
                             SrcMTL.pixelFormat == MTLPixelFormatBGRA8Unorm ||
                             SrcMTL.pixelFormat == MTLPixelFormatRGBA16Float))
                        {
                            GMetalFX.FIPresentFmt = SrcMTL.pixelFormat;
                        }

                        const NSUInteger DstW = NSUInteger(OutSize.X);
                        const NSUInteger DstH = NSUInteger(OutSize.Y);
                        const MTLPixelFormat TargetFmt = GMetalFX.FIPresentFmt;

                        if (GMetalFX.Scene3DW != DstW ||
                            GMetalFX.Scene3DH != DstH ||
                            GMetalFX.Scene3DFmt != TargetFmt ||
                            !GMetalFX.Scene3DTex[0] ||
                            !GMetalFX.Scene3DTex[1])
                        {
                            GMetalFX.DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ false);
                            GMetalFX.RetireObjC(GMetalFX.Scene3DTex[0]);
                            GMetalFX.RetireObjC(GMetalFX.Scene3DTex[1]);
                            GMetalFX.PurgeCompletedRetirements(true);

                            for (int32 Idx = 0; Idx < 2; ++Idx)
                            {
                                MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:TargetFmt width:DstW height:DstH mipmapped:NO];
                                TD.storageMode = MTLStorageModePrivate;
                                TD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
                                GMetalFX.Scene3DTex[Idx] = [Dev newTextureWithDescriptor:TD];
                            }
                            GMetalFX.Scene3DW = DstW;
                            GMetalFX.Scene3DH = DstH;
                            GMetalFX.Scene3DFmt = TargetFmt;
                            GMetalFX.CurScene3DSlot = 0;
                            GMetalFX.ValidScene3DCount = 0;
                            GMetalFX.bFIForceReset.store(true, std::memory_order_release);
                        }
                        else
                        {
                            GMetalFX.CurScene3DSlot = 1 - GMetalFX.CurScene3DSlot;
                        }

                        id<MTLTexture> DstTex = GMetalFX.Scene3DTex[GMetalFX.CurScene3DSlot];
                        if (!DstTex)
                        {
                            return;
                        }

                        id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
                        if (!CmdBuf)
                        {
                            return;
                        }
                        CmdBuf.label = @"DragonMetalFX.CapturePostTonemap3D";

                        const NSUInteger SrcOrgX = NSUInteger(FMath::Max(0, SrcRect.Min.X));
                        const NSUInteger SrcOrgY = NSUInteger(FMath::Max(0, SrcRect.Min.Y));
                        if (SrcMTL.pixelFormat == TargetFmt &&
                            NSUInteger(SrcRect.Width()) == DstW && NSUInteger(SrcRect.Height()) == DstH &&
                            SrcOrgX + DstW <= SrcMTL.width && SrcOrgY + DstH <= SrcMTL.height)
                        {
                            id<MTLBlitCommandEncoder> Blit = [CmdBuf blitCommandEncoder];
                            Blit.label = @"DragonMetalFX.BlitPostTonemap3D";
                            [Blit copyFromTexture:SrcMTL
                                      sourceSlice:0
                                      sourceLevel:0
                                     sourceOrigin:MTLOriginMake(SrcOrgX, SrcOrgY, 0)
                                       sourceSize:MTLSizeMake(DstW, DstH, 1)
                                        toTexture:DstTex
                                 destinationSlice:0
                                 destinationLevel:0
                                destinationOrigin:MTLOriginMake(0, 0, 0)];
                            [Blit endEncoding];
                        }
                        else
                        {
                            FCopyScene3DParamsMSL CopyParams{};
                            CopyParams.SrcMinX = uint32(FMath::Max(0, SrcRect.Min.X));
                            CopyParams.SrcMinY = uint32(FMath::Max(0, SrcRect.Min.Y));
                            CopyParams.SrcWidth = uint32(FMath::Max(1, SrcRect.Width()));
                            CopyParams.SrcHeight = uint32(FMath::Max(1, SrcRect.Height()));
                            CopyParams.DstWidth = uint32(DstW);
                            CopyParams.DstHeight = uint32(DstH);

                            id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
                            [Enc setComputePipelineState:GMetalFX.CopyScene3DPSO];
                            [Enc setTexture:SrcMTL atIndex:0];
                            [Enc setTexture:DstTex atIndex:1];
                            [Enc setBytes:&CopyParams length:sizeof(FCopyScene3DParamsMSL) atIndex:0];
                            [Enc dispatchThreadgroups:MTLSizeMake((DstW + 15) / 16, (DstH + 15) / 16, 1)
                                threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                            [Enc endEncoding];
                        }

                        FKeepAliveBagRef KeepAlive = MakeKeepAliveBag();
                        AddKeepAlive(KeepAlive, (id)SrcMTL);
                        AddKeepAlive(KeepAlive, (id)DstTex);
                        const uint64 CmdTicket = GMetalFX.RegisterInFlightTicket();
                        [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer>) {
                            (void)KeepAlive;
                            GMetalFX.CompleteInFlightTicket(CmdTicket);
                        }];
                        [CmdBuf commit];

                        GMetalFX.ValidScene3DCount = FMath::Min(GMetalFX.ValidScene3DCount + 1u, 2u);
                        const double Now = FPlatformTime::Seconds();
                        const float Dt = (GMetalFX.LastCaptureWallTime > 0.0)
                            ? float(FMath::Clamp(Now - GMetalFX.LastCaptureWallTime, 1.0 / 500.0, 0.25))
                            : (1.0f / 60.0f);
                        GMetalFX.LastCaptureWallTime = Now;

                        GMetalFX.PendingFrameCounter = RenderFrame;
                        GMetalFX.PendingOutMinX = uint32(FMath::Max(0, OutMin.X));
                        GMetalFX.PendingOutMinY = uint32(FMath::Max(0, OutMin.Y));
                        GMetalFX.PendingFOVDeg = VerticalFOVDeg;
                        GMetalFX.PendingAspect = Aspect;
                        GMetalFX.PendingNear = NearPlane;
                        GMetalFX.PendingFar = 1000000.0f;
                        GMetalFX.PendingDeltaTime = Dt;
                        GMetalFX.PendingJitterX = JitterPixelsX;
                        GMetalFX.PendingJitterY = JitterPixelsY;
                        GMetalFX.PendingCameraCut = bCameraCut;
                        if (GMetalFX.PreparedRenderFrame == RenderFrame &&
                            GMetalFX.LastPreparedSlot >= 0 &&
                            GMetalFX.LastPreparedSlot < FDragonMetalFXState::kPrepSlotCount &&
                            GMetalFX.PrepSlots[GMetalFX.LastPreparedSlot].RenderFrame == RenderFrame)
                        {
                            GMetalFX.PendingPrepSlot = GMetalFX.LastPreparedSlot;
                            GMetalFX.bPendingFrameForFI = true;
                        }
                        else
                        {
                            GMetalFX.PendingPrepSlot = -1;
                            GMetalFX.bPendingFrameForFI = false;
                        }
                    }
                });
            });
    }

    FScreenPassTexture OnAfterTonemap_RenderThread(
        FRDGBuilder& GraphBuilder,
        const FSceneView& View,
        const FPostProcessMaterialInputs& Inputs)
    {
        FScreenPassTexture OutSceneColor = Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
        const FScreenPassTextureSlice SrcSlice = Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
        if (!SrcSlice.IsValid() || !SrcSlice.TextureSRV || !SrcSlice.TextureSRV->Desc.Texture)
        {
            return OutSceneColor;
        }

        FRDGTextureRef PostTonemapRDG = SrcSlice.TextureSRV->Desc.Texture;
        const FIntRect SrcRect = SrcSlice.ViewRect;
        const FIntRect OutRect = View.UnscaledViewRect.Size().X >= 64 ? View.UnscaledViewRect : SrcRect;
        AddCaptureFinal3DPass_RenderThread(
            GraphBuilder,
            View,
            PostTonemapRDG,
            SrcRect,
            OutRect,
            /*bSyncPresentFormatFromSrc=*/ false);
        return OutSceneColor;
    }
};

static CAMetalLayer* FindCAMetalLayerInView(NSView* View)
{
    if (!View)
    {
        return nil;
    }
    if ([View.layer isKindOfClass:[CAMetalLayer class]])
    {
        return (CAMetalLayer*)View.layer;
    }
    for (NSView* Sub in View.subviews)
    {
        if (CAMetalLayer* Found = FindCAMetalLayerInView(Sub))
        {
            return Found;
        }
    }
    return nil;
}

static void SyncPresentLayerOnMainThread(void* OSHandle)
{
    if (!OSHandle || !GMetalFX.bInitialized.load(std::memory_order_acquire))
    {
        return;
    }
    NSWindow* Win = (NSWindow*)OSHandle;
    const bool bVis = ([Win isVisible] && ![Win isMiniaturized]);
    const bool bPrevVis = GMetalFX.bWindowVisible.exchange(bVis, std::memory_order_acq_rel);
    if (bPrevVis && !bVis)
    {
        GMetalFX.Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ false);
    }
    NSScreen* Scr = [Win screen] ? [Win screen] : [NSScreen mainScreen];
    if (Scr)
    {
        const NSInteger MaxFPS = [Scr maximumFramesPerSecond];
        if (MaxFPS > 0)
        {
            GMetalFX.ScreenMaxFPS.store(int32(MaxFPS), std::memory_order_relaxed);
        }
    }

    CAMetalLayer* HostLayer = FindCAMetalLayerInView([Win contentView]);
    if (!HostLayer)
    {
        GMetalFX.bPresentLayerReady.store(false, std::memory_order_release);
        GMetalFX.Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ false);
        return;
    }

    [CATransaction begin];
    [CATransaction setDisableActions:YES];

    HostLayer.maximumDrawableCount = 3;
    HostLayer.allowsNextDrawableTimeout = YES;

    bool bGeometryOrFormatChanged = false;
    if (!GMetalFX.PresentLayer || GMetalFX.HostMetalLayer != HostLayer)
    {
        bGeometryOrFormatChanged = true;
        if (GMetalFX.PresentLayer)
        {
            GMetalFX.PresentLayer.hidden = YES;
            [GMetalFX.PresentLayer removeFromSuperlayer];
            DRAGON_OBJC_RELEASE(GMetalFX.PresentLayer);
        }
        CAMetalLayer* Sub = [[CAMetalLayer alloc] init];
        Sub.device = HostLayer.device;
        Sub.pixelFormat = HostLayer.pixelFormat;
        Sub.drawableSize = HostLayer.drawableSize;
        Sub.contentsScale = HostLayer.contentsScale;
        Sub.frame = HostLayer.bounds;
        Sub.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
        Sub.magnificationFilter = kCAFilterNearest;
        Sub.minificationFilter = kCAFilterNearest;
        Sub.edgeAntialiasingMask = 0;
        Sub.masksToBounds = YES;
        Sub.opaque = YES;
        Sub.framebufferOnly = YES;
        Sub.presentsWithTransaction = NO;
        Sub.allowsNextDrawableTimeout = YES;
        Sub.maximumDrawableCount = 3;
        Sub.wantsExtendedDynamicRangeContent = HostLayer.wantsExtendedDynamicRangeContent;
        if (HostLayer.colorspace)
        {
            Sub.colorspace = HostLayer.colorspace;
        }
        Sub.hidden = YES;
        Sub.actions = @{
            @"hidden": [NSNull null],
            @"contents": [NSNull null],
            @"bounds": [NSNull null],
            @"position": [NSNull null],
            @"frame": [NSNull null],
            @"opacity": [NSNull null],
            @"sublayers": [NSNull null],
            @"onOrderIn": [NSNull null],
            @"onOrderOut": [NSNull null]
        };
        [HostLayer addSublayer:Sub];
        GMetalFX.PresentLayer = Sub;
        GMetalFX.HostMetalLayer = HostLayer;
        GMetalFX.bPresentLayerWantedVisible.store(false, std::memory_order_release);
    }
    else
    {
        CAMetalLayer* Sub = GMetalFX.PresentLayer;
        if (!CGRectEqualToRect(Sub.frame, HostLayer.bounds))
        {
            Sub.frame = HostLayer.bounds;
        }
        if (Sub.contentsScale != HostLayer.contentsScale)
        {
            Sub.contentsScale = HostLayer.contentsScale;
        }
        if (!CGSizeEqualToSize(Sub.drawableSize, HostLayer.drawableSize))
        {
            Sub.drawableSize = HostLayer.drawableSize;
            bGeometryOrFormatChanged = true;
        }
        if (Sub.pixelFormat != HostLayer.pixelFormat)
        {
            Sub.pixelFormat = HostLayer.pixelFormat;
            bGeometryOrFormatChanged = true;
        }
        if (Sub.wantsExtendedDynamicRangeContent != HostLayer.wantsExtendedDynamicRangeContent)
        {
            Sub.wantsExtendedDynamicRangeContent = HostLayer.wantsExtendedDynamicRangeContent;
        }
        if (Sub.colorspace != HostLayer.colorspace && HostLayer.colorspace)
        {
            Sub.colorspace = HostLayer.colorspace;
        }
    }

    const CGSize DS = GMetalFX.PresentLayer.drawableSize;
    GMetalFX.HostDrawW.store(uint32(DS.width), std::memory_order_release);
    GMetalFX.HostDrawH.store(uint32(DS.height), std::memory_order_release);
    GMetalFX.HostPixelFmt.store(uint32(GMetalFX.PresentLayer.pixelFormat), std::memory_order_release);
    GMetalFX.bPresentLayerReady.store(DS.width >= 64 && DS.height >= 64, std::memory_order_release);
    if (bGeometryOrFormatChanged)
    {
        GMetalFX.Pacer.InvalidateEpoch(/*bDrainGpuQueue=*/ false);
    }

    [CATransaction commit];
}

static void OnBackBufferReady_RenderThread(SWindow& SlateWindow, ISlateViewportProvider& ViewportProvider)
{
    if (!GMetalFX.bFrameInterpEnabled.load(std::memory_order_relaxed) ||
        !GMetalFX.bFrameInterpSupported.load(std::memory_order_relaxed))
    {
        if (GMetalFX.bPresentLayerWantedVisible.load(std::memory_order_relaxed))
        {
            GMetalFX.SetPresentLayerWantedVisible(false);
        }
        return;
    }
    FRHITexture* BackBufferRHI = ViewportProvider.GetBackBufferResource();
    if (!BackBufferRHI || !IsRHIMetal())
    {
        return;
    }

    static const bool bIsRenderOffscreen = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
    if (!bIsRenderOffscreen)
    {
        const uint32 BBW = BackBufferRHI->GetSizeX();
        const uint32 BBH = BackBufferRHI->GetSizeY();
        if (TSharedPtr<FGenericWindow> GenWin = SlateWindow.GetNativeWindow())
        {
            void* OSHandle = GenWin->GetOSWindowHandle();
            const bool bNeedGeometrySync = (OSHandle != GMetalFX.LastOSWindowHandle) ||
                                           (BBW != GMetalFX.LastWindowSyncW) ||
                                           (BBH != GMetalFX.LastWindowSyncH) ||
                                           (GMetalFX.HostDrawW.load(std::memory_order_relaxed) != BBW) ||
                                           (GMetalFX.HostDrawH.load(std::memory_order_relaxed) != BBH);
            const bool bPeriodicCheck = ((++GMetalFX.PeriodicWindowSyncTick % 120ull) == 0ull);
            if (OSHandle && (bNeedGeometrySync || bPeriodicCheck))
            {
                GMetalFX.LastOSWindowHandle = OSHandle;
                GMetalFX.LastWindowSyncW = BBW;
                GMetalFX.LastWindowSyncH = BBH;
                dispatch_async(dispatch_get_main_queue(), ^{
                    SyncPresentLayerOnMainThread(OSHandle);
                });
            }
        }
    }

    FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
    FTextureRHIRef RetainedBB = BackBufferRHI;
    const bool bAllowPresent = !bIsRenderOffscreen;
    EnqueueOnMetalQueue(RHICmdList, TEXT("DragonMetalFX::OnBackBufferReady"), [RetainedBB, bAllowPresent](MTL::CommandQueue* RawQueue)
    {
        @autoreleasepool
        {
            id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
            id<MTLTexture> BackBufferMTL = RetainedBB.IsValid()
                ? DRAGON_OBJC_BRIDGE(id<MTLTexture>, RetainedBB->GetNativeResource())
                : nil;
            if (!CmdQueue)
            {
                return;
            }
            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
            GMetalFX.EncodeFrameInterpolatorPassOnQueue(CmdQueue, BackBufferMTL, bAllowPresent);
        }
    });
}

} // namespace

namespace FDragonMetalFX
{

FScaleValidationResult ValidateScalePair(
    uint32 InputWidth,
    uint32 InputHeight,
    uint32 OutputWidth,
    uint32 OutputHeight,
    float MinSupportedScale,
    float MaxSupportedScale)
{
    FScaleValidationResult Out{};
    if (InputWidth < 32u || InputHeight < 32u || OutputWidth < 32u || OutputHeight < 32u)
    {
        Out.Reason = FString::Printf(TEXT("dimensions_below_32_%ux%u_to_%ux%u"),
            InputWidth, InputHeight, OutputWidth, OutputHeight);
        return Out;
    }
    if (InputWidth > 16384u || InputHeight > 16384u || OutputWidth > 16384u || OutputHeight > 16384u)
    {
        Out.Reason = FString::Printf(TEXT("dimensions_above_16384_%ux%u_to_%ux%u"),
            InputWidth, InputHeight, OutputWidth, OutputHeight);
        return Out;
    }

    Out.ScaleX = float(OutputWidth) / float(InputWidth);
    Out.ScaleY = float(OutputHeight) / float(InputHeight);
    Out.MinScale = FMath::Min(Out.ScaleX, Out.ScaleY);
    // Exact _MFXTemporalScalingEffectV4 internal assertion: max(outW/(inW+1), outH/(inH+1)) <= maxScale,
    // combined with raw max(outW/inW, outH/inH) <= maxScale so both V3 and V4 bounds hold strictly.
    const float AdjScaleX = float(OutputWidth) / float(InputWidth + 1u);
    const float AdjScaleY = float(OutputHeight) / float(InputHeight + 1u);
    Out.AdjustedMaxScale = FMath::Max(AdjScaleX, AdjScaleY);
    const float RawMaxScale = FMath::Max(Out.ScaleX, Out.ScaleY);

    const float SafeMin = FMath::Max(1.0f, MinSupportedScale);
    const float SafeMax = FMath::Max(SafeMin, MaxSupportedScale);
    if (Out.MinScale + 1e-5f < SafeMin)
    {
        Out.Reason = FString::Printf(TEXT("min_scale_%.4f_below_%.4f"), Out.MinScale, SafeMin);
        return Out;
    }
    if (RawMaxScale - 1e-4f > SafeMax || Out.AdjustedMaxScale - 1e-4f > SafeMax)
    {
        Out.Reason = FString::Printf(TEXT("max_scale_%.4f_above_%.4f"), RawMaxScale, SafeMax);
        return Out;
    }
    if (FMath::Abs(Out.ScaleX - Out.ScaleY) > 0.12f)
    {
        Out.Reason = FString::Printf(TEXT("aspect_scale_mismatch_%.4f_vs_%.4f"), Out.ScaleX, Out.ScaleY);
        return Out;
    }

    Out.bValid = true;
    Out.Reason = TEXT("ok");
    return Out;
}

void Initialize()
{
    FScopeLock StateLock(&GMetalFX.Mutex);
    if (GMetalFX.bInitialized.load())
    {
        return;
    }

    EnsureCrashSafeMetalFXBackendEnv();
    GMetalFX.LastOSWindowHandle = nullptr;
    GMetalFX.LastWindowSyncW = 0;
    GMetalFX.LastWindowSyncH = 0;
    GMetalFX.PeriodicWindowSyncTick = 0;

    FString FoundDeviceName;
    @autoreleasepool
    {
        id<MTLDevice> Dev = nil;
        id<MTLDevice> CreatedDefaultDev = nil;
        if (GDynamicRHI && IsRHIMetal())
        {
            Dev = DRAGON_OBJC_BRIDGE(id<MTLDevice>, GDynamicRHI->RHIGetNativeDevice());
        }
        if (!Dev)
        {
            CreatedDefaultDev = MTLCreateSystemDefaultDevice();
            Dev = CreatedDefaultDev;
        }
        if (Dev)
        {
            FoundDeviceName = UTF8_TO_TCHAR([[Dev name] UTF8String]);
            GMetalFX.SetDeviceNameThreadSafe(FoundDeviceName);
            Class TSDescCls = NSClassFromString(@"MTLFXTemporalScalerDescriptor");
            if (TSDescCls && [MTLFXTemporalScalerDescriptor supportsDevice:Dev])
            {
                GMetalFX.bTemporalSupported.store(true);
                if (@available(macOS 14.0, *))
                {
                    GMetalFX.MinScaleFactor = [MTLFXTemporalScalerDescriptor supportedInputContentMinScaleForDevice:Dev];
                    GMetalFX.MaxScaleFactor = [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:Dev];
                }
            }
            if (@available(macOS 26.0, *))
            {
                Class FIDescCls = NSClassFromString(@"MTLFXFrameInterpolatorDescriptor");
                if (FIDescCls && [MTLFXFrameInterpolatorDescriptor supportsDevice:Dev])
                {
                    GMetalFX.bFrameInterpSupported.store(true);
                }
            }
        }
        DRAGON_OBJC_RELEASE(CreatedDefaultDev);
    }

    GMetalFX.ViewExtension = FSceneViewExtensions::NewExtension<FDragonMetalFXViewExtension>();
    if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
    {
        GMetalFX.BackBufferReadyHandle = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddStatic(&OnBackBufferReady_RenderThread);
    }

    GMetalFX.bInitialized.store(true);
    UE_LOG(LogTemp, Display, TEXT("DragonMetalFX Initialized: Device='%s' Backend='%s' TemporalSupported=%d (scale %.2f..%.2f) FrameInterpolatorSupported=%d"),
           *FoundDeviceName,
           IsPureMetalGpuBackendActive() ? TEXT("gpu") : TEXT("system_default"),
           GMetalFX.bTemporalSupported.load() ? 1 : 0,
           GMetalFX.MinScaleFactor,
           GMetalFX.MaxScaleFactor,
           GMetalFX.bFrameInterpSupported.load() ? 1 : 0);
}

void Shutdown()
{
    FScopeLock StateLock(&GMetalFX.Mutex);
    if (!GMetalFX.bInitialized.load())
    {
        return;
    }

    GMetalFX.bTemporalEnabled.store(false);
    GMetalFX.bFrameInterpEnabled.store(false);
    GMetalFX.SetPresentLayerWantedVisible(false);

    if (GMetalFX.BackBufferReadyHandle.IsValid() && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
    {
        FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(GMetalFX.BackBufferReadyHandle);
        GMetalFX.BackBufferReadyHandle.Reset();
    }
    GMetalFX.ViewExtension.Reset();

    if (GDynamicRHI && IsRHIMetal())
    {
        GDynamicRHI->RHIBlockUntilGPUIdle();
    }
    {
        FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
        GMetalFX.ReleaseGPUResources();
    }
    GMetalFX.bInitialized.store(false);
}

void RequestHistoryReset()
{
    GMetalFX.bTSForceReset.store(true, std::memory_order_release);
    GMetalFX.bFIForceReset.store(true, std::memory_order_release);
}

void ApplySettings(bool bEnableTemporal, bool bEnableFrameInterpolator)
{
    if (!GMetalFX.bInitialized.load())
    {
        Initialize();
    }
    EnsureCrashSafeMetalFXBackendEnv();

    const bool bFinalTemporal = bEnableTemporal && GMetalFX.bTemporalSupported.load();
    const bool bFinalFI = bEnableFrameInterpolator && GMetalFX.bFrameInterpSupported.load();

    GMetalFX.bTemporalEnabled.exchange(bFinalTemporal);
    GMetalFX.bFrameInterpEnabled.exchange(bFinalFI);

    // Always request clean history reset on settings apply (covers resolution / screen-percentage / window-mode changes too).
    RequestHistoryReset();

    if (IConsoleVariable* MipBiasCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ViewTextureMipBias.Offset")))
    {
        // Keep UE 5.8's default -0.30f when Temporal==0 (TSR) and use -0.35f when MetalFX Temporal==1.
        MipBiasCVar->Set(bFinalTemporal ? -0.35f : -0.30f, ECVF_SetByGameSetting);
    }
    if (!bFinalFI)
    {
        GMetalFX.SetPresentLayerWantedVisible(false);
    }

    UE_LOG(LogTemp, Display, TEXT("DragonMetalFX ApplySettings: Temporal=%d (requested=%d) FrameInterpolator=%d (requested=%d)"),
           bFinalTemporal ? 1 : 0, bEnableTemporal ? 1 : 0,
           bFinalFI ? 1 : 0, bEnableFrameInterpolator ? 1 : 0);
}

bool IsTemporalSupported() { return GMetalFX.bTemporalSupported.load(); }
bool IsTemporalEnabled() { return GMetalFX.bTemporalEnabled.load(); }
bool IsFrameInterpolatorSupported() { return GMetalFX.bFrameInterpSupported.load(); }
bool IsFrameInterpolatorEnabled() { return GMetalFX.bFrameInterpEnabled.load(); }

TSharedRef<FJsonObject> RunStressSelfTest(int32 Iterations)
{
    auto Report = MakeShared<FJsonObject>();
    const int32 TotalIterations = FMath::Clamp(Iterations, 4, 128);
    Report->SetNumberField(TEXT("requested_iterations"), double(TotalIterations));

    if (GDynamicRHI && IsRHIMetal())
    {
        GDynamicRHI->RHIBlockUntilGPUIdle();
    }
    FScopeLock EncodeLock(&GMetalFX.EncodeMutex);

    @autoreleasepool
    {
        EnsureCrashSafeMetalFXBackendEnv();

        // Ensure no live GMetalFX scaler/interpolator overlaps MFXDevice/MLIRContext during offscreen stress.
        if (GMetalFX.TemporalScaler != nil || GMetalFX.FrameInterpolatorObj != nil)
        {
            GMetalFX.DrainQueuesAndDestroyEffects(nil, /*bDestroyTemporalScaler=*/ true);
        }

        id<MTLDevice> Dev = nil;
        id<MTLDevice> CreatedDefaultDev = nil;
        if (GDynamicRHI && IsRHIMetal())
        {
            Dev = DRAGON_OBJC_BRIDGE(id<MTLDevice>, GDynamicRHI->RHIGetNativeDevice());
        }
        if (!Dev)
        {
            CreatedDefaultDev = MTLCreateSystemDefaultDevice();
            Dev = CreatedDefaultDev;
        }
        if (!Dev)
        {
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("no_metal_device"));
            return Report;
        }

        Class TSDescCls = NSClassFromString(@"MTLFXTemporalScalerDescriptor");
        if (!TSDescCls || ![MTLFXTemporalScalerDescriptor supportsDevice:Dev])
        {
            DRAGON_OBJC_RELEASE(CreatedDefaultDev);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("temporal_scaler_unsupported"));
            return Report;
        }

        id<MTLCommandQueue> TestQueue = [Dev newCommandQueueWithMaxCommandBufferCount:32];
        NSError* CompileErr = nil;
        MTLCompileOptions* Opts = [[MTLCompileOptions alloc] init];
        id<MTLLibrary> Lib = [Dev newLibraryWithSource:GDragonMetalFXMSLSource options:Opts error:&CompileErr];
        DRAGON_OBJC_RELEASE(Opts);
        if (!TestQueue || !Lib)
        {
            DRAGON_OBJC_RELEASE(Lib);
            DRAGON_OBJC_RELEASE(TestQueue);
            DRAGON_OBJC_RELEASE(CreatedDefaultDev);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("test_queue_or_msl_failed"));
            return Report;
        }

        auto BuildPSO = [&](NSString* Name) -> id<MTLComputePipelineState>
        {
            id<MTLFunction> Fn = [Lib newFunctionWithName:Name];
            if (!Fn) return nil;
            NSError* Err = nil;
            id<MTLComputePipelineState> Pso = [Dev newComputePipelineStateWithFunction:Fn error:&Err];
            DRAGON_OBJC_RELEASE(Fn);
            return Pso;
        };

        id<MTLComputePipelineState> PrepDepthPSO = BuildPSO(@"DragonPrepareMetalFXInputsDepth");
        id<MTLComputePipelineState> FallbackPSO  = BuildPSO(@"DragonUpscaleFallbackHDRCS");
        id<MTLComputePipelineState> SharpenPSO   = BuildPSO(@"DragonSharpenCASCS");

        auto MakePrivTex = [&](MTLPixelFormat Fmt, NSUInteger W, NSUInteger H, MTLTextureUsage Usage) -> id<MTLTexture>
        {
            MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Fmt width:W height:H mipmapped:NO];
            TD.storageMode = MTLStorageModePrivate;
            TD.usage = Usage;
            return [Dev newTextureWithDescriptor:TD];
        };

        id<MTLTexture> DummyRead = MakePrivTex(MTLPixelFormatRGBA8Unorm, 1, 1, MTLTextureUsageShaderRead);
        id<MTLTexture> SharedInvalidTex = nil;
        {
            MTLTextureDescriptor* SharedTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:64 height:64 mipmapped:NO];
            SharedTD.storageMode = MTLStorageModeShared;
            SharedTD.usage = MTLTextureUsageShaderRead;
            SharedInvalidTex = [Dev newTextureWithDescriptor:SharedTD];
        }
        FString SharedRejectReason;
        const bool bRejectedSharedStorage = !ValidateMetalTextureForMetalFX(
            SharedInvalidTex, 64, 64, MTLPixelFormatRGBA16Float, MTLTextureUsageShaderRead, TEXT("SharedProbe"), SharedRejectReason);
        DRAGON_OBJC_RELEASE(SharedInvalidTex);

        struct FResCase
        {
            NSUInteger InW;
            NSUInteger InH;
            NSUInteger OutW;
            NSUInteger OutH;
        };
        const FResCase Cases[5] = {
            { 2880, 1620, 3840, 2160 }, // Ch10 4K 75%
            { 2160, 1620, 2880, 2160 }, // 4:3 pillarboxed sub-rect
            { 1920, 1080, 3840, 2160 }, // 4K 50%
            { 1280,  720, 2560, 1440 }, // 1440p 50%
            {  400,  300, 3840, 2160 }  // Deliberate >3.0x out-of-bounds scale -> exercises HDR fallback path!
        };

        bool bSupportFI = false;
        if (@available(macOS 26.0, *))
        {
            Class FICls = NSClassFromString(@"MTLFXFrameInterpolatorDescriptor");
            bSupportFI = (FICls != nil && [MTLFXFrameInterpolatorDescriptor supportsDevice:Dev]);
        }

        id<MTLFXTemporalScaler> ActiveTS = nil;
        id<NSObject> ActiveFI = nil;
        NSUInteger CurInW = 0, CurInH = 0, CurOutW = 0, CurOutH = 0;

        FCriticalSection LocalRetireLock;
        uint64 LocalNextTicket = 0;
        uint64 LocalCompletedTicket = 0;
        TArray<uint64> LocalActiveTickets;
        TArray<FDeferredRetirementItem> LocalRetireQueue;
        std::atomic<uint64> EncodedTS{0};
        std::atomic<uint64> CompletedTS{0};
        std::atomic<uint64> EncodedFI{0};
        std::atomic<uint64> CompletedFI{0};
        std::atomic<uint64> FallbackHits{0};
        std::atomic<uint64> GpuErrors{0};
        std::atomic<uint64> CaughtExceptions{0};
        uint64 RetiredCount = 0;
        bool bObservedAnyANE = false;
        bool bObservedAnyAsyncQueue = false;
        bool bInspectedBackend = false;

        auto RetireLocal = [&](auto& ObjRef)
        {
            if (!ObjRef) return;
            id Raw = (id)ObjRef;
            ObjRef = nil;
            TObjCRetained<id> Adopted = TObjCRetained<id>::Adopt(Raw);
            FScopeLock Lock(&LocalRetireLock);
            LocalRetireQueue.Add(FDeferredRetirementItem{ MoveTemp(Adopted), LocalNextTicket });
            ++RetiredCount;
        };

        auto PurgeLocal = [&](bool bAll)
        {
            TArray<TObjCRetained<id>> Drop;
            {
                FScopeLock Lock(&LocalRetireLock);
                const uint64 Cutoff = bAll ? UINT64_MAX : (LocalActiveTickets.IsEmpty() ? LocalNextTicket : LocalCompletedTicket);
                for (int32 Idx = LocalRetireQueue.Num() - 1; Idx >= 0; --Idx)
                {
                    id Cand = LocalRetireQueue[Idx].Object.Get();
                    const bool bSoleOwner = !Cand ||
                        (CFGetRetainCount(DRAGON_OBJC_BRIDGE(CFTypeRef, Cand)) <= 1);
                    if (LocalRetireQueue[Idx].RetireAfterTicket <= Cutoff && (bAll || bSoleOwner))
                    {
                        Drop.Add(MoveTemp(LocalRetireQueue[Idx].Object));
                        LocalRetireQueue.RemoveAtSwap(Idx, 1, EAllowShrinking::No);
                    }
                }
            }
            if (bAll)
            {
                for (const TObjCRetained<id>& Item : Drop)
                {
                    WaitUntilSoleOwnerObjC(Item.Get(), 0.25);
                }
            }
        };

        auto DrainTestQueueAndReleaseActiveEffects = [&]()
        {
            const bool bNeedDrain = (ActiveTS != nil) || (ActiveFI != nil);
            if (bNeedDrain)
            {
                id<MTLCommandBuffer> StepDrain = [TestQueue commandBuffer];
                if (StepDrain)
                {
                    [StepDrain commit];
                    [StepDrain waitUntilCompleted];
                }
                const double WaitDeadline = FPlatformTime::Seconds() + 1.0;
                while (FPlatformTime::Seconds() < WaitDeadline)
                {
                    FScopeLock Lock(&LocalRetireLock);
                    if (LocalActiveTickets.IsEmpty())
                    {
                        break;
                    }
                    FPlatformProcess::SleepNoStats(0.0005f);
                }
            }
            if (ActiveFI)
            {
                WaitUntilSoleOwnerObjC(ActiveFI, 0.50);
                DRAGON_OBJC_RELEASE(ActiveFI);
                ++RetiredCount;
            }
            if (ActiveTS)
            {
                // Park ActiveTS back into GMetalFX.PersistentScalerPool with zero external bindings (never -dealloc!).
                WaitUntilSoleOwnerObjC((id)ActiveTS, 0.50);
                DetachTemporalScalerBindings(ActiveTS);
                ActiveTS = nil;
                ++RetiredCount;
            }
            PurgeLocal(true);
        };

        const float DevMinScale = [MTLFXTemporalScalerDescriptor supportedInputContentMinScaleForDevice:Dev];
        const float DevMaxScale = [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:Dev];

        // Submit overlapping multi-frame command buffers across rapid resolution switches without per-frame blocking.
        for (int32 Step = 0; Step < TotalIterations; ++Step)
        {
            PurgeLocal(false);
            // Switch resolution every 3 frames to stress deferred retirement while prior frames are still in flight on GPU!
            const FResCase& C = Cases[(Step / 3) % 5];
            const FScaleValidationResult ScaleRes = ValidateScalePair(
                uint32(C.InW), uint32(C.InH), uint32(C.OutW), uint32(C.OutH), DevMinScale, DevMaxScale);

            id<MTLTexture> SrcColor = MakePrivTex(MTLPixelFormatRGBA16Float, C.InW, C.InH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
            id<MTLTexture> SrcDepth = MakePrivTex(MTLPixelFormatDepth32Float, C.InW, C.InH, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            id<MTLTexture> PrepDepth = MakePrivTex(MTLPixelFormatR32Float, C.InW, C.InH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
            id<MTLTexture> PrepMotion = MakePrivTex(MTLPixelFormatRG16Float, C.InW, C.InH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
            id<MTLTexture> PrepColor = MakePrivTex(MTLPixelFormatRGBA16Float, C.InW, C.InH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
            id<MTLTexture> PrepExp = MakePrivTex(MTLPixelFormatR16Float, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
            id<MTLTexture> OutTex = MakePrivTex(MTLPixelFormatRGBA16Float, C.OutW, C.OutH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget);

            id<MTLCommandBuffer> Cmd = [TestQueue commandBuffer];
            FKeepAliveBagRef Keep = MakeKeepAliveBag();
            AddKeepAlive(Keep, (id)SrcColor);
            AddKeepAlive(Keep, (id)SrcDepth);
            AddKeepAlive(Keep, (id)PrepDepth);
            AddKeepAlive(Keep, (id)PrepMotion);
            AddKeepAlive(Keep, (id)PrepColor);
            AddKeepAlive(Keep, (id)PrepExp);
            AddKeepAlive(Keep, (id)OutTex);
            AddKeepAlive(Keep, (id)DummyRead);

            bool bThisStepTS = false;
            bool bThisStepFI = false;

            if (!ScaleRes.bValid)
            {
                FallbackHits.fetch_add(1, std::memory_order_relaxed);
                FCopyScene3DParamsMSL Fb{};
                Fb.SrcWidth = uint32(C.InW);
                Fb.SrcHeight = uint32(C.InH);
                Fb.DstWidth = uint32(C.OutW);
                Fb.DstHeight = uint32(C.OutH);
                id<MTLComputeCommandEncoder> Enc = [Cmd computeCommandEncoder];
                [Enc setComputePipelineState:FallbackPSO];
                [Enc setTexture:SrcColor atIndex:0];
                [Enc setTexture:OutTex atIndex:1];
                [Enc setBytes:&Fb length:sizeof(Fb) atIndex:0];
                [Enc dispatchThreadgroups:MTLSizeMake((C.OutW + 15) / 16, (C.OutH + 15) / 16, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [Enc endEncoding];
            }
            else
            {
                const bool bResChanged = (!ActiveTS || CurInW != C.InW || CurInH != C.InH || CurOutW != C.OutW || CurOutH != C.OutH);
                if (bResChanged)
                {
                    // Drain overlapping in-flight frames from the prior resolution, release ActiveFI, and park prior
                    // ActiveTS cleanly in PersistentScalerPool before acquiring/specializing the target scaler.
                    DrainTestQueueAndReleaseActiveEffects();
                    bool bCreatedFreshStepTS = false;
                    ActiveTS = GMetalFX.AcquireOrCreatePersistentTemporalScaler(
                        Dev,
                        C.InW,
                        C.InH,
                        C.OutW,
                        C.OutH,
                        MTLPixelFormatRGBA16Float,
                        MTLPixelFormatRGBA16Float,
                        /*bAutoExposure=*/ false,
                        bCreatedFreshStepTS);

                    FString StepClsName;
                    bool bInsp = false, bUseANE = false, bHasAsync = false;
                    InspectTemporalScalerBackend(ActiveTS, StepClsName, bInsp, bUseANE, bHasAsync);
                    GMetalFX.SetActiveScalerClassThreadSafe(StepClsName);
                    bInspectedBackend = bInspectedBackend || bInsp;
                    bObservedAnyANE = bObservedAnyANE || bUseANE;
                    bObservedAnyAsyncQueue = bObservedAnyAsyncQueue || bHasAsync;

                    if (bSupportFI && ActiveTS)
                    {
                        if (@available(macOS 26.0, *))
                        {
                            MTLFXFrameInterpolatorDescriptor* FID = [[MTLFXFrameInterpolatorDescriptor alloc] init];
                            FID.colorTextureFormat = MTLPixelFormatRGBA16Float;
                            FID.outputTextureFormat = MTLPixelFormatRGBA16Float;
                            FID.uiTextureFormat = MTLPixelFormatRGBA16Float;
                            FID.depthTextureFormat = MTLPixelFormatR32Float;
                            FID.motionTextureFormat = MTLPixelFormatRG16Float;
                            FID.inputWidth = C.InW;
                            FID.inputHeight = C.InH;
                            FID.outputWidth = C.OutW;
                            FID.outputHeight = C.OutH;
                            FID.scaler = ActiveTS;
                            ActiveFI = [FID newFrameInterpolatorWithDevice:Dev];
                            DRAGON_OBJC_RELEASE(FID);
                        }
                    }
                    CurInW = C.InW;
                    CurInH = C.InH;
                    CurOutW = C.OutW;
                    CurOutH = C.OutH;
                }

                FPrepareParamsMSL P{};
                P.ClipToPrevCol0 = FVector4f(1, 0, 0, 0);
                P.ClipToPrevCol1 = FVector4f(0, 1, 0, 0);
                P.ClipToPrevCol2 = FVector4f(0, 0, 1, 0);
                P.ClipToPrevCol3 = FVector4f(0, 0, 0, 1);
                P.InputWidth = uint32(C.InW);
                P.InputHeight = uint32(C.InH);
                P.CopyColor = 1u;
                P.HasEyeAdaptation = uint32(Step & 1);
                P.FallbackExposure = (Step % 4 == 0) ? 1.5f : 0.85f;

                id<MTLComputeCommandEncoder> PEnc = [Cmd computeCommandEncoder];
                [PEnc setComputePipelineState:PrepDepthPSO];
                [PEnc setTexture:SrcDepth atIndex:0];
                [PEnc setTexture:DummyRead atIndex:1];
                [PEnc setTexture:SrcColor atIndex:2];
                [PEnc setTexture:PrepDepth atIndex:3];
                [PEnc setTexture:PrepMotion atIndex:4];
                [PEnc setTexture:PrepColor atIndex:5];
                [PEnc setTexture:DummyRead atIndex:6];
                [PEnc setTexture:PrepExp atIndex:7];
                [PEnc setBytes:&P length:sizeof(P) atIndex:0];
                [PEnc dispatchThreadgroups:MTLSizeMake((C.InW + 15) / 16, (C.InH + 15) / 16, 1)
                     threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [PEnc endEncoding];

                if (ActiveTS)
                {
                    AddKeepAlive(Keep, (id)ActiveTS);
                    ActiveTS.colorTexture = PrepColor;
                    ActiveTS.depthTexture = PrepDepth;
                    ActiveTS.motionTexture = PrepMotion;
                    ActiveTS.exposureTexture = PrepExp;
                    ActiveTS.outputTexture = OutTex;
                    ActiveTS.inputContentWidth = C.InW;
                    ActiveTS.inputContentHeight = C.InH;
                    ActiveTS.preExposure = 1.0f;
                    ActiveTS.jitterOffsetX = (Step & 1) ? 0.25f : -0.25f;
                    ActiveTS.jitterOffsetY = (Step & 2) ? -0.25f : 0.25f;
                    ActiveTS.motionVectorScaleX = 1.0f;
                    ActiveTS.motionVectorScaleY = 1.0f;
                    ActiveTS.depthReversed = YES;
                    ActiveTS.reset = (bResChanged || (Step % 5 == 0)) ? YES : NO;
                    @try
                    {
                        [ActiveTS encodeToCommandBuffer:Cmd];
                        bThisStepTS = true;
                        EncodedTS.fetch_add(1, std::memory_order_relaxed);
                    }
                    @catch (NSException*)
                    {
                        CaughtExceptions.fetch_add(1, std::memory_order_relaxed);
                    }
                }

                if (bSupportFI && ActiveFI && bThisStepTS)
                {
                    if (@available(macOS 26.0, *))
                    {
                        id<MTLFXFrameInterpolator> FI = (id<MTLFXFrameInterpolator>)ActiveFI;
                        id<MTLTexture> Prev3D = MakePrivTex(MTLPixelFormatRGBA16Float, C.OutW, C.OutH, FI.colorTextureUsage | MTLTextureUsageShaderWrite);
                        id<MTLTexture> FIOut = MakePrivTex(MTLPixelFormatRGBA16Float, C.OutW, C.OutH, FI.outputTextureUsage | MTLTextureUsageShaderRead);
                        AddKeepAlive(Keep, (id)FI);
                        AddKeepAlive(Keep, (id)Prev3D);
                        AddKeepAlive(Keep, (id)FIOut);

                        FI.colorTexture = OutTex;
                        FI.prevColorTexture = Prev3D;
                        FI.depthTexture = PrepDepth;
                        FI.motionTexture = PrepMotion;
                        FI.uiTexture = nil;
                        FI.uiTextureComposited = NO;
                        FI.outputTexture = FIOut;
                        FI.motionVectorScaleX = 1.0f;
                        FI.motionVectorScaleY = 1.0f;
                        FI.deltaTime = 1.0f / 60.0f;
                        FI.nearPlane = 10.0f;
                        FI.farPlane = 100000.0f;
                        FI.fieldOfView = 60.0f;
                        FI.aspectRatio = float(C.OutW) / float(C.OutH);
                        FI.jitterOffsetX = 0.25f;
                        FI.jitterOffsetY = -0.25f;
                        FI.depthReversed = YES;
                        FI.shouldResetHistory = (bResChanged || (Step % 5 == 0)) ? YES : NO;
                        @try
                        {
                            [FI encodeToCommandBuffer:Cmd];
                            bThisStepFI = true;
                            EncodedFI.fetch_add(1, std::memory_order_relaxed);
                        }
                        @catch (NSException*)
                        {
                            CaughtExceptions.fetch_add(1, std::memory_order_relaxed);
                        }

                        DRAGON_OBJC_RELEASE(FIOut);
                        DRAGON_OBJC_RELEASE(Prev3D);
                    }
                }
            }

            uint64 StepTicket = 0;
            {
                FScopeLock Lock(&LocalRetireLock);
                StepTicket = ++LocalNextTicket;
                LocalActiveTickets.Add(StepTicket);
            }

            FCriticalSection* LockPtr = &LocalRetireLock;
            TArray<uint64>* ActivePtr = &LocalActiveTickets;
            uint64* NextPtr = &LocalNextTicket;
            uint64* CompPtr = &LocalCompletedTicket;
            std::atomic<uint64>* CompTSPtr = &CompletedTS;
            std::atomic<uint64>* CompFIPtr = &CompletedFI;
            std::atomic<uint64>* ErrPtr = &GpuErrors;

            [Cmd addCompletedHandler:^(id<MTLCommandBuffer> Done) {
                (void)Keep;
                const bool bOk = (Done.status == MTLCommandBufferStatusCompleted && Done.error == nil);
                if (bOk)
                {
                    if (bThisStepTS) CompTSPtr->fetch_add(1, std::memory_order_relaxed);
                    if (bThisStepFI) CompFIPtr->fetch_add(1, std::memory_order_relaxed);
                }
                else
                {
                    ErrPtr->fetch_add(1, std::memory_order_relaxed);
                }
                FScopeLock Lock(LockPtr);
                ActivePtr->RemoveSingleSwap(StepTicket, EAllowShrinking::No);
                if (ActivePtr->IsEmpty())
                {
                    *CompPtr = *NextPtr;
                }
                else
                {
                    uint64 MinT = (*ActivePtr)[0];
                    for (int32 I = 1; I < ActivePtr->Num(); ++I)
                    {
                        if ((*ActivePtr)[I] < MinT) MinT = (*ActivePtr)[I];
                    }
                    *CompPtr = MinT - 1ull;
                }
            }];
            [Cmd commit];

            // Also push per-frame staging texture into LocalRetireQueue to exercise ticket-gated texture retirement
            // across overlapping same-resolution frames while Cmd is in flight on GPU!
            RetireLocal(PrepColor);
            DRAGON_OBJC_RELEASE(OutTex);
            DRAGON_OBJC_RELEASE(PrepExp);
            DRAGON_OBJC_RELEASE(PrepMotion);
            DRAGON_OBJC_RELEASE(PrepDepth);
            DRAGON_OBJC_RELEASE(SrcDepth);
            DRAGON_OBJC_RELEASE(SrcColor);
        }

        // Drain final overlapping in-flight frames and release ActiveFI + ActiveTS as sole owner.
        DrainTestQueueAndReleaseActiveEffects();

        // Explicit zero-delay Frame-0 hotpath + non-black HDR pixel fidelity + live FMallocMimalloc -dealloc test:
        // 1) Exercises 4 pooled resolutions in HotCases[];
        // 2) Creates an unpooled standalone _MFXTemporalScalingEffectBBR (0x10004), encodes HDR (1.5, 0.75, 0.25, 1.0)
        //    at Frame 0 with zero delay, reads back center pixel to prove non-black HDR accuracy, and directly calls
        //    DRAGON_OBJC_RELEASE(StandaloneTS) to verify clean -dealloc under UE5's FMallocMimalloc!
        const FResCase HotCases[4] = {
            { 1344, 756, 2016, 1134 },
            { 1536, 864, 2304, 1296 },
            { 1600, 900, 2400, 1350 },
            { 1728, 972, 2592, 1458 }
        };
        int32 ZeroDelayFrame0Passes = 0;
        for (int32 HotIdx = 0; HotIdx < 4; ++HotIdx)
        {
            const FResCase& HC = HotCases[HotIdx];
            bool bCreatedFreshHot = false;
            id<MTLFXTemporalScaler> HotTS = GMetalFX.AcquireOrCreatePersistentTemporalScaler(
                Dev,
                HC.InW,
                HC.InH,
                HC.OutW,
                HC.OutH,
                MTLPixelFormatRGBA16Float,
                MTLPixelFormatRGBA16Float,
                /*bAutoExposure=*/ false,
                bCreatedFreshHot);
            if (HotTS)
            {
                id<MTLTexture> HColor = MakePrivTex(MTLPixelFormatRGBA16Float, HC.InW, HC.InH, HotTS.colorTextureUsage | MTLTextureUsageShaderWrite);
                id<MTLTexture> HDepth = MakePrivTex(MTLPixelFormatR32Float, HC.InW, HC.InH, HotTS.depthTextureUsage | MTLTextureUsageShaderWrite);
                id<MTLTexture> HMotion = MakePrivTex(MTLPixelFormatRG16Float, HC.InW, HC.InH, HotTS.motionTextureUsage | MTLTextureUsageShaderWrite);
                id<MTLTexture> HExp = MakePrivTex(MTLPixelFormatR16Float, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
                id<MTLTexture> HOut = MakePrivTex(MTLPixelFormatRGBA16Float, HC.OutW, HC.OutH, HotTS.outputTextureUsage | MTLTextureUsageRenderTarget);

                id<MTLCommandBuffer> HotCmd = [TestQueue commandBuffer];
                HotTS.colorTexture = HColor;
                HotTS.depthTexture = HDepth;
                HotTS.motionTexture = HMotion;
                HotTS.exposureTexture = HExp;
                HotTS.outputTexture = HOut;
                HotTS.inputContentWidth = HC.InW;
                HotTS.inputContentHeight = HC.InH;
                HotTS.preExposure = 1.0f;
                HotTS.depthReversed = YES;
                HotTS.reset = YES;
                [HotTS encodeToCommandBuffer:HotCmd];
                [HotCmd commit];
                [HotCmd waitUntilCompleted];
                if (HotCmd.status == MTLCommandBufferStatusCompleted && HotCmd.error == nil)
                {
                    ++ZeroDelayFrame0Passes;
                }
                else
                {
                    GpuErrors.fetch_add(1, std::memory_order_relaxed);
                }

                WaitUntilSoleOwnerObjC((id)HotTS, 0.50);
                DetachTemporalScalerBindings(HotTS);
                HotTS = nil;
                DRAGON_OBJC_RELEASE(HOut);
                DRAGON_OBJC_RELEASE(HExp);
                DRAGON_OBJC_RELEASE(HMotion);
                DRAGON_OBJC_RELEASE(HDepth);
                DRAGON_OBJC_RELEASE(HColor);
            }
        }

        bool bVerifiedHDRNonBlack = false;
        FString StandaloneClassName;
        {
            constexpr NSUInteger kVerInW = 640;
            constexpr NSUInteger kVerInH = 360;
            constexpr NSUInteger kVerOutW = 960;
            constexpr NSUInteger kVerOutH = 540;
            const bool bUseBBR = EnsureCrashSafeMetalFXBackendEnv();
            MTLFXTemporalScalerDescriptor* VerDesc = [[MTLFXTemporalScalerDescriptor alloc] init];
            VerDesc.colorTextureFormat = MTLPixelFormatRGBA16Float;
            VerDesc.depthTextureFormat = MTLPixelFormatR32Float;
            VerDesc.motionTextureFormat = MTLPixelFormatRG16Float;
            VerDesc.outputTextureFormat = MTLPixelFormatRGBA16Float;
            VerDesc.inputWidth = kVerInW;
            VerDesc.inputHeight = kVerInH;
            VerDesc.outputWidth = kVerOutW;
            VerDesc.outputHeight = kVerOutH;
            VerDesc.autoExposureEnabled = NO;
            VerDesc.requiresSynchronousInitialization = YES;
            if (bUseBBR && [VerDesc respondsToSelector:@selector(setVersion:)])
            {
                [VerDesc setVersion:kDragonMetalFXPureMetalScalerVersion];
            }
            id<MTLFXTemporalScaler> StandaloneTS = [VerDesc newTemporalScalerWithDevice:Dev];
            DRAGON_OBJC_RELEASE(VerDesc);
            if (StandaloneTS)
            {
                bool bDummyInsp = false, bDummyANE = false, bDummyAsync = false;
                InspectTemporalScalerBackend(StandaloneTS, StandaloneClassName, bDummyInsp, bDummyANE, bDummyAsync);

                id<MTLTexture> VCol = MakePrivTex(MTLPixelFormatRGBA16Float, kVerInW, kVerInH, StandaloneTS.colorTextureUsage | MTLTextureUsageRenderTarget);
                id<MTLTexture> VDep = MakePrivTex(MTLPixelFormatR32Float, kVerInW, kVerInH, StandaloneTS.depthTextureUsage | MTLTextureUsageRenderTarget);
                id<MTLTexture> VMot = MakePrivTex(MTLPixelFormatRG16Float, kVerInW, kVerInH, StandaloneTS.motionTextureUsage | MTLTextureUsageRenderTarget);
                id<MTLTexture> VExp = MakePrivTex(MTLPixelFormatR16Float, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
                id<MTLTexture> VOut = MakePrivTex(MTLPixelFormatRGBA16Float, kVerOutW, kVerOutH, StandaloneTS.outputTextureUsage | MTLTextureUsageShaderRead);
                MTLTextureDescriptor* ReadTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:kVerOutW height:kVerOutH mipmapped:NO];
                ReadTD.storageMode = MTLStorageModeShared;
                id<MTLTexture> VRead = [Dev newTextureWithDescriptor:ReadTD];

                id<MTLCommandBuffer> VCmd = [TestQueue commandBuffer];
                MTLRenderPassDescriptor* RP = [MTLRenderPassDescriptor renderPassDescriptor];
                RP.colorAttachments[0].texture = VCol;
                RP.colorAttachments[0].loadAction = MTLLoadActionClear;
                RP.colorAttachments[0].storeAction = MTLStoreActionStore;
                RP.colorAttachments[0].clearColor = MTLClearColorMake(1.50, 0.75, 0.25, 1.0);
                RP.colorAttachments[1].texture = VDep;
                RP.colorAttachments[1].loadAction = MTLLoadActionClear;
                RP.colorAttachments[1].storeAction = MTLStoreActionStore;
                RP.colorAttachments[1].clearColor = MTLClearColorMake(0.50, 0.0, 0.0, 1.0);
                RP.colorAttachments[2].texture = VMot;
                RP.colorAttachments[2].loadAction = MTLLoadActionClear;
                RP.colorAttachments[2].storeAction = MTLStoreActionStore;
                RP.colorAttachments[2].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
                id<MTLRenderCommandEncoder> RE = [VCmd renderCommandEncoderWithDescriptor:RP];
                [RE endEncoding];

                MTLRenderPassDescriptor* ExpRP = [MTLRenderPassDescriptor renderPassDescriptor];
                ExpRP.colorAttachments[0].texture = VExp;
                ExpRP.colorAttachments[0].loadAction = MTLLoadActionClear;
                ExpRP.colorAttachments[0].storeAction = MTLStoreActionStore;
                ExpRP.colorAttachments[0].clearColor = MTLClearColorMake(1.0, 0.0, 0.0, 1.0);
                id<MTLRenderCommandEncoder> ExpRE = [VCmd renderCommandEncoderWithDescriptor:ExpRP];
                [ExpRE endEncoding];

                StandaloneTS.colorTexture = VCol;
                StandaloneTS.depthTexture = VDep;
                StandaloneTS.motionTexture = VMot;
                StandaloneTS.exposureTexture = VExp;
                StandaloneTS.outputTexture = VOut;
                StandaloneTS.inputContentWidth = kVerInW;
                StandaloneTS.inputContentHeight = kVerInH;
                StandaloneTS.preExposure = 1.0f;
                StandaloneTS.depthReversed = YES;
                StandaloneTS.reset = YES;
                [StandaloneTS encodeToCommandBuffer:VCmd];

                id<MTLBlitCommandEncoder> Bl = [VCmd blitCommandEncoder];
                [Bl copyFromTexture:VOut toTexture:VRead];
                [Bl endEncoding];
                [VCmd commit];
                [VCmd waitUntilCompleted];

                if (VCmd.status == MTLCommandBufferStatusCompleted && VCmd.error == nil)
                {
                    FFloat16 CenterRGBA[4] = {};
                    [VRead getBytes:CenterRGBA
                        bytesPerRow:kVerOutW * 8
                         fromRegion:MTLRegionMake2D(kVerOutW / 2, kVerOutH / 2, 1, 1)
                        mipmapLevel:0];
                    const float OutR = float(CenterRGBA[0]);
                    const float OutG = float(CenterRGBA[1]);
                    const float OutB = float(CenterRGBA[2]);
                    bVerifiedHDRNonBlack = (OutR > 1.30f && OutR < 1.70f &&
                                            OutG > 0.60f && OutG < 0.90f &&
                                            OutB > 0.15f && OutB < 0.35f);
                }
                WaitUntilSoleOwnerObjC((id)StandaloneTS, 0.50);
                DetachTemporalScalerBindings(StandaloneTS);
                // Live verification that _MFXTemporalScalingEffectBBR deallocates cleanly under FMallocMimalloc!
                DRAGON_OBJC_RELEASE(StandaloneTS);
                DRAGON_OBJC_RELEASE(VRead);
                DRAGON_OBJC_RELEASE(VOut);
                DRAGON_OBJC_RELEASE(VExp);
                DRAGON_OBJC_RELEASE(VMot);
                DRAGON_OBJC_RELEASE(VDep);
                DRAGON_OBJC_RELEASE(VCol);
            }
        }

        const bool bAllSyncInitVerified = GMetalFX.bActiveScalerSyncInit.load();
        const uint32 FinalPoolSize = GMetalFX.PersistentScalerPoolSize.load(std::memory_order_acquire);

        int32 RemainingRetirements = 0;
        {
            FScopeLock Lock(&LocalRetireLock);
            RemainingRetirements = LocalRetireQueue.Num();
        }

        DRAGON_OBJC_RELEASE(DummyRead);
        DRAGON_OBJC_RELEASE(SharpenPSO);
        DRAGON_OBJC_RELEASE(FallbackPSO);
        DRAGON_OBJC_RELEASE(PrepDepthPSO);
        DRAGON_OBJC_RELEASE(Lib);
        DRAGON_OBJC_RELEASE(TestQueue);
        DRAGON_OBJC_RELEASE(CreatedDefaultDev);

        const uint64 EncTS = EncodedTS.load();
        const uint64 CompTS = CompletedTS.load();
        const uint64 EncFI = EncodedFI.load();
        const uint64 CompFI = CompletedFI.load();
        const uint64 FbHits = FallbackHits.load();
        const uint64 Errs = GpuErrors.load();
        const uint64 Excs = CaughtExceptions.load();

        const bool bAllPassed = bRejectedSharedStorage &&
                                IsPureMetalGpuBackendActive() &&
                                bAllSyncInitVerified &&
                                bVerifiedHDRNonBlack &&
                                ZeroDelayFrame0Passes == 4 &&
                                !bObservedAnyANE &&
                                !bObservedAnyAsyncQueue &&
                                EncTS > 0 &&
                                CompTS == EncTS &&
                                CompFI == EncFI &&
                                FbHits > 0 &&
                                RetiredCount >= 4 &&
                                RemainingRetirements == 0 &&
                                Errs == 0 &&
                                Excs == 0;

        Report->SetBoolField(TEXT("passed"), bAllPassed);
        Report->SetStringField(TEXT("temporal_scaler_class"), StandaloneClassName);
        Report->SetBoolField(TEXT("verified_hdr_nonblack_output"), bVerifiedHDRNonBlack);
        Report->SetBoolField(TEXT("temporal_scaler_sync_init"), bAllSyncInitVerified);
        Report->SetNumberField(TEXT("zero_delay_frame0_hotpath_passes"), double(ZeroDelayFrame0Passes));
        Report->SetNumberField(TEXT("persistent_scaler_pool_size"), double(FinalPoolSize));
        Report->SetBoolField(TEXT("scaler_backend_inspected"), bInspectedBackend);
        Report->SetBoolField(TEXT("observed_any_ane"), bObservedAnyANE);
        Report->SetBoolField(TEXT("observed_any_async_queue"), bObservedAnyAsyncQueue);
        Report->SetBoolField(TEXT("rejected_shared_storage_texture"), bRejectedSharedStorage);
        Report->SetNumberField(TEXT("temporal_encoded"), double(EncTS));
        Report->SetNumberField(TEXT("temporal_completed"), double(CompTS));
        Report->SetNumberField(TEXT("frame_interpolator_encoded"), double(EncFI));
        Report->SetNumberField(TEXT("frame_interpolator_completed"), double(CompFI));
        Report->SetNumberField(TEXT("fallback_upscale_passes"), double(FbHits));
        Report->SetNumberField(TEXT("retired_objects"), double(RetiredCount));
        Report->SetNumberField(TEXT("remaining_retirements_after_drain"), double(RemainingRetirements));
        Report->SetNumberField(TEXT("gpu_errors"), double(Errs));
        Report->SetNumberField(TEXT("objc_exceptions_caught"), double(Excs));
    }
    return Report;
}

TSharedRef<FJsonObject> RunHeavyLoadPacingSelfTest(int32 Frames, double SimulatedGpuLoadMs)
{
    auto Report = MakeShared<FJsonObject>();
    const int32 TotalFrames = FMath::Clamp(Frames, 6, 96);
    const double TargetGpuMs = FMath::Clamp(SimulatedGpuLoadMs, 8.0, 15.0);
    Report->SetNumberField(TEXT("requested_frames"), double(TotalFrames));
    Report->SetNumberField(TEXT("target_gpu_load_ms"), TargetGpuMs);

    @autoreleasepool
    {
        id<MTLDevice> Dev = nil;
        id<MTLDevice> CreatedDefaultDev = nil;
        if (GDynamicRHI && IsRHIMetal())
        {
            Dev = DRAGON_OBJC_BRIDGE(id<MTLDevice>, GDynamicRHI->RHIGetNativeDevice());
        }
        if (!Dev)
        {
            CreatedDefaultDev = MTLCreateSystemDefaultDevice();
            Dev = CreatedDefaultDev;
        }
        if (!Dev)
        {
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("no_metal_device"));
            return Report;
        }

        id<MTLCommandQueue> TestMainQueue = [Dev newCommandQueueWithMaxCommandBufferCount:32];
        NSError* CompileErr = nil;
        MTLCompileOptions* Opts = [[MTLCompileOptions alloc] init];
        id<MTLLibrary> Lib = [Dev newLibraryWithSource:GDragonMetalFXMSLSource options:Opts error:&CompileErr];
        DRAGON_OBJC_RELEASE(Opts);
        id<MTLFunction> SpinFn = Lib ? [Lib newFunctionWithName:@"DragonHeavyLoadSelfTestCS"] : nil;
        NSError* PsoErr = nil;
        id<MTLComputePipelineState> SpinPSO = SpinFn ? [Dev newComputePipelineStateWithFunction:SpinFn error:&PsoErr] : nil;
        DRAGON_OBJC_RELEASE(SpinFn);
        id<MTLBuffer> SpinBuf = [Dev newBufferWithLength:64 options:MTLResourceStorageModePrivate];

        if (!TestMainQueue || !Lib || !SpinPSO || !SpinBuf)
        {
            DRAGON_OBJC_RELEASE(SpinBuf);
            DRAGON_OBJC_RELEASE(SpinPSO);
            DRAGON_OBJC_RELEASE(Lib);
            DRAGON_OBJC_RELEASE(TestMainQueue);
            DRAGON_OBJC_RELEASE(CreatedDefaultDev);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("pacer_test_pipeline_init_failed"));
            return Report;
        }

        // Calibrate GPU spin iteration count for TargetGpuMs (~12.5 ms heavy tactical-map GPU load).
        uint32 CalibratedSpinIters = 180000u;
        {
            id<MTLCommandBuffer> CalibCb = [TestMainQueue commandBuffer];
            id<MTLComputeCommandEncoder> Enc = [CalibCb computeCommandEncoder];
            [Enc setComputePipelineState:SpinPSO];
            [Enc setBuffer:SpinBuf offset:0 atIndex:0];
            [Enc setBytes:&CalibratedSpinIters length:sizeof(CalibratedSpinIters) atIndex:1];
            [Enc dispatchThreadgroups:MTLSizeMake(256, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            [Enc endEncoding];
            const double CalibT0 = FPlatformTime::Seconds();
            [CalibCb commit];
            [CalibCb waitUntilCompleted];
            const double ProbeMs = (FPlatformTime::Seconds() - CalibT0) * 1000.0;
            if (ProbeMs > 0.05)
            {
                const double Scaled = double(CalibratedSpinIters) * (TargetGpuMs / ProbeMs);
                CalibratedSpinIters = uint32(FMath::Clamp(Scaled, 10000.0, 20000000.0));
            }
        }

        constexpr NSUInteger kTestW = 640;
        constexpr NSUInteger kTestH = 360;
        constexpr MTLPixelFormat kTestFmt = MTLPixelFormatBGRA8Unorm;

        CAMetalLayer* TestLayer = [[CAMetalLayer alloc] init];
        TestLayer.device = Dev;
        TestLayer.pixelFormat = kTestFmt;
        TestLayer.drawableSize = CGSizeMake(double(kTestW), double(kTestH));
        TestLayer.maximumDrawableCount = 3;
        TestLayer.allowsNextDrawableTimeout = YES;
        TestLayer.framebufferOnly = YES;

        id<MTLTexture> InterpRing[FDragonMetalFXPresentPacer::kSlotCount] = { nil, nil, nil };
        id<MTLTexture> RealRing[FDragonMetalFXPresentPacer::kSlotCount] = { nil, nil, nil };
        for (int32 Idx = 0; Idx < FDragonMetalFXPresentPacer::kSlotCount; ++Idx)
        {
            MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kTestFmt width:kTestW height:kTestH mipmapped:NO];
            TD.storageMode = MTLStorageModePrivate;
            TD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
            InterpRing[Idx] = [Dev newTextureWithDescriptor:TD];
            RealRing[Idx] = [Dev newTextureWithDescriptor:TD];
        }

        struct FPresentedEntry
        {
            uint32 SeqIdx = 0;
            bool bIntermediate = false;
            double TimeSec = 0.0;
        };

        FCriticalSection RecMutex;
        TArray<FPresentedEntry> PresentedLog;
        PresentedLog.Reserve(TotalFrames * 2 + 8);
        const double StartWallSec = FPlatformTime::Seconds();

        FDragonMetalFXPresentPacer TestPacer;
        TestPacer.CanPresentCallback = [](const FDragonMetalFXPresentPacer::FPairedWorkItem&) -> bool {
            return true;
        };
        FCriticalSection* RecMutexPtr = &RecMutex;
        TArray<FPresentedEntry>* PresentedLogPtr = &PresentedLog;
        TestPacer.OnDrawablePresentedCallback = [RecMutexPtr, PresentedLogPtr, StartWallSec](id<MTLDrawable>, bool bInterm, uint32 Seq) {
            const double RelSec = FPlatformTime::Seconds() - StartWallSec;
            FScopeLock RecLock(RecMutexPtr);
            PresentedLogPtr->Add(FPresentedEntry{ Seq, bInterm, RelSec });
        };

        if (!TestPacer.EnsureStarted(Dev))
        {
            for (int32 Idx = 0; Idx < FDragonMetalFXPresentPacer::kSlotCount; ++Idx)
            {
                DRAGON_OBJC_RELEASE(InterpRing[Idx]);
                DRAGON_OBJC_RELEASE(RealRing[Idx]);
            }
            DRAGON_OBJC_RELEASE(TestLayer);
            DRAGON_OBJC_RELEASE(SpinBuf);
            DRAGON_OBJC_RELEASE(SpinPSO);
            DRAGON_OBJC_RELEASE(Lib);
            DRAGON_OBJC_RELEASE(TestMainQueue);
            DRAGON_OBJC_RELEASE(CreatedDefaultDev);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("pacer_start_failed"));
            return Report;
        }

        // Phase 1: Submit TotalFrames at 60 FPS cadence with heavy ~12.5ms GPU work AND 1-frame CPU/RHI pipeline lead
        // (next frame arrives at ~10.8ms while prior frame's GPU work & half-frame pacer are still in flight!).
        std::atomic<uint64> MainGpuErrors{0};
        std::atomic<uint64>* MainGpuErrorsPtr = &MainGpuErrors;
        FDragonMetalFXPresentPacer* TestPacerPtr = &TestPacer;
        const double NominalDtSec = 1.0 / 60.0;

        for (int32 FrameIdx = 0; FrameIdx < TotalFrames; ++FrameIdx)
        {
            const double TargetSubmitOffsetSec = (FrameIdx == 0)
                ? 0.0
                : ((double(FrameIdx) - 0.35) * NominalDtSec);
            while ((FPlatformTime::Seconds() - StartWallSec) < TargetSubmitOffsetSec)
            {
                FPlatformProcess::SleepNoStats(0.00025f);
            }

            FKeepAliveBagRef Keep = MakeKeepAliveBag();
            int32 SlotIdx = 0;
            uint64 GpuReadyVal = 0;
            uint64 PaceMidVal = 0;
            uint64 PaceRealVal = 0;
            uint64 ItemEpoch = 0;
            FDragonMetalFXPresentPacer::FSlotLeasePtr Lease;

            const bool bAcquired = TestPacer.AcquireSlotWithBackpressure(
                /*MaxInFlightSlots=*/ 2,
                /*MaxWaitSec=*/ 0.250,
                Keep,
                SlotIdx,
                GpuReadyVal,
                PaceMidVal,
                PaceRealVal,
                ItemEpoch,
                Lease);
            if (!bAcquired)
            {
                break;
            }

            AddKeepAlive(Keep, (id)InterpRing[SlotIdx]);
            AddKeepAlive(Keep, (id)RealRing[SlotIdx]);
            AddKeepAlive(Keep, (id)SpinBuf);

            // Inject a sudden light frame mid-run to verify PacingWorker anti-collision guard too.
            const uint32 StepSpinIters = (FrameIdx == (TotalFrames / 2))
                ? FMath::Max<uint32>(1000u, CalibratedSpinIters / 4u)
                : CalibratedSpinIters;

            id<MTLCommandBuffer> RenderCb = [TestMainQueue commandBuffer];
            id<MTLComputeCommandEncoder> Enc = [RenderCb computeCommandEncoder];
            [Enc setComputePipelineState:SpinPSO];
            [Enc setBuffer:SpinBuf offset:0 atIndex:0];
            [Enc setBytes:&StepSpinIters length:sizeof(StepSpinIters) atIndex:1];
            [Enc dispatchThreadgroups:MTLSizeMake(256, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            [Enc endEncoding];
            if (id<MTLSharedEvent> GpuEv = TestPacer.GetGpuReadyEvent())
            {
                [RenderCb encodeSignalEvent:GpuEv value:GpuReadyVal];
            }

            [RenderCb addCompletedHandler:^(id<MTLCommandBuffer> DoneRender) {
                (void)Keep;
                if (DoneRender.status == MTLCommandBufferStatusCompleted && DoneRender.error == nil)
                {
                    TestPacerPtr->NotifyRenderFrameGpuCompleted(PaceMidVal, PaceRealVal, ItemEpoch, NominalDtSec);
                }
                else
                {
                    MainGpuErrorsPtr->fetch_add(1, std::memory_order_relaxed);
                    TestPacerPtr->ForceAdvanceGatesTo(GpuReadyVal, PaceRealVal);
                }
            }];
            [RenderCb commit];

            FDragonMetalFXPresentPacer::FPairedWorkItem Item{};
            Item.SlotIndex = SlotIdx;
            Item.SequenceIndex = uint32(FrameIdx);
            Item.GpuReadyVal = GpuReadyVal;
            Item.PaceMidVal = PaceMidVal;
            Item.PaceRealVal = PaceRealVal;
            Item.ItemEpoch = ItemEpoch;
            Item.FrameDtSec = NominalDtSec;
            Item.MinPresentDurationSec = 0.70 / 120.0;
            Item.HostW = kTestW;
            Item.HostH = kTestH;
            Item.HostFmt = kTestFmt;
            Item.OutMinX = 0;
            Item.OutMinY = 0;
            Item.InterpW = kTestW;
            Item.InterpH = kTestH;
            Item.bStandaloneLayer = true;
            Item.LayerRef = TObjCRetained<CAMetalLayer*>(TestLayer);
            Item.InterpTexRef = TObjCRetained<id<MTLTexture>>(InterpRing[SlotIdx]);
            Item.RealTexRef = TObjCRetained<id<MTLTexture>>(RealRing[SlotIdx]);
            Item.Lease = MoveTemp(Lease);

            TestPacer.EnqueuePairedPresent(MoveTemp(Item));
        }

        TestPacer.WaitUntilAllQueuedPresented(2.50);
        // Allow CoreAnimation addPresentedHandler callbacks for the final drawable to land.
        const double HandlerDeadline = FPlatformTime::Seconds() + 0.25;
        while (FPlatformTime::Seconds() < HandlerDeadline)
        {
            {
                FScopeLock RecLock(&RecMutex);
                if (PresentedLog.Num() >= TotalFrames * 2)
                {
                    break;
                }
            }
            FPlatformProcess::SleepNoStats(0.002f);
        }

        int32 PresentedInterp = 0;
        int32 PresentedReal = 0;
        int32 OrderErrors = 0;
        double MeanStepMs = 0.0;
        {
            FScopeLock RecLock(&RecMutex);
            double SumStepSec = 0.0;
            int32 StepCount = 0;
            for (int32 Idx = 0; Idx < PresentedLog.Num(); ++Idx)
            {
                if (PresentedLog[Idx].bIntermediate)
                {
                    ++PresentedInterp;
                }
                else
                {
                    ++PresentedReal;
                }
                const uint32 ExpectedSeq = uint32(Idx / 2);
                const bool bExpectedInterm = ((Idx % 2) == 0);
                if (PresentedLog[Idx].SeqIdx != ExpectedSeq || PresentedLog[Idx].bIntermediate != bExpectedInterm)
                {
                    ++OrderErrors;
                }
                if (Idx > 0)
                {
                    SumStepSec += (PresentedLog[Idx].TimeSec - PresentedLog[Idx - 1].TimeSec);
                    ++StepCount;
                }
            }
            if (StepCount > 0)
            {
                MeanStepMs = (SumStepSec / double(StepCount)) * 1000.0;
            }
        }

        const uint64 Phase1Enqueued = TestPacer.PairedEnqueued.load();
        const uint64 Phase1Completed = TestPacer.PairedCompleted.load();
        const uint64 Phase1SubInterp = TestPacer.SubmittedInterpolatedDrawables.load();
        const uint64 Phase1CompReal = TestPacer.CompletedRealDrawables.load();
        const uint64 Phase1BackpressureDrops = TestPacer.BackpressureDrops.load();

        // Phase 2: Stress mid-flight Epoch invalidation & instant non-deadlocking queue drain (camera-cut / resize).
        const double AbortStartSec = FPlatformTime::Seconds();
        for (int32 Extra = 0; Extra < 2; ++Extra)
        {
            FKeepAliveBagRef Keep = MakeKeepAliveBag();
            int32 SlotIdx = 0;
            uint64 GpuReadyVal = 0, PaceMidVal = 0, PaceRealVal = 0, ItemEpoch = 0;
            FDragonMetalFXPresentPacer::FSlotLeasePtr Lease;
            if (TestPacer.AcquireSlotWithBackpressure(2, 0.10, Keep, SlotIdx, GpuReadyVal, PaceMidVal, PaceRealVal, ItemEpoch, Lease))
            {
                AddKeepAlive(Keep, (id)SpinBuf);
                id<MTLCommandBuffer> ExtraCb = [TestMainQueue commandBuffer];
                id<MTLComputeCommandEncoder> Enc = [ExtraCb computeCommandEncoder];
                [Enc setComputePipelineState:SpinPSO];
                [Enc setBuffer:SpinBuf offset:0 atIndex:0];
                [Enc setBytes:&CalibratedSpinIters length:sizeof(CalibratedSpinIters) atIndex:1];
                [Enc dispatchThreadgroups:MTLSizeMake(256, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
                [Enc endEncoding];
                if (id<MTLSharedEvent> GpuEv = TestPacer.GetGpuReadyEvent())
                {
                    [ExtraCb encodeSignalEvent:GpuEv value:GpuReadyVal];
                }
                [ExtraCb addCompletedHandler:^(id<MTLCommandBuffer>) {
                    (void)Keep;
                }];
                [ExtraCb commit];

                FDragonMetalFXPresentPacer::FPairedWorkItem Item{};
                Item.SlotIndex = SlotIdx;
                Item.SequenceIndex = uint32(1000 + Extra);
                Item.GpuReadyVal = GpuReadyVal;
                Item.PaceMidVal = PaceMidVal;
                Item.PaceRealVal = PaceRealVal;
                Item.ItemEpoch = ItemEpoch;
                Item.FrameDtSec = NominalDtSec;
                Item.MinPresentDurationSec = 0.70 / 120.0;
                Item.HostW = kTestW;
                Item.HostH = kTestH;
                Item.HostFmt = kTestFmt;
                Item.InterpW = kTestW;
                Item.InterpH = kTestH;
                Item.bStandaloneLayer = true;
                Item.LayerRef = TObjCRetained<CAMetalLayer*>(TestLayer);
                Item.InterpTexRef = TObjCRetained<id<MTLTexture>>(InterpRing[SlotIdx]);
                Item.RealTexRef = TObjCRetained<id<MTLTexture>>(RealRing[SlotIdx]);
                Item.Lease = MoveTemp(Lease);
                TestPacer.EnqueuePairedPresent(MoveTemp(Item));
            }
        }
        TestPacer.InvalidateEpoch(/*bDrainGpuQueue=*/ true);
        const double AbortDrainMs = (FPlatformTime::Seconds() - AbortStartSec) * 1000.0;
        const int32 SlotsRemainingAfterDrain = TestPacer.SlotsInFlight.load();

        {
            id<MTLCommandBuffer> MainDrain = [TestMainQueue commandBuffer];
            [MainDrain commit];
            [MainDrain waitUntilCompleted];
        }
        TestPacer.ShutdownAndRelease();

        for (int32 Idx = 0; Idx < FDragonMetalFXPresentPacer::kSlotCount; ++Idx)
        {
            DRAGON_OBJC_RELEASE(InterpRing[Idx]);
            DRAGON_OBJC_RELEASE(RealRing[Idx]);
        }
        DRAGON_OBJC_RELEASE(TestLayer);
        DRAGON_OBJC_RELEASE(SpinBuf);
        DRAGON_OBJC_RELEASE(SpinPSO);
        DRAGON_OBJC_RELEASE(Lib);
        DRAGON_OBJC_RELEASE(TestMainQueue);
        DRAGON_OBJC_RELEASE(CreatedDefaultDev);

        const int32 DroppedRealFrames = FMath::Max(0, TotalFrames - int32(Phase1CompReal));
        const bool bPassed = (Phase1Enqueued == uint64(TotalFrames)) &&
                             (Phase1Completed == uint64(TotalFrames)) &&
                             (Phase1SubInterp == uint64(TotalFrames)) &&
                             (Phase1CompReal == uint64(TotalFrames)) &&
                             (PresentedInterp == TotalFrames) &&
                             (PresentedReal == TotalFrames) &&
                             (DroppedRealFrames == 0) &&
                             (OrderErrors == 0) &&
                             (Phase1BackpressureDrops == 0) &&
                             (SlotsRemainingAfterDrain == 0) &&
                             (MainGpuErrors.load() == 0);

        Report->SetBoolField(TEXT("passed"), bPassed);
        Report->SetNumberField(TEXT("calibrated_spin_iters"), double(CalibratedSpinIters));
        Report->SetNumberField(TEXT("paired_enqueued"), double(Phase1Enqueued));
        Report->SetNumberField(TEXT("paired_completed"), double(Phase1Completed));
        Report->SetNumberField(TEXT("submitted_interpolated_drawables"), double(Phase1SubInterp));
        Report->SetNumberField(TEXT("completed_real_drawables"), double(Phase1CompReal));
        Report->SetNumberField(TEXT("presented_interpolated"), double(PresentedInterp));
        Report->SetNumberField(TEXT("presented_real"), double(PresentedReal));
        Report->SetNumberField(TEXT("dropped_real_frames"), double(DroppedRealFrames));
        Report->SetNumberField(TEXT("order_errors"), double(OrderErrors));
        Report->SetNumberField(TEXT("backpressure_drops"), double(Phase1BackpressureDrops));
        Report->SetNumberField(TEXT("mean_present_step_ms"), MeanStepMs);
        Report->SetNumberField(TEXT("epoch_abort_drain_ms"), AbortDrainMs);
        Report->SetNumberField(TEXT("slots_in_flight_after_drain"), double(SlotsRemainingAfterDrain));
        Report->SetNumberField(TEXT("gpu_errors"), double(MainGpuErrors.load()));
    }
    return Report;
}

TSharedRef<FJsonObject> RunRhiUiConsistencySelfTest(int32 Frames)
{
    auto Report = MakeShared<FJsonObject>();
    FDragonMetalFX::Initialize();

    const int32 TotalFrames = FMath::Clamp(Frames, 32, 64);
    Report->SetNumberField(TEXT("frames_requested"), double(TotalFrames));

    if (!GMetalFX.bTemporalSupported.load() || !GMetalFX.bFrameInterpSupported.load())
    {
        Report->SetBoolField(TEXT("passed"), false);
        Report->SetStringField(TEXT("error"), TEXT("metalfx_not_supported_on_device"));
        return Report;
    }

    const bool bSavedTemporal = GMetalFX.bTemporalEnabled.load(std::memory_order_relaxed);
    const bool bSavedFI = GMetalFX.bFrameInterpEnabled.load(std::memory_order_relaxed);
    FDragonMetalFX::ApplySettings(true, true);

    // Exact 75% ScreenPercentage ratio (768x432 -> 1024x576 = 1.3333x) matching player 4K 75% config.
    constexpr uint32 kInW = 768;
    constexpr uint32 kInH = 432;
    constexpr uint32 kOutW = 1024;
    constexpr uint32 kOutH = 576;
    constexpr MTLPixelFormat kSwapFmt = MTLPixelFormatBGRA8Unorm;
    const int32 SteadyStartFrame = 2;
    const int32 HdrProbeFrame = TotalFrames / 2;

    struct FUiSelfTestParamsCPU
    {
        uint32 InWidth = kInW;
        uint32 InHeight = kInH;
        uint32 OutWidth = kOutW;
        uint32 OutHeight = kOutH;
        uint32 FrameIndex = 0;
        float BgStepPx = 4.0f;
        float OrbStepPx = 10.0f;
        uint32 Pad0 = 0;
    };

    const bool bUseLiveMetalRHI = (GDynamicRHI != nullptr) && !GUsingNullRHI && IsRHIMetal();
    Report->SetBoolField(TEXT("rhi_pipeline_exercised"), bUseLiveMetalRHI);

    @autoreleasepool
    {
        id<MTLDevice> CreatedDev = nil;
        id<MTLCommandQueue> StandaloneQueue = nil;
        id<MTLDevice> ActiveDev = nil;

        if (bUseLiveMetalRHI)
        {
            ENQUEUE_RENDER_COMMAND(DragonMetalFXQueryDev)(
                [&ActiveDev](FRHICommandListImmediate& RHICmdList)
                {
                    EnqueueOnMetalQueue(RHICmdList, TEXT("SelfTest::QueryDevice"), [&ActiveDev](MTL::CommandQueue* RawQueue)
                    {
                        id<MTLCommandQueue> Q = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                        ActiveDev = Q ? Q.device : nil;
                    });
                });
            FlushRenderingCommands();
        }
        else
        {
            CreatedDev = MTLCreateSystemDefaultDevice();
            ActiveDev = CreatedDev;
            if (ActiveDev)
            {
                StandaloneQueue = [ActiveDev newCommandQueueWithMaxCommandBufferCount:64];
                StandaloneQueue.label = @"DragonMetalFX.UiConsistencyStandaloneQueue";
            }
        }

        if (!ActiveDev || (!bUseLiveMetalRHI && !StandaloneQueue))
        {
            DRAGON_OBJC_RELEASE(StandaloneQueue);
            DRAGON_OBJC_RELEASE(CreatedDev);
            FDragonMetalFX::ApplySettings(bSavedTemporal, bSavedFI);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("failed_to_acquire_metal_device_or_queue"));
            return Report;
        }

        id<MTLComputePipelineState> Synth3DPSO = nil;
        id<MTLComputePipelineState> Tonemap3DPSO = nil;
        id<MTLComputePipelineState> DrawUiPSO = nil;
        {
            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
            if (GMetalFX.EnsurePipelines(ActiveDev) && GMetalFX.ShaderLib)
            {
                auto BuildTestPSO = [&](NSString* Name) -> id<MTLComputePipelineState>
                {
                    id<MTLFunction> Fn = [GMetalFX.ShaderLib newFunctionWithName:Name];
                    if (!Fn) return nil;
                    NSError* Err = nil;
                    id<MTLComputePipelineState> P = [ActiveDev newComputePipelineStateWithFunction:Fn error:&Err];
                    DRAGON_OBJC_RELEASE(Fn);
                    return P;
                };
                Synth3DPSO = BuildTestPSO(@"DragonSynthUiTest3DCS");
                Tonemap3DPSO = BuildTestPSO(@"DragonTonemapUiTest3DCS");
                DrawUiPSO = BuildTestPSO(@"DragonDrawUiTestOverlayCS");
            }
        }

        if (!Synth3DPSO || !Tonemap3DPSO || !DrawUiPSO)
        {
            DRAGON_OBJC_RELEASE(Synth3DPSO);
            DRAGON_OBJC_RELEASE(Tonemap3DPSO);
            DRAGON_OBJC_RELEASE(DrawUiPSO);
            DRAGON_OBJC_RELEASE(StandaloneQueue);
            DRAGON_OBJC_RELEASE(CreatedDev);
            FDragonMetalFX::ApplySettings(bSavedTemporal, bSavedFI);
            Report->SetBoolField(TEXT("passed"), false);
            Report->SetStringField(TEXT("error"), TEXT("failed_to_create_selftest_psos"));
            return Report;
        }

        MTLTextureDescriptor* InHdrTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:kInW height:kInH mipmapped:NO];
        InHdrTD.storageMode = MTLStorageModePrivate;
        InHdrTD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
        id<MTLTexture> InHdrRing[3] = {
            [ActiveDev newTextureWithDescriptor:InHdrTD],
            [ActiveDev newTextureWithDescriptor:InHdrTD],
            [ActiveDev newTextureWithDescriptor:InHdrTD]
        };

        MTLTextureDescriptor* UpHdrTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:kOutW height:kOutH mipmapped:NO];
        UpHdrTD.storageMode = MTLStorageModePrivate;
        UpHdrTD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
        id<MTLTexture> UpscaledHdrRing[3] = {
            [ActiveDev newTextureWithDescriptor:UpHdrTD],
            [ActiveDev newTextureWithDescriptor:UpHdrTD],
            [ActiveDev newTextureWithDescriptor:UpHdrTD]
        };

        MTLTextureDescriptor* HdrReadTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:kOutW height:kOutH mipmapped:NO];
        HdrReadTD.storageMode = MTLStorageModeShared;
        HdrReadTD.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> ReadbackHdrProbe = [ActiveDev newTextureWithDescriptor:HdrReadTD];

        TArray<id<MTLTexture>> ReadbackInterp;
        TArray<id<MTLTexture>> ReadbackReal;
        ReadbackInterp.SetNumZeroed(TotalFrames);
        ReadbackReal.SetNumZeroed(TotalFrames);
        for (int32 Idx = 0; Idx < TotalFrames; ++Idx)
        {
            MTLTextureDescriptor* RbTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kSwapFmt width:kOutW height:kOutH mipmapped:NO];
            RbTD.storageMode = MTLStorageModeShared;
            RbTD.usage = MTLTextureUsageShaderRead;
            ReadbackInterp[Idx] = [ActiveDev newTextureWithDescriptor:RbTD];
            ReadbackReal[Idx] = [ActiveDev newTextureWithDescriptor:RbTD];
        }

        // Pre-filled bright azure badge texture used in standalone (-NullRHI) path to match AddClearRenderTargetPass in -RenderOffscreen.
        MTLTextureDescriptor* BadgeTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kSwapFmt width:44 height:64 mipmapped:NO];
        BadgeTD.storageMode = MTLStorageModeShared;
        BadgeTD.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> BadgeSrcTex = [ActiveDev newTextureWithDescriptor:BadgeTD];
        if (BadgeSrcTex)
        {
            TArray<uint8> BadgeBytes;
            BadgeBytes.SetNumUninitialized(44 * 64 * 4);
            for (int32 P = 0; P < 44 * 64; ++P)
            {
                BadgeBytes[P * 4 + 0] = 248; // B
                BadgeBytes[P * 4 + 1] = 115; // G
                BadgeBytes[P * 4 + 2] = 6;   // R
                BadgeBytes[P * 4 + 3] = 255; // A
            }
            [BadgeSrcTex replaceRegion:MTLRegionMake2D(0, 0, 44, 64) mipmapLevel:0 withBytes:BadgeBytes.GetData() bytesPerRow:44 * 4];
        }

        std::atomic<int32> SelfTestGpuErrors{0};
        std::atomic<int32>* GpuErrPtr = &SelfTestGpuErrors;

        auto EncodeTemporalAnd3DCapture = [&](id<MTLCommandQueue> CmdQueue, id<MTLTexture> SharedBBMTL, int32 FrameIdx)
        {
            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
            GMetalFX.PurgeCompletedRetirements(false);
            GMetalFX.FIPresentFmt = kSwapFmt;

            const int32 SlotIdx = (GMetalFX.ActivePrepSlot + 1) % FDragonMetalFXState::kPrepSlotCount;
            GMetalFX.ActivePrepSlot = SlotIdx;
            if (!GMetalFX.EnsurePreparedSlot(CmdQueue, ActiveDev, SlotIdx, kInW, kInH, /*bNeedColorCopy=*/ false))
            {
                return;
            }
            FPreparedFrameSlot& Slot = GMetalFX.PrepSlots[SlotIdx];

            bool bCreatedFreshTS = false;
            id<MTLFXTemporalScaler> TS = GMetalFX.TemporalScaler;
            if (!TS ||
                GMetalFX.TSInW != kInW || GMetalFX.TSInH != kInH ||
                GMetalFX.TSOutW != kOutW || GMetalFX.TSOutH != kOutH ||
                GMetalFX.TSColorFmt != MTLPixelFormatRGBA16Float ||
                GMetalFX.TSOutFmt != MTLPixelFormatRGBA16Float)
            {
                TS = GMetalFX.AcquireOrCreatePersistentTemporalScaler(
                    ActiveDev, kInW, kInH, kOutW, kOutH,
                    MTLPixelFormatRGBA16Float, MTLPixelFormatRGBA16Float,
                    /*bAutoExposure=*/ false, bCreatedFreshTS);
                if (!TS)
                {
                    return;
                }
                GMetalFX.TemporalScaler = TS;
                GMetalFX.TSInW = kInW;
                GMetalFX.TSInH = kInH;
                GMetalFX.TSOutW = kOutW;
                GMetalFX.TSOutH = kOutH;
                GMetalFX.TSColorFmt = MTLPixelFormatRGBA16Float;
                GMetalFX.TSOutFmt = MTLPixelFormatRGBA16Float;

                FString TSCls;
                bool bInspected = false, bANE = false, bAsyncQ = false;
                InspectTemporalScalerBackend(TS, TSCls, bInspected, bANE, bAsyncQ);
                GMetalFX.SetActiveScalerClassThreadSafe(TSCls);
                GMetalFX.bScalerBackendInspected.store(bInspected, std::memory_order_relaxed);
                GMetalFX.bActiveScalerUseANE.store(bANE, std::memory_order_relaxed);
                GMetalFX.bActiveScalerHasAsyncQueue.store(bAsyncQ, std::memory_order_relaxed);
            }

            if (GMetalFX.Scene3DW != kOutW || GMetalFX.Scene3DH != kOutH || GMetalFX.Scene3DFmt != kSwapFmt ||
                !GMetalFX.Scene3DTex[0] || !GMetalFX.Scene3DTex[1])
            {
                GMetalFX.DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ false);
                GMetalFX.RetireObjC(GMetalFX.Scene3DTex[0]);
                GMetalFX.RetireObjC(GMetalFX.Scene3DTex[1]);
                GMetalFX.PurgeCompletedRetirements(true);
                for (int32 S = 0; S < 2; ++S)
                {
                    MTLTextureDescriptor* TD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kSwapFmt width:kOutW height:kOutH mipmapped:NO];
                    TD.storageMode = MTLStorageModePrivate;
                    TD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
                    GMetalFX.Scene3DTex[S] = [ActiveDev newTextureWithDescriptor:TD];
                }
                GMetalFX.Scene3DW = kOutW;
                GMetalFX.Scene3DH = kOutH;
                GMetalFX.Scene3DFmt = kSwapFmt;
                GMetalFX.CurScene3DSlot = 0;
                GMetalFX.ValidScene3DCount = 0;
                GMetalFX.bFIForceReset.store(true, std::memory_order_release);
            }
            else
            {
                GMetalFX.CurScene3DSlot = 1 - GMetalFX.CurScene3DSlot;
            }

            id<MTLTexture> InHdr = InHdrRing[SlotIdx];
            id<MTLTexture> UpHdr = UpscaledHdrRing[SlotIdx];
            id<MTLTexture> DstScene3D = GMetalFX.Scene3DTex[GMetalFX.CurScene3DSlot];
            if (!InHdr || !UpHdr || !DstScene3D || !SharedBBMTL)
            {
                return;
            }

            FUiSelfTestParamsCPU Params{};
            Params.FrameIndex = uint32(FrameIdx);

            id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
            CmdBuf.label = @"DragonMetalFX.SelfTest3DAndTemporal";

            {
                id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
                [Enc setComputePipelineState:Synth3DPSO];
                [Enc setTexture:InHdr atIndex:0];
                [Enc setTexture:Slot.DepthTex atIndex:1];
                [Enc setTexture:Slot.MotionTex atIndex:2];
                [Enc setTexture:Slot.ExposureTex atIndex:3];
                [Enc setBytes:&Params length:sizeof(Params) atIndex:0];
                [Enc dispatchThreadgroups:MTLSizeMake((kInW + 15) / 16, (kInH + 15) / 16, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [Enc endEncoding];
            }

            TS.colorTexture = InHdr;
            TS.depthTexture = Slot.DepthTex;
            TS.motionTexture = Slot.MotionTex;
            TS.exposureTexture = Slot.ExposureTex;
            TS.outputTexture = UpHdr;
            TS.inputContentWidth = kInW;
            TS.inputContentHeight = kInH;
            TS.preExposure = 1.0f;
            TS.jitterOffsetX = ((FrameIdx & 1) == 0) ? -0.25f : 0.25f;
            TS.jitterOffsetY = ((FrameIdx & 2) == 0) ? 0.25f : -0.25f;
            TS.motionVectorScaleX = 1.0f;
            TS.motionVectorScaleY = 1.0f;
            TS.depthReversed = YES;
            TS.reset = (FrameIdx == 0 || bCreatedFreshTS) ? YES : NO;
            // Never call DetachTemporalScalerBindings(TS) right after encodeToCommandBuffer:, because
            // MTLFXFrameInterpolator linked via FIDesc.scaler reads TS.reset and dilated motion vectors!
            [TS encodeToCommandBuffer:CmdBuf];

            if (FrameIdx == HdrProbeFrame && ReadbackHdrProbe)
            {
                id<MTLBlitCommandEncoder> HdrBlit = [CmdBuf blitCommandEncoder];
                [HdrBlit copyFromTexture:UpHdr
                             sourceSlice:0
                             sourceLevel:0
                            sourceOrigin:MTLOriginMake(0, 0, 0)
                              sourceSize:MTLSizeMake(kOutW, kOutH, 1)
                               toTexture:ReadbackHdrProbe
                        destinationSlice:0
                        destinationLevel:0
                       destinationOrigin:MTLOriginMake(0, 0, 0)];
                [HdrBlit endEncoding];
            }

            // Overwrite the SINGLE shared BackBufferMTL with pure UI-less 3D lava first (exact UE SceneRenderer hazard)!
            {
                id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
                [Enc setComputePipelineState:Tonemap3DPSO];
                [Enc setTexture:UpHdr atIndex:0];
                [Enc setTexture:SharedBBMTL atIndex:1];
                [Enc setBytes:&Params length:sizeof(Params) atIndex:0];
                [Enc dispatchThreadgroups:MTLSizeMake((kOutW + 15) / 16, (kOutH + 15) / 16, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [Enc endEncoding];
            }

            {
                id<MTLBlitCommandEncoder> Blit3D = [CmdBuf blitCommandEncoder];
                [Blit3D copyFromTexture:SharedBBMTL
                            sourceSlice:0
                            sourceLevel:0
                           sourceOrigin:MTLOriginMake(0, 0, 0)
                             sourceSize:MTLSizeMake(kOutW, kOutH, 1)
                              toTexture:DstScene3D
                       destinationSlice:0
                       destinationLevel:0
                      destinationOrigin:MTLOriginMake(0, 0, 0)];
                [Blit3D endEncoding];
            }

            const uint64 FakeFrameCounter = 100000ull + uint64(FrameIdx);
            Slot.RenderFrame = FakeFrameCounter;
            Slot.bTemporalResetThisFrame = (FrameIdx == 0);
            GMetalFX.PreparedRenderFrame = FakeFrameCounter;
            GMetalFX.LastPreparedSlot = SlotIdx;
            GMetalFX.ValidScene3DCount = FMath::Min(GMetalFX.ValidScene3DCount + 1u, 2u);
            GMetalFX.PendingFrameCounter = FakeFrameCounter;
            GMetalFX.PendingOutMinX = 0;
            GMetalFX.PendingOutMinY = 0;
            GMetalFX.PendingFOVDeg = 60.0f;
            GMetalFX.PendingAspect = float(kOutW) / float(kOutH);
            GMetalFX.PendingNear = 10.0f;
            GMetalFX.PendingFar = 100000.0f;
            GMetalFX.PendingDeltaTime = 1.0f / 60.0f;
            GMetalFX.PendingJitterX = ((FrameIdx & 1) == 0) ? -0.25f : 0.25f;
            GMetalFX.PendingJitterY = ((FrameIdx & 2) == 0) ? 0.25f : -0.25f;
            GMetalFX.PendingCameraCut = (FrameIdx == 0);
            GMetalFX.PendingPrepSlot = SlotIdx;
            GMetalFX.bPendingFrameForFI = true;

            GMetalFX.TemporalEncodedFrames.fetch_add(1, std::memory_order_relaxed);
            const uint64 Ticket = GMetalFX.RegisterInFlightTicket();
            [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer> Done) {
                if (Done.status == MTLCommandBufferStatusCompleted && Done.error == nil)
                {
                    GMetalFX.TemporalCompletedFrames.fetch_add(1, std::memory_order_relaxed);
                }
                else
                {
                    GpuErrPtr->fetch_add(1, std::memory_order_relaxed);
                }
                GMetalFX.CompleteInFlightTicket(Ticket);
            }];
            [CmdBuf commit];
        };

        auto EncodeOverlayBaseUI = [&](id<MTLCommandQueue> CmdQueue, id<MTLTexture> SharedBBMTL, int32 FrameIdx, bool bAlsoBlitBadges)
        {
            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
            id<MTLTexture> CurScene3D = GMetalFX.Scene3DTex[GMetalFX.CurScene3DSlot];
            if (!CurScene3D || !SharedBBMTL)
            {
                return;
            }
            FUiSelfTestParamsCPU Params{};
            Params.FrameIndex = uint32(FrameIdx);

            id<MTLCommandBuffer> CmdBuf = [CmdQueue commandBuffer];
            CmdBuf.label = @"DragonMetalFX.SelfTestDrawUIOverlay";
            {
                id<MTLComputeCommandEncoder> Enc = [CmdBuf computeCommandEncoder];
                [Enc setComputePipelineState:DrawUiPSO];
                [Enc setTexture:CurScene3D atIndex:0];
                [Enc setTexture:SharedBBMTL atIndex:1];
                [Enc setBytes:&Params length:sizeof(Params) atIndex:0];
                [Enc dispatchThreadgroups:MTLSizeMake((kOutW + 15) / 16, (kOutH + 15) / 16, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [Enc endEncoding];
            }
            if (bAlsoBlitBadges && BadgeSrcTex)
            {
                id<MTLBlitCommandEncoder> Blit = [CmdBuf blitCommandEncoder];
                [Blit copyFromTexture:BadgeSrcTex
                          sourceSlice:0
                          sourceLevel:0
                         sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(44, 52, 1)
                            toTexture:SharedBBMTL
                     destinationSlice:0
                     destinationLevel:0
                    destinationOrigin:MTLOriginMake(kOutW - 212, 22, 0)];
                [Blit copyFromTexture:BadgeSrcTex
                          sourceSlice:0
                          sourceLevel:0
                         sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(44, 64, 1)
                            toTexture:SharedBBMTL
                     destinationSlice:0
                     destinationLevel:0
                    destinationOrigin:MTLOriginMake(28, kOutH - 88, 0)];
                [Blit endEncoding];
            }
            [CmdBuf addCompletedHandler:^(id<MTLCommandBuffer> Done) {
                if (Done.status != MTLCommandBufferStatusCompleted || Done.error != nil)
                {
                    GpuErrPtr->fetch_add(1, std::memory_order_relaxed);
                }
            }];
            [CmdBuf commit];
        };

        auto EncodeFIAndAsyncReadback = [&](id<MTLCommandQueue> CmdQueue, id<MTLTexture> SharedBBMTL, int32 FrameIdx)
        {
            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
            GMetalFX.EncodeFrameInterpolatorPassOnQueue(
                CmdQueue,
                SharedBBMTL,
                /*bAllowDrawablePresent=*/ false,
                /*bForceOffscreenSlotCapture=*/ true);

            const int32 SlotUsed = FMath::Clamp(GMetalFX.CurInterpOutSlot, 0, FDragonMetalFXState::kPrepSlotCount - 1);
            id<MTLTexture> InterpTex = GMetalFX.InterpolatedOutRing[SlotUsed];
            id<MTLTexture> RealTex = GMetalFX.PacedRealFrameTex[SlotUsed];
            if (!InterpTex || !RealTex || !ReadbackInterp[FrameIdx] || !ReadbackReal[FrameIdx])
            {
                GpuErrPtr->fetch_add(1, std::memory_order_relaxed);
                return;
            }

            id<MTLCommandBuffer> RbCmd = [CmdQueue commandBuffer];
            RbCmd.label = @"DragonMetalFX.SelfTestAsyncReadback";
            id<MTLBlitCommandEncoder> Blit = [RbCmd blitCommandEncoder];
            [Blit copyFromTexture:InterpTex
                      sourceSlice:0
                      sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(kOutW, kOutH, 1)
                        toTexture:ReadbackInterp[FrameIdx]
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [Blit copyFromTexture:RealTex
                      sourceSlice:0
                      sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(kOutW, kOutH, 1)
                        toTexture:ReadbackReal[FrameIdx]
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [Blit endEncoding];
            [RbCmd addCompletedHandler:^(id<MTLCommandBuffer> Done) {
                if (Done.status != MTLCommandBufferStatusCompleted || Done.error != nil)
                {
                    GpuErrPtr->fetch_add(1, std::memory_order_relaxed);
                }
            }];
            // Commit WITHOUT waiting so FrameIdx+1 immediately overwrites SharedBBMTL with UI-less 3D!
            [RbCmd commit];
        };

        if (bUseLiveMetalRHI)
        {
            ENQUEUE_RENDER_COMMAND(DragonMetalFXRunRhiUiConsistency)(
                [&](FRHICommandListImmediate& RHICmdList)
                {
                    const FRHITextureCreateDesc SharedBBDesc =
                        FRHITextureCreateDesc::Create2D(TEXT("DragonMetalFX.SelfTestSharedBackBuffer"), kOutW, kOutH, PF_B8G8R8A8)
                        .SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV)
                        .SetInitialState(ERHIAccess::UAVCompute);
                    FTextureRHIRef SharedBackBufferRHI = RHICmdList.CreateTexture(SharedBBDesc);
                    if (!SharedBackBufferRHI.IsValid())
                    {
                        GpuErrPtr->fetch_add(1, std::memory_order_relaxed);
                        return;
                    }

                    for (int32 FrameIdx = 0; FrameIdx < TotalFrames; ++FrameIdx)
                    {
                        EnqueueOnMetalQueue(RHICmdList, TEXT("SelfTest::TemporalAndTonemap3D"),
                            [&, SharedBackBufferRHI, FrameIdx](MTL::CommandQueue* RawQueue)
                            {
                                id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                                id<MTLTexture> SharedBBMTL = DRAGON_OBJC_BRIDGE(id<MTLTexture>, SharedBackBufferRHI->GetNativeResource());
                                EncodeTemporalAnd3DCapture(CmdQueue, SharedBBMTL, FrameIdx);
                            });

                        EnqueueOnMetalQueue(RHICmdList, TEXT("SelfTest::SlateComputeBaseUI"),
                            [&, SharedBackBufferRHI, FrameIdx](MTL::CommandQueue* RawQueue)
                            {
                                id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                                id<MTLTexture> SharedBBMTL = DRAGON_OBJC_BRIDGE(id<MTLTexture>, SharedBackBufferRHI->GetNativeResource());
                                EncodeOverlayBaseUI(CmdQueue, SharedBBMTL, FrameIdx, /*bAlsoBlitBadges=*/ false);
                            });

                        // Genuine parallel RDG + native FMetalRHICommandContext RenderPass drawing UI badges onto SharedBackBufferRHI
                        // right before OnBackBufferReady! Any RHI out-of-order submission bug will drop these badges!
                        {
                            FRDGBuilder SlateGraph(
                                RHICmdList,
                                RDG_EVENT_NAME("DragonMetalFX::SelfTestParallelSlateRHI_%d", FrameIdx),
                                ERDGBuilderFlags::ParallelSetup | ERDGBuilderFlags::ParallelExecute);
                            FRDGTextureRef SharedBBRDG = RegisterExternalTexture(
                                SlateGraph, SharedBackBufferRHI, TEXT("DragonMetalFX.SelfTestSharedBackBufferRDG"));
                            AddClearRenderTargetPass(
                                SlateGraph,
                                SharedBBRDG,
                                FLinearColor(0.02f, 0.45f, 0.97f, 1.0f),
                                FIntRect(int32(kOutW) - 212, 22, int32(kOutW) - 168, 74));
                            AddClearRenderTargetPass(
                                SlateGraph,
                                SharedBBRDG,
                                FLinearColor(0.02f, 0.45f, 0.97f, 1.0f),
                                FIntRect(28, int32(kOutH) - 88, 72, int32(kOutH) - 24));
                            SlateGraph.Execute();
                        }

                        EnqueueOnMetalQueue(RHICmdList, TEXT("SelfTest::OnBackBufferReady"),
                            [&, SharedBackBufferRHI, FrameIdx](MTL::CommandQueue* RawQueue)
                            {
                                id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                                id<MTLTexture> SharedBBMTL = DRAGON_OBJC_BRIDGE(id<MTLTexture>, SharedBackBufferRHI->GetNativeResource());
                                EncodeFIAndAsyncReadback(CmdQueue, SharedBBMTL, FrameIdx);
                            });
                    }

                    EnqueueOnMetalQueue(RHICmdList, TEXT("SelfTest::FinalDrain"),
                        [&](MTL::CommandQueue* RawQueue)
                        {
                            id<MTLCommandQueue> CmdQueue = DRAGON_OBJC_BRIDGE(id<MTLCommandQueue>, RawQueue);
                            if (CmdQueue)
                            {
                                id<MTLCommandBuffer> Drain = [CmdQueue commandBuffer];
                                [Drain commit];
                                [Drain waitUntilCompleted];
                            }
                            FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
                            GMetalFX.DrainQueuesAndDestroyEffects(CmdQueue, /*bDestroyTemporalScaler=*/ false);
                        });
                });
            FlushRenderingCommands();
        }
        else
        {
            MTLTextureDescriptor* SharedBBTD = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:kSwapFmt width:kOutW height:kOutH mipmapped:NO];
            SharedBBTD.storageMode = MTLStorageModePrivate;
            SharedBBTD.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
            id<MTLTexture> SharedBBMTL = [ActiveDev newTextureWithDescriptor:SharedBBTD];

            for (int32 FrameIdx = 0; FrameIdx < TotalFrames; ++FrameIdx)
            {
                EncodeTemporalAnd3DCapture(StandaloneQueue, SharedBBMTL, FrameIdx);
                EncodeOverlayBaseUI(StandaloneQueue, SharedBBMTL, FrameIdx, /*bAlsoBlitBadges=*/ true);
                EncodeFIAndAsyncReadback(StandaloneQueue, SharedBBMTL, FrameIdx);
            }

            id<MTLCommandBuffer> Drain = [StandaloneQueue commandBuffer];
            [Drain commit];
            [Drain waitUntilCompleted];
            {
                FScopeLock EncodeLock(&GMetalFX.EncodeMutex);
                GMetalFX.DrainQueuesAndDestroyEffects(StandaloneQueue, /*bDestroyTemporalScaler=*/ false);
            }
            DRAGON_OBJC_RELEASE(SharedBBMTL);
        }

        // Quantify steady-state frame pairs (FrameIdx = SteadyStartFrame .. TotalFrames - 1)
        const int32 EvaluatedPairs = TotalFrames - SteadyStartFrame;
        int32 MissingUiInterpFrames = 0;
        int32 MissingUiRealFrames = 0;
        double MaxStaticUiLumaDiff8Bit = 0.0;
        double SumStaticUiLumaDiff8Bit = 0.0;
        double MaxSemiTransUiLumaDiff8Bit = 0.0;
        double MinObservedBadgeBlueMinusRed = 1.0e9;
        double MinObservedPanelBlueMinusRed = 1.0e9;
        double Sum3DMotionDiff8Bit = 0.0;

        TArray<uint8> InterpBytes;
        TArray<uint8> RealBytes;
        InterpBytes.SetNumUninitialized(kOutW * kOutH * 4);
        RealBytes.SetNumUninitialized(kOutW * kOutH * 4);

        auto MeasureRegionBlueMinusRedAndLuma = [](const uint8* Img, uint32 X0, uint32 Y0, uint32 X1, uint32 Y1, double& OutMeanBMinusR, double& OutMeanLuma)
        {
            double SumBMinusR = 0.0;
            double SumLuma = 0.0;
            uint64 Count = 0;
            for (uint32 Y = Y0; Y < Y1; ++Y)
            {
                const uint8* Row = Img + (size_t(Y) * kOutW * 4u);
                for (uint32 X = X0; X < X1; ++X)
                {
                    const double B = double(Row[X * 4u + 0u]);
                    const double G = double(Row[X * 4u + 1u]);
                    const double R = double(Row[X * 4u + 2u]);
                    SumBMinusR += (B - R);
                    SumLuma += (0.2126 * R + 0.7152 * G + 0.0722 * B);
                    ++Count;
                }
            }
            const double Inv = (Count > 0) ? (1.0 / double(Count)) : 0.0;
            OutMeanBMinusR = SumBMinusR * Inv;
            OutMeanLuma = SumLuma * Inv;
        };

        for (int32 F = SteadyStartFrame; F < TotalFrames; ++F)
        {
            [ReadbackInterp[F] getBytes:InterpBytes.GetData()
                            bytesPerRow:kOutW * 4
                             fromRegion:MTLRegionMake2D(0, 0, kOutW, kOutH)
                            mipmapLevel:0];
            [ReadbackReal[F] getBytes:RealBytes.GetData()
                          bytesPerRow:kOutW * 4
                           fromRegion:MTLRegionMake2D(0, 0, kOutW, kOutH)
                          mipmapLevel:0];

            double InterpBadgeTR_BR = 0.0, InterpBadgeTR_Luma = 0.0;
            double RealBadgeTR_BR = 0.0, RealBadgeTR_Luma = 0.0;
            MeasureRegionBlueMinusRedAndLuma(InterpBytes.GetData(), kOutW - 208, 26, kOutW - 172, 70, InterpBadgeTR_BR, InterpBadgeTR_Luma);
            MeasureRegionBlueMinusRedAndLuma(RealBytes.GetData(), kOutW - 208, 26, kOutW - 172, 70, RealBadgeTR_BR, RealBadgeTR_Luma);

            double InterpBannerTR_BR = 0.0, InterpBannerTR_Luma = 0.0;
            double RealBannerTR_BR = 0.0, RealBannerTR_Luma = 0.0;
            MeasureRegionBlueMinusRedAndLuma(InterpBytes.GetData(), kOutW - 212, 20, kOutW - 24, 76, InterpBannerTR_BR, InterpBannerTR_Luma);
            MeasureRegionBlueMinusRedAndLuma(RealBytes.GetData(), kOutW - 212, 20, kOutW - 24, 76, RealBannerTR_BR, RealBannerTR_Luma);

            double InterpBadgeBL_BR = 0.0, InterpBadgeBL_Luma = 0.0;
            double RealBadgeBL_BR = 0.0, RealBadgeBL_Luma = 0.0;
            MeasureRegionBlueMinusRedAndLuma(InterpBytes.GetData(), 32, kOutH - 84, 68, kOutH - 28, InterpBadgeBL_BR, InterpBadgeBL_Luma);
            MeasureRegionBlueMinusRedAndLuma(RealBytes.GetData(), 32, kOutH - 84, 68, kOutH - 28, RealBadgeBL_BR, RealBadgeBL_Luma);

            double InterpPanelBL_BR = 0.0, InterpPanelBL_Luma = 0.0;
            double RealPanelBL_BR = 0.0, RealPanelBL_Luma = 0.0;
            MeasureRegionBlueMinusRedAndLuma(InterpBytes.GetData(), 80, kOutH - 88, 212, kOutH - 24, InterpPanelBL_BR, InterpPanelBL_Luma);
            MeasureRegionBlueMinusRedAndLuma(RealBytes.GetData(), 80, kOutH - 88, 212, kOutH - 24, RealPanelBL_BR, RealPanelBL_Luma);

            MinObservedBadgeBlueMinusRed = FMath::Min(MinObservedBadgeBlueMinusRed,
                FMath::Min(FMath::Min(InterpBadgeTR_BR, RealBadgeTR_BR), FMath::Min(InterpBadgeBL_BR, RealBadgeBL_BR)));
            MinObservedPanelBlueMinusRed = FMath::Min(MinObservedPanelBlueMinusRed,
                FMath::Min(FMath::Min(InterpBannerTR_BR, RealBannerTR_BR), FMath::Min(InterpPanelBL_BR, RealPanelBL_BR)));

            if (InterpBadgeTR_BR < 80.0 || InterpBannerTR_BR < 40.0 || InterpBadgeBL_BR < 80.0 || InterpPanelBL_BR < 30.0)
            {
                ++MissingUiInterpFrames;
            }
            if (RealBadgeTR_BR < 80.0 || RealBannerTR_BR < 40.0 || RealBadgeBL_BR < 80.0 || RealPanelBL_BR < 30.0)
            {
                ++MissingUiRealFrames;
            }

            const double StaticDiff = FMath::Abs(InterpBannerTR_Luma - RealBannerTR_Luma);
            const double SemiTransDiff = FMath::Abs(InterpPanelBL_Luma - RealPanelBL_Luma);
            MaxStaticUiLumaDiff8Bit = FMath::Max(MaxStaticUiLumaDiff8Bit, StaticDiff);
            SumStaticUiLumaDiff8Bit += StaticDiff;
            MaxSemiTransUiLumaDiff8Bit = FMath::Max(MaxSemiTransUiLumaDiff8Bit, SemiTransDiff);

            // Verify 3D center strip actually moved between Interp[F] and Real[F] (optical-flow interpolation active).
            double BandMad = 0.0;
            uint64 BandCount = 0;
            for (uint32 Y = (kOutH / 2) - 24; Y < (kOutH / 2) + 24; ++Y)
            {
                const uint8* RInterp = InterpBytes.GetData() + (size_t(Y) * kOutW * 4u);
                const uint8* RReal = RealBytes.GetData() + (size_t(Y) * kOutW * 4u);
                for (uint32 X = 64; X < kOutW - 64; ++X)
                {
                    BandMad += FMath::Abs(double(RInterp[X * 4u + 2u]) - double(RReal[X * 4u + 2u]));
                    ++BandCount;
                }
            }
            if (BandCount > 0)
            {
                Sum3DMotionDiff8Bit += (BandMad / double(BandCount));
            }
        }

        // Chain D audit: verify _MFXTemporalScalingEffectBBR (0x10004) on moving HDR 6.2 emissive orb + translucent aura.
        int32 BbrNanInfCount = 0;
        int32 BbrNegativeHaloCount = 0;
        double BbrPeakHdr = 0.0;
        if (ReadbackHdrProbe)
        {
            TArray<FFloat16> HdrHalfs;
            HdrHalfs.SetNumUninitialized(kOutW * kOutH * 4);
            [ReadbackHdrProbe getBytes:HdrHalfs.GetData()
                           bytesPerRow:kOutW * 4 * sizeof(FFloat16)
                            fromRegion:MTLRegionMake2D(0, 0, kOutW, kOutH)
                           mipmapLevel:0];
            for (int32 Idx = 0; Idx < int32(kOutW * kOutH); ++Idx)
            {
                for (int32 C = 0; C < 3; ++C)
                {
                    const float V = HdrHalfs[Idx * 4 + C].GetFloat();
                    if (!FMath::IsFinite(V))
                    {
                        ++BbrNanInfCount;
                    }
                    else
                    {
                        if (V < -0.001f)
                        {
                            ++BbrNegativeHaloCount;
                        }
                        if (double(V) > BbrPeakHdr)
                        {
                            BbrPeakHdr = double(V);
                        }
                    }
                }
            }
        }

        for (int32 Idx = 0; Idx < TotalFrames; ++Idx)
        {
            DRAGON_OBJC_RELEASE(ReadbackInterp[Idx]);
            DRAGON_OBJC_RELEASE(ReadbackReal[Idx]);
        }
        for (int32 S = 0; S < 3; ++S)
        {
            DRAGON_OBJC_RELEASE(InHdrRing[S]);
            DRAGON_OBJC_RELEASE(UpscaledHdrRing[S]);
        }
        DRAGON_OBJC_RELEASE(ReadbackHdrProbe);
        DRAGON_OBJC_RELEASE(BadgeSrcTex);
        DRAGON_OBJC_RELEASE(Synth3DPSO);
        DRAGON_OBJC_RELEASE(Tonemap3DPSO);
        DRAGON_OBJC_RELEASE(DrawUiPSO);
        DRAGON_OBJC_RELEASE(StandaloneQueue);
        DRAGON_OBJC_RELEASE(CreatedDev);

        FDragonMetalFX::ApplySettings(bSavedTemporal, bSavedFI);

        const double MeanStaticUiLumaDiff8Bit = (EvaluatedPairs > 0)
            ? (SumStaticUiLumaDiff8Bit / double(EvaluatedPairs))
            : 0.0;
        const double Mean3DMotionDiff8Bit = (EvaluatedPairs > 0)
            ? (Sum3DMotionDiff8Bit / double(EvaluatedPairs))
            : 0.0;

        FString DevName, ScalerClsName, LastErr;
        GMetalFX.GetDiagStringsThreadSafe(DevName, ScalerClsName, LastErr);

        const bool bPassed = (EvaluatedPairs >= 30) &&
                             (MissingUiInterpFrames == 0) &&
                             (MissingUiRealFrames == 0) &&
                             (MaxStaticUiLumaDiff8Bit < 1.0) &&
                             (MaxSemiTransUiLumaDiff8Bit < 1.5) &&
                             (Mean3DMotionDiff8Bit > 1.0) &&
                             (BbrNanInfCount == 0) &&
                             (BbrNegativeHaloCount == 0) &&
                             (BbrPeakHdr > 3.0) &&
                             (ScalerClsName == TEXT("_MFXTemporalScalingEffectBBR")) &&
                             !GMetalFX.bActiveScalerUseANE.load() &&
                             !GMetalFX.bActiveScalerHasAsyncQueue.load() &&
                             (SelfTestGpuErrors.load() == 0);

        Report->SetBoolField(TEXT("passed"), bPassed);
        Report->SetStringField(TEXT("temporal_scaler_class"), ScalerClsName);
        Report->SetBoolField(TEXT("temporal_scaler_use_ane"), GMetalFX.bActiveScalerUseANE.load());
        Report->SetBoolField(TEXT("temporal_scaler_has_async_queue"), GMetalFX.bActiveScalerHasAsyncQueue.load());
        Report->SetNumberField(TEXT("evaluated_pairs"), double(EvaluatedPairs));
        Report->SetNumberField(TEXT("missing_ui_interp_frames"), double(MissingUiInterpFrames));
        Report->SetNumberField(TEXT("missing_ui_real_frames"), double(MissingUiRealFrames));
        Report->SetNumberField(TEXT("max_static_ui_luma_diff_8bit"), MaxStaticUiLumaDiff8Bit);
        Report->SetNumberField(TEXT("mean_static_ui_luma_diff_8bit"), MeanStaticUiLumaDiff8Bit);
        Report->SetNumberField(TEXT("max_semitransparent_ui_luma_diff_8bit"), MaxSemiTransUiLumaDiff8Bit);
        Report->SetNumberField(TEXT("min_badge_blue_minus_red_8bit"), MinObservedBadgeBlueMinusRed);
        Report->SetNumberField(TEXT("min_panel_blue_minus_red_8bit"), MinObservedPanelBlueMinusRed);
        Report->SetNumberField(TEXT("mean_3d_motion_diff_8bit"), Mean3DMotionDiff8Bit);
        Report->SetNumberField(TEXT("bbr_emissive_nan_inf_count"), double(BbrNanInfCount));
        Report->SetNumberField(TEXT("bbr_emissive_negative_halo_count"), double(BbrNegativeHaloCount));
        Report->SetNumberField(TEXT("bbr_emissive_peak_hdr"), BbrPeakHdr);
        Report->SetNumberField(TEXT("gpu_errors"), double(SelfTestGpuErrors.load()));
    }
    return Report;
}

TSharedRef<FJsonObject> Diagnostics()
{
    auto O = MakeShared<FJsonObject>();
    FString DevName, ScalerClsName, LastErr;
    GMetalFX.GetDiagStringsThreadSafe(DevName, ScalerClsName, LastErr);

    O->SetStringField(TEXT("device"), DevName);
    O->SetStringField(TEXT("execution_backend"), IsPureMetalGpuBackendActive() ? TEXT("gpu") : TEXT("system_default"));
    O->SetStringField(TEXT("temporal_scaler_class"), ScalerClsName);
    O->SetBoolField(TEXT("temporal_scaler_backend_inspected"), GMetalFX.bScalerBackendInspected.load());
    O->SetBoolField(TEXT("temporal_scaler_use_ane"), GMetalFX.bActiveScalerUseANE.load());
    O->SetBoolField(TEXT("temporal_scaler_has_async_queue"), GMetalFX.bActiveScalerHasAsyncQueue.load());
    O->SetBoolField(TEXT("temporal_scaler_sync_init"), GMetalFX.bActiveScalerSyncInit.load());
    O->SetNumberField(TEXT("persistent_scaler_pool_size"), double(GMetalFX.PersistentScalerPoolSize.load()));
    O->SetBoolField(TEXT("temporal_supported"), GMetalFX.bTemporalSupported.load());
    O->SetBoolField(TEXT("temporal_enabled"), GMetalFX.bTemporalEnabled.load());
    O->SetNumberField(TEXT("temporal_encoded_frames"), double(GMetalFX.TemporalEncodedFrames.load()));
    O->SetNumberField(TEXT("temporal_completed_frames"), double(GMetalFX.TemporalCompletedFrames.load()));
    O->SetNumberField(TEXT("temporal_gpu_errors"), double(GMetalFX.TemporalGpuErrors.load()));
    O->SetNumberField(TEXT("temporal_fallbacks"), double(GMetalFX.TemporalFallbacks.load()));
    O->SetBoolField(TEXT("frame_interpolator_supported"), GMetalFX.bFrameInterpSupported.load());
    O->SetBoolField(TEXT("frame_interpolator_enabled"), GMetalFX.bFrameInterpEnabled.load());
    O->SetNumberField(TEXT("frame_interpolator_encoded_frames"), double(GMetalFX.FrameInterpEncodedFrames.load()));
    O->SetNumberField(TEXT("frame_interpolator_completed_frames"), double(GMetalFX.FrameInterpCompletedFrames.load()));
    O->SetNumberField(TEXT("frame_interpolator_presented_drawables"), double(GMetalFX.Pacer.SubmittedInterpolatedDrawables.load()));
    O->SetNumberField(TEXT("frame_interpolator_paced_real_drawables"), double(GMetalFX.Pacer.CompletedRealDrawables.load()));
    O->SetNumberField(TEXT("frame_interpolator_paired_enqueued"), double(GMetalFX.Pacer.PairedEnqueued.load()));
    O->SetNumberField(TEXT("frame_interpolator_paired_completed"), double(GMetalFX.Pacer.PairedCompleted.load()));
    O->SetNumberField(TEXT("frame_interpolator_slots_in_flight"), double(GMetalFX.Pacer.SlotsInFlight.load()));
    O->SetNumberField(TEXT("frame_interpolator_epoch_aborts"), double(GMetalFX.Pacer.EpochAborts.load()));
    O->SetNumberField(TEXT("frame_interpolator_backpressure_drops"), double(GMetalFX.Pacer.BackpressureDrops.load()));
    {
        FScopeLock DispLock(&GMetalFX.DisplayedMutex);
        O->SetNumberField(TEXT("displayed_intermediate_frames"), double(GMetalFX.DisplayedIntermediateFrames));
        O->SetNumberField(TEXT("displayed_real_frames"), double(GMetalFX.DisplayedRealFrames));
        TArray<TSharedPtr<FJsonValue>> Times;
        for (double Time : GMetalFX.DisplayedTimes) Times.Add(MakeShared<FJsonValueNumber>(Time));
        O->SetArrayField(TEXT("displayed_times_seconds"), Times);
    }
    O->SetNumberField(TEXT("frame_interpolator_present_cmds_in_flight"),
                      double(GMetalFX.Pacer.PresentCmdsInFlight.load() + GMetalFX.CutPresentCmdsInFlight.load()));
    O->SetNumberField(TEXT("frame_interpolator_gpu_errors"), double(GMetalFX.FrameInterpGpuErrors.load()));
    O->SetNumberField(TEXT("frame_interpolator_fallbacks"), double(GMetalFX.FrameInterpFallbacks.load()));
    O->SetNumberField(TEXT("in_flight_cmd_buffers"), double(GMetalFX.InFlightCmdBuffers.load()));
    O->SetNumberField(TEXT("deferred_retired_objects_total"), double(GMetalFX.DeferredRetiredTotal.load()));
    O->SetNumberField(TEXT("deferred_retired_objects_pending"), double(GMetalFX.DeferredRetiredPending.load()));
    O->SetNumberField(TEXT("validation_rejections"), double(GMetalFX.ValidationRejections.load()));
    O->SetNumberField(TEXT("objc_exceptions_caught"), double(GMetalFX.CaughtObjCExceptions.load()));
    O->SetStringField(TEXT("last_error"), LastErr);
    O->SetNumberField(TEXT("last_input_width"), double(GMetalFX.LastInputW.load()));
    O->SetNumberField(TEXT("last_input_height"), double(GMetalFX.LastInputH.load()));
    O->SetNumberField(TEXT("last_output_width"), double(GMetalFX.LastOutputW.load()));
    O->SetNumberField(TEXT("last_output_height"), double(GMetalFX.LastOutputH.load()));
    O->SetNumberField(TEXT("sharpness"), double(FMath::Clamp(CVarDragonMetalFXSharpness.GetValueOnAnyThread(), 0.0f, 1.0f)));
    O->SetNumberField(TEXT("jitter_sign"), double(CVarDragonMetalFXJitterSign.GetValueOnAnyThread()));
    O->SetBoolField(TEXT("auto_exposure"), CVarDragonMetalFXAutoExposure.GetValueOnAnyThread() != 0);
    static IConsoleVariable* SecSP = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SecondaryScreenPercentage.GameViewport"));
    if (!SecSP)
    {
        SecSP = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SecondaryScreenPercentage.GameViewport"));
    }
    if (SecSP)
    {
        O->SetNumberField(TEXT("secondary_screen_percentage"), double(SecSP->GetFloat()));
    }
    return O;
}

} // namespace FDragonMetalFX

#else // !PLATFORM_MAC

namespace FDragonMetalFX
{
void Initialize() {}
void Shutdown() {}
void ApplySettings(bool, bool) {}
void RequestHistoryReset() {}
bool IsTemporalSupported() { return false; }
bool IsTemporalEnabled() { return false; }
bool IsFrameInterpolatorSupported() { return false; }
bool IsFrameInterpolatorEnabled() { return false; }
FScaleValidationResult ValidateScalePair(uint32, uint32, uint32, uint32, float, float)
{
    FScaleValidationResult Out{};
    Out.Reason = TEXT("unsupported_platform");
    return Out;
}
TSharedRef<FJsonObject> RunStressSelfTest(int32)
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("passed"), false);
    O->SetStringField(TEXT("error"), TEXT("unsupported_platform"));
    return O;
}
TSharedRef<FJsonObject> RunHeavyLoadPacingSelfTest(int32, double)
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("passed"), false);
    O->SetStringField(TEXT("error"), TEXT("unsupported_platform"));
    return O;
}
TSharedRef<FJsonObject> RunRhiUiConsistencySelfTest(int32)
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("passed"), false);
    O->SetStringField(TEXT("error"), TEXT("unsupported_platform"));
    return O;
}
TSharedRef<FJsonObject> Diagnostics()
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("temporal_supported"), false);
    O->SetBoolField(TEXT("temporal_enabled"), false);
    O->SetBoolField(TEXT("temporal_scaler_sync_init"), false);
    O->SetNumberField(TEXT("persistent_scaler_pool_size"), 0.0);
    O->SetBoolField(TEXT("frame_interpolator_supported"), false);
    O->SetBoolField(TEXT("frame_interpolator_enabled"), false);
    return O;
}
} // namespace FDragonMetalFX

#endif // PLATFORM_MAC
