#if WITH_DEV_AUTOMATION_TESTS
#include "AttackVariantPolicy.h"
#include "BattleApproachMotion.h"
#include "BattleCameraPolicy.h"
#include "BattleMotionCurves.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "WindStageMotion.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCameraContract,"DragonSwords.Presentation.CameraPolicy",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCameraContract::RunTest(const FString&)
{
    FDragonBattleCameraPolicy P;FString Error;
    if(!TestTrue(TEXT("Load CC accepted policy"),P.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),Error)))return false;
    FDragonCameraMove M;M.Form=50;M.bWindup=M.bTravel=true;
    auto W=P.Weights(M);TestEqual(TEXT("General still weight"),W[0],54.f);TestEqual(TEXT("General A weight"),W[1],8.f);TestEqual(TEXT("General B orbit weight"),W[2],20.f);
    M.bBoss=true;W=P.Weights(M);TestEqual(TEXT("Boss still weight"),W[0],40.f);TestEqual(TEXT("Boss B orbit weight"),W[2],25.f);TestEqual(TEXT("Boss E weight"),W[4],12.f);
    M.bBoss=false;M.bWindup=false;M.bTravel=false;W=P.Weights(M);
    TestEqual(TEXT("Unavailable windup/travel transfers to still"),W[0],72.f);
    TestEqual(TEXT("No windup camera"),W[3],0.f);TestEqual(TEXT("No follow camera"),W[4],0.f);
    M.bWindup=M.bTravel=true;
    EDragonCameraGroup Previous=EDragonCameraGroup::Still;bool Repeated=false;
    for(int32 I=0;I<1000;++I){const auto G=P.Select(M);Repeated|=G!=EDragonCameraGroup::Still&&G==Previous;Previous=G;}
    TestFalse(TEXT("Moving camera groups never repeat consecutively"),Repeated);
    M.Spell=32;for(int32 I=0;I<5;++I)TestTrue(TEXT("Authored summons keep their camera"),P.Select(M)==EDragonCameraGroup::Still);
    M.Spell=-1;M.bMap=true;TestTrue(TEXT("Tactical maps never receive battle camera"),P.Select(M)==EDragonCameraGroup::Still);M.bMap=false;
    const FDragonCameraBase B;
    bool Sides=true,End=true,NoZoomOut=true,EnemyDirection=true;
    for(int32 C=1;C<=30;++C)for(int32 Enemy=0;Enemy<2;++Enemy)for(int32 G=1;G<5;++G)
    {
        M.Chapter=C;M.bEnemyActing=Enemy;M.Release=2;M.FirstHit=3;M.LastHit=4;M.End=6;
        for(int32 F=0;F<=144;++F)
        {
            const auto Pose=P.Evaluate((EDragonCameraGroup)G,M,B,F/24.f);
            Sides&=P.ScreenX(M.Friendly,Pose,B.SensorWidth)<P.ScreenX(M.Enemy,Pose,B.SensorWidth);
            NoZoomOut&=Pose.Focal>=B.Focal-1.e-5f;
        }
        const auto E=P.Evaluate((EDragonCameraGroup)G,M,B,M.End);
        End&=E.Location.Equals(B.Location,1.e-5)&&E.Rotation.Equals(B.Rotation,1.e-5)&&FMath::IsNearlyEqual(E.Focal,B.Focal);
    }
    TestTrue(TEXT("30 chapters: friendly remains left through both attack directions"),Sides);
    TestTrue(TEXT("Every group returns exactly to authored game camera"),End);
    TestTrue(TEXT("Never pulls wider than authored scene"),NoZoomOut);
    // Ch01's frozen camera is rotated 180 degrees from the CAM-R01 reference;
    // a camera layer must rotate with the stage, with unchanged screen framing.
    bool ChapterBasis=true;
    M.Chapter=1;M.bEnemyActing=false;
    for(float Angle:{37.f,180.f})
    {
        auto RotatedMove=M;auto RotatedBase=B;
        RotatedMove.Friendly=M.Friendly.RotateAngleAxis(Angle,FVector::UpVector);
        RotatedMove.Enemy=M.Enemy.RotateAngleAxis(Angle,FVector::UpVector);
        RotatedBase.Location=B.Location.RotateAngleAxis(Angle,FVector::UpVector);RotatedBase.Rotation.Yaw+=Angle;
        for(int32 Group=1;Group<5;++Group)for(int32 Frame=0;Frame<=144;++Frame)
        {
            const auto A=P.Evaluate((EDragonCameraGroup)Group,M,B,Frame/24.f);
            const auto R=P.Evaluate((EDragonCameraGroup)Group,RotatedMove,RotatedBase,Frame/24.f);
            ChapterBasis&=R.Location.Equals(A.Location.RotateAngleAxis(Angle,FVector::UpVector),.001);
            ChapterBasis&=FMath::IsNearlyEqual(P.ScreenX(M.Friendly,A,B.SensorWidth),P.ScreenX(RotatedMove.Friendly,R,B.SensorWidth),.00001f);
        }
    }
    TestTrue(TEXT("Camera motion preserves screen space in rotated chapter coordinates"),ChapterBasis);
    // Saka A leaves the defender roughly two metres beyond its home. The
    // accepted root path must remain intact while both camp centres stay in
    // the frame, including the mirrored counterattack and rotated chapters.
    bool Framing=true,UnchangedOptics=true,MapUnchanged=true,InteriorUnchanged=true;
    for(float Angle:{0.f,37.f,180.f})for(int32 Enemy=0;Enemy<2;++Enemy)
    {
        // Exact Ch02 camera/formation and observed Saka A terminal offset.
        FDragonCameraBase Stage;Stage.Location=FVector(-60,-960,195);Stage.Rotation=FRotator(-4.80000019,90,0);Stage.Focal=30.98926926;
        FDragonCameraMove Knockback;Knockback.Friendly=FVector(340,0,90);Knockback.Enemy=FVector(-330,25,90);
        (Enemy?Knockback.Friendly:Knockback.Enemy).X+=(Enemy?208.745:-208.745);
        // Actual retreat curve peaks at 1.06089761764, beyond its home point.
        (Enemy?Knockback.Enemy:Knockback.Friendly).X+=(Enemy?-42.533:42.533);
        Stage.Location=Stage.Location.RotateAngleAxis(Angle,FVector::UpVector);Stage.Rotation.Yaw+=Angle;
        Knockback.Friendly=Knockback.Friendly.RotateAngleAxis(Angle,FVector::UpVector);Knockback.Enemy=Knockback.Enemy.RotateAngleAxis(Angle,FVector::UpVector);
        const FDragonCameraPose Original{Stage.Location,Stage.Rotation,Stage.Focal};auto Fit=Original;
        Framing&=P.KeepCombatantsInFrame(Fit,Knockback,Stage.SensorWidth);
        const float Left=P.ScreenX(Knockback.Friendly,Fit,Stage.SensorWidth),Right=P.ScreenX(Knockback.Enemy,Fit,Stage.SensorWidth);
        Framing&=Left>=.15f-1.e-5f&&Right<=.85f+1.e-5f&&Left<Right;
        UnchangedOptics&=Fit.Rotation.Equals(Original.Rotation)&&Fit.Focal==Original.Focal&&FMath::IsNearlyEqual(Fit.Location.Z,Original.Location.Z);
        Knockback.bMap=true;Fit=Original;P.KeepCombatantsInFrame(Fit,Knockback,Stage.SensorWidth);MapUnchanged&=Fit.Location.Equals(Original.Location);
    }
    FDragonCameraMove Interior;FDragonCameraPose InteriorPose{B.Location,B.Rotation,B.Focal};const auto InteriorBefore=InteriorPose;
    InteriorUnchanged&=P.KeepCombatantsInFrame(InteriorPose,Interior,B.SensorWidth)&&InteriorPose.Location.Equals(InteriorBefore.Location);
    TestTrue(TEXT("Authored knockback stays on screen for both camps and rotated chapters"),Framing);
    TestTrue(TEXT("Framing truck/dolly preserves focal length, camera angles and height"),UnchangedOptics);
    TestTrue(TEXT("Framing correction never moves tactical camera"),MapUnchanged);
    TestTrue(TEXT("Already framed actors leave the selected camera untouched"),InteriorUnchanged);
    // A 3.6m Earth giant raises its hands above five metres. Root-centre
    // checks alone pass while the hands are clipped. Use both camps, rotated
    // chapters and authored impact roll to cover the actual failure.
    bool PoseFits=true,PoseOptics=true,PoseMap=true;
    for(float Angle:{0.f,37.f,180.f})for(int32 Enemy=0;Enemy<2;++Enemy)for(float Roll:{-1.3f,0.f,1.3f})
    {
        FDragonCameraPose Pose{FVector(-60,-960,195),FRotator(-4.8,90+Angle,Roll),30.98926926f};
        Pose.Location=Pose.Location.RotateAngleAxis(Angle,FVector::UpVector);const auto Before=Pose;
        FDragonCameraMove Move;Move.Friendly=FVector(340,0,90).RotateAngleAxis(Angle,FVector::UpVector);
        Move.Enemy=FVector(-330,25,90).RotateAngleAxis(Angle,FVector::UpVector);
        TArray<FVector> Points;
        for(float X:{-130.f,130.f})for(float Z:{-30.f,525.f})
            Points.Add(FVector((Enemy?-330:340)+X,0,Z).RotateAngleAxis(Angle,FVector::UpVector));
        PoseFits&=P.KeepPoseInFrame(Pose,Move,Points,36,20.25);
        for(const auto& Point:Points)
        {
            const float X=P.ScreenX(Point,Pose,36),Y=P.ScreenY(Point,Pose,20.25);
            PoseFits&=X>=.08f-1.e-5f&&X<=.92f+1.e-5f&&Y>=.08f-1.e-5f&&Y<=.92f+1.e-5f;
        }
        PoseFits&=P.ScreenX(Move.Friendly,Pose,36)<P.ScreenX(Move.Enemy,Pose,36);
        PoseOptics&=Pose.Rotation.Equals(Before.Rotation)&&Pose.Focal==Before.Focal;
        Move.bMap=true;Pose=Before;P.KeepPoseInFrame(Pose,Move,Points,36,20.25);PoseMap&=Pose.Location.Equals(Before.Location);
    }
    FDragonCameraPose Tall{FVector(-60,-960,195),FRotator(-4.8,90,0),30.98926926f};
    FDragonCameraMove TallMove;TallMove.Friendly=FVector(340,0,90);TallMove.Enemy=FVector(-330,25,90);
    P.KeepCombatantsInFrame(Tall,TallMove,36); // Same horizontal reserve applied by the real director.
    const auto TallBefore=Tall;
    const TArray<FVector> TallPoints={FVector(250,0,0),FVector(380,0,525)};
    for(const auto& Point:TallPoints)TestTrue(TEXT("Height-only fixture starts inside horizontal margins"),P.ScreenX(Point,Tall,36)>=.08f&&P.ScreenX(Point,Tall,36)<=.92f);
    P.KeepPoseInFrame(Tall,TallMove,TallPoints,36,20.25);
    TestTrue(TEXT("Tall pose can raise camera without retreating behind foreground"),FMath::IsNearlyEqual(Tall.Location.Y,TallBefore.Location.Y,.01)&&Tall.Location.Z>TallBefore.Location.Z);
    bool HudFits=true;
    for(int32 Enemy=0;Enemy<2;++Enemy)
    {
        FDragonCameraPose Fit{FVector(-60,-960,195),FRotator(-4.8,90,0),30.98926926f};
        FDragonCameraMove Move;Move.Friendly=FVector(340,0,90);Move.Enemy=FVector(-330,25,90);
        const float Top=Enemy?.20f:.08f,Bottom=Enemy?.08f:.20f;
        TArray<FVector> Points;
        for(float X:{-130.f,130.f})for(float Z:{-30.f,525.f})Points.Add(FVector((Enemy?-330:340)+X,0,Z));
        HudFits&=P.KeepCombatantsInFrame(Fit,Move,36)&&P.KeepPoseInFrame(Fit,Move,Points,36,20.25,.08f,Top,Bottom);
        for(const auto& Point:Points)HudFits&=P.ScreenY(Point,Fit,20.25)>=Top-1.e-5f&&P.ScreenY(Point,Fit,20.25)<=1-Bottom+1.e-5f;
    }
    TestTrue(TEXT("Tall bodies remain outside the source friendly/enemy HUD bands"),HudFits);
    TestTrue(TEXT("Raised giant hands remain in frame for both camps and impact roll"),PoseFits);
    TestTrue(TEXT("Pose fitting preserves camera angle and focal length"),PoseOptics);
    TestTrue(TEXT("Pose fitting cannot move tactical maps"),PoseMap);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCameraCCAlignment,"DragonSwords.Presentation.CameraCCAlignment",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCameraCCAlignment::RunTest(const FString&)
{
    const FString DataDir=FPaths::ProjectContentDir()/TEXT("Remake/Data");
    FDragonBattleCameraPolicy P;FString Error;
    if(!TestTrue(TEXT("Load CC accepted policy + boss instances"),P.Load(DataDir,Error)))return false;

    // 1. Eligibility & Tier Weights across Big Heroes, Boss Forms, Chapter Bosses, Big Spells, Ground Quakes, Support & Low-Tier Spells
    const int32 BigHeroForms[]={30,32,33,34,35,44,47,50,51,52,53,54,55,56,58,59,60,61,62,63,64,65};
    bool BigHeroesEligible=true;
    for(int32 Form:BigHeroForms)
    {
        FDragonCameraMove M;M.Form=Form;M.bWindup=true;M.bTravel=true;
        const auto W=P.Weights(M);
        BigHeroesEligible&=FMath::IsNearlyEqual(W[0],54.f)&&FMath::IsNearlyEqual(W[1],8.f)&&FMath::IsNearlyEqual(W[2],20.f)&&FMath::IsNearlyEqual(W[3],9.f)&&FMath::IsNearlyEqual(W[4],9.f);
    }
    TestTrue(TEXT("All 22 CC big normal-attack forms receive big tier weights (54/8/20/9/9)"),BigHeroesEligible);

    const int32 BossForms[]={104,105,110,116,117,118,119,120,121,122,123,124,125,126,127};
    bool BossFormsEligible=true;
    for(int32 Form:BossForms)
    {
        FDragonCameraMove M;M.Form=Form;M.bWindup=true;M.bTravel=true;
        const auto W=P.Weights(M);
        BossFormsEligible&=P.IsBossForm(Form)&&FMath::IsNearlyEqual(W[0],40.f)&&FMath::IsNearlyEqual(W[1],11.f)&&FMath::IsNearlyEqual(W[2],25.f)&&FMath::IsNearlyEqual(W[3],12.f)&&FMath::IsNearlyEqual(W[4],12.f);
    }
    TestTrue(TEXT("All 15 CC Boss/Fiend/Dragon forms receive boss tier weights (40/11/25/12/12)"),BossFormsEligible);

    // Generic troop squad leaders stay Still on normal attacks, while chapter-boss casters get boss tier on big spells only
    for(int32 TroopForm:{77,81,83,85,97,103})
    {
        FDragonCameraMove TroopAttack;TroopAttack.Form=TroopForm;TroopAttack.bWindup=true;TroopAttack.bTravel=true;
        TestEqual(TEXT("Generic troop leader normal attack remains 100% Still"),P.Weights(TroopAttack)[0],100.f);
    }
    TestTrue(TEXT("Ch18 Dark Knight Leader (record 36, form 85) recognized as chapter boss caster"),P.IsChapterBoss(18,2,36,85));
    TestFalse(TEXT("Ordinary Ch18 Dark Knight (record 10, form 85) is not chapter boss"),P.IsChapterBoss(18,2,10,85));

    // Boss casting minor/support/status spells must stay 100% Still per always_0_categories
    bool MinorAndSupportAlwaysStill=true;
    for(int32 AlwaysZeroSpell:{0,1,4,5,10,13,14,15,16,17,18,19,20,21,22,25,26,27,32,33,34,35})
    {
        FDragonCameraMove CastMove;CastMove.Form=125;CastMove.bBoss=true;CastMove.Spell=AlwaysZeroSpell;CastMove.bWindup=true;CastMove.bTravel=true;
        const auto W=P.Weights(CastMove);
        MinorAndSupportAlwaysStill&=FMath::IsNearlyEqual(W[0],100.f)&&W[1]==0.f&&W[2]==0.f&&W[3]==0.f&&W[4]==0.f;
    }
    TestTrue(TEXT("Low-tier, support, status and summon spells remain 100% Still even for Boss casters"),MinorAndSupportAlwaysStill);

    // Big offensive spells & skills vs centered ground quakes (11, 12 without travel)
    bool BigSpellsMatch=true;
    for(int32 BigSpell:{2,3,6,7,8,9,24,28,29,30})
    {
        FDragonCameraMove CastMove;CastMove.Form=59;CastMove.Spell=BigSpell;CastMove.bWindup=true;CastMove.bTravel=true;
        const auto W=P.Weights(CastMove);
        BigSpellsMatch&=FMath::IsNearlyEqual(W[0],54.f)&&FMath::IsNearlyEqual(W[1],8.f)&&FMath::IsNearlyEqual(W[2],20.f)&&FMath::IsNearlyEqual(W[3],9.f)&&FMath::IsNearlyEqual(W[4],9.f);
    }
    for(int32 QuakeSpell:{11,12})
    {
        FDragonCameraMove QuakeMove;QuakeMove.Form=61;QuakeMove.Spell=QuakeSpell;QuakeMove.bWindup=true;QuakeMove.bTravel=false;
        const auto W=P.Weights(QuakeMove);
        BigSpellsMatch&=FMath::IsNearlyEqual(W[0],63.f)&&FMath::IsNearlyEqual(W[1],8.f)&&FMath::IsNearlyEqual(W[2],20.f)&&FMath::IsNearlyEqual(W[3],9.f)&&FMath::IsNearlyEqual(W[4],0.f);
    }
    TestTrue(TEXT("Big offensive spells/skills enable E while ground quakes (11/12) transfer E to Still"),BigSpellsMatch);

    // 2. Hit-Stop / pose_holds Freeze Synchronization (GS07 Thunder & S50a1 Hero Thor)
    FDragonCameraBase RefBase;RefBase.Location=FVector(60,960,195);RefBase.Rotation=FRotator(-4.8,-90,0);RefBase.Focal=31;RefBase.SensorWidth=36;
    FDragonCameraMove Gs07;
    Gs07.Form=59;Gs07.Spell=7;Gs07.Chapter=1;Gs07.bWindup=true;Gs07.bTravel=true;
    Gs07.Start=24.f/24.f;Gs07.Release=44.f/24.f;Gs07.FirstHit=50.f/24.f;Gs07.LastHit=140.f/24.f;Gs07.End=200.f/24.f;
    Gs07.Friendly=FVector(-335,0,100);Gs07.Enemy=FVector(335,0,100);
    Gs07.Pauses={FVector2D(63.f/24.f,67.f/24.f),FVector2D(141.f/24.f,146.f/24.f)};

    bool HoldsFreezeExact=true,NoPostHoldJump=true;
    for(int32 G=1;G<5;++G)
    {
        const auto Group=(EDragonCameraGroup)G;
        const auto Hold1Ref=P.Evaluate(Group,Gs07,RefBase,63.f/24.f);
        for(int32 F=64;F<=67;++F)
        {
            const auto Cur=P.Evaluate(Group,Gs07,RefBase,F/24.f);
            HoldsFreezeExact&=Cur.Location.Equals(Hold1Ref.Location,1.e-4)&&Cur.Rotation.Equals(Hold1Ref.Rotation,1.e-5)&&FMath::IsNearlyEqual(Cur.Focal,Hold1Ref.Focal,1.e-5f);
        }
        const auto Hold2Ref=P.Evaluate(Group,Gs07,RefBase,141.f/24.f);
        for(int32 F=142;F<=146;++F)
        {
            const auto Cur=P.Evaluate(Group,Gs07,RefBase,F/24.f);
            HoldsFreezeExact&=Cur.Location.Equals(Hold2Ref.Location,1.e-4)&&Cur.Rotation.Equals(Hold2Ref.Rotation,1.e-5)&&FMath::IsNearlyEqual(Cur.Focal,Hold2Ref.Focal,1.e-5f);
        }
        for(int32 ResumeFrame:{68,147})
        {
            const auto Before=P.Evaluate(Group,Gs07,RefBase,(ResumeFrame-1)/24.f);
            const auto After=P.Evaluate(Group,Gs07,RefBase,ResumeFrame/24.f);
            const double YawSpeed=FMath::Abs(FRotator::NormalizeAxis(After.Rotation.Yaw-Before.Rotation.Yaw))*24.;
            NoPostHoldJump&=YawSpeed<=5.01;
        }
    }
    TestTrue(TEXT("Camera tau freezes motionless across GS07 pose_holds [63..67] and [141..146]"),HoldsFreezeExact);
    TestTrue(TEXT("Camera resumes after pose_holds with zero jump and <= 5 deg/s yaw speed"),NoPostHoldJump);

    // Stationary Hero Thor 050 Attack A (s50a1): 2-stage Group C windup + 5-frame hit-stop [79..84] + Group E travel
    FDragonCameraMove S50;
    S50.Form=50;S50.Chapter=2;S50.bWindup=true;S50.bTravel=true;
    S50.Start=0.f;S50.FirstHit=79.f/24.f;S50.Release=76.f/24.f;S50.LastHit=118.f/24.f;S50.End=162.f/24.f;
    S50.Friendly=FVector(-335,0,100);S50.Enemy=FVector(435,-25,100);
    S50.Pauses={FVector2D(79.f/24.f,84.f/24.f)};
    const auto S50C30=P.Evaluate(EDragonCameraGroup::Windup,S50,RefBase,30.f/24.f);
    const auto S50CPeak=P.Evaluate(EDragonCameraGroup::Windup,S50,RefBase,74.f/24.f);
    const auto S50CEnd=P.Evaluate(EDragonCameraGroup::Windup,S50,RefBase,95.f/24.f); // 76 + 14 + 5 freeze frames = 95
    TestTrue(TEXT("Stationary Hero Thor 050 Group C reaches 85% at frame 30 and 100% (1.12x, -100cm truck) at peak"),
        FMath::IsNearlyEqual(S50C30.Focal,31.f*(1.f+.12f*.85f),1.e-3f)&&
        FMath::IsNearlyEqual(S50CPeak.Focal,31.f*1.12f,1.e-3f)&&
        FMath::IsNearlyEqual(S50CPeak.Location.X-RefBase.Location.X,-100.f,.05f));
    TestTrue(TEXT("Group C windup focuses caster and allows target beyond 0.85 without clamping"),
        P.ScreenX(S50.Enemy,S50CPeak,RefBase.SensorWidth)>.85f);
    TestTrue(TEXT("Group C settles back to base after release + 14 tau frames"),
        S50CEnd.Location.Equals(RefBase.Location,1.e-4)&&FMath::IsNearlyEqual(S50CEnd.Focal,RefBase.Focal,1.e-4f));
    const auto S50EFollow=P.Evaluate(EDragonCameraGroup::Follow,S50,RefBase,117.f/24.f); // 76 + 36 + 5 freeze = 117
    TestTrue(TEXT("Stationary Hero Thor 050 Group E follows across stage to target (1.06x zoom, +60cm truck)"),
        FMath::IsNearlyEqual(S50EFollow.Focal,31.f*1.06f,1.e-2f)&&S50EFollow.Location.X>RefBase.Location.X+50.f);

    // 3. All 30 Chapters in battle-environments.json: StageBase zero-drift & full moving-group preservation
    FString EnvText;TSharedPtr<FJsonObject> EnvRoot;
    if(!TestTrue(TEXT("Load battle-environments.json"),
        FFileHelper::LoadFileToString(EnvText,*(DataDir/TEXT("battle-environments.json")))&&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EnvText),EnvRoot)))return false;
    const auto Chapters=EnvRoot->GetObjectField(TEXT("chapters"));
    auto JsonVec=[](const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
    {
        const auto& V=O->GetArrayField(Key);
        return FVector(V[0]->AsNumber(),V[1]->AsNumber(),V[2]->AsNumber());
    };
    bool ZeroDriftAll30=true,AllChaptersFullAmplitude=true;
    for(int32 C=1;C<=30;++C)
    {
        const auto Ch=Chapters->GetObjectField(FString::FromInt(C));
        const auto Cam=Ch->GetArrayField(TEXT("cameras"))[0]->AsObject();
        FDragonCameraBase StageCam;
        StageCam.Location=JsonVec(Cam,TEXT("location"));
        const FVector Rot=JsonVec(Cam,TEXT("rotation"));StageCam.Rotation=FRotator(Rot.X,Rot.Y,Rot.Z);
        StageCam.Focal=Cam->GetNumberField(TEXT("focal_mm"));StageCam.SensorWidth=Cam->GetNumberField(TEXT("sensor_width"));
        const FDragonCameraPose BasePose{StageCam.Location,StageCam.Rotation,StageCam.Focal};
        FVector F0=JsonVec(Ch->GetArrayField(TEXT("formation"))[0]->AsObject(),TEXT("location"));
        FVector F1=JsonVec(Ch->GetArrayField(TEXT("formation"))[1]->AsObject(),TEXT("location"));
        if(P.ScreenX(F0,BasePose,StageCam.SensorWidth)>P.ScreenX(F1,BasePose,StageCam.SensorWidth))Swap(F0,F1);

        FDragonCameraMove StageMove;StageMove.Chapter=C;StageMove.Form=50;StageMove.bWindup=true;StageMove.bTravel=true;
        StageMove.Friendly=F0+FVector(0,0,90);StageMove.Enemy=F1+FVector(0,0,90);
        StageMove.Start=0.f;StageMove.Release=1.5f;StageMove.FirstHit=2.f;StageMove.LastHit=3.5f;StageMove.End=5.5f;

        const float BaseLeftU=P.ScreenX(StageMove.Friendly,BasePose,StageCam.SensorWidth);
        const float BaseRightU=P.ScreenX(StageMove.Enemy,BasePose,StageCam.SensorWidth);
        const float StageRootMargin=FMath::Clamp(FMath::Min3(.15f,BaseLeftU-1.e-4f,1.f-BaseRightU-1.e-4f),.04f,.15f);
        const float StageBodyMarginX=FMath::Clamp(FMath::Min3(.08f,BaseLeftU-.06f,1.f-BaseRightU-.06f),.03f,.08f);

        FDragonCameraPose FitPose=BasePose;
        const FRotationMatrix Basis(FitPose.Rotation);
        TArray<FVector> HumanPoints;
        for(const FVector& Home:{F0,F1})for(double Z:{0.,185.})for(double SX:{-1.,1.})for(double SZ:{-1.,1.})
            HumanPoints.Add(Home+FVector(0,0,Z)+24.*(SX*Basis.GetUnitAxis(EAxis::Y)+SZ*Basis.GetUnitAxis(EAxis::Z)));
        ZeroDriftAll30&=P.KeepCombatantsInFrame(FitPose,StageMove,StageCam.SensorWidth,StageRootMargin);
        ZeroDriftAll30&=P.KeepPoseInFrame(FitPose,StageMove,HumanPoints,StageCam.SensorWidth,20.25f,StageBodyMarginX,.20f,.20f,StageRootMargin);
        ZeroDriftAll30&=FitPose.Location.Equals(BasePose.Location,1.e-3)&&FitPose.Rotation.Equals(BasePose.Rotation,1.e-4)&&FMath::IsNearlyEqual(FitPose.Focal,BasePose.Focal,1.e-4f);

        const FDragonCameraBase FittedStageBase{FitPose.Location,FitPose.Rotation,FitPose.Focal,StageCam.SensorWidth};
        const bool bStaticChapter=P.IsStaticCameraChapter(C);
        for(int32 Enemy=0;Enemy<2;++Enemy)
        {
            StageMove.bEnemyActing=Enemy!=0;
            const auto PeakA=P.Evaluate(EDragonCameraGroup::Push,StageMove,FittedStageBase,3.5f);
            const auto PeakB=P.Evaluate(EDragonCameraGroup::Orbit,StageMove,FittedStageBase,3.5f);
            const auto PeakC=P.Evaluate(EDragonCameraGroup::Windup,StageMove,FittedStageBase,1.5f-2.f/24.f);
            const auto PeakE=P.Evaluate(EDragonCameraGroup::Follow,StageMove,FittedStageBase,3.0f);
            if(bStaticChapter)
            {
                const auto SW=P.Weights(StageMove);
                AllChaptersFullAmplitude&=FMath::IsNearlyEqual(SW[0],100.f)&&SW[1]==0.f&&SW[2]==0.f&&SW[3]==0.f&&SW[4]==0.f;
                for(const auto& Pose:{PeakA,PeakB,PeakC,PeakE})
                    AllChaptersFullAmplitude&=Pose.Location.Equals(FittedStageBase.Location,1.e-4)&&Pose.Rotation.Equals(FittedStageBase.Rotation,1.e-4)&&FMath::IsNearlyEqual(Pose.Focal,FittedStageBase.Focal,1.e-4f);
            }
            else
            {
                AllChaptersFullAmplitude&=FMath::IsNearlyEqual(PeakA.Focal,StageCam.Focal*1.10f,1.e-3f);
                AllChaptersFullAmplitude&=FMath::IsNearlyEqual(PeakB.Focal,StageCam.Focal*1.04f,1.e-3f);
                AllChaptersFullAmplitude&=FMath::IsNearlyEqual(PeakC.Focal,StageCam.Focal*1.12f,1.e-3f);
                AllChaptersFullAmplitude&=FMath::IsNearlyEqual(PeakE.Focal,StageCam.Focal*1.06f,1.e-3f);
            }
            for(const auto& Pose:{PeakA,PeakB,PeakC,PeakE})
                AllChaptersFullAmplitude&=P.ScreenX(StageMove.Friendly,Pose,StageCam.SensorWidth)<P.ScreenX(StageMove.Enemy,Pose,StageCam.SensorWidth);
        }
    }
    TestTrue(TEXT("All 30 chapters: StageBase preserves exact CAM_Game (0.000cm drift) for normal human combatants"),ZeroDriftAll30);
    TestTrue(TEXT("All 30 chapters: Groups A/B/C/E retain full 1.10x/1.04x/1.12x/1.06x zoom and allegiance order"),AllChaptersFullAmplitude);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonCameraAllFormsExhaustiveAudit,
    "DragonSwords.Presentation.CameraAllFormsExhaustiveAudit",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FDragonCameraAllFormsExhaustiveAudit::RunTest(const FString&)
{
    const FString DataDir=FPaths::ProjectContentDir()/TEXT("Remake/Data");
    FDragonBattleCameraPolicy CamPolicy;
    FString LoadError;
    if(!TestTrue(TEXT("Load CC camera policy for exhaustive 125-form audit"),CamPolicy.Load(DataDir,LoadError)))
    {
        AddError(LoadError);
        return false;
    }

    auto LoadJsonFile=[](const FString& FilePath,TSharedPtr<FJsonObject>& OutObj)->bool
    {
        FString RawText;
        return FFileHelper::LoadFileToString(RawText,*FilePath)&&
               FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawText),OutObj)&&
               OutObj.IsValid();
    };
    auto ReadVec3=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key)->FVector
    {
        const auto& Arr=Obj->GetArrayField(Key);
        return FVector(Arr[0]->AsNumber(),Arr[1]->AsNumber(),Arr[2]->AsNumber());
    };
    auto SampleCurve2D=[](const TArray<FVector2D>& Curve,double TimeVal,double DefaultEnd)->double
    {
        if(Curve.IsEmpty())return DefaultEnd;
        if(TimeVal<=Curve[0].X)return Curve[0].Y;
        for(int32 Idx=1;Idx<Curve.Num();++Idx)
        {
            if(TimeVal<=Curve[Idx].X)
            {
                const FVector2D PtA=Curve[Idx-1],PtB=Curve[Idx];
                return FMath::Lerp(PtA.Y,PtB.Y,FMath::Clamp((TimeVal-PtA.X)/FMath::Max(1.e-9,PtB.X-PtA.X),0.,1.));
            }
        }
        return Curve.Last().Y;
    };

    // 1. Load all 30 chapters + all map variant setups from battle-environments.json
    struct FChapterStageSetup
    {
        int32 Chapter=1;
        FString VariantName;
        FDragonCameraBase CamBase;
        float SensorHeight=20.25f;
        FVector LeftLoc=FVector::ZeroVector;
        FRotator LeftRot=FRotator::ZeroRotator;
        FVector RightLoc=FVector::ZeroVector;
        FRotator RightRot=FRotator::ZeroRotator;
    };
    TSharedPtr<FJsonObject> EnvRoot;
    if(!TestTrue(TEXT("Load battle-environments.json for all 30 chapters"),LoadJsonFile(DataDir/TEXT("battle-environments.json"),EnvRoot)))
        return false;
    const auto ChaptersObj=EnvRoot->GetObjectField(TEXT("chapters"));
    TArray<FChapterStageSetup> Setups;
    for(int32 Chap=1;Chap<=30;++Chap)
    {
        const TSharedPtr<FJsonObject>* ChapObj=nullptr;
        if(!TestTrue(FString::Printf(TEXT("Chapter %d present in battle-environments.json"),Chap),
                     ChaptersObj->TryGetObjectField(FString::FromInt(Chap),ChapObj)))
            return false;
        const auto VariantData=(*ChapObj)->GetObjectField(TEXT("variant_data"));
        for(const auto& VarPair:VariantData->Values)
        {
            const auto VarObj=VarPair.Value->AsObject();
            const auto CamObj=VarObj->GetArrayField(TEXT("cameras"))[0]->AsObject();
            FChapterStageSetup Setup;
            Setup.Chapter=Chap;
            Setup.VariantName=VarPair.Key;
            Setup.CamBase.Location=ReadVec3(CamObj,TEXT("location"));
            const FVector CamRot=ReadVec3(CamObj,TEXT("rotation"));
            Setup.CamBase.Rotation=FRotator(CamRot.X,CamRot.Y,CamRot.Z);
            Setup.CamBase.Focal=CamObj->GetNumberField(TEXT("focal_mm"));
            Setup.CamBase.SensorWidth=CamObj->GetNumberField(TEXT("sensor_width"));
            Setup.SensorHeight=Setup.CamBase.SensorWidth*9.f/16.f;
            TArray<TSharedPtr<FJsonValue>> FormationArr=VarObj->GetArrayField(TEXT("formation"));
            const FDragonCameraPose BasePose{Setup.CamBase.Location,Setup.CamBase.Rotation,Setup.CamBase.Focal};
            FormationArr.Sort([&](const TSharedPtr<FJsonValue>& Lhs,const TSharedPtr<FJsonValue>& Rhs)
            {
                return FDragonBattleCameraPolicy::ScreenX(ReadVec3(Lhs->AsObject(),TEXT("location")),BasePose,Setup.CamBase.SensorWidth)<
                       FDragonBattleCameraPolicy::ScreenX(ReadVec3(Rhs->AsObject(),TEXT("location")),BasePose,Setup.CamBase.SensorWidth);
            });
            Setup.LeftLoc=ReadVec3(FormationArr[0]->AsObject(),TEXT("location"));
            const FVector R0=ReadVec3(FormationArr[0]->AsObject(),TEXT("rotation"));
            Setup.LeftRot=FRotator(R0.X,R0.Y,R0.Z);
            Setup.RightLoc=ReadVec3(FormationArr[1]->AsObject(),TEXT("location"));
            const FVector R1=ReadVec3(FormationArr[1]->AsObject(),TEXT("rotation"));
            Setup.RightRot=FRotator(R1.X,R1.Y,R1.Z);
            Setups.Add(Setup);
        }
    }
    TestTrue(TEXT("All 32 chapter battle map setups loaded"),Setups.Num()>=32);

    // 2. Load all 125 Forms/form-*.json files and validate attack_variants
    TArray<FString> FormFiles;
    IFileManager::Get().FindFiles(FormFiles,*(DataDir/TEXT("Forms/form-*.json")),true,false);
    FormFiles.Sort();
    if(!TestEqual(TEXT("All 125 character form files discovered"),FormFiles.Num(),125))
        return false;

    TMap<int32,TSharedPtr<FJsonObject>> FormsMap;
    int32 CombatFormCount=0,ReactionOnlyCount=0;
    for(const FString& FileName:FormFiles)
    {
        FString BaseName=FPaths::GetBaseFilename(FileName);
        BaseName.RemoveFromStart(TEXT("form-"));
        const int32 FormId=FCString::Atoi(*BaseName);
        TSharedPtr<FJsonObject> FormArt;
        if(!TestTrue(FString::Printf(TEXT("Parse %s"),*FileName),LoadJsonFile(DataDir/TEXT("Forms")/FileName,FormArt)))
            return false;
        FString ValErr;
        if(!TestTrue(FString::Printf(TEXT("Validate attack variants on Form %d"),FormId),FDragonAttackVariantPolicy::Validate(FormArt,ValErr)))
        {
            AddError(ValErr);
            return false;
        }
        bool bReactionOnly=false;
        FormArt->TryGetBoolField(TEXT("reaction_only"),bReactionOnly);
        if(bReactionOnly)++ReactionOnlyCount;else ++CombatFormCount;
        FormsMap.Add(FormId,FormArt);
    }
    TestEqual(TEXT("122 combat forms + 3 civilian reaction_only forms"),CombatFormCount,122);
    TestEqual(TEXT("3 civilian reaction_only forms"),ReactionOnlyCount,3);
    for(int32 LornaForm:{5,37,55})
        if(!TestTrue(FString::Printf(TEXT("Lorna Form %d present"),LornaForm),FormsMap.Contains(LornaForm)))return false;

    // Worst-case defender knockback (Form 050 heavy_hurt: -220.6cm) and evade (Form 045 evade: -150.0cm)
    auto ParseCurve4=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key,TArray<FVector4>& Out)
    {
        Out.Reset();
        const TArray<TSharedPtr<FJsonValue>>* Arr=nullptr;
        if(Obj->TryGetArrayField(Key,Arr))
            for(const auto& Val:*Arr)
            {
                const auto& Row=Val->AsArray();
                Out.Emplace(Row[0]->AsNumber(),Row[1]->AsNumber(),Row[2]->AsNumber(),Row[3]->AsNumber());
            }
    };
    const auto HeavyHurtObj=FormsMap[50]->GetObjectField(TEXT("reaction_profiles"))->GetObjectField(TEXT("heavy_hurt"));
    const auto EvadeObj=FormsMap[45]->GetObjectField(TEXT("reaction_profiles"))->GetObjectField(TEXT("evade"));
    TArray<FVector4> HeavyHurtCurve,EvadeCurve;
    ParseCurve4(HeavyHurtObj,TEXT("root_cm"),HeavyHurtCurve);
    ParseCurve4(EvadeObj,TEXT("root_cm"),EvadeCurve);
    const double HeavyHurtDur=HeavyHurtObj->GetNumberField(TEXT("duration_seconds"));
    const double EvadeDur=EvadeObj->GetNumberField(TEXT("duration_seconds"));

    // 3. Verify ResolvePhysicalTiming alignment with CC windup/follow rules
    {
        float RelOut=0.f;bool bWindOut=false;
        FDragonBattleCameraPolicy::ResolvePhysicalTiming(false,0.9167,0.375,0.375,RelOut,bWindOut);
        TestFalse(TEXT("Non-stationary melee runner (Form 044/062) disables Group C windup"),bWindOut);
        TestTrue(TEXT("Non-stationary melee runner starts Group E follow at launch (<= 6 frames)"),RelOut<=6.f/24.f+1.e-5f);
        FDragonBattleCameraPolicy::ResolvePhysicalTiming(true,0.,3.2917,3.2917,RelOut,bWindOut);
        TestTrue(TEXT("Stationary Hero Thor 050 A preserves 76-frame windup"),bWindOut&&FMath::IsNearlyEqual(RelOut,76.f/24.f,1.e-3f));
        FDragonBattleCameraPolicy::ResolvePhysicalTiming(true,0.,2.604,0.25,RelOut,bWindOut);
        TestFalse(TEXT("Stationary immediate jump-in (Form 050 B leaving Home at 0.25s) disables Group C windup"),bWindOut);
        FDragonBattleCameraPolicy::ResolvePhysicalTiming(true,0.,1.5833,1.0833,RelOut,bWindOut);
        TestTrue(TEXT("Stationary Tieno 034 caps Release at 1.083s dash launch while keeping Group C windup"),bWindOut&&FMath::IsNearlyEqual(RelOut,1.0833f,1.e-3f));
    }

    // 4. Exhaustive Physical Attack Audit across all 122 combat forms x variants x 32 setups x 2 sides x hit/miss x eligible groups
    struct FAttackVariantSpec
    {
        FString Id;
        FString Clip;
        TSharedPtr<FJsonObject> Profile;
    };
    TSet<int32> ObservedPassThroughForms;
    int32 StageFailures=0,ClampFailures=0,AxisFlips=0,ZoomOuts=0,ViewportOob=0,BodyOob=0,EndReturnMismatches=0;
    int64 TotalEvaluatedPoses=0;

    TArray<int32> SortedFormIds;
    FormsMap.GetKeys(SortedFormIds);
    SortedFormIds.Sort();

    for(int32 FormId:SortedFormIds)
    {
        const auto FormArt=FormsMap[FormId];
        bool bReactionOnly=false;
        FormArt->TryGetBoolField(TEXT("reaction_only"),bReactionOnly);
        if(bReactionOnly)continue;

        TArray<FAttackVariantSpec> VariantSpecs;
        const TArray<TSharedPtr<FJsonValue>>* VarArray=nullptr;
        if(!FormArt->TryGetArrayField(TEXT("attack_variants"),VarArray))
        {
            VariantSpecs.Add({TEXT("A"),TEXT("attack"),FormArt});
        }
        else
        {
            for(const auto& VarVal:*VarArray)
            {
                const auto VarObj=VarVal->AsObject();
                auto Merged=MakeShared<FJsonObject>();
                Merged->Values=FormArt->Values;
                for(const auto& KV:VarObj->GetObjectField(TEXT("profile"))->Values)
                    Merged->SetField(KV.Key,KV.Value);
                const FString VfxKey=VarObj->GetStringField(TEXT("vfx_key"));
                if(VfxKey!=TEXT("default"))
                    Merged->SetObjectField(TEXT("vfx"),FormArt->GetObjectField(TEXT("variant_vfx"))->GetObjectField(VfxKey));
                VariantSpecs.Add({VarObj->GetStringField(TEXT("id")),VarObj->GetStringField(TEXT("clip")),Merged});
            }
        }

        for(const FAttackVariantSpec& Spec:VariantSpecs)
        {
            const auto Prof=Spec.Profile;
            const auto ClipsObj=Prof->GetObjectField(TEXT("clips"));
            double PadCm=0.,ModelScale=1.,HomeInset=0.;
            Prof->TryGetNumberField(TEXT("body_framing_padding_cm"),PadCm);
            Prof->TryGetNumberField(TEXT("model_scale"),ModelScale);
            Prof->TryGetNumberField(TEXT("home_inset_cm"),HomeInset);

            TArray<FVector2D> BodyClock;
            const TArray<TSharedPtr<FJsonValue>>* BodyClockJson=nullptr;
            if(Prof->TryGetArrayField(TEXT("attack_body_clock"),BodyClockJson))
                for(const auto& V:*BodyClockJson){const auto& Pair=V->AsArray();BodyClock.Add({Pair[0]->AsNumber(),Pair[1]->AsNumber()});}

            TArray<double> Contacts;
            for(const auto& V:Prof->GetArrayField(TEXT("hit_seconds")))Contacts.Add(V->AsNumber());
            const double AtkRate=Prof->GetNumberField(TEXT("attack_rate"));
            double AtkStart=0.;Prof->TryGetNumberField(TEXT("attack_start_seconds"),AtkStart);
            double AtkDur=ClipsObj->GetObjectField(Spec.Clip)->GetNumberField(TEXT("duration"))/AtkRate;
            Prof->TryGetNumberField(TEXT("attack_duration_seconds"),AtkDur);

            FString RetClip=TEXT("retreat");Prof->TryGetStringField(TEXT("return_clip"),RetClip);
            double RetDur=0.;const TSharedPtr<FJsonObject>* RetClipObj=nullptr;
            if(ClipsObj->TryGetObjectField(RetClip,RetClipObj))RetDur=(*RetClipObj)->GetNumberField(TEXT("duration"));
            Prof->TryGetNumberField(TEXT("return_duration_seconds"),RetDur);
            const double RecHold=Prof->GetNumberField(TEXT("recovery_hold_seconds"));
            double BaseRec=RecHold+RetDur;
            const TSharedPtr<FJsonObject>* VfxObj=nullptr;
            if(Prof->TryGetObjectField(TEXT("vfx"),VfxObj))BaseRec+=(*VfxObj)->GetNumberField(TEXT("retreat_tail_seconds"));

            TArray<FVector2D> RetProg,RetLat;
            for(const auto& V:Prof->GetArrayField(TEXT("retreat_progress")))
            {const auto& Pair=V->AsArray();RetProg.Add({Pair[0]->AsNumber(),Pair[1]->AsNumber()});}
            const TArray<TSharedPtr<FJsonValue>>* RetLatJson=nullptr;
            if(Prof->TryGetArrayField(TEXT("retreat_lateral_cm"),RetLatJson))
                for(const auto& V:*RetLatJson){const auto& Pair=V->AsArray();RetLat.Add({Pair[0]->AsNumber(),Pair[1]->AsNumber()});}

            double RunSpeed=536.4,RunRamp=.25,RunPlayRate=1.;
            Prof->TryGetNumberField(TEXT("approach_speed_cm_s"),RunSpeed);
            Prof->TryGetNumberField(TEXT("approach_ramp_seconds"),RunRamp);
            Prof->TryGetNumberField(TEXT("approach_play_rate"),RunPlayRate);
            FDragonApproachMotion BaseApproach;
            BaseApproach.Speed=RunSpeed;BaseApproach.Ramp=RunRamp;BaseApproach.PlayRate=RunPlayRate;
            Prof->TryGetNumberField(TEXT("approach_duration_seconds"),BaseApproach.FixedDuration);
            Prof->TryGetBoolField(TEXT("approach_elapsed_body_clock"),BaseApproach.bElapsedBodyClock);
            Prof->TryGetNumberField(TEXT("approach_boost_seconds"),BaseApproach.BoostDuration);
            Prof->TryGetNumberField(TEXT("approach_boost_factor"),BaseApproach.BoostFactor);
            Prof->TryGetNumberField(TEXT("approach_boost_ramp_seconds"),BaseApproach.BoostRamp);
            const TArray<TSharedPtr<FJsonValue>>* AppProgJson=nullptr;
            if(Prof->TryGetArrayField(TEXT("approach_progress"),AppProgJson))
                for(const auto& V:*AppProgJson){const auto& Pair=V->AsArray();BaseApproach.ProgressCurve.Add({Pair[0]->AsNumber(),Pair[1]->AsNumber()});}

            double AtkGap=123.5459,AtkLat=0.;
            Prof->TryGetNumberField(TEXT("attack_gap_cm"),AtkGap);
            Prof->TryGetNumberField(TEXT("attack_lateral_cm"),AtkLat);
            bool bStationary=false;Prof->TryGetBoolField(TEXT("stationary"),bStationary);
            FString RootClockMode;Prof->TryGetStringField(TEXT("attack_root_clock"),RootClockMode);
            const bool bRootPres=RootClockMode==TEXT("presentation");
            bool bHoldUsesRoot=false;Prof->TryGetBoolField(TEXT("hold_uses_attack_root"),bHoldUsesRoot);
            bool bRetToHome=false;Prof->TryGetBoolField(TEXT("attack_returns_to_home"),bRetToHome);
            const TSharedPtr<FJsonObject>* WindFitObj=nullptr;
            Prof->TryGetObjectField(TEXT("wind_stage_fit"),WindFitObj);

            TArray<FVector4> RawAtkRoot,TgtRoot;
            ParseCurve4(Prof,TEXT("attack_root_cm"),RawAtkRoot);
            ParseCurve4(Prof,TEXT("attack_target_root_cm"),TgtRoot);

            auto EvalBodyTime=[&](double Sec)->double
            {
                return BodyClock.IsEmpty()?AtkStart+Sec*AtkRate:SampleCurve2D(BodyClock,Sec,BodyClock.Last().Y);
            };

            for(const FChapterStageSetup& Setup:Setups)
            {
                for(int32 ActingSide=0;ActingSide<2;++ActingSide)
                {
                    const FVector HomeLeft=ActingSide==0?Setup.LeftLoc+(Setup.RightLoc-Setup.LeftLoc).GetSafeNormal2D()*HomeInset:Setup.LeftLoc;
                    const FVector HomeRight=ActingSide==1?Setup.RightLoc+(Setup.LeftLoc-Setup.RightLoc).GetSafeNormal2D()*HomeInset:Setup.RightLoc;
                    const FVector UHome=ActingSide==0?HomeLeft:HomeRight;
                    const FRotator UFacing=ActingSide==0?Setup.LeftRot:Setup.RightRot;
                    const FVector OHome=ActingSide==0?HomeRight:HomeLeft;
                    const FRotator OFacing=ActingSide==0?Setup.RightRot:Setup.LeftRot;

                    const FVector Dir2D=(OHome-UHome).GetSafeNormal2D();
                    FVector AtkPos=bStationary?UHome:OHome-Dir2D*AtkGap;
                    AtkPos.Z=UHome.Z;
                    AtkPos+=UFacing.RotateVector(FVector(AtkLat,0.,0.));

                    TArray<FVector4> FittedRoot=RawAtkRoot;
                    const FVector FwdRight=UFacing.RotateVector(FVector::RightVector);
                    double EndGap=0.;
                    if(Prof->TryGetNumberField(TEXT("attack_end_gap_cm"),EndGap))
                    {
                        if(!FDragonBattleMotion::FitForward(FittedRoot,FVector::DotProduct(OHome-AtkPos,FwdRight),EndGap))
                        {++StageFailures;continue;}
                    }
                    double MinGap=0.;
                    if(Prof->TryGetNumberField(TEXT("minimum_attack_gap_cm"),MinGap))
                    {
                        double LaunchSec=-1.,Muz=0.,Flt=0.;
                        const TSharedPtr<FJsonObject>* ProjObj=nullptr;
                        if(Prof->TryGetObjectField(TEXT("projectile_clearance"),ProjObj))
                        {
                            LaunchSec=(*ProjObj)->GetNumberField(TEXT("launch_seconds"));
                            Muz=(*ProjObj)->GetNumberField(TEXT("muzzle_forward_cm"));
                            Flt=(*ProjObj)->GetNumberField(TEXT("minimum_flight_cm"));
                        }
                        if(!FDragonBattleMotion::FitForwardWithin(FittedRoot,FVector::DotProduct(OHome-AtkPos,FwdRight),MinGap,LaunchSec,Muz,Flt))
                        {++StageFailures;continue;}
                    }

                    if(!FittedRoot.IsEmpty()&&TgtRoot.IsEmpty()&&!WindFitObj)
                    {
                        const double Available=FVector::DotProduct(OHome-AtkPos,FwdRight);
                        if(!FDragonBattleMotion::FitForwardWithin(FittedRoot,Available,FMath::Min(85.,Available*.5)))
                        {++StageFailures;continue;}
                    }
                    FDragonApproachMotion AppMotion=BaseApproach;
                    AppMotion.Distance=FVector::Dist2D(UHome,AtkPos);
                    const double AppDur=bStationary?0.:AppMotion.ChooseDuration();
                    AppMotion.Duration=AppDur;

                    for(int32 HitIdx=0;HitIdx<2;++HitIdx)
                    {
                        const bool bHit=HitIdx==0;
                        auto SampleAtkRoot=[&](double Sec)->FVector
                        {
                            FVector Local=FDragonBattleMotion::AttackOffset(FittedRoot,TgtRoot,Sec,bHit);
                            if(WindFitObj)
                            {
                                const double WGap=FVector::DotProduct(OHome-UHome,FwdRight);
                                Local.Y=FDragonWindStageMotion::Forward(
                                    Local.Y,
                                    (*WindFitObj)->GetNumberField(TEXT("source_gap_cm")),
                                    WGap,
                                    (*WindFitObj)->GetNumberField(TEXT("near_cm")),
                                    (*WindFitObj)->GetNumberField(TEXT("finish_gap_cm")),
                                    Sec>=(*WindFitObj)->GetNumberField(TEXT("return_start_seconds")));
                            }
                            if(Local.Y<0.&&bRetToHome&&!FittedRoot.IsEmpty()&&FittedRoot.Last().Z<-1.)
                            {
                                const FVector HomeDelta=UFacing.UnrotateVector(UHome-AtkPos);
                                const double Alpha=FMath::Clamp(Local.Y/double(FittedRoot.Last().Z),0.,1.);
                                Local.X=FMath::Lerp(Local.X,HomeDelta.X,Alpha);
                                Local.Y=HomeDelta.Y*Alpha;
                            }
                            return UFacing.RotateVector(Local);
                        };

                        const FVector AtkEndPos=AtkPos+SampleAtkRoot(bRootPres?AtkDur+(bHoldUsesRoot?RecHold:0.):EvalBodyTime(AtkDur));
                        const TArray<FVector4>& DefCurve=bHit?HeavyHurtCurve:EvadeCurve;
                        const double DefDur=bHit?HeavyHurtDur:EvadeDur;
                        const double TotalDur=AppDur+AtkDur+FMath::Max(BaseRec,Contacts.Last()+DefDur-AtkDur);

                        double LeaveHomeSec=Contacts[0];
                        if(bStationary)
                        {
                            const int32 ScanSteps=FMath::CeilToInt(Contacts[0]*24.);
                            for(int32 SIdx=0;SIdx<=ScanSteps;++SIdx)
                            {
                                const double Sec=FMath::Min(Contacts[0],SIdx/24.);
                                if(FVector::DotProduct(SampleAtkRoot(bRootPres?Sec:EvalBodyTime(Sec)),FwdRight)>150.)
                                {LeaveHomeSec=Sec;break;}
                            }
                        }

                        FDragonCameraMove Move;
                        Move.Form=FormId;
                        Move.Chapter=Setup.Chapter;
                        Move.bBoss=FDragonBattleCameraPolicy::IsBossForm(FormId);
                        Move.bEnemyActing=ActingSide==1;
                        Move.Start=0.f;
                        Move.FirstHit=float(AppDur+Contacts[0]);
                        Move.LastHit=float(AppDur+Contacts.Last());
                        Move.End=FMath::Max(Move.LastHit+12.f/24.f,float(TotalDur)-(TotalDur>=Move.LastHit+20.f/24.f?4.f/24.f:0.f));
                        FDragonBattleCameraPolicy::ResolvePhysicalTiming(bStationary,AppDur,Contacts[0],LeaveHomeSec,Move.Release,Move.bWindup);
                        Move.bTravel=true;
                        Move.Friendly=HomeLeft+FVector(0,0,90);
                        Move.Enemy=HomeRight+FVector(0,0,90);
                        if(bHit)
                        {
                            for(int32 BIdx=1;BIdx<BodyClock.Num();++BIdx)
                            {
                                const double DtS=BodyClock[BIdx].X-BodyClock[BIdx-1].X;
                                const double DyS=BodyClock[BIdx].Y-BodyClock[BIdx-1].Y;
                                if(DtS>.01&&DyS<=.05*DtS)
                                    Move.Pauses.Add(FVector2D(AppDur+BodyClock[BIdx-1].X,AppDur+BodyClock[BIdx].X));
                            }
                            if(Move.Pauses.IsEmpty()&&FormId==50&&Spec.Id!=TEXT("B")&&Spec.Id!=TEXT("b"))
                                Move.Pauses.Add(FVector2D(AppDur+79.f/24.f,AppDur+84.f/24.f));
                        }

                        CamPolicy.SetSeed(0x464432);
                        const TArray<float> GroupWeights=CamPolicy.Weights(Move);
                        TArray<EDragonCameraGroup> EligibleGroups;
                        for(int32 GIdx=0;GIdx<5;++GIdx)
                            if(GroupWeights[GIdx]>0.f)EligibleGroups.Add((EDragonCameraGroup)GIdx);

                        const FDragonCameraPose RawBasePose{Setup.CamBase.Location,Setup.CamBase.Rotation,Setup.CamBase.Focal};
                        const float BaseLeftU=FDragonBattleCameraPolicy::ScreenX(Move.Friendly,RawBasePose,Setup.CamBase.SensorWidth);
                        const float BaseRightU=FDragonBattleCameraPolicy::ScreenX(Move.Enemy,RawBasePose,Setup.CamBase.SensorWidth);
                        const float StageRootM=FMath::Clamp(FMath::Min3(.15f,BaseLeftU-1.e-4f,1.f-BaseRightU-1.e-4f),.04f,.15f);
                        const float StageBodyMX=FMath::Clamp(FMath::Min3(.08f,BaseLeftU-.06f,1.f-BaseRightU-.06f),.03f,.08f);
                        const float PostRootM=FMath::Clamp(FMath::Min(.05f,StageRootM),.02f,.05f);
                        const float PostBodyMX=FMath::Clamp(FMath::Min(.03f,StageBodyMX),.02f,.03f);
                        const FRotationMatrix StageBasis(RawBasePose.Rotation);

                        TArray<double> SampleTimes;
                        const int32 NumSteps=FMath::Max(2,FMath::CeilToInt(TotalDur*12.));
                        SampleTimes.Reserve(NumSteps+Contacts.Num()+4);
                        for(int32 TIdx=0;TIdx<=NumSteps;++TIdx)SampleTimes.Add(FMath::Min(TotalDur,TIdx/12.));
                        for(double CSec:Contacts)if(AppDur+CSec<=TotalDur)SampleTimes.Add(AppDur+CSec);
                        SampleTimes.Add(double(Move.End));
                        SampleTimes.Sort();

                        TArray<FVector> ActBodyPts;
                        for(int32 TIdx=0;TIdx<SampleTimes.Num();++TIdx)
                        {
                            const double TSec=SampleTimes[TIdx];
                            if(TIdx>0&&FMath::IsNearlyEqual(TSec,SampleTimes[TIdx-1],1.e-6))continue;

                            FVector UPos=UHome;
                            if(TSec<AppDur)UPos=FMath::Lerp(UHome,AtkPos,AppMotion.Progress(TSec));
                            else if(TSec<AppDur+AtkDur)
                            {
                                const double Ph=TSec-AppDur;
                                UPos=AtkPos+SampleAtkRoot(bRootPres?Ph:EvalBodyTime(Ph));
                            }
                            else
                            {
                                const double Rt=TSec-AppDur-AtkDur-RecHold;
                                if(Rt<0.)UPos=bHoldUsesRoot?AtkPos+SampleAtkRoot(TSec-AppDur):AtkEndPos;
                                else
                                {
                                    const double Prog=Rt>=RetDur?1.:SampleCurve2D(RetProg,Rt,1.);
                                    const double Lat=SampleCurve2D(RetLat,Rt,0.);
                                    UPos=FMath::Lerp(AtkEndPos,UHome,Prog)+UFacing.RotateVector(FVector(Lat,0.,0.));
                                }
                            }

                            const FVector TgtOff=(bHit&&!TgtRoot.IsEmpty()&&TSec>=AppDur)?UFacing.RotateVector(FDragonBattleMotion::Sample(TgtRoot,TSec-AppDur)):FVector::ZeroVector;
                            double LastCrossed=-1.;
                            for(double CSec:Contacts)if(TSec>=AppDur+CSec)LastCrossed=AppDur+CSec;
                            const FVector ReactOff=(LastCrossed>=0.&&(TSec-LastCrossed)<DefDur&&TgtRoot.IsEmpty())
                                ?OFacing.RotateVector(FDragonBattleMotion::Sample(DefCurve,TSec-LastCrossed))
                                :FVector::ZeroVector;
                            const FVector OPos=OHome+TgtOff+ReactOff;

                            const FVector LiveFriendly=(ActingSide==0?UPos:OPos)+FVector(0,0,90);
                            const FVector LiveEnemy=(ActingSide==0?OPos:UPos)+FVector(0,0,90);
                            FDragonCameraMove LiveMove=Move;
                            LiveMove.Friendly=LiveFriendly;
                            LiveMove.Enemy=LiveEnemy;

                            FDragonCameraPose StagePose=RawBasePose;
                            if(!FDragonBattleCameraPolicy::KeepCombatantsInFrame(StagePose,LiveMove,Setup.CamBase.SensorWidth,StageRootM))
                            {++StageFailures;continue;}

                            ActBodyPts.Reset();
                            const float TopM=ActingSide==1?.20f:.08f;
                            const float BotM=ActingSide==0?.20f:.08f;
                            if(PadCm>0.)
                            {
                                for(double ZOff:{0.,180.*ModelScale})
                                {
                                    const FVector BonePt=UPos+FVector(0,0,ZOff);
                                    for(double SX:{-1.,1.})for(double SY:{-1.,1.})
                                        ActBodyPts.Add(BonePt+PadCm*(SX*StageBasis.GetUnitAxis(EAxis::Y)+SY*StageBasis.GetUnitAxis(EAxis::Z)));
                                }
                                if(!FDragonBattleCameraPolicy::KeepPoseInFrame(StagePose,LiveMove,ActBodyPts,Setup.CamBase.SensorWidth,Setup.SensorHeight,StageBodyMX,TopM,BotM,StageRootM))
                                {++StageFailures;continue;}
                            }

                            const FDragonCameraBase StageBase{StagePose.Location,StagePose.Rotation,StagePose.Focal,Setup.CamBase.SensorWidth};
                            const float Tau=FDragonBattleCameraPolicy::CameraTime(float(TSec),Move.Pauses);
                            const float StTau=FDragonBattleCameraPolicy::CameraTime(Move.Start,Move.Pauses);
                            const float RelTau=FDragonBattleCameraPolicy::CameraTime(Move.Release,Move.Pauses);
                            const float EndTau=FDragonBattleCameraPolicy::CameraTime(Move.End,Move.Pauses);
                            const float CEnd=FMath::Max(FMath::Max(StTau+.0001f,RelTau-2.f/24.f)+.0001f,FMath::Min(EndTau,RelTau+14.f/24.f));

                            for(EDragonCameraGroup Grp:EligibleGroups)
                            {
                                ++TotalEvaluatedPoses;
                                FDragonCameraPose Pose=CamPolicy.Evaluate(Grp,Move,StageBase,float(TSec));
                                if(!FDragonBattleCameraPolicy::ClampDynamicPose(Pose,Grp,Move,float(TSec),LiveFriendly,LiveEnemy,ActBodyPts,ActBodyPts,Setup.CamBase.SensorWidth,Setup.SensorHeight,StageRootM,StageBodyMX))
                                {++ClampFailures;continue;}

                                if(FDragonBattleCameraPolicy::ScreenX(Move.Friendly,Pose,Setup.CamBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(Move.Enemy,Pose,Setup.CamBase.SensorWidth))
                                    ++AxisFlips;
                                if(Pose.Focal<StageBase.Focal-1.e-4f)
                                    ++ZoomOuts;

                                const float UFLive=FDragonBattleCameraPolicy::ScreenX(LiveFriendly,Pose,Setup.CamBase.SensorWidth);
                                const float UELive=FDragonBattleCameraPolicy::ScreenX(LiveEnemy,Pose,Setup.CamBase.SensorWidth);
                                if(UFLive>=UELive)
                                    ObservedPassThroughForms.Add(FormId);

                                const float UAct=ActingSide==0?UFLive:UELive;
                                const float UTgt=ActingSide==0?UELive:UFLive;
                                const bool bInCWindup=Grp==EDragonCameraGroup::Windup&&Move.bWindup&&Tau>StTau&&Tau<CEnd;
                                if(UAct<PostRootM-1.e-4f||UAct>1.f-PostRootM+1.e-4f||(!bInCWindup&&(UTgt<PostRootM-1.e-4f||UTgt>1.f-PostRootM+1.e-4f)))
                                    ++ViewportOob;

                                for(const FVector& BPt:ActBodyPts)
                                {
                                    const float BX=FDragonBattleCameraPolicy::ScreenX(BPt,Pose,Setup.CamBase.SensorWidth);
                                    const float BY=FDragonBattleCameraPolicy::ScreenY(BPt,Pose,Setup.SensorHeight);
                                    if(Grp==EDragonCameraGroup::Still)
                                    {
                                        if(BX<StageBodyMX-1.e-4f||BX>1.f-StageBodyMX+1.e-4f||BY<TopM-1.e-4f||BY>1.f-BotM+1.e-4f)
                                            ++BodyOob;
                                    }
                                    else if(BX<PostBodyMX-1.e-4f||BX>1.f-PostBodyMX+1.e-4f||BY<.03f-1.e-4f||BY>.97f+1.e-4f)
                                    {
                                        ++BodyOob;
                                    }
                                }

                                if(FMath::IsNearlyEqual(TSec,double(Move.End),1.e-5)&&UPos.Equals(UHome,.5)&&OPos.Equals(OHome,.5))
                                {
                                    if(!Pose.Location.Equals(StageBase.Location,.05)||!Pose.Rotation.Equals(StageBase.Rotation,1.e-3)||!FMath::IsNearlyEqual(Pose.Focal,StageBase.Focal,1.e-3f))
                                        ++EndReturnMismatches;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    TestEqual(TEXT("Zero live ScreenX pass-through crossovers across all 125 forms under Batch 149 forward-fit"),
              ObservedPassThroughForms.Num(),0);

    // 5. Exhaustive Spell & Skill cast_profiles Audit across all Spells/spell-*.json x 125 forms x 32 setups x 2 sides x eligible groups
    TArray<FString> SpellFiles;
    IFileManager::Get().FindFiles(SpellFiles,*(DataDir/TEXT("Spells/spell-*.json")),true,false);
    SpellFiles.Sort();
    TMap<int32,TSharedPtr<FJsonObject>> SpellsMap;
    for(const FString& SFile:SpellFiles)
    {
        FString SName=FPaths::GetBaseFilename(SFile);
        SName.RemoveFromStart(TEXT("spell-"));
        TSharedPtr<FJsonObject> SObj;
        if(LoadJsonFile(DataDir/TEXT("Spells")/SFile,SObj))
            SpellsMap.Add(FCString::Atoi(*SName),SObj);
    }
    TestTrue(TEXT("Global spells loaded for cast camera audit"),SpellsMap.Num()>=30);

    TSet<FString> SeenCastSignatures;
    int32 ValidatedCastBindings=0;
    for(int32 FormId:SortedFormIds)
    {
        const auto FormArt=FormsMap[FormId];
        const TSharedPtr<FJsonObject>* CastProfs=nullptr;
        if(!FormArt->TryGetObjectField(TEXT("cast_profiles"),CastProfs))continue;
        double PadCm=0.,ModelScale=1.,HomeInset=0.;
        FormArt->TryGetNumberField(TEXT("body_framing_padding_cm"),PadCm);
        FormArt->TryGetNumberField(TEXT("model_scale"),ModelScale);
        FormArt->TryGetNumberField(TEXT("home_inset_cm"),HomeInset);

        for(const auto& CPair:(*CastProfs)->Values)
        {
            const int32 SpellId=FCString::Atoi(*CPair.Key);
            if(!SpellsMap.Contains(SpellId)||(SpellId>=32&&SpellId<=35))continue;
            ++ValidatedCastBindings;
            const auto SDef=SpellsMap[SpellId];
            bool bSupport=false,bCasterOnly=false;
            SDef->TryGetBoolField(TEXT("support"),bSupport);
            SDef->TryGetBoolField(TEXT("caster_only"),bCasterOnly);
            if(bCasterOnly)continue;

            const auto CProf=CPair.Value->AsObject();
            TArray<FVector4> RawCastRoot;
            ParseCurve4(CProf,TEXT("root_cm"),RawCastRoot);
            double MinCastGap=0.;
            CProf->TryGetNumberField(TEXT("minimum_gap_cm"),MinCastGap);

            double MinCastY=0.,MaxCastY=0.;
            for(const FVector4& KeyPt:RawCastRoot){MinCastY=FMath::Min(MinCastY,double(KeyPt.Z));MaxCastY=FMath::Max(MaxCastY,double(KeyPt.Z));}
            const FString Sig=FString::Printf(TEXT("%d|%d|%.1f|%.1f|%.2f|%.1f|%.2f|%.2f"),
                SpellId,RawCastRoot.Num(),MinCastY,MaxCastY,MinCastGap,PadCm,ModelScale,HomeInset);
            if(SeenCastSignatures.Contains(Sig))continue;
            SeenCastSignatures.Add(Sig);

            const double Fps=SDef->GetNumberField(TEXT("fps"));
            const auto TL=SDef->GetObjectField(TEXT("timeline"));
            double CastStartFr=0.;TL->TryGetNumberField(TEXT("cast"),CastStartFr);
            const double CStart=CastStartFr/Fps;
            const double CRel=TL->GetNumberField(TEXT("release"))/Fps;
            double CHit=TL->GetNumberField(TEXT("hit"))/Fps;
            double CHitLast=CHit;
            double CHit2=0.;if(TL->TryGetNumberField(TEXT("hit2"),CHit2))CHitLast=FMath::Max(CHit,CHit2/Fps);
            const TArray<TSharedPtr<FJsonValue>>* VisHits=nullptr;
            if(TL->TryGetArrayField(TEXT("visual_hits"),VisHits)&&!VisHits->IsEmpty())
            {
                CHit=(*VisHits)[0]->AsNumber()/Fps;
                CHitLast=VisHits->Last()->AsNumber()/Fps;
            }
            const double RawCastEnd=FMath::Max(SDef->GetNumberField(TEXT("frames"))/Fps,CProf->GetNumberField(TEXT("body_end")));

            for(const FChapterStageSetup& Setup:Setups)
            {
                for(int32 ActingSide=0;ActingSide<2;++ActingSide)
                {
                    const FVector HomeLeft=ActingSide==0?Setup.LeftLoc+(Setup.RightLoc-Setup.LeftLoc).GetSafeNormal2D()*HomeInset:Setup.LeftLoc;
                    const FVector HomeRight=ActingSide==1?Setup.RightLoc+(Setup.LeftLoc-Setup.RightLoc).GetSafeNormal2D()*HomeInset:Setup.RightLoc;
                    const FVector UHome=ActingSide==0?HomeLeft:HomeRight;
                    const FRotator UFacing=ActingSide==0?Setup.LeftRot:Setup.RightRot;
                    const FVector OHome=ActingSide==0?HomeRight:HomeLeft;
                    const FRotator OFacing=ActingSide==0?Setup.RightRot:Setup.LeftRot;

                    TArray<FVector4> FittedCastRoot=RawCastRoot;
                    if(!FittedCastRoot.IsEmpty())
                    {
                        const double CastGap=FVector::DotProduct(OHome-UHome,UFacing.Quaternion().RotateVector(FVector::RightVector));
                        if(!FDragonBattleMotion::FitForwardWithin(FittedCastRoot,CastGap,MinCastGap))
                        {++StageFailures;continue;}
                    }

                    FDragonCameraMove CMove;
                    CMove.Form=FormId;CMove.Spell=SpellId;CMove.Chapter=Setup.Chapter;
                    CMove.bBoss=FDragonBattleCameraPolicy::IsBossForm(FormId);
                    CMove.bEnemyActing=ActingSide==1;
                    CMove.Start=float(CStart);CMove.Release=float(CRel);
                    CMove.FirstHit=float(CHit);CMove.LastHit=float(CHitLast);
                    CMove.End=FMath::Max(float(CHitLast)+16.f/24.f,float(RawCastEnd)-(RawCastEnd>=CHitLast+24.f/24.f?5.f/24.f:0.f));
                    CMove.bWindup=(CMove.Release-CMove.Start)>=8.f/24.f;
                    CMove.bTravel=!bSupport&&SpellId!=11&&SpellId!=12;
                    CMove.Friendly=HomeLeft+FVector(0,0,90);
                    CMove.Enemy=HomeRight+FVector(0,0,90);

                    CamPolicy.SetSeed(0x464432);
                    TArray<EDragonCameraGroup> CastGroups={EDragonCameraGroup::Still};
                    if(!bSupport)
                    {
                        const TArray<float> CW=CamPolicy.Weights(CMove);
                        CastGroups.Reset();
                        for(int32 GIdx=0;GIdx<5;++GIdx)if(CW[GIdx]>0.f)CastGroups.Add((EDragonCameraGroup)GIdx);
                    }

                    const FDragonCameraPose RawBasePose{Setup.CamBase.Location,Setup.CamBase.Rotation,Setup.CamBase.Focal};
                    const float BaseLeftU=FDragonBattleCameraPolicy::ScreenX(CMove.Friendly,RawBasePose,Setup.CamBase.SensorWidth);
                    const float BaseRightU=FDragonBattleCameraPolicy::ScreenX(CMove.Enemy,RawBasePose,Setup.CamBase.SensorWidth);
                    const float StageRootM=FMath::Clamp(FMath::Min3(.15f,BaseLeftU-1.e-4f,1.f-BaseRightU-1.e-4f),.04f,.15f);
                    const float StageBodyMX=FMath::Clamp(FMath::Min3(.08f,BaseLeftU-.06f,1.f-BaseRightU-.06f),.03f,.08f);
                    const FRotationMatrix StageBasis(RawBasePose.Rotation);

                    const int32 CSteps=FMath::Max(2,FMath::CeilToInt(RawCastEnd*6.));
                    TArray<FVector> CastBodyPts;
                    for(int32 CIdx=0;CIdx<=CSteps;++CIdx)
                    {
                        const double TSec=FMath::Min(RawCastEnd,CIdx/6.);
                        const FVector UPos=UHome+UFacing.Quaternion().RotateVector(FDragonBattleMotion::Sample(FittedCastRoot,TSec));
                        const FVector OPos=OHome+((!bSupport&&TSec>=CHitLast&&(TSec-CHitLast)<HeavyHurtDur)
                            ?OFacing.RotateVector(FDragonBattleMotion::Sample(HeavyHurtCurve,TSec-CHitLast))
                            :FVector::ZeroVector);
                        const FVector LiveFriendly=(ActingSide==0?UPos:OPos)+FVector(0,0,90);
                        const FVector LiveEnemy=(ActingSide==0?OPos:UPos)+FVector(0,0,90);
                        FDragonCameraMove LiveMove=CMove;
                        LiveMove.Friendly=LiveFriendly;LiveMove.Enemy=LiveEnemy;

                        FDragonCameraPose StagePose=RawBasePose;
                        if(!FDragonBattleCameraPolicy::KeepCombatantsInFrame(StagePose,LiveMove,Setup.CamBase.SensorWidth,StageRootM))
                        {++StageFailures;continue;}
                        CastBodyPts.Reset();
                        if(PadCm>0.)
                        {
                            for(double ZOff:{0.,180.*ModelScale})
                            {
                                const FVector BonePt=UPos+FVector(0,0,ZOff);
                                for(double SX:{-1.,1.})for(double SY:{-1.,1.})
                                    CastBodyPts.Add(BonePt+PadCm*(SX*StageBasis.GetUnitAxis(EAxis::Y)+SY*StageBasis.GetUnitAxis(EAxis::Z)));
                            }
                            if(!FDragonBattleCameraPolicy::KeepPoseInFrame(StagePose,LiveMove,CastBodyPts,Setup.CamBase.SensorWidth,Setup.SensorHeight,StageBodyMX,ActingSide==1?.20f:.08f,ActingSide==0?.20f:.08f,StageRootM))
                            {++StageFailures;continue;}
                        }
                        const FDragonCameraBase StageBase{StagePose.Location,StagePose.Rotation,StagePose.Focal,Setup.CamBase.SensorWidth};
                        for(EDragonCameraGroup Grp:CastGroups)
                        {
                            ++TotalEvaluatedPoses;
                            FDragonCameraPose Pose=bSupport?StagePose:CamPolicy.Evaluate(Grp,CMove,StageBase,float(TSec));
                            if(!bSupport&&!FDragonBattleCameraPolicy::ClampDynamicPose(Pose,Grp,CMove,float(TSec),LiveFriendly,LiveEnemy,CastBodyPts,CastBodyPts,Setup.CamBase.SensorWidth,Setup.SensorHeight,StageRootM,StageBodyMX))
                            {++ClampFailures;continue;}
                            if(FDragonBattleCameraPolicy::ScreenX(CMove.Friendly,Pose,Setup.CamBase.SensorWidth)>=FDragonBattleCameraPolicy::ScreenX(CMove.Enemy,Pose,Setup.CamBase.SensorWidth))
                                ++AxisFlips;
                        }
                    }
                }
            }
        }
    }

    TestTrue(TEXT("Validated cast_profiles bindings across all forms"),ValidatedCastBindings>400);
    TestTrue(TEXT("Evaluated >1,000,000 frame poses across 125 forms + spells x 30 chapters x 5 groups"),TotalEvaluatedPoses>1000000);
    TestEqual(TEXT("Zero StageBase framing failures across all 125 forms & spells"),StageFailures,0);
    TestEqual(TEXT("Zero ClampDynamicPose failures across all 125 forms & spells"),ClampFailures,0);
    TestEqual(TEXT("Zero 180-degree camp-axis flips across all 125 forms & spells"),AxisFlips,0);
    TestEqual(TEXT("Zero camera zoom-outs wider than StageBase"),ZoomOuts,0);
    TestEqual(TEXT("Zero off-screen combatant roots across all 125 forms, 30 chapters, 5 groups & both sides"),ViewportOob,0);
    TestEqual(TEXT("Zero off-screen or HUD-overlapping padded bodies across all 125 forms"),BodyOob,0);
    TestEqual(TEXT("Exact camera return to StageBase/CAM_Game at action end"),EndReturnMismatches,0);
    return true;
}
#endif
