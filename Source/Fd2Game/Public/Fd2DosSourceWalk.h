#pragma once

#include "CoreMinimal.h"
#include "Fd2SourceRuntime.h"

// Presentation for the existing source path. Context owns route selection and
// cell/event commits; this object neither chooses a route nor submits an action.
struct FFd2DosSourceWalkView
{
    bool Active=false;
    int32 RuntimeSlot=-1,Direction=0,Phase=0;
    FIntPoint ActorCell=FIntPoint::ZeroValue,CameraCell=FIntPoint::ZeroValue;
    FIntPoint ActorPixelOffset=FIntPoint::ZeroValue,CameraPixelOffset=FIntPoint::ZeroValue;
    double SourceSeconds=0.;
};

struct FFd2DosSourceWalkCallbacks
{
    TFunction<void(double)> AdvanceIconClock;
    TFunction<void(double)> ObservePaletteCycle;
    TFunction<void(double)> ObserveSpriteClock; // FEF1 -> FF28 original shared3A04 clock
    TFunction<void(int32,int32)> PlaySourceSound;
    TFunction<void(const FFd2DosSourceWalkView&)> PrepareFrame; // actual F636, before FEF1/FF28
    TFunction<void(const FFd2DosSourceWalkView&)> PresentFrame; // actual F5F8 boundary
    TFunction<bool(fd2::Cell,FString&)> CommitCell; // expected next Context route cell, then original1118C
};

class FFd2DosSourceWalk
{
public:
    bool Begin(fd2::SourceRuntimeContext& Context,fd2::Game& Game,int32 Slot,
               const std::vector<fd2::Cell>& SourcePath,const TArray<uint8>& SoundGroups,
               double SourceSeconds,FFd2DosSourceWalkCallbacks Callbacks,FString& Error);
    bool Advance(double SourceSeconds,FString& Error);
    const FFd2DosSourceWalkView& View() const{return Current;}
    void Reset();

private:
    bool Read(uint32 Address,uint32& Value,FString& Error) const;
    void Write(uint32 Address,uint32 Value);
    bool BeginCell(FString& Error);
    bool DrawPhase(FString& Error);
    bool CommitCell(FString& Error);
    bool PlayStepSound(FString& Error);
    static int32 BiosWord(double Seconds);
    fd2::SourceRuntimeContext* Source=nullptr;
    fd2::Game* Core=nullptr;
    std::vector<fd2::Cell> Route;
    TArray<uint8> WalkSoundGroups;
    FFd2DosSourceWalkCallbacks Host;
    FFd2DosSourceWalkView Current;
    FIntPoint CameraStep=FIntPoint::ZeroValue,CellStep=FIntPoint::ZeroValue;
    std::size_t RouteIndex=0;
    double WaitEndSeconds=0.;
};
