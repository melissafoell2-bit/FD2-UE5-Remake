#include "DragonMapSpellVfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Dom/JsonObject.h"
#include "SpellWorldSpace.h"
#include "Engine/SkeletalMesh.h"

bool UDragonMapSpellVfx::PrepareLightningInputs(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    const int32 Spell=Data->GetIntegerField(TEXT("spell"));
    if((Spell!=4&&Spell!=5&&Spell!=6&&Spell!=7)||!bTileRecipients||!Camera.IsValid())
    {Error=TEXT("電擊術缺少已核實的固定地圖機位或格位配置");return false;}
    if(Spell==7)
    {
        if(!Data->TryGetNumberField(TEXT("miss_distance"),LightningMissDistance)||LightningMissDistance!=42.)
        {Error=TEXT("神雷術MISS偏移未對齊CC接受的地圖m3");return false;}
    }
    if(Spell==5)
    {
        const TArray<TSharedPtr<FJsonValue>>* Strikes=nullptr;
        if(!Data->TryGetArrayField(TEXT("strike_frames"),Strikes)||Strikes->Num()!=2)
        {Error=TEXT("落雷術缺少兩輪原生擊中時序");return false;}
        LightningStrikeFrames=FVector2D((*Strikes)[0]->AsNumber(),(*Strikes)[1]->AsNumber());
        if(LightningStrikeFrames!=FVector2D(30,46))
        {Error=TEXT("落雷術時序未對齊CC接受的地圖m3");return false;}
    }
    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;
    for(const auto& R:Results)
    {
        AActor* const* Actor=Actors.Find(R.Slot);
        // CommitSource has already validated the original offensive receipt.
        // number_kind belongs to support/field casts, not this source schema.
        double Slot=-1,Before=0,After=0;bool Complete=false,Miss=false;
        const TArray<TSharedPtr<FJsonValue>>* Hits=nullptr;
        if(!Actor||!*Actor||!R.Unit||!R.SourceReceipt||
           !R.SourceReceipt->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R.SourceReceipt->TryGetNumberField(TEXT("target"),Slot)||Slot!=R.Slot||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_before"),Before)||Before!=R.HpBefore||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_after"),After)||After!=R.HpAfter||
           !R.SourceReceipt->TryGetBoolField(TEXT("miss"),Miss)||Miss!=R.bMiss||
           !R.SourceReceipt->TryGetArrayField(TEXT("hits"),Hits))
        {Error=TEXT("電擊術只接受原版已提交的傷害或MISS回執");return false;}
        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        if(FMath::Abs(Tile.X)+FMath::Abs(Tile.Y)>((Spell==6||Spell==7)?2:1)||RecipientLocations.Contains(Tile)||RecipientMeshes.Contains(R.Slot))
        {Error=TEXT("電擊術目標格位重複或超出原版法術範圍");return false;}
        auto* Mesh=(*Actor)->FindComponentByClass<USkeletalMeshComponent>();const float* Z=TileGround.Find(Tile);
        if(!Mesh||!Z){Error=TEXT("電擊術實際棋子或地面高度未就緒");return false;}
        FVector Location=(*Actor)->GetActorLocation();Location.Z=*Z;
        RecipientLocations.Add(Tile,Location);RecipientSlots.Add(Tile,R.Slot);RecipientMeshes.Add(R.Slot,Mesh);
        if(R.bMiss)LightningMisses.Add(R.Slot);
    }
    return true;
}

bool UDragonMapSpellVfx::PrepareLightningBodies(FString& Error)
{
    auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(Data->GetStringField(TEXT("target_overlay"))).ResolveObject());
    if(!Material||!Material->CheckMaterialUsage_Concurrent(MATUSAGE_SkeletalMesh))
    {Error=TEXT("電擊術共享電紋材質未預載或缺少骨骼網格用途");return false;}
    Materials.AddUnique(Material);
    for(auto& U:Targets)
    {
        auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get();
        if(!Mesh){Error=TEXT("電擊術實際受術者網格缺失");return false;}
        const TSharedPtr<FJsonObject>* Rigs=nullptr;const TSharedPtr<FJsonObject>* Rig=nullptr;
        if(Data->TryGetObjectField(TEXT("body_contact_rigs"),Rigs)&&(*Rigs)->TryGetObjectField(Mesh->GetSkeletalMeshAsset()->GetPathName(),Rig))
        {
            U.StormContactSocket=FName(*(*Rig)->GetStringField(TEXT("socket")));
            U.StormSourceContactHeight=(*Rig)->GetNumberField(TEXT("source_height"));
            if(!Mesh->DoesSocketExist(U.StormContactSocket)){Error=TEXT("轟雷術地圖受擊掛點缺失");return false;}
        }
        U.OriginalLightningOverlay=Mesh->GetOverlayMaterial();
        U.bLightningOverlayCaptured=true;
        if(Data->GetIntegerField(TEXT("spell"))==5||Data->GetIntegerField(TEXT("spell"))==6||Data->GetIntegerField(TEXT("spell"))==7||bRock)
        {U.bLightningDecalCaptured=true;U.bOriginalReceivesDecals=Mesh->bReceivesDecals;Mesh->SetReceivesDecals(false);}
        if(auto* Original=U.OriginalLightningOverlay.Get())LightningOriginalOverlays.AddUnique(Original);
        if(U.Result.bMiss)continue;
        auto* MID=UMaterialInstanceDynamic::Create(Material,this);
        if(!MaterialClock.BindMaterial(MID,Data->GetObjectField(TEXT("target_overlay_controls")),U.LightningBody,Error))return false;
        MaterialClock.Apply(U.LightningBody,0);Materials.AddUnique(MID);
        Mesh->SetOverlayMaterial(MID);Mesh->PrecachePSOs();
    }
    return true;
}

void UDragonMapSpellVfx::UpdateLightning(double Frame)
{
    if(Data->GetIntegerField(TEXT("spell"))==6)UpdateStormMap(Frame);
    if(Data->GetIntegerField(TEXT("spell"))==7)UpdateDivineMap(Frame);
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        for(const auto& B:E.NativeMaterialBindings)MaterialClock.Apply(B,Frame);
        if(E.Anchor.IsValid())DragonSpellWorldSpace(E.WorldMaterial.Get(),E.Anchor->GetComponentTransform(),E.Definition,Camera->GetActorLocation());
    }
    for(auto& U:Targets)if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
    {
        if(U.Result.bMiss)Mesh->SetOverlayMaterial(U.OriginalLightningOverlay.Get());
        else if(auto* MID=U.LightningBody.Material.Get())
        {MaterialClock.Apply(U.LightningBody,Frame);Mesh->SetOverlayMaterial(MID);}
    }
}
