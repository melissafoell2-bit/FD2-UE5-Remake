#include "DragonGameInstance.h"
#include "DragonResidencySubsystem.h"
#include "DragonSfx.h"
#include "StoryDirector.h"
#include "EngineUtils.h"
#include "Serialization/JsonSerializer.h"
TSharedPtr<FJsonObject> UDragonGameInstance::TeleportData()const
{
    const auto D=GlobalSpellData(23);FString Route;
    return D&&D->TryGetStringField(TEXT("rule_route"),Route)&&Route==TEXT("map_field")?D:nullptr;
}
bool UDragonGameInstance::FilterTeleportDelta(float& DeltaSeconds)
{
    if(!bMapTeleportPlaying)
    {
        if(!EnableTeleportPresentation()){FlowError=TEXT("傳送原版等待邊界啟用失敗");return false;}
        const auto Source=OriginalTeleportState();const int32 Slot=Source->GetIntegerField(TEXT("teleport_target"));
        TSharedPtr<FJsonObject> State;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GetDiagnosticsJson()),State);
        if(!State){FlowError=TEXT("傳送原版受術者資料缺失");return false;}
        TeleportTarget={};TeleportTarget.Slot=Slot;
        for(const auto& V:State->GetArrayField(TEXT("units")))if(V->AsObject()->GetIntegerField(TEXT("slot"))==Slot)TeleportTarget.Unit=V->AsObject();
        if(!TeleportTarget.Unit){FlowError=TEXT("傳送實際受術者不存在");return false;}
        const auto To=Source->GetObjectField(TEXT("teleport_destination"));TeleportCell=FIntPoint(To->GetIntegerField(TEXT("x")),To->GetIntegerField(TEXT("y")));
        TArray<FSoftObjectPath> Assets;
        for(const auto& V:TeleportData()->GetArrayField(TEXT("dependencies")))Assets.AddUnique(FSoftObjectPath(V->AsString()));
        if(!GetSubsystem<UDragonSfx>()->AppendMapSpellAssets(23,Assets,FlowError))return false;
        if(!GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("Teleport"),Assets,EDragonResidencyTier::Transient))
        {FlowError=TEXT("傳送資源預載請求失敗");return false;}
        bMapTeleportPlaying=true;return false;
    }
    TActorIterator<AStoryDirector> It(GetWorld());if(!It||!It->TeleportReadyForRules())return false;
    if(!OriginalTeleportActive())
    {
        if(!It->FinishTeleportPresentation())return false;
        bMapTeleportPlaying=false;TeleportTarget={};GetSubsystem<UDragonResidencySubsystem>()->Release(TEXT("Teleport"));return false;
    }
    if(OriginalTeleportState()->GetBoolField(TEXT("teleport_blocked")))return false;
    // Advance only the existing consumer to its next closed presentation
    // barrier. No visual component calls CommitCost/Target/Departure/Arrival.
    DeltaSeconds=1.f;return true;
}
