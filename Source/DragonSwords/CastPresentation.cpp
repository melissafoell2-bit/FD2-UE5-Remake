#include "CastPresentation.h"
#include "Dom/JsonObject.h"

int32 FDragonCastPresentation::SelectPrimary(const TArray<FDragonCastTarget>& Targets)
{
    const FDragonCastTarget* Best=nullptr;
    for(const auto& Target:Targets)
        if(!Best||(Target.bBoss&&!Best->bBoss)||(Target.bBoss==Best->bBoss&&Target.Level>Best->Level))Best=&Target;
    // Equal boss status and level retain the original target order. No RNG draw.
    return Best?Best->Slot:-1;
}
bool FDragonCastPresentation::Begin(uint64 Action,int32 InSpell,const TArray<FDragonCastTarget>& SourceTargets,bool bRequiresMap)
{
    if(!Action||Action==ActionId||InSpell<0||SourceTargets.IsEmpty())return false;
    if(ActionId&&(!bSourceFinished||!bMapShown))return false;
    TSet<int32> Seen;for(const auto& T:SourceTargets){if(T.Slot<0||Seen.Contains(T.Slot))return false;Seen.Add(T.Slot);}
    ActionId=Action;Spell=InSpell;Targets=SourceTargets;Passes.Empty();Primary=SelectPrimary(Targets);
    bSourceFinished=bCloseupShown=bMapShown=false;bMapRequired=bRequiresMap;return true;
}
void FDragonCastPresentation::ObserveHp(int32 Slot,int64 CommittedHp)
{for(auto& T:Targets)if(T.Slot==Slot){T.HpAfter=CommittedHp;return;}}
const FDragonCastTarget* FDragonCastPresentation::Find(int32 Slot)const
{return Targets.FindByPredicate([Slot](const auto& T){return T.Slot==Slot;});}

bool FDragonCastPresentation::CommitSource(const TArray<TSharedPtr<FJsonValue>>& Receipts,FString& Error)
{
    // Validate the complete original list before changing any presentation
    // state. A partial snapshot, duplicate slot or wrong action cannot leak a
    // partially displayed area hit. Original target order stays untouched.
    if(!IsActive()||Receipts.Num()!=Targets.Num())
    {Error=TEXT("原版法術回執數量與有效目標不符");return false;}
    TArray<TSharedPtr<FJsonObject>> Checked;
    for(int32 I=0;I<Targets.Num();++I)
    {
        const auto R=Receipts[I]->AsObject();const auto& T=Targets[I];
        double Slot=-1,Ordinal=-1,Before=0,After=0;bool Complete=false,Miss=false;
        const TArray<TSharedPtr<FJsonValue>>* Hits=nullptr;
        if(!R||!R->TryGetNumberField(TEXT("target"),Slot)||Slot!=T.Slot||
           !R->TryGetNumberField(TEXT("target_ordinal"),Ordinal)||Ordinal!=I||
           !R->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R->TryGetNumberField(TEXT("hp_before"),Before)||Before!=T.HpBefore||
           !R->TryGetNumberField(TEXT("hp_after"),After)||!FMath::IsFinite(After)||
           !R->TryGetBoolField(TEXT("miss"),Miss)||!R->TryGetArrayField(TEXT("hits"),Hits))
        {Error=TEXT("原版法術回執未完成或目標次序不符");return false;}
        if(bSourceFinished&&(!T.SourceReceipt||!FJsonValue::CompareEqual(FJsonValueObject(T.SourceReceipt),FJsonValueObject(R))))
        {Error=TEXT("同一次施法的已提交回執發生變更");return false;}
        Checked.Add(R);
    }
    if(bSourceFinished)return true;
    for(int32 I=0;I<Targets.Num();++I)
    {
        auto& T=Targets[I];T.SourceReceipt=Checked[I];
        T.HpAfter=Checked[I]->GetNumberField(TEXT("hp_after"));T.bMiss=Checked[I]->GetBoolField(TEXT("miss"));
    }
    bSourceFinished=true;return true;
}

