#include "Fd2DosSourceRaster.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2DosSourceStartup.h"
#include "Fd2DosEasyItems.h"
#include <cmath>

namespace
{
uint8 PackedColor(uint8 Index,int32 Color)
{
    if(Color==-1)return Index;
    const uint32 Bits=static_cast<uint32>(Color);
    return static_cast<uint16>(Bits)<=255 ? static_cast<uint8>(Bits)
        :static_cast<uint8>(((Index+((Bits>>8)&255))&7)+(Bits&255));
}
bool Read(fd2::ScriptVm& Vm,uint32 Address,unsigned Width,uint32& Value,FString& Error)
{
    if(Vm.ReadMemory(Address,Width,Value))return true;
    Error=FString::Printf(TEXT("Original raster reads uninitialized/unmapped memory at0x%x"),Address);return false;
}
bool Write(fd2::ScriptVm& Vm,int64 Address,uint8 Value,FString& Error)
{
    if(Address>=0 && Address<=MAX_uint32 && Vm.WriteMemory(static_cast<uint32>(Address),1,Value))return true;
    Error=FString::Printf(TEXT("Original raster writes unmapped memory at0x%llx"),Address);return false;
}
bool Dimensions(fd2::ScriptVm& Vm,uint32 Picture,int32 Stride,uint32& Width,uint32& Height,FString& Error)
{
    if(Stride<=0 || Stride>4096 || !Read(Vm,Picture,2,Width,Error) || !Read(Vm,Picture+2,2,Height,Error))return false;
    if(!Width || !Height || Width>4096 || Height>4096)
    {Error=TEXT("Original raster dimensions are outside the supported allocation domain");return false;}
    return true;
}
const fd2::VmMemoryRegion* FieldRegion(const fd2::ScriptVm& Vm)
{
    uint32 Base=0;FString Error;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,Base,Error))return nullptr;
    for(const auto& Region:Vm.State().memory)
        if(Base>=Region.address && uint64(Base)+FFd2DosSourceRaster::FieldBackingLength<=uint64(Region.address)+Region.bytes.size())
            return &Region;
    return nullptr;
}
bool IsFieldRegion(const fd2::VmMemoryRegion* Region)
{return Region && Region->writable && Region->bytes.size()>=FFd2DosSourceRaster::FieldBackingLength && Region->initialized.size()==Region->bytes.size();}

}

bool FFd2DosSourceRaster::FieldBackingAddress(const fd2::ScriptVm& Vm,uint32& Address,FString& Error)
{
    if(fd2::SourceHeapVm::Present(Vm))
    {
        fd2::SourceHeapAllocation Allocation;const auto R=fd2::SourceHeapVm::Role(Vm,fd2::SourceHeapRole::FieldBacking,Allocation);
        if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}Address=Allocation.address;return true;
    }
    Address=FieldBackingBase;return true;
}

bool FFd2DosSourceRaster::EnsureFieldBacking(fd2::ScriptVm& Vm,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    if(const auto* Region=FieldRegion(Vm))
    {if(IsFieldRegion(Region) && (Base!=FieldBackingBase || Region->bytes.size()==FieldBackingLength))return true;Error=TEXT("Source3A49 field allocation has an incompatible extent");return false;}
    if(fd2::SourceHeapVm::Present(Vm)){Error=TEXT("Original3A49 allocation has no admitted physical bytes");return false;}
    const auto R=Vm.MapUninitialized(Base,FieldBackingLength,true);
    if(!R.ok)Error=UTF8_TO_TCHAR(R.message.c_str());return R.ok;
}

