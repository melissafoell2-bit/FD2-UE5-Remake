#include "DragonGameInstance.h"
#include "DragonResidencySubsystem.h"
#include "Dom/JsonObject.h"
TSharedPtr<FJsonObject> UDragonGameInstance::TurnPoisonData()const
{
    const auto Spell=GlobalSpellData(26);const TSharedPtr<FJsonObject>* Data=nullptr;
    return Spell&&Spell->TryGetObjectField(TEXT("turn_poison"),Data)?*Data:nullptr;
}
bool UDragonGameInstance::WantsExternalPoisonPresentation()const{return TurnPoisonData().IsValid();}
void UDragonGameInstance::OnExternalPoisonReady()
{
    SetRulesPaused(true);const auto Receipt=OriginalPoisonReceipt();
    if(bMapCastPlaying||bTurnPoisonPlaying||!Receipt->GetBoolField(TEXT("active")))
    {FlowError=TEXT("回合毒傷與未完成呈現衝突");return;}
    PoisonSerial=Receipt->GetNumberField(TEXT("serial"));PoisonTargets.Reset();
    for(const auto& V:Receipt->GetArrayField(TEXT("targets")))
    {
        const auto R=V->AsObject();FDragonCastTarget T;T.Slot=R->GetIntegerField(TEXT("slot"));
        T.Unit=R->GetObjectField(TEXT("before_unit"));T.SourceReceipt=R;
        T.HpBefore=FCString::Atoi64(*R->GetStringField(TEXT("hp_before_exact")));T.HpAfter=FCString::Atoi64(*R->GetStringField(TEXT("hp_after_exact")));PoisonTargets.Add(T);
    }
    if(PoisonTargets.IsEmpty()){FlowError=TEXT("回合毒傷缺少已結算目標");return;}
    bTurnPoisonPlaying=true;TArray<FSoftObjectPath> Assets;
    for(const auto& V:TurnPoisonData()->GetArrayField(TEXT("dependencies")))Assets.AddUnique(FSoftObjectPath(V->AsString()));
    if(!GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("TurnPoison"),Assets,EDragonResidencyTier::Transient))FlowError=TEXT("回合毒傷資源請求失敗");
}
const FDragonCastTarget* UDragonGameInstance::HeldMapTarget(int32 Slot)const
{
    if(bMapTeleportPlaying&&TeleportTarget.Slot==Slot)return &TeleportTarget;
    if(bTurnPoisonPlaying)return PoisonTargets.FindByPredicate([&](const auto& T){return T.Slot==Slot;});
    return bMapCastPlaying?SpellReceipt.Find(Slot):nullptr;
}
void UDragonGameInstance::FinishTurnPoison()
{
    if(!bTurnPoisonPlaying)return;
    if(!AcknowledgePoisonPresentation(PoisonSerial,FlowError))return;
    bTurnPoisonPlaying=false;SetRulesPaused(false);GetSubsystem<UDragonResidencySubsystem>()->Release(TEXT("TurnPoison"));
}
