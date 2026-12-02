#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "RewindMapTimeline.h"
#include "DragonSfx.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonRewindMapTest,"DragonSwords.Presentation.RewindRecipients",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonRewindMapTest::RunTest(const FString&)
{
    TArray<FDragonRewindMoment> Input;
    const FIntPoint Tiles[]={{0,1},{1,0},{0,0},{-1,0},{0,-1}};
    for(int32 I=0;I<5;++I)
    {FDragonRewindMoment M;M.Slot=I;M.Tile=Tiles[I];M.Position=FVector(M.Tile.X*100,M.Tile.Y*100,0);M.bMiss=I==0;M.Pan=.25;Input.Add(M);}
    FDragonRewindMapTimeline T;TestTrue(TEXT("Actual mixed receipt is accepted"),T.Build(Input,FVector::ZeroVector));
    const int32 Order[]={2,1,3,4,0};
    for(int32 I=0;I<5;++I)
    {
        TestEqual(TEXT("Center first, stable ties, MISS last"),T.Recipients[I].Slot,Order[I]);
        TestEqual(TEXT("Source six-frame ordering"),T.Recipients[I].Hit,94.+6*I);
    }
    TestEqual(TEXT("Input outcome not changed"),Input[0].bMiss,true);
    TestEqual(TEXT("Stone remains until source flash"),T.StoneProgress(95,94),0.);
    TestEqual(TEXT("Full restoration after accepted wave"),T.StoneProgress(109,94),1.);
    TArray<FDragonSfxCue> Source;
    FDragonSfxCue Common;Common.Tag=TEXT("施法/光");Common.Key=0;Common.Pan=-.4;Source.Add(Common);
    const FString Labels[]={TEXT("Char_Yuni"),TEXT("Char_Gaia"),TEXT("Char_Saul"),TEXT("Char_Hano"),TEXT("Char_Ares")};
    for(int32 I=0;I<5;++I)for(int32 J=0;J<(I==4?1:3);++J)
    {
        FDragonSfxCue C;C.Tag=Labels[I]+FString::Printf(TEXT("/layer%d"),J);C.Key=I*3+J+1;
        C.Anchor=(94.+6*I)/24.;C.Start=C.Anchor-.08;C.bHasCut=true;C.Cut=C.Anchor+.7;C.Duration=1;C.Pitch=1.1;Source.Add(C);
    }
    TArray<FDragonSfxCue> Out;FString Error;
    TestTrue(TEXT("Actual successes and misses each schedule their native sound"),DragonRewindMapCues(T,Source,1,Out,Error));
    TestEqual(TEXT("Four success triplets plus one MISS plus common"),Out.Num(),14);
    TSet<int32> Keys;for(const auto& C:Out)
    {
        Keys.Add(C.Key);if(C.Key==0)continue;
        TestTrue(TEXT("Native lead-in preserved"),FMath::IsNearlyEqual(C.Anchor-C.Start,.08));
        TestTrue(TEXT("Native cut duration preserved"),FMath::IsNearlyEqual(C.Cut-C.Anchor,.7));
        TestEqual(TEXT("No sound time stretching"),C.Pitch,1.1f);
    }
    TestEqual(TEXT("Cue keys unique across recipients"),Keys.Num(),Out.Num());
    FDragonRewindMapTimeline Single;TestTrue(TEXT("One original target still has a map sequence"),Single.Build({Input[0]},FVector::ZeroVector));
    Out.Empty();TestTrue(TEXT("A sole MISS uses source failure cue"),DragonRewindMapCues(Single,Source,1,Out,Error));TestEqual(TEXT("Sole MISS is not a success triplet"),Out.Num(),2);
    auto Duplicate=Input;Duplicate[1].Slot=0;TestFalse(TEXT("Duplicate receipts rejected"),Single.Build(Duplicate,FVector::ZeroVector));
    return true;
}
#endif