bool FFd2DosSourceRaster::CaptureMemory(const fd2::ScriptVm& Vm,uint32 Address,uint32 Length,fd2::VmMemoryRegion& Snapshot,FString& Error)
{
    const uint64 End=uint64(Address)+Length;
    if(!Length || End>uint64(MAX_uint32)+1)
    {Error=TEXT("Source masked copy leaves its32-bit memory extent");return false;}
    const bool PhysicalVga=Address>=0xa0000 && End<=0xa0000+64000;
    if(fd2::SourceHeapVm::Present(Vm) && !PhysicalVga)
    {
        fd2::SourceHeapRegion Heap;const auto R=fd2::SourceHeapVm::Snapshot(Vm,Address,Length,Heap);
        if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
        Snapshot={};Snapshot.address=Address;Snapshot.writable=true;
        Snapshot.bytes=MoveTemp(Heap.bytes);Snapshot.initialized=MoveTemp(Heap.known);return true;
    }
    for(const auto& Region:Vm.State().memory)
    {
        if(Address<Region.address || End>uint64(Region.address)+Region.bytes.size())continue;
        if(Region.initialized.size()!=Region.bytes.size() ||
           (PhysicalVga && (Region.address!=0xa0000 || Region.bytes.size()!=64000 || !Region.writable)))
        {Error=TEXT("Source masked copy has no complete physical mapping and known mask");return false;}
        const uint32 Offset=Address-Region.address;Snapshot={};Snapshot.address=Address;Snapshot.writable=Region.writable;
        Snapshot.bytes.assign(Region.bytes.begin()+Offset,Region.bytes.begin()+Offset+Length);
        Snapshot.initialized.assign(Region.initialized.begin()+Offset,Region.initialized.begin()+Offset+Length);return true;
    }
    Error=FString::Printf(TEXT("Source masked copy has no mapped span at0x%x length%u"),Address,Length);return false;
}

bool FFd2DosSourceRaster::CaptureFieldBacking(const fd2::ScriptVm& Vm,fd2::VmMemoryRegion& Snapshot,FString& Error)
{
    const auto* Region=FieldRegion(Vm);
    if(!IsFieldRegion(Region)){Error=TEXT("Source3A49 field allocation is absent");return false;}
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    const auto At=Base-Region->address;Snapshot={};Snapshot.address=Base;Snapshot.writable=true;
    Snapshot.bytes.assign(Region->bytes.begin()+At,Region->bytes.begin()+At+FieldBackingLength);
    Snapshot.initialized.assign(Region->initialized.begin()+At,Region->initialized.begin()+At+FieldBackingLength);return true;
}

bool FFd2DosSourceRaster::RestoreFieldBacking(fd2::ScriptVm& Vm,const fd2::VmMemoryRegion& Snapshot,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    if(!IsFieldRegion(&Snapshot) || Snapshot.address!=Base || Snapshot.bytes.size()!=FieldBackingLength || !IsFieldRegion(FieldRegion(Vm)))
    {Error=TEXT("Source field restore does not identify its complete456x336 allocation");return false;}
    //34E64 copies payload and its observed/unobserved provenance. Keeping the
    // same mapping avoids dropping opaque bytes or neighboring heap metadata.
    const auto R=Vm.WriteMemoryKnown(Base,Snapshot.bytes,Snapshot.initialized);
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    return true;
}

bool FFd2DosSourceRaster::ImportFieldSurface(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 PixelOffset,FString& Error)
{
    fd2::VmMemoryRegion Snapshot;if(!CaptureFieldBacking(Vm,Snapshot,Error))return false;
    TArray<uint8> Bytes,Known;Bytes.Append(Snapshot.bytes.data(),Snapshot.bytes.size());Known.Append(Snapshot.initialized.data(),Snapshot.initialized.size());
    const int64 Origin=static_cast<int64>(FieldViewportOffset)+PixelOffset-4-4*FieldStride;
    if(!Canvas.BeginSourceSurface(Bytes,Known,FieldStride,FieldRows,Origin))
    {Error=TEXT("Original field draw scope has invalid dimensions or is already active");return false;}
    return true;
}

bool FFd2DosSourceRaster::ExportFieldSurface(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Canvas,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    if(!Canvas.SourceSurfaceActive() || Canvas.Pixels().Num()!=FieldBackingLength || Canvas.SourceKnownMask().Num()!=FieldBackingLength)
    {Error=TEXT("Full source field export requires its actual456x336 draw scope");return false;}
    const auto Result=Vm.WriteMemoryKnown(Base,std::span<const uint8>(Canvas.Pixels().GetData(),Canvas.Pixels().Num()),
        std::span<const uint8>(Canvas.SourceKnownMask().GetData(),Canvas.SourceKnownMask().Num()));
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
}

bool FFd2DosSourceRaster::ImportFieldViewport(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 Rows,
                                             bool RequireComplete,FString& Error)
{return ReadFieldViewport(Vm,Canvas,0,Rows,RequireComplete,Error);}

