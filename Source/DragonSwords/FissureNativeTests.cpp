#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "RockMapTimeline.h"
#include "DragonSfx.h"

namespace {
TSharedPtr<FJsonObject> FissureNativeJson(const FString& Path)
{FString S;TSharedPtr<FJsonObject> D;if(FFileHelper::LoadFileToString(S,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S),D);return D;}
TArray<FDragonRockMoment> FissureRows(int32 Count)
{
    TArray<FDragonRockMoment> Rows;
    for(int32 X=-9;X<=9;++X)for(int32 Y=-9;Y<=9;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=9&&Rows.Num()<Count)
    {FDragonRockMoment M;M.Slot=Rows.Num();M.Tile={X,Y};M.Position=FVector(X*100,Y*100,0);M.bMiss=M.Slot%2==0;Rows.Add(M);}
    return Rows;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFissureTimelineTest,"DragonSwords.Presentation.FissureNativeCounts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFissureTimelineTest::RunTest(const FString&)
{
    const auto Native=FissureNativeJson(FPaths::ProjectDir()/TEXT("Tests/Presentation/fissure126-native-controls.json"));
    if(!TestTrue(TEXT("Native GS12 controls available"),Native.IsValid()))return false;
    for(int32 N=1;N<=181;++N)
    {
        FDragonRockMapTimeline T;
        if(!TestTrue(TEXT("Original nine-radius capacity"),T.Build(FissureRows(N),12)))return false;
        const auto C=Native->GetObjectField(TEXT("controls_by_count"))->GetObjectField(FString::FromInt(N));
        TestEqual(TEXT("Native count-dependent duration"),T.Frames,C->GetNumberField(TEXT("frames")));
        for(int32 I=0;I<N;++I)
        {
            TestEqual(TEXT("Accepted eruption frame"),T.Recipients[I].Hit,C->GetArrayField(TEXT("erupt"))[I]->AsNumber());
            TestEqual(TEXT("Accepted numeral frame"),T.Recipients[I].Number,C->GetArrayField(TEXT("number"))[I]->AsNumber());
        }
    }
    FDragonRockMapTimeline T;
    TestFalse(TEXT("Empty original receipt rejected"),T.Build({},12));
    TestFalse(TEXT("Unrelated spell rejected"),T.Build(FissureRows(1),13));
    auto Rows=FissureRows(2);Rows[1].Tile=Rows[0].Tile;
    TestFalse(TEXT("Duplicate original cell rejected"),T.Build(Rows,12));
    Rows=FissureRows(1);Rows[0].Tile={10,0};
    TestFalse(TEXT("Outside original radius rejected"),T.Build(Rows,12));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFissureAudioTest,"DragonSwords.Audio.FissureNativeBank",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFissureAudioTest::RunTest(const FString&)
{
    const auto Data=FissureNativeJson(FPaths::ProjectContentDir()/TEXT("Remake/Data/combat-audio.json"));
    if(!TestTrue(TEXT("Accepted sound catalog available"),Data.IsValid()))return false;
    const auto D=Data->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("12m"));
    TArray<FDragonSfxCue> Source;
    for(const auto& V:D->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
    if(!TestEqual(TEXT("Accepted nine-target bank including one pit collapse"),Source.Num(),37))return false;
    for(int32 N:{1,3,9,13,181})
    {
        FDragonRockMapTimeline T;TestTrue(TEXT("GS12 original roster"),T.Build(FissureRows(N),12));
        TArray<FDragonSfxCue> Out;FString Error;
        if(!TestTrue(TEXT("Variable recipients preserve the complete bank"),DragonRockMapCues(T,Source,-1,Out,Error)))return false;
        TestEqual(TEXT("18 common, two each, one shared collapse"),Out.Num(),19+2*N);
        TestTrue(TEXT("One ground rumble extends to last eruption"),FMath::Abs(Out[1].Cut-(Source[1].Cut+(T.Last-150)/24.))<1.e-9);
        TSet<int32> Keys;int32 CollapseCount=0;
        for(const auto& C:Out)
        {TestFalse(TEXT("Unique audio event key"),Keys.Contains(C.Key));Keys.Add(C.Key);CollapseCount+=C.Tag==TEXT("塌坑/爆");}
        TestEqual(TEXT("Pit collapse is never repeated per recipient"),CollapseCount,1);
        TestEqual(TEXT("Shared collapse sample"),Out.Last().Asset,Source.Last().Asset);
        TestEqual(TEXT("Shared collapse onset"),Out.Last().Start,Source.Last().Start);
        TestEqual(TEXT("Shared collapse gain"),Out.Last().Gain,Source.Last().Gain);
        for(int32 I=0;I<18;++I)
        {TestEqual(TEXT("Common onset"),Out[I].Start,Source[I].Start);TestEqual(TEXT("Common gain"),Out[I].Gain,Source[I].Gain);}
        for(int32 I=0;I<N;++I)for(int32 J=0;J<2;++J)
        {
            const auto& A=Out[18+2*I+J];const auto& B=Source[18+2*(I%9)+J];
            TestEqual(TEXT("Accepted sample reuse"),A.Asset,B.Asset);TestEqual(TEXT("Accepted gain once"),A.Gain,B.Gain);
            TestEqual(TEXT("Accepted pitch"),A.Pitch,B.Pitch);
            TestTrue(TEXT("Native source lead preserved"),FMath::Abs((A.Anchor-A.Start)-(B.Anchor-B.Start))<1.e-9);
            if(N==9)TestTrue(TEXT("Native nine-target onset retained"),FMath::Abs(A.Start-B.Start)<1.e-12);
        }
    }
    return true;
}
#endif
