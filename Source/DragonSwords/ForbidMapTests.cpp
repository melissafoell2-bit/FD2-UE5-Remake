#include "Misc/AutomationTest.h"
#include "ForbidMapTimeline.h"
#include "DragonSfx.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonForbidMapTest,"DragonSwords.Presentation.ForbidMap",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonForbidMapTest::RunTest(const FString&)
{
    for(int32 Count:{1,4,13})
    {
        TArray<FDragonForbidMoment> Rows;
        for(int32 I=0;I<Count;++I){FDragonForbidMoment R;R.Slot=I;R.Tile=FIntPoint(I,0);R.Position=FVector(I*100,0,0);R.bMiss=I%2==0;Rows.Add(R);}
        FDragonForbidMapTimeline T;TestTrue(TEXT("All actual targets include primary/sole/MISS"),T.Build(Rows,FVector::ZeroVector));
        TestEqual(TEXT("No filtering"),T.Recipients.Num(),Count);TestEqual(TEXT("Fixed release clock"),T.NativeFrame(22),22.);
        TestEqual(TEXT("Complete native tail"),T.Frames-T.Last,85.);
        TArray<FDragonSfxCue> Source,Out;
        for(const auto* Tag:{TEXT("封咒/施法"),TEXT("封咒/魂阵")}){FDragonSfxCue C;C.Tag=Tag;C.Key=Source.Num();Source.Add(C);}
        const TCHAR* Labels[]={TEXT("Char_Bandit_02_10"),TEXT("Char_Bandit_01_11"),TEXT("Char_Bandit_02_08"),TEXT("Char_Bandit_03_09")};
        for(int32 I=0;I<4;++I)for(int32 J=0;J<2;++J)
        {
            FDragonSfxCue C;C.Tag=FString(TEXT("封咒/"))+Labels[I]+TEXT("/")+(J?(I%2?TEXT("不中"):TEXT("封住")):TEXT("魂升"));
            C.Key=Source.Num();C.Anchor=(62+3*I-(J?0:30))/24.;C.Start=C.Anchor-.07;C.Pitch=.96f;
            C.bHasCut=true;C.Cut=C.Anchor+.3;Source.Add(C);
        }
        FString Error;TestTrue(TEXT("CC per-target cues cover hit and MISS"),DragonForbidMapCues(T,Source,-1,Out,Error));
        TestEqual(TEXT("Exactly two common and two per target"),Out.Num(),2+2*Count);
        TSet<int32> Keys;for(const auto& C:Out){TestFalse(TEXT("Unique cue identities"),Keys.Contains(C.Key));Keys.Add(C.Key);}
        for(const auto& R:T.Recipients)
        {
            const auto* C=Out.FindByPredicate([&](const auto& V){return V.Key==24000+R.Slot*4+1;});TestNotNull(TEXT("Each receipt has one result cue"),C);
            if(C){TestEqual(TEXT("Result anchor"),C->Anchor,R.Hit/24.);TestEqual(TEXT("Result family"),C->Tag.EndsWith(TEXT("不中")),R.bMiss);TestEqual(TEXT("Sample pitch retained"),C->Pitch,.96f);TestTrue(TEXT("Cut follows anchor"),FMath::IsNearlyEqual(C->Cut-C->Anchor,.3));}
        }
        Rows.Last().Slot=Rows[0].Slot;if(Count>1)TestFalse(TEXT("Duplicate receipt rejected"),T.Build(Rows,FVector::ZeroVector));
    }
    return true;
}
#endif
