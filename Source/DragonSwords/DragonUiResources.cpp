#include "DragonUiResources.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "ShaderPlatformCachedIniValue.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "TextureResource.h"
#include "Engine/Texture2D.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Compression.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FORCEINLINE uint16 ReadLE16(const uint8* P){return uint16(P[0])|(uint16(P[1])<<8);}
FORCEINLINE uint32 ReadLE32(const uint8* P){return uint32(ReadLE16(P))|(uint32(ReadLE16(P+2))<<16);}

FORCEINLINE uint8 PaethPredict(int32 A,int32 B,int32 C)
{
    const int32 P=A+B-C;
    const int32 PA=FMath::Abs(P-A);
    const int32 PB=FMath::Abs(P-B);
    const int32 PC=FMath::Abs(P-C);
    if(PA<=PB && PA<=PC)return uint8(A);
    return (PB<=PC)?uint8(B):uint8(C);
}

UTexture2D* CreateCrispTextureFromMips(const TArray<FDragonCrispUiMipData>& Mips)
{
    if(Mips.IsEmpty() || Mips[0].Width<=0 || Mips[0].Height<=0)return nullptr;
    UTexture2D* NewTexture=NewObject<UTexture2D>(GetTransientPackage(),NAME_None,RF_Transient);
    if(!NewTexture)return nullptr;

    FTexturePlatformData* PlatformData=new FTexturePlatformData();
    PlatformData->SizeX=Mips[0].Width;
    PlatformData->SizeY=Mips[0].Height;
    PlatformData->SetNumSlices(1);
    PlatformData->PixelFormat=(Mips[0].PixelFormat==PF_BC7)?PF_BC7:PF_B8G8R8A8;
    NewTexture->SetPlatformData(PlatformData);
    NewTexture->bNotOfflineProcessed=true;
    NewTexture->SRGB=true;
    NewTexture->Filter=TF_Trilinear;
    NewTexture->AddressX=TA_Clamp;
    NewTexture->AddressY=TA_Clamp;
    NewTexture->LODGroup=TEXTUREGROUP_UI;
    NewTexture->NeverStream=true;

    PlatformData->Mips.Reserve(Mips.Num());
    for(const FDragonCrispUiMipData& SrcMip:Mips)
    {
        FTexture2DMipMap* Mip=new FTexture2DMipMap(SrcMip.Width,SrcMip.Height,1);
        PlatformData->Mips.Add(Mip);
        Mip->BulkData.Lock(LOCK_READ_WRITE);
        void* Dest=Mip->BulkData.Realloc(SrcMip.BGRA.Num());
        FMemory::Memcpy(Dest,SrcMip.BGRA.GetData(),SrcMip.BGRA.Num());
        Mip->BulkData.Unlock();
    }

    NewTexture->UpdateResource();
    return NewTexture;
}

