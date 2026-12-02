#include "Fd2DosAssets.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

namespace
{
bool ReadJson(const FString& Path,TSharedPtr<FJsonObject>& Out)
{
    FString Text;
    return FFileHelper::LoadFileToString(Text,*Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out) && Out.IsValid();
}
FString Str(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{
    FString S; if(O) O->TryGetStringField(K,S); return S;
}
int32 Num(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{
    double D=0; if(O) O->TryGetNumberField(K,D); return static_cast<int32>(D);
}
uint8 PackedSourceColor(uint8 Index,int32 Color)
{
    if(Color==-1) return Index;
    const uint32 Bits=static_cast<uint32>(Color);
    return static_cast<uint16>(Bits)<=255 ? static_cast<uint8>(Bits)
        : static_cast<uint8>(((Index+((Bits>>8)&255))&7)+(Bits&255));
}
}

bool FFd2DosAssets::Load(const FString& RootPath,FString& Error)
{
    RootDirectory=FPaths::ConvertRelativePathToFull(RootPath);
    if(!ReadJson(FPaths::Combine(RootDirectory,TEXT("manifest.json")),Catalog) ||
       !ReadJson(FPaths::Combine(RootDirectory,TEXT("db.json")),Database))
    { Error=TEXT("Missing compiled DOS manifest.json/db.json. Run Tools/CompileResources first."); return false; }
    ImageEntries.Empty(); Images.Empty(); Palettes.Empty();
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if(Catalog->TryGetArrayField(TEXT("palettes"),Rows)) for(const auto& V:*Rows)
    {
        auto O=V->AsObject(); if(!O) continue;
        const FString Key=Str(O,TEXT("key")); TArray<uint8> Bytes;
        if(!FFileHelper::LoadFileToArray(Bytes,*FPaths::Combine(RootDirectory,Str(O,TEXT("path")))) || Bytes.Num()!=768)
        { Error=TEXT("Invalid palette: ")+Key; return false; }
        TArray<FColor> Values; Values.Reserve(256);
        for(int32 I=0;I<256;++I) Values.Emplace(Bytes[I*3],Bytes[I*3+1],Bytes[I*3+2],255);
        Palettes.Add(Key,MoveTemp(Values));
    }
    if(Catalog->TryGetArrayField(TEXT("images"),Rows)) for(const auto& V:*Rows)
    {
        auto O=V->AsObject(); if(O) ImageEntries.Add(Str(O,TEXT("key")),O);
    }
    if(Palettes.Num()==0 || ImageEntries.Num()==0)
    { Error=TEXT("DOS resource catalog has no images or palettes."); return false; }
    return true;
}

const FFd2IndexedImage* FFd2DosAssets::Image(const FString& Key)
{
    if(auto* Found=Images.Find(Key)) return Found->Get();
    auto* Entry=ImageEntries.Find(Key); if(!Entry) return nullptr;
    FFd2IndexedImage Result;
    Result.Width=Num(*Entry,TEXT("width")); Result.Height=Num(*Entry,TEXT("height"));
    Result.Palette=Str(*Entry,TEXT("palette"));
    const int64 Pixels=static_cast<int64>(Result.Width)*Result.Height;
    if(Pixels<=0 || Pixels>64*1024*1024) return nullptr;
    if(!FFileHelper::LoadFileToArray(Result.Indices,*FPaths::Combine(RootDirectory,Str(*Entry,TEXT("path")))) || Result.Indices.Num()!=Pixels) return nullptr;
    const FString Coverage=Str(*Entry,TEXT("coverage_path"));
    if(!Coverage.IsEmpty() && (!FFileHelper::LoadFileToArray(Result.Coverage,*FPaths::Combine(RootDirectory,Coverage)) || Result.Coverage.Num()!=Pixels)) return nullptr;
    const FString Ops=Str(*Entry,TEXT("blit_ops_path"));
    if(!Ops.IsEmpty())
    {
        if(!FFileHelper::LoadFileToArray(Result.BlitOps,*FPaths::Combine(RootDirectory,Ops)) || Result.BlitOps.Num()!=Pixels) return nullptr;
        for(uint8 Op:Result.BlitOps) if(Op>2) return nullptr;
    }
    // A caller may retain one image while loading another. TMap growth moves its
    // values, so give the decoded image a stable address for its cache lifetime.
    return Images.Add(Key,MakeUnique<FFd2IndexedImage>(MoveTemp(Result))).Get();
}
const TArray<FColor>* FFd2DosAssets::Palette(const FString& Key) const { return Palettes.Find(Key); }
FString FFd2DosAssets::FirstImage(const FString& Prefix) const
{
    TArray<FString> Keys; ImageEntries.GetKeys(Keys); Keys.Sort();
    for(const auto& Key:Keys) if(Key.StartsWith(Prefix)) return Key;
    return FString();
}

FFd2IndexedCanvas::FFd2IndexedCanvas()
{
    Indices.SetNumZeroed(Width*Height); Colors.SetNum(256);
    for(int32 I=0;I<256;++I) Colors[I]=FColor(I,I,I,255);
}
void FFd2IndexedCanvas::BeginSourceTracking() { SourceKnown.Init(0,Indices.Num()); }
bool FFd2IndexedCanvas::BeginSourceSurface(const TArray<uint8>& Bytes,const TArray<uint8>& Known,
                                          int32 Stride,int32 Rows,int64 LogicalOrigin)
{
    const int64 Length=static_cast<int64>(Stride)*Rows;
    if(SourceSurfaceActive() || Stride<=0 || Rows<=0 || Length!=Bytes.Num() || Known.Num()!=Bytes.Num())return false;
    // The full caller allocation survives until export. Only the final F5F8
    // read clips the image; source leaf functions may address adjacent rows.
    DisplayIndices=MoveTemp(Indices);DisplayKnown=MoveTemp(SourceKnown);
    Indices=Bytes;SourceKnown=Known;SourceStride=Stride;SourceOrigin=LogicalOrigin;
    return true;
}
void FFd2IndexedCanvas::EndSourceSurface()
{
    if(!SourceSurfaceActive())return;
    Indices=MoveTemp(DisplayIndices);SourceKnown=MoveTemp(DisplayKnown);
    SourceStride=0;SourceOrigin=0;
}
int32 FFd2IndexedCanvas::DrawingAddress(int64 X,int64 Y) const
{
    if(!SourceSurfaceActive())
        return X>=0 && X<Width && Y>=0 && Y<Height?static_cast<int32>(Y*Width+X):INDEX_NONE;
    const int64 At=SourceOrigin+Y*SourceStride+X;
    return At>=0 && At<Indices.Num()?static_cast<int32>(At):INDEX_NONE;
}
void FFd2IndexedCanvas::Clear(uint8 Index)
{
    auto& Pixels=SourceSurfaceActive()?DisplayIndices:Indices;
    auto& Known=SourceSurfaceActive()?DisplayKnown:SourceKnown;
    FMemory::Memset(Pixels.GetData(),Index,Pixels.Num());
    // Clear is a host display operation, not the original35058 memory write.
    if(Known.Num())FMemory::Memset(Known.GetData(),0,Known.Num());
}
void FFd2IndexedCanvas::SetPalette(const TArray<FColor>& Values) { if(Values.Num()==256) Colors=Values; }
void FFd2IndexedCanvas::Pixel(int32 X,int32 Y,uint8 Index)
{
    const int32 At=DrawingAddress(X,Y);if(At==INDEX_NONE)return;
    Indices[At]=Index;if(SourceKnown.Num())SourceKnown[At]=1;
}
void FFd2IndexedCanvas::SourcePixel(int32 X,int32 Y,uint8 Index,bool Known)
{
    const int32 At=DrawingAddress(X,Y);if(At==INDEX_NONE)return;
    if(SourceKnown.IsEmpty())BeginSourceTracking();
    Indices[At]=Index;SourceKnown[At]=Known?1:0;
}
bool FFd2IndexedCanvas::ReadPixel(int32 X,int32 Y,uint8& Index,bool& Known) const
{
    const int32 At=DrawingAddress(X,Y);if(At==INDEX_NONE)return false;
    Index=Indices[At];Known=SourceKnown.IsValidIndex(At) && SourceKnown[At]!=0;
    return true;
}
void FFd2IndexedCanvas::Blit(const FFd2IndexedImage& Im,int32 X,int32 Y,bool bActed,bool bMirror,int32 OverrideIndex)
{
    const int32 Left=SourceSurfaceActive()?0:FMath::Max(0,-X),Top=SourceSurfaceActive()?0:FMath::Max(0,-Y);
    const int32 Right=SourceSurfaceActive()?Im.Width:FMath::Min(Im.Width,Width-X),
        Bottom=SourceSurfaceActive()?Im.Height:FMath::Min(Im.Height,Height-Y);
    for(int32 Dy=Top;Dy<Bottom;++Dy) for(int32 Dx=Left;Dx<Right;++Dx)
    {
        const int32 At=DrawingAddress(static_cast<int64>(X)+Dx,static_cast<int64>(Y)+Dy);if(At==INDEX_NONE)continue;
        const int32 S=Dy*Im.Width+(bMirror ? Im.Width-1-Dx : Dx);
        if(Im.Coverage.Num() && Im.Coverage[S]==0) continue;
        const uint8 Index=Im.Indices[S];
        // Source 4C0D5 compares the full dword with -1, then the low
        // unsigned word with 255. Packed spell colors rotate an eight-color
        // ramp; truncating them to a byte loses the original hit animation.
        const uint8 Out=OverrideIndex==-1 && bActed ? ((Index&7)+24) : PackedSourceColor(Index,OverrideIndex);
        Indices[At]=Out;if(SourceKnown.Num())SourceKnown[At]=1;
    }
}
void FFd2IndexedCanvas::BlitLinear(const FFd2IndexedImage& Im,int32 DestinationOffset,int32 BufferStride,int32 PackedColor)
{
    if(BufferStride<=0 || (!SourceSurfaceActive() && BufferStride<Width))return;
    // 4C0D5 writes linear addresses without XY clipping. F5F8 later copies
    // only the left 320 columns of the caller's 640-stride scratch surface.
    for(int32 Y=0;Y<Im.Height;++Y) for(int32 X=0;X<Im.Width;++X)
    {
        const int32 S=Y*Im.Width+X;if(Im.Coverage.Num() && !Im.Coverage[S]) continue;
        const int64 Address=static_cast<int64>(DestinationOffset)+Y*BufferStride+X;
        if(SourceSurfaceActive())
        {
            const int64 At=SourceOrigin+Address;
            if(At>=0 && At<Indices.Num())
            {Indices[static_cast<int32>(At)]=PackedSourceColor(Im.Indices[S],PackedColor);SourceKnown[static_cast<int32>(At)]=1;}
        }
        else
        {
            if(Address<0)continue;
            const int64 Dy=Address/BufferStride,Dx=Address%BufferStride;
            const int32 At=DrawingAddress(Dx,Dy);
            if(At!=INDEX_NONE){Indices[At]=PackedSourceColor(Im.Indices[S],PackedColor);if(SourceKnown.Num())SourceKnown[At]=1;}
        }
    }
}
void FFd2IndexedCanvas::BlitSource(const FFd2IndexedImage& Im,int32 X,int32 Y,EFd2SourceBlit Mode,const TArray<uint8>* Lookup)
{
    const bool Remap=Mode==EFd2SourceBlit::FieldBase || Mode==EFd2SourceBlit::FieldForeground;
    if(Remap && (!Lookup || Lookup->Num()!=256)) return;
    // Special consumers must receive the lossless command plane. Substituting
    // coverage here would silently recreate the original decoder defect.
    if(Mode!=EFd2SourceBlit::Ordinary && Im.BlitOps.Num()!=Im.Indices.Num()) return;
    const int32 Left=SourceSurfaceActive()?0:FMath::Max(0,-X),Top=SourceSurfaceActive()?0:FMath::Max(0,-Y);
    const int32 Right=SourceSurfaceActive()?Im.Width:FMath::Min(Im.Width,Width-X),
        Bottom=SourceSurfaceActive()?Im.Height:FMath::Min(Im.Height,Height-Y);
    for(int32 Dy=Top;Dy<Bottom;++Dy) for(int32 Dx=Left;Dx<Right;++Dx)
    {
        const int32 S=Dy*Im.Width+Dx,D=DrawingAddress(static_cast<int64>(X)+Dx,static_cast<int64>(Y)+Dy);
        if(D==INDEX_NONE)continue;
        const uint8 Op=Im.BlitOps.Num() ? Im.BlitOps[S] : (!Im.Coverage.Num() || Im.Coverage[S] ? 1 : 0);
        if(Op==1)
        {Indices[D]=Remap ? (*Lookup)[Im.Indices[S]] : Im.Indices[S];if(SourceKnown.Num())SourceKnown[D]=1;}
        // 4B75E's skip-run transforms the previous destination. Its value
        // remains unknown if that destination was never initialized. Dither
        // gaps and ordinary/foreground skips perform no independent write.
        else if(Op==2 && Mode==EFd2SourceBlit::FieldBase) Indices[D]=(*Lookup)[Indices[D]];
        else if(Op==2 && Mode==EFd2SourceBlit::Town)
        {Indices[D]=73;if(SourceKnown.Num())SourceKnown[D]=1;}
    }
}
void FFd2IndexedCanvas::Rect(int32 X,int32 Y,int32 W,int32 H,uint8 Color,bool bFilled)
{
    if(W<=0 || H<=0) return;
    if(bFilled)
    {
        const int64 Top=SourceSurfaceActive()?Y:FMath::Max<int64>(0,Y),
            Bottom=SourceSurfaceActive()?static_cast<int64>(Y)+H:FMath::Min<int64>(Height,static_cast<int64>(Y)+H),
            Left=SourceSurfaceActive()?X:FMath::Max<int64>(0,X),
            Right=SourceSurfaceActive()?static_cast<int64>(X)+W:FMath::Min<int64>(Width,static_cast<int64>(X)+W);
        for(int64 Py=Top;Py<Bottom;++Py)for(int64 Px=Left;Px<Right;++Px)
        {const int32 At=DrawingAddress(Px,Py);if(At!=INDEX_NONE){Indices[At]=Color;if(SourceKnown.Num())SourceKnown[At]=1;}}
    }
    else { Line(X,Y,X+W-1,Y,Color); Line(X,Y+H-1,X+W-1,Y+H-1,Color); Line(X,Y,X,Y+H-1,Color); Line(X+W-1,Y,X+W-1,Y+H-1,Color); }
}
void FFd2IndexedCanvas::Line(int32 X0,int32 Y0,int32 X1,int32 Y1,uint8 Color)
{
    const int32 Dx=FMath::Abs(X1-X0),Sx=X0<X1 ? 1 : -1;
    const int32 Dy=-FMath::Abs(Y1-Y0),Sy=Y0<Y1 ? 1 : -1;
    int32 Err=Dx+Dy;
    for(;;)
    {
        Pixel(X0,Y0,Color); if(X0==X1 && Y0==Y1) break;
        int32 Twice=2*Err; if(Twice>=Dy) { Err+=Dy; X0+=Sx; } if(Twice<=Dx) { Err+=Dx; Y0+=Sy; }
    }
}
void FFd2IndexedCanvas::ToColors(TArray<FColor>& Out) const
{
    const auto& Pixels=SourceSurfaceActive()?DisplayIndices:Indices;
    Out.SetNumUninitialized(Pixels.Num());
    for(int32 I=0;I<Pixels.Num();++I)Out[I]=Colors[Pixels[I]];
}
void FFd2IndexedCanvas::FlashPaletteEntry(uint8 Index,FColor Color) { Colors[Index]=Color; }
