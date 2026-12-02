#include "DragonMapSpellVfx.h"
#include "StormSpellGeometry.h"
#include "LightningMapPresentation.h"
#include "SpellWorldSpace.h"
#include "Components/DecalComponent.h"
#include "Components/MeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "DragonCanvas.h"
#include "DragonSfx.h"
#include "DragonSpellVfx.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyLightComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "NiagaraComponent.h"
#include "NiagaraSystemInstanceController.h"
#include "DragonNiagaraBinding.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "ShaderCompilerCore.h"
#include "EngineUtils.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "GameFramework/PlayerController.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Camera/PlayerCameraManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{const auto& A=O->GetArrayField(Key);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
FMovieSceneObjectBindingID Binding(const FGuid& Guid)
{return FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Guid));}
double Sample(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/(B->X-A->X));
    return (Keys.end()-1)->Y;
}
double JsonCurve(const TArray<TSharedPtr<FJsonValue>>& Keys,double T,int32 Column=1)
{
    if(Keys.IsEmpty())return 0;
    const auto* A=&Keys[0]->AsArray();if(T<=(*A)[0]->AsNumber())return (*A)[Column]->AsNumber();
    for(int32 I=1;I<Keys.Num();++I)
    {
        const auto& B=Keys[I]->AsArray();
        if(T<=B[0]->AsNumber())return FMath::Lerp((*A)[Column]->AsNumber(),B[Column]->AsNumber(),(T-(*A)[0]->AsNumber())/(B[0]->AsNumber()-(*A)[0]->AsNumber()));
        A=&B;
    }
    return (*A)[Column]->AsNumber();
}
void SetLightIntensity(ULightComponentBase* C,float Value)
{
    if(auto* Light=Cast<ULightComponent>(C))Light->SetIntensity(Value);
    else if(auto* Sky=Cast<USkyLightComponent>(C))Sky->SetIntensity(Value);
}
}