UTexture2D* LoadCrispUiTexture2DFallbackPng(const FString& Filename)
{
    FImage Image;
    if (!FImageUtils::LoadImage(*Filename, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
    {
        return nullptr;
    }
    Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);

    const int32 W0 = Image.SizeX;
    const int32 H0 = Image.SizeY;
    const int64 PixelCount0 = int64(W0) * int64(H0);
    TArray64<uint8> CurMip;
    CurMip.SetNumUninitialized(PixelCount0 * 4);
    FMemory::Memcpy(CurMip.GetData(), Image.RawData.GetData(), PixelCount0 * 4);

    bool bHasZeroAlpha = false;
    bool bHasNonZeroAlpha = false;
    for (int64 i = 0; i < PixelCount0; ++i)
    {
        const uint8 A = CurMip[i * 4 + 3];
        if (A == 0) bHasZeroAlpha = true;
        else bHasNonZeroAlpha = true;
        if (bHasZeroAlpha && bHasNonZeroAlpha) break;
    }

    if (bHasZeroAlpha && bHasNonZeroAlpha)
    {
        TArray64<uint8> NextBuf = CurMip;
        for (int32 Pass = 0; Pass < 2; ++Pass)
        {
            const uint8* Src = CurMip.GetData();
            uint8* Dst = NextBuf.GetData();
            for (int32 Y = 0; Y < H0; ++Y)
            {
                const int32 YMin = FMath::Max(0, Y - 1);
                const int32 YMax = FMath::Min(H0 - 1, Y + 1);
                for (int32 X = 0; X < W0; ++X)
                {
                    const int64 Idx = (int64(Y) * W0 + X) * 4;
                    if (Src[Idx + 3] != 0) continue;
                    const int32 XMin = FMath::Max(0, X - 1);
                    const int32 XMax = FMath::Min(W0 - 1, X + 1);
                    uint32 SumW = 0, SumB = 0, SumG = 0, SumR = 0;
                    for (int32 NY = YMin; NY <= YMax; ++NY)
                    {
                        for (int32 NX = XMin; NX <= XMax; ++NX)
                        {
                            const int64 NIdx = (int64(NY) * W0 + NX) * 4;
                            const uint32 W = Src[NIdx + 3];
                            if (W > 0)
                            {
                                SumW += W;
                                SumB += uint32(Src[NIdx + 0]) * W;
                                SumG += uint32(Src[NIdx + 1]) * W;
                                SumR += uint32(Src[NIdx + 2]) * W;
                            }
                            else if (Pass > 0 && (Src[NIdx + 0] | Src[NIdx + 1] | Src[NIdx + 2]) != 0)
                            {
                                SumW += 1;
                                SumB += Src[NIdx + 0];
                                SumG += Src[NIdx + 1];
                                SumR += Src[NIdx + 2];
                            }
                        }
                    }
                    if (SumW > 0)
                    {
                        Dst[Idx + 0] = uint8((SumB + SumW / 2) / SumW);
                        Dst[Idx + 1] = uint8((SumG + SumW / 2) / SumW);
                        Dst[Idx + 2] = uint8((SumR + SumW / 2) / SumW);
                    }
                }
            }
            CurMip = NextBuf;
        }
    }

    TArray<FDragonCrispUiMipData> BuiltMips;
    BuiltMips.Add({W0, H0, W0, H0, PF_B8G8R8A8, CurMip});

    int32 CurW = W0;
    int32 CurH = H0;
    while (CurW > 1 || CurH > 1)
    {
        const int32 NextW = FMath::Max(1, CurW >> 1);
        const int32 NextH = FMath::Max(1, CurH >> 1);
        TArray64<uint8> NextMip;
        NextMip.SetNumUninitialized(int64(NextW) * int64(NextH) * 4);
        const uint8* Src = CurMip.GetData();
        uint8* Dst = NextMip.GetData();

        for (int32 NY = 0; NY < NextH; ++NY)
        {
            const int32 Y0 = (CurH > 1) ? (NY * 2) : 0;
            const int32 Y1 = (CurH > 1) ? ((NY == NextH - 1) ? CurH : (NY * 2 + 2)) : 1;
            for (int32 NX = 0; NX < NextW; ++NX)
            {
                const int32 X0 = (CurW > 1) ? (NX * 2) : 0;
                const int32 X1 = (CurW > 1) ? ((NX == NextW - 1) ? CurW : (NX * 2 + 2)) : 1;
                uint32 SumA = 0, SumBA = 0, SumGA = 0, SumRA = 0;
                uint32 SumB = 0, SumG = 0, SumR = 0, Count = 0;
                for (int32 SY = Y0; SY < Y1; ++SY)
                {
                    for (int32 SX = X0; SX < X1; ++SX)
                    {
                        const int64 SIdx = (int64(SY) * CurW + SX) * 4;
                        const uint32 B = Src[SIdx + 0];
                        const uint32 G = Src[SIdx + 1];
                        const uint32 R = Src[SIdx + 2];
                        const uint32 A = Src[SIdx + 3];
                        SumA += A;
                        SumBA += B * A;
                        SumGA += G * A;
                        SumRA += R * A;
                        SumB += B;
                        SumG += G;
                        SumR += R;
                        ++Count;
                    }
                }
                const int64 DIdx = (int64(NY) * NextW + NX) * 4;
                Dst[DIdx + 3] = uint8((SumA + Count / 2) / Count);
                if (SumA > 0)
                {
                    Dst[DIdx + 0] = uint8((SumBA + SumA / 2) / SumA);
                    Dst[DIdx + 1] = uint8((SumGA + SumA / 2) / SumA);
                    Dst[DIdx + 2] = uint8((SumRA + SumA / 2) / SumA);
                }
                else
                {
                    Dst[DIdx + 0] = uint8((SumB + Count / 2) / Count);
                    Dst[DIdx + 1] = uint8((SumG + Count / 2) / Count);
                    Dst[DIdx + 2] = uint8((SumR + Count / 2) / Count);
                }
            }
        }

        if (NextW >= 64 && NextH >= 64)
        {
            TArray64<uint8> SharpMip = NextMip;
            const uint8* MSrc = NextMip.GetData();
            uint8* MDst = SharpMip.GetData();
            for (int32 Y = 0; Y < NextH; ++Y)
            {
                const int32 YM = FMath::Max(0, Y - 1);
                const int32 YP = FMath::Min(NextH - 1, Y + 1);
                for (int32 X = 0; X < NextW; ++X)
                {
                    const int64 CIdx = (int64(Y) * NextW + X) * 4;
                    if (MSrc[CIdx + 3] == 0) continue;
                    const int32 XM = FMath::Max(0, X - 1);
                    const int32 XP = FMath::Min(NextW - 1, X + 1);
                    for (int32 Ch = 0; Ch < 3; ++Ch)
                    {
                        int32 Sum = 0, WSum = 0;
                        int32 Lo = 255, Hi = 0;
                        for (int32 NY = YM; NY <= YP; ++NY)
                        {
                            for (int32 NX = XM; NX <= XP; ++NX)
                            {
                                const int64 NIdx = (int64(NY) * NextW + NX) * 4;
                                const int32 NA = MSrc[NIdx + 3];
                                if (NA == 0) continue;
                                const int32 V = MSrc[NIdx + Ch];
                                Sum += V * NA;
                                WSum += NA;
                                Lo = FMath::Min(Lo, V);
                                Hi = FMath::Max(Hi, V);
                            }
                        }
                        if (WSum > 0)
                        {
                            const float Avg = float(Sum) / float(WSum);
                            const float C = float(MSrc[CIdx + Ch]);
                            const int32 OutV = FMath::RoundToInt(C + 0.50f * (C - Avg));
                            MDst[CIdx + Ch] = uint8(FMath::Clamp(OutV, Lo, Hi));
                        }
                    }
                }
            }
            NextMip = MoveTemp(SharpMip);
        }

        BuiltMips.Add({NextW, NextH, NextW, NextH, PF_B8G8R8A8, NextMip});
        CurMip = MoveTemp(NextMip);
        CurW = NextW;
        CurH = NextH;
    }

    return CreateCrispTextureFromMips(BuiltMips);
}

UTexture2D* LoadCrispUiTexture2D(const FString& Filename, FIntPoint* OutLogicalSize = nullptr)
{
    const FString CmipPath=FPaths::ChangeExtension(Filename,TEXT("cmip"));
    TArray<uint8> Bytes;
    if(FFileHelper::LoadFileToArray(Bytes,*CmipPath))
    {
        TArray<FDragonCrispUiMipData> DecodedMips;
        FString Error;
        if(DragonDecodeCrispUiContainerBytes(Bytes,DecodedMips,Error))
        {
            if(OutLogicalSize && !DecodedMips.IsEmpty())
            {
                const int32 LW=DecodedMips[0].LogicalWidth>0?DecodedMips[0].LogicalWidth:DecodedMips[0].Width;
                const int32 LH=DecodedMips[0].LogicalHeight>0?DecodedMips[0].LogicalHeight:DecodedMips[0].Height;
                *OutLogicalSize=FIntPoint(LW,LH);
            }
            return CreateCrispTextureFromMips(DecodedMips);
        }
        UE_LOG(LogTemp,Warning,TEXT("Failed to decode prebaked UI container %s (%s), falling back to PNG"),*CmipPath,*Error);
    }
    UTexture2D* Fallback=LoadCrispUiTexture2DFallbackPng(Filename);
    if(OutLogicalSize && Fallback)*OutLogicalSize=FIntPoint(Fallback->GetSizeX(),Fallback->GetSizeY());
    return Fallback;
}
}

