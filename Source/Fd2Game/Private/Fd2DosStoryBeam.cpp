#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include <span>

namespace
{
bool ReadBeamTemporary(const fd2::ScriptVm& Vm,uint32 Address,fd2::SourceHeapRegion& Out,FString& Error)
{
    if(fd2::SourceHeapVm::Present(Vm))
    {
        const auto Read=fd2::SourceHeapVm::Snapshot(Vm,Address,FFd2DosSourceRaster::FieldBackingLength,Out);
        if(!Read.ok)Error=UTF8_TO_TCHAR(Read.message.c_str());return Read.ok;
    }
    // Existing explicitly declared legacy VM allocations have no heap registry.
    // Read their actual mapped bytes and mask; never synthesize allocator history.
    if(FFd2DosSourceRaster::IsHeapAllocation(Vm,Address))
        for(const auto& Region:Vm.State().memory)
            if(Region.address==Address && Region.bytes.size()==FFd2DosSourceRaster::FieldBackingLength &&
               Region.initialized.size()==Region.bytes.size())
            {Out={Address,Region.bytes,Region.initialized};return true;}
    Error=TEXT("Original21D60 temporary does not identify its actual complete allocation");return false;
}
}

bool FFd2DosStory::PrepareBeamSurface(FIntPoint Center,int32 Radius,int32 RadiusStep,FString& Error)
{
    if(!RasterAssets || !SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy)
    {Error=TEXT("Original21D60 requires its temporary F636 and FEF1 field consumers");return false;}
    if(Beam.Temporary)
    {Error=TEXT("Original21D60 still owns an unfinished temporary allocation");return false;}
    PullSourcePresentation();
    if(View.Faulted){Error=View.Error;return false;}
    if(!FFd2DosSourceRaster::EnsureFieldBacking(Vm,Error))return false;
    for(int32 Index=1;Index<=9;++Index)
    {
        const auto* Table=RasterAssets->Image(FString::Printf(TEXT("ui/003/%03d"),Index));
        if(!Table || Table->Indices.Num()!=256)
        {Error=TEXT("Original21D60 FDOTHER3 lookup table is unavailable");return false;}
    }
    //21D96 owns a different153216-byte allocation from3A49. Its raw bytes,
    // including opaque old payload, must exist before F636 touches any pixel.
    uint32 Temporary=0;
    if(!FFd2DosSourceRaster::Allocate(Vm,FFd2DosSourceRaster::FieldBackingLength,Temporary,Error))return false;
    Beam={};Beam.Active=Beam.HoldFrame=Beam.MemoryBacked=true;
    Beam.Temporary=Temporary;Beam.Center=Center;Beam.Radius=Radius;Beam.RadiusStep=RadiusStep;Beam.Frame=-1;
    Shake={};
    fd2::SourceHeapRegion Original;
    if(!ReadBeamTemporary(Vm,Temporary,Original,Error))return false;
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame); // retained VGA only, never the temporary's input
    TArray<uint8> Bytes,Known;
    Bytes.Append(Original.bytes.data(),Original.bytes.size());Known.Append(Original.known.data(),Original.known.size());
    if(!Frame.BeginSourceSurface(Bytes,Known,456,336,0x8088-4-4*456))
    {Error=TEXT("Original21D60 temporary field drawing scope is already active");return false;}
    //21DBB is terrain only: no100C5, FEF1, cursor, HUD or palette cycle.
    bool Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::TerrainOnly,SourceExecutionSeconds,192,false,Error);
    if(Drawn)
    {
        const auto Written=Vm.WriteMemoryKnown(Temporary,
            std::span<const uint8>(Frame.Pixels().GetData(),Frame.Pixels().Num()),
            std::span<const uint8>(Frame.SourceKnownMask().GetData(),Frame.SourceKnownMask().Num()));
        if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());Drawn=false;}
    }
    Frame.EndSourceSurface();
    if(!Drawn)return false;
    Beam.DisplayFrame=MakeShared<FFd2IndexedCanvas>(Frame);
    return true;
}

