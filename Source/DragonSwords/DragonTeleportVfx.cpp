#include "DragonTeleportVfx.h"
#include "DragonSfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "MaterialShared.h"
#include "ShaderCompilerCore.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/GameInstance.h"
#include "Dom/JsonObject.h"
namespace {
FVector V3(const TSharedPtr<FJsonObject>& D,const TCHAR* Name)
{const auto& A=D->GetArrayField(Name);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
FMovieSceneObjectBindingID BId(FGuid Id){return FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Id));}
}
bool UDragonTeleportVfx::Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Recipient,ACineCameraActor* InCamera,
    FVector OriginGround,FVector DestinationGround,FVector InDestinationBody,FQuat Basis,bool Far,FString& Error)
{
    Data=Definition;Mesh=Recipient;Camera=InCamera;Ground[0]=OriginGround;Ground[1]=DestinationGround;DestinationBody=InDestinationBody;bFar=Far;
    if(!Recipient||!InCamera){Error=TEXT("傳送缺少實際棋子或固定地圖相機");return false;}
    Collection=Cast<UMaterialParameterCollection>(FSoftObjectPath(Data->GetStringField(TEXT("collection"))).ResolveObject());
    if(!Collection){Error=TEXT("傳送共享參數未預載");return false;}
    for(const auto& Pair:Data->GetObjectField(TEXT("native_scalar_curves"))->Values)
    {
        FDragonTeleportNativeCurve Curve;if(!Curve.Read(Pair.Value->AsObject(),Error))return false;Curves.Add(FString(*Pair.Key),MoveTemp(Curve));
        SavedScalars.Add(FString(*Pair.Key),UKismetMaterialLibrary::GetScalarParameterValue(this,Collection,FName(*Pair.Key)));
    }
    for(const auto& Pair:Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"))->Values)
    {FDragonTeleportNativeCurve Curve;if(!Curve.Read(Pair.Value->AsObject(),Error))return false;Curves.Add(FString(*Pair.Key),MoveTemp(Curve));}
    OriginalPost=InCamera->GetCineCameraComponent()->PostProcessSettings;
    const auto& Cpd=Recipient->GetCustomPrimitiveData().Data;
    for(int32 I=0;I<5;++I)SavedCpd[I]=Cpd.IsValidIndex(15+I)?Cpd[15+I]:0;
    bSaved=true;
    // Physics-asset bounds omit the chibi hair/head. Use the full accepted
    // mesh bounds in the current component transform, without shrinking by
    // BoundsScale, so the native arrival threshold starts above all vertices.
    const FBox Bounds=Recipient->GetSkeletalMeshAsset()->GetImportedBounds().GetBox().TransformBy(Recipient->GetComponentTransform());
    NativeTop=Bounds.Max.Z-Ground[0].Z;
    Height=FMath::Max(60.,NativeTop+12.);
    WidthScale=FMath::Max(1.,FMath::Max(Bounds.GetExtent().X,Bounds.GetExtent().Y)/50.);
    WidthScale=FMath::Min(WidthScale,3.);
    Recipient->SetCustomPrimitiveDataFloat(15,1);Recipient->SetCustomPrimitiveDataFloat(16,1000000);
    Recipient->SetCustomPrimitiveDataFloat(17,-1000000);Recipient->SetCustomPrimitiveDataFloat(18,Ground[0].Z);Recipient->SetCustomPrimitiveDataFloat(19,Height);
    for(int32 I=0;I<Recipient->GetNumMaterials();++I)Materials.AddUnique(Recipient->GetMaterial(I));
    for(int32 Part=0;Part<2;++Part)
    {
        const auto P=Data->GetObjectField(TEXT("parts"))->GetObjectField(Part?TEXT("B"):TEXT("A"));
        NativeGround[Part]=V3(Data->GetObjectField(TEXT("vfx"))->GetObjectField(TEXT("cells")),Part?TEXT("B"):TEXT("A"));
        auto* Seq=Cast<ULevelSequence>(FSoftObjectPath(P->GetStringField(TEXT("sequence"))).ResolveObject());
        if(!Seq){Error=TEXT("傳送原生序列未預載");return false;}
        FMovieSceneSequencePlaybackSettings Settings;Settings.bDisableCameraCuts=true;Settings.bPauseAtEnd=true;
        Settings.FinishCompletionStateOverride=EMovieSceneCompletionModeOverride::ForceRestoreState;
        ALevelSequenceActor* Owner=nullptr;auto* Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Seq,Settings,Owner);
        if(!Player){Error=TEXT("傳送序列建立失敗");return false;}Players.Add(Player);SequenceActors.Add(Owner);
        Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(0.f,EUpdatePositionMethod::Jump));
        for(const auto& V:P->GetArrayField(TEXT("actors")))
        {
            const auto Row=V->AsObject();FGuid Id;if(!FGuid::Parse(Row->GetStringField(TEXT("binding")),Id))return false;
            const auto Bound=Player->GetBoundObjects(BId(Id));
            if(Bound.Num()!=1||!Cast<AActor>(Bound[0])){Error=TEXT("傳送特效演員綁定缺失");return false;}
            FDragonTeleportActor E;E.Actor=Cast<AActor>(Bound[0]);E.Part=Part;E.bBillboard=Row->GetBoolField(TEXT("billboard"));
            auto* Anchor=NewObject<USceneComponent>(GetOwner());GetOwner()->AddInstanceComponent(Anchor);Anchor->SetMobility(EComponentMobility::Movable);Anchor->RegisterComponent();
            const FString Label=Row->GetStringField(TEXT("label"));
            const bool Glyph=Label.StartsWith(TEXT("GSFX_Glyph")),Column=Label.StartsWith(TEXT("GSFX_Column"));
            // Map pawn geometry varies; glyphs retain the accepted tile size,
            // while the column/particles cover the actual recipient body.
            const FVector Scale=Glyph?FVector::OneVector:FVector(WidthScale,WidthScale,FMath::Max(1.,Height/143.));
            FTransform Placement(Basis,Ground[Part]-Basis.RotateVector(NativeGround[Part]*Scale),Scale);Anchor->SetWorldTransform(Placement);E.Anchor=Anchor;
            E.Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
            if(!E.Actor->AttachToComponent(Anchor,FAttachmentTransformRules::KeepRelativeTransform)){Error=TEXT("傳送特效掛點建立失敗");return false;}
            if(Glyph||Column)
            {
                auto* C=E.Actor->FindComponentByClass<UMeshComponent>();if(!C)return false;
                auto* M=C->CreateDynamicMaterialInstance(0);if(!M)return false;E.Material=M;
                M->SetVectorParameterValue(TEXT("Ctr"),FLinearColor(Ground[Part].X,Ground[Part].Y,Ground[Part].Z));
                if(Column)M->SetScalarParameterValue(TEXT("Hc"),300*Scale.Z);Materials.AddUnique(M);
            }
            TInlineComponentArray<UPrimitiveComponent*> Primitives(E.Actor.Get());
            for(auto* C:Primitives)for(int32 I=0;I<C->GetNumMaterials();++I)if(auto* M=C->GetMaterial(I))Materials.AddUnique(M);
            Effects.Add(E);
        }
    }
    if(Effects.Num()!=88){Error=TEXT("傳送特效數量與接受版本不符");return false;}
    Evaluate();return true;
}
bool UDragonTeleportVfx::WarmupReady()
{
    if(bReady)return true;bool Ready=true;
    if(Mesh.IsValid()){Mesh->PrecachePSOs();Ready&=!Mesh->IsPSOPrecaching();}
    for(const auto& E:Effects)if(E.Actor.IsValid())
    {TInlineComponentArray<UPrimitiveComponent*> Cs(E.Actor.Get());for(auto* C:Cs){C->PrecachePSOs();Ready&=!C->IsPSOPrecaching();}}
#if WITH_EDITOR
    PendingShaders=0;
    for(UMaterialInterface* M:Materials)if(M)
    {
        auto* R=M->GetMaterialResource(GMaxRHIShaderPlatform);
        if(!R||!R->IsGameThreadShaderMapComplete())
        {Ready=false;++PendingShaders;if(R&&!RequestedShaders.Contains(M)){RequestedShaders.Add(M);R->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);}}
    }