bool DragonDecodeCrispUiContainerBytes(TConstArrayView<uint8> Bytes,TArray<FDragonCrispUiMipData>& OutMips,FString& OutError)
{
    if(Bytes.Num()<32 || FMemory::Memcmp(Bytes.GetData(),"CMIP",4)!=0)
    {OutError=TEXT("Missing CMIP magic");return false;}
    const uint8* Raw=Bytes.GetData();
    const uint16 Version=ReadLE16(Raw+4);
    const uint8 FormatTag=Raw[6];
    const uint8 Flags=Raw[7];
    const int32 W0=ReadLE16(Raw+8);
    const int32 H0=ReadLE16(Raw+10);
    const int32 MipCount=ReadLE16(Raw+12);

    const bool bIsV1=(Version==1 && FormatTag==1 && (Flags==1 || Flags==2));
    // Batch 216: CMIP v2 supports 4px-aligned Oodle RDO BC7 hardware-compressed mip chains
    // with exact LogicalW/LogicalH stored at header bytes [16..19] for zero-stretch UV cropping.
    const bool bIsV2Bc7=(Version==2 && FormatTag==2 && Flags==0);
    if((!bIsV1 && !bIsV2Bc7) || W0<=0 || H0<=0 || MipCount<=0)
    {OutError=TEXT("Unsupported CMIP header version/format");return false;}
    if(bIsV2Bc7 && ((W0%4)!=0 || (H0%4)!=0))
    {OutError=TEXT("CMIP v2 BC7 base dimensions must be 4px aligned");return false;}

    int32 LogicalW=W0,LogicalH=H0;
    int64 DirStart=16;
    if(bIsV2Bc7)
    {
        if(Bytes.Num()<20){OutError=TEXT("Truncated CMIP v2 logical size header");return false;}
        LogicalW=ReadLE16(Raw+16);
        LogicalH=ReadLE16(Raw+18);
        if(LogicalW<=0 || LogicalW>W0 || LogicalH<=0 || LogicalH>H0)
        {OutError=TEXT("Invalid CMIP v2 logical dimensions");return false;}
        DirStart=20;
    }

    const int64 DirEnd=DirStart+int64(MipCount)*16;
    if(Bytes.Num()<DirEnd){OutError=TEXT("Truncated CMIP mip directory");return false;}

    struct FMipEntry
    {
        int32 W=0,H=0;
        int64 RawBytes=0,CompOffset=0,CompBytes=0;
    };
    TArray<FMipEntry> Dir;
    Dir.SetNumUninitialized(MipCount);
    for(int32 I=0;I<MipCount;++I)
    {
        const uint8* E=Raw+DirStart+I*16;
        Dir[I].W=ReadLE16(E+0);
        Dir[I].H=ReadLE16(E+2);
        Dir[I].RawBytes=ReadLE32(E+4);
        Dir[I].CompOffset=ReadLE32(E+8);
        Dir[I].CompBytes=ReadLE32(E+12);
        const int64 ExpectedBytes=bIsV2Bc7
            ? (int64(FMath::Max(1,(Dir[I].W+3)/4))*int64(FMath::Max(1,(Dir[I].H+3)/4))*16)
            : (int64(Dir[I].W)*int64(Dir[I].H)*4);
        if(Dir[I].W<=0 || Dir[I].H<=0 || Dir[I].RawBytes!=ExpectedBytes ||
           Dir[I].CompOffset<DirEnd || Dir[I].CompOffset+Dir[I].CompBytes>Bytes.Num())
        {OutError=TEXT("Invalid CMIP mip entry bounds");return false;}
    }

    OutMips.SetNum(MipCount);
    TAtomic<bool> bAllOk{true};
    ParallelFor(MipCount,[&](int32 I)
    {
        const FMipEntry& E=Dir[I];
        FDragonCrispUiMipData& DstMip=OutMips[I];
        DstMip.Width=E.W;
        DstMip.Height=E.H;
        DstMip.LogicalWidth=(I==0)?LogicalW:E.W;
        DstMip.LogicalHeight=(I==0)?LogicalH:E.H;
        DstMip.PixelFormat=bIsV2Bc7?PF_BC7:PF_B8G8R8A8;
        DstMip.BGRA.SetNumUninitialized(E.RawBytes);
        uint8* Buf=DstMip.BGRA.GetData();
        if(!FCompression::UncompressMemory(NAME_Zlib,Buf,E.RawBytes,Raw+E.CompOffset,E.CompBytes))
        {
            bAllOk.Store(false);
            return;
        }
        if(bIsV1)
        {
            if(Flags==1)
            {
                for(int64 K=4;K<E.RawBytes;++K)Buf[K]=uint8(Buf[K]+Buf[K-4]);
            }
            else if(Flags==2)
            {
                const int64 Stride=int64(E.W)*4;
                for(int64 X=4;X<Stride;++X)Buf[X]=uint8(Buf[X]+Buf[X-4]);
                for(int32 Y=1;Y<E.H;++Y)
                {
                    uint8* Cur=Buf+int64(Y)*Stride;
                    const uint8* Prev=Cur-Stride;
                    for(int64 X=0;X<FMath::Min<int64>(4,Stride);++X)Cur[X]=uint8(Cur[X]+Prev[X]);
                    for(int64 X=4;X<Stride;++X)Cur[X]=uint8(Cur[X]+PaethPredict(Cur[X-4],Prev[X],Prev[X-4]));
                }
            }
        }
    });

    if(!bAllOk.Load())
    {
        OutError=TEXT("CMIP zlib decompression failed");
        OutMips.Empty();
        return false;
    }
    return true;
}

