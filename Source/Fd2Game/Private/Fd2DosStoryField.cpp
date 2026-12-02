#include "Fd2DosStory.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"

bool FFd2DosStory::BindSourceFieldBacking(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,FString& Error) const
{
    uint32 Pointer=0,Actual=0;
    if(!FFd2DosSourceRaster::FieldBackingAddress(Machine,Actual,Error))return false;
    if(Source.ReadGlobal(0x3a49,4,Pointer).ok && Pointer!=Actual)
    {Error=TEXT("Saved original3A49 does not identify the shared field allocation");return false;}
    if(!FFd2DosSourceRaster::EnsureFieldBacking(Machine,Error))return false;
    const auto Bound=Source.BindGlobal(0x3a49,4,Actual);
    if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
    return true;
}

void FFd2DosStory::SetSourceFieldSurface(FFd2DosAssets& Assets,
    TFunction<void(FFd2IndexedCanvas&)> Read,
    TFunction<bool(FFd2IndexedCanvas&,EFd2FieldEffectDrawPart,double,int32,bool,FString&)> Draw,
    TFunction<void(const FFd2IndexedCanvas&,int32)> Copy)
{
    RasterAssets=&Assets;SourceFieldRead=MoveTemp(Read);SourceFieldDraw=MoveTemp(Draw);SourceFieldCopy=MoveTemp(Copy);
}

bool FFd2DosStory::ImportSourceFieldViewport(FFd2IndexedCanvas& Frame,int32 Rows,FString& Error,bool RequireComplete)
{
    if(!CampaignBound || EndingRasterActive)return true;
    return FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,Rows,RequireComplete,Error);
}

bool FFd2DosStory::ExportSourceFieldViewport(const FFd2IndexedCanvas& Frame,int32 Rows,FString& Error)
{
    if(!CampaignBound || EndingRasterActive)return true;
    return FFd2DosSourceRaster::ExportFieldViewport(Vm,Frame,Rows,Error);
}

bool FFd2DosStory::ImportSourceFieldSurface(FFd2IndexedCanvas& Frame,int32 PixelOffset,FString& Error)
{return FFd2DosSourceRaster::ImportFieldSurface(Vm,Frame,PixelOffset,Error);}

bool FFd2DosStory::ExportSourceFieldSurface(const FFd2IndexedCanvas& Frame,FString& Error)
{return FFd2DosSourceRaster::ExportFieldSurface(Vm,Frame,Error);}

bool FFd2DosStory::ReadSourceFieldViewport(FFd2IndexedCanvas& Frame,int32 PixelOffset,int32 Rows,FString& Error,bool RequireComplete)
{return FFd2DosSourceRaster::ReadFieldViewport(Vm,Frame,PixelOffset,Rows,RequireComplete,Error);}

bool FFd2DosStory::RefreshSourceFieldSurface(int32 Rows,bool CyclePalette,FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy)
    {Error=TEXT("Original field surface callbacks are unavailable");return false;}
    // Source VM can write camera/unit bytes and call F3F4 in the same Run.
    // Refresh before drawing, retaining any owned per-pixel motion offsets.
    PullSourcePresentation();
    if(View.Faulted){Error=View.Error;return false;}
    SourceFieldRead(Frame);
    AdvanceIconClock(); // actual100C5, including replacement of old VGA overlays
    if(View.Faulted){Error=View.Error;return false;}
    if(!ImportSourceFieldSurface(Frame,0,Error))return false;
    const bool Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::Full,SourceExecutionSeconds,Rows,CyclePalette,Error) &&
        ExportSourceFieldSurface(Frame,Error);
    Frame.EndSourceSurface();
    if(!Drawn || !ReadSourceFieldViewport(Frame,0,Rows,Error,SourceDrama.Active()))return false;
    PullSourcePresentation();
    SourceFieldCopy(Frame,10);++SourceFieldCopies;
    return true;
}

bool FFd2DosStory::PrepareSourceShakeSurface(FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy)
    {Error=TEXT("Original22295 field surface callbacks are unavailable");return false;}
    PullSourcePresentation();
    if(View.Faulted){Error=View.Error;return false;}
    SourceFieldRead(Frame);
    //222C5 draws13x9 terrain before222CF callsF3F4. The extra row therefore
    //retains the OLD animation phase and receives no cursor, units, or HUD.
    if(!ImportSourceFieldSurface(Frame,0,Error))return false;
    const bool Prepared=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::TerrainOnly,SourceExecutionSeconds,193,false,Error) &&
        ExportSourceFieldSurface(Frame,Error);
    Frame.EndSourceSurface();
    if(!Prepared || !RefreshSourceFieldSurface(192,true,Frame,Error))return false;
    // Full copies only192 rows; restore row193 from the shared source buffer,
    // even if the viewport copy cleared its corresponding Canvas border row.
    return FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,193,true,Error);
}

bool FFd2DosStory::RunSourceRipple(int32 Slot,int32 Radius,int32 Step,FString& Error)
{
    if(!RasterAssets || !SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy)
    {Error=TEXT("Source1EFE2 needs its real field surface and resource consumers");return false;}
    PullSourcePresentation();
    if(View.Faulted){Error=View.Error;return false;}
    const auto* Unit=Core?Core->FindUnit(fd2::RuntimeSlot(Slot)):nullptr;
    if(!Unit || View.CameraPixelOffset!=FVector2D::ZeroVector)
    {Error=TEXT("Source1EFE2 actor or whole-cell camera is unavailable");return false;}
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);
    FFd2SourceRippleHost Host;
    Host.DrawField=[this](FFd2IndexedCanvas& Target,EFd2FieldEffectDrawPart Part,FString& Why)
    {
        PullSourcePresentation();
        if(View.Faulted){Why=View.Error;return false;}
        if(Part==EFd2FieldEffectDrawPart::Full)AdvanceIconClock();
        if(View.Faulted){Why=View.Error;return false;}
        if(!SourceFieldDraw(Target,Part,SourceExecutionSeconds,192,true,Why))return false;
        PullSourcePresentation();
        // The raster owner validates its actual known-mask before each of
        // the ten copies and the final F3F4 copy. This callback only draws.
        return true;
    };
    Host.CopyViewport=[this](const FFd2IndexedCanvas& Target,int32 Index)
    {SourceFieldCopy(Target,Index);++SourceFieldCopies;};
    if(!FFd2DosFieldEffects::SourceRipple(Vm,*RasterAssets,FIntPoint(Unit->cell.x,Unit->cell.y),View.CameraCell,
                                       Radius,Step,Frame,Host,Error))return false;
    PullSourcePresentation();RefreshActorsFromCore();++View.Revision;
    return true;
}