int32 UDragonMapSpellVfx::Create(const TSharedPtr<FJsonObject>& D,FVector Target,const TMap<FIntPoint,float>& TileGround,FString& Error,int32 RecipientSlot,int32 FissureBranch)
{
    auto* Seq=Cast<ULevelSequence>(FSoftObjectPath(D->GetStringField(TEXT("sequence"))).ResolveObject());
    if(!Seq){Error=TEXT("地圖法術原生序列未預載");return -1;}
    FMovieSceneSequencePlaybackSettings Settings;Settings.bDisableCameraCuts=true;Settings.bPauseAtEnd=true;
    Settings.FinishCompletionStateOverride=EMovieSceneCompletionModeOverride::ForceRestoreState;
    ALevelSequenceActor* Owner=nullptr;auto* Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Seq,Settings,Owner);
    if(!Player){Error=TEXT("地圖法術序列建立失敗");return -1;}
    const int32 Index=Players.Add(Player);SequenceActors.Add(Owner);
    Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(0.f,EUpdatePositionMethod::Jump));
    for(const auto& V:D->GetArrayField(TEXT("actors")))
    {
        const auto Def=V->AsObject();FGuid Id;
        if(!FGuid::Parse(Def->GetStringField(TEXT("binding")),Id)){Error=TEXT("地圖特效綁定無效");return -1;}
        const auto Bound=Player->GetBoundObjects(Binding(Id));
        if(Bound.Num()!=1||!Cast<AActor>(Bound[0])){Error=TEXT("地圖特效演員缺失");return -1;}
        FDragonMapSpellActor E;E.Definition=Def;E.RecipientSlot=RecipientSlot;E.FissureBranch=FissureBranch;E.Actor=Cast<AActor>(Bound[0]);E.NativePose=E.Actor->GetActorTransform();
        FString SurfaceSystem;
        if(Def->TryGetStringField(TEXT("surface_system"),SurfaceSystem))
        {
            // The frozen CC map has null references after recreating its
            // shared poison system. Bind the actual final accepted system
            // explicitly; instance data and character meshes remain shared.
            auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>();
            auto* System=Cast<UNiagaraSystem>(FSoftObjectPath(SurfaceSystem).ResolveObject());
            if(!N||!System||(N->GetAsset()&&N->GetAsset()!=System))
            {Error=TEXT("地圖貼身毒煙的明確共享引用未就緒");return -1;}
            N->SetAsset(System);
        }
        const FString Anchor=Def->GetStringField(TEXT("anchor"));
        const FString Label=Def->GetStringField(TEXT("label"));
        // CC speed's two streak meshes use a procedural tip/tail trajectory,
        // not the native bolt translation correction below. Validate the
        // other projectile definitions before any frame can dereference them.
        E.bProceduralBuffDart=bBuff&&Buff.Spell==19&&Anchor==TEXT("projectile")&&(Label==TEXT("GSFX_Dart")||Label==TEXT("GSFX_DartH"));
        if(Anchor==TEXT("projectile")&&!E.bProceduralBuffDart)
        {
            const TArray<TSharedPtr<FJsonValue>>* Flight=nullptr;double First=0,Last=0;
            if(!Def->TryGetArrayField(TEXT("flight"),Flight)||Flight->Num()!=2||
                !(*Flight)[0]->TryGetNumber(First)||!(*Flight)[1]->TryGetNumber(Last)||
                !FMath::IsFinite(First)||!FMath::IsFinite(Last)||Last<=First)
            {Error=FString::Printf(TEXT("地圖投射物 %s 缺少有效飛行時序"),*Label);return -1;}
        }
        FVector Original=Vec(Data,Anchor==TEXT("caster")?TEXT("source_caster"):Anchor==TEXT("target")?TEXT("source_target"):TEXT("source_center"));
        FVector Destination=Anchor==TEXT("caster")?Caster:Anchor==TEXT("target")?Target:Center;
        if(bRock&&Anchor==TEXT("target"))Destination=RockBursts[RecipientSlot];
        if(Anchor==TEXT("recipient"))
        {
            const auto& Tile=Def->GetArrayField(TEXT("recipient_tile"));const FIntPoint Key(Tile[0]->AsNumber(),Tile[1]->AsNumber());
            Original=Vec(Def,TEXT("source_target"));const FVector* Location=RecipientLocations.Find(Key);
            E.bRecipientAbsent=!Location;
            if(Location){Destination=*Location;E.RecipientSlot=RecipientSlots[Key];}
            else
            {
                // An unoccupied or ineligible cell has no recipient effect.
                // Component visibility stays off even when Sequencer evaluates
                // its actor visibility track later in the world tick.
                TArray<USceneComponent*> Components;E.Actor->GetComponents(Components);
                for(auto* C:Components)C->SetVisibility(false,true);
            }
            bool HitOnly=false;Def->TryGetBoolField(TEXT("hit_only"),HitOnly);
            E.bHiddenForMiss=bLightning&&HitOnly&&LightningMisses.Contains(E.RecipientSlot);
            if(E.bHiddenForMiss)
            {
                TArray<USceneComponent*> Components;E.Actor->GetComponents(Components);
                for(auto* C:Components)C->SetVisibility(false,true);
            }
        }
        bool OdinSuppress=false,GargoyleSuppress=false;
        Def->TryGetBoolField(TEXT("odin_suppress"),OdinSuppress);
        Def->TryGetBoolField(TEXT("gargoyle_suppress"),GargoyleSuppress);
        if(OdinSuppress||GargoyleSuppress)
        {
            E.bRecipientAbsent=true;
            TArray<USceneComponent*> Components;E.Actor->GetComponents(Components);
            for(auto* C:Components)C->SetVisibility(false,true);
            E.Actor->SetActorHiddenInGame(true);
        }
        // Map native tiles use +world X/+world Y; original grid increments
        // point the other way. Each terrain cell keeps its measured height.
        if(Anchor==TEXT("center"))
        {
            FIntPoint Tile=FIntPoint::ZeroValue;
            const TArray<TSharedPtr<FJsonValue>>* NativeTile=nullptr;
            if(Def->TryGetArrayField(TEXT("ground_tile"),NativeTile))Tile=FIntPoint((*NativeTile)[0]->AsNumber(),(*NativeTile)[1]->AsNumber());
            else if(Label.StartsWith(TEXT("GSFX_Pad")))
            {
                static const FIntPoint Tiles[]={{0,0},{1,0},{-1,0},{0,1},{0,-1}};
                const int32 I=FCString::Atoi(*Label.Right(1));if(I>=0&&I<5)Tile=Tiles[I];
            }
            else if(Label.StartsWith(TEXT("GSFX_Streak"))||Label.StartsWith(TEXT("GSFX_LightStreak")))
            {
                static const FIntPoint Tiles[]={{1,0},{0,1},{-1,0},{0,-1}};
                const int32 I=FCString::Atoi(*Label.Right(1));if(I>=0&&I<4)Tile=Tiles[I];
            }
            if(const float* Z=TileGround.Find(Tile))Destination.Z=*Z;
        }
        FQuat EffectBasis=Basis;
        if(bDragonFire&&(Def->HasField(TEXT("dragon_rig"))||Anchor==TEXT("target")))EffectBasis=DragonRigRotation;
        if(!E.NativeNiagaraParameters.Bind(E.Actor.Get(),Def,EffectBasis,Error))return -1;
        E.Origin=Destination-EffectBasis.RotateVector(Original);
        if(bLightning&&Anchor==TEXT("recipient")&&!E.bRecipientAbsent)
        {
            const bool Miss=LightningMisses.Contains(E.RecipientSlot);
            FVector Correction(DragonLightningMap::StrikeOffset(Miss,Def->GetNumberField(TEXT("source_miss_offset")),LightningMissDistance),0,0);
            const TSharedPtr<FJsonObject>* Rain=nullptr;
            if(Data->GetIntegerField(TEXT("spell"))==7&&Def->TryGetObjectField(TEXT("divine_rain"),Rain))
            {
                const FVector SourceOffset=Vec(*Rain,TEXT("target_offset"));
                const bool SourceMiss=(*Rain)->GetBoolField(TEXT("source_miss"));
                // Preserve the accepted MISS's exact X distance and its
                // wider Y jitter, without moving ground strikes onto a bone.
                Correction.X=Miss?LightningMissDistance-SourceOffset.X:SourceMiss?-SourceOffset.X:0.;
                Correction.Y=(Miss==SourceMiss)?0.:SourceOffset.Y*(Miss?1./3.:-.25);
            }
            E.Origin+=EffectBasis.RotateVector(Correction);
        }
        if((bDynamicHealing||bBuff||bStatus||bForbid||bDragonFire)&&Anchor==TEXT("caster"))E.Origin=ProjectileStart-Basis.RotateVector(SourceStart);
        const TSharedPtr<FJsonObject>* Attachment=nullptr;
        E.bAttached=Def->TryGetObjectField(TEXT("attachment"),Attachment);
        USceneComponent* Parent=nullptr;
        if(E.bAttached)
        {
            auto* Surface=(bBuff||bStatus||bParalysis||bPoison)?RecipientMeshes.FindRef(RecipientSlot).Get():CasterMesh.Get();
            if(!Surface){Error=TEXT("貼身效果缺少實際地圖角色");return -1;}
            if(bBuff||bStatus||bParalysis||bPoison)
            {
                const auto* Render=Surface->GetSkeletalMeshAsset()?Surface->GetSkeletalMeshAsset()->GetResourceForRendering():nullptr;
                if(!Render||Render->LODRenderData.IsEmpty()||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
                {Error=TEXT("強化術取樣需要共享角色網格的CPU資料");return -1;}
                E.SurfaceMesh=Surface;
                Parent=NewObject<USceneComponent>(GetOwner());Parent->SetMobility(EComponentMobility::Movable);GetOwner()->AddInstanceComponent(Parent);Parent->RegisterComponent();
                Parent->SetWorldTransform(FTransform(Surface->GetComponentQuat(),Surface->GetComponentLocation(),Vec(*Attachment,TEXT("source_socket_scale"))));
                Parent->AttachToComponent(Surface,FAttachmentTransformRules::KeepWorldTransform);
            }
            else Parent=Surface;
            ++SkeletalBindings;
        }
        else
        {
            Parent=NewObject<USceneComponent>(GetOwner());Parent->SetMobility(EComponentMobility::Movable);
            GetOwner()->AddInstanceComponent(Parent);Parent->RegisterComponent();
            Parent->SetWorldTransform(Anchor==TEXT("projectile")?FTransform::Identity:FTransform(EffectBasis,E.Origin));
        }
        E.Anchor=Parent;
        E.Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        if(!E.Actor->AttachToComponent(Parent,FAttachmentTransformRules::KeepRelativeTransform))
        {Error=TEXT("地圖特效掛點建立失敗");return -1;}
        if(E.bAttached)
        {
            const auto Relative=(*Attachment)->GetObjectField(TEXT("relative"));const FVector R=Vec(Relative,TEXT("rotation"));
            E.NativePose=FTransform(FRotator(R.Y,R.Z,R.X),Vec(Relative,TEXT("location")),Vec(Relative,TEXT("scale")));
        }
        E.Actor->GetRootComponent()->SetRelativeTransform(E.NativePose);
        if((bBuff||bStatus||bParalysis||bPoison)&&E.SurfaceMesh.IsValid()&&!DragonBindSkeletalSurface(E.Actor->FindComponentByClass<UNiagaraComponent>(),E.SurfaceMesh.Get(),Error))return -1;
        if(Def->HasField(TEXT("world_position_parameters"))||Def->HasField(TEXT("world_height_parameters"))||Def->HasField(TEXT("world_to_source")))
        {
            auto* Decal=E.Actor->FindComponentByClass<UDecalComponent>();
            auto* Mesh=E.Actor->FindComponentByClass<UMeshComponent>();
            if(Decal)E.WorldMaterial=Decal->CreateDynamicMaterialInstance();
            else if(Mesh)E.WorldMaterial=Mesh->CreateDynamicMaterialInstance(0);
            if(!E.WorldMaterial.IsValid()){Error=TEXT("地圖光池實例建立失敗");return -1;}
            if(Def->HasField(TEXT("world_position_parameters")))for(const auto& ParameterValue:Def->GetArrayField(TEXT("world_position_parameters")))
            {
                const auto Parameter=ParameterValue->AsObject();const FVector Position=Parent->GetComponentTransform().TransformPosition(Vec(Parameter,TEXT("source")));
                E.WorldMaterial->SetVectorParameterValue(FName(*Parameter->GetStringField(TEXT("name"))),FLinearColor(Position.X,Position.Y,Position.Z));
            }
            if(Def->HasField(TEXT("world_height_parameters")))for(const auto& HeightValue:Def->GetArrayField(TEXT("world_height_parameters")))
            {
                const auto Param=HeightValue->AsObject();E.WorldMaterial->SetScalarParameterValue(FName(*Param->GetStringField(TEXT("name"))),Param->GetNumberField(TEXT("source"))+E.Origin.Z);
            }
            Materials.AddUnique(E.WorldMaterial.Get());if(Decal)Decal->PrecachePSOs();if(Mesh)Mesh->PrecachePSOs();
            DragonSpellWorldSpace(E.WorldMaterial.Get(),Parent->GetComponentTransform(),Def,Camera->GetActorLocation());
        }
        bool RewindProcedural=false;Def->TryGetBoolField(TEXT("procedural_rewind"),RewindProcedural);
        if(bRewind&&RewindProcedural)if(auto* Mesh=E.Actor->FindComponentByClass<UMeshComponent>())
            for(int32 I=0;I<Mesh->GetNumMaterials();++I)
            {
                auto* MID=Mesh->CreateDynamicMaterialInstance(I);
                if(!MID){Error=TEXT("行動術每目標材質實例缺失");return -1;}
                E.RewindMaterials.Add(MID);Materials.AddUnique(MID);
            }
        if(!MaterialClock.Bind(E.Actor.Get(),Def,E.NativeMaterialBindings,Error))return -1;
        for(const auto& B:E.NativeMaterialBindings)MaterialClock.Apply(B,0.);
        TArray<UPrimitiveComponent*> Primitives;E.Actor->GetComponents(Primitives);
        for(auto* Primitive:Primitives)for(int32 I=0;I<Primitive->GetNumMaterials();++I)
            if(auto* M=Primitive->GetMaterial(I))Materials.AddUnique(M);
        if(auto* Volume=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
        {
            if(!bDragonFire)
            {
                // Batch 209: Pure emissive map VDBs (e.g. spell-24 14-VDB map cast) must never cast shadows
                // or issue blocking disk reads, and should use 4x volumetric lighting downsample.
                Volume->SetCastShadow(false);
                if(Volume->LightingDownsampleFactor<4.f)Volume->LightingDownsampleFactor=4.f;
                Volume->bIssueBlockingRequests=false;
            }
            if(!VolumeStreaming)
            {
                VolumeStreaming=NewObject<UDragonSpellVfx>(GetOwner());GetOwner()->AddInstanceComponent(VolumeStreaming);VolumeStreaming->RegisterComponent();
                if(bDragonFire)
                {
                    auto Stream=MakeShared<FJsonObject>(*Data);Stream->SetNumberField(TEXT("volume_max_frame_spread"),DragonFire.MaximumFrameSpread());auto Plans=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Cases;
                    for(const auto& Ranges:DragonFire.CloudFrameReservations(Stream->GetIntegerField(TEXT("volume_window_frames"))))
                    {
                        TArray<TSharedPtr<FJsonValue>> Rows;for(const auto& R:Ranges)
                        {TArray<TSharedPtr<FJsonValue>> Pair={MakeShared<FJsonValueNumber>(R.X),MakeShared<FJsonValueNumber>(R.Y)};Rows.Add(MakeShared<FJsonValueArray>(Pair));}
                        Cases.Add(MakeShared<FJsonValueArray>(Rows));
                    }
                    Plans->SetArrayField(Stream->GetStringField(TEXT("cloud_texture")),Cases);
                    Stream->SetObjectField(TEXT("volume_disjoint_reservations"),Plans);
                    VolumeStreaming->ConfigureVolumeStreaming(Stream);
                }
                else
                {
                    VolumeStreaming->ConfigureVolumeStreaming(Data);
                }
            }
            int32 First=0,Last=-1;Def->TryGetNumberField(TEXT("volume_first_frame"),First);Def->TryGetNumberField(TEXT("volume_last_frame"),Last);
            const TArray<TSharedPtr<FJsonValue>>* Range=nullptr;
            if(Def->TryGetArrayField(TEXT("volume_frames"),Range)){First=(*Range)[0]->AsNumber();Last=(*Range)[1]->AsNumber();}
            if(!VolumeStreaming->RegisterVolume(Volume,Error,Last,First))return -1;
        }
        Effects.Add(E);
    }
    return Index;
}

bool UDragonMapSpellVfx::Initialize(const TSharedPtr<FJsonObject>& Definition,const TArray<FDragonCastTarget>& Results,
    const TMap<int32,AActor*>& Actors,USkeletalMeshComponent* InCasterMesh,ACineCameraActor* InCamera,FVector InCenter,FVector InCaster,FQuat InBasis,FIntPoint CenterCell,
    const TMap<FIntPoint,float>& TileGround,FString& Error,FIntPoint CasterCell,const TArray<FDragonCastPass>* GroupPasses)
{
    Data=Definition;Center=InCenter;Caster=InCaster;Basis=InBasis;CasterMesh=InCasterMesh;Camera=InCamera;
    if(!Data||Results.IsEmpty()){Error=TEXT("地圖法術回執或配置缺失");return false;}
    bAuthoredProfile=Data->HasField(TEXT("death_curve"));bDynamicHealing=Data->HasField(TEXT("dynamic_recipients"));DurationFrames=Data->GetNumberField(TEXT("frames"));
    Data->TryGetBoolField(TEXT("action_reset"),bRewind);Data->TryGetBoolField(TEXT("buff"),bBuff);bStatus=Data->HasField(TEXT("status_visual"));
    Data->TryGetBoolField(TEXT("support"),bSupport);bTileRecipients=Data->HasField(TEXT("source_targets"));
    bForbid=Data->HasField(TEXT("hostile_status"));bParalysis=bForbid&&Data->GetIntegerField(TEXT("spell"))==27;bPoison=bForbid&&Data->GetIntegerField(TEXT("spell"))==26;Data->TryGetBoolField(TEXT("turn_poison"),bTurnPoison);
    Data->TryGetBoolField(TEXT("dragon_fire"),bDragonFire);
    Data->TryGetBoolField(TEXT("lightning"),bLightning);
    Data->TryGetBoolField(TEXT("rock"),bRock);
    Data->TryGetBoolField(TEXT("blaze"),bBlaze);
    Data->TryGetBoolField(TEXT("sonic"),bSonic);
    Data->TryGetBoolField(TEXT("seraph"),bSeraph);
    Data->TryGetBoolField(TEXT("fairy"),bFairy);
    Data->TryGetBoolField(TEXT("odin"),bOdin);
    Data->TryGetBoolField(TEXT("gargoyle"),bGargoyle);
    if(bBlaze)return PrepareBlaze(Results,Actors,CenterCell,TileGround,Error);
    if(bSonic)return PrepareSonic(Results,Actors,CenterCell,CasterCell,TileGround,Error);
    if(bSeraph)return PrepareSeraph(Results,Actors,CenterCell,TileGround,Error);
    if(bFairy)return PrepareFairy(Results,Actors,CenterCell,TileGround,Error);
    if(bOdin)return PrepareOdin(Results,GroupPasses,Actors,CenterCell,CasterCell,TileGround,Error);
    if(bGargoyle)return PrepareGargoyle(Results,GroupPasses,Actors,CenterCell,CasterCell,TileGround,Error);
    if(bRock&&!PrepareRockInputs(Results,Actors,CenterCell,TileGround,Error))return false;
    if(!MaterialClock.Read(Data,Error))return false;
    if(bDragonFire&&!PrepareDragonFire(Results,Actors,CenterCell,TileGround,Error))return false;
    if(bLightning&&!PrepareLightningInputs(Results,Actors,CenterCell,TileGround,Error))return false;
    if(bSupport||bForbid)
    {
        if((!bForbid&&!bTileRecipients&&!bDynamicHealing&&!bRewind&&!bBuff&&!bStatus)||!InCamera){Error=TEXT("地圖治療缺少已核實的目標格位或固定機位");return false;}
        OriginalPost=InCamera->GetCineCameraComponent()->PostProcessSettings;
        for(const auto& R:Results)
        {
            AActor* const* A=Actors.Find(R.Slot);
            if(!A||!*A||!R.Unit||!R.SourceReceipt){Error=TEXT("地圖治療缺少原版回執");return false;}
            const int32 NumberKind=R.SourceReceipt->GetIntegerField(TEXT("number_kind"));
            if(bForbid?(NumberKind!=(R.bMiss?2:1)||!R.SourceReceipt->HasField(TEXT("display_amount"))):bStatus?(NumberKind!=(R.bMiss?2:1)||!R.SourceReceipt->HasField(TEXT("display_amount"))):bRewind?(NumberKind!=(R.bMiss?2:0)||R.HpBefore!=R.HpAfter):bBuff?(NumberKind!=(R.bMiss?2:1)||R.HpBefore!=R.HpAfter||!R.SourceReceipt->HasField(TEXT("display_amount"))):(NumberKind!=1||!R.SourceReceipt->HasField(TEXT("display_amount"))))
            {Error=TEXT("地圖輔助法術回執類型不符");return false;}
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));const FIntPoint Key(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
            if(RecipientLocations.Contains(Key)){Error=TEXT("原版有效目標格位重複");return false;}
            FVector Location=(*A)->GetActorLocation();if(const float* Z=TileGround.Find(Key))Location.Z=*Z;
            RecipientLocations.Add(Key,Location);RecipientSlots.Add(Key,R.Slot);RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
        }
    }
    if(bAuthoredProfile)
    {
        if(!InCasterMesh||!InCamera){Error=TEXT("地圖技能角色或固定機位未準備完成");return false;}
        const auto* Render=InCasterMesh->GetSkeletalMeshAsset()?InCasterMesh->GetSkeletalMeshAsset()->GetResourceForRendering():nullptr;
        if(!Render||Render->LODRenderData.IsEmpty()||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
        {Error=TEXT("地圖角色的共享網格未保留貼身電弧取樣資料");return false;}
        OriginalPost=InCamera->GetCineCameraComponent()->PostProcessSettings;
        Caster=InCasterMesh->GetOwner()->GetActorLocation();
        SourceStart=Vec(Data,TEXT("projectile_source_start"));SourceEnd=Vec(Data,TEXT("projectile_source_end"));
        FVector Heading=(Center-Caster).GetSafeNormal2D();
        if(Heading.IsNearlyZero())Heading=Basis.RotateVector((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D());
        const FQuat HeadingRotation=FQuat::FindBetweenNormals((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D(),Heading);
        ProjectileStart=Caster+HeadingRotation.RotateVector(SourceStart-Vec(Data,TEXT("source_caster")));
        ProjectileEnd=Center+Basis.RotateVector(SourceEnd-Vec(Data,TEXT("source_center")));
        ProjectileRotation=FQuat::FindBetweenNormals((SourceEnd-SourceStart).GetSafeNormal(),(ProjectileEnd-ProjectileStart).GetSafeNormal());
    }
    if(Data->HasField(TEXT("lights_by_level")))
    {
        const TSharedPtr<FJsonObject>* NativeLights=nullptr;
        if(!Data->GetObjectField(TEXT("lights_by_level"))->TryGetObjectField(GetWorld()->GetOutermost()->GetName(),NativeLights))
        {Error=TEXT("本地圖的原生燈光綁定未核實");return false;}
        if(ULevel* Level=GetWorld()->PersistentLevel)
        {
            for(const auto& Pair:Data->GetObjectField(TEXT("lights"))->Values)
            {
                const TSharedPtr<FJsonObject>* Native=nullptr;
                if((*NativeLights)->TryGetObjectField(Pair.Key,Native))
                    if(AActor* LightActor=FindObjectFast<AActor>(Level,FName(*(*Native)->GetStringField(TEXT("actor")))))
                        if(auto* C=LightActor->FindComponentByClass<ULightComponentBase>())
                            Lights.Add({C,Pair.Value->AsObject(),C->Intensity});
            }
        }
    }
    if(bRewind)
    {
        TArray<FDragonRewindMoment> Moments;
        // Preserve original receipt order for equal distances; never enumerate
        // a hash map to decide target order or recompute an acted outcome.
        for(const auto& R:Results)
        {
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
            const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
            FDragonRewindMoment M;M.Slot=R.Slot;M.Tile=Tile;M.Position=RecipientLocations[Tile];M.bMiss=R.bMiss;
            M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,InCamera->GetActorRightVector().GetSafeNormal2D())/200.,-.8,.8);Moments.Add(M);
        }
        if(!Rewind.Build(MoveTemp(Moments),Center)){Error=TEXT("行動術原版有效目標時序無效");return false;}
    }
    if(bBuff)
    {
        TArray<FDragonBuffMoment> Rows;
        for(const auto& R:Results)
        {
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));FDragonBuffMoment M;M.Slot=R.Slot;M.bMiss=R.bMiss;
            M.Tile=FIntPoint(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));M.Position=RecipientLocations[M.Tile];
            M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,InCamera->GetActorRightVector().GetSafeNormal2D())/200.,-.8,.8);Rows.Add(M);
        }
        if(!Buff.Build(Data->GetIntegerField(TEXT("spell")),MoveTemp(Rows),Center,Basis)){Error=TEXT("強化術完整回執時序無效");return false;}
        DurationFrames=Buff.Frames;
        SourceStart=Vec(Data,TEXT("projectile_source_start"));SourceEnd=Vec(Data,TEXT("projectile_source_end"));
        FVector Heading=(Center-Caster).GetSafeNormal2D();if(Heading.IsNearlyZero())Heading=Basis.RotateVector((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D());
        ProjectileStart=Caster+Heading*22+FVector(0,0,78);ProjectileEnd=Center+Basis.RotateVector(SourceEnd-Vec(Data,TEXT("source_center")));
        ProjectileRotation=FQuat::FindBetweenNormals((SourceEnd-SourceStart).GetSafeNormal(),(ProjectileEnd-ProjectileStart).GetSafeNormal());
    }
    if(bStatus)
    {
        TArray<FDragonStatusMoment> Rows;
        for(const auto& R:Results)
        {
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));FDragonStatusMoment M;M.Slot=R.Slot;M.bMiss=R.bMiss;
            M.Tile=FIntPoint(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));M.Position=RecipientLocations[M.Tile];
            M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,InCamera->GetActorRightVector().GetSafeNormal2D())/200.,-.8,.8);Rows.Add(M);
        }
        if(!Status.Build(Data->GetIntegerField(TEXT("spell")),MoveTemp(Rows),Center)){Error=TEXT("狀態法術完整回執時序無效");return false;}
        DurationFrames=Status.Frames;SourceStart=Vec(Data,TEXT("projectile_source_start"));
        FVector Heading=(Center-Caster).GetSafeNormal2D();if(Heading.IsNearlyZero())Heading=Basis.RotateVector((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D());
        ProjectileStart=Caster+Heading*22+FVector(0,0,78);
    }
    if(bForbid&&!bTurnPoison)
    {
        TArray<FDragonForbidMoment> Rows;
        for(const auto& R:Results)
        {
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));FDragonForbidMoment M;M.Slot=R.Slot;M.bMiss=R.bMiss;
            M.Tile=FIntPoint(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));M.Position=RecipientLocations[M.Tile];
            M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,InCamera->GetActorRightVector().GetSafeNormal2D())/200.,-.8,.8);Rows.Add(M);
        }
        if(!Forbid.Build(MoveTemp(Rows),Center,Data->GetIntegerField(TEXT("spell")))){Error=TEXT("封咒完整回執時序無效");return false;}
        DurationFrames=Forbid.Frames;SourceStart=Vec(Data,TEXT("projectile_source_start"));
        FVector Heading=(Center-Caster).GetSafeNormal2D();if(Heading.IsNearlyZero())Heading=Basis.RotateVector((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D());
        ProjectileStart=Caster+Heading*22+FVector(0,0,78);
    }
    if(bDynamicHealing&&!PrepareDynamicHealing()){Error=TEXT("地圖治療時序或有效目標缺失");return false;}
    if(bTurnPoison)DurationFrames=52;
    if(!bTurnPoison&&Create(Data->GetObjectField(TEXT("area")),Center,TileGround,Error)<0)return false;
    if(bRock&&Rock.SpellId==12)for(int32 I=0;I<int32(FissureBranches.size());++I)
        if(Create(Data->GetObjectField(TEXT("branch")),Center,TileGround,Error,-1,I)<0)return false;
    for(const auto& R:Results)
    {
        AActor* const* Actor=Actors.Find(R.Slot);
        if(!Actor||!*Actor||!R.Unit||!R.SourceReceipt){Error=TEXT("地圖法術目標或原版結算回執缺失");return false;}
        FDragonMapSpellUnit U;U.Result=R;U.Actor=*Actor;U.HomeTransform=(*Actor)->GetActorTransform();U.Home=U.HomeTransform.GetLocation();U.Ground=U.Home;
        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint NativeTile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        U.Tile=NativeTile;
        if(const float* Z=TileGround.Find(NativeTile))U.Ground.Z=*Z;
        const FString Key=FString::Printf(TEXT("%d,%d"),NativeTile.X,NativeTile.Y);
        if(bDragonFire)
        {
            const auto* Moment=DragonFire.Find(R.Slot);if(!Moment){Error=TEXT("炎龍地圖完整目標時序缺失");return false;}
            U.HitFrame=Moment->Hit;U.NumberStaggerZ=28*U.Tile.Y+(Moment->Ordinal%2?16:0);
            U.Player=(!R.bMiss&&U.Tile!=FIntPoint::ZeroValue)?Create(Data->GetObjectField(TEXT("hit")),U.Ground,TileGround,Error,R.Slot):-1;
            if(!R.bMiss&&U.Tile!=FIntPoint::ZeroValue&&U.Player<0)return false;
        }
        if(!bRock&&!bDragonFire&&!bDynamicHealing&&!bRewind&&!bBuff&&!bStatus&&!bForbid&&!Data->GetObjectField(TEXT("hit_frames"))->TryGetNumberField(Key,U.HitFrame))
        {Error=TEXT("原版有效目標超出此地圖效果的綁定範圍");return false;}
        if(!bRock&&!bDragonFire&&!R.bMiss&&!bTileRecipients&&!bDynamicHealing&&!bRewind&&!bBuff&&!bStatus&&!bForbid){U.Player=Create(Data->GetObjectField(TEXT("hit")),U.Ground,TileGround,Error);if(U.Player<0)return false;}
        U.NumberFrame=U.HitFrame+(bDragonFire?2:3);
        if(bLightning&&(Data->GetIntegerField(TEXT("spell"))==6||Data->GetIntegerField(TEXT("spell"))==7))
        {
            const auto Source=Data->GetObjectField(TEXT("source_targets"))->GetObjectField(Key);
            U.NumberFrame=Source->GetNumberField(TEXT("number_frame"));U.NumberStaggerZ=Source->GetNumberField(TEXT("number_stagger_z"));
        }
        if(bRock)
        {
            const auto* M=Rock.Find(R.Slot);if(!M){Error=TEXT("碎岩術目標時序缺失");return false;}
            U.HitFrame=M->Hit;U.NumberFrame=M->Number;U.NumberStaggerZ=DragonRock::NumberStagger(U.Tile);
            U.DisplayAmount=R.SourceReceipt->GetNumberField(TEXT("display_amount"));
            U.Player=Create(Data->GetObjectField(TEXT("recipient")),U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
        }
        if(bForbid)
        {
            const auto* Moment=Forbid.Find(R.Slot);U.HitFrame=bTurnPoison?3:Moment->Hit;U.NumberFrame=U.HitFrame+2;
            U.DisplayAmount=bTurnPoison?FCString::Atoi64(*R.SourceReceipt->GetStringField(TEXT("display_amount_exact"))):R.SourceReceipt->GetNumberField(TEXT("display_amount"));U.NumberStaggerZ=30*(FMath::Abs(U.Tile.X)%2);
            const auto RecipientDefinition=Data->GetObjectField(R.bMiss?TEXT("recipient_miss"):TEXT("recipient"));
            U.Player=Create(RecipientDefinition,U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
        }
        if(bSupport)
        {
            if(bStatus)
            {
                const auto* M=Status.Find(R.Slot);U.HitFrame=M->Arrival;U.SourceLabel=FString::Printf(TEXT("slot%d"),R.Slot);
                U.Player=Create(Data->GetObjectField(TEXT("recipient")),U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
            }
            else if(bBuff)
            {
                const auto* M=Buff.Find(R.Slot);if(!M){Error=TEXT("強化術目標時序缺失");return false;}
                U.HitFrame=M->Hit;U.SourceLabel=FString::Printf(TEXT("slot%d"),R.Slot);U.NumberStaggerZ=30*(FMath::Abs(U.Tile.X)%2);
                if(auto* Mesh=RecipientMeshes.FindRef(R.Slot).Get())if(auto* Asset=Mesh->GetSkeletalMeshAsset())
                {const auto B=Asset->GetBounds();U.HeadHeight=(B.Origin.Z+B.BoxExtent.Z)*Mesh->GetComponentScale().Z;}
                U.Player=Create(Data->GetObjectField(TEXT("recipient")),U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
            }
            else if(bRewind)
            {
                const auto* Moment=Rewind.Find(R.Slot);if(!Moment){Error=TEXT("行動術目標時序缺失");return false;}
                U.HitFrame=Moment->Hit;U.SourceLabel=FString::Printf(TEXT("slot%d"),R.Slot);
                U.NumberStaggerZ=30*(FMath::Abs(U.Tile.X)%2);
                if(auto* Mesh=(*Actor)->FindComponentByClass<USkeletalMeshComponent>())if(auto* Asset=Mesh->GetSkeletalMeshAsset())
                {const auto B=Asset->GetBounds();U.HeadHeight=(B.Origin.Z+B.BoxExtent.Z)*Mesh->GetComponentScale().Z;}
                U.Player=Create(Data->GetObjectField(TEXT("recipient")),U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
            }
            else if(bDynamicHealing)
            {
                const auto* Moment=Healing.Recipients.FindByPredicate([&](const auto& M){return M.Slot==R.Slot;});
                if(!Moment){Error=TEXT("治療目標時序缺失");return false;}
                U.HitFrame=Moment->Heal;U.SourceLabel=FString::Printf(TEXT("slot%d"),R.Slot);
                U.NumberStaggerZ=Healing.Spell==15?28*U.Tile.Y+(Moment->Ordinal%2?16:0):0;
                if(auto* Mesh=(*Actor)->FindComponentByClass<USkeletalMeshComponent>())if(auto* Asset=Mesh->GetSkeletalMeshAsset())
                {const auto B=Asset->GetBounds();U.HeadHeight=(B.Origin.Z+B.BoxExtent.Z)*Mesh->GetComponentScale().Z;}
                U.Player=Create(Data->GetObjectField(TEXT("recipient")),U.Ground,TileGround,Error,R.Slot);if(U.Player<0)return false;
            }
            else
            {
                const auto Source=Data->GetObjectField(TEXT("source_targets"))->GetObjectField(Key);
                U.NumberStaggerZ=Source->GetNumberField(TEXT("number_stagger_z"));U.SourceLabel=Source->GetStringField(TEXT("source_label"));
            }
            U.NumberFrame=U.HitFrame+Data->GetNumberField(TEXT("number_offset"));
            if(!bRewind)U.DisplayAmount=R.SourceReceipt->GetNumberField(TEXT("display_amount"));
        }
        if(bAuthoredProfile)
        {
            U.NumberFrame=Data->GetNumberField(TEXT("number_frame"));
            U.DeathFrame=Data->GetNumberField(TEXT("death_start"))+Targets.Num()*Data->GetNumberField(TEXT("death_spacing"));
            if(R.HpAfter<=0){U.DeathPlayer=Create(Data->GetObjectField(TEXT("death")),U.Ground,TileGround,Error);if(U.DeathPlayer<0)return false;}
        }
        Targets.Add(U);
    }
    if(bAuthoredProfile)
    {
        TArray<int32> Order;for(int32 I=0;I<Targets.Num();++I)Order.Add(I);
        Order.StableSort([&](int32 A,int32 B){return Targets[A].Tile.SizeSquared()<Targets[B].Tile.SizeSquared();});
        for(int32 I=0;I<Order.Num();++I)Targets[Order[I]].DeathFrame=Data->GetNumberField(TEXT("death_start"))+I*Data->GetNumberField(TEXT("death_spacing"));
    }
    if(bRewind&&!PrepareRewind(Error))return false;
    if(bBuff&&!PrepareBuff(Error))return false;
    if(bStatus&&!PrepareStatus(Error))return false;
    if(bForbid&&!(bPoison?PreparePoison(Error):bParalysis?PrepareParalysis(Error):PrepareForbid(Error)))return false;
    if((bLightning||bRock)&&!PrepareLightningBodies(Error))return false;
    if(bRock&&!PrepareRockEffects(Error))return false;
    if(VolumeStreaming&&!VolumeStreaming->PrepareWholeClipResidency(Error))return false;
    return true;
}

bool UDragonMapSpellVfx::WarmupReady()
{
    if(bReady)return true;
    bool Ready=!VolumeStreaming||VolumeStreaming->WarmupReady();TSet<UNiagaraSystem*> Checked;
    if((bRewind||bBlaze||bSonic||bSeraph||bFairy||bOdin||bGargoyle)&&CasterMesh.IsValid())
    {CasterMesh->PrecachePSOs();Ready&=!CasterMesh->IsPSOPrecaching();}
    if(bLightning||bRock||bBlaze||bSonic||bSeraph||bFairy||bOdin||bGargoyle)for(const auto& Pair:RecipientMeshes)if(auto* Mesh=Pair.Value.Get())
    {Mesh->PrecachePSOs();Ready&=!Mesh->IsPSOPrecaching();}
    auto WarmActor=[&](AActor* Actor)
    {
        if(auto* Decal=Actor->FindComponentByClass<UDecalComponent>())
        {Decal->PrecachePSOs();Ready&=!Decal->GetPSOPrecacheComponentData().IsPSOPrecaching();}
        TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
        for(auto* Primitive:Primitives){Primitive->PrecachePSOs();Ready&=!Primitive->IsPSOPrecaching();}
        if(auto* FX=Actor->FindComponentByClass<UNiagaraComponent>())
        {
            auto* System=FX->GetAsset();if(!System){Ready=false;return;}
            if(!Checked.Contains(System))
            {
                Checked.Add(System);
#if WITH_EDITORONLY_DATA
                if(System->NeedsRequestCompile())System->RequestCompile(false);
                System->PollForCompilationComplete();Ready&=!System->HasOutstandingCompilationRequests(true);
#endif
                Ready&=System->IsReadyToRun();
#if WITH_EDITOR
                if(System->IsReadyToRun())for(const auto& Handle:System->GetEmitterHandles())
                    if(const auto* Emitter=Handle.GetInstance().GetEmitterData())for(auto* Renderer:Emitter->GetRenderers())
                    {TArray<UMaterialInterface*> Used;Renderer->GetUsedMaterials(nullptr,Used);for(auto* M:Used)if(M)Materials.AddUnique(M);}
#endif
            }
            FX->PrecachePSOs();Ready&=!FX->IsPSOPrecaching();
        }
    };
    for(const auto& E:Effects)if(E.Actor.IsValid())WarmActor(E.Actor.Get());
    for(AActor* Actor:RewindExtraActors)if(IsValid(Actor))WarmActor(Actor);
    for(AActor* Actor:BlazeActors)if(IsValid(Actor))WarmActor(Actor);
    for(AActor* Actor:SonicActors)if(IsValid(Actor))WarmActor(Actor);
    for(AActor* Actor:SeraphActors)if(IsValid(Actor))WarmActor(Actor);
    for(AActor* Actor:FairyActors)if(IsValid(Actor))WarmActor(Actor);
    for(AActor* Actor:OdinActors)if(IsValid(Actor))WarmActor(Actor);
    for(auto Sub:OdinPasses)if(IsValid(Sub))Ready&=Sub->WarmupReady();
    for(AActor* Actor:GargoyleActors)if(IsValid(Actor))WarmActor(Actor);
    for(auto Sub:GargoylePasses)if(IsValid(Sub))Ready&=Sub->WarmupReady();
#if WITH_EDITOR
    PendingShaders=0;
    for(UMaterialInterface* M:Materials)
    {
        auto* Resource=M->GetMaterialResource(GMaxRHIShaderPlatform);
        if(!Resource||!Resource->IsGameThreadShaderMapComplete())
        {
            ++PendingShaders;Ready=false;
            if(Resource&&!RequestedShaders.Contains(M)){RequestedShaders.Add(M);Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);}
        }
    }
#endif
    bReady=Ready;return Ready;
}
void UDragonMapSpellVfx::UpdateArea(double Frame)
{
    if(!bAuthoredProfile&&!bSupport&&!bForbid&&!bDragonFire&&!bLightning&&!bRock)return;
    for(auto& E:Effects)if(E.Actor.IsValid()&&!E.bProceduralBuffDart&&E.Definition->GetStringField(TEXT("anchor"))==TEXT("projectile"))
    {
        const auto& Flight=E.Definition->GetArrayField(TEXT("flight"));
        double Along=FMath::Clamp((Frame-Flight[0]->AsNumber())/(Flight[1]->AsNumber()-Flight[0]->AsNumber()),0.,1.);
        double Power=0;if(E.Definition->TryGetNumberField(TEXT("flight_ease_power"),Power))Along=FMath::Pow(Along,Power);
        double SquaredWeight=0;
        if(E.Definition->TryGetNumberField(TEXT("flight_ease_squared"),SquaredWeight))Along=Along*Along*SquaredWeight+Along*(1-SquaredWeight);
        else if(E.Definition->HasField(TEXT("flight_ease")))Along=Along*Along*.35+Along*.65;
        const FVector Correction=ProjectileEnd-ProjectileStart-ProjectileRotation.RotateVector(SourceEnd-SourceStart);
        E.NativePose=E.Actor->GetRootComponent()->GetRelativeTransform();
        E.Anchor->SetWorldTransform(FTransform(ProjectileRotation,ProjectileStart-ProjectileRotation.RotateVector(SourceStart)+Along*Correction));
        bool Facing=false;E.Definition->TryGetBoolField(TEXT("camera_facing"),Facing);
        if(Facing)E.Actor->SetActorRotation(bDragonFire?FRotationMatrix::MakeFromZ(Camera->GetActorLocation()-E.Actor->GetActorLocation()).ToQuat():Basis*E.NativePose.GetRotation());
    }
    if(bAuthoredProfile&&CasterMesh.IsValid())
        CasterMesh->GetOwner()->SetActorRotation(FRotator(0,(Center-Caster).Rotation().Yaw-90,0));
    if(Camera.IsValid())
    {
        auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
        const auto Defaults=Data->GetObjectField(TEXT("camera_post"))->GetObjectField(TEXT("post_process"));
        Post.bOverride_BloomThreshold=true;Post.BloomThreshold=Defaults->GetNumberField(TEXT("bloom_threshold"));
        Post.bOverride_BloomSizeScale=true;Post.BloomSizeScale=Defaults->GetNumberField(TEXT("bloom_size_scale"));
        const auto Curves=Data->GetObjectField(TEXT("camera_post"))->GetObjectField(TEXT("curves"));
        const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;
        if(Curves->TryGetArrayField(TEXT("PostProcessSettings.BloomIntensity"),Keys))
        {Post.bOverride_BloomIntensity=true;Post.BloomIntensity=JsonCurve(*Keys,Frame);}
        if(Curves->TryGetArrayField(TEXT("PostProcessSettings.VignetteIntensity"),Keys))
        {Post.bOverride_VignetteIntensity=true;Post.VignetteIntensity=JsonCurve(*Keys,Frame);}
    }
    for(const auto& L:Lights)if(auto* C=L.Component.Get())
        SetLightIntensity(C,L.Original*JsonCurve(L.Definition->GetObjectField(TEXT("curves"))->GetArrayField(TEXT("Intensity")),Frame)/FMath::Max(.0001,L.Definition->GetNumberField(TEXT("base_intensity"))));
}
void UDragonMapSpellVfx::RestoreScene()
{
    if(bRestored)return;bRestored=true;
    if((bAuthoredProfile||bSupport||bForbid||bDragonFire||bLightning||bRock||bBlaze||bSonic||bSeraph||bFairy)&&Camera.IsValid())Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
    if(bLightning||bRock)for(auto& U:Targets)if(U.bLightningOverlayCaptured)if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
    {
        Mesh->SetOverlayMaterial(U.OriginalLightningOverlay.Get());
        if(U.bLightningDecalCaptured)Mesh->SetReceivesDecals(U.bOriginalReceivesDecals);
    }
#if !UE_BUILD_SHIPPING
    if((bLightning||bRock)&&(Data->GetIntegerField(TEXT("spell"))==5||Data->GetIntegerField(TEXT("spell"))==6||Data->GetIntegerField(TEXT("spell"))==7||bRock)&&FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        bool Restored=true;int32 Count=0;
        for(const auto& U:Targets)if(U.bLightningDecalCaptured)
        {
            auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get();++Count;
            Restored&=Mesh&&bool(Mesh->bReceivesDecals)==U.bOriginalReceivesDecals&&Mesh->GetOverlayMaterial()==U.OriginalLightningOverlay.Get();
        }
        auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),Restored&&Count==Targets.Num());Check->SetNumberField(TEXT("bodies"),Count);
        FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
        UE_LOG(LogTemp,Display,TEXT("GS%02d_MAP_BODY_RESTORE %s"),Data->GetIntegerField(TEXT("spell")),*Text);
    }
#endif
    for(const auto& L:Lights)if(auto* C=L.Component.Get())SetLightIntensity(C,L.Original);
    if(bDragonFire&&CasterMesh.IsValid())CasterMesh->GetOwner()->SetActorTransform(DragonCasterTransform);
    if(bRewind)RestoreRewind();
    if(bStatus)for(auto& U:Targets)U.StatusVisual.Restore();
    if(bForbid)for(auto& U:Targets){if(bPoison)U.PoisonVisual.Restore();else if(bParalysis)U.ParalysisVisual.Restore();else U.ForbidVisual.Restore();}
    if(bBlaze)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=BlazeBodyDecals.Num();
#endif
        RestoreBlaze();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS29_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    if(bSonic)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=SonicBodyDecals.Num();
#endif
        RestoreSonic();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS30_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    if(bSeraph)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=SeraphBodyDecals.Num();
#endif
        RestoreSeraph();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS32_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    if(bFairy)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=FairyBodyDecals.Num();
#endif
        RestoreFairy();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS33_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    if(bOdin)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=OdinBodyDecals.Num();
#endif
        RestoreOdin();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS34_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    if(bGargoyle)
    {
#if !UE_BUILD_SHIPPING
        const int32 BodyCount=GargoyleBodyDecals.Num();
#endif
        RestoreGargoyle();
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            auto Check=MakeShared<FJsonObject>();Check->SetBoolField(TEXT("restored"),true);Check->SetNumberField(TEXT("bodies"),BodyCount);
            FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
            UE_LOG(LogTemp,Display,TEXT("GS35_MAP_BODY_RESTORE %s"),*Text);
        }
#endif
    }
    UpdateHeavyVolumeQuality(false);
    if(VolumeStreaming)VolumeStreaming->Stop();
}

