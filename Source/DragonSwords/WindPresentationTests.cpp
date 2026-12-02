#if WITH_DEV_AUTOMATION_TESTS
#include "AuthoredScalarCurve.h"
#include "WindStageMotion.h"
#include "BattleCameraPolicy.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
TSharedPtr<FJsonObject> WindEvidence(const TCHAR* Path)
{
    FString Text;TSharedPtr<FJsonObject> O;
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("work")/Path)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);
    return O;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSourceCubicTest,"DragonSwords.Presentation.SourceCubicControls",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSourceCubicTest::RunTest(const FString&)
{
    const auto D=WindEvidence(TEXT("wind-action-adapter/cubic-curve-oracle85.json"));
    if(!TestTrue(TEXT("Independent accepted UE channel evaluations exist"),D.IsValid()))return false;
    for(const auto& Pair:D->GetObjectField(TEXT("curves"))->Values)
    {
        const auto C=Pair.Value->AsObject();const auto& Keys=C->GetArrayField(TEXT("keys"));const auto& Values=C->GetArrayField(TEXT("oracle"));double Maximum=0;
        for(int32 I=0;I<Values.Num();++I)
            Maximum=FMath::Max(Maximum,FMath::Abs(FDragonAuthoredScalarCurve::Sample(Keys,I/4.)-Values[I]->AsNumber()));
        TestTrue(*FString::Printf(TEXT("%s matches all native 96 Hz samples"),*Pair.Key),Maximum<1.e-6);
    }
    TArray<TSharedPtr<FJsonValue>> Linear;
    for(const FVector2D P:{FVector2D(0,2),FVector2D(2,6)})
        Linear.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(P.X),MakeShared<FJsonValueNumber>(P.Y)}));
    TestEqual(TEXT("Existing pair curves remain linear"),FDragonAuthoredScalarCurve::Sample(Linear,.75),3.5);
    TestEqual(TEXT("No pre-key extrapolation"),FDragonAuthoredScalarCurve::Sample(Linear,-1),2.);
    TestEqual(TEXT("No post-key extrapolation"),FDragonAuthoredScalarCurve::Sample(Linear,3),6.);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonWindStageTest,"DragonSwords.Presentation.WindStageAndCampOrder",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonWindStageTest::RunTest(const FString&)
{
    const auto D=WindEvidence(TEXT("character-import-wind/showcase-trajectories.json"));
    if(!TestTrue(TEXT("Accepted scene trajectory exists"),D.IsValid()))return false;
    FDragonBattleCameraPolicy Policy;FString Error;
    if(!TestTrue(TEXT("Read CC camera policy"),Policy.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),Error)))return false;
    const FVector SourceHome(-164.67955112457275,-6.226791813969612,0);
    const FQuat SourceRotation=FRotator(0,-91.95606622993226,0).Quaternion();
    bool Ordered=true,Framed=true,OwnSide=true;int32 Samples=0;
    for(double Gap:{410.,550.,800.})
    {
        TestTrue(TEXT("Near pose remains 130 cm in front"),FMath::IsNearlyEqual(FDragonWindStageMotion::Forward(420,550,Gap,130,240),Gap-130,1.e-8));
        TestTrue(TEXT("Finish remains 240 cm on the acting side"),FMath::IsNearlyEqual(FDragonWindStageMotion::Forward(790,550,Gap,130,240),Gap-240,1.e-8));
        TestTrue(TEXT("Return endpoint is home"),FMath::IsNearlyZero(FDragonWindStageMotion::Forward(0,550,Gap,130,240),1.e-8));
        for(double StageYaw:{0.,37.,180.})for(int32 Enemy=0;Enemy<2;++Enemy)for(int32 Group=0;Group<5;++Group)
        {
            const FQuat Stage=FRotator(0,StageYaw,0).Quaternion(),Facing=FRotator(0,Enemy?90.:-90.,0).Quaternion();
            FDragonCameraBase Base;Base.Location=Stage.RotateVector(FVector(0,1000,210));Base.Rotation=FRotator(-5,-90+StageYaw,0);
            FDragonCameraMove M;M.Form=124;M.bEnemyActing=Enemy;M.bWindup=true;M.bTravel=false;M.End=6.875;M.FirstHit=.912333;M.LastHit=2.095083;
            for(const auto& Value:D->GetArrayField(TEXT("samples")))
            {
                const auto V=Value->AsObject();const double F=V->GetNumberField(TEXT("frame"));if(F<48||F>168.8)continue;
                const auto& C=V->GetArrayField(TEXT("caster"));
                FVector Local=SourceRotation.UnrotateVector(FVector(C[0]->AsNumber(),C[1]->AsNumber(),0)-SourceHome);
                Local.Y=FDragonWindStageMotion::Forward(Local.Y,550,Gap,130,240,F>=149);
                OwnSide&=Local.Y<=Gap-130+.001;
                const FVector Home(Enemy?Gap/2:-Gap/2,0,90),Other(-Home.X,0,90);
                const FVector Actor=Stage.RotateVector(Home+Facing.RotateVector(Local)),Target=Stage.RotateVector(Other);
                M.Friendly=Enemy?Target:Actor;M.Enemy=Enemy?Actor:Target;
                const auto B=Base;
                auto Pose=Policy.Evaluate((EDragonCameraGroup)Group,M,B,(F-48)/24);
                FDragonBattleCameraPolicy::KeepCombatantsInFrame(Pose,M,B.SensorWidth);
                const float L=Policy.ScreenX(M.Friendly,Pose,B.SensorWidth),R=Policy.ScreenX(M.Enemy,Pose,B.SensorWidth);
                Ordered&=L<R;Framed&=L>=.15-1.e-5&&R<=.85+1.e-5;
                ++Samples;
            }
            M.bMap=true;auto Map=Policy.Evaluate(EDragonCameraGroup::Orbit,M,Base,1.);
            TestTrue(TEXT("Map transform unchanged"),Map.Location.Equals(Base.Location)&&Map.Rotation.Equals(Base.Rotation));
        }
    }
    TestTrue(TEXT("Every sampled allegiance remains on its required side"),Ordered);
    TestTrue(TEXT("Both actor anchors stay inside the view"),Framed);
    TestTrue(TEXT("No phase crosses the opponent"),OwnSide);
    TestTrue(TEXT("Full source trajectory is exercised"),Samples>30000);
    return true;
}
#endif
