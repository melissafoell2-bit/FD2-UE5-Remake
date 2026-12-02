#pragma once
#include "CoreMinimal.h"

struct FDragonAttackChoice
{
    FString Id=TEXT("A"),Clip=TEXT("attack"),VfxKey=TEXT("default"),AudioKey;
    TSharedPtr<class FJsonObject> Profile;
};

// One visual draw per source physical action, shared by pose, VFX and SFX.
// This stream is separate from both combat rules and camera selection.
class FDragonAttackVariantPolicy
{
public:
    void SetSeed(int32 Seed){Random.Initialize(Seed);Draws=0;}
    bool Select(int32 Form,const TSharedPtr<FJsonObject>& Art,FDragonAttackChoice& Choice,FString& Error);
    uint64 DrawCount()const{return Draws;}
    static bool Validate(const TSharedPtr<FJsonObject>& Art,FString& Error);
private:
    FRandomStream Random{0x4154544B};
    uint64 Draws=0;
};
