#include "Misc/AutomationTest.h"
#include "StatusMapTimeline.h"
#include "DragonSfx.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonStatusMapTest,"DragonSwords.Presentation.StatusMap",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonStatusMapTest::RunTest(const FString&)
{
    for(int32 Spell:{20,21})for(int32 Count:{1,5,13})
    {
        TArray<FDragonStatusMoment> Rows;for(int32 I=0;I<Count;++I){FDragonStatusMoment R;R.Slot=I;R.Tile=FIntPoint(I,0);R.Position=FVector(I*100,0,0);R.bMiss=I%2==0;Rows.Add(R);}
        FDragonStatusMapTimeline T;TestTrue(TEXT("All committed targets, including MISS, accepted"),T.Build(Spell,Rows,FVector::ZeroVector));TestEqual(TEXT("No target filtering"),T.Recipients.Num(),Count);
        TestTrue(TEXT("Full tail preserved"),T.Frames>T.Last+70);TestEqual(TEXT("Common release clock"),T.NativeFrame(22),22.);
        TArray<FDragonSfxCue> Source,Output;FDragonSfxCue Cast;Cast.Key=0;Cast.Tag=TEXT("施法/柔光");Source.Add(Cast);
        const TCHAR* Labels[]={TEXT("Char_Yuni"),TEXT("Char_Gaia"),TEXT("Char_Hano"),TEXT("Char_Ares"),TEXT("Char_Saul")};
        for(int32 I=0;I<5;++I)for(int32 J=0;J<2;++J){FDragonSfxCue C;C.Tag=FString(Labels[I])+FString::Printf(TEXT("/cue%d"),J);C.Anchor=(46+(Spell==20?1:2)*I+J)/24.;C.Start=C.Anchor-.02;C.Pitch=1.1f;Source.Add(C);}
        FString Error;TestTrue(TEXT("Native SFX retimed from same roster"),DragonStatusMapCues(T,Source,-1,Output,Error));TestEqual(TEXT("MISS has no success sound"),Output.Num(),1+2*(Count/2));
        TSet<int32> Keys;for(int32 I=1;I<Output.Num();++I){TestFalse(TEXT("Cue ids remain unique"),Keys.Contains(Output[I].Key));Keys.Add(Output[I].Key);TestEqual(TEXT("Sample attack retained"),Output[I].Anchor-Output[I].Start,.02);TestEqual(TEXT("Native pitch unchanged"),Output[I].Pitch,1.1f);}
        Rows[0].Slot=-1;TestFalse(TEXT("Invalid receipt rejected"),T.Build(Spell,Rows,FVector::ZeroVector));
    }
    return true;
}
#endif
