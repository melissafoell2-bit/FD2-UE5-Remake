#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "FissurePresentation.h"
#include "StormSpellGeometry.h"

namespace {
TSharedPtr<FJsonObject> FissureOracle(const TCHAR* Name)
{
    FString Text;TSharedPtr<FJsonObject> Data;
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Presentation")/Name)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data);
    return Data;
}
bool CheckFissureSamples(FAutomationTestBase& Test,const TArray<DragonRock::FSample>& Keys,
    const TSharedPtr<FJsonObject>& Expected,double ConstantScale=0.)
{
    const auto& Frames=Expected->GetArrayField(TEXT("frame"));
    if(!Test.TestEqual(TEXT("Original key count including settled-key reduction"),Keys.Num(),Frames.Num()))return false;
    for(int32 I=0;I<Keys.Num();++I)
    {
        const auto& K=Keys[I];const FVector P=DragonStorm::V(Expected->GetArrayField(TEXT("position"))[I]->AsArray());
        if(!Test.TestEqual(TEXT("Original sample frame"),K.Frame,Frames[I]->AsNumber())||
           !Test.TestTrue(TEXT("Original Python position"),K.Position.Equals(P,1.e-6)))return false;
        if(Expected->HasField(TEXT("rotation")))
        {
            const FVector R=DragonStorm::V(Expected->GetArrayField(TEXT("rotation"))[I]->AsArray());
            if(!Test.TestTrue(TEXT("Native float rotation channels"),K.Euler.Equals(FVector(float(R.X),float(R.Y),float(R.Z)),1.e-4)))return false;
        }
        const double Scale=Expected->HasField(TEXT("scale"))?Expected->GetArrayField(TEXT("scale"))[I]->AsNumber():ConstantScale;
        if(Scale>0&&!Test.TestTrue(TEXT("Native float scale channels"),K.Scale.Equals(FVector(float(Scale)),1.e-7)))return false;
    }
    return true;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFissureMotionTest,"DragonSwords.Presentation.FissureSourceMotion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFissureMotionTest::RunTest(const FString&)
{
    const auto Pebbles=FissureOracle(TEXT("fissure126-pebble-oracle.json"));
    const auto Bodies=FissureOracle(TEXT("fissure126-body-spike-oracle.json"));
    if(!TestTrue(TEXT("Independent accepted source oracles available"),Pebbles.IsValid()&&Bodies.IsValid()))return false;
    for(const auto& V:Pebbles->GetArrayField(TEXT("cases")))
    {
        const auto C=V->AsObject();const FString Terrain=C->GetStringField(TEXT("terrain"));
        auto Ground=[&](const FVector& P){return Terrain==TEXT("flat")?4.:Terrain==TEXT("slope")?4.+P.X*.12-P.Y*.08:4.+(P.X>=36.?18.:0.);};
        TArray<DragonQuake::FImpulse> Events;
        for(const auto& E:C->GetArrayField(TEXT("events")))
        {const auto& A=E->AsArray();const auto& H=A[2]->AsArray();Events.Add({int32(A[0]->AsNumber()),A[1]->AsNumber(),FVector(H[0]->AsNumber(),H[1]->AsNumber(),0)});}
        double Scale=0.;C->TryGetNumberField(TEXT("explicit_scale"),Scale);
        const auto Keys=DragonQuake::Pebble(C->GetNumberField(TEXT("diameter")),C->GetNumberField(TEXT("extent")),
            DragonStorm::V(C,TEXT("position")),Events,C->GetIntegerField(TEXT("seed")),C->GetIntegerField(TEXT("start")),
            C->GetIntegerField(TEXT("end")),C->GetNumberField(TEXT("initial_height")),Ground,Scale,true);
        if(!CheckFissureSamples(*this,Keys,C->GetObjectField(TEXT("expected"))))return false;
    }
    for(const auto& V:Bodies->GetArrayField(TEXT("body_cases")))
    {
        const auto C=V->AsObject();
        const auto Keys=DragonFissure::Body(C->GetIntegerField(TEXT("seed")),DragonStorm::V(C,TEXT("home")),
            DragonStorm::V(C,TEXT("caster")),DragonStorm::V(C,TEXT("burst")),C->GetBoolField(TEXT("miss")),
            C->GetIntegerField(TEXT("hit")),C->GetIntegerField(TEXT("end")));
        if(!CheckFissureSamples(*this,Keys,C->GetObjectField(TEXT("expected")),1.))return false;
    }
    for(const auto& V:Bodies->GetArrayField(TEXT("spike_cases")))
    {
        const auto C=V->AsObject();const double GroundZ=C->GetNumberField(TEXT("ground"));
        const double Scale=C->GetNumberField(TEXT("scale"));
        const auto Keys=DragonFissure::Spike(DragonStorm::V(C,TEXT("position")),Scale,C->GetNumberField(TEXT("lean")),
            C->GetNumberField(TEXT("roll")),C->GetNumberField(TEXT("yaw")),C->GetIntegerField(TEXT("start")),
            C->GetIntegerField(TEXT("hit")),C->GetIntegerField(TEXT("hold")),C->GetIntegerField(TEXT("sink")),
            C->GetIntegerField(TEXT("end")),[&](const FVector&){return GroundZ;});
        if(!CheckFissureSamples(*this,Keys,C->GetObjectField(TEXT("expected")),Scale))return false;
    }
    return true;
}
#endif
