#pragma once
#include "CoreMinimal.h"
#include "Fd2Core.h"
// Owns an immutable view of one already-committed original whole-camp pass.
// The original event queue remains untouched and is drained by its usual owner.
struct FFd2PoisonTargetReceipt
{
    fd2::Unit Before;
    fd2::Number HpAfter=0,DisplayAmount=0;
    bool AliveAfter=false;
};
class FFd2DosPoisonReceipt
{
public:
    bool Capture(const fd2::GameState& Before,const fd2::GameState& After,FString& Error);
    bool Acknowledge(uint64 Id,FString& Error);
    bool Active()const{return Serial!=0&&!bConsumed;}
    void Reset(){Targets.Reset();bConsumed=true;}
    TSharedRef<FJsonObject> Diagnostics()const;
    const TArray<FFd2PoisonTargetReceipt>& Results()const{return Targets;}
    uint64 Id()const{return Serial;}
private:
    uint64 Serial=0;
    int32 Turn=0,Camp=0,Chapter=0;
    uint16 RngBefore=0,RngAfter=0;
    bool bConsumed=true;
    TArray<FFd2PoisonTargetReceipt> Targets;
};
