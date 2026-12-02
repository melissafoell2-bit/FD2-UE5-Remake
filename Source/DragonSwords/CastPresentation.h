#pragma once
#include "CoreMinimal.h"

struct FDragonCastTarget
{
    int32 Slot=-1;
    int64 Level=0,HpBefore=0,HpAfter=0;
    bool bBoss=false;
    bool bMiss=false;
    TSharedPtr<FJsonObject> Unit;
    TSharedPtr<FJsonObject> SourceReceipt;
};

struct FDragonCastPass
{
    int32 SpellId=-1;
    TArray<FDragonCastTarget> Targets;
};

// A read-only presentation receipt. No Game reference, damage formula, RNG,
// HP setter, Cast, PrepareSpellTarget or AdvanceSpellHit exists in this layer.
class FDragonCastPresentation
{
public:
    bool Begin(uint64 Action,int32 Spell,const TArray<FDragonCastTarget>& SourceTargets,bool bRequiresMap=false);
    bool CommitSource(const TArray<TSharedPtr<FJsonValue>>& Receipts,FString& Error);
    bool CommitSourceGroups(const TArray<TSharedPtr<FJsonValue>>& Groups,FString& Error);
    void ObserveHp(int32 Slot,int64 CommittedHp);
    void FinishSource(){bSourceFinished=true;}
    bool MarkCloseupShown();
    TArray<FDragonCastTarget> ConsumeMapResults();
    void Reset(){*this=FDragonCastPresentation();}
    bool IsActive()const{return ActionId!=0;}
    bool SourceFinished()const{return bSourceFinished;}
    bool MapConsumed()const{return bMapShown;}
    bool RequiresMap()const{return bMapRequired;}
    bool NeedsMapPlayback()const{return IsActive()&&bMapRequired&&bSourceFinished&&!bMapShown;}
    static bool HasAreaPresentation(int32 Area,bool bLine){return Area>0||bLine;}
    int32 PrimarySlot()const{return Primary;}
    int32 SpellId()const{return Spell;}
    uint64 Id()const{return ActionId;}
    const TArray<FDragonCastTarget>& Results()const{return Targets;}
    const TArray<FDragonCastPass>& GroupResults()const{return Passes;}
    const FDragonCastTarget* Find(int32 Slot)const;
    TSharedRef<FJsonObject> Diagnostics()const;
    static int32 SelectPrimary(const TArray<FDragonCastTarget>& Targets);
private:
    uint64 ActionId=0;
    int32 Spell=-1,Primary=-1;
    bool bSourceFinished=false,bCloseupShown=false,bMapShown=false,bMapRequired=false;
    TArray<FDragonCastTarget> Targets;
    TArray<FDragonCastPass> Passes;
};
