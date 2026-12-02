#include "Fd2DosCapture.h"

#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Rendering/SlateRenderer.h"
#include "RHI.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace
{
TSharedRef<FJsonObject> Point(double X, double Y)
{
    auto Object = MakeShared<FJsonObject>();
    Object->SetNumberField(TEXT("x"), X);
    Object->SetNumberField(TEXT("y"), Y);
    return Object;
}

bool Fail(FFd2DosCaptureResult& Result, const FString& Error)
{
    Result.Error = Error;
    Result.Succeeded = false;
    return false;
}

bool SaveReadback(const FString& Path, FIntPoint Size, TArray<FColor>& Pixels,
                  FFd2DosCaptureResult& Result)
{
    Result.Evidence->SetObjectField(TEXT("output_size"), Point(Size.X, Size.Y));
    Result.Evidence->SetNumberField(TEXT("readback_pixels"), Pixels.Num());
    if (Size.X <= 0 || Size.Y <= 0 || static_cast<int64>(Size.X) * Size.Y != Pixels.Num())
        return Fail(Result, TEXT("RHI screenshot pixel count does not match its dimensions"));
    // The engine's regular screenshot path makes the same alpha correction.
    // RGB values are the RHI readback; no DOS framebuffer is consulted here.
    for (FColor& Pixel : Pixels) Pixel.A = 255;
    if (IFileManager::Get().FileExists(*Path))
        return Fail(Result, TEXT("Capture destination appeared before the readback was saved"));
    if (!FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)))
        return Fail(Result, TEXT("RHI readback succeeded but PNG encoding or file writing failed"));
    const int64 Bytes = IFileManager::Get().FileSize(*Path);
    Result.Evidence->SetNumberField(TEXT("file_bytes"), static_cast<double>(Bytes));
    if (Bytes <= 0) return Fail(Result, TEXT("PNG writer returned without a nonempty file"));
    Result.Succeeded = true;
    Result.Error.Empty();
    return true;
}
}

TSharedRef<FJsonObject> FFd2DosCaptureResult::ToJson() const
{
    auto Object = MakeShared<FJsonObject>();
    Object->SetBoolField(TEXT("succeeded"), Succeeded);
    Object->SetStringField(TEXT("backend"), Backend);
    Object->SetStringField(TEXT("error"), Error);
    Object->SetObjectField(TEXT("evidence"), Evidence);
    return Object;
}

