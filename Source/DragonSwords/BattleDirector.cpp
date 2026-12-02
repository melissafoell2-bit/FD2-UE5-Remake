#include "BattleDirector.h"
#include "SpellReactionClock.h"
#include "SpellPresentationHolds.h"
#include "BattleBodyAnchors.h"
#include "WindStageMotion.h"
#include "Algo/IsSorted.h"
#include "DragonBlendAnimInstance.h"
#include "DragonGameInstance.h"
#include "DragonBattleStageManager.h"
#include "DragonRenderReadiness.h"
#include "DragonActionVfx.h"
#include "BattleMotionCurves.h"
#include "DragonSpellVfx.h"
#include "DragonUnitStatusVfx.h"
#include "DragonSfx.h"
#include "DragonCanvas.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/StaticMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Materials/MaterialInterface.h"
#include "ContentStreaming.h"
#include "ShaderCompiler.h"
#include "HAL/IConsoleManager.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "WorldPartition/WorldPartitionActorContainerID.h"
#include "GameFramework/PlayerController.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/QualifiedFrameTime.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SLeafWidget.h"

namespace {
double Ease(double T){T=FMath::Clamp(T,0.,1.);return T*T*(3-2*T);}
double Out(double T){return 1-FMath::Pow(1-FMath::Clamp(T,0.,1.),3.);}
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{const auto& V=O->GetArrayField(Key);return FVector(V[0]->AsNumber(),V[1]->AsNumber(),V[2]->AsNumber());}
FString ObjectPath(FString P){return P.Contains(TEXT("."))?P:P+TEXT(".")+FPaths::GetBaseFilename(P);}

struct FDragonBridgeSwayField
{
    int32 K=0,Frames=0;
    double PeriodSeconds=8.,X0=0.,X1=1.;
    FVector C=FVector::ZeroVector;
    TArray<FVector> T,W;
    FVector SampleRawWpoUe(const FVector& PosUe,double FrameFloat)const
    {
        if(K<2||Frames<2||T.Num()<Frames*K||W.Num()<Frames*K||FMath::IsNearlyEqual(X0,X1))return FVector::ZeroVector;
        const FVector PBl(-PosUe.X*.01,PosUe.Y*.01,PosUe.Z*.01);
        const double U=FMath::Clamp((PBl.X-X0)/(X1-X0),0.,1.)*double(K-1);
        const int32 I0=FMath::Clamp(FMath::FloorToInt(U),0,K-2);
        const double Wu=U-double(I0);
        double V=FMath::Fmod(FrameFloat,double(Frames));
        if(V<0.)V+=double(Frames);
        const int32 J0=FMath::FloorToInt(V)%Frames;
        const int32 J1=(J0+1)%Frames;
        const double Wv=V-FMath::FloorToDouble(V);
        const FVector TBl=FMath::Lerp(FMath::Lerp(T[J0*K+I0],T[J0*K+I0+1],Wu),FMath::Lerp(T[J1*K+I0],T[J1*K+I0+1],Wu),Wv);
        const FVector OBl=FMath::Lerp(FMath::Lerp(W[J0*K+I0],W[J0*K+I0+1],Wu),FMath::Lerp(W[J1*K+I0],W[J1*K+I0+1],Wu),Wv);
        const FVector Q=PBl-C;
        const FVector Cross(OBl.Y*Q.Z-OBl.Z*Q.Y,OBl.Z*Q.X-OBl.X*Q.Z,OBl.X*Q.Y-OBl.Y*Q.X);
        const FVector DBl=TBl+Cross;
        return FVector(-DBl.X*100.,DBl.Y*100.,DBl.Z*100.);
    }
    FVector SampleDeltaUe(const FVector& NominalUe,double SeqSeconds)const
    {
        const double SeqFrames=FMath::Fmod(FMath::Max(0.,SeqSeconds),PeriodSeconds)*(double(Frames)/PeriodSeconds);
        const FVector W0=SampleRawWpoUe(NominalUe,0.);
        return SampleRawWpoUe(NominalUe-W0,SeqFrames)-W0;
    }
};

const FDragonBridgeSwayField* GetBridgeSwayField(const FString& LevelPath)
{
    static bool bLoaded=false;
    static TMap<FString,FDragonBridgeSwayField> Fields;
    if(!bLoaded)
    {
        bLoaded=true;
        FString JsonText;TSharedPtr<FJsonObject> Root;
        if(FFileHelper::LoadFileToString(JsonText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/battle-bridge-sway.json")))&&
           FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText),Root)&&Root)
        {
            const TSharedPtr<FJsonObject>* MapsObj=nullptr;
            if(Root->TryGetObjectField(TEXT("maps"),MapsObj)&&MapsObj)
            {
                for(const auto& Pair:(*MapsObj)->Values)
                {
                    const auto Obj=Pair.Value->AsObject();if(!Obj)continue;
                    FDragonBridgeSwayField F;
                    F.K=Obj->GetIntegerField(TEXT("K"));
                    F.Frames=Obj->GetIntegerField(TEXT("frames"));
                    F.PeriodSeconds=Obj->GetNumberField(TEXT("period_seconds"));
                    F.X0=Obj->GetNumberField(TEXT("x0"));
                    F.X1=Obj->GetNumberField(TEXT("x1"));
                    F.C=Vec(Obj,TEXT("c"));
                    F.T.Reserve(F.Frames*F.K);F.W.Reserve(F.Frames*F.K);
                    for(const auto& RowVal:Obj->GetArrayField(TEXT("T")))
                        for(const auto& PtVal:RowVal->AsArray())
                        {const auto& A=PtVal->AsArray();F.T.Add(FVector(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()));}
                    for(const auto& RowVal:Obj->GetArrayField(TEXT("W")))
                        for(const auto& PtVal:RowVal->AsArray())
                        {const auto& A=PtVal->AsArray();F.W.Add(FVector(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()));}
                    Fields.Add(FString(*Pair.Key),MoveTemp(F));
                }
            }
        }
    }
    const FString Key=LevelPath.Contains(TEXT("."))?LevelPath.Left(LevelPath.Find(TEXT("."))):LevelPath;
    return Fields.Find(Key);
}

// CC battle_video.hp_bar: 8 px high, 0.6 shear, warm HP / green MP / crystal-blue EX,
// a white delayed chip, and a one-pixel highlight. Geometry remains reusable.
void Bar(FDragonCanvas& C,float X,float Y,float W,double Value,double Chip,double Max,int32 Kind)
{
    auto Quad=[&](float A,float B,FColor Left,FColor Right)
    {
        if(B<=A)return;Left.A=FMath::RoundToInt(Left.A*C.Opacity);Right.A=FMath::RoundToInt(Right.A*C.Opacity);
        const auto Handle=FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")));
        TArray<FSlateVertex> V;const auto T=C.G.GetAccumulatedRenderTransform();
        V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(T,FVector2f((X+A+4.8)*C.S,Y*C.S),FVector2f(.5,.5),Left));
        V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(T,FVector2f((X+B+4.8)*C.S,Y*C.S),FVector2f(.5,.5),Right));
        V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(T,FVector2f((X+B)*C.S,(Y+8)*C.S),FVector2f(.5,.5),Right));
        V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(T,FVector2f((X+A)*C.S,(Y+8)*C.S),FVector2f(.5,.5),Left));
        FSlateDrawElement::MakeCustomVerts(C.Out,C.L+4,Handle,V,{0,1,2,0,2,3},nullptr,0,0);
    };
    Quad(0,W,FColor(6,14,34,215),FColor(6,14,34,215));
    const float Fill=Max>0?W*FMath::Clamp(Value/Max,0.,1.):0,Trail=Max>0?W*FMath::Clamp(Chip/Max,0.,1.):0;
    Quad(Fill,Trail,FColor(255,244,230,235),FColor(255,244,230,235));
    const FColor FillL=Kind==2?FColor(175,225,255):Kind==1?FColor(170,246,180):FColor(255,236,150);
    const FColor FillR=Kind==2?FColor(76,148,242):Kind==1?FColor(60,176,96):FColor(236,160,40);
    Quad(0,Fill,FillL,FillR);
    if(Fill>2)C.Line(X+4.8,Y+.5,X+Fill+3,Y+.5,1,C.RGB(255,255,255,.47));
    const auto Edge=C.RGB(140,190,255,.35);C.Line(X+4.8,Y,X+W+4.8,Y,.5,Edge);C.Line(X+W+4.8,Y,X+W,Y+8,.5,Edge);
    C.Line(X+W,Y+8,X,Y+8,.5,Edge);C.Line(X,Y+8,X+4.8,Y,.5,Edge);
}

class SDragonBattleHud : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SDragonBattleHud){} SLATE_ARGUMENT(ABattleDirector*,Director) SLATE_END_ARGS()
    void Construct(const FArguments& A){D=A._Director;}
    virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1080};}
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Elements,int32 L,const FWidgetStyle&,bool)const override
    {
        if(!D.IsValid())return L;auto* GI=D->GetGameInstance<UDragonGameInstance>();auto* UI=GI->GetSubsystem<UDragonUiResources>();
        FDragonCanvas C(G,Elements,L,UI);const float Entry=Out(D->Clock/.35);C.Opacity=Entry;
        for(int32 Side=0;Side<2;++Side)
        {
            if(D->SingleActorCast()&&Side==1)continue;
            const auto& U=D->Sides[Side];if(!U.Data)continue;
            const double HitTime=D->Clock-U.HitAt;
            const bool Enemy=U.Data->GetIntegerField(TEXT("camp"))==2 || (!D->SupportCast() && U.ScreenSide==1);
            const bool Right=U.ScreenSide==1;
            const float Shake=!D->SupportCast()&&HitTime>=0&&HitTime<.22?9*FMath::Sin(HitTime*70)*(1-HitTime/.22):0;
            const float X=(Right?C.W-560+120*(1-Entry):40-120*(1-Entry))+Shake;
            const float Y=Right?40:890;
            const float X0=X+26,X1=X+494;
            C.Panel(Enemy?TEXT("battle_panel_enemy"):TEXT("battle_panel_friend"),X,Y);
            FString Name,JobName;
            ABattleDirector::ResolveHudLabels(UI,U.Data,Name,JobName);
            const bool bFriend=U.Data->GetIntegerField(TEXT("camp"))==0;
            const auto Numbers=U.Data->GetObjectField(TEXT("exact_numbers"));const FString Lv=Numbers->GetStringField(TEXT("level"));
            const double Shown=FMath::Lerp(U.HpBefore,U.Hp,Out(HitTime/.45));
            const double Chip=FMath::Max(Shown,FMath::Lerp(U.HpBefore,U.Hp,Ease((HitTime-.25)/.4)));
            if(bFriend)
            {
                C.Text(X0,Y+6,Name,36,C.RGB(244,248,255),true);
                if(!JobName.IsEmpty())C.Text(X0+C.Measure(Name,36,true)+16,Y+16,JobName,24,C.RGB(150,200,255));
                C.Text(X1,Y+5,Lv,36,C.RGB(244,248,255),false,true,1);
                C.Text(X1-C.Measure(Lv,36,false,true)-10,Y+15,TEXT("LV"),20,C.RGB(150,200,255),false,true,1);
                for(int32 Row=0;Row<3;++Row)
                {
                    const float By=Y+54+Row*31;
                    if(Row<2)
                    {
                        const bool MP=Row==1;const double Value=MP?U.Data->GetNumberField(TEXT("mp")):Shown;
                        const double Max=U.Data->GetNumberField(MP?TEXT("max_mp"):TEXT("max_hp"));
                        C.Text(X0,By,MP?TEXT("MP"):TEXT("HP"),20,C.RGB(150,200,255),false,true);
                        const FString MaxText=TEXT("/ ")+Numbers->GetStringField(MP?TEXT("max_mp"):TEXT("max_hp"));
                        const float Mw=C.Measure(MaxText,18,false,true);
                        C.Text(X1,By+2,MaxText,18,C.RGB(190,205,230),false,true,1);
                        C.Text(X1-Mw-8,By-5,FString::Printf(TEXT("%lld"),FMath::RoundToInt64(Value)),28,Value>=Max?C.RGB(244,248,255):C.RGB(150,236,150),false,true,1);
                        Bar(C,X0+44,By+8,X1-Mw-8-84-(X0+44),Value,MP?Value:Chip,Max,Row);
                    }
                    else
                    {
                        const double ExpVal=U.Data->GetNumberField(TEXT("experience"));
                        C.Text(X0,By,TEXT("EX"),20,C.RGB(150,200,255),false,true);
                        const FString MaxText=TEXT("/ 100");
                        const float Mw=C.Measure(MaxText,18,false,true);
                        C.Text(X1,By+2,MaxText,18,C.RGB(190,205,230),false,true,1);
                        C.Text(X1-Mw-8,By-5,Numbers->GetStringField(TEXT("experience")),28,C.RGB(162,218,255),false,true,1);
                        Bar(C,X0+44,By+8,X1-Mw-8-84-(X0+44),ExpVal,ExpVal,100.0,2);
                    }
                }
            }
            else
            {
                C.Text(X0,Y+12,Name,40,C.RGB(244,248,255),true);
                if(!JobName.IsEmpty())C.Text(X0+C.Measure(Name,40,true)+18,Y+24,JobName,26,C.RGB(150,200,255));
                C.Text(X1,Y+10,Lv,40,C.RGB(244,248,255),false,true,1);
                C.Text(X1-C.Measure(Lv,40,false,true)-10,Y+22,TEXT("LV"),22,C.RGB(150,200,255),false,true,1);
                for(int32 Row=0;Row<2;++Row)
                {
                    const bool MP=Row==1;const double Value=MP?U.Data->GetNumberField(TEXT("mp")):Shown;
                    const double Max=U.Data->GetNumberField(MP?TEXT("max_mp"):TEXT("max_hp"));const float By=Y+70+Row*38;
                    C.Text(X0,By,MP?TEXT("MP"):TEXT("HP"),22,C.RGB(150,200,255),false,true);
                    const FString MaxText=TEXT("/ ")+Numbers->GetStringField(MP?TEXT("max_mp"):TEXT("max_hp"));
                    const float Mw=C.Measure(MaxText,20,false,true);
                    C.Text(X1,By+2,MaxText,20,C.RGB(190,205,230),false,true,1);
                    C.Text(X1-Mw-8,By-6,FString::Printf(TEXT("%lld"),FMath::RoundToInt64(Value)),32,Value>=Max?C.RGB(244,248,255):C.RGB(150,236,150),false,true,1);
                    Bar(C,X0+44,By+9,X1-Mw-8-92-(X0+44),Value,MP?Value:Chip,Max,Row);
                }
            }
            if((U.Damage>0||U.Healing>0)&&HitTime>=0&&HitTime<=1.1&&U.Actor.IsValid())
            {
                FVector2D Screen;auto* PC=D->GetWorld()->GetFirstPlayerController();
                const FVector NumberPoint=U.Healing>0?DragonBattleBodyPoint(U.Actor.Get(),U.Art,TEXT("head"),170)+FVector(0,0,20):U.Actor->GetActorLocation()+FVector(0,0,190);
                if(PC&&PC->ProjectWorldLocationToScreen(NumberPoint,Screen))
                {
                    int32 ViewWidth=0,ViewHeight=0;PC->GetViewportSize(ViewWidth,ViewHeight);
                    if(ViewWidth<=0||ViewHeight<=0)continue;
                    const float Scale=HitTime<.12?1+.5*(1-HitTime/.12):1+.08*FMath::Sin(FMath::Min(1.,(HitTime-.12)/.18)*PI);
                    C.Opacity=Entry*(HitTime<.7?1:FMath::Max(0.,1-(HitTime-.7)/.4));
                    // Projection returns viewport pixels; Slate local units
                    // include macOS backing scale. Normalize once, rather
                    // than dividing pixels by the UI's local scale again.
                    // CC Optima face 1, six-pixel red stroke and Gaussian(10)
                    // orange glow. Assemble the actual source-owned value from
                    // one shared digit bank; no per-character number textures.
                    // Batch 205: rasterize each damage value ONCE at crisp max face (Size=117) and GPU-scale
                    // via Slate bilinear quad transform, eliminating 20-30 consecutive CreateTransient GPU stalls.
                    if(const auto* Brush=UI->DamageNumber(U.Healing>0?U.Healing:U.Damage,117,U.Healing>0))
                    {
                        const float DrawScale=FMath::Clamp((78.f*Scale)/117.f,0.1f,2.f);
                        const float DrawW=Brush->ImageSize.X*DrawScale;
                        const float DrawH=Brush->ImageSize.Y*DrawScale;
                        const float Nx=Screen.X/ViewWidth*C.W-DrawW*.5f;
                        const float Ny=Screen.Y/ViewHeight*1080-40*Out(HitTime/1.1)-DrawH*.5f;
                        FSlateDrawElement::MakeBox(Elements,L+7,C.Geo(Nx,Ny,DrawW,DrawH),Brush,ESlateDrawEffect::None,FLinearColor(1,1,1,C.Opacity));
                    }
                    C.Opacity=Entry;
                }
            }
        }
        C.Opacity=1;C.Rect(0,0,C.W,1080,FLinearColor(0,0,0,D->Fade),20);
        if(!D->Error.IsEmpty()||D->Clock==0)
        {
            FDragonCanvas Loading(G,Elements,L+21,UI);
            Loading.Text(C.W*.5,500,D->Error.IsEmpty()?GI->GetSubsystem<UDragonRenderReadiness>()->StatusText(TEXT("Battle")):D->Error,32,C.RGB(244,248,255),true,false,.5);
        }
        return L+30;
    }
    TWeakObjectPtr<ABattleDirector> D;
};
}

void ABattleDirector::ResolveHudLabels(const UDragonUiResources* UI,const TSharedPtr<FJsonObject>& Data,FString& OutName,FString& OutJob)
{
    OutName.Reset();OutJob.Reset();
    if(!Data)return;
    Data->TryGetStringField(TEXT("name"),OutName);
    int32 NameSid=-1;
    if(OutName.IsEmpty() && UI && Data->TryGetNumberField(TEXT("name_sid"),NameSid))OutName=UI->String(NameSid);
    // Normalize original string table's U+3000 ideographic spaces independently of Mac locale.
    OutName=OutName.Replace(TEXT("\u3000"),TEXT(" ")).TrimStartAndEnd();
    int32 Job=0;
    const FString RawJob=(UI && Data->TryGetNumberField(TEXT("job"),Job))?UI->String(150+Job):FString();
    const FString TrimmedJob=RawJob.Replace(TEXT("\u3000"),TEXT(" ")).TrimStartAndEnd();
    if(OutName.IsEmpty())OutName=TrimmedJob;
    if(!TrimmedJob.IsEmpty() && TrimmedJob!=TEXT("？？？") && TrimmedJob!=OutName)OutJob=TrimmedJob;
}

void ABattleDirector::ResolveBattleSide(bool bSupportCast,bool bSingleActorCast,int32 Slot,int32 ActorSlot,int32 PartnerSlot,int32 Camp,int32 ActorCamp,int32 PartnerCamp,int32& OutSide,int32& OutScreenSide)
{
    const int32 CasterScreenSide=ActorCamp==2?1:0;
    if(bSupportCast)
    {
        OutSide=Slot==ActorSlot?0:1;
        OutScreenSide=bSingleActorCast?CasterScreenSide:(Slot==ActorSlot?CasterScreenSide:1-CasterScreenSide);
        return;
    }
    int32 Side=Camp==2?1:0;
    const bool bActorEnemy=ActorCamp==2;
    const bool bPartnerEnemy=PartnerCamp==2;
    if(bActorEnemy!=bPartnerEnemy)
    {
        // Standard Friend/NPC vs Enemy battle: Enemy on the right (1), Friend/NPC on the left (0).
        Side=Camp==2?1:0;
    }
    else if(ActorCamp!=PartnerCamp)
    {
        // Scripted Friend (camp 0) vs NPC (camp 1) guardian duel (e.g., Ch25 D55 Fire Dragon vs Sol):
        // keep our player unit (camp 0) on the left (0) and the NPC challenger on the right (1).
        Side=Camp==0?0:1;
    }
    else
    {
        // Defensive fallback if any scripted non-support battle ever pairs identical camps.
        Side=Slot==PartnerSlot?0:1;
    }
    OutSide=Side;
    OutScreenSide=Side;
}

