#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/Scene.h"
#include "TeleportNativeCurve.h"
#include "DragonTeleportVfx.generated.h"
class ULevelSequencePlayer;class ALevelSequenceActor;class USkeletalMeshComponent;class ACineCameraActor;
class UMaterialParameterCollection;class UMaterialInterface;
struct FDragonTeleportActor
{
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<USceneComponent> Anchor;
    TWeakObjectPtr<class UMaterialInstanceDynamic> Material;
    bool bBillboard=false;
    int32 Part=0;
};
// Visual consumer only. Original source owns target/cost/XP/coordinates.
UCLASS()
class UDragonTeleportVfx : public UActorComponent
{
    GENERATED_BODY()
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Recipient,ACineCameraActor* Camera,
        FVector OriginGround,FVector DestinationGround,FVector DestinationBody,FQuat Basis,bool Far,FString& Error);
    bool WarmupReady();
    bool Advance(double Seconds,bool CameraReady,int32 CostCommits,int32 PositionCommits,FString& Error);
    bool ArrivalView()const{return bArrivalView;}
    bool DepartureReleased()const{return FrameA>=66.;}
    bool ArrivalReleased()const{return FrameB>=67.;}
    bool CompleteReleased()const{return FrameA>=150.&&FrameB>=150.;}
    bool ReadyForRules()const{return bReady;}
    TSharedRef<FJsonObject> Diagnostics()const;
    void Restore();
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
private:
    void Evaluate();
    double Scalar(const TCHAR* Name,double Frame)const;
    double AdaptCut(double Value,int32 Part)const;
    TSharedPtr<FJsonObject> Data;
    TMap<FString,FDragonTeleportNativeCurve> Curves;
    UPROPERTY() TArray<TObjectPtr<ULevelSequencePlayer>> Players;
    UPROPERTY() TArray<TObjectPtr<ALevelSequenceActor>> SequenceActors;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> Materials;
    UPROPERTY() TObjectPtr<UMaterialParameterCollection> Collection;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    TWeakObjectPtr<ACineCameraActor> Camera;
    TArray<FDragonTeleportActor> Effects;
    TMap<FString,float> SavedScalars;
    TSet<UMaterialInterface*> RequestedShaders;
    FPostProcessSettings OriginalPost;
    FVector Ground[2],NativeGround[2],DestinationBody;
    float SavedCpd[5]={};
    double FrameA=0,FrameB=0,Height=137,WidthScale=1,NativeTop=0;
    bool bFar=false,bArrivalView=false,bStarted=false,bReady=false,bRestored=false,bBodyMoved=false,bSaved=false;
    int32 PendingShaders=0;
};