bool FFd2DosSourceRaster::ReadFieldViewport(const fd2::ScriptVm& Vm,FFd2IndexedCanvas& Canvas,int32 PixelOffset,int32 Rows,
                                          bool RequireComplete,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    const auto* Region=FieldRegion(Vm);
    const int64 First=static_cast<int64>(FieldViewportOffset)+PixelOffset;
    if(!IsFieldRegion(Region) || Canvas.SourceSurfaceActive() || Rows<1 || Rows>193 || First<0 ||
       First+static_cast<int64>(Rows-1)*FieldStride+FieldViewWidth>FieldBackingLength)
    {Error=TEXT("Source field viewport copy leaves its allocation or an active draw scope");return false;}
    const auto Start=Base-Region->address;
    if(RequireComplete)
        for(int32 Y=0;Y<Rows;++Y)for(int32 X=0;X<FieldViewWidth;++X)
            if(!Region->initialized[Start+First+Y*FieldStride+X])
            {Error=FString::Printf(TEXT("Source field copy reads unwritten backing byte0x%llx"),First+Y*FieldStride+X);return false;}
    // A strict original F5F8 writes only its requested rectangle. Retain
    // the previous VGA bytes and knownness outside it; a preparation import
    // still starts a fresh tracking plane for its possibly partial surface.
    if(!RequireComplete || Canvas.SourceKnownMask().Num()!=Canvas.Pixels().Num())Canvas.BeginSourceTracking();
    for(int32 Y=0;Y<Rows;++Y)for(int32 X=0;X<FieldViewWidth;++X)
    {
        const uint32 At=Start+First+Y*FieldStride+X;
        // A partial import is a preparation step, not a proven VGA copy.
        // Keep the incoming display value for opaque source bytes; the fresh
        // tracking plane remains unknown there. Strict copies were validated
        // above and therefore write every requested pixel.
        if(Region->initialized[At])Canvas.SourcePixel(X+4,Y+4,Region->bytes[At],true);
    }
    return true;
}

bool FFd2DosSourceRaster::ExportFieldViewport(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Canvas,int32 Rows,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    if(!IsFieldRegion(FieldRegion(Vm)) || Rows<1 || Rows>193 || Canvas.Pixels().Num()!=320*200 ||
       Canvas.SourceKnownMask().Num()!=320*200)
    {Error=TEXT("Source field viewport export requires its actual pixel-write provenance");return false;}
    const auto& Known=Canvas.SourceKnownMask();
    for(int32 Y=0;Y<Rows;++Y)
    {
        const int32 At=(Y+4)*320+4;
        const auto Wrote=Vm.WriteMemoryKnown(Base+FieldViewportOffset+Y*FieldStride,
            std::span<const uint8>(Canvas.Pixels().GetData()+At,FieldViewWidth),
            std::span<const uint8>(Known.GetData()+At,FieldViewWidth));
        if(!Wrote.ok){Error=UTF8_TO_TCHAR(Wrote.message.c_str());return false;}
    }
    return true;
}

bool FFd2DosSourceRaster::FieldEllipse(fd2::ScriptVm& Vm,int32 Cx,int32 Cy,int32 Radius,int32 WidthNumerator,
                                      int32 StartY,int32 EndY,const TArray<uint8>& Lookup,FString& Error)
{
    uint32 Base=0;if(!FieldBackingAddress(Vm,Base,Error))return false;
    if(!IsFieldRegion(FieldRegion(Vm)) || Lookup.Num()!=256 || Radius<=0 || Radius>32767 || WidthNumerator<0)
    {Error=TEXT("Source1F0F5 ellipse inputs are outside the bound original field domain");return false;}
    for(int32 Y=StartY;Y<EndY;++Y)
    {
        if(Y<=static_cast<int64>(Cy)-Radius || Y>=static_cast<int64>(Cy)+Radius)continue;
        const int64 Dy=static_cast<int64>(Cy)-Y;
        const int32 Half=static_cast<int32>(std::sqrt(static_cast<double>(static_cast<int64>(Radius)*Radius-Dy*Dy))*WidthNumerator/10.0);
        // Original1F1D5 and1F11E clip this caller against X0..312. The
        //4B634 leaf below uses linear backing addresses, with no Canvas clip.
        const int32 Left=FMath::Max(0,Cx-Half),LeftWidth=Cx-Half<0?Cx:Half;
        const int32 RightWidth=static_cast<int64>(Cx)+Half>=312?312-Cx:Half;
        const int64 Count=static_cast<int64>(LeftWidth)+RightWidth;
        const int64 At=FieldViewportOffset+static_cast<int64>(Y)*FieldStride+Left;
        if(Count<=0 || At<0 || At+Count>FieldBackingLength)
        {Error=TEXT("Source4B634 span leaves its actual456x336 allocation");return false;}
        for(int64 X=0;X<Count;++X)
        {
            uint32 Value=0;const uint32 Address=Base+static_cast<uint32>(At+X);
            if(!Read(Vm,Address,1,Value,Error) || !Write(Vm,Address,Lookup[Value],Error))return false;
        }
    }
    return true;
}