#endif
    bReady=Ready;return Ready;
}
double UDragonTeleportVfx::Scalar(const TCHAR* Name,double Frame)const
{const auto* C=Curves.Find(Name);return C?C->AtFrame(Frame):0.;}
double UDragonTeleportVfx::AdaptCut(double Value,int32 Part)const
{
    if(Value>1000)return 1000000.;if(Value< -1000)return -1000000.;
    return Ground[Part].Z+(Value-NativeGround[Part].Z)*(Height/143.);
}
void UDragonTeleportVfx::Evaluate()
{
    if(!Mesh.IsValid()||!Camera.IsValid()||Players.Num()!=2)return;
    for(int32 I=0;I<2;++I)Players[I]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FMath::Min(149.,I?FrameB:FrameA)/24.,EUpdatePositionMethod::Jump));
    for(const auto& Pair:Data->GetObjectField(TEXT("native_scalar_curves"))->Values)
    {
        const FString Key(*Pair.Key);double Value=Scalar(*Key,Key.EndsWith(TEXT("B"))?FrameB:FrameA);
        if(Key==TEXT("Dep"))Value=AdaptCut(Scalar(TEXT("Dep"),FrameA),0);
        if(Key==TEXT("Arr"))Value=AdaptCut(Scalar(TEXT("Arr"),FrameB),1);
        UKismetMaterialLibrary::SetScalarParameterValue(this,Collection,FName(*Key),Value);
    }
    double Dep=AdaptCut(Scalar(TEXT("Dep"),FrameA),0),Arr=-1000000.;
    if(DepartureReleased()&&!bBodyMoved)Dep=Ground[0].Z-Height-100.;
    if(bBodyMoved)
    {
        Mesh->GetOwner()->SetActorLocation(DestinationBody);
        Dep=FrameB<69.?Ground[1].Z-Height-100.:1000000.;
        Arr=FrameB<67.?Ground[1].Z+Height+100.:AdaptCut(Scalar(TEXT("Arr"),FrameB),1);
    }
    Mesh->SetCustomPrimitiveDataFloat(16,Dep);Mesh->SetCustomPrimitiveDataFloat(17,Arr);
    Mesh->SetCustomPrimitiveDataFloat(18,Ground[bBodyMoved?1:0].Z);
    for(auto& E:Effects)if(E.bBillboard&&E.Actor.IsValid())
    {const FVector Toward=Camera->GetActorLocation()-E.Actor->GetActorLocation();if(!Toward.IsNearlyZero())E.Actor->SetActorRotation(FRotationMatrix::MakeFromZ(Toward).Rotator());}
    auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
    Post.bOverride_BloomIntensity=true;Post.bOverride_BloomThreshold=true;Post.bOverride_BloomSizeScale=true;
    // Only accepted bloom, never the demo camera transform or exposure.
    const double BloomA=Scalar(TEXT("PostProcessSettings.BloomIntensity"),FMath::Min(FrameA,86.));
    const double BloomB=Scalar(TEXT("PostProcessSettings.BloomIntensity"),FMath::Max(FrameB,86.));
    Post.BloomIntensity=FMath::Max(BloomA,BloomB);Post.BloomThreshold=2.;Post.BloomSizeScale=3.;
}
bool UDragonTeleportVfx::Advance(double Seconds,bool CameraReady,int32 CostCommits,int32 PositionCommits,FString& Error)
{
    if(!FMath::IsFinite(Seconds)||Seconds<0){Error=TEXT("傳送呈現時間無效");return false;}
    if(!WarmupReady())return true;
    if(!bStarted)
    {
        if(!CameraReady||CostCommits<1)return true;
        if(!GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>()->BeginTeleport(Error))return false;bStarted=true;
    }
    const double Step=FMath::Min(Seconds,.1)*24.;
    FrameA=FMath::Min(150.,FrameA+Step);if(PositionCommits<1)FrameA=FMath::Min(FrameA,66.);
    if(bFar)
    {
        const bool AlreadyArrivalView=bArrivalView;
        if(FrameA>=86.)bArrivalView=true;
        if(AlreadyArrivalView&&CameraReady)
        {if(FrameB==0)FrameB=61.;FrameB=FMath::Min(150.,FrameB+Step);}
    }
    else FrameB=FrameA;
    if(PositionCommits<2)
    {
        FrameB=FMath::Min(FrameB,67.);
        if(!bFar)FrameA=FrameB;
    }
    bBodyMoved=PositionCommits>=2;Evaluate();
    auto* Sfx=GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>();
    Sfx->Update(TEXT("map/teleportA"),FrameA/24.);Sfx->Update(TEXT("map/teleportB"),FrameB/24.);return true;
}
void UDragonTeleportVfx::Restore()
{
    if(bRestored)return;bRestored=true;
    if(bSaved&&Mesh.IsValid())for(int32 I=0;I<5;++I)Mesh->SetCustomPrimitiveDataFloat(15+I,SavedCpd[I]);
    if(bSaved&&Camera.IsValid())Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
    if(bSaved&&Collection)for(const auto& Pair:SavedScalars)UKismetMaterialLibrary::SetScalarParameterValue(this,Collection,FName(*Pair.Key),Pair.Value);
    if(GetWorld()&&GetWorld()->GetGameInstance())
    {auto* S=GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>();S->Stop(TEXT("map/teleportA"));S->Stop(TEXT("map/teleportB"));}
    for(ULevelSequencePlayer* P:Players)if(P)P->Stop();for(ALevelSequenceActor* A:SequenceActors)if(A)A->Destroy();
    for(auto& E:Effects)if(E.Anchor.IsValid())E.Anchor->DestroyComponent();
}
void UDragonTeleportVfx::EndPlay(const EEndPlayReason::Type Reason){Restore();Super::EndPlay(Reason);}
TSharedRef<FJsonObject> UDragonTeleportVfx::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("ready"),bReady);O->SetBoolField(TEXT("started"),bStarted);
    O->SetBoolField(TEXT("far"),bFar);O->SetBoolField(TEXT("arrival_view"),bArrivalView);O->SetBoolField(TEXT("body_moved"),bBodyMoved);
    O->SetNumberField(TEXT("frame_a"),FrameA);O->SetNumberField(TEXT("frame_b"),FrameB);O->SetNumberField(TEXT("actors"),Effects.Num());
    O->SetNumberField(TEXT("height"),Height);O->SetNumberField(TEXT("native_top"),NativeTop);O->SetNumberField(TEXT("pending_shaders"),PendingShaders);O->SetBoolField(TEXT("restored"),bRestored);
    if(Mesh.IsValid()){const auto& C=Mesh->GetCustomPrimitiveData().Data;TArray<TSharedPtr<FJsonValue>> Values;
        for(int32 I=15;I<20;++I)Values.Add(MakeShared<FJsonValueNumber>(C.IsValidIndex(I)?C[I]:0));O->SetArrayField(TEXT("cpd"),Values);
        O->SetStringField(TEXT("body_location"),Mesh->GetOwner()->GetActorLocation().ToString());}
    return O;
}