bool FFd2DosStory::PresentBeamFrame(int32 Index,double Seconds,FString& Error)
{
    if(!Beam.MemoryBacked || !Beam.Temporary || Index!=Beam.Frame+1 || Index<0 || Index>8 || !Beam.DisplayFrame)
    {Error=TEXT("Original21D60 frame has no matching live temporary or source order");return false;}
    //21DF6 copies the entire actual temporary, not just59904 visible bytes.
    // The source and destination are distinct live allocations. A snapshot
    // preserves every byte and its known mask without changing heap metadata.
    fd2::SourceHeapRegion Temporary;
    if(!ReadBeamTemporary(Vm,Beam.Temporary,Temporary,Error))return false;
    uint32 FieldBase=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,FieldBase,Error))return false;
    const auto Copied=Vm.WriteMemoryKnown(FieldBase,Temporary.bytes,Temporary.known);
    if(!Copied.ok){Error=UTF8_TO_TCHAR(Copied.message.c_str());return false;}
    FFd2IndexedCanvas Frame=*Beam.DisplayFrame;
    if(!FFd2DosSourceRaster::ImportFieldSurface(Vm,Frame,0,Error))return false;
    Beam.Frame=Index;
    //1F78E uses the existing source-verified1F0F5/rectangle geometry on the
    //just-copied actual3A49 bytes. No second cached terrain owner is consulted.
    DrawBeamUnderlay(*RasterAssets,Frame);
    bool Drawn=!View.Faulted;
    if(Drawn)Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::UnitsAndForeground,Seconds,192,false,Error);
    if(Drawn){DrawBeamOverlay(*RasterAssets,Frame);Drawn=!View.Faulted;}
    if(Drawn)Drawn=FFd2DosSourceRaster::ExportFieldSurface(Vm,Frame,Error);
    Frame.EndSourceSurface();
    if(!Drawn){if(Error.IsEmpty())Error=View.Error;return false;}
    if(!FFd2DosSourceRaster::ReadFieldViewport(Vm,Frame,0,192,true,Error))return false;
    bool HasVga=false;
    for(const auto& Region:Vm.State().memory)
        if(Region.address==0xa0000 && Region.bytes.size()==64000 && Region.writable && Region.initialized.size()==64000)
        {HasVga=true;break;}
    if(EndingRasterActive && !HasVga)
    {Error=TEXT("Original21D60 ending F5F8 has no existing VGA allocation");return false;}
    if(HasVga)
    {
        //21E3B updates the same VGA bytes later read by raw136CC or memmove.
        // Only the original59904-byte viewport is written. The independent
        // existing border and its provenance are neither captured nor reset.
        for(int32 Y=4;Y<196;++Y)
        {
            const int32 At=Y*320+4;
            const auto Written=Vm.WriteMemoryKnown(0xa0000+At,
                std::span<const uint8>(Frame.Pixels().GetData()+At,312),
                std::span<const uint8>(Frame.SourceKnownMask().GetData()+At,312));
            if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());return false;}
        }
        if(EndingRasterActive)DirectVgaActive=true;
    }
    if(Index==0)
    {
        // This real F5F8 replaces old viewport overlays. Their pixels outside
        // the viewport remain in the live display. New calls after21D60 still
        // add their own text/blits over the held completed beam frame.
        ScreenBlits.Reset();Movie.HoldFrame=false;
        View.CurrentTextTokens.Reset();View.DialogVisible=false;
    }
    *Beam.DisplayFrame=Frame;SourceFieldCopy(Frame,Index);++SourceFieldCopies;
    PullSourcePresentation();return !View.Faulted;
}

bool FFd2DosStory::AdvanceBeamSurface(FString& Error)
{
    if(!Beam.MemoryBacked){Error=TEXT("Original21D60 has no prepared source memory");return false;}
    const int32 Last=FMath::Min(8,FMath::FloorToInt((ActionElapsed+1.e-10)/.005));
    for(int32 Index=Beam.Frame+1;Index<=Last;++Index)
        if(!PresentBeamFrame(Index,ActionStartedAtSourceSeconds+Index*.005,Error))return false;
    if(ActionElapsed+1.e-10>=.045 && Beam.Temporary)
    {
        //21E57 is after the ninth5ms wait, BEFORE the500ms hold. Free leaves
        //the physical payload and allocator link writes available to reuse.
        if(!FFd2DosSourceRaster::Release(Vm,Beam.Temporary,Error))return false;
        Beam.Temporary=0;Beam.ReleasedAtSeconds=ActionStartedAtSourceSeconds+.045;
    }
    return true;
}

void FFd2DosStory::DrawBeamDisplay(FFd2IndexedCanvas& Canvas)
{
    if(!Beam.MemoryBacked || !Beam.HoldFrame || !Beam.DisplayFrame || View.Faulted)return;
    if(Canvas.SourceSurfaceActive() || Canvas.Pixels().Num()!=64000 || Beam.DisplayFrame->Pixels().Num()!=64000)
    {Fail(TEXT("Original beam VGA replay requires its display domain"));return;}
    //F5F8 copied only this viewport; leave the live border and DAC untouched.
    const auto& Bytes=Beam.DisplayFrame->Pixels();const auto& Known=Beam.DisplayFrame->SourceKnownMask();
    if(Known.Num()!=Bytes.Num()){Fail(TEXT("Original beam VGA frame has no source provenance"));return;}
    for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)
    {const int32 At=Y*320+X;Canvas.SourcePixel(X,Y,Bytes[At],Known[At]!=0);}
}