bool FDragonCastPresentation::CommitSourceGroups(const TArray<TSharedPtr<FJsonValue>>& Groups,FString& Error)
{
    if(!IsActive()||Groups.IsEmpty())
    {Error=TEXT("原版召喚回執分組為空");return false;}
    TArray<int64> RunningHp;RunningHp.SetNum(Targets.Num());
    for(int32 I=0;I<Targets.Num();++I)RunningHp[I]=Targets[I].HpBefore;
    TArray<FDragonCastPass> CheckedPasses;CheckedPasses.Reserve(Groups.Num());
    for(int32 G=0;G<Groups.Num();++G)
    {
        const auto GroupObj=Groups[G]?Groups[G]->AsObject():nullptr;
        double SubSpell=-1;const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
        if(!GroupObj||!GroupObj->TryGetNumberField(TEXT("spell"),SubSpell)||SubSpell<0||
           !GroupObj->TryGetArrayField(TEXT("target_receipts"),Rows)||Rows->Num()!=Targets.Num())
        {Error=TEXT("原版召喚分組回執數量與有效目標不符");return false;}
        FDragonCastPass Pass;Pass.SpellId=int32(SubSpell);Pass.Targets=Targets;
        for(int32 I=0;I<Targets.Num();++I)
        {
            const auto R=(*Rows)[I]?(*Rows)[I]->AsObject():nullptr;
            const auto& T=Targets[I];
            double Slot=-1,Ordinal=-1,Before=0,After=0;bool Complete=false,Miss=false;
            const TArray<TSharedPtr<FJsonValue>>* Hits=nullptr;
            if(!R||!R->TryGetNumberField(TEXT("target"),Slot)||Slot!=T.Slot||
               !R->TryGetNumberField(TEXT("target_ordinal"),Ordinal)||Ordinal!=I||
               !R->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
               !R->TryGetNumberField(TEXT("hp_before"),Before)||int64(Before)!=RunningHp[I]||
               !R->TryGetNumberField(TEXT("hp_after"),After)||!FMath::IsFinite(After)||
               !R->TryGetBoolField(TEXT("miss"),Miss)||!R->TryGetArrayField(TEXT("hits"),Hits))
            {Error=TEXT("原版召喚分組回執未完成或鏈式HP次序不符");return false;}
            if(bSourceFinished)
            {
                if(!Passes.IsValidIndex(G)||Passes[G].SpellId!=Pass.SpellId||!Passes[G].Targets.IsValidIndex(I)||
                   !Passes[G].Targets[I].SourceReceipt||
                   !FJsonValue::CompareEqual(FJsonValueObject(Passes[G].Targets[I].SourceReceipt),FJsonValueObject(R)))
                {Error=TEXT("同一次召喚的已提交分組回執發生變更");return false;}
            }
            Pass.Targets[I].HpBefore=RunningHp[I];
            Pass.Targets[I].HpAfter=int64(After);
            Pass.Targets[I].bMiss=Miss;
            Pass.Targets[I].SourceReceipt=R;
            RunningHp[I]=int64(After);
        }
        CheckedPasses.Add(MoveTemp(Pass));
    }
    if(bSourceFinished)
    {
        if(Passes.Num()!=CheckedPasses.Num()){Error=TEXT("同一次召喚的已提交分組數量發生變更");return false;}
        return true;
    }
    Passes=MoveTemp(CheckedPasses);
    for(int32 I=0;I<Targets.Num();++I)
    {
        Targets[I].HpAfter=RunningHp[I];
        Targets[I].bMiss=Passes[0].Targets[I].bMiss;
        Targets[I].SourceReceipt=Passes[0].Targets[I].SourceReceipt;
    }
    bSourceFinished=true;return true;
}

TSharedRef<FJsonObject> FDragonCastPresentation::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("serial"),double(ActionId));
    O->SetNumberField(TEXT("spell"),Spell);O->SetNumberField(TEXT("primary"),Primary);
    O->SetBoolField(TEXT("source_finished"),bSourceFinished);O->SetBoolField(TEXT("closeup_shown"),bCloseupShown);
    O->SetBoolField(TEXT("map_consumed"),bMapShown);O->SetBoolField(TEXT("map_required"),bMapRequired);TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& T:Targets)
    {
        auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("slot"),T.Slot);R->SetNumberField(TEXT("level"),T.Level);
        R->SetNumberField(TEXT("hp_before"),T.HpBefore);R->SetNumberField(TEXT("hp_after"),T.HpAfter);
        R->SetBoolField(TEXT("boss"),T.bBoss);R->SetBoolField(TEXT("miss"),T.bMiss);
        if(T.SourceReceipt)R->SetObjectField(TEXT("source_receipt"),T.SourceReceipt);
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    O->SetArrayField(TEXT("targets"),Rows);
    TArray<TSharedPtr<FJsonValue>> PassRows;
    for(const auto& P:Passes)
    {
        auto PO=MakeShared<FJsonObject>();PO->SetNumberField(TEXT("spell"),P.SpellId);
        TArray<TSharedPtr<FJsonValue>> PRows;
        for(const auto& T:P.Targets)
        {
            auto TR=MakeShared<FJsonObject>();TR->SetNumberField(TEXT("slot"),T.Slot);
            TR->SetNumberField(TEXT("hp_before"),T.HpBefore);TR->SetNumberField(TEXT("hp_after"),T.HpAfter);
            TR->SetBoolField(TEXT("miss"),T.bMiss);
            if(T.SourceReceipt)TR->SetObjectField(TEXT("source_receipt"),T.SourceReceipt);
            PRows.Add(MakeShared<FJsonValueObject>(TR));
        }
        PO->SetArrayField(TEXT("targets"),PRows);
        PassRows.Add(MakeShared<FJsonValueObject>(PO));
    }
    O->SetArrayField(TEXT("passes"),PassRows);
    return O;
}
bool FDragonCastPresentation::MarkCloseupShown()
{if(!ActionId||bCloseupShown)return false;bCloseupShown=true;return true;}
TArray<FDragonCastTarget> FDragonCastPresentation::ConsumeMapResults()
{
    TArray<FDragonCastTarget> Out;if(!ActionId||!bSourceFinished||bMapShown)return Out;
    bMapShown=true;
    // Both views consume the same committed receipt. The primary is also
    // displayed on the map; displaying it again never reapplies its effect.
    Out=Targets;
    return Out;
}