UTexture2D* UDragonUiResources::LoadUiTextureCachedOrPrebaked(const FString& Filename, FIntPoint* OutLogicalSize)
{
    const FString CmipPath=FPaths::ConvertRelativePathToFull(FPaths::ChangeExtension(Filename,TEXT("cmip")));
    if(const TObjectPtr<UTexture2D>* Existing=CachedPortraitTextures.Find(CmipPath))
    {
        if(*Existing)
        {
            if(OutLogicalSize)
            {
                if(const FIntPoint* LS=CachedLogicalSizes.Find(CmipPath))*OutLogicalSize=*LS;
                else *OutLogicalSize=FIntPoint((*Existing)->GetSizeX(),(*Existing)->GetSizeY());
            }
            return Existing->Get();
        }
    }
    {
        FScopeLock Lock(&PredecodedMutex);
        if(TSharedPtr<TArray<FDragonCrispUiMipData>,ESPMode::ThreadSafe> Predecoded=PredecodedPortraits.FindRef(CmipPath))
        {
            if(UTexture2D* Created=CreateCrispTextureFromMips(*Predecoded))
            {
                const int32 LW=(!Predecoded->IsEmpty() && (*Predecoded)[0].LogicalWidth>0)?(*Predecoded)[0].LogicalWidth:Created->GetSizeX();
                const int32 LH=(!Predecoded->IsEmpty() && (*Predecoded)[0].LogicalHeight>0)?(*Predecoded)[0].LogicalHeight:Created->GetSizeY();
                CachedPortraitTextures.Add(CmipPath,Created);
                CachedLogicalSizes.Add(CmipPath,FIntPoint(LW,LH));
                if(OutLogicalSize)*OutLogicalSize=FIntPoint(LW,LH);
                return Created;
            }
        }
    }
    ++SyncPortraitCmipDecodeCount;
    FIntPoint LogicalSize(0,0);
    UTexture2D* Loaded=LoadCrispUiTexture2D(Filename,&LogicalSize);
    if(Loaded)
    {
        if(LogicalSize.X<=0 || LogicalSize.Y<=0)LogicalSize=FIntPoint(Loaded->GetSizeX(),Loaded->GetSizeY());
        CachedPortraitTextures.Add(CmipPath,Loaded);
        CachedLogicalSizes.Add(CmipPath,LogicalSize);
        if(OutLogicalSize)*OutLogicalSize=LogicalSize;
    }
    return Loaded;
}