ABattleDirector::ABattleDirector(){PrimaryActorTick.bCanEverTick=true;}
void ABattleDirector::BeginPlay()
{
    Super::BeginPlay();GAreScreenMessagesEnabled = false;
    auto* GI=GetGameInstance<UDragonGameInstance>();const auto Environment=GI->BattleEnvironmentData();
    if(auto* StageMgr=GI->GetSubsystem<UDragonBattleStageManager>(); StageMgr && StageMgr->IsBattleStageActive())
    {
        StreamedBattleLevel=StageMgr->GetActiveBattleSublevel();
        bStreamedBattleSublevel=StreamedBattleLevel.IsValid();
    }
    auto* Readiness=GI->GetSubsystem<UDragonRenderReadiness>();
    bWarmBattleReentry=Readiness->IsScopeWarmInChapter(TEXT("Battle"));
    Readiness->Begin(TEXT("Battle"));
    if(GEngine&&GEngine->GameViewport)
    {
        Hud=SNew(SDragonBattleHud).Director(this);
        GEngine->GameViewport->AddViewportWidgetContent(Hud.ToSharedRef(),20);
    }
    auto Fail=[&](const FString& Why){Error=Why;GI->FlowError=Why;};
    if(!Environment){Fail(TEXT("戰鬥場景配置缺失"));return;}
    if(!GI->GetSubsystem<UDragonUiResources>()->DamageNumbersReady()){Fail(TEXT("CC 戰鬥數字資源缺失"));return;}
    TSharedPtr<FJsonObject> State;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GI->GetDiagnosticsJson()),State);
    const auto B=State->GetObjectField(TEXT("battle_presentation"));
    const auto SourceAction=State->GetObjectField(TEXT("source_action"));
    bItemLaserBattle=GI->ItemLaserBattleWorld();
    bCast=!bItemLaserBattle&&SourceAction->GetBoolField(TEXT("is_cast"));
    bFieldCast=!bItemLaserBattle&&GI->FieldCastWorld();
    if(bCast)
    {
        const auto Spell=GI->GlobalSpellData(SourceAction->GetIntegerField(TEXT("spell")));
        if(Spell){Spell->TryGetBoolField(TEXT("support"),bSupportCast);Spell->TryGetBoolField(TEXT("caster_only"),bCasterOnlyCast);}
    }
    int32 A=bCast?SourceAction->GetIntegerField(TEXT("actor")):B->GetIntegerField(TEXT("actor_slot"));
    int32 ReceiptPrimary=bCast?GI->CastPrimarySlot():B->GetIntegerField(TEXT("partner_slot"));
    if(bItemLaserBattle)
    {
        const auto ItemRcpt=GI->ActiveItemLaserReceiptData();
        if(!ItemRcpt){Fail(TEXT("光束炮座戰鬥回執缺失"));return;}
        ItemLaserActorSlot=ItemRcpt->GetIntegerField(TEXT("actor"));
        FIntPoint ActorCell=FIntPoint::ZeroValue;
        for(const auto& UV:State->GetArrayField(TEXT("units")))
        {
            const auto UObj=UV->AsObject();
            if(UObj&&UObj->GetIntegerField(TEXT("slot"))==ItemLaserActorSlot)
            {
                const auto C=UObj->GetObjectField(TEXT("cell"));
                ActorCell=FIntPoint(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
                break;
            }
        }
        int32 BestDist=INT32_MAX;
        for(const auto& TV:ItemRcpt->GetArrayField(TEXT("targets")))
        {
            const auto TObj=TV->AsObject();if(!TObj)continue;
            const auto C=TObj->GetObjectField(TEXT("cell"));
            const int32 Dist=FMath::Abs(C->GetIntegerField(TEXT("x"))-ActorCell.X)+FMath::Abs(C->GetIntegerField(TEXT("y"))-ActorCell.Y);
            if(ItemLaserTargetSlot<0 || Dist<BestDist)
            {
                BestDist=Dist;
                ItemLaserTargetSlot=TObj->GetIntegerField(TEXT("target"));
                bItemLaserPrimaryHit=!TObj->GetBoolField(TEXT("miss"));
                ItemLaserHpBefore=TObj->GetNumberField(TEXT("hp_before"));
                ItemLaserHpAfter=TObj->GetNumberField(TEXT("hp_after"));
                const int32 Loss=FMath::Max(0,FMath::RoundToInt(ItemLaserHpBefore-ItemLaserHpAfter));
                const int32 Disp=FMath::Max(0,FMath::RoundToInt(TObj->GetNumberField(TEXT("display_amount"))));
                ItemLaserDisplayDamage=Loss>0?Loss:Disp;
            }
        }
        A=ItemLaserActorSlot;
        ReceiptPrimary=ItemLaserTargetSlot;
    }
    bSelfCast=bSupportCast&&A==ReceiptPrimary;
    // GS25 is an authored caster-only showcase. Keep the real selected
    // recipient in the immutable receipt; it appears only on the map.
    const int32 P=bCasterOnlyCast?A:ReceiptPrimary;
    const auto CamData=Environment->GetArrayField(TEXT("cameras"))[0]->AsObject();
    const FString TargetCamName=CamData->GetStringField(TEXT("name"));
    if(bStreamedBattleSublevel&&StreamedBattleLevel.IsValid())
    {
        for(TActorIterator<ACineCameraActor> It(GetWorld());It;++It)
        {
            if(It->GetLevel()==StreamedBattleLevel.Get()&&It->GetName()==TargetCamName){Camera=*It;break;}
        }
    }
    if(!Camera.IsValid())
    {
        for(TActorIterator<ACineCameraActor> It(GetWorld());It;++It)if(It->GetName()==TargetCamName){Camera=*It;break;}
    }
    if(!Camera.IsValid()){Fail(TEXT("CC 原始戰鬥機位未找到"));return;}
    CameraBase.Location=Camera->GetActorLocation();CameraBase.Rotation=Camera->GetActorRotation();
    CameraBase.Focal=Camera->GetCineCameraComponent()->CurrentFocalLength;CameraBase.SensorWidth=Camera->GetCineCameraComponent()->Filmback.SensorWidth;
    IdleStageLocation=StageEnvelopeLocation=StageEnvelopePeakLocation=CameraBase.Location;StageEnvelopeReleaseStart=-1.;
    if(auto* PC=GetWorld()->GetFirstPlayerController())
    {
        PC->SetViewTarget(Camera.Get());
        PC->bShowMouseCursor=false;
        if(bStreamedBattleSublevel&&PC->PlayerCameraManager)
        {
            PC->PlayerCameraManager->SetGameCameraCutThisFrame();
        }
    }
    TArray<TSharedPtr<FJsonValue>> Formation=Environment->GetArrayField(TEXT("formation"));
    const FDragonCameraPose Pose{CameraBase.Location,CameraBase.Rotation,CameraBase.Focal};
    Formation.Sort([&](const auto& X,const auto& Y){return FDragonBattleCameraPolicy::ScreenX(Vec(X->AsObject(),TEXT("location")),Pose,CameraBase.SensorWidth)<FDragonBattleCameraPolicy::ScreenX(Vec(Y->AsObject(),TEXT("location")),Pose,CameraBase.SensorWidth);});
    if(Formation.Num()!=2){Fail(TEXT("戰鬥左右錨點不完整"));return;}
    SupportDividerX=FDragonBattleCameraPolicy::ScreenX((Vec(Formation[0]->AsObject(),TEXT("location"))+Vec(Formation[1]->AsObject(),TEXT("location")))*.5,Pose,CameraBase.SensorWidth);
    int32 ActorCamp=0,PartnerCamp=2;
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto UObj=V->AsObject();
        const int32 Slot=UObj->GetIntegerField(TEXT("slot"));
        const int32 Camp=UObj->GetIntegerField(TEXT("camp"));
        if(Slot==A)ActorCamp=Camp;
        if(Slot==P)PartnerCamp=Camp;
    }
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        auto Data=V->AsObject();const int32 Slot=Data->GetIntegerField(TEXT("slot"));if(Slot!=A&&Slot!=P)continue;
        int32 Side=0,ScreenSide=0;
        ResolveBattleSide(bSupportCast,SingleActorCast(),Slot,A,P,Data->GetIntegerField(TEXT("camp")),ActorCamp,PartnerCamp,Side,ScreenSide);
        auto& U=Sides[Side];
        U.ScreenSide=ScreenSide;
        if(U.Slot>=0){Fail(TEXT("此戰鬥尚未綁定同陣營呈現"));return;}
        U.Slot=Slot;U.Form=Data->GetIntegerField(TEXT("form"));U.Data=Data;U.Art=GI->BattleFormData(U.Form);
        const auto* PreCastTarget=bCast?GI->CastReceipt().Find(Slot):nullptr;
        const FDragonUnitStatusFlags InitialStatus=DragonExtractUnitStatus((PreCastTarget&&PreCastTarget->Unit)?PreCastTarget->Unit:Data);
        U.bInitialParalyzed=InitialStatus.bParalyzed;U.bInitialForbid=InitialStatus.bForbid;
        U.Hp=U.HpBefore=(bItemLaserBattle&&Slot==ItemLaserTargetSlot)?ItemLaserHpBefore:Data->GetNumberField(TEXT("hp"));U.Home=Vec(Formation[U.ScreenSide]->AsObject(),TEXT("location"));
        double HomeInset=0;U.Art->TryGetNumberField(TEXT("home_inset_cm"),HomeInset);
        const FVector TowardOther=(Vec(Formation[1-U.ScreenSide]->AsObject(),TEXT("location"))-U.Home).GetSafeNormal2D();
        const double Span=FVector::Dist2D(Vec(Formation[0]->AsObject(),TEXT("location")),Vec(Formation[1]->AsObject(),TEXT("location")));
        if(!FMath::IsFinite(HomeInset)||HomeInset<0||HomeInset>=Span*.4){Fail(TEXT("角色閃避留白超出章節站位"));return;}
        // The user chose normal left/right staging for support duets too.
        // Keep the caster's side, put its recipient opposite, and retain the
        // actual source camps. A self-cast still has just one real actor.
        U.Home+=TowardOther*HomeInset;
        const FVector R=Vec(Formation[U.ScreenSide]->AsObject(),TEXT("rotation"));U.Facing=FRotator(R.X,R.Y,R.Z);
        auto* Actor=GetWorld()->SpawnActor<ASkeletalMeshActor>(ASkeletalMeshActor::StaticClass(),U.Home,U.Facing);
        double Scale=1;U.Art->TryGetNumberField(TEXT("model_scale"),Scale);Actor->SetActorScale3D(FVector(Scale));
        U.Actor=Actor;auto* Mesh=Actor->GetSkeletalMeshComponent();Mesh->SetMobility(EComponentMobility::Movable);Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetSkeletalMeshAsset(Cast<USkeletalMesh>(FSoftObjectPath(U.Art->GetStringField(TEXT("mesh"))).ResolveObject()));
        if(!Mesh->GetSkeletalMeshAsset()){Fail(TEXT("角色共用網格未完成預載"));return;}
        const TArray<TSharedPtr<FJsonValue>>* Offset=nullptr;
        const bool HasOffset=U.Art->TryGetArrayField(TEXT("mesh_local_offset_cm"),Offset);
        double LocalYaw=0;
        const bool HasYaw=U.Art->TryGetNumberField(TEXT("mesh_local_yaw_deg"),LocalYaw)&&!FMath::IsNearlyZero(LocalYaw);
        if(HasOffset||HasYaw)
        {
            FVector RelOffset=FVector::ZeroVector;
            if(HasOffset)
            {
                if(Offset->Num()!=3){Fail(TEXT("角色模型錨點格式錯誤"));return;}
                RelOffset=FVector((*Offset)[0]->AsNumber(),(*Offset)[1]->AsNumber(),(*Offset)[2]->AsNumber());
            }
            // ASkeletalMeshActor uses its mesh as the root. A real pivot is
            // needed so subsequent actor movement cannot erase the authored
            // model offset or local forward-axis yaw (e.g. Form 121 +X mesh).
            const FTransform ActorTransform=Actor->GetActorTransform();
            auto* Pivot=NewObject<USceneComponent>(Actor);Pivot->SetMobility(EComponentMobility::Movable);
            Actor->AddInstanceComponent(Pivot);Actor->SetRootComponent(Pivot);Pivot->RegisterComponent();
            Pivot->SetWorldTransform(ActorTransform);Mesh->AttachToComponent(Pivot,FAttachmentTransformRules::KeepWorldTransform);
            Mesh->SetRelativeTransform(FTransform(FRotator(0.,LocalYaw,0.),RelOffset,FVector::OneVector));
        }
        const TSharedPtr<FJsonObject>* Materials=nullptr;
        if(U.Art->TryGetObjectField(TEXT("material_overrides"),Materials))for(const auto& Pair:(*Materials)->Values)
        {
            const int32 Index=Mesh->GetMaterialIndex(FName(*Pair.Key));
            auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(Pair.Value->AsString()).ResolveObject());
            if(Index==INDEX_NONE||!Material){Fail(FString(TEXT("角色材質槽或預載材質不符："))+FString(Pair.Key));return;}
            Mesh->SetMaterial(Index,Material);
        }
        Mesh->SetLightingChannels(true,true,false);Mesh->SetBoundsScale(2);Mesh->bPauseAnims=true;Mesh->SetReceivesDecals(false);
        const TArray<TSharedPtr<FJsonValue>>* CompanionDefs=nullptr;
        if(U.Art->TryGetArrayField(TEXT("companion_parts"),CompanionDefs))for(const auto& PartVal:*CompanionDefs)
        {
            const auto PartObj=PartVal->AsObject();
            if(!PartObj){Fail(TEXT("伴隨部件配置格式錯誤"));return;}
            auto* PartMesh=NewObject<USkeletalMeshComponent>(Actor);
            PartMesh->SetMobility(EComponentMobility::Movable);
            PartMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            PartMesh->SetSkeletalMeshAsset(Cast<USkeletalMesh>(FSoftObjectPath(PartObj->GetStringField(TEXT("mesh"))).ResolveObject()));
            if(!PartMesh->GetSkeletalMeshAsset()){Fail(TEXT("伴隨部件共用網格未完成預載"));return;}
            Actor->AddInstanceComponent(PartMesh);
            PartMesh->SetupAttachment(Mesh);
            PartMesh->RegisterComponent();
            PartMesh->SetRelativeTransform(FTransform::Identity);
            const TSharedPtr<FJsonObject>* PartMaterials=nullptr;
            if(PartObj->TryGetObjectField(TEXT("material_overrides"),PartMaterials))for(const auto& Pair:(*PartMaterials)->Values)
            {
                const int32 Index=PartMesh->GetMaterialIndex(FName(*Pair.Key));
                auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(Pair.Value->AsString()).ResolveObject());
                if(Index==INDEX_NONE||!Material){Fail(FString(TEXT("伴隨部件材質槽或預載材質不符："))+FString(Pair.Key));return;}
                PartMesh->SetMaterial(Index,Material);
            }
            PartMesh->SetLightingChannels(true,true,false);PartMesh->SetBoundsScale(2);PartMesh->bPauseAnims=true;PartMesh->SetReceivesDecals(false);
            FDragonCompanionPart Companion;
            PartObj->TryGetStringField(TEXT("id"),Companion.Id);
            Companion.Art=PartObj;Companion.Mesh=PartMesh;
            U.CompanionParts.Add(Companion);
        }
        const TSharedPtr<FJsonObject>* BodyAnchors=nullptr;
        if(U.Art->TryGetObjectField(TEXT("battle_body_anchors"),BodyAnchors))for(const auto& Entry:(*BodyAnchors)->Values)
        {
            const FString Socket=Entry.Value->AsObject()->GetStringField(TEXT("socket"));
            const auto* AnchorMesh=DragonResolveBodySocketMesh(Actor,FName(*Socket));
            if(!AnchorMesh||!AnchorMesh->DoesSocketExist(FName(*Socket))){Fail(TEXT("人物特效身體掛點不存在：")+Socket);return;}
        }
        const bool bGs21Recipient=bCast&&SourceAction->GetIntegerField(TEXT("spell"))==21&&U.Slot!=A;
        if(U.bInitialParalyzed&&!bGs21Recipient)PoseParalyzedBattleUnit(U);
        else Animate(U,TEXT("idle"),0,true);
    }
    if(SingleActorCast())Sides[1]=Sides[0];
    if(Sides[0].Slot<0||Sides[1].Slot<0){Fail(TEXT("戰鬥陣營資料不完整"));return;}
    ActionVfx.SetNum(2);BodyVfx.SetNum(2);
    for(int32 Side=0;Side<2;++Side)
    {
        if(SingleActorCast()&&Side==1)continue;
        const TSharedPtr<FJsonObject>* Vfx=nullptr;
        if(Sides[Side].Art->TryGetObjectField(TEXT("body_vfx"),Vfx))
        {
            auto* Player=NewObject<UDragonActionVfx>(this);AddInstanceComponent(Player);Player->RegisterComponent();BodyVfx[Side]=Player;
            if(!Player->Initialize(*Vfx,Sides[Side].Actor.Get(),Sides[1-Side].Actor.Get(),Error)){Fail(Error);return;}
            Player->SetAnchors(Sides[Side].Home,Sides[Side].Home,Sides[Side].Home,Sides[Side].Facing);
        }
        if(!Sides[Side].Art->TryGetObjectField(TEXT("vfx"),Vfx))continue;
        auto* Player=NewObject<UDragonActionVfx>(this);AddInstanceComponent(Player);Player->RegisterComponent();ActionVfx[Side]=Player;
        if(!Player->Initialize(*Vfx,Sides[Side].Actor.Get(),Sides[1-Side].Actor.Get(),Error)){Fail(Error);return;}
        // Register procedural ribbon geometry while the loading gate is active.
        Player->SetAnchors(Sides[Side].Home,Sides[Side].Home,Sides[Side].Home,Sides[Side].Facing);
        const TSharedPtr<FJsonObject>* Variants=nullptr;
        if(Sides[Side].Art->TryGetObjectField(TEXT("variant_vfx"),Variants))for(const auto& Pair:(*Variants)->Values)
        {
            auto* Alternate=NewObject<UDragonActionVfx>(this);AddInstanceComponent(Alternate);Alternate->RegisterComponent();
            VariantVfxIndices[Side].Add(FString(*Pair.Key),VariantVfx.Add(Alternate));
            if(!Alternate->Initialize(Pair.Value->AsObject(),Sides[Side].Actor.Get(),Sides[1-Side].Actor.Get(),Error)){Fail(Error);return;}
            Alternate->SetAnchors(Sides[Side].Home,Sides[Side].Home,Sides[Side].Home,Sides[Side].Facing);
        }
    }
    // Batch 205: reuse GameInstance's cached CameraPolicy instead of re-reading 3 JSON files from disk on every battle entry.
    if(GI->BattleCamera().IsLoaded())
    {
        CameraPolicy=GI->BattleCamera();
    }
    else if(!CameraPolicy.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),Error))
    {
        Fail(Error);return;
    }
    const int32 BattleChapter=State->HasField(TEXT("chapter"))?State->GetIntegerField(TEXT("chapter")):GI->CurrentBattleChapterId();
    FString BattleLevelPath;Environment->TryGetStringField(TEXT("level"),BattleLevelPath);
    const FString WorldMapName=GetWorld()?GetWorld()->GetMapName():FString();
    bStaticCameraBattle=CameraPolicy.IsStaticCameraChapter(BattleChapter)||BattleLevelPath.Contains(TEXT("Ch28_Explorer"))||WorldMapName.Contains(TEXT("Ch28_Explorer"));
    for(TActorIterator<ALevelSequenceActor> It(GetWorld());It;++It)
    {
        if(bStreamedBattleSublevel&&StreamedBattleLevel.IsValid()&&It->GetLevel()!=StreamedBattleLevel.Get())continue;
        if(It->GetSequencePlayer())It->GetSequencePlayer()->Stop();
    }
    if(bCast)
    {
        Acting=Sides[0].Slot==SourceAction->GetIntegerField(TEXT("actor"))?0:1;
        SpellDefinition=GI->GlobalSpellData(SourceAction->GetIntegerField(TEXT("spell")));
        if(!SpellDefinition){Fail(TEXT("通用法術特效配置缺失"));return;}
        const TSharedPtr<FJsonObject>* Skill=nullptr;
        if(SpellDefinition->TryGetObjectField(TEXT("character_vfx"),Skill))
        {
            auto& U=Sides[Acting];
            const TArray<TSharedPtr<FJsonValue>>* RequiredForms=nullptr;
            const bool HasForms=SpellDefinition->TryGetArrayField(TEXT("required_forms"),RequiredForms);
            const bool FormMatches=HasForms?RequiredForms->ContainsByPredicate([&](const auto& V){return V->AsNumber()==U.Form;}):U.Form==SpellDefinition->GetIntegerField(TEXT("required_form"));
            if(!FormMatches){Fail(TEXT("人物技能形態與 CC 動作不符"));return;}
            const TSharedPtr<FJsonObject>* Profiles=nullptr,*Profile=nullptr;
            if(!U.Art->TryGetObjectField(TEXT("cast_profiles"),Profiles)||!(*Profiles)->TryGetObjectField(FString::FromInt(SourceAction->GetIntegerField(TEXT("spell"))),Profile))
            {Fail(TEXT("人物技能動作時間軸缺失"));return;}
            for(const auto& V:(*Profile)->GetArrayField(TEXT("root_cm")))
            {const auto& K=V->AsArray();CastRootCurve.Add(FVector4(K[0]->AsNumber(),K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber()));}
            const double Gap=FVector::DotProduct(Sides[1-Acting].Home-U.Home,U.Facing.Quaternion().RotateVector(FVector::RightVector));
            if(!SingleActorCast()&&!FDragonBattleMotion::FitForwardWithin(CastRootCurve,Gap,(*Profile)->GetNumberField(TEXT("minimum_gap_cm"))))
            {Fail(TEXT("人物技能的前進空間不足"));return;}
            const auto* Peak=&CastRootCurve[0];for(const auto& K:CastRootCurve)if(K.Z>Peak->Z)Peak=&K;
            const FVector End=U.Home+U.Facing.Quaternion().RotateVector(FVector(Peak->Y,Peak->Z,Peak->W));
            SkillVfx=NewObject<UDragonActionVfx>(this);AddInstanceComponent(SkillVfx);SkillVfx->RegisterComponent();
            if(!SkillVfx->Initialize(*Skill,U.Actor.Get(),Sides[1-Acting].Actor.Get(),Error)){Fail(Error);return;}
            SkillVfx->SetAnchors(U.Home,U.Home,End,U.Facing);
        }
        else
        {
            auto& U=Sides[Acting];
            const TSharedPtr<FJsonObject>* Profiles=nullptr,*Profile=nullptr;
            const TArray<TSharedPtr<FJsonValue>>* RootKeys=nullptr;
            if(U.Art->TryGetObjectField(TEXT("cast_profiles"),Profiles)&&
               (*Profiles)->TryGetObjectField(FString::FromInt(SourceAction->GetIntegerField(TEXT("spell"))),Profile)&&
               (*Profile)->TryGetArrayField(TEXT("root_cm"),RootKeys)&&!RootKeys->IsEmpty())
            {
                for(const auto& V:*RootKeys)
                {const auto& K=V->AsArray();CastRootCurve.Add(FVector4(K[0]->AsNumber(),K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber()));}
                const double Gap=FVector::DotProduct(Sides[1-Acting].Home-U.Home,U.Facing.Quaternion().RotateVector(FVector::RightVector));
                double MinGap=0;(*Profile)->TryGetNumberField(TEXT("minimum_gap_cm"),MinGap);
                if(!SingleActorCast()&&!FDragonBattleMotion::FitForwardWithin(CastRootCurve,Gap,MinGap))
                {Fail(TEXT("通用施法的前進空間不足"));return;}
            }
            SpellVfx=NewObject<UDragonSpellVfx>(this);AddInstanceComponent(SpellVfx);SpellVfx->RegisterComponent();
            if(!SpellVfx->Initialize(SpellDefinition,Sides[Acting].Actor.Get(),Sides[1-Acting].Actor.Get(),Camera.Get(),Sides[Acting].Art,Sides[1-Acting].Art,Error)){Fail(Error);return;}
        }
    }
    Environment->TryGetStringField(TEXT("level"),ActiveBridgeSwayMap);
    bBridgeSwayActive=GetBridgeSwayField(ActiveBridgeSwayMap)!=nullptr;
    auto BindStreamedSequenceContext=[&](ULevelSequencePlayer* Player)
    {
        if(!bStreamedBattleSublevel||!Player||!StreamedBattleLevel.IsValid())return;
        if(UWorld* SubStreamingWorld=StreamedBattleLevel->GetTypedOuter<UWorld>())
        {
            if(const auto* StageMgr=GI->GetSubsystem<UDragonBattleStageManager>())
            {
                const FTopLevelAssetPath SourceAssetPath=StageMgr->GetActiveBattleSourceWorldPath();
                if(SourceAssetPath.IsValid())
                {
                    Player->SetSourceActorContext(SubStreamingWorld,FActorContainerID(),SourceAssetPath);
                }
            }
        }
    };
    for(const auto& V:Environment->GetArrayField(TEXT("sequences")))
    {
        auto* Sequence=Cast<ULevelSequence>(FSoftObjectPath(ObjectPath(V->AsString())).ResolveObject());
        if(!Sequence){Fail(TEXT("CC 環境動畫未載入"));return;}
        FMovieSceneSequencePlaybackSettings Settings;Settings.LoopCount.Value=-1;Settings.bDisableCameraCuts=true;
        ALevelSequenceActor* SequenceActor=nullptr;auto* Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Sequence,Settings,SequenceActor);
        if(SequenceActor)OwnedSequenceActors.Add(SequenceActor);
        BindStreamedSequenceContext(Player);
        EnvironmentPlayers.Add(Player);Player->Play();
    }
    const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs=nullptr;
    if(Environment->TryGetArrayField(TEXT("impact_sequences"),ImpactSeqs)&&ImpactSeqs)
    {
        for(const auto& V:*ImpactSeqs)
        {
            auto* Sequence=Cast<ULevelSequence>(FSoftObjectPath(ObjectPath(V->AsString())).ResolveObject());
            if(!Sequence){Fail(TEXT("CC 環境受擊動畫未載入"));return;}
            FMovieSceneSequencePlaybackSettings Settings;Settings.LoopCount.Value=0;Settings.bDisableCameraCuts=true;
            ALevelSequenceActor* SequenceActor=nullptr;auto* Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Sequence,Settings,SequenceActor);
            if(SequenceActor)OwnedSequenceActors.Add(SequenceActor);
            BindStreamedSequenceContext(Player);
            ImpactPlayers.Add(Player);
        }
    }
    bool InitialAuthoredCam=false;
    if(bCast&&SpellDefinition)SpellDefinition->TryGetBoolField(TEXT("authored_sequence_camera"),InitialAuthoredCam);
    if(bStaticCameraBattle)
    {
        IdleStageLocation=StageEnvelopeLocation=StageEnvelopePeakLocation=CameraBase.Location;StageEnvelopeReleaseStart=-1.;
        Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
        Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
    }
    else if(!InitialAuthoredCam)
    {
        FDragonCameraMove InitialMove;
        InitialMove.Friendly=Sides[0].Home+FVector(0,0,90);InitialMove.Enemy=Sides[1].Home+FVector(0,0,90);
        if(bSupportCast&&!SingleActorCast()&&Sides[0].ScreenSide==1)Swap(InitialMove.Friendly,InitialMove.Enemy);
        FDragonCameraBase StageBase=CameraBase;
        if(ComputeStageBase(StageBase,InitialMove,false))
        {
            IdleStageLocation=StageEnvelopeLocation=StageEnvelopePeakLocation=StageBase.Location;StageEnvelopeReleaseStart=-1.;
            Camera->SetActorLocationAndRotation(StageBase.Location,StageBase.Rotation);
            Camera->GetCineCameraComponent()->SetCurrentFocalLength(StageBase.Focal);
        }
    }
    InitCh25ParallaxCards();
    SyncCh25ParallaxCards();
    SyncCh30VoidFiendFeathers();
    StatusVfx=NewObject<UDragonUnitStatusVfxComponent>(this,TEXT("BattleUnitStatusVfx"));
    AddInstanceComponent(StatusVfx);
    StatusVfx->RegisterComponent();
    SyncBattleStatusVfx(0.);
    bInitialized=true;
}
void ABattleDirector::Tick(float Dt)
{
    Super::Tick(Dt);if(!bInitialized||bReady)return;++WarmFrames;
    if(bStaticCameraBattle&&Camera.IsValid())
    {
        Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
        Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
    }
    if(bCacheReset)
    {
        GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),CacheOriginal));bCacheReset=false;return;
    }
    bool EffectsReady=!SpellVfx||SpellVfx->WarmupReady();
    if(SkillVfx)EffectsReady=SkillVfx->WarmupReady()&&EffectsReady;
    if(StatusVfx)EffectsReady=StatusVfx->WarmupReady()&&EffectsReady;
    for(auto Vfx:ActionVfx)if(Vfx)EffectsReady=Vfx->WarmupReady()&&EffectsReady;
    for(auto Vfx:VariantVfx)if(Vfx)EffectsReady=Vfx->WarmupReady()&&EffectsReady;
    for(auto Vfx:BodyVfx)if(Vfx)EffectsReady=Vfx->WarmupReady()&&EffectsReady;
    const bool StreamingReady=GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Update(TEXT("Battle"),EffectsReady);
    StreamingFrames=StreamingReady?StreamingFrames+1:0;
    const int32 MinWarmFrames=bStreamedBattleSublevel?2:(bWarmBattleReentry?6:12);
    const int32 MinStreamFrames=(bStreamedBattleSublevel||bWarmBattleReentry)?1:3;
    if(WarmFrames>=MinWarmFrames&&StreamingFrames>=MinStreamFrames)
    {
        SyncCh30VoidFiendFeathers();
        if(!bStreamedBattleSublevel&&CacheOriginal<0)
        {
            auto* Cache=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Cache"));CacheOriginal=Cache?Cache->GetInt():0;
            if(CacheOriginal){GEngine->Exec(GetWorld(),TEXT("r.Shadow.Virtual.Cache 0"));bCacheReset=true;return;}
        }
        bReady=true;GetGameInstance<UDragonGameInstance>()->BattleWorldReady();
    }
}
void ABattleDirector::EndPlay(const EEndPlayReason::Type Reason)
{
    ApplyActionBloom(nullptr);
    UpdateHeavyVolumeQuality(false);
    if(GetGameInstance())
    {
        GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Release(TEXT("Battle"));
        GetGameInstance()->GetSubsystem<UDragonSfx>()->StopBattle();
    }
    if(SpellVfx)SpellVfx->Stop();
    if(SkillVfx)SkillVfx->Stop();
    if(StatusVfx)StatusVfx->ClearAll();
    for(auto Player:ActionVfx)if(Player)Player->Stop();
    for(auto Player:VariantVfx)if(Player)Player->Stop();
    for(auto Player:BodyVfx)if(Player)Player->Stop();
    if(bCacheReset&&GEngine)GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),CacheOriginal));
    if(Hud&&GEngine&&GEngine->GameViewport)GEngine->GameViewport->RemoveViewportWidgetContent(Hud.ToSharedRef());Hud.Reset();
    // Batch 205: keep bounded 128-entry damage number texture cache warm across battles (released in Deinitialize).
    for(auto Player:ImpactPlayers)if(Player)Player->Stop();ImpactPlayers.Empty();
    for(auto Player:EnvironmentPlayers)if(Player)Player->Stop();EnvironmentPlayers.Empty();
    if(bStreamedBattleSublevel && GetWorld() && !GetWorld()->bIsTearingDown)
    {
        // Restore authored sublevel camera & parallax cards so subsequent same-chapter battles start pristine.
        if(Camera.IsValid())
        {
            Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
            if(auto* Cine=Camera->GetCineCameraComponent())Cine->SetCurrentFocalLength(CameraBase.Focal);
        }
        for(const FDragonCh25ParallaxCard& Card:Ch25ParallaxCards)
        {
            if(Card.Actor.IsValid())
            {
                Card.Actor->SetActorLocation(Card.AuthoredLocation);
                Card.Actor->SetActorScale3D(Card.AuthoredScale);
            }
        }
        // Explicitly destroy battle-spawned combatants & sequence actors so zero actors accumulate across battles.
        for(FDragonBattleUnit& Side:Sides)
        {
            if(Side.Actor.IsValid())Side.Actor->Destroy();
            Side.Actor.Reset();
            Side.CompanionParts.Reset();
        }
        for(const TWeakObjectPtr<ALevelSequenceActor>& SeqActor:OwnedSequenceActors)
        {
            if(SeqActor.IsValid())SeqActor->Destroy();
        }
    }
    OwnedSequenceActors.Reset();
    Super::EndPlay(Reason);
}
void ABattleDirector::Animate(FDragonBattleUnit& U,const FString& Clip,double Seconds,bool Loop,bool AllowJoin)
{
    const TSharedPtr<FJsonObject>* Data=nullptr;
    if(!U.Actor.IsValid()||!U.Art->GetObjectField(TEXT("clips"))->TryGetObjectField(Clip,Data))return;
    auto* Anim=Cast<UAnimSequence>(FSoftObjectPath((*Data)->GetStringField(TEXT("asset"))).ResolveObject());if(!Anim)return;
    U.ClipSeconds=Seconds;
    bool NativeJoins=false;U.Art->TryGetBoolField(TEXT("cc_five_frame_joins"),NativeJoins);
    double JoinFrames=5.;U.Art->TryGetNumberField(TEXT("cc_join_frames"),JoinFrames);
    auto StepMesh=[&](USkeletalMeshComponent* Comp,UAnimSequence* Seq,FString& ActiveClip,const FString& DesiredClip,bool DesiredLoop)
    {
        if(!Comp||!Seq)return;
        if(NativeJoins)
        {
            if(!Cast<UDragonBlendAnimInstance>(Comp->GetAnimInstance()))Comp->SetAnimInstanceClass(UDragonBlendAnimInstance::StaticClass());
            if(auto* Instance=Cast<UDragonBlendAnimInstance>(Comp->GetAnimInstance()))
            {
                Instance->Sample(Seq,DesiredLoop,Seconds,AllowJoin,JoinFrames);ActiveClip=DesiredClip;
                Comp->TickAnimation(0,false);Comp->RefreshBoneTransforms();
            }
            return;
        }
        if(ActiveClip!=DesiredClip){Comp->PlayAnimation(Seq,DesiredLoop);Comp->bPauseAnims=true;ActiveClip=DesiredClip;}
        const double Duration=Seq->GetPlayLength();
        Comp->SetPosition(DesiredLoop?FMath::Fmod(FMath::Max(0.,Seconds),Duration):FMath::Clamp(Seconds,0.,Duration),false);
        Comp->TickAnimation(0,false);Comp->RefreshBoneTransforms();
    };
    StepMesh(U.Actor->GetSkeletalMeshComponent(),Anim,U.Clip,Clip,Loop);
    for(auto& Part:U.CompanionParts)
    {
        if(!Part.Mesh.IsValid()||!Part.Art)continue;
        const TSharedPtr<FJsonObject>* PartClips=nullptr,*PartClipData=nullptr;
        if(!Part.Art->TryGetObjectField(TEXT("clips"),PartClips))continue;
        FString PartClipName=Clip;bool PartLoop=Loop;
        if(!(*PartClips)->TryGetObjectField(PartClipName,PartClipData))
        {
            PartClipName=TEXT("idle");PartLoop=true;
            if(!(*PartClips)->TryGetObjectField(PartClipName,PartClipData))continue;
        }
        auto* PartAnim=Cast<UAnimSequence>(FSoftObjectPath((*PartClipData)->GetStringField(TEXT("asset"))).ResolveObject());
        StepMesh(Part.Mesh.Get(),PartAnim,Part.Clip,PartClipName,PartLoop);
    }
}
UDragonActionVfx* ABattleDirector::ActiveActionVfx()const
{
    if(ActionChoice.VfxKey==TEXT("default"))return ActionVfx.IsValidIndex(Acting)?ActionVfx[Acting].Get():nullptr;
    const int32* I=VariantVfxIndices[Acting].Find(ActionChoice.VfxKey);return I&&VariantVfx.IsValidIndex(*I)?VariantVfx[*I].Get():nullptr;
}
FVector ABattleDirector::SampleReactionWorldOffset(const FDragonBattleUnit& U,double AtClock)const
{
    FVector Total=FVector::ZeroVector;
    if(!U.ReactionCarryWorld.IsNearlyZero()&&U.ReactionCarryAt>-50.)
    {
        const double CarryAlpha=FMath::Clamp((AtClock-U.ReactionCarryAt)/.14,0.,1.);
        if(CarryAlpha<1.)
        {
            const double SmoothCarry=CarryAlpha*CarryAlpha*(3.-2.*CarryAlpha);
            Total+=U.ReactionCarryWorld*(1.-SmoothCarry);
        }
    }
    if(!U.Reaction.IsEmpty()&&U.Art)
    {
        const double Seconds=AtClock-U.ReactionAt;
        const auto ClipsObj=U.Art->GetObjectField(TEXT("clips"));
        const TSharedPtr<FJsonObject>* ClipObj=nullptr;
        if(Seconds>=0.&&ClipsObj->TryGetObjectField(U.Reaction,ClipObj))
        {
            double Duration=(*ClipObj)->GetNumberField(TEXT("duration"));
            const TSharedPtr<FJsonObject>* Profiles=nullptr,*Profile=nullptr;
            if(U.Art->TryGetObjectField(TEXT("reaction_profiles"),Profiles)&&(*Profiles)->TryGetObjectField(U.Reaction,Profile))
            {
                Duration=(*Profile)->GetNumberField(TEXT("duration_seconds"));
                if(U.Hp<=0||Seconds<Duration)
                {
                    TArray<FVector4> Root;
                    for(const auto& V:(*Profile)->GetArrayField(TEXT("root_cm")))
                    {const auto& P=V->AsArray();Root.Add(FVector4(P[0]->AsNumber(),P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber()));}
                    Total+=U.Facing.RotateVector(FDragonBattleMotion::Sample(Root,Seconds));
                }
            }
        }
    }
    return Total;
}
bool ABattleDirector::BeginUnitReaction(FDragonBattleUnit& U,const FString& NewReaction,double ImpactClock)
{
    if(NewReaction==TEXT("evade")&&U.Reaction==TEXT("evade")&&U.Art)
    {
        double EvadeDuration=.75;
        const TSharedPtr<FJsonObject>* Profiles=nullptr,*Profile=nullptr,*ClipObj=nullptr;
        if(U.Art->TryGetObjectField(TEXT("reaction_profiles"),Profiles)&&(*Profiles)->TryGetObjectField(TEXT("evade"),Profile))
            EvadeDuration=(*Profile)->GetNumberField(TEXT("duration_seconds"));
        else if(U.Art->GetObjectField(TEXT("clips"))->TryGetObjectField(TEXT("evade"),ClipObj))
            EvadeDuration=(*ClipObj)->GetNumberField(TEXT("duration"));
        const double Elapsed=ImpactClock-U.ReactionAt;
        if(Elapsed>=0.&&Elapsed<EvadeDuration*.85)return false;
    }
    U.ReactionCarryWorld=SampleReactionWorldOffset(U,ImpactClock);
    U.ReactionCarryAt=ImpactClock;
    U.Reaction=NewReaction;
    U.ReactionAt=ImpactClock;
    return true;
}
void ABattleDirector::UpdateReaction(int32 Side,bool AllowEvadeSound,bool HoldLastPose)
{
    auto& U=Sides[Side];const double Seconds=Clock-U.ReactionAt;
    bool bSpellOwnsPara=false;
    const bool bPersistentParalyzed=IsSideParalyzed(Side,&bSpellOwnsPara)&&!bSpellOwnsPara&&U.Hp>0.;
    FVector CarryOffset=FVector::ZeroVector;
    if(!U.ReactionCarryWorld.IsNearlyZero()&&U.ReactionCarryAt>-50.)
    {
        const double CarryAlpha=FMath::Clamp((Clock-U.ReactionCarryAt)/.14,0.,1.);
        if(CarryAlpha<1.)CarryOffset=U.ReactionCarryWorld*(1.-CarryAlpha*CarryAlpha*(3.-2.*CarryAlpha));
        else U.ReactionCarryWorld=FVector::ZeroVector;
    }
    FString Presentation=TEXT("idle");
    if(!U.Reaction.IsEmpty())
    {
        const auto Clip=U.Art->GetObjectField(TEXT("clips"))->GetObjectField(U.Reaction);
        double Duration=Clip->GetNumberField(TEXT("duration"));
        const TSharedPtr<FJsonObject>* Profiles=nullptr,*Profile=nullptr;
        if(U.Art->TryGetObjectField(TEXT("reaction_profiles"),Profiles)&&(*Profiles)->TryGetObjectField(U.Reaction,Profile))
            Duration=(*Profile)->GetNumberField(TEXT("duration_seconds"));
        if(U.Hp<=0||Seconds<Duration||HoldLastPose)
        {
            Presentation=U.Reaction;
            if(Profile)
            {
                TArray<FVector4> Root;
                for(const auto& V:(*Profile)->GetArrayField(TEXT("root_cm")))
                {const auto& P=V->AsArray();Root.Add(FVector4(P[0]->AsNumber(),P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber()));}
                U.Actor->AddActorWorldOffset(CarryOffset+U.Facing.RotateVector(FDragonBattleMotion::Sample(Root,Seconds)));
                CarryOffset=FVector::ZeroVector;
            }
            if(bPersistentParalyzed)
            {
                // Surviving paralyzed units are already frozen at their peak recoil
                // frame (hurt f7). Never replay hurt/heavy_hurt from upright frame 0
                // or let its recovery tail stand back up to idle before snapping back:
                // keep the paralyzed recoil pose + electric micro-jerk locked, with a
                // smooth C0-continuous backward impact jolt over [0, 7/24s].
                PoseParalyzedBattleUnit(U);
                if(Seconds>0.&&Seconds<7./24.)
                {
                    const double FlinchDeg=5.*FMath::Sin(PI*(Seconds/(7./24.)));
                    const FRotator Jerk=DragonParalysisMicroJerkRotator(Clock,U.Slot,false);
                    const FQuat RecoilQuat(FVector::ForwardVector,FMath::DegreesToRadians(FlinchDeg));
                    U.Actor->SetActorRotation((Jerk.Quaternion()*U.Facing.Quaternion()*RecoilQuat).Rotator());
                }
            }
            else if(Profile)
            {
                FString Tail;const double Hold=(*Profile)->GetNumberField(TEXT("clip_hold_seconds"));
                if(!HoldLastPose&&Hold>0.&&Seconds>=Hold&&(*Profile)->TryGetStringField(TEXT("tail_clip"),Tail))
                    Animate(U,Tail,Seconds-Hold+(*Profile)->GetNumberField(TEXT("tail_start_seconds")),true);
                else Animate(U,U.Reaction,Seconds);
            }
            else Animate(U,U.Reaction,Seconds);
        }
    }
    if(!CarryOffset.IsNearlyZero())U.Actor->AddActorWorldOffset(CarryOffset);
    if(Presentation==TEXT("idle"))
    {
        if(bPersistentParalyzed)PoseParalyzedBattleUnit(U);
        else Animate(U,Presentation,Clock,true);
    }
    // The reaction's presentation clock includes the accepted return-to-home
    // tail even when the body is already using its idle clip. This lets S32's
    // blink-back sound and ghosts finish without applying any gameplay event.
    GetGameInstance()->GetSubsystem<UDragonSfx>()->Reaction(Side,U.Form,Presentation,Seconds,AllowEvadeSound);
    if(auto* Vfx=ActionVfx[Side].Get())
    {
        if(Presentation!=TEXT("idle"))Vfx->Update(Presentation,Seconds,true);
        else Vfx->Stop();
    }
}
bool ABattleDirector::IsSideParalyzed(int32 Side,bool* OutSpellOwnsVisual)const
{
    if(OutSpellOwnsVisual)*OutSpellOwnsVisual=false;
    if(Side<0||Side>1||(SingleActorCast()&&Side==1))return false;
    const auto& U=Sides[Side];
    if(U.Slot<0||!U.Actor.IsValid()||U.Hp<=0.)return false;
    if(bCast&&!SingleActorCast()&&Side==1-Acting)
    {
        const int32 SpellId=GetGameInstance<UDragonGameInstance>()->CastReceipt().SpellId();
        if(SpellId==21)
        {
            if(OutSpellOwnsVisual)*OutSpellOwnsVisual=SpellVfx!=nullptr;
            if(bCastHit&&CastTime>=72./24.)return false;
            return U.bInitialParalyzed;
        }
        if(SpellId==27&&bCastSourceFinished&&bCastHit&&CastTime>=CastHitAt)
        {
            if(OutSpellOwnsVisual)*OutSpellOwnsVisual=(SpellVfx!=nullptr&&CastTime<=CastEnd);
            return true;
        }
    }
    return U.bInitialParalyzed;
}
bool ABattleDirector::IsSideForbid(int32 Side,bool* OutSpellOwnsVisual)const
{
    if(OutSpellOwnsVisual)*OutSpellOwnsVisual=false;
    if(Side<0||Side>1||(SingleActorCast()&&Side==1))return false;
    const auto& U=Sides[Side];
    if(U.Slot<0||!U.Actor.IsValid()||U.Hp<=0.)return false;
    if(bCast&&!SingleActorCast()&&Side==1-Acting)
    {
        const int32 SpellId=GetGameInstance<UDragonGameInstance>()->CastReceipt().SpellId();
        if(SpellId==22&&bCastSourceFinished&&bCastHit&&CastTime>=68./24.)
        {
            if(OutSpellOwnsVisual)*OutSpellOwnsVisual=(SpellVfx!=nullptr);
            return true;
        }
    }
    return U.bInitialForbid;
}
void ABattleDirector::PoseParalyzedBattleUnit(FDragonBattleUnit& U)
{
    if(!U.Actor.IsValid()||!U.Art)return;
    const auto Clips=U.Art->GetObjectField(TEXT("clips"));
    FString FreezeClip=TEXT("idle");
    double FreezeTime=0.;
    if(Clips->HasField(TEXT("hurt"))){FreezeClip=TEXT("hurt");FreezeTime=7./24.;}
    else if(Clips->HasField(TEXT("heavy_hurt"))){FreezeClip=TEXT("heavy_hurt");FreezeTime=7./24.;}
    Animate(U,FreezeClip,FreezeTime,false,false);
    const FRotator Jerk=DragonParalysisMicroJerkRotator(Clock,U.Slot,false);
    U.Actor->SetActorRotation((Jerk.Quaternion()*U.Facing.Quaternion()).Rotator());
}
void ABattleDirector::SyncBattleStatusVfx(double Dt)
{
    if(!StatusVfx)return;
    TArray<FDragonBattleStatusInput> Inputs;
    const int32 Count=SingleActorCast()?1:2;
    for(int32 SideIdx=0;SideIdx<Count;++SideIdx)
    {
        const auto& U=Sides[SideIdx];
        if(U.Slot<0||!U.Actor.IsValid())continue;
        bool bSpellOwnsPara=false,bSpellOwnsForbid=false;
        const bool bParalyzed=IsSideParalyzed(SideIdx,&bSpellOwnsPara);
        const bool bForbid=IsSideForbid(SideIdx,&bSpellOwnsForbid);
        if(!bParalyzed&&!bForbid)continue;
        FDragonBattleStatusInput Input;
        Input.Slot=U.Slot;
        Input.Side=SideIdx;
        Input.Form=U.Form;
        Input.UnitActor=U.Actor.Get();
        Input.bParalyzed=bParalyzed;
        Input.bForbid=bForbid;
        Input.bHideParalyzeVfx=bSpellOwnsPara;
        Input.bHideForbidVfx=bSpellOwnsForbid;
        Inputs.Add(Input);
    }
    const FVector CamLoc=Camera.IsValid()?Camera->GetActorLocation():CameraBase.Location;
    StatusVfx->UpdateBattle(Dt,CamLoc,Inputs);
}
void ABattleDirector::UpdateBodyPresentation()
{
    // Persistent body particles are independent of A/B selection, counters
    // and reaction clocks, and always sample the current posed game mesh.
    for(int32 Side=0;Side<2;++Side)
    {
        if(SingleActorCast()&&Side==1)continue;
        const auto& U=Sides[Side];
        if(BodyVfx.IsValidIndex(Side)&&BodyVfx[Side])
        {
            bool ClipClock=false;U.Art->TryGetBoolField(TEXT("body_vfx_clip_clock"),ClipClock);
            BodyVfx[Side]->Update(ClipClock?U.Clip:TEXT("body"),ClipClock?U.ClipSeconds:Clock,true,Clock);
        }
        GetGameInstance()->GetSubsystem<UDragonSfx>()->Idle(Side,U.Form,U.Hp>0&&U.Clip==TEXT("idle"),U.ClipSeconds);
    }
}
void ABattleDirector::UpdateHeavyVolumeQuality(bool Active)
{
    int32 W=0,H=0;
    // EndPlay can run after the controller has already left the old world.
    // Restoring the previous quality setting does not require a viewport.
    if(Active&&GetWorld())if(auto* Controller=GetWorld()->GetFirstPlayerController())Controller->GetViewportSize(W,H);
    static IConsoleVariable* Variable=IConsoleManager::Get().FindConsoleVariable(TEXT("r.HeterogeneousVolumes.DownsampleFactor"));if(!Variable)return;
    // Cover both fullscreen 4K (3840x2160) and windowed 4K (e.g. 3840x2110).
    const bool Heavy4K=Active&&int64(W)*int64(H)>=int64(3200)*int64(1800);
    if(Heavy4K&&OriginalVolumeDownsample<0){OriginalVolumeDownsample=Variable->GetInt();Variable->Set(4,ECVF_SetByCode);}
    else if(!Heavy4K&&OriginalVolumeDownsample>=0){Variable->Set(OriginalVolumeDownsample,ECVF_SetByCode);OriginalVolumeDownsample=-1;}
}
void ABattleDirector::TriggerImpactSequencesOnce()
{
    if(bImpactSequencesTriggered)return;
    bImpactSequencesTriggered=true;
    for(auto Player:ImpactPlayers)if(Player)Player->Play();
}
void ABattleDirector::ApplyBridgeSway(int32 SideIdx)
{
    if(!bBridgeSwayActive||SideIdx<0||SideIdx>1)return;
    const auto& U=Sides[SideIdx];
    if(!U.Actor.IsValid())return;
    const auto* Field=GetBridgeSwayField(ActiveBridgeSwayMap);
    if(!Field)return;
    double SeqSeconds=Clock;
    if(!EnvironmentPlayers.IsEmpty()&&EnvironmentPlayers[0])
        SeqSeconds=EnvironmentPlayers[0]->GetCurrentTime().AsSeconds();
    const FVector Delta=Field->SampleDeltaUe(U.Actor->GetActorLocation(),SeqSeconds);
    LastBridgeSwayDelta[SideIdx]=Delta;
    U.Actor->AddActorWorldOffset(Delta);
}
bool ABattleDirector::ComputeParallaxCardTransform(
    const FVector& AuthoredCamLocation,
    const FVector& LiveCamLocation,
    const FVector& AuthoredCardLocation,
    const FVector& AuthoredCardScale,
    double AnchorWorldY,
    FVector& OutLocation,
    FVector& OutScale)
{
    OutLocation=AuthoredCardLocation;
    OutScale=AuthoredCardScale;
    const double FrontY=AuthoredCardLocation.Y;
    const double Den0=FrontY-AuthoredCamLocation.Y;
    if(Den0<=50.||AnchorWorldY<=AuthoredCamLocation.Y+50.)return false;
    const double TVirt=(AnchorWorldY-AuthoredCamLocation.Y)/Den0;
    const FVector VirtualCenter=AuthoredCamLocation+(AuthoredCardLocation-AuthoredCamLocation)*TVirt;
    const double DenLive=VirtualCenter.Y-LiveCamLocation.Y;
    const double NumLive=FrontY-LiveCamLocation.Y;
    if(DenLive<=100.||NumLive<=100.)return false;
    const double K=NumLive/DenLive;
    if(!FMath::IsFinite(K)||K<=.05||K>2.)return false;
    OutLocation=LiveCamLocation+(VirtualCenter-LiveCamLocation)*K;
    OutScale=FVector(AuthoredCardScale.X*TVirt*K,AuthoredCardScale.Y*TVirt*K,AuthoredCardScale.Z);
    return true;
}
void ABattleDirector::InitCh25ParallaxCards()
{
    Ch25ParallaxCards.Reset();
    if(!ActiveBridgeSwayMap.Contains(TEXT("Ch25_Battle"))||!GetWorld())return;
    struct FCardAnchorSpec{const TCHAR* Token;double AnchorY;};
    static const FCardAnchorSpec Specs[]={
        {TEXT("T25_Vol_00_fire"),2200.},
        {TEXT("T25_Vol_01_fire"),2200.},
        {TEXT("T25_Vol_02_fire"),2610.},
        {TEXT("T25_Vol_03_fire"),2604.},
        {TEXT("T25_Vol_04_fire"),3598.},
        {TEXT("T25_Vol_05_fire"),2620.},
        {TEXT("T25_Vol_06_fumes"),2500.},
    };
    for(TActorIterator<AStaticMeshActor> It(GetWorld());It;++It)
    {
        if(bStreamedBattleSublevel&&StreamedBattleLevel.IsValid()&&It->GetLevel()!=StreamedBattleLevel.Get())continue;
        auto* Smc=It->GetStaticMeshComponent();
        if(!Smc||Smc->GetNumMaterials()<=0)continue;
        const UMaterialInterface* Mat=Smc->GetMaterial(0);
        if(!Mat)continue;
        const FString MatName=Mat->GetName();
        for(const FCardAnchorSpec& Spec:Specs)
        {
            if(MatName.Contains(Spec.Token))
            {
                if(Smc->Mobility!=EComponentMobility::Movable)Smc->SetMobility(EComponentMobility::Movable);
                FDragonCh25ParallaxCard Card;
                Card.Actor=*It;
                Card.AuthoredLocation=It->GetActorLocation();
                Card.AuthoredScale=It->GetActorScale3D();
                Card.AnchorWorldY=Spec.AnchorY;
                Ch25ParallaxCards.Add(Card);
                break;
            }
        }
    }
}
void ABattleDirector::SyncCh25ParallaxCards()
{
    if(Ch25ParallaxCards.IsEmpty()||!Camera.IsValid())return;
    const FVector LiveCamLoc=Camera->GetActorLocation();
    for(const FDragonCh25ParallaxCard& Card:Ch25ParallaxCards)
    {
        if(!Card.Actor.IsValid())continue;
        FVector Loc,Scale;
        if(ComputeParallaxCardTransform(CameraBase.Location,LiveCamLoc,Card.AuthoredLocation,Card.AuthoredScale,Card.AnchorWorldY,Loc,Scale))
        {
            Card.Actor->SetActorLocation(Loc);
            Card.Actor->SetActorScale3D(Scale);
        }
        else
        {
            Card.Actor->SetActorLocation(Card.AuthoredLocation);
            Card.Actor->SetActorScale3D(Card.AuthoredScale);
        }
    }
}
void ABattleDirector::SyncCh30VoidFiendFeathers()
{
    Ch30VoidFeathersFound=0;
    bCh30VoidFeathersVisible=false;
    if(!GetWorld())return;
    const bool bIsCh30GalaxyHall=ActiveBridgeSwayMap.Contains(TEXT("Ch30_GalaxyHall"))
        ||GetWorld()->GetMapName().Contains(TEXT("Ch30_GalaxyHall"));
    if(!bIsCh30GalaxyHall)return;

    // Only VoidFiend126 (空魔神, Form 126) sheds black feathers in Ch30_GalaxyHall; hide all feather actors for every other enemy!
    const bool bHasVoidFiend126=(Sides[0].Form==126||Sides[1].Form==126);
    for(TActorIterator<AStaticMeshActor> It(GetWorld());It;++It)
    {
        if(bStreamedBattleSublevel&&StreamedBattleLevel.IsValid()&&It->GetLevel()!=StreamedBattleLevel.Get())continue;
        AStaticMeshActor* SMA=*It;
        if(!SMA)continue;
        UStaticMeshComponent* SMC=SMA->GetStaticMeshComponent();
        UStaticMesh* SM=SMC?SMC->GetStaticMesh():nullptr;
        const FString MeshName=SM?SM->GetName():FString();
        const FString MatName=(SMC&&SMC->GetNumMaterials()>0&&SMC->GetMaterial(0))
            ?SMC->GetMaterial(0)->GetName():FString();
        bool bIsFeather=MeshName.Contains(TEXT("SM_feather"),ESearchCase::IgnoreCase)
            ||MatName.Contains(TEXT("V126_Feather"),ESearchCase::IgnoreCase)
            ||MatName.Contains(TEXT("MI30V_Feather"),ESearchCase::IgnoreCase)
            ||SMA->GetName().Contains(TEXT("V126Feather"),ESearchCase::IgnoreCase);
#if WITH_EDITOR
        bIsFeather=bIsFeather||SMA->GetActorLabel().Contains(TEXT("V126Feather"),ESearchCase::IgnoreCase);
#endif
        if(bIsFeather)
        {
            ++Ch30VoidFeathersFound;
            SMA->SetActorHiddenInGame(!bHasVoidFiend126);
            if(SMC)
            {
                SMC->SetHiddenInGame(!bHasVoidFiend126,true);
                SMC->SetVisibility(bHasVoidFiend126,true);
            }
        }
    }
    bCh30VoidFeathersVisible=bHasVoidFiend126&&(Ch30VoidFeathersFound>0);
}
double ABattleDirector::AttackBodyTime(double Seconds)const
{
    if(AttackBodyClock.IsEmpty())return AttackStart+Seconds*AttackRate;
    if(Seconds<=AttackBodyClock[0].X)return AttackBodyClock[0].Y;
    for(int32 I=1;I<AttackBodyClock.Num();++I)if(Seconds<=AttackBodyClock[I].X)
    {const auto A=AttackBodyClock[I-1],B=AttackBodyClock[I];return FMath::Lerp(A.Y,B.Y,FMath::Clamp((Seconds-A.X)/(B.X-A.X),0.,1.));}
    return AttackBodyClock.Last().Y;
}
bool ABattleDirector::BeginAction(const TSharedPtr<FJsonObject>& State)
{
    const auto B=State->GetObjectField(TEXT("battle_presentation"));
    Acting=Sides[0].Slot==B->GetIntegerField(TEXT("actor_slot"))?0:1;
    auto& U=Sides[Acting];const auto& Other=Sides[1-Acting];
    if(!GetGameInstance<UDragonGameInstance>()->AttackVariants().Select(U.Form,U.Art,ActionChoice,Error))return false;
    const auto Profile=ActionChoice.Profile;
    bAttackSourceHit=State->GetObjectField(TEXT("physical_step"))->GetBoolField(TEXT("hit"));
    AttackBodyClock.Empty();const TArray<TSharedPtr<FJsonValue>>* BodyClock=nullptr;
    if(Profile->TryGetArrayField(TEXT("attack_body_clock"),BodyClock))for(const auto& V:*BodyClock)
    {const auto& P=V->AsArray();AttackBodyClock.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    Serial=B->GetIntegerField(TEXT("physical_serial"));ActionTime=0;LastContacts=0;Contacts.Empty();
    for(const auto& V:Profile->GetArrayField(TEXT("hit_seconds")))Contacts.Add(V->AsNumber());
    AttackRate=Profile->GetNumberField(TEXT("attack_rate"));const auto Clips=Profile->GetObjectField(TEXT("clips"));
    AttackStart=0;Profile->TryGetNumberField(TEXT("attack_start_seconds"),AttackStart);
    bAttackEntryPreblended=false;Profile->TryGetBoolField(TEXT("attack_entry_preblended"),bAttackEntryPreblended);
    Attack=Clips->GetObjectField(ActionChoice.Clip)->GetNumberField(TEXT("duration"))/AttackRate;
    Profile->TryGetNumberField(TEXT("attack_duration_seconds"),Attack);
    ReturnClip=TEXT("retreat");Profile->TryGetStringField(TEXT("return_clip"),ReturnClip);
    bReturnEntryPreblended=false;Profile->TryGetBoolField(TEXT("return_entry_preblended"),bReturnEntryPreblended);
    ReturnVfxClip=ReturnClip;Profile->TryGetStringField(TEXT("return_vfx_clip"),ReturnVfxClip);
    RetreatDuration=0;const TSharedPtr<FJsonObject>* ReturnData=nullptr;
    if(Clips->TryGetObjectField(ReturnClip,ReturnData))RetreatDuration=(*ReturnData)->GetNumberField(TEXT("duration"));
    Profile->TryGetNumberField(TEXT("return_duration_seconds"),RetreatDuration);
    RecoveryHold=Profile->GetNumberField(TEXT("recovery_hold_seconds"));Recovery=RecoveryHold+RetreatDuration;
    const TSharedPtr<FJsonObject>* VfxDefinition=nullptr;
    if(Profile->TryGetObjectField(TEXT("vfx"),VfxDefinition))Recovery+=(*VfxDefinition)->GetNumberField(TEXT("retreat_tail_seconds"));
    RetreatProgress.Empty();for(const auto& V:Profile->GetArrayField(TEXT("retreat_progress")))
    {const auto& P=V->AsArray();RetreatProgress.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    RetreatLateral.Empty();const TArray<TSharedPtr<FJsonValue>>* Lateral=nullptr;
    if(Profile->TryGetArrayField(TEXT("retreat_lateral_cm"),Lateral))for(const auto& V:*Lateral)
    {const auto& P=V->AsArray();RetreatLateral.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    RunSpeed=536.4;Profile->TryGetNumberField(TEXT("approach_speed_cm_s"),RunSpeed);
    RunRamp=.25;Profile->TryGetNumberField(TEXT("approach_ramp_seconds"),RunRamp);
    RunPlayRate=1;Profile->TryGetNumberField(TEXT("approach_play_rate"),RunPlayRate);
    ApproachMotion=FDragonApproachMotion();ApproachMotion.Speed=RunSpeed;ApproachMotion.Ramp=RunRamp;ApproachMotion.PlayRate=RunPlayRate;
    Profile->TryGetNumberField(TEXT("approach_duration_seconds"),ApproachMotion.FixedDuration);
    Profile->TryGetBoolField(TEXT("approach_elapsed_body_clock"),ApproachMotion.bElapsedBodyClock);
    const TArray<TSharedPtr<FJsonValue>>* ApproachCurve=nullptr;
    if(Profile->TryGetArrayField(TEXT("approach_progress"),ApproachCurve))
    {
        for(const auto& V:*ApproachCurve)
        {
            const TArray<TSharedPtr<FJsonValue>>* Pair=nullptr;double T=0,P=0;
            if(!V->TryGetArray(Pair)||Pair->Num()!=2||!(*Pair)[0]->TryGetNumber(T)||!(*Pair)[1]->TryGetNumber(P))
            {Error=TEXT("接近動作位移曲線格式錯誤");return false;}
            ApproachMotion.ProgressCurve.Add({T,P});
        }
        if(ApproachMotion.ProgressCurve.IsEmpty()){Error=TEXT("接近動作位移曲線為空");return false;}
    }
    Profile->TryGetNumberField(TEXT("approach_boost_seconds"),ApproachMotion.BoostDuration);
    Profile->TryGetNumberField(TEXT("approach_boost_factor"),ApproachMotion.BoostFactor);
    Profile->TryGetNumberField(TEXT("approach_boost_ramp_seconds"),ApproachMotion.BoostRamp);
    const TArray<TSharedPtr<FJsonValue>>* Stance=nullptr;
    if(Profile->TryGetArrayField(TEXT("approach_stance_distance"),Stance))
    {
        if(!Profile->TryGetNumberField(TEXT("approach_end_phase_seconds"),ApproachMotion.EndPhase))
        {Error=TEXT("接近動作缺少落腳相位");return false;}
        for(const auto& V:*Stance)
        {
            const TArray<TSharedPtr<FJsonValue>>* Pair=nullptr;double T=0,D=0;
            if(!V->TryGetArray(Pair)||Pair->Num()!=2||!(*Pair)[0]->TryGetNumber(T)||!(*Pair)[1]->TryGetNumber(D))
            {Error=TEXT("接近動作支撐腳曲線格式錯誤");return false;}
            ApproachMotion.StanceDistance.Add({T,D});
        }
        if(ApproachMotion.StanceDistance.IsEmpty()){Error=TEXT("接近動作支撐腳曲線為空");return false;}
    }
    const TSharedPtr<FJsonObject>* Arrival=nullptr;
    if(Profile->TryGetObjectField(TEXT("approach_arrival"),Arrival))
    {
        ApproachMotion.ArrivalSourceDuration=(*Arrival)->GetNumberField(TEXT("source_duration_seconds"));
        ApproachMotion.ArrivalSourceDistance=(*Arrival)->GetNumberField(TEXT("source_distance_cm"));
        ApproachMotion.ArrivalStart=(*Arrival)->GetNumberField(TEXT("start_seconds"));
        const TSharedPtr<FJsonObject>* Clip=nullptr;
        if(!Clips->TryGetObjectField(TEXT("approach_arrival"),Clip)||ApproachMotion.StanceDistance.IsEmpty()||
           !FMath::IsFinite(ApproachMotion.ArrivalSourceDuration)||!FMath::IsFinite(ApproachMotion.ArrivalSourceDistance)||
           !FMath::IsFinite(ApproachMotion.ArrivalStart)||ApproachMotion.ArrivalSourceDistance<=0||
           ApproachMotion.ArrivalStart<0||ApproachMotion.ArrivalStart>=ApproachMotion.ArrivalSourceDuration||
           ApproachMotion.ArrivalSourceDuration-ApproachMotion.ArrivalStart>(*Clip)->GetNumberField(TEXT("duration"))+.0001)
        {Error=TEXT("接近動作預備姿勢與原譜不一致");return false;}
    }
    double Gap=123.5459;Profile->TryGetNumberField(TEXT("attack_gap_cm"),Gap);
    bool Stationary=false;Profile->TryGetBoolField(TEXT("stationary"),Stationary);
    const FVector Direction=(Other.Home-U.Home).GetSafeNormal2D();AttackPosition=Stationary?U.Home:Other.Home-Direction*Gap;AttackPosition.Z=U.Home.Z;
    double AttackLateral=0;Profile->TryGetNumberField(TEXT("attack_lateral_cm"),AttackLateral);
    if(!FMath::IsFinite(AttackLateral)){Error=TEXT("普攻側向站位無效");return false;}
    AttackPosition+=U.Facing.RotateVector(FVector(AttackLateral,0,0));
    AttackRootCurve.Empty();const TArray<TSharedPtr<FJsonValue>>* Root=nullptr;
    if(Profile->TryGetArrayField(TEXT("attack_root_cm"),Root))for(const auto& V:*Root)
    {const auto& P=V->AsArray();AttackRootCurve.Emplace(P[0]->AsNumber(),P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber());}
    const TSharedPtr<FJsonObject>* WindFit=nullptr;
    if(Profile->TryGetObjectField(TEXT("wind_stage_fit"),WindFit))
    {
        const double WindGap=FVector::DotProduct(Other.Home-U.Home,U.Facing.RotateVector(FVector::RightVector));
        const double SourceGap=(*WindFit)->GetNumberField(TEXT("source_gap_cm")),Near=(*WindFit)->GetNumberField(TEXT("near_cm"));
        if(!FMath::IsFinite(WindGap)||WindGap<=Near||SourceGap<=Near){Error=TEXT("風魔神瞬移站位不足");return false;}
        // Fit after sampling, so body and VFX share the same piecewise map at subframes.
    }
    double EndGap=0;
    if(Profile->TryGetNumberField(TEXT("attack_end_gap_cm"),EndGap)&&
       !FDragonBattleMotion::FitForward(AttackRootCurve,FVector::DotProduct(Other.Home-AttackPosition,U.Facing.RotateVector(FVector::RightVector)),EndGap))
    {Error=TEXT("瞬身位移曲線無法適配實際站位");return false;}
    double MinimumGap=0;
    if(Profile->TryGetNumberField(TEXT("minimum_attack_gap_cm"),MinimumGap))
    {
        double Launch=-1,Muzzle=0,Flight=0;const TSharedPtr<FJsonObject>* Projectile=nullptr;
        if(Profile->TryGetObjectField(TEXT("projectile_clearance"),Projectile))
        {Launch=(*Projectile)->GetNumberField(TEXT("launch_seconds"));Muzzle=(*Projectile)->GetNumberField(TEXT("muzzle_forward_cm"));Flight=(*Projectile)->GetNumberField(TEXT("minimum_flight_cm"));}
        const double Available=FVector::DotProduct(Other.Home-AttackPosition,U.Facing.RotateVector(FVector::RightVector));
        if(!FDragonBattleMotion::FitForwardWithin(AttackRootCurve,Available,MinimumGap,Launch,Muzzle,Flight))
        {Error=TEXT("普攻站位不足以保留角色與投射物間距");return false;}
    }
    FString RootClock;Profile->TryGetStringField(TEXT("attack_root_clock"),RootClock);bRootUsesPresentation=RootClock==TEXT("presentation");
    bHoldUsesAttackRoot=false;Profile->TryGetBoolField(TEXT("hold_uses_attack_root"),bHoldUsesAttackRoot);
    if(bHoldUsesAttackRoot&&!bRootUsesPresentation){Error=TEXT("收招位移必須使用表現時間軸");return false;}
    AttackTilt.Empty();const TArray<TSharedPtr<FJsonValue>>* Tilt=nullptr;
    if(Profile->TryGetArrayField(TEXT("attack_tilt_degrees"),Tilt))for(const auto& V:*Tilt)
    {const auto& P=V->AsArray();AttackTilt.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    RetreatTilt.Empty();
    if(Profile->TryGetArrayField(TEXT("retreat_tilt_degrees"),Tilt))for(const auto& V:*Tilt)
    {const auto& P=V->AsArray();RetreatTilt.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    TargetRootCurve.Empty();
    if(Profile->TryGetArrayField(TEXT("attack_target_root_cm"),Root))for(const auto& V:*Root)
    {const auto& P=V->AsArray();TargetRootCurve.Emplace(P[0]->AsNumber(),P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber());}
    double ForwardScale=1.;
    if(!AttackRootCurve.IsEmpty()&&TargetRootCurve.IsEmpty()&&!Profile->HasField(TEXT("wind_stage_fit")))
    {
        const double Available=FVector::DotProduct(Other.Home-AttackPosition,U.Facing.RotateVector(FVector::RightVector));
        const double SideGap=FMath::Min(85.,Available*.5);
        if(!FDragonBattleMotion::FitForwardWithin(AttackRootCurve,Available,SideGap,-1.,0.,0.,&ForwardScale))
        {Error=TEXT("普攻位移無法維持我方在左、敵方在右");return false;}
    }
    AttackEndPosition=AttackPosition+AttackRoot(bRootUsesPresentation?Attack+(bHoldUsesAttackRoot?RecoveryHold:0.):AttackBodyTime(Attack));
    for(auto Player:ActionVfx)if(Player)Player->Stop();
    for(auto Player:VariantVfx)if(Player)Player->Stop();
    ApplyActionBloom(nullptr);
    if(auto* Player=ActiveActionVfx())
    {
        Player->SetAnchors(U.Home,AttackPosition,AttackEndPosition,U.Facing,bAttackSourceHit,ForwardScale);
        if(Profile->HasField(TEXT("authored_arrow")))
        {
            if(!Stationary||Contacts.Num()!=1){Error=TEXT("弓箭動作必須為原地單次接觸");return false;}
            if(!Player->AuthoredArrowContact(Contacts[0],Error))return false;
            // Body playback retains its accepted speed. Only extend the
            // presentation hold when a farther target needs more flight time.
            const double Tail=FMath::Max(0.,Attack-Profile->GetArrayField(TEXT("hit_seconds"))[0]->AsNumber());
            Attack=FMath::Max(Attack,Contacts[0]+Tail);
        }
    }
    ApproachMotion.Distance=FVector::Dist2D(U.Home,AttackPosition);
    Approach=Stationary?0:ApproachMotion.ChooseDuration();ApproachMotion.Duration=Approach;
    if((!ApproachMotion.StanceDistance.IsEmpty()||!ApproachMotion.ProgressCurve.IsEmpty()||ApproachMotion.bElapsedBodyClock)&&
       !ApproachMotion.PrepareStanceClock(Clips->GetObjectField(TEXT("approach"))->GetNumberField(TEXT("duration"))))
    {Error=TEXT("接近動作支撐腳曲線與循環不一致");return false;}
    // The source has already prepared this hit. Extend only visual recovery so
    // a fatal hit can show the accepted defeat clip without another rule commit.
    const auto Physical=State->GetObjectField(TEXT("physical_step"));
    if(Physical->GetBoolField(TEXT("hit"))&&Physical->GetNumberField(TEXT("total_damage"))>=Other.Hp)
    {
        const TSharedPtr<FJsonObject>* Defeat=nullptr;
        if(Other.Art->GetObjectField(TEXT("clips"))->TryGetObjectField(TEXT("defeat"),Defeat))
            Recovery=FMath::Max(Recovery,Contacts.Last()+(*Defeat)->GetNumberField(TEXT("duration"))-Attack);
    }
    else
    {
        const TSharedPtr<FJsonObject>* Profiles=nullptr,*Reaction=nullptr;
        if(Other.Art->TryGetObjectField(TEXT("reaction_profiles"),Profiles)&&
           (*Profiles)->TryGetObjectField(Physical->GetBoolField(TEXT("hit"))?TEXT("heavy_hurt"):TEXT("evade"),Reaction))
            Recovery=FMath::Max(Recovery,Contacts.Last()+(*Reaction)->GetNumberField(TEXT("duration_seconds"))-Attack);
    }
    TArray<double> Markers;for(const auto& V:B->GetArrayField(TEXT("physical_marker_seconds")))Markers.Add(V->AsNumber());
    TArray<int32> ContactIndices;const TArray<TSharedPtr<FJsonValue>>* Indices=nullptr;
    if(Profile->TryGetArrayField(TEXT("source_marker_contact_indices"),Indices))for(const auto& V:*Indices)ContactIndices.Add(V->AsNumber());
    if(!ActionClock.Build(B->GetNumberField(TEXT("physical_duration_seconds")),Markers,Approach,Attack,Recovery,Contacts,Error,ContactIndices))return false;
    CameraMove=FDragonCameraMove();CameraMove.Form=U.Form;CameraMove.Chapter=State->GetIntegerField(TEXT("chapter"));
    CameraMove.bBoss=FDragonBattleCameraPolicy::IsBossForm(U.Form);
    CameraMove.bEnemyActing=Acting==1;
    CameraMove.Start=0;
    CameraMove.FirstHit=Approach+Contacts[0];CameraMove.LastHit=Approach+Contacts.Last();
    const float RawEnd=ActionClock.Duration();
    CameraMove.End=FMath::Max(CameraMove.LastHit+12.f/24.f,RawEnd-(RawEnd>=CameraMove.LastHit+20.f/24.f?4.f/24.f:0.f));
    double LeaveHomeTime=Contacts[0];
    if(Stationary)
    {
        const FVector ForwardAxis=U.Facing.RotateVector(FVector::RightVector);
        const int32 Steps=FMath::CeilToInt(Contacts[0]*24.);
        for(int32 Step=0;Step<=Steps;++Step)
        {
            const double Sec=FMath::Min(Contacts[0],Step/24.);
            if(FVector::DotProduct(AttackRoot(bRootUsesPresentation?Sec:AttackBodyTime(Sec)),ForwardAxis)>150.)
            {LeaveHomeTime=Sec;break;}
        }
    }
    FDragonBattleCameraPolicy::ResolvePhysicalTiming(Stationary,Approach,Contacts[0],LeaveHomeTime,CameraMove.Release,CameraMove.bWindup);
    CameraMove.bTravel=true;
    if(bAttackSourceHit)
    {
        for(int32 I=1;I<AttackBodyClock.Num();++I)
        {
            const double DtSeg=AttackBodyClock[I].X-AttackBodyClock[I-1].X;
            const double DySeg=AttackBodyClock[I].Y-AttackBodyClock[I-1].Y;
            if(DtSeg>.01&&DySeg<=.05*DtSeg)
                CameraMove.Pauses.Add(FVector2D(Approach+AttackBodyClock[I-1].X,Approach+AttackBodyClock[I].X));
        }
        if(CameraMove.Pauses.IsEmpty()&&U.Form==50&&ActionChoice.Id!=TEXT("b"))
            CameraMove.Pauses.Add(FVector2D(Approach+79.f/24.f,Approach+84.f/24.f));
    }
    CameraMove.Friendly=Sides[0].Home+FVector(0,0,90);CameraMove.Enemy=Sides[1].Home+FVector(0,0,90);
    ++BattleActionCount;
    StageEnvelopeLocation=StageEnvelopePeakLocation=IdleStageLocation;StageEnvelopeReleaseStart=-1.;
    if(bStaticCameraBattle||bBattleDynamicCameraUsed)
    {
        CameraGroup=EDragonCameraGroup::Still;
    }
    else
    {
        CameraGroup=GetGameInstance<UDragonGameInstance>()->BattleCamera().Select(CameraMove);
        if(CameraGroup!=EDragonCameraGroup::Still){bBattleDynamicCameraUsed=true;++BattleDynamicCameraCount;}
    }
    FDragonSfxAction Audio;Audio.Approach=Approach;Audio.Attack=Attack;Audio.Hold=RecoveryHold;Audio.Retreat=RetreatDuration;
    Audio.AudioKey=ActionChoice.AudioKey;
    Audio.ApproachMotion=ApproachMotion;
    Audio.RunRamp=RunRamp;Audio.RunSpeed=RunSpeed;Audio.RunPlayRate=RunPlayRate;Audio.RunDistance=FVector::Dist2D(U.Home,AttackPosition);Audio.Contacts=Contacts;
    if(!GetGameInstance()->GetSubsystem<UDragonSfx>()->BeginAction(U.Form,Audio,Acting==1,Physical->GetBoolField(TEXT("hit")),Error))return false;
    return true;
}
FVector ABattleDirector::AttackRoot(double Seconds)const
{
    FVector Local=FDragonBattleMotion::AttackOffset(AttackRootCurve,TargetRootCurve,Seconds,bAttackSourceHit);
    const TSharedPtr<FJsonObject>* Fit=nullptr;
    if(ActionChoice.Profile->TryGetObjectField(TEXT("wind_stage_fit"),Fit))
    {
        const double Gap=FVector::DotProduct(Sides[1-Acting].Home-Sides[Acting].Home,Sides[Acting].Facing.RotateVector(FVector::RightVector));
        Local.Y=FDragonWindStageMotion::Forward(Local.Y,(*Fit)->GetNumberField(TEXT("source_gap_cm")),Gap,(*Fit)->GetNumberField(TEXT("near_cm")),(*Fit)->GetNumberField(TEXT("finish_gap_cm")),Seconds>=(*Fit)->GetNumberField(TEXT("return_start_seconds")));
    }
    bool ReturnsHome=false;
    if(Local.Y<0.&&ActionChoice.Profile->TryGetBoolField(TEXT("attack_returns_to_home"),ReturnsHome)&&ReturnsHome&&
       !AttackRootCurve.IsEmpty()&&AttackRootCurve.Last().Z<-1.)
    {
        const FVector HomeDelta=Sides[Acting].Facing.UnrotateVector(Sides[Acting].Home-AttackPosition);
        const double K=FMath::Clamp(Local.Y/double(AttackRootCurve.Last().Z),0.,1.);
        Local.X=FMath::Lerp(Local.X,HomeDelta.X,K);Local.Y=HomeDelta.Y*K;
    }
    return Sides[Acting].Facing.RotateVector(Local);
}
void ABattleDirector::UpdateAction(const TSharedPtr<FJsonObject>& State)
{
    bool Heavy=false;ActionChoice.Profile->TryGetBoolField(TEXT("four_k_volume_downsample"),Heavy);
    if(!Heavy)if(auto* Vfx=ActiveActionVfx())Heavy=Vfx->HasRegisteredVolumes();
    UpdateHeavyVolumeQuality(Heavy);
    auto& U=Sides[Acting];auto& Target=Sides[1-Acting];
    double Tilt=0;
    if(ActionTime<Approach)
    {
        const double K=ApproachMotion.Progress(ActionTime);Tilt=ApproachMotion.Tilt(ActionTime);
        U.Actor->SetActorLocation(FMath::Lerp(U.Home,AttackPosition,K));
        double Arrival=0;
        if(ApproachMotion.ArrivalTime(ActionTime,Arrival))
            Animate(U,TEXT("approach_arrival"),Arrival,false,U.Clip!=TEXT("approach"));
        else Animate(U,TEXT("approach"),ApproachMotion.BodyTime(ActionTime),true);
    }
    else if(ActionTime<Approach+Attack)
    {
        const double T=AttackBodyTime(ActionTime-Approach);
        const double Phase=ActionTime-Approach;
        U.Actor->SetActorLocation(AttackPosition+AttackRoot(bRootUsesPresentation?Phase:T));Animate(U,ActionChoice.Clip,T,false,!bAttackEntryPreblended);
        if(!AttackTilt.IsEmpty())
        {
            Tilt=AttackTilt.Last().Y;
            for(int32 I=1;I<AttackTilt.Num();++I)if(Phase<=AttackTilt[I].X)
            {const auto A=AttackTilt[I-1],B=AttackTilt[I];Tilt=FMath::Lerp(A.Y,B.Y,FMath::Clamp((Phase-A.X)/(B.X-A.X),0.,1.));break;}
        }
    }
    else
    {
        const double T=ActionTime-Approach-Attack-RecoveryHold;
        if(T<0)
        {
            // Some accepted CC timelines start retreat anticipation between
            // the final hold frame and the fractional retreat boundary.
            U.Actor->SetActorLocation(bHoldUsesAttackRoot?AttackPosition+AttackRoot(ActionTime-Approach):AttackEndPosition);
            Animate(U,TEXT("idle"),T+RecoveryHold,true);
        }
        else
        {
            double Progress=T>=RetreatDuration?1:0;
            for(int32 I=1;I<RetreatProgress.Num();++I)if(T<=RetreatProgress[I].X)
            {const auto A=RetreatProgress[I-1],B=RetreatProgress[I];Progress=FMath::Lerp(A.Y,B.Y,FMath::Clamp((T-A.X)/(B.X-A.X),0.,1.));break;}
            double Lateral=0;
            for(int32 I=1;I<RetreatLateral.Num();++I)if(T<=RetreatLateral[I].X)
            {const auto A=RetreatLateral[I-1],B=RetreatLateral[I];Lateral=FMath::Lerp(A.Y,B.Y,FMath::Clamp((T-A.X)/(B.X-A.X),0.,1.));break;}
            U.Actor->SetActorLocation(FMath::Lerp(AttackEndPosition,U.Home,Progress)+U.Facing.RotateVector(FVector(Lateral,0,0)));
            Animate(U,T>=RetreatDuration?TEXT("idle"):ReturnClip,T>=RetreatDuration?Clock:T,T>=RetreatDuration||ReturnClip==TEXT("idle"),T>=RetreatDuration||!bReturnEntryPreblended);
            for(int32 I=1;I<RetreatTilt.Num();++I)if(T<=RetreatTilt[I].X)
            {const auto A=RetreatTilt[I-1],B=RetreatTilt[I];Tilt=FMath::Lerp(A.Y,B.Y,FMath::Clamp((T-A.X)/(B.X-A.X),0.,1.));break;}
        }
    }
    U.Actor->SetActorRotation(U.Facing.Quaternion()*FQuat(FVector::ForwardVector,FMath::DegreesToRadians(-Tilt)));
    ApplyBridgeSway(Acting);
    const auto Physical=State->GetObjectField(TEXT("physical_step"));
    Target.Actor->SetActorRotation(Target.Facing);
    FVector TargetOffset=FVector::ZeroVector;
    if(Physical->GetBoolField(TEXT("hit"))&&!TargetRootCurve.IsEmpty()&&ActionTime>=Approach)
    {
        TargetOffset=U.Facing.RotateVector(FDragonBattleMotion::Sample(TargetRootCurve,ActionTime-Approach));
    }
    Target.Actor->SetActorLocation(Target.Home+TargetOffset);
    ApplyBridgeSway(1-Acting);
    GetGameInstance()->GetSubsystem<UDragonSfx>()->Update(TEXT("battle/action"),ActionTime,Physical->GetBoolField(TEXT("hit")));
    if(auto* Vfx=ActiveActionVfx())
    {
        if(ActionTime<Approach)
        {
            double T=ActionTime;
            if(ApproachMotion.BoostDuration>0)T=ApproachMotion.SourceTime(T,ActionChoice.Profile->GetObjectField(TEXT("vfx"))->GetObjectField(TEXT("segments"))->GetObjectField(TEXT("approach"))->GetNumberField(TEXT("duration")));
            Vfx->Update(TEXT("approach"),T,Physical->GetBoolField(TEXT("hit")));
        }
        else if(ActionTime<Approach+Attack+RecoveryHold)Vfx->Update(TEXT("attack"),ActionTime-Approach,Physical->GetBoolField(TEXT("hit")));
        else if(RetreatDuration>0)Vfx->Update(ReturnVfxClip,ActionTime-Approach-Attack-RecoveryHold,Physical->GetBoolField(TEXT("hit")));
        else Vfx->Stop();
    }
    int32 Count=0;for(double Contact:Contacts)if(ActionTime>=Approach+Contact)++Count;
    // Traverse every crossed contact, including multiple contacts in one
    // render tick. This is presentation only: source damage markers remain
    // owned by ActionClock/the original combat VM.
    auto* Sfx=GetGameInstance()->GetSubsystem<UDragonSfx>();
    while(LastContacts<Count)
    {
        TriggerImpactSequencesOnce();
        const double ContactClock=Clock-(ActionTime-Approach-Contacts[LastContacts]);
        ++LastContacts;
        if(!Physical->GetBoolField(TEXT("hit"))&&IsSideParalyzed(1-Acting))
        {
            Sfx->FinishReactionInterval(1-Acting,ContactClock-Target.ReactionAt);
            BeginUnitReaction(Target,FString(),ContactClock);
        }
        else
        {
            const bool bHasLightHurt=Target.Art&&Target.Art->GetObjectField(TEXT("clips"))->HasField(TEXT("hurt"));
            const FString NextReaction=Physical->GetBoolField(TEXT("hit"))
                ?((LastContacts==Contacts.Num()||!bHasLightHurt)?TEXT("heavy_hurt"):TEXT("hurt"))
                :TEXT("evade");
            const double PrevAt=Target.ReactionAt;
            if(BeginUnitReaction(Target,NextReaction,ContactClock))
            {
                Sfx->FinishReactionInterval(1-Acting,ContactClock-PrevAt);
                // The new interval is explicit; elapsed time alone cannot identify a
                // restart when a slow tick crosses two closely spaced contacts.
                Sfx->Reaction(1-Acting,Target.Form,Target.Reaction,0.,true,true);
            }
        }
    }
    if(Target.Hp<=0&&Target.Reaction!=TEXT("defeat"))
    {
        BeginUnitReaction(Target,TEXT("defeat"),Clock-(LastContacts>0?ActionTime-Approach-Contacts[LastContacts-1]:0.));
    }
    UpdateReaction(1-Acting);
    // Fit stage-level knockback, giant pose height and HUD clearance on the
    // base camera BEFORE evaluating CC's dynamic camera group (0/A/B/C/E), so
    // Group A/B zoom, Group C windup focus and Group E follow are never erased
    // by post-hoc backward dollying or horizontal clamping.
    if(bStaticCameraBattle)
    {
        ApplyActionBloom(ActiveActionVfx());
        const FDragonCameraPose StaticPose{CameraBase.Location,CameraBase.Rotation,CameraBase.Focal};
        const int32 LeftIdx=Sides[0].ScreenSide==0?0:1;
        const FVector LiveFriendly=Sides[LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
        const FVector LiveEnemy=Sides[1-LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
        if(FDragonBattleCameraPolicy::ScreenX(LiveFriendly,StaticPose,CameraBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(LiveEnemy,StaticPose,CameraBase.SensorWidth))
        {Error=TEXT("戰鬥鏡頭違反我方在左的約束");return;}
        Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
        SyncCh25ParallaxCards();
        if(auto* Vfx=ActiveActionVfx())Vfx->UpdateCameraProjection();
        return;
    }
    FDragonCameraBase StageBase=CameraBase;
    float StageRootMargin=.15f,StageBodyMarginX=.08f;
    const double LastHitSec=Approach+(Contacts.IsEmpty()?Attack:Contacts.Last());
    if(!ResolveActionStageBase(StageBase,ActionTime,LastHitSec,double(CameraMove.End),true,&StageRootMargin,&StageBodyMarginX))
    {Error=TEXT("人物完整姿態超出戰鬥取景範圍");return;}
    auto Pose=CameraPolicy.Evaluate(CameraGroup,CameraMove,StageBase,ActionTime);
    const int32 LeftIdx=Sides[0].ScreenSide==0?0:1;
    const FVector LiveFriendly=Sides[LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
    const FVector LiveEnemy=Sides[1-LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
    if(!FDragonBattleCameraPolicy::ClampDynamicPose(Pose,CameraGroup,CameraMove,ActionTime,LiveFriendly,LiveEnemy,ActingFramingPoints,AllFramingPoints,CameraBase.SensorWidth,Camera->GetCineCameraComponent()->Filmback.SensorHeight,StageRootMargin,StageBodyMarginX))
    {Error=TEXT("人物完整姿態超出戰鬥取景範圍");return;}
    if(auto* Vfx=ActiveActionVfx()){Pose.Rotation+=Vfx->Shake();Pose.Location.Z+=Vfx->CameraBob();}
    ApplyActionBloom(ActiveActionVfx());
    // Civilian kits have no acting phase. Their accepted reaction/ground
    // shake curves must be sampled from the defender's independent clock.
    bool ReactionOnly=false;Target.Art->TryGetBoolField(TEXT("reaction_only"),ReactionOnly);
    if(ReactionOnly&&ActionVfx[1-Acting])Pose.Rotation+=ActionVfx[1-Acting]->Shake();
    // Check the live actors after action/reaction and camera motion. Forward
    // fitting and VFX rebasing share the same scale throughout the action.
    if(FDragonBattleCameraPolicy::ScreenX(LiveFriendly,Pose,CameraBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(LiveEnemy,Pose,CameraBase.SensorWidth))
    {Error=TEXT("戰鬥鏡頭違反我方在左的約束");return;}
    Camera->SetActorLocationAndRotation(Pose.Location,Pose.Rotation);Camera->GetCineCameraComponent()->SetCurrentFocalLength(Pose.Focal);
    SyncCh25ParallaxCards();
    if(auto* Vfx=ActiveActionVfx())Vfx->UpdateCameraProjection();
}
void ABattleDirector::ApplyActionBloom(UDragonActionVfx* Vfx)
{
    if(!Camera.IsValid())return;
    auto& PP=Camera->GetCineCameraComponent()->PostProcessSettings;double Value=0;
    if(Vfx&&Vfx->CameraBloom(Value))
    {
        if(!bActionBloomSaved){PreviousBloom=PP.BloomIntensity;bPreviousBloomOverride=PP.bOverride_BloomIntensity;bActionBloomSaved=true;}
        PP.bOverride_BloomIntensity=true;PP.BloomIntensity=Value;
    }
    else if(bActionBloomSaved)
    {
        PP.BloomIntensity=PreviousBloom;PP.bOverride_BloomIntensity=bPreviousBloomOverride;bActionBloomSaved=false;
    }
}
bool ABattleDirector::ResolveActionStageBase(FDragonCameraBase& OutStageBase,double CurrentTime,double LastHitTime,double ReturnEndTime,bool bTrackLiveCombatants,float* OutStageRootMargin,float* OutStageBodyMarginX)
{
    FDragonCameraBase RawStageBase=CameraBase;
    if(!ComputeStageBase(RawStageBase,CameraMove,bTrackLiveCombatants,OutStageRootMargin,OutStageBodyMarginX,&IdleStageLocation))
        return false;
    const FRotationMatrix Horizontal(FRotator(0.,CameraBase.Rotation.Yaw,0.));
    const FVector Fwd=Horizontal.GetUnitAxis(EAxis::X),Rail=Horizontal.GetUnitAxis(EAxis::Y);
    auto ToRig=[&](const FVector& Loc)
    {
        const FVector D=Loc-IdleStageLocation;
        return FVector(-FVector::DotProduct(D,Fwd),FVector::DotProduct(D,Rail),D.Z);
    };
    auto FromRig=[&](const FVector& Rig)
    {
        return IdleStageLocation-Fwd*Rig.X+Rail*Rig.Y+FVector(0.,0.,Rig.Z);
    };
    auto MergeOuter=[](const FVector& Cur,const FVector& Cand,bool& bGrew)
    {
        FVector Out=Cur;
        if(Cand.X>Out.X+1.e-4){Out.X=Cand.X;bGrew=true;}
        if(FMath::Abs(Cand.Y)>FMath::Abs(Out.Y)+1.e-4){Out.Y=Cand.Y;bGrew=true;}
        if(FMath::Abs(Cand.Z)>FMath::Abs(Out.Z)+1.e-4){Out.Z=Cand.Z;bGrew=true;}
        return Out;
    };
    const FVector RawRig=ToRig(RawStageBase.Location);
    FVector EnvRig=ToRig(StageEnvelopeLocation),PeakRig=ToRig(StageEnvelopePeakLocation);
    const double RawDist=RawRig.Size(),PeakDist=PeakRig.Size();
    const double SafeEnd=FMath::Max(LastHitTime+.30,ReturnEndTime);
    FVector SeedLocation=StageEnvelopeLocation;
    if(CurrentTime<=LastHitTime||RawDist>=PeakDist*.75)
    {
        bool bGrew=false;
        EnvRig=MergeOuter(EnvRig,RawRig,bGrew);
        if(bGrew)
        {
            bool bPeakGrew=false;
            PeakRig=MergeOuter(PeakRig,EnvRig,bPeakGrew);
            StageEnvelopeLocation=FromRig(EnvRig);
            StageEnvelopePeakLocation=FromRig(PeakRig);
            StageEnvelopeReleaseStart=-1.;
        }
        SeedLocation=StageEnvelopeLocation;
    }
    else
    {
        if(StageEnvelopeReleaseStart<0.)
        {
            StageEnvelopeReleaseStart=CurrentTime;
            StageEnvelopePeakLocation=StageEnvelopeLocation;
        }
        if(CurrentTime>=SafeEnd||SafeEnd<=StageEnvelopeReleaseStart+1.e-4)
        {
            SeedLocation=IdleStageLocation;
        }
        else
        {
            const double U=FMath::Clamp((CurrentTime-StageEnvelopeReleaseStart)/FMath::Max(.30,SafeEnd-StageEnvelopeReleaseStart),0.,1.);
            const double SmoothU=U*U*U*(U*(U*6.-15.)+10.);
            FVector LerpRig=ToRig(FMath::Lerp(StageEnvelopePeakLocation,IdleStageLocation,SmoothU));
            LerpRig.X=FMath::Min(LerpRig.X,FMath::Max(0.,EnvRig.X));
            LerpRig.Y=(LerpRig.Y*EnvRig.Y>0.)?FMath::Sign(LerpRig.Y)*FMath::Min(FMath::Abs(LerpRig.Y),FMath::Abs(EnvRig.Y)):0.;
            LerpRig.Z=(LerpRig.Z*EnvRig.Z>0.)?FMath::Sign(LerpRig.Z)*FMath::Min(FMath::Abs(LerpRig.Z),FMath::Abs(EnvRig.Z)):0.;
            SeedLocation=FromRig(LerpRig);
        }
    }
    if(!ComputeStageBase(OutStageBase,CameraMove,bTrackLiveCombatants,OutStageRootMargin,OutStageBodyMarginX,&SeedLocation))
        return false;
    StageEnvelopeLocation=OutStageBase.Location;
    bool bOutPeakGrew=false;
    PeakRig=MergeOuter(ToRig(StageEnvelopePeakLocation),ToRig(OutStageBase.Location),bOutPeakGrew);
    if(bOutPeakGrew)StageEnvelopePeakLocation=FromRig(PeakRig);
    return true;
}
void ABattleDirector::AppendExtremeBodyFramingPoints(
    const USkeletalMeshComponent* BodyMesh,
    const FRotationMatrix& Basis,
    double Padding,
    TArray<FVector>& OutPoints,
    TArray<FVector>* OutActingPoints)
{
    if(!BodyMesh)return;
    const TArray<FTransform>& Bones=BodyMesh->GetComponentSpaceTransforms();
    const int32 NumBones=Bones.Num();
    if(NumBones<=0)return;
    const FTransform& CompToWorld=BodyMesh->GetComponentTransform();
    const FVector FwdAxis=Basis.GetUnitAxis(EAxis::X);
    const FVector RightAxis=Basis.GetUnitAxis(EAxis::Y);
    const FVector UpAxis=Basis.GetUnitAxis(EAxis::Z);
    auto EmitBone=[&](const FVector& WorldPos)
    {
        for(double X:{-1.,1.})for(double Y:{-1.,1.})
        {
            const FVector Padded=WorldPos+Padding*(X*RightAxis+Y*UpAxis);
            OutPoints.Add(Padded);
            if(OutActingPoints)OutActingPoints->Add(Padded);
        }
    };
    if(NumBones<=24)
    {
        for(const FTransform& Bone:Bones)EmitBone(CompToWorld.TransformPosition(Bone.GetLocation()));
        return;
    }
    // Exact linear projection into component space: Dot(R*(S*p), A) == Dot(p, S*(R^-1*A)).
    const FVector CompScale=CompToWorld.GetScale3D();
    const FQuat InvRot=CompToWorld.GetRotation().Inverse();
    const FVector LFwd=CompScale*InvRot.RotateVector(FwdAxis);
    const FVector LRight=CompScale*InvRot.RotateVector(RightAxis);
    const FVector LUp=CompScale*InvRot.RotateVector(UpAxis);
    const FVector Dirs[13]={
        -LFwd,
        LRight,-LRight,LUp,-LUp,
        LRight-0.25*LFwd,-LRight-0.25*LFwd,
        LRight-0.55*LFwd,-LRight-0.55*LFwd,
        LUp-0.15*LFwd,-LUp-0.15*LFwd,
        LUp-0.35*LFwd,-LUp-0.35*LFwd
    };
    double BestVal[13];
    int32 BestIdx[13];
    for(int32 K=0;K<13;++K){BestVal[K]=-DBL_MAX;BestIdx[K]=0;}
    for(int32 I=0;I<NumBones;++I)
    {
        const FVector P=Bones[I].GetLocation();
        for(int32 K=0;K<13;++K)
        {
            const double V=FVector::DotProduct(P,Dirs[K]);
            if(V>BestVal[K]){BestVal[K]=V;BestIdx[K]=I;}
        }
    }
    int32 UniqueIdx[13];
    int32 UniqueCount=0;
    for(int32 K=0;K<13;++K)
    {
        const int32 Idx=BestIdx[K];
        bool bSeen=false;
        for(int32 J=0;J<UniqueCount;++J){if(UniqueIdx[J]==Idx){bSeen=true;break;}}
        if(!bSeen)UniqueIdx[UniqueCount++]=Idx;
    }
    for(int32 J=0;J<UniqueCount;++J)
    {
        EmitBone(CompToWorld.TransformPosition(Bones[UniqueIdx[J]].GetLocation()));
    }
}

bool ABattleDirector::ComputeStageBase(FDragonCameraBase& OutStageBase,const FDragonCameraMove& AnchorMove,bool bTrackLiveCombatants,float* OutStageRootMargin,float* OutStageBodyMarginX,const FVector* InitialLocationOverride)
{
    const FDragonCameraPose RawBasePose{CameraBase.Location,CameraBase.Rotation,CameraBase.Focal};
    FDragonCameraPose StagePose{InitialLocationOverride?*InitialLocationOverride:CameraBase.Location,CameraBase.Rotation,CameraBase.Focal};
    float StageRootMargin=.15f,StageBodyMarginX=.08f;
    if(SingleActorCast())
    {
        const float BaseU=FDragonBattleCameraPolicy::ScreenX(AnchorMove.Friendly,RawBasePose,CameraBase.SensorWidth);
        StageRootMargin=FMath::Clamp(FMath::Min3(.15f,BaseU-1.e-4f,1.f-BaseU-1.e-4f),.04f,.15f);
        StageBodyMarginX=FMath::Clamp(FMath::Min3(.08f,BaseU-.06f,1.f-BaseU-.06f),.03f,.08f);
    }
    else
    {
        const float BaseLeftU=FDragonBattleCameraPolicy::ScreenX(AnchorMove.Friendly,RawBasePose,CameraBase.SensorWidth);
        const float BaseRightU=FDragonBattleCameraPolicy::ScreenX(AnchorMove.Enemy,RawBasePose,CameraBase.SensorWidth);
        StageRootMargin=FMath::Clamp(FMath::Min3(.15f,BaseLeftU-1.e-4f,1.f-BaseRightU-1.e-4f),.04f,.15f);
        StageBodyMarginX=FMath::Clamp(FMath::Min3(.08f,BaseLeftU-.06f,1.f-BaseRightU-.06f),.03f,.08f);
    }
    if(OutStageRootMargin)*OutStageRootMargin=StageRootMargin;
    if(OutStageBodyMarginX)*OutStageBodyMarginX=StageBodyMarginX;
    FDragonCameraMove LiveMove=AnchorMove;
    if(!SingleActorCast()&&Sides[0].Actor.IsValid()&&Sides[1].Actor.IsValid())
    {
        const int32 LeftIdx=Sides[0].ScreenSide==0?0:1;
        LiveMove.Friendly=Sides[LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
        LiveMove.Enemy=Sides[1-LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
        if(bTrackLiveCombatants&&!FDragonBattleCameraPolicy::KeepCombatantsInFrame(StagePose,LiveMove,CameraBase.SensorWidth,StageRootMargin))
            return false;
    }
    BodyFramingPoints.Reset();ActingFramingPoints.Reset();AllFramingPoints.Reset();
    const FRotationMatrix Basis(StagePose.Rotation);float TopMargin=.08f,BottomMargin=.08f;
    const int32 ParticipantCount=SingleActorCast()?1:2;
    for(int32 SideIdx=0;SideIdx<ParticipantCount;++SideIdx)
    {
        const auto& Side=Sides[SideIdx];
        double Padding=0;
        if(!Side.Art->TryGetNumberField(TEXT("body_framing_padding_cm"),Padding)||Padding<=0||!Side.Actor.IsValid())continue;
        // CC's enemy panel occupies y=40..190; the friendly panel begins at
        // y=890 in its 1080-high canvas. Keep tall bodies outside those bands
        // with a small reserve, without changing the panel artwork/layout.
        if(Side.ScreenSide==0)BottomMargin=.20f;else TopMargin=.20f;
        if(bSupportCast&&Side.Art->HasField(TEXT("battle_body_anchors")))
        {
            const FVector HeadPt=DragonBattleBodyPoint(Side.Actor.Get(),Side.Art,TEXT("head"),170)+FVector(0,0,60);
            BodyFramingPoints.Add(HeadPt);
            if(SideIdx==Acting)ActingFramingPoints.Add(HeadPt);
        }
        // Animate() has already refreshed the current blended bone transforms.
        // Batch 205: camera-basis extremal bone reduction preserves exact frustum envelope
        // while reducing 1,300+ cloth/hair bones (5,200 points) to ~24-36 points per mesh.
        DragonForEachBodyMesh(Side.Actor.Get(),[&](const USkeletalMeshComponent* BodyMesh)
        {
            AppendExtremeBodyFramingPoints(BodyMesh,Basis,Padding,BodyFramingPoints,SideIdx==Acting?&ActingFramingPoints:nullptr);
        });
    }
    if(SpellVfx&&SpellVfx->AppendStormFramingPoints(BodyFramingPoints,StagePose.Rotation.Quaternion()))
        TopMargin=BottomMargin=.20f;
    EffectFramingPoints.Reset();
    if(auto* Vfx=bCast?ActionVfx[Acting].Get():ActiveActionVfx())Vfx->AppendFramingPoints(EffectFramingPoints);
    if(bCasterOnlyCast&&SkillVfx)SkillVfx->AppendFramingPoints(EffectFramingPoints);
    ActingFramingPoints.Append(EffectFramingPoints);
    CompanionFramingPoints.Reset();
    if(!EffectFramingPoints.IsEmpty())
    {
        // A raised hero object can require a higher camera. Protect both CC
        // HUD bands and the other participant's feet in the same solve.
        TopMargin=BottomMargin=.20f;
        for(int32 SideIdx=0;SideIdx<ParticipantCount;++SideIdx)
        {
            const auto& Side=Sides[SideIdx];
            if(!Side.Actor.IsValid())continue;
            double Padding=0;Side.Art->TryGetNumberField(TEXT("body_framing_padding_cm"),Padding);
            if(Padding>0)continue;
            DragonForEachBodyMesh(Side.Actor.Get(),[&](const USkeletalMeshComponent* BodyMesh)
            {
                AppendExtremeBodyFramingPoints(BodyMesh,Basis,12.,CompanionFramingPoints,SideIdx==Acting?&ActingFramingPoints:nullptr);
            });
        }
    }
    AllFramingPoints=BodyFramingPoints;AllFramingPoints.Append(EffectFramingPoints);AllFramingPoints.Append(CompanionFramingPoints);
    if(!AllFramingPoints.IsEmpty()&&!FDragonBattleCameraPolicy::KeepPoseInFrame(StagePose,LiveMove,AllFramingPoints,CameraBase.SensorWidth,Camera->GetCineCameraComponent()->Filmback.SensorHeight,StageBodyMarginX,TopMargin,BottomMargin,StageRootMargin))
        return false;
    OutStageBase=FDragonCameraBase{StagePose.Location,StagePose.Rotation,StagePose.Focal,CameraBase.SensorWidth};
    return true;
}
bool ABattleDirector::AdvancePresentation(float& RuleDelta,const TSharedPtr<FJsonObject>& State)
{
    if(!bReady||!Error.IsEmpty()){UpdateHeavyVolumeQuality(false);return false;}
    const double Dt=FMath::Clamp(double(RuleDelta),0.,.1);Clock+=Dt;
    if(bItemLaserBattle){const bool Result=AdvanceItemLaser(RuleDelta,State,Dt);if(Error.IsEmpty()){UpdateBodyPresentation();SyncBattleStatusVfx(Dt);}return Result;}
    if(bCast){const bool Result=AdvanceCast(RuleDelta,State,Dt);if(Error.IsEmpty()){UpdateBodyPresentation();SyncBattleStatusVfx(Dt);}return Result;}
    for(const auto& V:State->GetArrayField(TEXT("units")))for(auto& U:Sides)
    {
        const auto Data=V->AsObject();if(Data->GetIntegerField(TEXT("slot"))!=U.Slot)continue;U.Data=Data;
        const double Hp=Data->GetNumberField(TEXT("hp"));
        if(Hp!=U.Hp)
        {
            U.HpBefore=U.Hp;U.Damage=FMath::Max(0,FMath::RoundToInt(U.Hp-Hp));U.Hp=Hp;U.HitAt=Clock;
            // CC battle_video/ui_sfx_demos: this is the number pop only.
            // The attack kit already owns the impact; hurt remains silent.
            if(U.Damage>0)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("num_dmg"));
        }
    }
    const auto B=State->GetObjectField(TEXT("battle_presentation"));const int32 Stage=B->GetIntegerField(TEXT("transition_stage"));
    const double Transition=B->GetNumberField(TEXT("transition_elapsed"));
    Fade=Stage==1?1-FMath::Clamp(Transition/.128,0.,1.):Stage>=4?FMath::Clamp(Transition/.128,0.,1.):0;
    if(Stage==2&&B->GetIntegerField(TEXT("animation_id"))>=0&&!B->GetBoolField(TEXT("cinematic_session")))
    {
        if(Serial!=B->GetIntegerField(TEXT("physical_serial"))&&!BeginAction(State))return false;
        ActionTime=FMath::Min(ActionTime+Dt,ActionClock.Duration());UpdateAction(State);
        UpdateBodyPresentation();
        SyncBattleStatusVfx(Dt);
        RuleDelta=FMath::Max(0.,ActionClock.SourceAt(ActionTime)-B->GetNumberField(TEXT("physical_elapsed_seconds")));
        if(ActionTime>=ActionClock.Duration())RuleDelta+=.000001f;
        return Error.IsEmpty();
    }
    for(auto Player:ActionVfx)if(Player)Player->Stop();
    for(auto Player:VariantVfx)if(Player)Player->Stop();
    ApplyActionBloom(nullptr);
    UpdateHeavyVolumeQuality(false);
    for(int32 SideIdx=0;SideIdx<2;++SideIdx)
    {
        if(SingleActorCast()&&SideIdx==1)continue;
        auto& U=Sides[SideIdx];
        if(!U.Actor.IsValid())continue;
        U.Actor->SetActorLocationAndRotation(U.Home,U.Facing);
        ApplyBridgeSway(SideIdx);
        bool bSpellOwnsPara=false;
        if(U.Hp<=0)Animate(U,TEXT("defeat"),Clock-U.ReactionAt,false);
        else if(IsSideParalyzed(SideIdx,&bSpellOwnsPara)&&!bSpellOwnsPara)PoseParalyzedBattleUnit(U);
        else Animate(U,TEXT("idle"),Clock,true);
    }
    if(Camera.IsValid())
    {
        if(bStaticCameraBattle)
        {
            IdleStageLocation=StageEnvelopeLocation=StageEnvelopePeakLocation=CameraBase.Location;StageEnvelopeReleaseStart=-1.;
            Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
            Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
            SyncCh25ParallaxCards();
        }
        else
        {
            FDragonCameraMove IdleMove;
            IdleMove.Friendly=Sides[0].Home+FVector(0,0,90);IdleMove.Enemy=Sides[1].Home+FVector(0,0,90);
            FDragonCameraBase StageBase=CameraBase;
            if(ComputeStageBase(StageBase,IdleMove,false))
            {
                IdleStageLocation=StageEnvelopeLocation=StageEnvelopePeakLocation=StageBase.Location;StageEnvelopeReleaseStart=-1.;
                Camera->SetActorLocationAndRotation(StageBase.Location,StageBase.Rotation);
                Camera->GetCineCameraComponent()->SetCurrentFocalLength(StageBase.Focal);
                SyncCh25ParallaxCards();
            }
        }
    }
    UpdateBodyPresentation();
    SyncBattleStatusVfx(Dt);
    if(Stage==2)RuleDelta=0;
    return true;
}
bool ABattleDirector::AdvanceItemLaser(float& RuleDelta,const TSharedPtr<FJsonObject>& State,double Dt)
{
    RuleDelta=0.f;
    auto Fail=[&](const FString& Why){Error=Why;GetGameInstance<UDragonGameInstance>()->FlowError=Why;return false;};
    if(!bItemLaserInitialized)
    {
        Acting=Sides[0].Slot==ItemLaserActorSlot?0:1;
        auto& U=Sides[Acting];auto& Target=Sides[1-Acting];
        if(!U.Art||!Target.Art)return Fail(TEXT("光束炮座戰鬥資源未就緒"));
        const auto Clips=U.Art->GetObjectField(TEXT("clips"));
        if(!Clips->HasField(TEXT("attack")))return Fail(TEXT("光束炮座缺少攻擊動畫"));
        ActionChoice=FDragonAttackChoice();
        ActionChoice.Id=TEXT("default");
        ActionChoice.Clip=TEXT("attack");
        ActionChoice.VfxKey=TEXT("default");
        ActionChoice.AudioKey=FString::Printf(TEXT("%03d"),U.Form);
        ActionChoice.Profile=U.Art;
        AttackStart=0.;U.Art->TryGetNumberField(TEXT("attack_start_seconds"),AttackStart);
        AttackRate=1.;U.Art->TryGetNumberField(TEXT("attack_rate"),AttackRate);
        Attack=Clips->GetObjectField(TEXT("attack"))->GetNumberField(TEXT("duration"));
        U.Art->TryGetNumberField(TEXT("attack_duration_seconds"),Attack);
        Contacts.Reset();
        const TArray<TSharedPtr<FJsonValue>>* HitsArr=nullptr;
        if(U.Art->TryGetArrayField(TEXT("hit_seconds"),HitsArr)&&HitsArr&&!HitsArr->IsEmpty())
            for(const auto& HV:*HitsArr)Contacts.Add(HV->AsNumber());
        if(Contacts.IsEmpty())Contacts.Add(FMath::Min(Attack*0.5,1.466667));
        Approach=0.;RecoveryHold=0.;RetreatDuration=0.;
        AttackPosition=AttackEndPosition=U.Home;
        bAttackSourceHit=bItemLaserPrimaryHit;
        AttackRootCurve.Empty();TargetRootCurve.Empty();AttackBodyClock.Empty();AttackTilt.Empty();RetreatTilt.Empty();

        if(auto* Player=ActiveActionVfx())
        {
            Player->SetAnchors(U.Home,U.Home,U.Home,U.Facing,bItemLaserPrimaryHit,1.0);
        }

        double ReactionDur=1.55;
        if(bItemLaserPrimaryHit&&ItemLaserHpAfter<=0.)
        {
            const TSharedPtr<FJsonObject>* DefClip=nullptr;
            if(Target.Art->GetObjectField(TEXT("clips"))->TryGetObjectField(TEXT("defeat"),DefClip)&&DefClip)
                ReactionDur=FMath::Min(2.4,(*DefClip)->GetNumberField(TEXT("duration")));
        }
        else
        {
            const TSharedPtr<FJsonObject>* RProfiles=nullptr,*RProf=nullptr;
            if(Target.Art->TryGetObjectField(TEXT("reaction_profiles"),RProfiles)&&
               (*RProfiles)->TryGetObjectField(bItemLaserPrimaryHit?TEXT("heavy_hurt"):TEXT("evade"),RProf))
                ReactionDur=(*RProf)->GetNumberField(TEXT("duration_seconds"));
        }
        ItemLaserTime=0.;
        ItemLaserEnd=FMath::Clamp(FMath::Max(Contacts[0]+ReactionDur+0.25,FMath::Min(Attack,Contacts[0]+2.25)),2.6,4.0);
        bItemLaserHitShown=false;

        CameraMove=FDragonCameraMove();
        CameraMove.Form=U.Form;
        CameraMove.Chapter=State?State->GetIntegerField(TEXT("chapter")):GetGameInstance<UDragonGameInstance>()->CurrentBattleChapterId();
        CameraMove.bBoss=FDragonBattleCameraPolicy::IsBossForm(U.Form);
        CameraMove.bEnemyActing=(Acting==1);
        CameraMove.Start=0.f;
        CameraMove.FirstHit=float(Contacts[0]);
        CameraMove.LastHit=float(Contacts.Last());
        CameraMove.End=float(FMath::Max(Contacts.Last()+0.5,ItemLaserEnd-0.16));
        FDragonBattleCameraPolicy::ResolvePhysicalTiming(true,0.,Contacts[0],Contacts[0],CameraMove.Release,CameraMove.bWindup);
        CameraMove.bTravel=true;
        CameraMove.Friendly=Sides[0].Home+FVector(0,0,90);
        CameraMove.Enemy=Sides[1].Home+FVector(0,0,90);
        StageEnvelopeLocation=StageEnvelopePeakLocation=IdleStageLocation;StageEnvelopeReleaseStart=-1.;
        CameraGroup=bStaticCameraBattle?EDragonCameraGroup::Still:GetGameInstance<UDragonGameInstance>()->BattleCamera().Select(CameraMove);

        FDragonSfxAction Audio;
        Audio.AudioKey=ActionChoice.AudioKey;
        Audio.Approach=0.;Audio.Attack=Attack;Audio.Hold=0.;Audio.Retreat=0.;Audio.Contacts=Contacts;
        FString AudioErr;
        GetGameInstance()->GetSubsystem<UDragonSfx>()->BeginAction(U.Form,Audio,Acting==1,bItemLaserPrimaryHit,AudioErr);

        // Protect 4K FPS during form-113's heavy battle VDB explosion (same as Spell 3 / heavy actions).
        UpdateHeavyVolumeQuality(true);
        bItemLaserInitialized=true;
    }

    auto& U=Sides[Acting];auto& Target=Sides[1-Acting];
    ItemLaserTime=FMath::Min(ItemLaserTime+Dt,ItemLaserEnd);
    ActionTime=ItemLaserTime;

    const double FadeIn=1.-FMath::Clamp(ItemLaserTime/0.128,0.,1.);
    const double FadeOut=FMath::Clamp((ItemLaserTime-(ItemLaserEnd-0.14))/0.14,0.,1.);
    Fade=FMath::Max(FadeIn,FadeOut);

    // Drive turret attack clip & full authored form-113 battle VFX + audio.
    U.Actor->SetActorLocationAndRotation(U.Home,U.Facing);
    Animate(U,TEXT("attack"),FMath::Min(AttackStart+ItemLaserTime*AttackRate,Attack),false,false);
    ApplyBridgeSway(Acting);
    Target.Actor->SetActorLocationAndRotation(Target.Home,Target.Facing);
    ApplyBridgeSway(1-Acting);

    auto* Sfx=GetGameInstance()->GetSubsystem<UDragonSfx>();
    Sfx->Update(TEXT("battle/action"),ItemLaserTime,bItemLaserPrimaryHit);
    if(auto* Vfx=ActiveActionVfx())
    {
        Vfx->Update(TEXT("attack"),ItemLaserTime,bItemLaserPrimaryHit);
    }

    if(!bItemLaserHitShown&&!Contacts.IsEmpty()&&ItemLaserTime>=Contacts[0])
    {
        bItemLaserHitShown=true;
        TriggerImpactSequencesOnce();
        Target.HpBefore=ItemLaserHpBefore;
        Target.Hp=ItemLaserHpAfter;
        Target.Damage=bItemLaserPrimaryHit?ItemLaserDisplayDamage:0;
        Target.HitAt=Clock;
        Sfx->PlayUI(bItemLaserPrimaryHit?TEXT("num_dmg"):TEXT("num_miss"));
        if(!bItemLaserPrimaryHit&&IsSideParalyzed(1-Acting))
        {
            BeginUnitReaction(Target,FString(),Clock);
        }
        else
        {
            const FString ReactClip=(bItemLaserPrimaryHit&&ItemLaserHpAfter<=0.)?TEXT("defeat"):(bItemLaserPrimaryHit?TEXT("heavy_hurt"):TEXT("evade"));
            if(BeginUnitReaction(Target,ReactClip,Clock))
            {
                Sfx->Reaction(1-Acting,Target.Form,Target.Reaction,0.,true,true);
            }
        }
    }
    UpdateReaction(1-Acting);

    if(Camera.IsValid())
    {
        if(bStaticCameraBattle)
        {
            ApplyActionBloom(ActiveActionVfx());
            Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
            Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
            SyncCh25ParallaxCards();
            if(auto* Vfx=ActiveActionVfx())Vfx->UpdateCameraProjection();
        }
        else
        {
            FDragonCameraBase StageBase=CameraBase;
            float StageRootMargin=.15f,StageBodyMarginX=.08f;
            const double LastHitSec=Contacts.IsEmpty()?Attack:Contacts.Last();
            if(ResolveActionStageBase(StageBase,ItemLaserTime,LastHitSec,double(CameraMove.End),true,&StageRootMargin,&StageBodyMarginX))
            {
                auto Pose=CameraPolicy.Evaluate(CameraGroup,CameraMove,StageBase,ItemLaserTime);
                const int32 LeftIdx=Sides[0].ScreenSide==0?0:1;
                const FVector LiveFriendly=Sides[LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
                const FVector LiveEnemy=Sides[1-LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
                FDragonBattleCameraPolicy::ClampDynamicPose(Pose,CameraGroup,CameraMove,ItemLaserTime,LiveFriendly,LiveEnemy,ActingFramingPoints,AllFramingPoints,CameraBase.SensorWidth,Camera->GetCineCameraComponent()->Filmback.SensorHeight,StageRootMargin,StageBodyMarginX);
                if(auto* Vfx=ActiveActionVfx()){Pose.Rotation+=Vfx->Shake();Pose.Location.Z+=Vfx->CameraBob();}
                ApplyActionBloom(ActiveActionVfx());
                Camera->SetActorLocationAndRotation(Pose.Location,Pose.Rotation);
                Camera->GetCineCameraComponent()->SetCurrentFocalLength(Pose.Focal);
                SyncCh25ParallaxCards();
                if(auto* Vfx=ActiveActionVfx())Vfx->UpdateCameraProjection();
            }
        }
    }

    if(ItemLaserTime>=ItemLaserEnd)
    {
        UpdateHeavyVolumeQuality(false);
    }
    return Error.IsEmpty();
}
bool ABattleDirector::AdvanceCast(float& RuleDelta,const TSharedPtr<FJsonObject>& State,double Dt)
{
    const int32 SpellId=GetGameInstance<UDragonGameInstance>()->CastReceipt().SpellId();
    // The accepted spell owns the visual reaction. This never selects or
    // commits a gameplay hit; support casts retain their separate poses.
    FString HitReaction=TEXT("heavy_hurt");
    FString ConfiguredHitReaction;
    if(!bSupportCast&&SpellDefinition->TryGetStringField(TEXT("target_reaction"),ConfiguredHitReaction)&&!ConfiguredHitReaction.IsEmpty())
        HitReaction=ConfiguredHitReaction;
    const TArray<TSharedPtr<FJsonValue>>* ImpactReactions=nullptr;
    SpellDefinition->TryGetArrayField(TEXT("impact_reactions"),ImpactReactions);
    bool HoldFinalKnockdown=false;SpellDefinition->TryGetBoolField(TEXT("hold_final_knockdown"),HoldFinalKnockdown);
    auto ReactionForImpact=[&](int32 Index)->FString
    {
        if(ImpactReactions&&ImpactReactions->IsValidIndex(Index))
        {
            const FString Name=(*ImpactReactions)[Index]->AsString();
            return Name==TEXT("knockdown")?TEXT("defeat"):Name;
        }
        if(!bSupportCast&&ConfiguredHitReaction.IsEmpty()&&CastVisualHits.Num()>1&&Index<CastVisualHits.Num()-1)
        {
            const int32 DefIdx=1-Acting;
            if(DefIdx>=0&&DefIdx<=1&&Sides[DefIdx].Art&&Sides[DefIdx].Art->GetObjectField(TEXT("clips"))->HasField(TEXT("hurt")))
                return TEXT("hurt");
        }
        return HitReaction==TEXT("knockdown")?TEXT("defeat"):HitReaction;
    };
    // Batch 208/209: Protect 4K FPS for ALL VDB-volume battle spells & character skills (SpellVfx, SkillVfx, ActionVfx).
    UpdateHeavyVolumeQuality(
        SpellId==0||SpellId==1||SpellId==2||SpellId==3||
        (SpellVfx&&SpellVfx->HasRegisteredVolumes())||
        (SkillVfx&&SkillVfx->HasRegisteredVolumes())||
        (ActionVfx.IsValidIndex(Acting)&&ActionVfx[Acting]&&ActionVfx[Acting]->HasRegisteredVolumes()));
    const auto B=State->GetObjectField(bFieldCast?TEXT("field_effect_presentation"):TEXT("battle_presentation"));
    const TArray<TSharedPtr<FJsonValue>>* FieldGroups=nullptr;
    const bool FieldCommitted=bFieldCast&&B->TryGetArrayField(TEXT("receipt_groups"),FieldGroups)&&!FieldGroups->IsEmpty();
    const int32 Stage=bFieldCast?(FieldCommitted?4:2):B->GetIntegerField(TEXT("transition_stage"));
    auto Fail=[&](const FString& Why){Error=Why;GetGameInstance<UDragonGameInstance>()->FlowError=Why;return false;};
    if(!bCastInitialized)
    {
        if(!DragonValidateSpellHolds(SpellDefinition))return Fail(TEXT("法術原生頓幀配置無效"));
        if(SpellDefinition->HasField(TEXT("impact_reactions"))&&!ImpactReactions)return Fail(TEXT("法術原生受擊段列表無效"));
        const auto A=State->GetObjectField(TEXT("source_action"));
        Acting=Sides[0].Slot==A->GetIntegerField(TEXT("actor"))?0:1;
        const TSharedPtr<FJsonObject>* Profiles=nullptr;const TSharedPtr<FJsonObject>* Profile=nullptr;
        if(!Sides[Acting].Art->TryGetObjectField(TEXT("cast_profiles"),Profiles)||
           !(*Profiles)->TryGetObjectField(FString::FromInt(A->GetIntegerField(TEXT("spell"))),Profile))
            return Fail(TEXT("此法術的 CC 動作與特效尚未綁定"));
        CastProfile=*Profile;CastClip=CastProfile->GetStringField(TEXT("clip"));
        if(CastProfile->HasField(TEXT("cast_vfx_clip"))&&!ActionVfx[Acting])
            return Fail(TEXT("人物施法附帶特效缺失"));
        CastHitAt=SpellDefinition->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("hit"))/SpellDefinition->GetNumberField(TEXT("fps"));
        CastLastHitAt=CastHitAt;
        double SecondHit=0;if(SpellDefinition->GetObjectField(TEXT("timeline"))->TryGetNumberField(TEXT("hit2"),SecondHit))
            CastLastHitAt=FMath::Max(CastHitAt,SecondHit/SpellDefinition->GetNumberField(TEXT("fps")));
        const TArray<TSharedPtr<FJsonValue>>* VisualHits=nullptr;
        if(SpellDefinition->GetObjectField(TEXT("timeline"))->TryGetArrayField(TEXT("visual_hits"),VisualHits))
        {
            for(const auto& H:*VisualHits)CastVisualHits.Add(H->AsNumber()/SpellDefinition->GetNumberField(TEXT("fps")));
            if(CastVisualHits.IsEmpty()||!Algo::IsSorted(CastVisualHits))return Fail(TEXT("技能視覺接觸時間軸無效"));
            CastHitAt=CastVisualHits[0];CastLastHitAt=CastVisualHits.Last();
        }
        else {CastVisualHits.Add(CastHitAt);if(CastLastHitAt>CastHitAt)CastVisualHits.Add(CastLastHitAt);}
        if(ImpactReactions)
        {
            if(bSupportCast||ImpactReactions->Num()!=CastVisualHits.Num())return Fail(TEXT("法術接觸與受擊段數不符"));
            for(int32 I=0;I<ImpactReactions->Num();++I)
            {
                FString Name;const auto& Value=(*ImpactReactions)[I];
                if(!Value->TryGetString(Name)||(Name!=TEXT("hurt")&&Name!=TEXT("heavy_hurt")&&
                   !(Name==TEXT("knockdown")&&HoldFinalKnockdown&&I==ImpactReactions->Num()-1))||
                   !Sides[1-Acting].Art->GetObjectField(TEXT("clips"))->HasField(Name==TEXT("knockdown")?TEXT("defeat"):Name))
                    return Fail(TEXT("法術缺少受術者自身對應受擊段"));
            }
        }
        CastDuration=CastProfile->GetNumberField(TEXT("body_end"));CastEnd=SpellDefinition->GetNumberField(TEXT("frames"))/SpellDefinition->GetNumberField(TEXT("fps"));
        if(SpellDefinition->HasField(TEXT("pose_holds")))CastEnd=FMath::Max(CastEnd,DragonSpellFilmSeconds(SpellDefinition,CastDuration));
        double CharacterEnd=0;
        if(CastProfile->TryGetNumberField(TEXT("cast_vfx_end"),CharacterEnd))CastEnd=FMath::Max(CastEnd,DragonSpellFilmSeconds(SpellDefinition,CharacterEnd));
        if(!SpellVfx&&!SkillVfx)return Fail(TEXT("施法動作缺少完整 VFX"));
        CameraMove=FDragonCameraMove();CameraMove.Form=Sides[Acting].Form;CameraMove.Chapter=State->GetIntegerField(TEXT("chapter"));
        CameraMove.Spell=A->GetIntegerField(TEXT("spell"));
        const int32 CasterCamp=Sides[Acting].Data->GetIntegerField(TEXT("camp"));
        int32 CasterRecord=-1;Sides[Acting].Data->TryGetNumberField(TEXT("roster_record"),CasterRecord);
        CameraMove.bBoss=CameraPolicy.IsChapterBoss(CameraMove.Chapter,CasterCamp,CasterRecord,Sides[Acting].Form);
        CameraMove.bEnemyActing=bSupportCast?(CasterCamp==2):(Sides[Acting].ScreenSide==1);
        const double SpellFps=SpellDefinition->GetNumberField(TEXT("fps"));
        double CastStartFrame=0;SpellDefinition->GetObjectField(TEXT("timeline"))->TryGetNumberField(TEXT("cast"),CastStartFrame);
        CameraMove.Start=CastStartFrame/SpellFps;
        CameraMove.Release=SpellDefinition->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("release"))/SpellFps;
        CameraMove.bWindup=(CameraMove.Release-CameraMove.Start)>=8.f/24.f;
        CameraMove.bTravel=!bSupportCast&&CameraMove.Spell!=11&&CameraMove.Spell!=12;
        CameraMove.FirstHit=CastHitAt;CameraMove.LastHit=CastLastHitAt;
        CameraMove.End=FMath::Max(float(CastLastHitAt)+16.f/24.f,float(CastEnd)-(CastEnd>=CastLastHitAt+24.f/24.f?5.f/24.f:0.f));
        const TArray<TSharedPtr<FJsonValue>>* Holds=nullptr;
        if(SpellDefinition->TryGetArrayField(TEXT("pose_holds"),Holds))
        {
            double Added=0;
            for(const auto& Value:*Holds)
            {
                const auto& H=Value->AsArray();
                const double Game=H[0]->AsNumber(),Length=H[1]->AsNumber();
                const double StartFrame=Game+Added;
                CameraMove.Pauses.Add(FVector2D(StartFrame/SpellFps,(StartFrame+Length)/SpellFps));
                Added+=Length;
            }
        }
        CameraMove.Friendly=Sides[0].Home+FVector(0,0,90);CameraMove.Enemy=Sides[1].Home+FVector(0,0,90);
        if(bSupportCast&&!SingleActorCast()&&Sides[0].ScreenSide==1)Swap(CameraMove.Friendly,CameraMove.Enemy);
        ++BattleActionCount;
        StageEnvelopeLocation=StageEnvelopePeakLocation=IdleStageLocation;StageEnvelopeReleaseStart=-1.;
        CameraGroup=(bSupportCast||bStaticCameraBattle)?EDragonCameraGroup::Still:GetGameInstance<UDragonGameInstance>()->BattleCamera().Select(CameraMove);
        if(CameraGroup!=EDragonCameraGroup::Still){bBattleDynamicCameraUsed=true;++BattleDynamicCameraCount;}
        // Self-healing folds recipient sounds onto the actor. GS25's native
        // clocks are spread across the scene and retain their accepted pan.
        if(!GetGameInstance()->GetSubsystem<UDragonSfx>()->BeginSpell(SpellId,Sides[Acting].ScreenSide==1,Error,bSelfCast&&!bCasterOnlyCast))return Fail(Error);
        bCastInitialized=true;
    }
    auto& U=Sides[Acting];auto& Target=Sides[1-Acting];
    // Source state may advance at a different clock; only the displayed HP is
    // delayed. Original MP, XP, RNG, each hit ordinal and death cleanup remain
    // owned by FFd2DosSpell and its original caller.
    for(const auto& V:State->GetArrayField(TEXT("units")))for(auto& Side:Sides)
        if(V->AsObject()->GetIntegerField(TEXT("slot"))==Side.Slot)Side.Data=V->AsObject();
    if(Stage>=4&&!bCastSourceFinished)
    {
        // Field receipts are immutable copies from the original commit. They
        // contain no battle-hit markers and must never run the combat VM.
        auto& CastResult=GetGameInstance<UDragonGameInstance>()->CastReceipt();
        FString SourceConsumer;
        const bool bSummonCast=!bFieldCast&&B->TryGetStringField(TEXT("source_consumer"),SourceConsumer)&&SourceConsumer==TEXT("original_summon");
        if(bSummonCast)
        {
            const auto& Groups=B->GetObjectField(TEXT("spell_presentation"))->GetObjectField(TEXT("summon_tail"))->GetArrayField(TEXT("receipt_groups"));
            if(!CastResult.CommitSourceGroups(Groups,Error))return Fail(Error);
        }
        else
        {
            if(bFieldCast&&(FieldGroups->Num()!=1||(*FieldGroups)[0]->AsObject()->GetIntegerField(TEXT("spell"))!=SpellId))
                return Fail(TEXT("本法術的原版場地回執分組不符"));
            const auto Spell=bFieldCast?(*FieldGroups)[0]->AsObject():B->GetObjectField(TEXT("spell_presentation"));
            const auto& Receipts=Spell->GetArrayField(TEXT("target_receipts"));
            if(!CastResult.CommitSource(Receipts,Error))return Fail(Error);
        }
        const auto* Receipt=CastResult.Find(bCasterOnlyCast?GetGameInstance<UDragonGameInstance>()->CastPrimarySlot():Target.Slot);
        if(!Receipt)return Fail(TEXT("特寫目標回執缺失"));
        CastHpAfter=bCasterOnlyCast?Target.Hp:Receipt->HpAfter;
        bCastHit=bCasterOnlyCast||!Receipt->bMiss;bCastSourceFinished=true;
        const TSharedPtr<FJsonObject>* Miss=nullptr;
        if(SpellDefinition->TryGetObjectField(TEXT("miss_variant"),Miss))
        {
            if(CastTime>SpellDefinition->GetNumberField(TEXT("outcome_gate_seconds"))+.00001)return Fail(TEXT("原版狀態回執晚於分支首聲"));
            if(!bCastHit)
            {
                CastHitAt=(*Miss)->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("reaction"))/24.;
                CastLastHitAt=CastHitAt;CastVisualHits={CastHitAt};CastEnd=(*Miss)->GetNumberField(TEXT("frames"))/24.;
                CameraMove.FirstHit=CastHitAt;CameraMove.LastHit=CastHitAt;
                CameraMove.Pauses.Reset();
            }
            if(!GetGameInstance()->GetSubsystem<UDragonSfx>()->SelectSpellOutcome(SpellId,bCastHit,Error))return Fail(Error);
        }
        if(!bSupportCast&&!SingleActorCast()&&bCastHit&&(CastHpAfter<=0||HoldFinalKnockdown))CastEnd=FMath::Max(CastEnd,DragonSpellFilmSeconds(SpellDefinition,DragonSpellPoseSeconds(SpellDefinition,CastLastHitAt)+Target.Art->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("defeat"))->GetNumberField(TEXT("duration"))));
        else if(!bSupportCast&&!SingleActorCast()&&(bCastHit||!Target.bInitialParalyzed))
        {
            const TSharedPtr<FJsonObject>* Profiles=nullptr,*Reaction=nullptr;
            if(Target.Art->TryGetObjectField(TEXT("reaction_profiles"),Profiles)&&
               (*Profiles)->TryGetObjectField(bCastHit?ReactionForImpact(CastVisualHits.Num()-1):TEXT("evade"),Reaction))
            {
                double Hold=0;if(bCastHit)SpellDefinition->TryGetNumberField(TEXT("reaction_extra_seconds"),Hold);
                CastEnd=FMath::Max(CastEnd,DragonSpellFilmSeconds(SpellDefinition,DragonSpellPoseSeconds(SpellDefinition,CastLastHitAt)+(*Reaction)->GetNumberField(TEXT("duration_seconds")))+Hold);
            }
        }
        CameraMove.End=FMath::Max(float(CastLastHitAt)+16.f/24.f,float(CastEnd)-(CastEnd>=CastLastHitAt+24.f/24.f?5.f/24.f:0.f));
    }
    if(Stage>=2)
    {
        // Large field rosters can take longer to commit. Hold the common intro
        // before hit/MISS diverge; original field processing keeps advancing.
        const double UncommittedLimit=SpellDefinition->HasField(TEXT("miss_variant"))?SpellDefinition->GetNumberField(TEXT("outcome_gate_seconds")):FMath::Max(0.,CastHitAt-.00001);
        double CastTimeScale=1.;
        if(SpellDefinition->TryGetNumberField(TEXT("battle_time_scale"),CastTimeScale))CastTimeScale=FMath::Clamp(CastTimeScale,.1,4.);
        const double NextCastTime=FMath::Min(CastTime+Dt*CastTimeScale,bCastSourceFinished?CastEnd:UncommittedLimit);
        if(SpellId==2&&SpellVfx)
        {
            const bool CanAdvance=SpellVfx->CanAdvanceSpell(NextCastTime,Dt);
            GetGameInstance()->GetSubsystem<UDragonSfx>()->SetPresentationPaused(TEXT("battle/"),!CanAdvance);
            if(!CanAdvance){Clock-=Dt;RuleDelta=0;return true;}
        }
        CastTime=NextCastTime;
#if !UE_BUILD_SHIPPING
        // Explicit isolated VFX inspection can hold presentation while the
        // renderer continues streaming. It never changes the original receipts.
        double InspectFrame=-1;
        if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&
           FParse::Value(FCommandLine::Get(),TEXT("DragonSpellInspectAt="),InspectFrame)&&InspectFrame>=0)
            CastTime=FMath::Min(CastTime,InspectFrame/SpellDefinition->GetNumberField(TEXT("fps")));
#endif
        while(bCastSourceFinished&&CastVisualContacts<CastVisualHits.Num()&&CastTime>=CastVisualHits[CastVisualContacts])
        {
            if(!bSupportCast)TriggerImpactSequencesOnce();
            if(!bCastShown){bCastShown=true;GetGameInstance<UDragonGameInstance>()->CastReceipt().MarkCloseupShown();}
            if(!bSupportCast&&!SingleActorCast())
            {
                if(!bCastHit&&IsSideParalyzed(1-Acting))BeginUnitReaction(Target,FString(),Clock);
                else BeginUnitReaction(Target,bCastHit?ReactionForImpact(CastVisualContacts):TEXT("evade"),Clock);
            }
            ++CastVisualContacts;
        }
        // Every authored impact is visual only. Display the original total
        // once at the final impact, without dividing or recomputing damage.
        if(bCastSourceFinished&&CastTime>=CastLastHitAt&&!bCastNumberShown)
        {
            bCastNumberShown=true;
            if(!bCasterOnlyCast)
            {
                Target.HpBefore=Target.Hp;Target.Hp=CastHpAfter;
                Target.Damage=bSupportCast?0:FMath::Max(0,FMath::RoundToInt(Target.HpBefore-Target.Hp));Target.HitAt=Clock;
                if(SpellDefinition->HasField(TEXT("hostile_status"))||SpellId==10||SpellId==11||SpellId==12)
                    if(const auto* Receipt=GetGameInstance<UDragonGameInstance>()->CastReceipt().Find(Target.Slot))
                        Target.Damage=Receipt->bMiss?0:Receipt->SourceReceipt->GetIntegerField(TEXT("display_amount"));
                if(bSupportCast&&(!SpellDefinition->HasField(TEXT("battle_number_display"))||SpellDefinition->GetStringField(TEXT("battle_number_display"))!=TEXT("none")))
                {
                    const auto* Receipt=GetGameInstance<UDragonGameInstance>()->CastReceipt().Find(Target.Slot);
                    Target.Healing=Receipt->SourceReceipt->GetIntegerField(TEXT("display_amount"));
                }
                if(Target.Damage>0)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("num_dmg"));
                if(!bSupportCast&&!SingleActorCast())
                {
                    if(Target.Hp<=0)BeginUnitReaction(Target,TEXT("defeat"),Clock);
                    else if(!bCastHit&&IsSideParalyzed(1-Acting))BeginUnitReaction(Target,FString(),Clock);
                    else
                    {
                        const FString FinalReact=bCastHit?ReactionForImpact(CastVisualHits.Num()-1):TEXT("evade");
                        if(Target.Reaction!=FinalReact)BeginUnitReaction(Target,FinalReact,Clock);
                    }
                }
                if(SingleActorCast()){U.HpBefore=Target.HpBefore;U.Hp=Target.Hp;U.HitAt=Target.HitAt;U.Healing=Target.Healing;}
            }
        }
        double PoseTime=DragonSpellPoseSeconds(SpellDefinition,CastTime);
        const TSharedPtr<FJsonObject>* BodyHover=nullptr;
        if(SpellDefinition->TryGetObjectField(TEXT("battle_body_hover"),BodyHover))
        {
            // Keep caster takeoff, landing, and idle at 1.0x real-time speed while
            // extending only the mid-air levitation window with a C1-smooth breathing hover.
            const double WallTime=CastTime/FMath::Max(CastTimeScale,0.01);
            const double H0=(*BodyHover)->GetNumberField(TEXT("hover_start"));
            const double H1=(*BodyHover)->GetNumberField(TEXT("hover_end"));
            const double HoldDur=FMath::Max(0.01,(*BodyHover)->GetNumberField(TEXT("hold_wall_seconds")));
            double Sway=0.58;(*BodyHover)->TryGetNumberField(TEXT("sway_amplitude"),Sway);
            if(WallTime<H0)PoseTime=WallTime;
            else if(WallTime<H0+HoldDur)
            {
                const double HoverU=FMath::Clamp((WallTime-H0)/HoldDur,0.,1.);
                const double HoverG=FMath::Clamp(HoverU+Sway*FMath::Sin(2.*PI*HoverU),0.,1.);
                PoseTime=H0+(H1-H0)*HoverG;
            }
            else PoseTime=H1+(WallTime-(H0+HoldDur));
        }
        U.Actor->SetActorLocation(U.Home+U.Facing.Quaternion().RotateVector(FDragonBattleMotion::Sample(CastRootCurve,PoseTime)));
        ApplyBridgeSway(Acting);
        if(!SingleActorCast()){Target.Actor->SetActorLocationAndRotation(Target.Home+(SpellVfx?SpellVfx->TargetPresentationOffset(CastTime,bCastHit):FVector::ZeroVector),Target.Facing);ApplyBridgeSway(1-Acting);}
        if(BodyVfx.IsValidIndex(Acting)&&BodyVfx[Acting])
        {
            TSet<FString> HiddenBodyLabels;
            const TSharedPtr<FJsonObject>* HideBody=nullptr;
            if(CastProfile->TryGetObjectField(TEXT("hide_body_vfx"),HideBody)&&PoseTime>=(*HideBody)->GetNumberField(TEXT("from_seconds")))
                for(const auto& L:(*HideBody)->GetArrayField(TEXT("labels")))HiddenBodyLabels.Add(L->AsString());
            BodyVfx[Acting]->SetHiddenElements(HiddenBodyLabels);
        }
        const auto& Keys=CastProfile->GetArrayField(TEXT("body_clock"));double BodyTime=0;
        for(int32 I=0;I<Keys.Num();++I)
        {
            const auto& K=Keys[I]->AsArray();BodyTime=K[1]->AsNumber();
            if(I+1<Keys.Num()&&PoseTime<=Keys[I+1]->AsArray()[0]->AsNumber())
            {
                const auto& N=Keys[I+1]->AsArray();BodyTime=FMath::Lerp(BodyTime,N[1]->AsNumber(),FMath::Clamp((PoseTime-K[0]->AsNumber())/(N[0]->AsNumber()-K[0]->AsNumber()),0.,1.));break;
            }
        }
        const bool BodyActive=PoseTime>=CastProfile->GetNumberField(TEXT("body_start"))&&PoseTime<CastDuration;
        double IdleTime=PoseTime,TailStart=0;
        if(PoseTime>=CastDuration&&CastProfile->TryGetNumberField(TEXT("tail_start"),TailStart))IdleTime=TailStart+PoseTime-CastDuration;
        Animate(U,BodyActive?CastClip:TEXT("idle"),BodyActive?BodyTime:IdleTime,!BodyActive);
        if(ActionVfx[Acting])
        {
            FString CharacterClip;
            if(CastProfile->TryGetStringField(TEXT("cast_vfx_clip"),CharacterClip)&&
               PoseTime>=CastProfile->GetNumberField(TEXT("body_start")))
            {
                // Character gestures and their attached VFX share one body
                // clock. Continue the authored effect tail after the pose
                // returns to idle; the shared spell alone owns hit receipts.
                const double BodyEnd=U.Art->GetObjectField(TEXT("clips"))->GetObjectField(CastClip)->GetNumberField(TEXT("duration"));
                const double EffectTime=BodyActive?BodyTime:BodyEnd+PoseTime-CastDuration;
                ActionVfx[Acting]->Update(CharacterClip,EffectTime,bCastHit);
            }
            else ActionVfx[Acting]->Stop();
        }
        // Refresh the recipient before placing body-relative spell effects.
        // CC's spell kit owns impact/miss audio; the recipient's evade is silent.
        if(!SingleActorCast())
        {
            FString Reaction;SpellDefinition->TryGetStringField(TEXT("target_reaction"),Reaction);
            if(SpellId==27&&bCastHit&&CastHpAfter>0&&CastTime>=CastHitAt)
            {
                const double HurtTime=FMath::Min(CastTime-CastHitAt,7/24.);
                auto* Mesh=Target.Actor->GetSkeletalMeshComponent();TArray<FTransform> IdlePose;
                TArray<TArray<FTransform>> PartIdlePoses;PartIdlePoses.SetNum(Target.CompanionParts.Num());
                if(HurtTime<6/24.)
                {
                    Animate(Target,TEXT("idle"),CastTime,true,false);IdlePose=Mesh->GetBoneSpaceTransforms();
                    for(int32 PartIdx=0;PartIdx<Target.CompanionParts.Num();++PartIdx)
                        if(Target.CompanionParts[PartIdx].Mesh.IsValid())PartIdlePoses[PartIdx]=Target.CompanionParts[PartIdx].Mesh->GetBoneSpaceTransforms();
                }
                auto* Hurt=Cast<UAnimSequence>(FSoftObjectPath(Target.Art->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("hurt"))->GetStringField(TEXT("asset"))).ResolveObject());
                if(!Hurt)return Fail(TEXT("麻痹缺少角色自身受擊段"));
                const double X=FMath::Clamp(HurtTime/(6/24.),0.,1.),Weight=X<.5?4*X*X*X:1-FMath::Pow(-2*X+2,3)/2;
                if(!Cast<UDragonBlendAnimInstance>(Mesh->GetAnimInstance()))Mesh->SetAnimInstanceClass(UDragonBlendAnimInstance::StaticClass());
                auto* Instance=Cast<UDragonBlendAnimInstance>(Mesh->GetAnimInstance());
                Instance->SampleWithPose(Hurt,HurtTime,IdlePose,Weight);Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
                for(int32 PartIdx=0;PartIdx<Target.CompanionParts.Num();++PartIdx)
                {
                    auto& Part=Target.CompanionParts[PartIdx];if(!Part.Mesh.IsValid()||!Part.Art)continue;
                    const TSharedPtr<FJsonObject>* PartClips=nullptr,*PartHurtObj=nullptr;
                    if(!Part.Art->TryGetObjectField(TEXT("clips"),PartClips)||!(*PartClips)->TryGetObjectField(TEXT("hurt"),PartHurtObj))continue;
                    if(auto* PartHurt=Cast<UAnimSequence>(FSoftObjectPath((*PartHurtObj)->GetStringField(TEXT("asset"))).ResolveObject()))
                    {
                        if(!Cast<UDragonBlendAnimInstance>(Part.Mesh->GetAnimInstance()))Part.Mesh->SetAnimInstanceClass(UDragonBlendAnimInstance::StaticClass());
                        if(auto* PartInst=Cast<UDragonBlendAnimInstance>(Part.Mesh->GetAnimInstance()))
                        {PartInst->SampleWithPose(PartHurt,HurtTime,PartIdlePoses[PartIdx],Weight);Part.Mesh->TickAnimation(0,false);Part.Mesh->RefreshBoneTransforms();Part.Clip=TEXT("hurt");}
                    }
                }
                Target.Clip=TEXT("hurt");Target.ClipSeconds=HurtTime;
            }
            else if(SpellId==21&&bCastHit&&SpellDefinition->HasField(TEXT("status_visual")))
            {
                const double Release=SpellDefinition->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("release_body"))/24.;
                Animate(Target,TEXT("idle"),FMath::Max(0.,CastTime-Release),true,false);
            }
            else if(bSupportCast&&bCastHit&&Reaction==TEXT("cast")&&CastTime>=CastHitAt&&CastTime<CastHitAt+3)
            {
                const auto* Clip=Target.Art->GetObjectField(TEXT("clips"))->Values.Find(TEXT("cast"));
                // CC's S50 demonstration uses its own great-sword power-up.
                // A unit without a cast clip keeps its own idle; never borrow
                // S50's skeleton or turn a support receipt into an attack.
                if(Clip)Animate(Target,TEXT("cast"),(CastTime-CastHitAt)/3*(*Clip)->AsObject()->GetNumberField(TEXT("duration")),false);
                else UpdateReaction(1-Acting,false);
            }
            else if(!bSupportCast&&CastVisualContacts>0&&SpellDefinition->HasField(TEXT("pose_holds")))
            {
                // Each native impact selects this recipient's own clip. The
                // pose holds apply to that clip/root/attached VFX, including
                // evade or defeat; film/audio and committed rules keep their clocks.
                const double OriginalReactionAt=Target.ReactionAt;
                const int32 Contact=FMath::Min(CastVisualContacts-1,CastVisualHits.Num()-1);
                const double Elapsed=FMath::Max(0.,PoseTime-DragonSpellPoseSeconds(SpellDefinition,CastVisualHits[Contact]));
                Target.ReactionAt=Clock-Elapsed;UpdateReaction(1-Acting,false);Target.ReactionAt=OriginalReactionAt;
            }
            else if(bCastHit&&CastHpAfter>0&&CastTime>=CastHitAt&&SpellDefinition->HasField(TEXT("reaction_clock")))
            {
                // Slow only this living recipient's own pose/root/VFX/SFX.
                // The original hit and all gameplay state are already final.
                const double OriginalReactionAt=Target.ReactionAt;
                Target.ReactionAt=Clock-DragonSpellReactionSeconds(SpellDefinition->GetArrayField(TEXT("reaction_clock")),CastTime);
                UpdateReaction(1-Acting,false);Target.ReactionAt=OriginalReactionAt;
            }
            else UpdateReaction(1-Acting,false,bCastHit&&HoldFinalKnockdown&&CastVisualContacts==CastVisualHits.Num()&&Target.Reaction==TEXT("defeat"));
        }
        if(SingleActorCast()){Target.Clip=U.Clip;Target.ClipSeconds=U.ClipSeconds;}
        if(SkillVfx)SkillVfx->Update(TEXT("skill"),CastTime,bCastHit);
        else
        {
            SpellVfx->SetCasterBodyTime(BodyTime);
            if(!SpellVfx->Update(CastTime,bCastHit,Error))return Fail(Error);
        }
        GetGameInstance()->GetSubsystem<UDragonSfx>()->Update(TEXT("battle/spell"),CastTime,bCastHit);
        bool AuthoredCam=false;SpellDefinition->TryGetBoolField(TEXT("authored_sequence_camera"),AuthoredCam);
        FDragonCameraPose Pose{CameraBase.Location,CameraBase.Rotation,CameraBase.Focal};
        // Batch 217: Authored summon sequence cameras (GS32-GS35 upward sky tilt) take precedence over
        // static-camera chapter locks (Ch28) so high-altitude summons (Seraph/Fairy) are never cropped off-screen.
        if(AuthoredCam&&SpellVfx&&SpellVfx->EvaluateAuthoredCamera(Pose.Location,Pose.Rotation,Pose.Focal))
        {
            Camera->SetActorLocationAndRotation(Pose.Location,Pose.Rotation);
            Camera->GetCineCameraComponent()->SetCurrentFocalLength(Pose.Focal);
            SyncCh25ParallaxCards();
        }
        else if(bStaticCameraBattle)
        {
            if(SkillVfx)ApplyActionBloom(SkillVfx);
            if(!SingleActorCast())
            {
                const int32 Left=Sides[0].ScreenSide==0?0:1;
                const FVector LiveLeft=Sides[Left].Actor->GetActorLocation()+FVector(0,0,90);
                const FVector LiveRight=Sides[1-Left].Actor->GetActorLocation()+FVector(0,0,90);
                if(FDragonBattleCameraPolicy::ScreenX(LiveLeft,Pose,CameraBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(LiveRight,Pose,CameraBase.SensorWidth))
                    return Fail(TEXT("施法鏡頭違反左右站位約束"));
            }
            Camera->SetActorLocationAndRotation(CameraBase.Location,CameraBase.Rotation);
            Camera->GetCineCameraComponent()->SetCurrentFocalLength(CameraBase.Focal);
            SyncCh25ParallaxCards();
        }
        else
        {
            FDragonCameraBase StageBase=CameraBase;
            float StageRootMargin=.15f,StageBodyMarginX=.08f;
            if(!ResolveActionStageBase(StageBase,CastTime,CastLastHitAt,double(CameraMove.End),!SingleActorCast(),&StageRootMargin,&StageBodyMarginX))
                return Fail(TEXT("施法完整姿態超出戰鬥取景範圍"));
            Pose=bSupportCast?FDragonCameraPose{StageBase.Location,StageBase.Rotation,StageBase.Focal}:CameraPolicy.Evaluate(CameraGroup,CameraMove,StageBase,CastTime);
            if(SpellVfx)Pose.Focal*=SpellVfx->CameraFocalScale();
            if(!bSupportCast&&!SingleActorCast())
            {
                const int32 LeftIdx=Sides[0].ScreenSide==0?0:1;
                const FVector LiveFriendly=Sides[LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
                const FVector LiveEnemy=Sides[1-LeftIdx].Actor->GetActorLocation()+FVector(0,0,90);
                if(!FDragonBattleCameraPolicy::ClampDynamicPose(Pose,CameraGroup,CameraMove,CastTime,LiveFriendly,LiveEnemy,ActingFramingPoints,AllFramingPoints,CameraBase.SensorWidth,Camera->GetCineCameraComponent()->Filmback.SensorHeight,StageRootMargin,StageBodyMarginX))
                    return Fail(TEXT("施法完整姿態超出戰鬥取景範圍"));
            }
            if(SpellVfx)
            {
                Pose.Rotation+=SpellVfx->Shake();
                Pose.Location.Z+=SpellVfx->CameraBob();
            }
            if(SkillVfx)
            {
                Pose.Rotation+=SkillVfx->Shake();
                Pose.Location.Z+=SkillVfx->CameraBob();
                ApplyActionBloom(SkillVfx);
            }
            if(ActionVfx[Acting])
            {
                Pose.Rotation+=ActionVfx[Acting]->Shake();
                Pose.Location.Z+=ActionVfx[Acting]->CameraBob();
            }
            bool ReactionOnly=false;Target.Art->TryGetBoolField(TEXT("reaction_only"),ReactionOnly);
            if(ReactionOnly&&ActionVfx[1-Acting])Pose.Rotation+=ActionVfx[1-Acting]->Shake();
            if(!SingleActorCast())
            {
                const int32 Left=Sides[0].ScreenSide==0?0:1;
                const FVector LiveLeft=Sides[Left].Actor->GetActorLocation()+FVector(0,0,90);
                const FVector LiveRight=Sides[1-Left].Actor->GetActorLocation()+FVector(0,0,90);
                if(FDragonBattleCameraPolicy::ScreenX(LiveLeft,Pose,CameraBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(LiveRight,Pose,CameraBase.SensorWidth))
                    return Fail(TEXT("施法鏡頭違反左右站位約束"));
            }
            Camera->SetActorLocationAndRotation(Pose.Location,Pose.Rotation);Camera->GetCineCameraComponent()->SetCurrentFocalLength(Pose.Focal);
            SyncCh25ParallaxCards();
        }
        if(SkillVfx)SkillVfx->UpdateCameraProjection();
        if(SpellVfx&&!SpellVfx->UpdateCameraProjection(Error))return Fail(Error);
    }
    else
    {
        U.Actor->SetActorLocationAndRotation(U.Home,U.Facing);
        ApplyBridgeSway(Acting);
        if(!SingleActorCast())
        {
            Target.Actor->SetActorLocationAndRotation(Target.Home,Target.Facing);
            ApplyBridgeSway(1-Acting);
        }
    }
    if(bFieldCast)
    {
        Fade=1-FMath::Clamp(CastTime/.128,0.,1.);
        // Hold after the one original commit while the accepted effect ends.
        // Return false prevents any source pump, including zero-delta tasks.
        return !bCastSourceFinished||CastTime>=CastEnd;
    }
    Fade=Stage==1?1-FMath::Clamp(B->GetNumberField(TEXT("transition_elapsed"))/.128,0.,1.):
        Stage>=4&&CastTime>=CastEnd?FMath::Clamp(B->GetNumberField(TEXT("transition_elapsed"))/.128,0.,1.):0;
    if(Stage==2)RuleDelta=1.f; // run the original VM, including all original RNG calls
    else if(Stage>=4&&CastTime<CastEnd)RuleDelta=0; // defer original return/death cleanup
    return true;
}
TSharedRef<FJsonObject> ABattleDirector::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("ready"),bReady);O->SetStringField(TEXT("error"),Error);
    O->SetNumberField(TEXT("clock"),Clock);O->SetNumberField(TEXT("action_time"),ActionTime);O->SetNumberField(TEXT("action_duration"),ActionClock.Duration());
    O->SetBoolField(TEXT("heavy_volume_4k_override"),OriginalVolumeDownsample>=0);
    O->SetNumberField(TEXT("impact_sequences_count"),ImpactPlayers.Num());
    O->SetBoolField(TEXT("impact_sequences_triggered"),bImpactSequencesTriggered);
    O->SetBoolField(TEXT("bridge_sway_active"),bBridgeSwayActive);
    O->SetNumberField(TEXT("ch25_parallax_cards_count"),Ch25ParallaxCards.Num());
    O->SetNumberField(TEXT("ch30_void_feathers_found"),Ch30VoidFeathersFound);
    O->SetBoolField(TEXT("ch30_void_feathers_visible"),bCh30VoidFeathersVisible);
    O->SetStringField(TEXT("bridge_sway_delta_0"),LastBridgeSwayDelta[0].ToString());
    O->SetStringField(TEXT("bridge_sway_delta_1"),LastBridgeSwayDelta[1].ToString());
    O->SetNumberField(TEXT("serial"),double(Serial));O->SetNumberField(TEXT("acting_side"),Acting);O->SetStringField(TEXT("camera_group"),FDragonBattleCameraPolicy::Name(CameraGroup));
    O->SetNumberField(TEXT("battle_action_count"),BattleActionCount);O->SetNumberField(TEXT("battle_dynamic_camera_count"),BattleDynamicCameraCount);
    O->SetBoolField(TEXT("battle_dynamic_camera_used"),bBattleDynamicCameraUsed);O->SetBoolField(TEXT("static_camera_battle"),bStaticCameraBattle);O->SetStringField(TEXT("stage_envelope_location"),StageEnvelopeLocation.ToString());
    O->SetBoolField(TEXT("camera_b_boss"),CameraMove.bBoss);O->SetBoolField(TEXT("camera_b_windup"),CameraMove.bWindup);O->SetBoolField(TEXT("camera_b_travel"),CameraMove.bTravel);
    O->SetNumberField(TEXT("camera_start"),CameraMove.Start);O->SetNumberField(TEXT("camera_release"),CameraMove.Release);O->SetNumberField(TEXT("camera_end"),CameraMove.End);
    O->SetNumberField(TEXT("camera_pauses"),CameraMove.Pauses.Num());
    O->SetNumberField(TEXT("camera_tau"),FDragonBattleCameraPolicy::CameraTime(bCast?CastTime:ActionTime,CameraMove.Pauses));
    if(Camera.IsValid())
    {
        const auto* Cine=Camera->GetCineCameraComponent();
        O->SetStringField(TEXT("camera_location"),Camera->GetActorLocation().ToString());
        O->SetStringField(TEXT("camera_rotation"),Camera->GetActorRotation().ToString());
        O->SetNumberField(TEXT("camera_focal"),Cine->CurrentFocalLength);
        O->SetNumberField(TEXT("camera_k"),CameraBase.Focal>0?Cine->CurrentFocalLength/CameraBase.Focal:1.);
    }
    O->SetStringField(TEXT("attack_variant"),ActionChoice.Id);O->SetStringField(TEXT("attack_clip"),ActionChoice.Clip);
    O->SetStringField(TEXT("attack_audio_key"),ActionChoice.AudioKey);O->SetStringField(TEXT("attack_vfx_key"),ActionChoice.VfxKey);
    O->SetNumberField(TEXT("approach_seconds"),Approach);O->SetNumberField(TEXT("attack_seconds"),Attack);
    O->SetNumberField(TEXT("approach_distance_cm"),ApproachMotion.Distance);
    O->SetNumberField(TEXT("approach_body_seconds"),ApproachMotion.BodyTime(ActionTime));
    O->SetNumberField(TEXT("approach_progress"),ApproachMotion.Progress(ActionTime));
    O->SetBoolField(TEXT("approach_stance_clock"),!ApproachMotion.StanceDistance.IsEmpty());
    O->SetBoolField(TEXT("approach_elapsed_body_clock"),ApproachMotion.bElapsedBodyClock);
    double Arrival=0;O->SetNumberField(TEXT("approach_arrival_seconds"),ApproachMotion.ArrivalTime(ActionTime,Arrival)?Arrival:-1);
    if(auto* Vfx=ActiveActionVfx())O->SetObjectField(TEXT("active_attack_vfx"),Vfx->Diagnostics());
    O->SetNumberField(TEXT("attack_variant_draws"),double(GetGameInstance<UDragonGameInstance>()->AttackVariants().DrawCount()));
    O->SetBoolField(TEXT("cast"),bCast);O->SetNumberField(TEXT("cast_time"),CastTime);
    O->SetBoolField(TEXT("item_laser_battle"),bItemLaserBattle);
    O->SetNumberField(TEXT("item_laser_time"),ItemLaserTime);
    O->SetNumberField(TEXT("item_laser_end"),ItemLaserEnd);
    O->SetBoolField(TEXT("item_laser_finished"),ItemLaserPlaybackFinished());
    O->SetBoolField(TEXT("field_cast"),bFieldCast);O->SetBoolField(TEXT("support_cast"),bSupportCast);O->SetBoolField(TEXT("self_cast"),bSelfCast);
    O->SetBoolField(TEXT("caster_only_cast"),bCasterOnlyCast);O->SetBoolField(TEXT("single_actor_cast"),SingleActorCast());
    O->SetNumberField(TEXT("camp_divider_x"),SupportDividerX);
    O->SetBoolField(TEXT("cast_playback_finished"),FieldCastPlaybackFinished());
    O->SetBoolField(TEXT("cast_source_finished"),bCastSourceFinished);O->SetBoolField(TEXT("cast_shown"),bCastShown);
    O->SetBoolField(TEXT("cast_number_shown"),bCastNumberShown);O->SetNumberField(TEXT("cast_final_impact"),CastLastHitAt);
    if(SpellVfx)O->SetObjectField(TEXT("spell_vfx"),SpellVfx->Diagnostics());
    if(SkillVfx)O->SetObjectField(TEXT("skill_vfx"),SkillVfx->Diagnostics());
    if(StatusVfx)O->SetObjectField(TEXT("status_vfx"),StatusVfx->Diagnostics());
    if(bCast&&CastProfile&&CastProfile->HasField(TEXT("cast_vfx_clip"))&&ActionVfx.IsValidIndex(Acting)&&ActionVfx[Acting])
        O->SetObjectField(TEXT("character_cast_vfx"),ActionVfx[Acting]->Diagnostics());
    O->SetNumberField(TEXT("cast_visual_contacts"),CastVisualContacts);
    O->SetBoolField(TEXT("streamed_sublevel"),bStreamedBattleSublevel);
    auto* GI=GetGameInstance<UDragonGameInstance>();
    auto* UI=GI?GI->GetSubsystem<UDragonUiResources>():nullptr;
    TArray<TSharedPtr<FJsonValue>> Units;for(int32 SideIdx=0;SideIdx<2;++SideIdx)
    {
        const auto& U=Sides[SideIdx];
        auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("slot"),U.Slot);V->SetNumberField(TEXT("form"),U.Form);V->SetStringField(TEXT("clip"),U.Clip);
        V->SetNumberField(TEXT("camp"),U.Data?U.Data->GetIntegerField(TEXT("camp")):-1);
        V->SetNumberField(TEXT("screen_side"),U.ScreenSide);
        FString HudName,HudJob;ResolveHudLabels(UI,U.Data,HudName,HudJob);
        V->SetStringField(TEXT("hud_name"),HudName);V->SetStringField(TEXT("hud_job"),HudJob);
        V->SetBoolField(TEXT("paralyzed"),IsSideParalyzed(SideIdx));
        V->SetBoolField(TEXT("forbid"),IsSideForbid(SideIdx));
        V->SetNumberField(TEXT("hud_x_1920"),U.ScreenSide==1?1360:40);
        V->SetNumberField(TEXT("hud_y_1080"),U.ScreenSide==1?40:890);
        V->SetNumberField(TEXT("display_hp"),U.Hp);V->SetStringField(TEXT("actor_instance"),GetPathNameSafe(U.Actor.Get()));
        V->SetStringField(TEXT("reaction"),U.Reaction);V->SetNumberField(TEXT("reaction_seconds"),Clock-U.ReactionAt);
        V->SetStringField(TEXT("home"),U.Home.ToString());
        V->SetNumberField(TEXT("damage"),U.Damage);V->SetNumberField(TEXT("damage_seconds"),Clock-U.HitAt);
        V->SetNumberField(TEXT("healing"),U.Healing);
        if(U.Actor.IsValid())
        {
            V->SetNumberField(TEXT("actor_scale"),U.Actor->GetActorScale3D().X);
            V->SetStringField(TEXT("location"),U.Actor->GetActorLocation().ToString());V->SetStringField(TEXT("rotation"),U.Actor->GetActorRotation().ToString());
            if(Camera.IsValid())
            {
                const FDragonCameraPose Pose{Camera->GetActorLocation(),Camera->GetActorRotation(),Camera->GetCineCameraComponent()->CurrentFocalLength};
                V->SetNumberField(TEXT("screen_x"),FDragonBattleCameraPolicy::ScreenX(U.Actor->GetActorLocation()+FVector(0,0,90),Pose,CameraBase.SensorWidth));
            }
            auto* Mesh=U.Actor->GetSkeletalMeshComponent();V->SetStringField(TEXT("mesh"),GetPathNameSafe(Mesh->GetSkeletalMeshAsset()));
            V->SetStringField(TEXT("overlay_material"),GetPathNameSafe(Mesh->GetOverlayMaterial()));
            V->SetStringField(TEXT("mesh_relative_location"),Mesh->GetRelativeLocation().ToString());
            const FVector HeadPoint=DragonBattleBodyPoint(U.Actor.Get(),U.Art,TEXT("head"),170);
            V->SetNumberField(TEXT("support_head_height_cm"),HeadPoint.Z-U.Actor->GetActorLocation().Z);
            if(bSupportCast&&Camera.IsValid())
            {
                const auto* Cine=Camera->GetCineCameraComponent();
                const FDragonCameraPose Pose{Camera->GetActorLocation(),Camera->GetActorRotation(),Cine->CurrentFocalLength};
                V->SetNumberField(TEXT("healing_number_screen_y"),FDragonBattleCameraPolicy::ScreenY(HeadPoint+FVector(0,0,20),Pose,Cine->Filmback.SensorHeight));
            }
            if(Mesh->DoesSocketExist(TEXT("s_fire01")))V->SetStringField(TEXT("mouth_location"),Mesh->GetSocketLocation(TEXT("s_fire01")).ToString());
            if(Mesh->DoesSocketExist(TEXT("hand_r")))V->SetStringField(TEXT("hand_r_location"),Mesh->GetSocketLocation(TEXT("hand_r")).ToString());
            V->SetNumberField(TEXT("body_seconds"),U.ClipSeconds);TArray<TSharedPtr<FJsonValue>> Materials;
            for(int32 I=0;I<Mesh->GetNumMaterials();++I)Materials.Add(MakeShared<FJsonValueString>(GetPathNameSafe(Mesh->GetMaterial(I))));
            V->SetArrayField(TEXT("materials"),Materials);
        }
        Units.Add(MakeShared<FJsonValueObject>(V));
    }
    O->SetArrayField(TEXT("sides"),Units);
    for(const auto* Points:{&BodyFramingPoints,&EffectFramingPoints,&CompanionFramingPoints})if(!Points->IsEmpty()&&Camera.IsValid())
    {
        const auto* Cine=Camera->GetCineCameraComponent();
        O->SetNumberField(TEXT("camera_bloom_intensity"),Cine->PostProcessSettings.BloomIntensity);O->SetBoolField(TEXT("camera_bloom_owned"),bActionBloomSaved);
        const FDragonCameraPose Pose{Camera->GetActorLocation(),Camera->GetActorRotation(),Cine->CurrentFocalLength};
        double MinX=DBL_MAX,MinY=DBL_MAX,MaxX=-DBL_MAX,MaxY=-DBL_MAX;
        for(const FVector& Point:*Points)
        {
            const double X=FDragonBattleCameraPolicy::ScreenX(Point,Pose,CameraBase.SensorWidth),Y=FDragonBattleCameraPolicy::ScreenY(Point,Pose,Cine->Filmback.SensorHeight);
            MinX=FMath::Min(MinX,X);MaxX=FMath::Max(MaxX,X);MinY=FMath::Min(MinY,Y);MaxY=FMath::Max(MaxY,Y);
        }
        auto F=MakeShared<FJsonObject>();F->SetNumberField(TEXT("points"),Points->Num());
        F->SetNumberField(TEXT("min_x"),MinX);F->SetNumberField(TEXT("max_x"),MaxX);F->SetNumberField(TEXT("min_y"),MinY);F->SetNumberField(TEXT("max_y"),MaxY);
        O->SetObjectField(Points==&BodyFramingPoints?TEXT("body_framing"):Points==&EffectFramingPoints?TEXT("effect_framing"):TEXT("companion_framing"),F);
    }
    TArray<TSharedPtr<FJsonValue>> Effects;for(auto Vfx:ActionVfx)if(Vfx)Effects.Add(MakeShared<FJsonValueObject>(Vfx->Diagnostics()));
    for(auto Vfx:VariantVfx)if(Vfx)Effects.Add(MakeShared<FJsonValueObject>(Vfx->Diagnostics()));
    O->SetArrayField(TEXT("vfx"),Effects);
    TArray<TSharedPtr<FJsonValue>> Body;for(auto Vfx:BodyVfx)if(Vfx)Body.Add(MakeShared<FJsonValueObject>(Vfx->Diagnostics()));
    O->SetArrayField(TEXT("body_vfx"),Body);return O;
}