bool FFd2DosSourceRaster::Allocate(fd2::ScriptVm& Vm,uint32 Length,uint32& Address,FString& Error)
{
    Address=0;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        const auto Result=fd2::SourceHeapVm::Allocate(Vm,Length,Address,fd2::SourceAllocationKind::Buffer,0,-1,FFd2DosSourceStartup::ArenaProvider(Vm));
        if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
    }
    if(!Length)return true; // original347D6..347DC malloc(0) returns0
    if(Length>HeapStride){Error=TEXT("Original malloc request exceeds the bound ending allocation domain");return false;}
    for(uint64 Candidate=HeapBase;Candidate+Length<=HeapEnd;Candidate+=HeapStride)
    {
        bool Used=false;for(const auto& Region:Vm.State().memory)
            if(Candidate<static_cast<uint64>(Region.address)+Region.bytes.size() && Region.address<Candidate+Length){Used=true;break;}
        if(Used)continue;
        const auto Result=Vm.MapUninitialized(static_cast<uint32>(Candidate),Length,true);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
        Address=static_cast<uint32>(Candidate);return true;
    }
    Error=TEXT("Source ending heap address space is exhausted");return false;
}

bool FFd2DosSourceRaster::IsHeapAllocation(const fd2::ScriptVm& Vm,uint32 Address)
{
    if(fd2::SourceHeapVm::Present(Vm))
    {fd2::SourceHeapAllocation Identity;return fd2::SourceHeapVm::Allocation(Vm,Address,Identity).ok;}
    if(Address<HeapBase || Address>=HeapEnd || (Address-HeapBase)%HeapStride)return false;
    for(const auto& Region:Vm.State().memory)if(Region.address==Address && Region.writable && Region.bytes.size()<=HeapStride)return true;
    return false;
}

bool FFd2DosSourceRaster::Release(fd2::ScriptVm& Vm,uint32 Address,FString& Error)
{
    if(!Address)return true;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        const auto Result=fd2::SourceHeapVm::Release(Vm,Address);
        if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
    }
    if(!IsHeapAllocation(Vm,Address)){Error=TEXT("Source free does not identify a live ending heap allocation");return false;}
    const auto Result=Vm.UnmapMemory(Address);if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
}

bool FFd2DosSourceRaster::FourMode(fd2::ScriptVm& Vm,uint32 Picture,int32 X,int32 Y,uint32 Destination,
                                  int32 Stride,int32 Color,FString& Error)
{
    uint32 Width=0,Height=0;
    if(!Dimensions(Vm,Picture,Stride,Width,Height,Error))return false;
    if(!Vm.WriteMemory(Object3Base+0x27b4,2,Width) || !Vm.WriteMemory(Object3Base+0x27b6,2,Height))
    {Error=TEXT("Original4C0D5 scratch words are not bound");return false;}
    uint32 Cursor=Picture+4;
    for(uint32 Row=0;Row<Height;++Row)
    {
        uint32 Column=0;
        while(Column<Width)
        {
            uint32 Op=0,Value=0;if(!Read(Vm,Cursor++,1,Op,Error))return false;
            const uint32 Run=(Op&63)+1,Mode=Op&192,Consumed=Mode==64?Run*2:Run;
            if(Consumed>Width-Column){Error=TEXT("Original4C0D5 command crosses a source row");return false;}
            if((Mode==0 || Mode==64) && !Read(Vm,Cursor++,1,Value,Error))return false;
            for(uint32 N=0;N<Run;++N)
            {
                if(Mode==64)++Column;
                if(Mode==128 && !Read(Vm,Cursor++,1,Value,Error))return false;
                if(Mode!=192 && !Write(Vm,static_cast<int64>(Destination)+(static_cast<int64>(Y)+Row)*Stride+X+Column,
                                      PackedColor(static_cast<uint8>(Value),Color),Error))return false;
                ++Column;
            }
        }
        if(!Vm.WriteMemory(Object3Base+0x27b6,2,Height-Row-1)){Error=TEXT("Original4C0D5 scratch write failed");return false;}
    }
    return true;
}

