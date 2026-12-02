#include "DragonGameInstance.h"
#include "DragonResidencySubsystem.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

bool UDragonGameInstance::BeginCastReceipt(const TSharedPtr<FJsonObject>& State)
{
    const auto Action=State->GetObjectField(TEXT("source_action"));
    const auto& Slots=Action->GetArrayField(TEXT("targets"));
    if(Slots.IsEmpty()){FlowError=TEXT("原版法術沒有有效目標");return false;}
    const int32 Chapter=State->GetIntegerField(TEXT("chapter"));
    const TSharedPtr<FJsonObject> Bosses=LazyDataRegistry.GetBossInstances();
    const TArray<TSharedPtr<FJsonValue>>* Declared=nullptr;
    const bool ChapterKnown=Bosses&&Bosses->GetObjectField(TEXT("chapters"))->TryGetArrayField(FString::FromInt(Chapter),Declared);
    if(Slots.Num()>1&&!ChapterKnown)
    {FlowError=TEXT("本章群體法術的 Boss 實例表尚未核實");return false;}
    TArray<FDragonCastTarget> Targets;
    for(const auto& Slot:Slots)
    {
        const int32 Id=Slot->AsNumber();TSharedPtr<FJsonObject> Unit;
        for(const auto& V:State->GetArrayField(TEXT("units")))if(V->AsObject()->GetIntegerField(TEXT("slot"))==Id){Unit=V->AsObject();break;}
        if(!Unit){FlowError=TEXT("原版法術有效目標沒有運行實例");return false;}
        FDragonCastTarget T;T.Slot=Id;T.Unit=Unit;T.Level=Unit->GetNumberField(TEXT("level"));T.HpBefore=T.HpAfter=Unit->GetNumberField(TEXT("hp"));
        if(Declared)for(const auto& V:*Declared)
        {
            const auto B=V->AsObject();
            T.bBoss|=Unit->GetIntegerField(TEXT("camp"))==2&&Unit->GetIntegerField(TEXT("roster_record"))==B->GetIntegerField(TEXT("record"))&&Unit->GetIntegerField(TEXT("form"))==B->GetIntegerField(TEXT("form"));
        }
        Targets.Add(T);
    }
    const bool RequiresMap=FDragonCastPresentation::HasAreaPresentation(Action->GetIntegerField(TEXT("spell_area")),Action->GetBoolField(TEXT("spell_line")));
    if(!SpellReceipt.Begin(++CastSerial,Action->GetIntegerField(TEXT("spell")),Targets,RequiresMap))
    {FlowError=TEXT("前次法術呈現回執尚未完成");return false;}
    const auto Center=Action->GetObjectField(TEXT("center"));SpellCenter={Center->GetIntegerField(TEXT("x")),Center->GetIntegerField(TEXT("y"))};
    SpellCaster.Reset();
    for(const auto& V:State->GetArrayField(TEXT("units")))if(V->AsObject()->GetIntegerField(TEXT("slot"))==Action->GetIntegerField(TEXT("actor")))SpellCaster=V->AsObject();
    if(!SpellCaster){FlowError=TEXT("原版施法者運行實例缺失");return false;}
    return true;
}

TSharedPtr<FJsonObject> UDragonGameInstance::MapSpellData()const
{
    const auto Spell=GlobalSpellData(SpellReceipt.SpellId());const TSharedPtr<FJsonObject>* Map=nullptr;
    return Spell&&Spell->TryGetObjectField(TEXT("map"),Map)?*Map:nullptr;
}
void UDragonGameInstance::FinishMapCast()
{
    if(!bMapCastPlaying)return;
    bMapCastPlaying=false;
    if(auto* Residency=GetSubsystem<UDragonResidencySubsystem>())
        Residency->Release(TEXT("BattleAssets"));
    SetRulesPaused(false);
}
