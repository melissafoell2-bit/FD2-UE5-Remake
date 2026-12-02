#if WITH_DEV_AUTOMATION_TESTS
#include "StormSpellGeometry.h"
#include "FixedMapFraming.h"
#include "SpellPresentationHolds.h"
#include "TeleportNativeCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonStormSourceTest,"DragonSwords.Presentation.StormNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonStormSourceTest::RunTest(const FString&)
{
    FString Text,Error;TSharedPtr<FJsonObject> Data;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Presentation/storm120-native-curves.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data))
    {AddError(TEXT("Missing native GS06 reference"));return false;}
    auto All=Data->GetObjectField(TEXT("material_curves"));for(const auto& P:Data->GetObjectField(TEXT("environment_curves"))->Values)All->SetField(P.Key,P.Value);
    int32 Count=0;
    for(const auto& P:All->Values)
    {
        FDragonTeleportNativeCurve C;const auto R=P.Value->AsObject();if(!C.Read(R,Error)){AddError(Error);return false;}
        const auto& Samples=R->GetArrayField(TEXT("native_samples"));const double Rate=R->GetNumberField(TEXT("sample_fps"));
        for(int32 I=0;I<Samples.Num();++I)
        {
            const double E=Samples[I]->AsNumber();++Count;
            if(FMath::Abs(C.AtFrame(I*24/Rate)-E)>FMath::Max(.0001,FMath::Abs(E)*.000002))
            {AddError(FString(TEXT("GS06 native curve mismatch: "))+FString(*P.Key));return false;}
        }
    }
    TestTrue(TEXT("Both sequences and environment sampled independently"),Count>15000);
    TestEqual(TEXT("All original diamond-two cells have presentations"),Data->GetObjectField(TEXT("map_bodies"))->Values.Num(),13);
    auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("fps"),24);D->SetArrayField(TEXT("pose_holds"),Data->GetArrayField(TEXT("holds")));
    TestTrue(TEXT("Accepted final heavy reaction hold"),DragonValidateSpellHolds(D));
    TestTrue(TEXT("117 game pose held through film120"),FMath::Abs(DragonSpellPoseSeconds(D,120/24.)-(117+.003)/24)<1e-8);
    TestTrue(TEXT("Caster cast is already over before this hold"),DragonSpellPoseSeconds(D,120/24.)>88/24.);
    // Nonuniform scale is the exact case that breaks inverse-product rebasing.
    for(int32 I=0;I<40;++I)
    {
        FTransform N(FRotator(23+I,68-I,71).Quaternion(),FVector(335,220,180),FVector(.01+I*.09,1,.001+I*.02));
        const FVector A(800-I,240+I,170),B(-30+I*2,-440+I,60+I*3);
        const FTransform Wanted=DragonStorm::Line(A,B,FVector(0,-900,240),.21),Actual=N*DragonStorm::Parent(N,Wanted);
        TestTrue(TEXT("Native relative line keeps exact world start"),FVector::Distance(Actual.GetLocation(),A)<1e-7);
        TestTrue(TEXT("Native relative line keeps exact world end"),FVector::Distance(DragonStorm::End(Actual),B)<1e-7);
    }
    // Actual SceneComponent setters, not only FTransform algebra: the native
    // pole conversion otherwise introduces millimetre-scale anchor drift.
    auto* Anchor=NewObject<USceneComponent>();auto* Child=NewObject<USceneComponent>();
    Child->SetupAttachment(Anchor);
    const FTransform Native(FRotator(-25,95,-91).Quaternion(),FVector(332,2,127),FVector(.063,1,.082));
    Child->SetRelativeTransform(Native);
    for(double Pitch:{89.95,-89.95,90.,-90.,89.99,-89.99})
    {
        const FTransform Parent(FRotator(Pitch,41,73).Quaternion(),FVector(-650,30,10),FVector(1.5,1,1));
        const FTransform Wanted=Native*Parent;
        DragonStorm::ApplyParent(Anchor,Native,Wanted);Child->UpdateComponentToWorld();
        const FTransform Actual=Child->GetComponentTransform();
        TestTrue(TEXT("Near-pole component preserves actual start"),FVector::Distance(Actual.GetLocation(),Wanted.GetLocation())<1e-7);
        TestTrue(TEXT("Near-pole component preserves actual end"),FVector::Distance(DragonStorm::End(Actual),DragonStorm::End(Wanted))<1e-7);
    }
    const double Pitch=FMath::DegreesToRadians(55.),TanX=FMath::Tan(FMath::DegreesToRadians(21.)),TanY=TanX/(16./9.);
    const FVector Forward(0,FMath::Cos(Pitch),-FMath::Sin(Pitch)),Right(-1,0,0),Up(0,FMath::Sin(Pitch),FMath::Cos(Pitch));
    FVector Camera(0,-1061.1164,1535.4313);
    const TArray<FVector> Points={FVector(-335,-450,-20),FVector(335,-200,530),FVector(-135,50,350),FVector(135,-250,350)};
    TestTrue(TEXT("Individual mixed-height units admit fixed camera pan"),DragonFitFixedMap(Points,Camera,Forward,Right,Up,TanX,TanY));
    TestEqual(TEXT("Map fit never changes camera height"),Camera.Z,1535.4313);
    for(const FVector& P:Points)
    {
        const FVector Delta=P-Camera;const double Depth=FVector::DotProduct(Delta,Forward);
        TestTrue(TEXT("Fixed angle/lens keeps each real point inside"),Depth>0&&FMath::Abs(FVector::DotProduct(Delta,Right))<=.9*TanX*Depth+.00001&&FMath::Abs(FVector::DotProduct(Delta,Up))<=.9*TanY*Depth+.00001);
    }
    auto TooLarge=Points;TooLarge[1].Y=50;
    TestFalse(TEXT("Impossible fixed projection is not silently zoomed"),DragonFitFixedMap(TooLarge,Camera,Forward,Right,Up,TanX,TanY));
    return true;
}
#endif
