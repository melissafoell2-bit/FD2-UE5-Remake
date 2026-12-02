#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "RockMapTimeline.h"
#include "RockPresentation.h"
#include "DragonSfx.h"
#include "StormSpellGeometry.h"
namespace {
TSharedPtr<FJsonObject> LoadRockJson(const FString& Path)
{FString S;TSharedPtr<FJsonObject> D;if(FFileHelper::LoadFileToString(S,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S),D);return D;}
TArray<FDragonRockMoment> RockRows(int32 Count)
{TArray<FDragonRockMoment> Rows;for(int32 X=-5;X<=5;++X)for(int32 Y=-5;Y<=5;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=5&&Rows.Num()<Count){FDragonRockMoment M;M.Slot=Rows.Num();M.Tile={X,Y};M.Position=FVector(X*100,Y*100,0);M.bMiss=M.Slot%2==0;Rows.Add(M);}return Rows;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRockTimelineTest,"DragonSwords.Presentation.RockNativeCounts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRockTimelineTest::RunTest(const FString&)
{
    auto Native=LoadRockJson(FPaths::ProjectDir()/TEXT("Tests/Presentation/rock124-native-curves.json"));if(!TestTrue(TEXT("Accepted source controls available"),Native.IsValid()))return false;
    for(int32 N=1;N<=61;++N)
    {
        auto Rows=RockRows(N);FDragonRockMapTimeline T;TestTrue(TEXT("Actual receipt count supported"),T.Build(Rows));
        const auto C=Native->GetObjectField(TEXT("controls_by_count"))->GetObjectField(FString::FromInt(N));
        TestEqual(TEXT("Native count duration"),T.Frames,C->GetNumberField(TEXT("frames")));
        for(int32 I=0;I<N;++I)
        {TestEqual(TEXT("Native eruption frame"),T.Recipients[I].Hit,C->GetArrayField(TEXT("erupt"))[I]->AsNumber());TestEqual(TEXT("Native number frame"),T.Recipients[I].Number,C->GetArrayField(TEXT("number"))[I]->AsNumber());}
        for(const auto& R:Rows)TestTrue(TEXT("MISS recipients remain present"),T.Find(R.Slot)&&T.Find(R.Slot)->bMiss==R.bMiss);
    }
    FDragonRockMapTimeline T;auto Rows=RockRows(3);Rows[1].Tile=Rows[0].Tile;TestFalse(TEXT("Duplicate cells rejected"),T.Build(Rows));
    TestFalse(TEXT("No effect with no original targets"),T.Build({}));
    Rows=RockRows(61);const auto Duplicate=Rows[0];Rows.Add(Duplicate);TestFalse(TEXT("Cannot exceed original61-cell diamond"),T.Build(Rows));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRockTrajectoryTest,"DragonSwords.Presentation.RockGroundTrajectories",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRockTrajectoryTest::RunTest(const FString&)
{
    auto Native=LoadRockJson(FPaths::ProjectDir()/TEXT("Tests/Presentation/rock124-native-curves.json"));if(!Native)return false;
    const auto S=Native->GetObjectField(TEXT("visual_bank"))->GetArrayField(TEXT("recipients"))[0]->AsObject()->GetArrayField(TEXT("rocks"))[0]->AsObject();
    const FVector Start=DragonStorm::V(S,TEXT("position")),V=DragonStorm::V(S,TEXT("velocity"));
    auto Ground=[](const FVector&){return 4.;};auto K=DragonRock::Rock(S,FVector::ZeroVector,40,167,50,Ground);
    TestTrue(TEXT("Original pre-birth hidden sample"),K[0].Frame==39&&K[0].Scale.Equals(FVector(.001),1e-6));
    TestTrue(TEXT("First position precedes integration"),K[1].Position.Equals(Start,1e-8));
    const FVector Expected=Start+V/24.-FVector(0,0,980./(24*24));TestTrue(TEXT("Native semi-implicit24Hz integration"),K[2].Position.Equals(Expected,1e-8));
    TestTrue(TEXT("Fractional frames interpolate native keys"),DragonRock::Sample(K,40.5).GetLocation().Equals((K[1].Position+K[2].Position)*.5,1e-8));
    bool Bounced=false,Settled=false;
    for(int32 I=3;I<K.Num()-20;++I)
    {
        const double DZ=K[I].Position.Z-K[I-1].Position.Z,Prev=K[I-1].Position.Z-K[I-2].Position.Z;
        if(Prev<-.001&&DZ>.001)Bounced=true;
        if(K[I].Euler.Equals(K[I-1].Euler)&&K[I].Position.Equals(K[I-1].Position))Settled=true;
    }
    TestTrue(TEXT("Accepted first downward contact bounces"),Bounced);TestTrue(TEXT("Landed rock stops both translation and spin"),Settled);
    TestTrue(TEXT("Actual new terrain changes the trajectory"),!DragonRock::Rock(S,FVector::ZeroVector,40,167,50,[](const FVector&){return 30.;})[1].Position.Equals(K[1].Position));
    TestTrue(TEXT("Sink tail preserves tiny positive native scale"),K.Last().Scale.X>0&&K.Last().Scale.X<.001);
    TestEqual(TEXT("MISS burst left of negative nativeX"),DragonRock::MissOffset({-1,0}).X,-55.);
    TestEqual(TEXT("MISS burst right at nativeXzero"),DragonRock::MissOffset({0,2}).X,55.);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRockAudioTest,"DragonSwords.Audio.RockNativeBanks",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRockAudioTest::RunTest(const FString&)
{
    const auto Data=LoadRockJson(FPaths::ProjectContentDir()/TEXT("Remake/Data/combat-audio.json"));if(!Data)return false;
    for(int32 N:{1,3,10,13,61})
    {
        const int32 Bank=N<=3?3:10;const auto D=Data->GetObjectField(TEXT("spells"))->GetObjectField(Bank==3?TEXT("10b"):TEXT("10m"));
        TArray<FDragonSfxCue> Source,Out;for(const auto& V:D->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        FDragonRockMapTimeline T;T.Build(RockRows(N));FString Error;TestTrue(TEXT("Count-adapted actual sound bank"),DragonRockMapCues(T,Source,-1,Out,Error));
        TestEqual(TEXT("Two common plus two per original target"),Out.Num(),2+2*N);
        TestTrue(TEXT("Rumble tail follows last actual eruption"),FMath::Abs(Out[1].Cut-(T.Last+12)/24.)<1e-7);
        TSet<int32> Keys;for(const auto& C:Out){TestFalse(TEXT("No duplicate audio keys"),Keys.Contains(C.Key));Keys.Add(C.Key);}
        for(int32 I=0;I<N;++I)for(int32 J=0;J<2;++J)
        {
            const auto& A=Out[2+2*I+J];const auto& B=Source[2+2*(I%Bank)+J];
            TestEqual(TEXT("Accepted sample reused"),A.Asset,B.Asset);TestEqual(TEXT("Original gain is applied once"),A.Gain,B.Gain);
            TestEqual(TEXT("No sample stretch"),A.Pitch,B.Pitch);
            if(N==Bank)TestTrue(TEXT("Native3/10 audible onset unchanged"),FMath::Abs(A.Start-B.Start)<1e-12);
        }
    }
    return true;
}
#endif
