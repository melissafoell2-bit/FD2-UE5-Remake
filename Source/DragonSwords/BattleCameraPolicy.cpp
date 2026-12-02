#include "BattleCameraPolicy.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace {
float Smooth(float X,bool Cubic=false){X=FMath::Clamp(X,0.f,1.f);return Cubic?X*X*(3-2*X):X*X*X*(X*(X*6-15)+10);}
float Path(float T,std::initializer_list<FVector2D> Points,bool Cubic=false)
{
    auto A=Points.begin(); if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Points.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(double)Smooth((T-A->X)/FMath::Max(.00001,B->X-A->X),Cubic));
    return (Points.end()-1)->Y;
}
FString ChapterName(int32 N)
{
    static const TCHAR* Digits[]={TEXT(""),TEXT("一"),TEXT("二"),TEXT("三"),TEXT("四"),TEXT("五"),TEXT("六"),TEXT("七"),TEXT("八"),TEXT("九")};
    FString Name=N<10?FString(Digits[N]):N==10?TEXT("十"):N<20?FString(TEXT("十"))+Digits[N%10]:FString(Digits[N/10])+TEXT("十")+Digits[N%10];
    return TEXT("第")+Name+TEXT("章");
}
}
const TCHAR* FDragonBattleCameraPolicy::Name(EDragonCameraGroup G)
{static const TCHAR* Names[]={TEXT("0"),TEXT("A"),TEXT("B"),TEXT("C"),TEXT("E")};return Names[(int32)G];}
bool FDragonBattleCameraPolicy::IsBossForm(int32 Form)
{
    return Form==104 || Form==105 || Form==110 || (Form>=116 && Form<=127);
}
bool FDragonBattleCameraPolicy::Load(const FString& Root,FString& Error)
{
    auto Read=[&](const TCHAR* File,TSharedPtr<FJsonObject>& Out){FString Text;return FFileHelper::LoadFileToString(Text,*(Root/File))&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out);};
    if(!Read(TEXT("camera_rules_v1.json"),Rules)||!Read(TEXT("chapter_caps.json"),Caps)){Error=TEXT("运镜配置缺失");return false;}
    Read(TEXT("boss-instances.json"),Bosses);
    return true;
}
bool FDragonBattleCameraPolicy::IsChapterBoss(int32 Chapter,int32 Camp,int32 RosterRecord,int32 Form) const
{
    if(IsBossForm(Form))return true;
    if(Camp!=2 || !Bosses || Chapter<1)return false;
    const TSharedPtr<FJsonObject>* ChaptersObj=nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Declared=nullptr;
    if(!Bosses->TryGetObjectField(TEXT("chapters"),ChaptersObj)||!(*ChaptersObj)->TryGetArrayField(FString::FromInt(Chapter),Declared))return false;
    for(const auto& V:*Declared)
    {
        const auto B=V->AsObject();
        if(B&&B->GetIntegerField(TEXT("record"))==RosterRecord&&B->GetIntegerField(TEXT("form"))==Form)return true;
    }
    return false;
}
bool FDragonBattleCameraPolicy::IsStaticCameraChapter(int32 Chapter) const
{
    if(Chapter==28)return true;
    if(!Rules)return false;
    const TSharedPtr<FJsonObject>* RulesObj=nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Disabled=nullptr;
    if(Rules->TryGetObjectField(TEXT("rules"),RulesObj)&&(*RulesObj)->TryGetArrayField(TEXT("disabled_chapters"),Disabled))
    {
        for(const auto& V:*Disabled)if(V.IsValid()&&FMath::RoundToInt(V->AsNumber())==Chapter)return true;
    }
    return false;
}
float FDragonBattleCameraPolicy::CameraTime(float Time,const TArray<FVector2D>& Pauses)
{
    if(Pauses.IsEmpty())return Time;
    double Freeze=0;
    for(const FVector2D& H:Pauses)
    {
        if(H.Y<=H.X)continue;
        if(Time>=H.Y)Freeze+=H.Y-H.X;
        else if(Time>H.X)Freeze+=Time-H.X;
    }
    return float(Time-Freeze);
}
TArray<float> FDragonBattleCameraPolicy::Weights(const FDragonCameraMove& M) const
{
    TArray<float> W={100,0,0,0,0};
    if(!Rules || M.bMap || IsStaticCameraChapter(M.Chapter))return W;
    // Authored summon sequences already own their camera, so never stack another layer.
    if(M.Spell>=32 && M.Spell<=35)return W;
    bool Eligible=false;
    if(M.Spell>=0)
    {
        for(const auto& V:Rules->GetObjectField(TEXT("annotations"))->GetArrayField(TEXT("big_spells")))
            Eligible|=FCString::Atoi(*V->AsString())==M.Spell;
        Eligible|=M.Spell==24 || M.Spell==28 || M.Spell==29 || M.Spell==30;
    }
    else
    {
        const auto Forms=Rules->GetObjectField(TEXT("annotations"))->GetObjectField(TEXT("big_normal_attack_forms"));
        for(const auto& Pair:Forms->Values)for(const auto& V:Pair.Value->AsArray())Eligible|=FCString::Atoi(*V->AsString())==M.Form;
        Eligible|=IsBossForm(M.Form) || M.bBoss;
    }
    if(!Eligible)return W;
    const bool bBossTier=M.bBoss || IsBossForm(M.Form);
    const auto Tier=Rules->GetObjectField(TEXT("tiers"))->GetObjectField(bBossTier?TEXT("boss"):TEXT("big"));
    for(int32 I=0;I<5;++I)W[I]=Tier->GetNumberField(Name((EDragonCameraGroup)I));
    if(!M.bWindup){W[0]+=W[3];W[3]=0;}
    if(!M.bTravel){W[0]+=W[4];W[4]=0;}
    // Still may repeat: the policy explicitly makes ordinary actions always still.
    if(Previous!=EDragonCameraGroup::Still)
    {
        W[0]+=Rules->GetObjectField(TEXT("rules"))->GetNumberField(TEXT("after_camera_bonus_0"));
        if(Rules->GetObjectField(TEXT("rules"))->GetBoolField(TEXT("no_repeat_same_group")))W[(int32)Previous]=0;
    }
    return W;
}
EDragonCameraGroup FDragonBattleCameraPolicy::Select(const FDragonCameraMove& M)
{
    auto W=Weights(M);float Sum=0;for(float X:W)Sum+=X;
    float Pick=Random.FRand()*Sum;
    Previous=EDragonCameraGroup::Still;
    for(int32 I=0;I<W.Num();++I){Pick-=W[I];if(Pick<0){Previous=(EDragonCameraGroup)I;break;}}
    return Previous;
}
float FDragonBattleCameraPolicy::Cap(int32 Chapter,const FString& Key) const
{
    if(!Caps || Chapter<1 || Chapter>30)return 0;
    const TSharedPtr<FJsonObject>* Row=nullptr;
    if(!Caps->TryGetObjectField(ChapterName(Chapter),Row))return 0;
    double V=0;(*Row)->GetObjectField(TEXT("scale"))->TryGetNumberField(Key,V);return V;
}
float FDragonBattleCameraPolicy::ScreenX(const FVector& P,const FDragonCameraPose& C,float Width)
{
    const FRotationMatrix Basis(C.Rotation); const FVector D=P-C.Location;
    const double Depth=FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::X));
    return Depth>0?.5+FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::Y))/Depth*C.Focal/Width:-1;
}
bool FDragonBattleCameraPolicy::KeepCombatantsInFrame(FDragonCameraPose& Pose,const FDragonCameraMove& Move,float Width,float Margin)
{
    if(Move.bMap)return true;
    const FRotationMatrix Basis(Pose.Rotation);
    const FRotationMatrix Horizontal(FRotator(0,Pose.Rotation.Yaw,0));
    const FVector Rail=Horizontal.GetUnitAxis(EAxis::Y),Forward=Horizontal.GetUnitAxis(EAxis::X);
    const double Right=FVector::DotProduct(Rail,Basis.GetUnitAxis(EAxis::Y));
    const double ForwardDepth=FVector::DotProduct(Forward,Basis.GetUnitAxis(EAxis::X));
    const double ForwardRight=FVector::DotProduct(Forward,Basis.GetUnitAxis(EAxis::Y));
    if(Width<=0 || Pose.Focal<=0 || Right<=.0001 || ForwardDepth<=.0001 || Margin<0 || Margin>=.5)return false;
    double Lower=-DBL_MAX,Upper=DBL_MAX;
    for(const FVector& Point:{Move.Friendly,Move.Enemy})
    {
        const FVector D=Point-Pose.Location;
        const double Depth=FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::X));
        if(Depth<=0)return false;
        const double U=ScreenX(Point,Pose,Width),Scale=Depth*Width/(Pose.Focal*Right);
        Lower=FMath::Max(Lower,(U-(1-Margin))*Scale);
        Upper=FMath::Min(Upper,(U-Margin)*Scale);
    }
    // The accepted Saka retreat overshoots home before settling. At that
    // instant the complete span cannot fit by trucking alone. Solve the
    // minimum horizontal dolly analytically; shrinking the margin or snapping
    // to the base camera would crop a body. Focal, angles and height stay fixed.
    const double HalfSlope=(.5-Margin)*Width/Pose.Focal;
    const double Back=Lower>Upper?(Lower-Upper)*Right/(2*HalfSlope*ForwardDepth)+.001:0.;
    Lower+=Back*(ForwardRight-HalfSlope*ForwardDepth)/Right;
    Upper+=Back*(ForwardRight+HalfSlope*ForwardDepth)/Right;
    Pose.Location+=Rail*FMath::Clamp(0.,Lower,Upper)-Forward*Back;
    return true;
}
float FDragonBattleCameraPolicy::ScreenY(const FVector& P,const FDragonCameraPose& C,float Height)
{
    const FRotationMatrix Basis(C.Rotation);const FVector D=P-C.Location;
    const double Depth=FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::X));
    return Depth>0?.5-FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::Z))/Depth*C.Focal/Height:-1;
}
bool FDragonBattleCameraPolicy::KeepPoseInFrame(FDragonCameraPose& Pose,const FDragonCameraMove& Move,const TArray<FVector>& Points,float Width,float Height,float Margin,float TopMargin,float BottomMargin,float RootMargin)
{
    if(Move.bMap||Points.IsEmpty())return true;
    if(Width<=0||Height<=0||Pose.Focal<=0||Margin<0||Margin>=.5)return false;
    TopMargin=TopMargin<0?Margin:TopMargin;BottomMargin=BottomMargin<0?Margin:BottomMargin;
    if(TopMargin<0||BottomMargin<0||TopMargin>=.5||BottomMargin>=.5||RootMargin<0||RootMargin>=.5)return false;
    const FRotationMatrix Basis(Pose.Rotation),Horizontal(FRotator(0,Pose.Rotation.Yaw,0));
    const FVector BackAxis=Horizontal.GetUnitAxis(EAxis::X);
    const double DepthGain=FVector::DotProduct(BackAxis,Basis.GetUnitAxis(EAxis::X));
    if(DepthGain<=.0001)return false;
    // Each screen edge is a linear half-space in camera-back and world-up
    // displacement. Keep only the tightest point for each edge, then solve
    // the lower/upper height lines analytically for the smallest backward
    // move. Most tall poses fit by raising the battle camera alone, which
    // avoids revealing foreground obstacles and unfinished stage margins.
    struct FLimit {double Need,Back,Up;};TArray<FLimit> Limits;
    auto Edge=[&](const TArray<FVector>& Samples,EAxis::Type Axis,double Slope,double Sign)
    {
        const FVector ScreenAxis=Basis.GetUnitAxis(Axis);
        double Need=-DBL_MAX;
        for(const FVector& Point:Samples)
        {
            const FVector D=Point-Pose.Location;
            Need=FMath::Max(Need,Sign*FVector::DotProduct(D,ScreenAxis)-Slope*FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::X)));
        }
        Limits.Add({Need,Slope*DepthGain-Sign*FVector::DotProduct(BackAxis,ScreenAxis),
            Sign*ScreenAxis.Z-Slope*Basis.GetUnitAxis(EAxis::X).Z});
    };
    for(double Sign:{-1.,1.})
    {
        Edge(Points,EAxis::Y,(.5-Margin)*Width/Pose.Focal,Sign);
        Edge(Points,EAxis::Z,(.5-(Sign>0?TopMargin:BottomMargin))*Height/Pose.Focal,Sign);
        Edge({Move.Friendly,Move.Enemy},EAxis::Y,(.5-RootMargin)*Width/Pose.Focal,Sign);
    }
    double MinimumDepth=DBL_MAX;
    for(const auto& Point:Points)MinimumDepth=FMath::Min(MinimumDepth,FVector::DotProduct(Point-Pose.Location,Basis.GetUnitAxis(EAxis::X)));
    Limits.Add({.001-MinimumDepth,DepthGain,-Basis.GetUnitAxis(EAxis::X).Z});
    TArray<FVector2D> LowerHeight,UpperHeight;double Back=0,MaxBack=DBL_MAX;
    for(const auto& Limit:Limits)
    {
        if(FMath::Abs(Limit.Up)>.000001)
            (Limit.Up>0?LowerHeight:UpperHeight).Add(FVector2D(Limit.Need/Limit.Up,-Limit.Back/Limit.Up));
        else if(Limit.Back>.000001)Back=FMath::Max(Back,Limit.Need/Limit.Back);
        else if(Limit.Back<-.000001)MaxBack=FMath::Min(MaxBack,Limit.Need/Limit.Back);
        else if(Limit.Need>0)return false;
    }
    for(const auto& Lower:LowerHeight)for(const auto& Upper:UpperHeight)
    {
        const double Need=Lower.X-Upper.X,Rate=Upper.Y-Lower.Y;
        if(Rate>.000001)Back=FMath::Max(Back,Need/Rate);
        else if(Rate<-.000001)MaxBack=FMath::Min(MaxBack,Need/Rate);
        else if(Need>0)return false;
    }
    if(!FMath::IsFinite(Back)||Back>MaxBack)return false;
    double Lower=-DBL_MAX,Upper=DBL_MAX;
    for(const auto& Line:LowerHeight)Lower=FMath::Max(Lower,Line.X+Line.Y*Back);
    for(const auto& Line:UpperHeight)Upper=FMath::Min(Upper,Line.X+Line.Y*Back);
    if(Lower>Upper+.000001)return false;
    const double Up=FMath::Clamp(0.,Lower,FMath::Max(Lower,Upper));
    Pose.Location+=FVector::UpVector*Up-BackAxis*Back;return true;
}
void FDragonBattleCameraPolicy::ResolvePhysicalTiming(bool bStationary,double Approach,double FirstContact,double LeaveHomeTime,float& OutRelease,bool& OutWindup)
{
    if(!bStationary)
    {
        OutRelease=FMath::Min(float(Approach),6.f/24.f);
        OutWindup=false;
        return;
    }
    const float Launch=FMath::Min(float(FirstContact)-3.f/24.f,float(LeaveHomeTime));
    OutRelease=FMath::Max(4.f/24.f,Launch);
    OutWindup=Launch>=12.f/24.f;
}
bool FDragonBattleCameraPolicy::ClampDynamicPose(
    FDragonCameraPose& Pose,
    EDragonCameraGroup Group,
    const FDragonCameraMove& Move,
    float RawTime,
    const FVector& LiveFriendly,
    const FVector& LiveEnemy,
    const TArray<FVector>& ActingPosePoints,
    const TArray<FVector>& AllPosePoints,
    float Width,
    float Height,
    float StageRootMargin,
    float StageBodyMarginX)
{
    if(Move.bMap)return true;
    const float T=CameraTime(RawTime,Move.Pauses);
    const float Start=CameraTime(Move.Start,Move.Pauses);
    const float Release=CameraTime(Move.Release,Move.Pauses);
    const float End=CameraTime(Move.End,Move.Pauses);
    const float Peak=FMath::Max(Start+.0001f,Release-2.f/24.f);
    const float CEnd=FMath::Max(Peak+.0001f,FMath::Min(End,Release+14.f/24.f));
    const bool bGroupCWindup=Group==EDragonCameraGroup::Windup && Move.bWindup && T>Start && T<CEnd;
    const float PostRootMargin=FMath::Clamp(FMath::Min(.05f,StageRootMargin),.02f,.05f);
    const float PostBodyMarginX=FMath::Clamp(FMath::Min(.03f,StageBodyMarginX),.02f,.03f);
    FDragonCameraMove GuardMove=Move;
    if(bGroupCWindup)
    {
        const FVector LiveActor=Move.bEnemyActing?LiveEnemy:LiveFriendly;
        GuardMove.Friendly=LiveActor;
        GuardMove.Enemy=LiveActor;
    }
    else
    {
        GuardMove.Friendly=LiveFriendly;
        GuardMove.Enemy=LiveEnemy;
    }
    if(!KeepCombatantsInFrame(Pose,GuardMove,Width,PostRootMargin))return false;
    const TArray<FVector>& Points=bGroupCWindup?ActingPosePoints:AllPosePoints;
    if(!Points.IsEmpty()&&!KeepPoseInFrame(Pose,GuardMove,Points,Width,Height,PostBodyMarginX,.03f,.03f,PostRootMargin))
        return false;
    if((Move.Enemy-Move.Friendly).SizeSquared()>1.&&ScreenX(Move.Friendly,Pose,Width)>=ScreenX(Move.Enemy,Pose,Width))
        return false;
    if((LiveEnemy-LiveFriendly).SizeSquared()>1.&&ScreenX(LiveFriendly,Pose,Width)>=ScreenX(LiveEnemy,Pose,Width))
        return false;
    return true;
}
FDragonCameraPose FDragonBattleCameraPolicy::Evaluate(EDragonCameraGroup G,const FDragonCameraMove& M,const FDragonCameraBase& B,float RawT) const
{
    const FDragonCameraPose Base{B.Location,B.Rotation,B.Focal};
    const float T=CameraTime(RawT,M.Pauses);
    const float Start=CameraTime(M.Start,M.Pauses);
    const float Release=CameraTime(M.Release,M.Pauses);
    const float LastHit=CameraTime(M.LastHit,M.Pauses);
    const float End=CameraTime(M.End,M.Pauses);
    if(G==EDragonCameraGroup::Still || M.bMap || IsStaticCameraChapter(M.Chapter) || T<=Start || T>=End)return Base;
    const float Sd=M.bEnemyActing?-1:1;
    const FVector A=M.bEnemyActing?M.Enemy:M.Friendly, Target=M.bEnemyActing?M.Friendly:M.Enemy, Mid=(A+Target)*.5;
    const float Back=FMath::Max(Start,FMath::Min(LastHit,End-40.f/24));
    float K=1,Orb=0,Dx=0,Offset=0;FVector Aim=Mid;
    if(G==EDragonCameraGroup::Push)K=Path(T,{{Start,1},{Back,1.10},{End,1}},true);
    else if(G==EDragonCameraGroup::Orbit)
    {
        Orb=Path(T,{{Start,0},{Back,6*Sd*Cap(M.Chapter,Sd>0?TEXT("B+"):TEXT("B-"))},{End,0}},true);
        K=Path(T,{{Start,1},{Back,1.04},{End,1}},true);
    }
    else if(G==EDragonCameraGroup::Windup && M.bWindup)
    {
        const float Up=Start+30.f/24,Peak=FMath::Max(Start+.0001f,Release-2.f/24),CEnd=FMath::Max(Peak+.0001f,FMath::Min(End,Release+14.f/24));
        const float V=T<=CEnd?(Up<Release-6.f/24?Path(T,{{Start,0},{Up,.85},{Peak,1},{CEnd,0}}):Path(T,{{Start,0},{Peak,1},{CEnd,0}})):0.f;
        const float S=Cap(M.Chapter,Sd>0?TEXT("C+"):TEXT("C-"));
        K=1+.12*V;Dx=-100*Sd*V*S;Aim=A;Offset=.10*Sd*V*S;
    }
    else if(G==EDragonCameraGroup::Follow && M.bTravel)
    {
        const float Wa=Path(T,{{Start,0},{FMath::Max(Start+.0001f,Release),1}}),Wt=Path(T,{{Release,0},{Release+36.f/24,1}});
        const float Return=Path(T,{{Back,1},{FMath::Max(Back+.0001f,End),0}},true);
        const float Ea=Cap(M.Chapter,Sd>0?TEXT("EL"):TEXT("ER")),Et=Cap(M.Chapter,Sd>0?TEXT("ER"):TEXT("EL"));
        Dx=(-60*Sd*(1-Wt)*Wa*Ea+60*Sd*Wt*Et)*Return;
        K=1+(.05*Wa*(1-Wt)+.06*Wt)*Return;Aim=FMath::Lerp(A,Target,Wt);
        Offset=(.05*Sd*(1-Wt)*Wa*Ea-.04*Sd*Wt*Et)*Return;
    }
    FDragonCameraPose P=Base;
    // CC cam_groups uses +X because its reference camera looks down -Y.
    // The chapter sweep applies truck along that chapter's screen-right axis;
    // frozen chapters may face the opposite world direction. Preserve that
    // authored camera frame instead of turning leftward motion into rightward.
    const FVector ScreenRight=FRotationMatrix(FRotator(0,B.Rotation.Yaw,0)).GetUnitAxis(EAxis::Y);
    P.Location=Mid+(B.Location-Mid).RotateAngleAxis(Orb,FVector::UpVector)+ScreenRight*Dx;
    P.Rotation.Yaw+=Orb;P.Focal*=K;
    const float U=ScreenX(Aim,Base,B.SensorWidth)+Offset;
    const FRotationMatrix Basis(P.Rotation);const FVector D=Aim-P.Location;
    const double Angle=FMath::RadiansToDegrees(FMath::Atan2(FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::Y)),FVector::DotProduct(D,Basis.GetUnitAxis(EAxis::X))));
    P.Rotation.Yaw+=Angle-FMath::RadiansToDegrees(FMath::Atan((U-.5)*B.SensorWidth/P.Focal));
    // Allegiance owns screen side, including enemy attacks and counterattacks.
    if(ScreenX(M.Friendly,P,B.SensorWidth)>=ScreenX(M.Enemy,P,B.SensorWidth))return Base;
    return P;
}
