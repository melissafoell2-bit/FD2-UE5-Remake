#pragma once
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceRuntime.h"

// 2351D defeat branch ->205A4 ->23532/234F9. This leaf ends at the
// original1CFDC title entry; the opening/title program owns what follows.
struct FFd2GameOverHost
{
    // Original230BF, at the source caller's exact clock. Story owns1A11,
    // E902 and playback; a failed request cannot advance this continuation.
    TFunction<bool(int32,int32,double,FString&)> RequestMusic;
};

enum class EFd2GameOverWrite : uint8 { Palette, Clear, Image0, Image1 };

class FFd2DosGameOver
{
public:
    bool Begin(fd2::Game& Game,fd2::SourceRuntimeContext& Source,FFd2DosAssets& Assets,
               const FFd2IndexedCanvas& CurrentScreen,const TArray<FColor>& SourceBasePalette,
               double SourceSeconds,FFd2GameOverHost Host,FString& Error);
    bool Advance(double DeltaSeconds,FString& Error);
    void Render(FFd2IndexedCanvas& Out) const;
    void Reset();
    bool Active() const { return Stage!=EStage::Idle && Stage!=EStage::Finished; }
    bool Finished() const { return Stage==EStage::Finished; }
    double SourceSeconds() const { return Clock; }
    uint32 SourcePc() const { return Pc; }
    int32 PaletteLevel() const { return Level; }
    bool ArchiveAlive() const { return LocalArchive.Num()!=0; }
    double ArchiveLoadedAt() const { return LoadedAt; }
    double ArchiveFreedAt() const { return FreedAt; }
    FString StateJson() const;
    void SetFrameObserver(TFunction<void(EFd2GameOverWrite,double,const FFd2IndexedCanvas&)> Observer)
    { FrameObserver=MoveTemp(Observer); }
private:
    enum class EStage : uint8 { Idle, WaitBeforeFade, FadeOut, FadeIn, WaitFirst, WaitSecond, Finished };
    EStage Stage=EStage::Idle;
    fd2::SourceRuntimeContext* Context=nullptr;
    FFd2IndexedCanvas Frame;
    TArray<FColor> BasePalette;
    TArray<uint8> PreparedArchive,LocalArchive;
    const FFd2IndexedImage* Parts[2]={nullptr,nullptr};
    FIntPoint Positions[2];
    int32 BankBytes=0,Level=-1;
    bool Visible=false;
    double Clock=0.,NextBoundary=0.,LoadedAt=-1.,FreedAt=-1.;
    uint32 Pc=0;
    FFd2GameOverHost Host;
    TFunction<void(EFd2GameOverWrite,double,const FFd2IndexedCanvas&)> FrameObserver;
    bool LoadParts(FFd2DosAssets& Assets,FString& Error);
    bool Write(uint32 Address,unsigned Width,uint32 Value,FString& Error);
    bool WaitBios(int32 Ticks,EStage Waiting,uint32 SourcePc,FString& Error);
    void WritePalette(int32 Subtract);
    void Observe(EFd2GameOverWrite Kind);
    bool CompleteBoundary(FString& Error);
};
