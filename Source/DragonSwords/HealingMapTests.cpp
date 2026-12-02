#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "HealingMapTimeline.h"
#include "DragonSfx.h"
#include "Algo/Reverse.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonHealingMapTest,"DragonSwords.Presentation.HealingRecipients",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonHealingMapTest::RunTest(const FString&)
{
    for(int32 Spell:{15,16})
    {
        const int32 Radius=Spell==15?2:3,Expected=Spell==15?13:25;
        TArray<FDragonHealingMoment> Rows;
        for(int32 X=-Radius;X<=Radius;++X)for(int32 Y=-Radius;Y<=Radius;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=Radius)
            Rows.Add({Rows.Num(),FIntPoint(X,Y),FVector(100*X,100*Y,0)});
        FDragonHealingMapTimeline T;TestTrue(TEXT("Whole original area has a timeline"),T.Build(Spell,Rows,FVector::ZeroVector,FVector::RightVector,Spell==15?86:92,Spell==15?172:180));
        TestEqual(TEXT("No demo recipient limit"),T.Recipients.Num(),Expected);
        TestEqual(TEXT("Last recipient timing"),T.Last,Spell==15?134.:92.);
        TestEqual(TEXT("Complete visual duration"),T.Frames,Spell==15?220.:180.);
        TSet<int32> Seen;double Previous=-1;
        for(const auto& R:T.Recipients)
        {
            Seen.Add(R.Slot);TestTrue(TEXT("Ordered heal moments"),R.Heal>=Previous);Previous=R.Heal;
            TestTrue(TEXT("Heal event reaches its native template exactly"),FMath::IsNearlyEqual(T.RecipientFrame(R.Heal,R,Spell==15?68:80,44),Spell==15?68.:80.));
            TestTrue(TEXT("Common pulse remains after every individual heal"),T.Pulse1>=R.Heal+12);
        }
        TestEqual(TEXT("All slots once"),Seen.Num(),Expected);
        Algo::Reverse(Rows);FDragonHealingMapTimeline Reversed;Reversed.Build(Spell,Rows,FVector::ZeroVector,FVector::RightVector,Spell==15?86:92,Spell==15?172:180);
        for(const auto& R:Reversed.Recipients)
        {const auto* Original=T.Recipients.FindByPredicate([&](const auto& X){return X.Slot==R.Slot;});TestEqual(TEXT("Input order cannot alter target time"),R.Heal,Original->Heal);}
        FDragonHealingMapTimeline Sole;TestTrue(TEXT("One recipient still has a complete map sequence"),Sole.Build(Spell,{Rows[0]},FVector::ZeroVector,FVector::RightVector,Spell==15?86:92,Spell==15?172:180));
        TestTrue(TEXT("Map closes after the sole result"),Sole.Frames>Sole.Close+30);
        FDragonSfxCue Cast;Cast.Key=0;Cast.Tag=TEXT("施法/柔光");Cast.Anchor=.333333;Cast.Start=.3;Cast.Pan=-.3;
        FDragonSfxCue Heal;Heal.Key=1;Heal.Tag=TEXT("demo/回血");Heal.Anchor=68./24;Heal.Start=Heal.Anchor-.15;Heal.Duration=2;Heal.Pitch=1.2;Heal.Gain=.4;Heal.bHasCut=true;Heal.Cut=Heal.Anchor+1;Heal.CutSeconds=.2;
        FDragonSfxCue Pulse;Pulse.Key=2;Pulse.Tag=TEXT("脉冲1");Pulse.Anchor=(T.SourceLast+(Spell==15?14:12))/24.;Pulse.Start=Pulse.Anchor-.03;
        TArray<FDragonSfxCue> Cues;FString Error;
        TestTrue(TEXT("Actual roster schedules accepted sound templates"),DragonHealingMapCues(T,{Cast,Heal,Pulse},1,Cues,Error));
        TestEqual(TEXT("Every recipient has one cue, plus common cues"),Cues.Num(),Expected+2);
        TestTrue(TEXT("Caster pan uses actual side"),Cues[0].Pan>0);
        TestTrue(TEXT("Pulse follows dynamic last heal"),FMath::IsNearlyEqual(Cues[1].Anchor,T.Pulse1/24.));
        Seen.Empty();for(int32 I=2;I<Cues.Num();++I)
        {
            const auto& C=Cues[I];Seen.Add(C.Key);TestEqual(TEXT("No sample/time stretch"),C.Pitch,Heal.Pitch);
            TestEqual(TEXT("Source gain preserved"),C.Gain,Heal.Gain);TestTrue(TEXT("Acoustic pre-roll preserved"),FMath::IsNearlyEqual(C.Anchor-C.Start,.15));
            TestTrue(TEXT("Cut relative to individual impact preserved"),FMath::IsNearlyEqual(C.Cut-C.Anchor,1.));
        }
        TestEqual(TEXT("No duplicate healing cue keys"),Seen.Num(),Expected);
    }
    return true;
}
#endif
