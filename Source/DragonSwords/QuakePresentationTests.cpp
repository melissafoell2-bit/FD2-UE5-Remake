#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "QuakePresentation.h"
#include "RockMapTimeline.h"
#include "DragonSfx.h"
#include "StormSpellGeometry.h"
namespace {
TSharedPtr<FJsonObject> LoadQuakeJson(const FString& Path)
{FString S;TSharedPtr<FJsonObject> D;if(FFileHelper::LoadFileToString(S,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S),D);return D;}
TArray<FDragonRockMoment> QuakeRows(int32 Count)
{
    TArray<FDragonRockMoment> Rows;
    for(int32 X=-7;X<=7;++X)for(int32 Y=-7;Y<=7;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=7&&Rows.Num()<Count)
    {FDragonRockMoment M;M.Slot=Rows.Num();M.Tile={X,Y};M.Position=FVector(X*100,Y*100,0);M.bMiss=M.Slot%2==0;Rows.Add(M);}
    return Rows;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuakePebbleTest,"DragonSwords.Presentation.QuakeSourcePebbles",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FQuakePebbleTest::RunTest(const FString&)
{
    auto Oracle=LoadQuakeJson(FPaths::ProjectDir()/TEXT("Tests/Presentation/quake125-pebble-oracle.json"));
    if(!TestTrue(TEXT("Independent accepted Python function oracle available"),Oracle.IsValid()))return false;
    int32 Samples=0;
    for(const auto& V:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto C=V->AsObject();const FString Terrain=C->GetStringField(TEXT("terrain"));
        auto Ground=[&](const FVector& P)
        {return Terrain==TEXT("flat")?4.:Terrain==TEXT("slope")?4.+P.X*.12-P.Y*.08:4.+(P.X>=36.?18.:0.);};
        TArray<DragonQuake::FImpulse> Events;
        for(const auto& E:C->GetArrayField(TEXT("events")))
        {const auto& A=E->AsArray();const auto& H=A[2]->AsArray();Events.Add({int32(A[0]->AsNumber()),A[1]->AsNumber(),FVector(H[0]->AsNumber(),H[1]->AsNumber(),0)});}
        const auto Keys=DragonQuake::Pebble(C->GetNumberField(TEXT("diameter")),C->GetNumberField(TEXT("extent")),
            DragonStorm::V(C,TEXT("position")),Events,C->GetIntegerField(TEXT("seed")),C->GetIntegerField(TEXT("start")),
            C->GetIntegerField(TEXT("end")),C->GetNumberField(TEXT("initial_height")),Ground);
        const auto Expected=C->GetObjectField(TEXT("expected"));const auto& Frames=Expected->GetArrayField(TEXT("frame"));
        if(!TestEqual(TEXT("All original hidden/birth/bounce/sink samples retained"),Keys.Num(),Frames.Num()))return false;
        for(int32 I=0;I<Keys.Num();++I)
        {
            const auto& K=Keys[I];TestEqual(TEXT("CC sample frame"),K.Frame,Frames[I]->AsNumber());
            const FVector P=DragonStorm::V(Expected->GetArrayField(TEXT("position"))[I]->AsArray());
            const FVector R=DragonStorm::V(Expected->GetArrayField(TEXT("rotation"))[I]->AsArray());
            const double S=Expected->GetArrayField(TEXT("scale"))[I]->AsNumber();
            if(!TestTrue(TEXT("Python/native position"),K.Position.Equals(P,1.e-6))||
               !TestTrue(TEXT("Native float rotation channels"),K.Euler.Equals(FVector(float(R.X),float(R.Y),float(R.Z)),1.e-4))||
               !TestTrue(TEXT("Native float scale channel"),K.Scale.Equals(FVector(float(S)),1.e-7)))return false;
            ++Samples;
        }
    }
    TestEqual(TEXT("All independent terrain and multi-impulse samples checked"),Samples,Oracle->GetIntegerField(TEXT("sample_count")));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuakeTimelineTest,"DragonSwords.Presentation.QuakeNativeCounts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FQuakeTimelineTest::RunTest(const FString&)
{
    auto Native=LoadQuakeJson(FPaths::ProjectDir()/TEXT("Tests/Presentation/quake125-native-controls.json"));
    if(!TestTrue(TEXT("Native GS11 controls available"),Native.IsValid()))return false;
    for(int32 N=1;N<=113;++N)
    {
        FDragonRockMapTimeline T;TestTrue(TEXT("Original seven-radius receipt capacity"),T.Build(QuakeRows(N),11));
        const auto C=Native->GetObjectField(TEXT("controls_by_count"))->GetObjectField(FString::FromInt(N));
        TestEqual(TEXT("GS11 native duration"),T.Frames,C->GetNumberField(TEXT("frames")));
        for(int32 I=0;I<N;++I)
        {TestEqual(TEXT("Native eruption frame"),T.Recipients[I].Hit,C->GetArrayField(TEXT("erupt"))[I]->AsNumber());TestEqual(TEXT("Native number frame"),T.Recipients[I].Number,C->GetArrayField(TEXT("number"))[I]->AsNumber());}
    }
    FDragonRockMapTimeline T;TestFalse(TEXT("Empty original roster rejected"),T.Build({},11));
    TestFalse(TEXT("No implicit fallback for other spells"),T.Build(QuakeRows(1),13));
    auto Rows=QuakeRows(2);Rows[1].Tile=Rows[0].Tile;TestFalse(TEXT("Duplicate cells rejected"),T.Build(Rows,11));
    Rows=QuakeRows(1);Rows[0].Tile={8,0};TestFalse(TEXT("Beyond original seven-radius diamond rejected"),T.Build(Rows,11));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuakeAudioTest,"DragonSwords.Audio.QuakeNativeBank",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FQuakeAudioTest::RunTest(const FString&)
{
    const auto Data=LoadQuakeJson(FPaths::ProjectContentDir()/TEXT("Remake/Data/combat-audio.json"));if(!Data)return false;
    const auto D=Data->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("11m"));TArray<FDragonSfxCue> Source;
    for(const auto& V:D->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
    for(int32 N:{1,3,8,13,113})
    {
        FDragonRockMapTimeline T;TestTrue(TEXT("GS11 count"),T.Build(QuakeRows(N),11));
        TArray<FDragonSfxCue> Out;FString Error;TestTrue(TEXT("Original common beats and variable targets"),DragonRockMapCues(T,Source,-1,Out,Error));
        if(!TestEqual(TEXT("18 common plus two per original recipient"),Out.Num(),18+2*N))return false;
        TestTrue(TEXT("Rumble follows final eruption once"),FMath::Abs(Out[1].Cut-(Source[1].Cut+(T.Last-143)/24.))<1.e-9);
        TSet<int32> Keys;
        for(const auto& C:Out){TestFalse(TEXT("Unique event key"),Keys.Contains(C.Key));Keys.Add(C.Key);}
        for(int32 I=0;I<18;++I)
        {TestEqual(TEXT("Common beat onset retained"),Out[I].Start,Source[I].Start);TestEqual(TEXT("Common accepted gain retained"),Out[I].Gain,Source[I].Gain);}
        for(int32 I=0;I<N;++I)for(int32 J=0;J<2;++J)
        {
            const auto& A=Out[18+2*I+J];const auto& B=Source[18+2*(I%8)+J];
            TestEqual(TEXT("Original sound asset reused"),A.Asset,B.Asset);TestEqual(TEXT("Gain applied only once"),A.Gain,B.Gain);
            TestEqual(TEXT("Original pitch retained"),A.Pitch,B.Pitch);
            TestTrue(TEXT("Audible pre-onset retained"),FMath::Abs((A.Anchor-A.Start)-(B.Anchor-B.Start))<1.e-9);
            if(N==8)TestTrue(TEXT("Accepted eight-target onset retained"),FMath::Abs(A.Start-B.Start)<1.e-12);
        }
    }
    return true;
}
#endif