bool FFd2DosCapture::Capture(UGameViewportClient& Client,
                            const TSharedRef<SWidget>& LiveGameWidget,
                            const FString& Path, FFd2DosCaptureResult& Result)
{
    Result = FFd2DosCaptureResult();
    if (!IsInGameThread()) return Fail(Result, TEXT("Slate capture requires the game thread"));
    if (GUsingNullRHI || !FApp::CanEverRender() || !FSlateApplication::IsInitialized() || !Client.Viewport)
        return Fail(Result, TEXT("No live Slate/RHI game viewport"));
    if (FPaths::IsRelative(Path) || FPaths::GetExtension(Path).ToLower() != TEXT("png"))
        return Fail(Result, TEXT("Capture requires an absolute PNG path"));
    if (IFileManager::Get().FileExists(*Path))
        return Fail(Result, TEXT("Capture destination already exists"));
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true))
        return Fail(Result, TEXT("Cannot create capture directory"));
    if (FScreenshotRequest::IsScreenshotRequested())
        return Fail(Result, TEXT("An unrelated engine screenshot is pending"));

    FSlateApplication& Slate = FSlateApplication::Get();
    const TSharedPtr<SViewport> ViewportWidget = Client.GetGameViewportWidget();
    const TSharedRef<SWidget> WindowCaptureWidget = ViewportWidget.IsValid()
        ? StaticCastSharedRef<SWidget>(ViewportWidget.ToSharedRef()) : LiveGameWidget;
    const TSharedPtr<SWindow> Window = Slate.FindWidgetWindow(WindowCaptureWidget);
    const FIntPoint ViewportSize = Client.Viewport->GetSizeXY();
    Result.Evidence->SetObjectField(TEXT("viewport_size"), Point(ViewportSize.X, ViewportSize.Y));
    Result.Evidence->SetBoolField(TEXT("has_window"), Window.IsValid());
    Result.Evidence->SetBoolField(TEXT("has_native_window"), Window.IsValid() && Window->GetNativeWindow().IsValid());
    Result.Evidence->SetBoolField(TEXT("window_visible"), Window.IsValid() && Window->IsVisible());
    Result.Evidence->SetBoolField(TEXT("window_minimized"), Window.IsValid() && Window->IsWindowMinimized());
    Result.Evidence->SetBoolField(TEXT("game_viewport_screenshot_delegate_bound"), Client.OnScreenshotCaptured().IsBound());
    Result.Evidence->SetBoolField(TEXT("slate_offscreen_mode"), Slate.IsRenderingOffScreen());
    Result.Evidence->SetBoolField(TEXT("hdr_viewport"), Client.Viewport->GetSceneHDREnabled());
    Result.Evidence->SetStringField(TEXT("live_widget_type"), LiveGameWidget->GetTypeAsString());

    FWidgetPath WidgetPath;
    const bool HasPath = Slate.GeneratePathToWidgetUnchecked(WindowCaptureWidget, WidgetPath);
    const TSharedPtr<SWindow> Modal = Slate.GetActiveModalWindow();
    const bool ModalAllowsWindow = !Modal.IsValid() || Modal == Window;
    Result.Evidence->SetBoolField(TEXT("window_widget_path_valid"), HasPath);
    Result.Evidence->SetBoolField(TEXT("modal_allows_target_window"), ModalAllowsWindow);
    const bool WindowCanDraw = Window.IsValid() && HasPath && ModalAllowsWindow
        && (Slate.IsRenderingOffScreen() || (Window->IsVisible() && !Window->IsWindowMinimized()));

    // Make the game's texture upload visible to both capture paths. This never
    // changes OS focus, window visibility, editor selection, or game input.
    FlushRenderingCommands();
    Result.Evidence->SetBoolField(TEXT("window_capture_attempted"), WindowCanDraw);
    if (WindowCanDraw)
    {
        // UE5.8 Slate can leave its screenshot pointer armed if a window gets
        // skipped during DrawWindows. Keep that destination alive beyond this
        // call, rather than leaving a pointer to a destroyed stack array.
        static TArray<FColor> WindowPixels;
        WindowPixels.Reset();
        FIntVector WindowSize = FIntVector::ZeroValue;
        const bool Captured = Slate.TakeScreenshot(WindowCaptureWidget, WindowPixels, WindowSize);
        // UE5.8 has no named cancellation method. Its public preparation API
        // stores FindRef(nullptr) as the target, which cannot match a real
        // FSlateViewportInfo. Drain previous render work before clearing it.
        FlushRenderingCommands();
        Slate.GetRenderer()->PrepareToTakeScreenshot(FIntRect(), &WindowPixels, nullptr);
        Result.Evidence->SetBoolField(TEXT("slate_screenshot_target_cleared"), true);
        Result.Evidence->SetBoolField(TEXT("window_capture_succeeded"), Captured);
        Result.Evidence->SetObjectField(TEXT("window_capture_size"), Point(WindowSize.X, WindowSize.Y));
        Result.Evidence->SetNumberField(TEXT("window_readback_pixels"), WindowPixels.Num());
        if (Captured && WindowPixels.Num() == static_cast<int64>(WindowSize.X) * WindowSize.Y)
        {
            Result.Backend = TEXT("slate_window_rhi");
            Result.Evidence->SetStringField(TEXT("geometry_source"), TEXT("existing game viewport widget path in its native Slate window"));
            return SaveReadback(Path, {WindowSize.X, WindowSize.Y}, WindowPixels, Result);
        }
    }

    // This is a new GPU render of the same live widget, using its measured
    // layout or its existing viewport RHI size for first layout. It is not a
    // window backbuffer and never reads Canvas.Bytes.
    const FGeometry& Geometry = LiveGameWidget->GetCachedGeometry();
    FVector2f LocalSize = Geometry.GetLocalSize();
    FVector2f DrawSize = Geometry.GetDrawSize();
    float Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
    Result.Evidence->SetObjectField(TEXT("cached_widget_local_size"),Point(LocalSize.X,LocalSize.Y));
    Result.Evidence->SetObjectField(TEXT("cached_widget_draw_size"),Point(DrawSize.X,DrawSize.Y));
    Result.Evidence->SetNumberField(TEXT("cached_widget_layout_scale"),Scale);
    const bool HasCachedGeometry=FMath::IsFinite(Scale) && Scale>0 && FMath::IsFinite(DrawSize.X) &&
        FMath::IsFinite(DrawSize.Y) && LocalSize.X>0 && LocalSize.Y>0 && DrawSize.X>=1 && DrawSize.Y>=1;
    Result.Evidence->SetBoolField(TEXT("cached_widget_geometry_available"),HasCachedGeometry);
    bool FirstOffscreenLayout=false;
    if(!HasCachedGeometry && LocalSize.X==0 && LocalSize.Y==0 && DrawSize.X==0 && DrawSize.Y==0)
    {
        // A fresh PIE inside a minimized editor has not arranged this widget.
        // Its existing game viewport still owns a real RHI target. Arrange the
        // same widget at that target's pixel dimensions; never restore/focus the
        // native window or report this new Slate render as a window backbuffer.
        const FTextureRHIRef& ExistingTarget=Client.Viewport->GetRenderTargetTexture();
        const FIntPoint TargetSize=ExistingTarget.IsValid()?ExistingTarget->GetSizeXY():FIntPoint::ZeroValue;
        Result.Evidence->SetObjectField(TEXT("existing_rhi_target_size"),Point(TargetSize.X,TargetSize.Y));
        if(TargetSize.X>0 && TargetSize.Y>0 && TargetSize==ViewportSize)
        {
            LocalSize=DrawSize=FVector2f(TargetSize.X,TargetSize.Y);Scale=1.f;FirstOffscreenLayout=true;
        }
    }
    Result.Evidence->SetBoolField(TEXT("first_offscreen_layout"),FirstOffscreenLayout);
    Result.Evidence->SetObjectField(TEXT("live_widget_local_size"), Point(LocalSize.X, LocalSize.Y));
    Result.Evidence->SetObjectField(TEXT("live_widget_draw_size"), Point(DrawSize.X, DrawSize.Y));
    Result.Evidence->SetNumberField(TEXT("live_widget_layout_scale"), Scale);
    Result.Evidence->SetStringField(TEXT("geometry_source"),FirstOffscreenLayout
        ?TEXT("current game viewport RHI target pixel size; first offscreen widget layout")
        :TEXT("existing live game widget cached Slate geometry"));
    Result.Backend = TEXT("slate_widget_rhi_offscreen");
    Result.Evidence->SetBoolField(TEXT("presented_window_backbuffer"), false);
    if (!FMath::IsFinite(Scale) || Scale <= 0 || !FMath::IsFinite(DrawSize.X) || !FMath::IsFinite(DrawSize.Y)
        || LocalSize.X <= 0 || LocalSize.Y <= 0 || DrawSize.X < 1 || DrawSize.Y < 1)
        return Fail(Result, TEXT("Live widget has no usable Slate geometry; no replacement size was invented"));
    if (!FMath::IsNearlyEqual(LocalSize.X * Scale, DrawSize.X, 0.05f)
        || !FMath::IsNearlyEqual(LocalSize.Y * Scale, DrawSize.Y, 0.05f))
        return Fail(Result, TEXT("Live widget has a render transform that the offscreen capture does not reproduce"));
    const FIntPoint Size(FMath::RoundToInt(DrawSize.X), FMath::RoundToInt(DrawSize.Y));
    if (Size.X > 16384 || Size.Y > 16384 || static_cast<int64>(Size.X) * Size.Y > 67108864)
        return Fail(Result, TEXT("Live widget exceeds the bounded RHI readback size"));

    FWidgetRenderer Renderer(true, true);
    TStrongObjectPtr<UTextureRenderTarget2D> Target(
        FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Nearest, true));
    if (!Target.IsValid() || !Target->GameThread_GetRenderTargetResource())
        return Fail(Result, TEXT("Cannot allocate the offscreen Slate RHI render target"));
    Result.Evidence->SetBoolField(TEXT("offscreen_render_attempted"), true);
    Result.Evidence->SetStringField(TEXT("offscreen_api"), TEXT("FWidgetRenderer::DrawWidget -> Slate3DRenderer -> FRenderTarget::ReadPixels"));
    Renderer.DrawWidget(Target.Get(), LiveGameWidget, Scale, FVector2D(Size), 0.f, false);
    // ReadPixels enqueues RHICmdList.ReadSurfaceData and flushes the render
    // thread, so the target and widget renderer remain alive through readback.
    TArray<FColor> Pixels;
    FReadSurfaceDataFlags Flags(RCM_UNorm);
    Flags.SetLinearToGamma(false); // Slate already applied its display gamma.
    const bool Read = Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, Flags);
    Result.Evidence->SetBoolField(TEXT("offscreen_readback_succeeded"), Read);
    Result.Evidence->SetBoolField(TEXT("readback_linear_to_gamma"), false);
    if (!Read) return Fail(Result, TEXT("Offscreen Slate RHI render produced no GPU readback"));
    return SaveReadback(Path, Size, Pixels, Result);
}
