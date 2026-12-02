#pragma once
#include "CoreMinimal.h"
#include "Fd2ScriptVm.h"

class FFd2IndexedCanvas;

// Original DOS memory consumers used by ending/credits. Addresses are explicit
// VM allocations; unseen bytes stay uninitialized until the source writes them.
class FFd2DosSourceRaster
{
public:
    // LE Object3 is a separate allocation from normalized Object2 DS globals.
    // Only the original raster scratch span is mounted by the ending bridge.
    static constexpr uint32 Object3Base=0x00800000u,ScratchOffset=0x27a3u,ScratchLength=0x15u;
    static constexpr uint32 HeapBase=0x71000000u,HeapEnd=0x7f000000u,HeapStride=0x100000u;
    // Original2348A malloc:456*336. 0x8088 is(72,72), not a decimal offset.
    // This host address lies above the VM stack and below ending allocations.
    static constexpr uint32 FieldBackingBase=0x70800000u,FieldBackingLength=0x25680u;
    static constexpr int32 FieldStride=456,FieldRows=336,FieldViewportOffset=0x8088,FieldViewWidth=312;
    static bool FieldBackingAddress(const fd2::ScriptVm& Vm,uint32& Address,FString& Error);
    static bool EnsureFieldBacking(fd2::ScriptVm& Vm,FString& Error);
    // Temporary source draw scope: full456x336 bytes+mask and the exact
    // original visible-pointer offset. No host border is committed to3A49.
    static bool ImportFieldSurface(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 PixelOffset,FString& Error);
    static bool ExportFieldSurface(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Canvas,FString& Error);
    static bool ReadFieldViewport(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 PixelOffset,int32 Rows,bool RequireComplete,FString& Error);
    // Raw copies preserve opaque payload and knownness. A0000 VGA is a
    // physical display mapping; other spans retain the actual heap boundary
    // when present. Legacy fixtures may read only their explicit VM mappings.
    static bool CaptureMemory(const fd2::ScriptVm& Vm,uint32 Address,uint32 Length,fd2::VmMemoryRegion& Snapshot,FString& Error);
    static bool CaptureFieldBacking(const fd2::ScriptVm& Vm,fd2::VmMemoryRegion& Snapshot,FString& Error);
    static bool RestoreFieldBacking(fd2::ScriptVm& Vm,const fd2::VmMemoryRegion& Snapshot,FString& Error);
    // Import starts a fresh source-known scope, copying opaque bytes and their
    // mask. Export is a raw copy: unknown source pixels replace destination
    // knownness too. Display/border pixels are never source data.
    static bool ImportFieldViewport(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 Rows,bool RequireComplete,FString& Error);
    static bool ExportFieldViewport(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Canvas,int32 Rows,FString& Error);
    static bool FieldEllipse(fd2::ScriptVm& Vm,int32 Cx,int32 Cy,int32 Radius,int32 WidthNumerator,
                             int32 StartY,int32 EndY,const TArray<uint8>& Lookup,FString& Error);
    static bool Allocate(fd2::ScriptVm& Vm,uint32 Length,uint32& Address,FString& Error);
    static bool IsHeapAllocation(const fd2::ScriptVm& Vm,uint32 Address);
    static bool Release(fd2::ScriptVm& Vm,uint32 Address,FString& Error);
    static bool FourMode(fd2::ScriptVm& Vm,uint32 Picture,int32 X,int32 Y,uint32 Destination,int32 Stride,int32 Color,FString& Error);
    static bool Pcx(fd2::ScriptVm& Vm,uint32 Picture,uint32 Destination,int32 Stride,bool Mirror,FString& Error);
    static bool Raw(fd2::ScriptVm& Vm,uint32 Picture,uint32 Destination,int32 Stride,FString& Error);
    static bool Glyph(fd2::ScriptVm& Vm,uint32 Font,int32 Token,uint32 Destination,int32 Stride,
                      uint8 Foreground,uint8 Shadow,uint8 Background,FString& Error);
};