void UDragonUiResources::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FString Text;FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/ui-text.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data);
    if(!Data)return;
    FString NumberText;TSharedPtr<FJsonObject> Numbers;TArray<uint8> Packed;
    const FString NumberDir=FPaths::ProjectContentDir()/TEXT("Remake/UI/BattleNumbers");
    if(FFileHelper::LoadFileToString(NumberText,*(NumberDir/TEXT("manifest.json")))&&
       FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NumberText),Numbers)&&
       FFileHelper::LoadFileToArray(Packed,*(NumberDir/TEXT("glyphs.zlib"))))
    {
        DamageGlyphBank.SetNumUninitialized(Numbers->GetIntegerField(TEXT("raw_bytes")));
        if(FCompression::UncompressMemory(NAME_Zlib,DamageGlyphBank.GetData(),DamageGlyphBank.Num(),Packed.GetData(),Packed.Num()))
        {
            for(int32 Size=78;Size<=117;++Size)
            {
                const auto Row=Numbers->GetObjectField(TEXT("sizes"))->GetObjectField(FString::FromInt(Size));
                DragonDamageRaster::Face Face;Face.Advance=Row->GetIntegerField(TEXT("advance"));Face.Baseline=Row->GetIntegerField(TEXT("baseline"));
                const auto& Glyphs=Row->GetArrayField(TEXT("glyphs"));
                bool Valid=Glyphs.Num()==10;
                for(int32 I=0;Valid&&I<10;++I)
                {
                    const auto G=Glyphs[I]->AsObject();auto& Out=Face.Glyphs[I];
                    Out.Offset=G->GetIntegerField(TEXT("offset"));Out.Width=G->GetIntegerField(TEXT("width"));Out.Height=G->GetIntegerField(TEXT("height"));
                    Out.X=G->GetIntegerField(TEXT("x"));Out.Y=G->GetIntegerField(TEXT("y"));
                    Valid=Out.Offset>=0&&Out.Width>0&&Out.Height>0&&Out.Offset+Out.Width*Out.Height*2<=DamageGlyphBank.Num();
                }
                if(!Valid){DamageFaces.Empty();break;}
                DamageFaces.Add(Face);
            }
        }
    }
    if(!DamageNumbersReady())UE_LOG(LogTemp,Error,TEXT("CC battle damage glyph bank is missing or invalid"));
    FString PortraitText;FFileHelper::LoadFileToString(PortraitText,*(FPaths::ProjectContentDir()/TEXT("Remake/UI/InfoPortraits/manifest.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PortraitText),PortraitManifest);
    FFileHelper::LoadFileToString(PortraitText,*(FPaths::ProjectContentDir()/TEXT("Remake/UI/DialoguePortraits/manifest.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PortraitText),DialogueManifest);
    FString ThemeText;TSharedPtr<FJsonObject> Theme;
    FFileHelper::LoadFileToString(ThemeText,*(FPaths::ProjectContentDir()/TEXT("Remake/UI/Theme/manifest.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ThemeText),Theme);
    if(Theme)for(const auto& Pair:Theme->GetObjectField(TEXT("files"))->Values)
    {
        const FString Name(*Pair.Key);
        auto* T=LoadCrispUiTexture2D(FPaths::ProjectContentDir()/TEXT("Remake/UI/Theme")/(Name+TEXT(".png")));
        if(!T)continue;
        Textures.Add(T);FSlateBrush B;B.SetResourceObject(T);B.ImageSize=FVector2D(T->GetSizeX(),T->GetSizeY());B.DrawAs=ESlateBrushDrawType::Image;
        Brushes.Add(TEXT("theme/")+Name,MoveTemp(B));
    }
    for(int32 I=0;I<4;++I)SystemPortraits.Add(LoadCrispUiTexture2D(FPaths::ProjectContentDir()/TEXT("Remake/UI/SystemPortrait")/FString::Printf(TEXT("%d.png"),I)));
    // Small common UI images are boot resources; chapter meshes are never loaded here.
    for(const auto& V:Data->GetArrayField(TEXT("commands")))
    {
        const FString Name=V->AsString();
        for(const FString State:{TEXT("normal"),TEXT("disabled"),TEXT("selected_1"),TEXT("selected_2"),TEXT("selected_3"),TEXT("selected_4")})
        {
            const FString Key=Name+TEXT("/")+State;
            auto* T=LoadCrispUiTexture2D(FPaths::ProjectContentDir()/TEXT("Remake/UI/cmd")/Name/(State+TEXT(".png")));
            if(!T)continue;
            Textures.Add(T);FSlateBrush B;B.SetResourceObject(T);B.ImageSize=FVector2D(T->GetSizeX(),T->GetSizeY());B.DrawAs=ESlateBrushDrawType::Image;
            Brushes.Add(Key,MoveTemp(B));
        }
    }
}

void UDragonUiResources::Deinitialize()
{
    {
        FScopeLock Lock(&PredecodedMutex);
        ++PrewarmGeneration;
        PredecodedPortraits.Empty();
        PendingPredecodePaths.Empty();
    }
    CachedPortraitTextures.Empty();
    PendingWarmCmipQueue.Empty();
    Super::Deinitialize();
}

const FSlateBrush* UDragonUiResources::DamageNumber(int32 Value,int32 Size,bool Healing)
{
    if(Value<=0||!DamageNumbersReady()||Size<78||Size>117)return nullptr;
    const FIntPoint Key(Healing?-Value:Value,Size);if(const auto* Cached=DamageBrushes.Find(Key))return Cached;
    // Batch 205: keep damage number textures persistent across battles up to a bounded 128-entry cap (~30 MB max)
    if(DamageBrushes.Num()>=128){DamageBrushes.Empty();DamageTextures.Empty();}
    auto Image=DragonDamageRaster::Render(DamageGlyphBank.GetData(),DamageFaces[Size-78],TCHAR_TO_UTF8(*FString::FromInt(Value)),Healing);
    for(size_t I=0;I<Image.RGBA.size();I+=4)Swap(Image.RGBA[I],Image.RGBA[I+2]);
    auto* Texture=UTexture2D::CreateTransient(Image.Width,Image.Height,PF_B8G8R8A8,NAME_None,
        TConstArrayView64<uint8>(Image.RGBA.data(),Image.RGBA.size()));
    if(!Texture)return nullptr;
    ++DamageTextureCreateCount;
    Texture->SRGB=true;Texture->Filter=TF_Bilinear;Texture->LODGroup=TEXTUREGROUP_UI;Texture->NeverStream=true;Texture->UpdateResource();
    DamageTextures.Add(Texture);FSlateBrush Brush;Brush.SetResourceObject(Texture);
    Brush.ImageSize=FVector2D(Image.Width,Image.Height);Brush.DrawAs=ESlateBrushDrawType::Image;
    return &DamageBrushes.Add(Key,MoveTemp(Brush));
}
void UDragonUiResources::ReleaseDamageNumbers(){DamageBrushes.Empty();DamageTextures.Empty();}

const FSlateBrush* UDragonUiResources::ThemeBrush(const FString& Name)const
{return Brushes.Find(TEXT("theme/")+Name);}
const FSlateBrush* UDragonUiResources::CommandLabelBrush(int32 Id)const
{
    if(!Data || !Data->GetArrayField(TEXT("commands")).IsValidIndex(Id))return nullptr;
    return ThemeBrush(TEXT("command_label_")+Data->GetArrayField(TEXT("commands"))[Id]->AsString());
}
const FSlateBrush* UDragonUiResources::CommandBrush(int32 Id,bool Enabled,bool Selected,int32 Frame)const
{
    if(!Data || !Data->GetArrayField(TEXT("commands")).IsValidIndex(Id))return nullptr;
    const FString Name=Data->GetArrayField(TEXT("commands"))[Id]->AsString();
    const FString State=!Enabled?TEXT("disabled"):Selected?FString::Printf(TEXT("selected_%d"),1+(Frame%4)):TEXT("normal");
    return Brushes.Find(Name+TEXT("/")+State);
}
FString UDragonUiResources::CommandLabel(int32 Id)const
{
    if(!Data || !Data->GetArrayField(TEXT("commands")).IsValidIndex(Id))return {};
    FString Label;Data->GetObjectField(TEXT("command_labels"))->TryGetStringField(Data->GetArrayField(TEXT("commands"))[Id]->AsString(),Label);return Label;
}
FString UDragonUiResources::String(int32 Id)const
{return Data && Data->GetArrayField(TEXT("strings")).IsValidIndex(Id)?Data->GetArrayField(TEXT("strings"))[Id]->AsString():FString();}
FString UDragonUiResources::ItemName(int32 Id)const
{FString S;if(Data)Data->GetObjectField(TEXT("items"))->TryGetStringField(FString::FromInt(Id),S);return S;}
FString UDragonUiResources::SpellName(int32 Id)const
{FString S;if(Data)Data->GetObjectField(TEXT("spells"))->TryGetStringField(FString::FromInt(Id),S);return S;}
FString UDragonUiResources::Tokens(const TArray<TSharedPtr<FJsonValue>>& Values)const
{
    FString Text;if(!Data)return Text;
    for(const auto& V:Values){const int32 Id=V->AsNumber();if(Id==65534){Text+=TEXT("\n");continue;}if(Id>=65532)continue;
        FString C;Text+=Data->GetObjectField(TEXT("glyphs"))->TryGetStringField(FString::FromInt(Id),C)?C:TEXT("□");}
    return Text;
}
UTexture2D* UDragonUiResources::SystemPortrait(int32 Frame)const
{return SystemPortraits.IsValidIndex(Frame)?SystemPortraits[Frame].Get():nullptr;}

FString UDragonUiResources::ReflowDialogue(const FString& Source)
{
    // CC StoryDirector::OpenPage: source 13-column lines become 23-column
    // widescreen lines. Do not drop the original third line below a two-line UI.
    TArray<FString> Lines;Source.ParseIntoArray(Lines,TEXT("\n"),false);FString Joined;
    for(int32 I=0;I<Lines.Num();++I)
    {if(I>0)while(Lines[I].StartsWith(TEXT("\u3000")))Lines[I].RightChopInline(1);Joined+=Lines[I];}
    const FString NoStart=TEXT("，。、！？』…）」：；");FString Result;int32 Col=0;
    for(TCHAR C:Joined)
    {if(Col>=23&&!NoStart.Contains(FString::Chr(C))){Result.AppendChar(TEXT('\n'));Col=0;}Result.AppendChar(C);++Col;}
    return Result;
}

void UDragonUiResources::PrepareInformationPortrait(int32 Form)
{
    if(Form==InformationForm)return;
    InformationForm=Form;InformationBrushes.Empty();InformationTextures.Empty();
    const TArray<TSharedPtr<FJsonValue>>* Frames=nullptr;
    if(!PortraitManifest || !PortraitManifest->GetObjectField(TEXT("forms"))->TryGetArrayField(FString::FromInt(Form),Frames))
    {UE_LOG(LogTemp,Warning,TEXT("No CC status portrait for form %d; no identity substitution"),Form);return;}
    for(const auto& Frame:*Frames)
    {
        auto* T=LoadUiTextureCachedOrPrebaked(FPaths::ProjectContentDir()/TEXT("Remake/UI/InfoPortraits")/Frame->AsString());
        if(!T)continue;
        InformationTextures.Add(T);FSlateBrush B;B.SetResourceObject(T);B.ImageSize=FVector2D(560.f,1000.f);B.DrawAs=ESlateBrushDrawType::Image;
        InformationBrushes.Add(MoveTemp(B));
    }
}
const FSlateBrush* UDragonUiResources::InformationPortrait(bool Closed)const
{return InformationBrushes.IsValidIndex(Closed?1:0)?&InformationBrushes[Closed?1:0]:nullptr;}

void UDragonUiResources::CollectDialoguePortraitPackagesForForms(TConstArrayView<int32> Forms,TArray<FSoftObjectPath>& OutPackages)const
{
    if(!DialogueManifest)return;
    const auto FormsObj=DialogueManifest->GetObjectField(TEXT("forms"));
    for(int32 Form:Forms)
    {
        const TSharedPtr<FJsonObject>* Portrait=nullptr;
        if(!FormsObj->TryGetObjectField(FString::FromInt(Form),Portrait))continue;
        for(const TCHAR* Side:{TEXT("L"),TEXT("R")})
        {
            const TArray<TSharedPtr<FJsonValue>>* Arr=nullptr;
            if(!(*Portrait)->TryGetArrayField(Side,Arr))continue;
            for(const auto& V:*Arr)
            {
                FString PkgPath;
                if(V->AsObject()->TryGetStringField(TEXT("package"),PkgPath))
                    OutPackages.AddUnique(FSoftObjectPath(PkgPath));
            }
        }
    }
}

void UDragonUiResources::PrewarmDialoguePortraitsForForms(TConstArrayView<int32> Forms)
{
    PrepareItemKindIcons();
    TArray<FString> CmipTargets;
    if(DialogueManifest)
    {
        const auto FormsObj=DialogueManifest->GetObjectField(TEXT("forms"));
        for(int32 Form:Forms)
        {
            const TSharedPtr<FJsonObject>* Portrait=nullptr;
            if(!FormsObj->TryGetObjectField(FString::FromInt(Form),Portrait))continue;
            for(const TCHAR* Side:{TEXT("L"),TEXT("R")})
            {
                const TArray<TSharedPtr<FJsonValue>>* Arr=nullptr;
                if(!(*Portrait)->TryGetArrayField(Side,Arr))continue;
                for(const auto& V:*Arr)
                {
                    FString RelFile;
                    if(V->AsObject()->TryGetStringField(TEXT("file"),RelFile))
                        CmipTargets.AddUnique(FPaths::ConvertRelativePathToFull(FPaths::ChangeExtension(FPaths::ProjectContentDir()/RelFile,TEXT("cmip"))));
                }
            }
        }
    }
    if(PortraitManifest)
    {
        const auto InfoFormsObj=PortraitManifest->GetObjectField(TEXT("forms"));
        for(int32 Form:Forms)
        {
            const TArray<TSharedPtr<FJsonValue>>* Frames=nullptr;
            if(!InfoFormsObj->TryGetArrayField(FString::FromInt(Form),Frames))continue;
            for(const auto& Frame:*Frames)
            {
                CmipTargets.AddUnique(FPaths::ConvertRelativePathToFull(
                    FPaths::ChangeExtension(FPaths::ProjectContentDir()/TEXT("Remake/UI/InfoPortraits")/Frame->AsString(),TEXT("cmip"))));
            }
        }
    }
    if(CmipTargets.Num()>256)CmipTargets.SetNum(256);
    for(const FString& TargetPath:CmipTargets)
    {
        if(!CachedPortraitTextures.Contains(TargetPath))
            PendingWarmCmipQueue.AddUnique(TargetPath);
    }

    TArray<FString> ToDecode;
    int32 Gen=0;
    {
        FScopeLock Lock(&PredecodedMutex);
        Gen=++PrewarmGeneration;
        for(const FString& Path:CmipTargets)
        {
            if(!CachedPortraitTextures.Contains(Path) && !PredecodedPortraits.Contains(Path) && !PendingPredecodePaths.Contains(Path))
            {
                PendingPredecodePaths.Add(Path);
                ToDecode.Add(Path);
            }
        }
    }
    if(ToDecode.IsEmpty())return;

    TWeakObjectPtr<UDragonUiResources> Weak(this);
    Async(EAsyncExecution::ThreadPool,[Weak,Gen,Paths=MoveTemp(ToDecode)]()
    {
        for(const FString& CmipPath:Paths)
        {
            TArray<uint8> Bytes;
            auto Mips=MakeShared<TArray<FDragonCrispUiMipData>,ESPMode::ThreadSafe>();
            FString Err;
            const bool bDecoded=FFileHelper::LoadFileToArray(Bytes,*CmipPath) && DragonDecodeCrispUiContainerBytes(Bytes,*Mips,Err);
            if(UDragonUiResources* Self=Weak.Get())
            {
                FScopeLock Lock(&Self->PredecodedMutex);
                Self->PendingPredecodePaths.Remove(CmipPath);
                if(bDecoded && Self->PrewarmGeneration==Gen && Self->PredecodedPortraits.Num()<320)
                    Self->PredecodedPortraits.Add(CmipPath,Mips);
            }
            else break;
        }
    });
}

bool UDragonUiResources::WarmCachedPortraitTextures(int32 MaxToCreate,bool bWaitAsync)
{
    if(bWaitAsync)
    {
        const double Deadline=FPlatformTime::Seconds()+5.0;
        for(;;)
        {
            bool bBusy=false;
            {
                FScopeLock Lock(&PredecodedMutex);
                bBusy=!PendingPredecodePaths.IsEmpty();
            }
            if(!bBusy || FPlatformTime::Seconds()>=Deadline)break;
            FPlatformProcess::SleepNoStats(0.002f);
        }
    }

    int32 CreatedCount=0;
    for(int32 Idx=0;Idx<PendingWarmCmipQueue.Num() && CreatedCount<MaxToCreate;)
    {
        const FString CmipPath=PendingWarmCmipQueue[Idx];
        if(const TObjectPtr<UTexture2D>* Existing=CachedPortraitTextures.Find(CmipPath); Existing && *Existing)
        {
            PendingWarmCmipQueue.RemoveAt(Idx,EAllowShrinking::No);
            continue;
        }
        TSharedPtr<TArray<FDragonCrispUiMipData>,ESPMode::ThreadSafe> Predecoded;
        bool bStillPending=false;
        {
            FScopeLock Lock(&PredecodedMutex);
            Predecoded=PredecodedPortraits.FindRef(CmipPath);
            bStillPending=PendingPredecodePaths.Contains(CmipPath);
        }
        if(Predecoded.IsValid())
        {
            if(UTexture2D* Created=CreateCrispTextureFromMips(*Predecoded))
            {
                CachedPortraitTextures.Add(CmipPath,Created);
                ++CreatedCount;
            }
            {
                FScopeLock Lock(&PredecodedMutex);
                PredecodedPortraits.Remove(CmipPath);
            }
            PendingWarmCmipQueue.RemoveAt(Idx,EAllowShrinking::No);
            continue;
        }
        if(!bStillPending)
        {
            PendingWarmCmipQueue.RemoveAt(Idx,EAllowShrinking::No);
            continue;
        }
        ++Idx;
    }

    bool bAnyPending=false;
    {
        FScopeLock Lock(&PredecodedMutex);
        bAnyPending=!PendingPredecodePaths.IsEmpty();
    }
    return PendingWarmCmipQueue.IsEmpty() && !bAnyPending;
}

void UDragonUiResources::EvictCachedPortraits()
{
    {
        FScopeLock Lock(&PredecodedMutex);
        ++PrewarmGeneration;
        PredecodedPortraits.Empty();
        PendingPredecodePaths.Empty();
    }
    PendingWarmCmipQueue.Empty();
    CachedPortraitTextures.Empty();
    CachedLogicalSizes.Empty();
    DialogueKey.Empty();
    DialogueTextures.Empty();
    InformationForm=-1;
    InformationTextures.Empty();
    InformationBrushes.Empty();
}

void UDragonUiResources::PrepareDialoguePortrait(int32 Form,bool Top)
{
    const FString Key=FString::Printf(TEXT("%d_%s"),Form,Top?TEXT("L"):TEXT("R"));
    if(Key==DialogueKey)return;
    DialogueKey=Key;DialogueTextures.Empty();
    if(Form<0)return;
    const TSharedPtr<FJsonObject>* Portrait=nullptr;
    if(!DialogueManifest || !DialogueManifest->GetObjectField(TEXT("forms"))->TryGetObjectField(FString::FromInt(Form),Portrait))
    {UE_LOG(LogTemp,Error,TEXT("Missing CC dialogue portrait for form %d"),Form);return;}
    for(const auto& V:(*Portrait)->GetArrayField(Top?TEXT("L"):TEXT("R")))
    {
        const auto Frame=V->AsObject();FString Path;UTexture2D* Texture=nullptr;
        if(Frame->TryGetStringField(TEXT("package"),Path))
        {
            if(const TObjectPtr<UTexture2D>* CachedPkg=CachedPortraitTextures.Find(Path); CachedPkg && *CachedPkg)
            {
                Texture=CachedPkg->Get();
            }
            else
            {
                Texture=Cast<UTexture2D>(FSoftObjectPath(Path).ResolveObject());
                if(!Texture){++SyncPortraitLoadObjectCount;Texture=LoadObject<UTexture2D>(nullptr,*Path);}
                if(Texture)
                {
                    Texture->Filter=TF_Trilinear;Texture->AddressX=TA_Clamp;Texture->AddressY=TA_Clamp;
                    CachedPortraitTextures.Add(Path,Texture);
                }
            }
        }
        else if(Frame->TryGetStringField(TEXT("file"),Path))Texture=LoadUiTextureCachedOrPrebaked(FPaths::ProjectContentDir()/Path);
        DialogueTextures.Add(Texture);
    }
}
UTexture2D* UDragonUiResources::DialoguePortrait(int32 Frame)const
{return DialogueTextures.IsValidIndex(Frame)?DialogueTextures[Frame].Get():nullptr;}

void UDragonUiResources::PrepareItemKindIcons()
{
    if(!TownManifest)
    {FString Text;FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/UI/Town/manifest.json")));
     FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),TownManifest);}
    if(!TownManifest)return;
    for(const FString Kind:{TEXT("weapon"),TEXT("armor"),TEXT("item")})
    {const auto Entry=TownManifest->GetObjectField(TEXT("entries"))->GetObjectField(TEXT("kind/")+Kind);LoadTownImage(Entry->GetStringField(TEXT("file")));}
}
void UDragonUiResources::PrepareTownResources(const TSharedPtr<FJsonObject>& Town)
{
    if(!TownManifest)
    {FString Text;FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/UI/Town/manifest.json")));
     FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),TownManifest);}
    if(!TownManifest||!Town)return;
    TSet<int32> Forms;for(const auto& V:Town->GetArrayField(TEXT("party")))Forms.Add(V->AsObject()->GetIntegerField(TEXT("form")));
    for(const auto& Pair:TownManifest->GetObjectField(TEXT("entries"))->Values)
    {
        const FString Key(*Pair.Key);if(Key.StartsWith(TEXT("promotion/")))continue;
        if(Key.StartsWith(TEXT("head/"))&&!Key.StartsWith(TEXT("head/border_")))
        {TArray<FString> Segments;Key.ParseIntoArray(Segments,TEXT("/"));if(!Forms.Contains(FCString::Atoi(*Segments[1])))continue;}
        int32 Form;
        if(Pair.Value->AsObject()->TryGetNumberField(TEXT("form"),Form)&&!Forms.Contains(Form))continue;
        const FString File=Pair.Value->AsObject()->GetStringField(TEXT("file"));
        LoadTownImage(File);
    }
}
const FSlateBrush* UDragonUiResources::TownBrush(const FString& Name)const
{
    const TSharedPtr<FJsonObject>* Entry=nullptr;
    if(!TownManifest||!TownManifest->GetObjectField(TEXT("entries"))->TryGetObjectField(Name,Entry))return nullptr;
    const FString File=(*Entry)->GetStringField(TEXT("file"));
    return File.StartsWith(TEXT("Remake/UI/Theme/"))?ThemeBrush(FPaths::GetBaseFilename(File)):TownFiles.Find(File);
}
void UDragonUiResources::LoadTownImage(const FString& File)
{
    if(File.StartsWith(TEXT("Remake/UI/Theme/"))||TownFiles.Contains(File))return;
    FIntPoint LogicalSize(0,0);
    auto* T=LoadUiTextureCachedOrPrebaked(FPaths::ProjectContentDir()/File,&LogicalSize);
    if(!T){UE_LOG(LogTemp,Error,TEXT("Missing CC town image: %s"),*File);return;}
    TownTextures.Add(T);
    const int32 TexW=FMath::Max(1,T->GetSizeX());
    const int32 TexH=FMath::Max(1,T->GetSizeY());
    const int32 EffW=(LogicalSize.X>0 && LogicalSize.X<=TexW)?LogicalSize.X:TexW;
    const int32 EffH=(LogicalSize.Y>0 && LogicalSize.Y<=TexH)?LogicalSize.Y:TexH;
    FSlateBrush B;
    B.SetResourceObject(T);
    B.ImageSize=FVector2D(EffW,EffH);
    B.DrawAs=ESlateBrushDrawType::Image;
    if(EffW<TexW || EffH<TexH)
    {
        B.SetUVRegion(FBox2D(FVector2D(0.0,0.0),FVector2D(double(EffW)/double(TexW),double(EffH)/double(TexH))));
    }
    TownFiles.Add(File,MoveTemp(B));
}
bool UDragonUiResources::PreparePromotionBand()
{
    if(PromotionMaterial)return true;
    if(!TownManifest)return false;
    auto* Base=Cast<UMaterialInterface>(FSoftObjectPath(TownManifest->GetObjectField(TEXT("promotion"))->GetStringField(TEXT("material"))).ResolveObject());
    if(!Base)return false;
    PromotionMaterial=UMaterialInstanceDynamic::Create(Base,this);PromotionBandBrush.SetResourceObject(PromotionMaterial);
    PromotionBandBrush.ImageSize=FVector2D(1920,600);PromotionBandBrush.DrawAs=ESlateBrushDrawType::Image;
    UpdatePromotionBand(0,1);return true;
}
bool UDragonUiResources::PreparePromotionResources(int32 OldForm,int32 NewForm)
{
    if(!TownManifest||!PreparePromotionBand())return false;
    for(const auto& Pair:TownManifest->GetObjectField(TEXT("entries"))->Values)
    {
        if(!FString(*Pair.Key).StartsWith(TEXT("promotion/")))continue;int32 Form;
        if(Pair.Value->AsObject()->TryGetNumberField(TEXT("form"),Form)&&Form!=OldForm&&Form!=NewForm)continue;
        LoadTownImage(Pair.Value->AsObject()->GetStringField(TEXT("file")));
    }
    PrepareDialoguePortrait(NewForm,false);
    for(int32 Form:{OldForm,NewForm})for(int32 Closed:{0,1})if(!TownBrush(FString::Printf(TEXT("promotion/bust/%d/%d"),Form,Closed)))return false;
    return DialoguePortrait(0)!=nullptr;
}
bool UDragonUiResources::ValidatePromotionBand(FString& Error)const
{
    const auto* Material=PromotionMaterial?PromotionMaterial->GetMaterial():nullptr;
    const auto* Resource=Material?Material->GetMaterialResource(GMaxRHIShaderPlatform):nullptr;
#if WITH_EDITOR
    if(Resource&&!Resource->GetCompileErrors().IsEmpty())
    {Error=TEXT("轉職光帶 Shader 編譯失敗：")+FString::Join(Resource->GetCompileErrors(),TEXT("; "));return false;}
#endif
    const auto* Map=Resource?Resource->GetGameThreadShaderMap():nullptr;
    static FShaderPlatformCachedIniValue<int32> Mode(TEXT("slate.MaterialShaderMode"));
    const TCHAR* Pixel=Mode.Get(GMaxRHIShaderPlatform)==2?TEXT("TSlateMaterialShaderPSDynamic"):TEXT("TSlateMaterialShaderPSDefault");
    const bool Valid=Map&&Map->IsValidForRendering();
    const bool HasVertex=Valid&&Map->GetContent()->HasShader(FHashedName(TEXT("TSlateMaterialShaderVSfalse")),0);
    const bool HasPixel=Valid&&Map->GetContent()->HasShader(FHashedName(Pixel),0);
    if(!HasVertex||!HasPixel)
    {Error=FString::Printf(TEXT("轉職光帶 Slate Shader 未完整載入（resource=%d map=%d VS=%d PS=%d）"),Resource!=nullptr,Valid,HasVertex,HasPixel);return false;}
    return true;
}
void UDragonUiResources::UpdatePromotionBand(double Time,double Open)
{if(PromotionMaterial){PromotionMaterial->SetScalarParameterValue(TEXT("T"),Time);PromotionMaterial->SetScalarParameterValue(TEXT("Open"),Open);}}
const FSlateBrush* UDragonUiResources::PromotionBand()const{return PromotionMaterial?&PromotionBandBrush:nullptr;}
const TArray<TSharedPtr<FJsonValue>>& UDragonUiResources::PromotionStars()const
{return TownManifest->GetObjectField(TEXT("promotion"))->GetArrayField(TEXT("stars"));}
void UDragonUiResources::ReleaseTownResources(){TownFiles.Empty();TownTextures.Empty();PromotionBandBrush.SetResourceObject(nullptr);PromotionMaterial=nullptr;}