void UDragonMapSpellVfx::UpdateHeavyVolumeQuality(bool bActive)
{
    int32 W=0,H=0;
    if(bActive&&GetWorld())if(auto* PC=GetWorld()->GetFirstPlayerController())PC->GetViewportSize(W,H);
    static IConsoleVariable* Variable=IConsoleManager::Get().FindConsoleVariable(TEXT("r.HeterogeneousVolumes.DownsampleFactor"));
    if(!Variable)return;
    const bool Heavy4K=bActive&&int64(W)*int64(H)>=int64(3200)*int64(1800);
    if(Heavy4K&&OriginalVolumeDownsample<0){OriginalVolumeDownsample=Variable->GetInt();Variable->Set(4,ECVF_SetByCode);}
    else if(!Heavy4K&&OriginalVolumeDownsample>=0){Variable->Set(OriginalVolumeDownsample,ECVF_SetByCode);OriginalVolumeDownsample=-1;}
}

bool UDragonMapSpellVfx::Advance(double Seconds,FString& Error)
{
    if(bFinished){UpdateHeavyVolumeQuality(false);return true;}
    if(!WarmupReady()){Error=TEXT("地圖特效尚未通過預載門禁");return false;}
    UpdateHeavyVolumeQuality(VolumeStreaming&&VolumeStreaming->HasRegisteredVolumes());
    auto* Sfx=GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>();
    if(!bStarted)
    {
        TArray<FVector2D> Deaths;for(const auto& U:Targets)if(U.Result.HpAfter<=0)Deaths.Add(FVector2D(U.Result.Slot,U.DeathFrame));
        Deaths.Sort([](const auto& A,const auto& B){return A.Y<B.Y;});
        TMap<FString,int32> Heals;for(const auto& U:Targets)if(bSupport)Heals.Add(U.SourceLabel,U.Result.Slot);
        float CasterPan=0;
        if(bSupport||bForbid||bDragonFire||bLightning||bRock||bBlaze||bSonic||bSeraph||bFairy||bOdin||bGargoyle)
        {
            FVector2D A,B;auto* PC=GetWorld()->GetFirstPlayerController();
            if(PC->ProjectWorldLocationToScreen(Caster,A)&&PC->ProjectWorldLocationToScreen(Center,B))CasterPan=FMath::Sign(A.X-B.X);
        }
        if(!bTurnPoison&&!Sfx->BeginMapSpell(Data->GetIntegerField(TEXT("spell")),Error,Deaths,Heals,CasterPan,bDynamicHealing?&Healing:nullptr,bRewind?&Rewind:nullptr,bBuff?&Buff:nullptr,bStatus?&Status:nullptr,bForbid?&Forbid:nullptr,bDragonFire?&DragonFire:nullptr,bRock?&Rock:nullptr,bBlaze?&Blaze:nullptr,bSonic?&Sonic:nullptr,bSeraph?&Seraph:nullptr,bFairy?&Fairy:nullptr,bOdin?&Odin:nullptr,bGargoyle?&Gargoyle:nullptr))return false;bStarted=true;
    }
    if(bRock)Seconds=RockViewDelta(Seconds);
    const double NextTime=FMath::Min(Time+((bDragonFire||bBlaze||bSonic||bSeraph||bFairy||bOdin||bGargoyle)?FMath::Min(Seconds,.1):Seconds),DurationFrames/24.);
    if((bDragonFire||bBlaze)&&VolumeStreaming)
    {
        TMap<UHeterogeneousVolumeComponent*,float> Frames;
        if(bBlaze)CollectBlazeVolumeFrames(NextTime*24.,Frames);
        else for(const auto& E:Effects)if(E.Actor.IsValid())
            if(auto* V=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
            {
                const auto* Recipient=DragonFire.Find(E.RecipientSlot);
                Frames.Add(V,Recipient?FDragonFireMapTimeline::RecipientVolumeFrame(NextTime*24.,Recipient->Hit):
                    FDragonFireMapTimeline::MapVolumeFrame(E.Definition->GetStringField(TEXT("label"))==TEXT("GSFX_Breath"),NextTime*24.));
            }
        const bool CanAdvance=VolumeStreaming->CanAdvanceVolumes(Frames,Seconds);
        Sfx->SetPresentationPaused(TEXT("map/spell"),!CanAdvance);
        if(!CanAdvance)return true;
    }
    const double PresentationDelta=NextTime-Time;
    Time=NextTime;
    const double Frame=Time*24;
    const double NativeFrame=bDynamicHealing?Healing.NativeFrame(Frame):bBuff?Buff.NativeFrame(Frame):bStatus?Status.NativeFrame(Frame):bForbid?Forbid.NativeFrame(Frame):Frame;
    if(!bTurnPoison&&!bBlaze&&!bSonic&&!bSeraph&&!bFairy&&!bOdin&&!bGargoyle)Players[0]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(FMath::Min(NativeFrame,Data->GetNumberField(TEXT("frames"))-1.000001)/24.),EUpdatePositionMethod::Play));
    if(!bTurnPoison){if(!bBlaze&&!bSonic&&!bSeraph&&!bFairy&&!bOdin&&!bGargoyle)UpdateArea(NativeFrame);Sfx->Update(TEXT("map/spell"),Time);}
    if(!bOdin&&!bGargoyle)for(auto& U:Targets)
    {
        if(!U.Actor.IsValid()){Error=TEXT("地圖法術目標提前釋放");return false;}
        const double Relative=Frame-U.HitFrame;
        const FVector Away=(U.Home-Caster).GetSafeNormal2D();
        const double Jolt=Sample(Relative,{{0,0},{1,14},{3,-4.2},{7,0}});
        const double Hop=Sample(Relative,{{0,0},{1,4},{3,0}});
        if(bAuthoredProfile)
        {
            const auto& Curves=Data->GetObjectField(TEXT("hit_curves"))->GetArrayField(U.Tile==FIntPoint::ZeroValue?TEXT("center"):TEXT("arm"));
            FVector Offset(JsonCurve(Curves,Frame,1),JsonCurve(Curves,Frame,2),JsonCurve(Curves,Frame,3));
            U.Actor->SetActorTransform(U.HomeTransform);U.Actor->SetActorLocation(U.Home+Basis.RotateVector(Offset));
            if(U.Result.HpAfter<=0&&Frame>=U.DeathFrame-1)
            {
                const auto& Death=Data->GetArrayField(TEXT("death_curve"));const double F=Frame-U.DeathFrame;
                U.Actor->SetActorLocation(U.Home+FVector(0,0,JsonCurve(Death,F,3)));
                U.Actor->SetActorRotation(FRotator(0,JsonCurve(Death,F,4),0).Quaternion()*U.HomeTransform.GetRotation());
                U.Actor->SetActorScale3D(U.HomeTransform.GetScale3D()*JsonCurve(Death,F,5));
                if(F>=Data->GetNumberField(TEXT("death_duration"))+1)U.Actor->SetActorHiddenInGame(true);
            }
        }
        else if(bDragonFire)
        {
            U.Actor->SetActorTransform(U.HomeTransform);
            if(!U.Result.bMiss)
            {
                const double Tilt=Sample(Relative,{{0,0},{2,-6},{9,0}});
                auto R=U.HomeTransform.Rotator();R.Pitch+=Tilt;U.Actor->SetActorRotation(R);
            }
        }
        else if(bLightning)
        {
            const FVector2D Offset=DragonLightningMap::Reaction(Frame,U.Result.bMiss,LightningStrikeFrames);
            U.Actor->SetActorLocation(U.Home+(Data->GetIntegerField(TEXT("spell"))==6?StormMapReaction(U,Frame):Data->GetIntegerField(TEXT("spell"))==7?DivineMapReaction(U,Frame):Away*Offset.X+FVector(0,0,Offset.Y)));
        }
        else if(bRock)U.Actor->SetActorLocation(U.Home+RockReaction(U,Frame));
        else if(bBlaze)
        {
            if(const auto* M=Blaze.Find(U.Result.Slot))
            {
                const auto Pose=FDragonBlazeMapTimeline::EvaluateUnitPose(*M,Blaze.CasterGround,Frame);
                U.Actor->SetActorLocation(U.Home+Pose.Offset);
                U.Actor->SetActorRotation(FRotator(0.,Pose.YawDeltaDeg,0.).Quaternion()*U.HomeTransform.GetRotation());
                U.Actor->SetActorScale3D(U.HomeTransform.GetScale3D()*Pose.ScaleMultiplier);
                if(Pose.bHidden)U.Actor->SetActorHiddenInGame(true);
            }
        }
        else if(bSonic)
        {
            if(const auto* M=Sonic.Find(U.Result.Slot))
            {
                const auto Pose=FDragonSonicMapTimeline::EvaluateUnitPose(*M,Sonic.Dir,Sonic.Side,Frame);
                U.Actor->SetActorLocation(U.Home+Pose.Offset);
                U.Actor->SetActorRotation(FRotator(0.,Pose.YawDeltaDeg,0.).Quaternion()*U.HomeTransform.GetRotation());
                U.Actor->SetActorScale3D(U.HomeTransform.GetScale3D()*Pose.ScaleMultiplier);
                if(Pose.bHidden)U.Actor->SetActorHiddenInGame(true);
            }
        }
        else if(bSeraph)
        {
            if(const auto* M=Seraph.Find(U.Result.Slot))
            {
                const FVector UnitSide=Camera.IsValid()?Camera->GetActorRightVector().GetSafeNormal2D():SeraphSwayRight;
                const auto Pose=FDragonSeraphMapTimeline::EvaluateUnitPose(*M,UnitSide,Frame);
                U.Actor->SetActorLocation(U.Home+Pose.Offset);
                U.Actor->SetActorRotation(FRotator(0.,Pose.YawDeltaDeg,0.).Quaternion()*U.HomeTransform.GetRotation());
                U.Actor->SetActorScale3D(U.HomeTransform.GetScale3D()*Pose.ScaleMultiplier);
                if(Pose.bHidden)U.Actor->SetActorHiddenInGame(true);
            }
        }
        else if(bFairy)
        {
            if(const auto* M=Fairy.Find(U.Result.Slot))
            {
                const auto Pose=FDragonFairyMapTimeline::EvaluateUnitPose(*M,Frame);
                U.Actor->SetActorLocation(U.Home+Pose.Offset);
                U.Actor->SetActorRotation((U.HomeTransform.Rotator()+Pose.RotDelta).Quaternion());
            }
        }
        else if(!bSupport&&!bForbid)U.Actor->SetActorLocation(U.Home+Away*Jolt+FVector(0,0,Hop));
        if(U.Player>=0)
        {
            const auto* Moment=bDynamicHealing?Healing.Recipients.FindByPredicate([&](const auto& M){return M.Slot==U.Result.Slot;}):nullptr;
            const double Local=FMath::Clamp(bDragonFire?FDragonFireMapTimeline::RecipientFrame(Frame,U.HitFrame):bBuff?Buff.RecipientFrame(Frame,*Buff.Find(U.Result.Slot),Data->GetNumberField(TEXT("prototype_hit"))):bRewind?Frame:Moment?Healing.RecipientFrame(Frame,*Moment,Data->GetNumberField(TEXT("prototype_hit")),Data->GetNumberField(TEXT("prototype_arrival"))):Frame-U.HitFrame+Data->GetNumberField(TEXT("prototype_hit")),0.,Data->GetNumberField(TEXT("frames"))-1.000001);
            // Niagara's authored lifecycle ends at frames-1. A float seconds
            // playback position rounds 154.999999 back to155 and deactivates
            // it. Stay ten native tick-resolution units inside that boundary.
            const double ForbidLocal=bForbid?FMath::Clamp(Frame-U.HitFrame+Data->GetObjectField(U.Result.bMiss?TEXT("recipient_miss"):TEXT("recipient"))->GetObjectField(TEXT("hostile_status"))->GetNumberField(TEXT("prototype_hit")),0.,Data->GetNumberField(TEXT("frames"))-1.01):Local;
            Players[U.Player]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float((bForbid?ForbidLocal:Local)/24.),EUpdatePositionMethod::Play));
        }
        if(U.DeathPlayer>=0)
        {
            const double Local=FMath::Clamp(Frame-U.DeathFrame+Data->GetNumberField(TEXT("prototype_death")),0.,Data->GetNumberField(TEXT("frames"))-1.000001);
            Players[U.DeathPlayer]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(Local/24.),EUpdatePositionMethod::Play));
        }
        if(Frame>=U.NumberFrame&&!U.bNumberSent)
        {U.bNumberSent=!bStatus&&(!bRewind||U.Result.bMiss);if(!bSupport&&!bFairy&&!U.Result.bMiss&&U.Result.HpBefore!=U.Result.HpAfter)Sfx->PlayUI(TEXT("num_dmg"));}
        // The original death sweep is still paused. Only this visual proxy
        // disappears after its one displayed result; no rule state changes.
        if(!bSupport&&!bFairy&&!bAuthoredProfile&&!bBlaze&&!bSonic&&!bSeraph&&U.Result.HpAfter<=0&&(bRock?Frame>=U.NumberFrame+40:Relative>=43))U.Actor->SetActorHiddenInGame(true);
    }
    if(bDragonFire)UpdateDragonFire(Frame);
    if(bLightning)UpdateLightning(Frame);
    if(bRock)UpdateRock(Frame);
    if(bBlaze)UpdateBlaze(Frame);
    if(bSonic)UpdateSonic(Frame);
    if(bSeraph)UpdateSeraph(Frame);
    if(bFairy)UpdateFairy(Frame);
    if(bOdin&&!UpdateOdin(Frame,Error))return false;
    if(bGargoyle&&!UpdateGargoyle(Frame,Error))return false;
    if(bDynamicHealing)UpdateDynamicHealing(Frame);
    if(bRewind)UpdateRewind(Frame);
    if(bBuff)UpdateBuff(Frame);
    if(bStatus)UpdateStatus(Frame);
    if(bForbid){if(bPoison)UpdatePoison(Frame);else if(bParalysis)UpdateParalysis(Frame);else UpdateForbid(Frame);}
    if(VolumeStreaming)VolumeStreaming->UpdateVolumeStreaming((bDragonFire||bBlaze)?PresentationDelta:Seconds);
    if(Frame>=DurationFrames)
    {
        bFinished=true;for(auto P:Players)if(P)P->Stop();
        for(auto& U:Targets)if(U.Actor.IsValid())U.Actor->SetActorTransform(U.HomeTransform);
        for(auto& E:Effects)if(E.Actor.IsValid())E.Actor->SetActorHiddenInGame(true);
        for(AActor* A:RewindExtraActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:BlazeActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:SonicActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:SeraphActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:FairyActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:OdinActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        for(AActor* A:GargoyleActors)if(IsValid(A))A->SetActorHiddenInGame(true);
        RestoreScene();
        if(!bTurnPoison)Sfx->Stop(TEXT("map/spell"));
    }
    return true;
}