bool FFd2DosSourceRaster::Pcx(fd2::ScriptVm& Vm,uint32 Picture,uint32 Destination,int32 Stride,bool Mirror,FString& Error)
{
    uint32 Width=0,Height=0;
    if(!Dimensions(Vm,Picture,Stride,Width,Height,Error))return false;
    uint32 Cursor=Picture+4,Remaining=0,Value=0;
    for(uint32 Row=0;Row<Height;++Row)for(uint32 Column=0;Column<Width;++Column)
    {
        if(Remaining)--Remaining;
        else
        {
            if(!Read(Vm,Cursor++,1,Value,Error))return false;
            // Actual4C3AE treats C0 as a literal; only C1..FF start runs.
            if(Value>0xc0)
            {Remaining=Value-0xc1;if(!Read(Vm,Cursor++,1,Value,Error))return false;}
        }
        if(!Write(Vm,static_cast<int64>(Destination)+Row*Stride+(Mirror?-static_cast<int64>(Column):Column),static_cast<uint8>(Value),Error))return false;
    }
    return true;
}

bool FFd2DosSourceRaster::Raw(fd2::ScriptVm& Vm,uint32 Picture,uint32 Destination,int32 Stride,FString& Error)
{
    uint32 Width=0,Height=0;
    if(!Dimensions(Vm,Picture,Stride,Width,Height,Error))return false;
    uint32 Cursor=Picture+4;
    for(uint32 Row=0;Row<Height;++Row)for(uint32 Column=0;Column<Width;++Column)
    {
        uint32 Value=0;if(!Read(Vm,Cursor++,1,Value,Error) || !Write(Vm,static_cast<int64>(Destination)+Row*Stride+Column,static_cast<uint8>(Value),Error))return false;
    }
    return true;
}

bool FFd2DosSourceRaster::Glyph(fd2::ScriptVm& Vm,uint32 Font,int32 Token,uint32 Destination,int32 Stride,
                               uint8 Foreground,uint8 Shadow,uint8 Background,FString& Error)
{
    const uint16* Extension=Fd2DosEasyItems::GlyphRows(Token);
    if(Stride<=0 || Stride>4096 || Token<0 || (Token>=1824 && !Extension))
    {Error=TEXT("Original glyph arguments leave their bound source allocation");return false;}
    if(!Vm.WriteMemory(Object3Base+0x27ac,4,Font) || !Vm.WriteMemory(Object3Base+0x27b0,4,Token) ||
       !Vm.WriteMemory(Object3Base+0x27a8,4,Destination) || !Vm.WriteMemory(Object3Base+0x27a3,2,Stride) ||
       !Vm.WriteMemory(Object3Base+0x27a5,1,Foreground) || !Vm.WriteMemory(Object3Base+0x27a7,1,Shadow) || !Vm.WriteMemory(Object3Base+0x27a6,1,Background))
    {Error=TEXT("Original4C4C2 scratch globals are unbound");return false;}
    // Actual4C508: zero background means retain every destination pixel.
    if(Background)for(int32 Y=0;Y<16;++Y)for(int32 X=0;X<16;++X)
        if(!Write(Vm,static_cast<int64>(Destination)+Y*Stride+X,Background,Error))return false;
    if(Token==10)return true; // source4C533 blank token still advances caller cursor
    for(int32 Y=0;Y<16;++Y)
    {
        uint16 Bits=0;
        if(Extension)Bits=Extension[Y];
        else
        {
            uint32 Word=0;if(!Read(Vm,Font+Token*32+Y*2,2,Word,Error))return false;
            Bits=static_cast<uint16>((Word>>8)|((Word&255)<<8));
        }
        for(int32 X=0;X<16;++X)if(Bits&(0x8000>>X))
        {
            const int64 At=static_cast<int64>(Destination)+Y*Stride+X;
            if(!Write(Vm,At,Foreground,Error) || !Write(Vm,At+Stride-1,Shadow,Error) ||
               !Write(Vm,At+Stride,Shadow,Error))return false;
        }
    }
    return true;
}
