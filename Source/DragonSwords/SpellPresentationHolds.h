#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// CC's native skeletal sections stop at a game-frame pose, use a 0.001
// play rate during that hold, then resume at its original pose offset.
// These are display clocks only: effect/audio/camera film time keeps moving.
inline double DragonSpellPoseSeconds(const TSharedPtr<FJsonObject>& Definition,double FilmSeconds)
{
    const TArray<TSharedPtr<FJsonValue>>* Holds=nullptr;
    if(!Definition->TryGetArrayField(TEXT("pose_holds"),Holds))return FilmSeconds;
    const double Fps=Definition->GetNumberField(TEXT("fps"));
    const double FilmFrame=FilmSeconds*Fps;double Added=0;
    for(const auto& Value:*Holds)
    {
        const auto& H=Value->AsArray();
        const double Game=H[0]->AsNumber(),Length=H[1]->AsNumber(),Rate=H[2]->AsNumber();
        const double Start=Game+Added;
        if(FilmFrame<Start)break;
        if(FilmFrame<Start+Length)return (Game+(FilmFrame-Start)*Rate)/Fps;
        Added+=Length;
    }
    return (FilmFrame-Added)/Fps;
}

// The exact hold frame maps to its first film frame, as in CC W(g).
inline double DragonSpellFilmSeconds(const TSharedPtr<FJsonObject>& Definition,double PoseSeconds)
{
    const TArray<TSharedPtr<FJsonValue>>* Holds=nullptr;
    if(!Definition->TryGetArrayField(TEXT("pose_holds"),Holds))return PoseSeconds;
    const double Fps=Definition->GetNumberField(TEXT("fps"));
    const double GameFrame=PoseSeconds*Fps;double Added=0;
    for(const auto& Value:*Holds)
    {
        const auto& H=Value->AsArray();
        if(H[0]->AsNumber()<GameFrame)Added+=H[1]->AsNumber();
    }
    return (GameFrame+Added)/Fps;
}

inline bool DragonValidateSpellHolds(const TSharedPtr<FJsonObject>& Definition)
{
    const TArray<TSharedPtr<FJsonValue>>* Holds=nullptr;
    if(!Definition->HasField(TEXT("pose_holds")))return true;
    if(!Definition->TryGetArrayField(TEXT("pose_holds"),Holds))return false;
    double Fps=0;
    if(!Definition->TryGetNumberField(TEXT("fps"),Fps)||!FMath::IsFinite(Fps)||Fps<=0)return false;
    double Previous=-1;
    for(const auto& Value:*Holds)
    {
        const TArray<TSharedPtr<FJsonValue>>* H=nullptr;
        if(!Value->TryGetArray(H)||H->Num()!=3)return false;
        double Frame=0,Length=0,Rate=0;
        if(!(*H)[0]->TryGetNumber(Frame)||!(*H)[1]->TryGetNumber(Length)||!(*H)[2]->TryGetNumber(Rate)||
           !FMath::IsFinite(Frame)||!FMath::IsFinite(Length)||!FMath::IsFinite(Rate)||
           Frame<=Previous||Frame<0||Length<=0||Rate<0||Rate>1)return false;
        Previous=Frame;
    }
    return true;
}