void UDragonMapSpellVfx::Draw(FDragonCanvas& C)const
{
    if(!bStarted||bFinished||bStatus)return;
    if(bOdin){if(OdinPasses.IsValidIndex(ActiveOdinPass)&&IsValid(OdinPasses[ActiveOdinPass]))OdinPasses[ActiveOdinPass]->Draw(C);return;}
    if(bGargoyle){if(GargoylePasses.IsValidIndex(ActiveGargoylePass)&&IsValid(GargoylePasses[ActiveGargoylePass]))GargoylePasses[ActiveGargoylePass]->Draw(C);return;}
    auto* PC=GetWorld()->GetFirstPlayerController();int32 Width=0,Height=0;PC->GetViewportSize(Width,Height);if(Width<=0||Height<=0)return;
    for(const auto& U:Targets)
    {
        if(bRewind&&!U.Result.bMiss)continue;
        const double Age=Time*24-U.NumberFrame;if(Age<0||Age>((bSupport||bDragonFire||bBlaze||bSonic||bSeraph||bFairy)?Data->GetNumberField(TEXT("number_frames")):bAuthoredProfile?39:40))continue;
        const bool Storm=bLightning&&(Data->GetIntegerField(TEXT("spell"))==6||Data->GetIntegerField(TEXT("spell"))==7);
        const auto Style=(bAuthoredProfile||bSupport||bForbid||bDragonFire||Storm||bRock||bBlaze||bSonic||bSeraph||bFairy)?Data->GetObjectField(TEXT("number_style")):nullptr;
        const double Rise=Style?JsonCurve(Style->GetArrayField(TEXT("rise_curve")),Age):Sample(Age,{{0,0},{2,8},{5,14},{34,44},{40,48}});
        const double Scale=Style?JsonCurve(Style->GetArrayField(TEXT("scale_curve")),Age):Sample(Age,{{0,.2},{2,1.3},{5,1},{34,1},{40,0}});
        const FVector Delta=Basis.UnrotateVector(U.Home-Center);const int32 TX=FMath::RoundToInt(Delta.X/100),TY=FMath::RoundToInt(Delta.Y/100);
        const double RowHeight=(bSupport||bDragonFire||Storm||bRock||bBlaze||bSonic||bSeraph||bFairy)?U.NumberStaggerZ:Style?Style->GetNumberField(TEXT("stagger_z"))*(FMath::Abs(U.Tile.X)%2):TX==0?(TY==1?70:TY==0?38:TY==-1?-16:0):0;
        FVector2D Screen,Top,Shadow;
        double RightOffset=0,CenterExtra=0;bool AtHead=false;
        if(Style){Style->TryGetNumberField(TEXT("right_cm"),RightOffset);Style->TryGetNumberField(TEXT("center_right_cm"),CenterExtra);Style->TryGetBoolField(TEXT("head_relative"),AtHead);}
        if(U.Tile==FIntPoint::ZeroValue)RightOffset+=CenterExtra;
        if(bBuff&&!U.Result.bMiss)RightOffset+=(Style->GetNumberField(TEXT("icon_size_cm"))*.5+Style->GetNumberField(TEXT("icon_gap_cm"))*.5)*Scale;
        const FVector ScreenRight=FRotationMatrix(PC->PlayerCameraManager->GetCameraRotation()).GetUnitAxis(EAxis::Y).GetSafeNormal2D();
        const FVector Position=U.Ground+Basis.RotateVector(FVector(0,Style?Style->GetNumberField(TEXT("offset_y")):-10,(AtHead?U.HeadHeight:0)+(bBuff?FMath::Max(Style->GetNumberField(TEXT("base_z")),U.HeadHeight+16):Style?Style->GetNumberField(TEXT("base_z")):190)+RowHeight+Rise))+ScreenRight*RightOffset;
        const FVector CameraUp=FRotationMatrix(PC->PlayerCameraManager->GetCameraRotation()).GetUnitAxis(EAxis::Z);
        const double WorldSize=(Style?Style->GetNumberField(TEXT("world_size")):44)*Scale*(U.Result.bBoss&&!bSupport&&!bFairy?1.2:1.);
        if(!PC->ProjectWorldLocationToScreen(Position,Screen)||!PC->ProjectWorldLocationToScreen(Position+CameraUp*WorldSize,Top))continue;
        PC->ProjectWorldLocationToScreen(Position+Basis.RotateVector(FVector(0,2,-2.5)),Shadow);
        const float Pixels=FVector2D::Distance(Screen,Top)*1080/Height;
        const FString Text=U.Result.bMiss?TEXT("MISS"):(bSupport||bFairy)?FString::Printf(TEXT("+%lld"),U.DisplayAmount):FString::Printf(TEXT("-%lld"),((bForbid||bRock||bBlaze||bSonic||bSeraph)?U.DisplayAmount:FMath::Max(int64(0),U.Result.HpBefore-U.Result.HpAfter)));
        // Use the same CC Optima face as the battle UI. The frozen map film's
        // TextRender font and example damage values are deliberately absent.
        if(bDragonFire||bLightning||bRock||bBlaze||bSonic||bSeraph||bFairy||bOdinSubpass||bGargoyleSubpass)
        {
            const int32 Size=FMath::Max(1,FMath::RoundToInt(Pixels));const auto Font=C.Font(Size,false,true);
            const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            const FVector2D Extent=Measure->Measure(Text,Font);const double PixelScale=Height/1080.;
            const double Baseline=(FMath::CeilToFloat(Font.Size*(4.f/3.f)*.921f)-Measure->GetMaxCharacterHeight(Font)-Measure->GetBaseline(Font))/C.S;
            const double HalfWidth=C.Measure(Text,Size,false,true)*PixelScale*.5;
            const double TopY=Screen.Y+(-Pixels*.5+Baseline)*PixelScale;
            U.NumberGlyphBounds=FVector4(Screen.X-HalfWidth,TopY,Screen.X+HalfWidth,TopY+Extent.Y/C.S*PixelScale);
            if(bRock&&RockPages.Num()>1&&(U.NumberGlyphBounds.X<0||U.NumberGlyphBounds.Y<0||U.NumberGlyphBounds.Z>Width||U.NumberGlyphBounds.W>Height))continue;
            U.LastNumberDrawFrame=Time*24;
        }
        const float SavedShadow=C.ShadowAlpha;C.ShadowAlpha=0;
        if(Style&&((!bDragonFire&&!Storm&&!bRock&&!bBlaze&&!bSonic&&!bSeraph&&(!bSupport||bRewind||bBuff))||bFairy))
        {
            const FVector Right=FRotationMatrix(PC->PlayerCameraManager->GetCameraRotation()).GetUnitAxis(EAxis::Y).GetSafeNormal2D();
            const FVector ToCamera=(PC->PlayerCameraManager->GetCameraLocation()-Position).GetSafeNormal();
            const FVector Outline=bForbid&&U.Result.bMiss?FVector(34,34,40):Vec(Style,TEXT("outline"));
            for(int32 I=0;I<8;++I)
            {
                const double Angle=I*PI/4,OW=Style->GetNumberField(TEXT("outline_cm"))*Scale;
                const FVector Offset=Right*(OW*FMath::Cos(Angle))+FVector(0,0,OW*FMath::Sin(Angle))-ToCamera*(2.5*Scale);
                FVector2D Edge;if(PC->ProjectWorldLocationToScreen(Position+Offset,Edge))
                    C.Text(Edge.X/Width*C.W,Edge.Y/Height*1080-Pixels*.5,Text,FMath::Max(1,FMath::RoundToInt(Pixels)),C.RGB(Outline.X,Outline.Y,Outline.Z),false,true,.5);
            }
        }
        else C.Text(Shadow.X/Width*C.W,Shadow.Y/Height*1080-Pixels*.5,Text,FMath::Max(1,FMath::RoundToInt(Pixels)),bSupport?C.RGB(4,26,10):bDragonFire?C.RGB(40,6,2):C.RGB(20,10,6),false,true,.5);
        C.Text(Screen.X/Width*C.W,Screen.Y/Height*1080-Pixels*.5,Text,FMath::Max(1,FMath::RoundToInt(Pixels)),
            U.Result.bMiss?(bForbid?C.RGB(236,236,236):C.RGB(235,235,235)):(bBuff||bTurnPoison||bFairy)?C.RGB(Vec(Style,TEXT("color")).X,Vec(Style,TEXT("color")).Y,Vec(Style,TEXT("color")).Z):bSupport?C.RGB(40,215,85):bForbid?C.RGB(255,86,64):U.Result.bBoss?C.RGB(255,214,64):Style&&!bDragonFire&&!Storm&&!bRock&&!bBlaze&&!bSonic&&!bSeraph?C.RGB(255,86,64):C.RGB(255,64,40),false,true,.5);
        C.ShadowAlpha=SavedShadow;
    }
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("time"),Time);O->SetBoolField(TEXT("started"),bStarted);O->SetBoolField(TEXT("finished"),bFinished);
    O->SetNumberField(TEXT("effects"),Effects.Num());O->SetNumberField(TEXT("sequence_instances"),Players.Num());
    O->SetNumberField(TEXT("spell"),Data?Data->GetIntegerField(TEXT("spell")):-1);O->SetBoolField(TEXT("ready"),bReady);
    O->SetNumberField(TEXT("skeletal_bindings"),SkeletalBindings);O->SetNumberField(TEXT("pending_material_shaders"),PendingShaders);
    O->SetNumberField(TEXT("lights_bound"),Lights.Num());O->SetBoolField(TEXT("scene_restored"),bRestored);
    O->SetBoolField(TEXT("action_reset"),bRewind);O->SetBoolField(TEXT("rewind_caster_pose"),bRewindPrepared);
    if(bRewind&&CasterMesh.IsValid())
    {
        const auto* Mesh=CasterMesh.Get();
        bool MaterialsRestored=!bRewindPrepared&&Mesh->GetNumMaterials()==RewindOriginalMaterials.Num();
        for(int32 I=0;I<RewindOriginalMaterials.Num();++I)MaterialsRestored&=Mesh->GetMaterial(I)==RewindOriginalMaterials[I];
        bool PrimitiveRestored=!bRewindPrepared;const auto& Current=Mesh->GetCustomPrimitiveData().Data;
        for(int32 I=0;I<11;++I)PrimitiveRestored&=FMath::IsNearlyEqual(Current.IsValidIndex(I)?Current[I]:0.f,RewindOriginalPrimitiveData.IsValidIndex(I)?RewindOriginalPrimitiveData[I]:0.f);
        O->SetBoolField(TEXT("rewind_materials_restored"),MaterialsRestored);
        O->SetBoolField(TEXT("rewind_lean_restored"),PrimitiveRestored);
        O->SetStringField(TEXT("rewind_caster_instance"),Mesh->GetOwner()->GetPathName());
    }
    if(bStatus)
    {
        TArray<TSharedPtr<FJsonValue>> Geometry;
        for(const auto& E:Effects)if(E.Actor.IsValid()&&E.Definition->HasField(TEXT("status_role")))
        {
            auto G=MakeShared<FJsonObject>();G->SetNumberField(TEXT("slot"),E.RecipientSlot);G->SetStringField(TEXT("role"),E.Definition->GetStringField(TEXT("status_role")));
            G->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());G->SetBoolField(TEXT("hidden"),E.Actor->IsHidden()||E.bRecipientAbsent);Geometry.Add(MakeShared<FJsonValueObject>(G));
        }
        O->SetArrayField(TEXT("status_effects"),Geometry);
    }
    O->SetBoolField(TEXT("hostile_status_spell"),bForbid);O->SetBoolField(TEXT("turn_poison"),bTurnPoison);
    if(bForbid)
    {
        TArray<TSharedPtr<FJsonValue>> Geometry;
        for(const auto& E:Effects)if(E.Actor.IsValid())
        {
            auto G=MakeShared<FJsonObject>();G->SetNumberField(TEXT("slot"),E.RecipientSlot);G->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));
            G->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());G->SetBoolField(TEXT("hidden"),E.Actor->IsHidden());
            if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
            {
                G->SetStringField(TEXT("system"),GetPathNameSafe(N->GetAsset()));
                G->SetBoolField(TEXT("active"),N->IsActive());G->SetBoolField(TEXT("component_visible"),N->IsVisible());
                G->SetNumberField(TEXT("desired_age"),N->GetDesiredAge());G->SetNumberField(TEXT("seek_delta"),N->GetSeekDelta());
                G->SetStringField(TEXT("component_location"),N->GetComponentLocation().ToString());
                if(E.SurfaceMesh.IsValid())
                {G->SetStringField(TEXT("surface_mesh"),E.SurfaceMesh->GetSkeletalMeshAsset()->GetPathName());G->SetStringField(TEXT("surface_location"),E.SurfaceMesh->GetComponentLocation().ToString());}
                const auto Instance=N->GetSystemInstanceController();const bool Valid=Instance.IsValid()&&Instance->IsValid();
                G->SetBoolField(TEXT("system_instance"),Valid);
                if(Valid){G->SetNumberField(TEXT("simulation_age"),Instance->GetAge());G->SetBoolField(TEXT("complete"),Instance->IsComplete());}
            }
            Geometry.Add(MakeShared<FJsonValueObject>(G));
        }
        O->SetArrayField(TEXT("hostile_effects"),Geometry);
    }
    O->SetBoolField(TEXT("status_spell"),bStatus);O->SetBoolField(TEXT("buff"),bBuff);O->SetNumberField(TEXT("pose_echo_units"),bBuff&&Buff.Spell==19?Targets.Num():0);O->SetNumberField(TEXT("buff_weapons"),Buff.Weapons.Num());
    O->SetBoolField(TEXT("support"),bSupport);O->SetBoolField(TEXT("dynamic_recipients"),bDynamicHealing);O->SetNumberField(TEXT("duration_frames"),DurationFrames);
    if(bDynamicHealing){O->SetNumberField(TEXT("last_heal_frame"),Healing.Last);O->SetNumberField(TEXT("pulse1_frame"),Healing.Pulse1);O->SetNumberField(TEXT("pulse2_frame"),Healing.Pulse2);}
    int32 Suppressed=0;for(const auto& E:Effects)if(E.bRecipientAbsent)++Suppressed;
    O->SetNumberField(TEXT("suppressed_recipient_effects"),Suppressed);
    if(VolumeStreaming)O->SetObjectField(TEXT("volume_streaming"),VolumeStreaming->Diagnostics());
    O->SetBoolField(TEXT("heavy_volume_4k_override"),OriginalVolumeDownsample>=0);
    O->SetBoolField(TEXT("dragon_fire"),bDragonFire);
    O->SetBoolField(TEXT("lightning"),bLightning);
    O->SetBoolField(TEXT("blaze"),bBlaze);
    if(bBlaze)O->SetObjectField(TEXT("blaze_detail"),BlazeDiagnostics());
    O->SetBoolField(TEXT("sonic"),bSonic);
    if(bSonic)O->SetObjectField(TEXT("sonic_detail"),SonicDiagnostics());
    O->SetBoolField(TEXT("seraph"),bSeraph);
    if(bSeraph)O->SetObjectField(TEXT("seraph_detail"),SeraphDiagnostics());
    O->SetBoolField(TEXT("fairy"),bFairy);
    if(bFairy)O->SetObjectField(TEXT("fairy_detail"),FairyDiagnostics());
    O->SetBoolField(TEXT("odin"),bOdin);
    if(bOdin)O->SetObjectField(TEXT("odin_detail"),OdinDiagnostics());
    O->SetBoolField(TEXT("gargoyle"),bGargoyle);
    if(bGargoyle)O->SetObjectField(TEXT("gargoyle_detail"),GargoyleDiagnostics());
    if(bRock)O->SetObjectField(TEXT("rock"),RockDiagnostics());
    if(bLightning)
    {
        TArray<TSharedPtr<FJsonValue>> EffectsState;
        for(const auto& E:Effects)if(E.Actor.IsValid())
        {
            auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));
            R->SetNumberField(TEXT("slot"),E.RecipientSlot);R->SetBoolField(TEXT("absent"),E.bRecipientAbsent);
            if(E.bStormAdapted)
            {
                const auto Actual=E.Actor->GetActorTransform();
                R->SetStringField(TEXT("storm_a"),E.StormA.ToString());R->SetStringField(TEXT("storm_b"),E.StormB.ToString());
                R->SetNumberField(TEXT("storm_transform_error_cm"),FMath::Max(FVector::Distance(Actual.GetLocation(),E.StormA),FVector::Distance(DragonStorm::End(Actual),E.StormB)));
            }
            R->SetBoolField(TEXT("hit_only_hidden_for_miss"),E.bHiddenForMiss);
            if(!E.NativeMaterialBindings.IsEmpty())R->SetObjectField(TEXT("native_material_clock"),MaterialClock.Inspect(E.NativeMaterialBindings,Time*24));
            if(!E.NativeNiagaraParameters.Values.IsEmpty())R->SetObjectField(TEXT("native_niagara_parameters"),E.NativeNiagaraParameters.Inspect());
            if(E.Definition->HasField(TEXT("world_to_source"))&&E.Anchor.IsValid())
                R->SetObjectField(TEXT("native_world_space"),DragonSpellWorldSpaceDiagnostics(E.WorldMaterial.Get(),E.Anchor->GetComponentTransform(),E.Definition,Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector));
            R->SetBoolField(TEXT("hidden"),E.Actor->IsHidden());R->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());
            R->SetStringField(TEXT("scale"),E.Actor->GetActorScale3D().ToString());
            if(auto* P=E.Actor->FindComponentByClass<UPrimitiveComponent>())R->SetBoolField(TEXT("component_visible"),P->IsVisible());
            else if(auto* C=E.Actor->GetRootComponent())R->SetBoolField(TEXT("component_visible"),C->IsVisible());
            if(E.Definition->HasField(TEXT("source_miss_offset")))
                R->SetNumberField(TEXT("miss_offset_correction"),DragonLightningMap::StrikeOffset(LightningMisses.Contains(E.RecipientSlot),E.Definition->GetNumberField(TEXT("source_miss_offset")),LightningMissDistance));
            EffectsState.Add(MakeShared<FJsonValueObject>(R));
        }
        O->SetArrayField(TEXT("lightning_effects"),EffectsState);
    }
    if(bDragonFire)
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        for(const auto& E:Effects)if(E.Actor.IsValid())
        {
            auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));
            R->SetNumberField(TEXT("slot"),E.RecipientSlot);R->SetBoolField(TEXT("hidden"),E.Actor->IsHidden());R->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());
            R->SetStringField(TEXT("rotation"),E.Actor->GetActorRotation().ToString());R->SetStringField(TEXT("scale"),E.Actor->GetActorScale3D().ToString());
            if(!E.NativeMaterialBindings.IsEmpty())R->SetObjectField(TEXT("native_material_clock"),MaterialClock.Inspect(E.NativeMaterialBindings,Time*24));
            if(auto* V=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
            {R->SetNumberField(TEXT("volume_frame"),V->Frame);R->SetBoolField(TEXT("blocking"),V->bIssueBlockingRequests);R->SetBoolField(TEXT("component_visible"),V->IsVisible());}
            Rows.Add(MakeShared<FJsonValueObject>(R));
        }
        O->SetArrayField(TEXT("dragon_effects"),Rows);
    }
    TArray<TSharedPtr<FJsonValue>> Rows;for(const auto& U:Targets)
    {
        auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("slot"),U.Result.Slot);R->SetNumberField(TEXT("hit_frame"),U.HitFrame);
        R->SetBoolField(TEXT("number_sent"),U.bNumberSent);R->SetBoolField(TEXT("miss"),U.Result.bMiss);
        R->SetNumberField(TEXT("number_frame"),U.NumberFrame);R->SetNumberField(TEXT("death_frame"),U.DeathFrame);R->SetBoolField(TEXT("death_effect"),U.DeathPlayer>=0);
        R->SetNumberField(TEXT("display_amount"),(bSupport||bForbid||bRock||bBlaze||bSonic||bSeraph||bFairy)?U.DisplayAmount:FMath::Max(int64(0),U.Result.HpBefore-U.Result.HpAfter));
        R->SetStringField(TEXT("number_kind"),bFairy?TEXT("healing"):(bForbid||bRock||bBlaze||bSonic||bSeraph)?(U.Result.bMiss?TEXT("miss"):TEXT("damage")):bStatus?TEXT("none"):bRewind?(U.Result.bMiss?TEXT("miss"):TEXT("none")):bBuff?(U.Result.bMiss?TEXT("miss"):TEXT("buff")):bSupport?TEXT("healing"):TEXT("damage"));
        if(bBuff&&Buff.Spell==19)
        {
            auto* Live=RecipientMeshes.FindRef(U.Result.Slot).Get();int32 Count=0,Shared=0;double MaxPosition=0,MaxAngle=0;
            for(const auto& E:Effects)if(E.RecipientSlot==U.Result.Slot&&E.Actor.IsValid()&&E.Definition->HasField(TEXT("pose_echo")))
            {
                auto* Ghost=E.Actor->FindComponentByClass<USkeletalMeshComponent>();if(!Ghost)continue;++Count;
                Shared+=Live&&Live->GetSkeletalMeshAsset()==Ghost->GetSkeletalMeshAsset();
                const auto Expected=U.PoseHistory.At(Time*24-E.Definition->GetObjectField(TEXT("pose_echo"))->GetNumberField(TEXT("lag_frames")));
                const auto& Actual=Ghost->GetBoneSpaceTransforms();
                for(int32 I=0;I<FMath::Min(Expected.Num(),Actual.Num());++I)
                {MaxPosition=FMath::Max(MaxPosition,FVector::Dist(Expected[I].GetTranslation(),Actual[I].GetTranslation()));MaxAngle=FMath::Max(MaxAngle,Expected[I].GetRotation().AngularDistance(Actual[I].GetRotation()));}
            }
            R->SetStringField(TEXT("pose_source_mesh"),GetPathNameSafe(Live?Live->GetSkeletalMeshAsset():nullptr));
            R->SetNumberField(TEXT("pose_echo_instances"),Count);R->SetNumberField(TEXT("pose_echo_shared_meshes"),Shared);R->SetNumberField(TEXT("pose_history_samples"),U.PoseHistory.Samples.Num());
            R->SetNumberField(TEXT("echo_pose_position_error"),MaxPosition);R->SetNumberField(TEXT("echo_pose_angle_error"),MaxAngle);
        }
        if(bRewind)if(auto* Mesh=U.Actor.IsValid()?U.Actor->FindComponentByClass<USkeletalMeshComponent>():nullptr)
        {
            const auto& CPD=Mesh->GetCustomPrimitiveData().Data;
            R->SetNumberField(TEXT("stone_cut_z"),CPD.IsValidIndex(12)?CPD[12]:-1000000);
            R->SetNumberField(TEXT("stone_edge"),CPD.IsValidIndex(14)?CPD[14]:0);
        }
        if(bStatus)R->SetObjectField(TEXT("status_visual"),U.StatusVisual.Diagnostics());
        if(bLightning||bRock)
        {
            if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
            {
                R->SetStringField(TEXT("body_overlay"),GetPathNameSafe(Mesh->GetOverlayMaterial()));
                R->SetBoolField(TEXT("body_overlay_expected"),Mesh->GetOverlayMaterial()==(U.Result.bMiss?U.OriginalLightningOverlay.Get():U.LightningBody.Material.Get()));
            }
            if(U.LightningBody.Material.IsValid())R->SetObjectField(TEXT("native_material_clock"),MaterialClock.Inspect({U.LightningBody},Time*24));
        }
        if(bForbid)R->SetObjectField(TEXT("hostile_status"),bPoison?U.PoisonVisual.Diagnostics():bParalysis?U.ParalysisVisual.Diagnostics():U.ForbidVisual.Diagnostics());
        R->SetNumberField(TEXT("proxy_displacement"),U.Actor.IsValid()?FVector::Dist(U.Home,U.Actor->GetActorLocation()):-1);
        R->SetBoolField(TEXT("proxy_valid"),U.Actor.IsValid());R->SetBoolField(TEXT("proxy_hidden"),U.Actor.IsValid()&&U.Actor->IsHidden());
        auto* PC=GetWorld()->GetFirstPlayerController();FVector2D Screen;int32 W=0,H=0;PC->GetViewportSize(W,H);
        const bool Projected=PC->ProjectWorldLocationToScreen(U.Ground+FVector(0,0,190),Screen);
        R->SetBoolField(TEXT("number_on_screen"),Projected&&Screen.X>=0&&Screen.X<W&&Screen.Y>=0&&Screen.Y<H);
        R->SetNumberField(TEXT("screen_x"),Screen.X);R->SetNumberField(TEXT("screen_y"),Screen.Y);
        if(!U.StormContactSocket.IsNone())
        {
            auto Contact=MakeShared<FJsonObject>();FVector2D ContactScreen;
            const bool Visible=PC->ProjectWorldLocationToScreen(U.StormContact,ContactScreen);
            Contact->SetStringField(TEXT("socket"),U.StormContactSocket.ToString());
            Contact->SetStringField(TEXT("position"),U.StormContact.ToString());
            Contact->SetStringField(TEXT("ground"),U.Ground.ToString());
            Contact->SetStringField(TEXT("body_offset"),U.StormBodyOffset.ToString());
            Contact->SetStringField(TEXT("burst_offset"),U.StormBurstOffset.ToString());
            Contact->SetNumberField(TEXT("source_height"),U.StormSourceContactHeight);
            Contact->SetBoolField(TEXT("on_screen"),Visible&&ContactScreen.X>=0&&ContactScreen.X<W&&ContactScreen.Y>=0&&ContactScreen.Y<H);
            R->SetObjectField(TEXT("storm_contact"),Contact);
        }
        if(bDragonFire||bLightning||bRock||bBlaze||bSonic||bSeraph||bFairy||bOdinSubpass||bGargoyleSubpass)
        {
            const bool Recent=U.LastNumberDrawFrame>=0&&FMath::Abs(Time*24-U.LastNumberDrawFrame)<2;
            R->SetBoolField(TEXT("number_drawn_recently"),Recent);
            const auto& B=U.NumberGlyphBounds;
            R->SetBoolField(TEXT("number_glyph_fully_visible"),Recent&&B.X>=0&&B.Y>=0&&B.Z<=W&&B.W<=H);
            TArray<TSharedPtr<FJsonValue>> Rect;for(double V:{B.X,B.Y,B.Z,B.W})Rect.Add(MakeShared<FJsonValueNumber>(V));R->SetArrayField(TEXT("number_glyph_bounds"),Rect);
        }
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    O->SetArrayField(TEXT("targets"),Rows);return O;
}
void UDragonMapSpellVfx::EndPlay(const EEndPlayReason::Type Reason)
{
    UpdateHeavyVolumeQuality(false);
    RestoreScene();
    for(auto P:Players)if(P)P->Stop();
    for(auto& E:Effects)
    {if(E.Actor.IsValid())E.Actor->Destroy();if((!E.bAttached||bBuff||bStatus)&&E.Anchor.IsValid())E.Anchor->DestroyComponent();}
    for(AActor* A:BlazeActors)if(IsValid(A))A->Destroy();
    for(AActor* A:SonicActors)if(IsValid(A))A->Destroy();
    for(AActor* A:SeraphActors)if(IsValid(A))A->Destroy();
    for(AActor* A:FairyActors)if(IsValid(A))A->Destroy();
    for(AActor* A:OdinActors)if(IsValid(A))A->Destroy();
    for(auto Sub:OdinPasses)if(IsValid(Sub))Sub->DestroyComponent();
    for(AActor* A:GargoyleActors)if(IsValid(A))A->Destroy();
    for(auto Sub:GargoylePasses)if(IsValid(Sub))Sub->DestroyComponent();
    for(auto A:SequenceActors)if(IsValid(A))A->Destroy();
    Effects.Empty();BlazeActors.Empty();SonicActors.Empty();SeraphActors.Empty();FairyActors.Empty();OdinActors.Empty();OdinPasses.Empty();GargoyleActors.Empty();GargoylePasses.Empty();Players.Empty();SequenceActors.Empty();
    if(!bOdinSubpass&&!bGargoyleSubpass&&GetWorld()&&GetWorld()->GetGameInstance())GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>()->Stop(TEXT("map/spell"));
    Super::EndPlay(Reason);
}
