#if WITH_DEV_AUTOMATION_TESTS
#include "ForbidMapTimeline.h"
#include "DragonSfx.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonPoisonMapTest,"DragonSwords.Presentation.PoisonMap",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonPoisonMapTest::RunTest(const FString&)
{
    FString Text;TSharedPtr<FJsonObject> Root;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/combat-audio.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root))return false;
    TArray<FDragonSfxCue> Source;FString Error;
    for(const auto& V:Root->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("26m"))->GetArrayField(TEXT("cues")))
    {Source.Add(FDragonSfxCue::Read(V->AsObject()));}
    for(int32 Count:{1,4,13})for(bool AllMiss:{false,true})
    {
        TArray<FDragonForbidMoment> Rows;int32 Hits=0,Misses=0;
        for(int32 I=0;I<Count;++I){FDragonForbidMoment R;R.Slot=20+I;R.Tile={I,0};R.Position={double(I)*100,0,0};R.bMiss=AllMiss||I%2;R.Pan=I%2?.7:-.6;Rows.Add(R);R.bMiss?++Misses:++Hits;}
        FDragonForbidMapTimeline T;TestTrue(TEXT("Arbitrary original poison recipient set"),T.Build(Rows,FVector::ZeroVector,26));
        TestEqual(TEXT("Last actual impact"),T.Last,52.+3*(Count-1));
        TestEqual(TEXT("Cast excludes next-turn demonstration"),T.Frames,150.+T.Last-61);
        TestEqual(TEXT("Common native launch and hub retained"),T.NativeFrame(42),42.);
        TestTrue(TEXT("No native next-turn frame enters initial cast"),T.NativeFrame(T.Frames)<150.);
        TArray<FDragonSfxCue> Cues;if(!DragonForbidMapCues(T,Source,-1,Cues,Error)){AddError(Error);return false;}
        TestEqual(TEXT("Three common, two per hit and one per MISS"),Cues.Num(),3+2*Hits+Misses);
        TSet<int32> Keys;for(const auto& C:Cues){TestFalse(TEXT("One unique sound cue per result"),Keys.Contains(C.Key));Keys.Add(C.Key);}
        const auto Duplicate=Rows[0];Rows.Add(Duplicate);TestFalse(TEXT("Duplicate original target rejected"),T.Build(Rows,FVector::ZeroVector,26));
    }
    return true;
}
#endif
