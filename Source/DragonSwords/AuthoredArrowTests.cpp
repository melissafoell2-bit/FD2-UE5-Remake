#include "AuthoredArrowMotion.h"
#include "BattleActionClock.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonArrowFlightTest,"DragonSwords.Presentation.AuthoredArrow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonArrowFlightTest::RunTest(const FString&)
{
    double PreviousArrival=0;
    // Friendly archer on the left, enemy endpoint on the right. This checks
    // real distance changes without moving enemies into the friendly slot.
    for(double Gap:{200.,600.,1200.})
    {
        FDragonAuthoredArrowMotion Arrow;
        TestTrue(TEXT("Valid accepted arrow"),Arrow.Build(FVector(0,0,127),FVector(Gap,0,117),1.5,87.75,4000));
        TestTrue(TEXT("Farther target arrives later"),Arrow.Arrival>PreviousArrival);PreviousArrival=Arrow.Arrival;
        TestTrue(TEXT("Arrow tip, not tail, reaches chest"),Arrow.Tip(Arrow.Arrival).Equals(Arrow.Contact,.00001));
        TestTrue(TEXT("No pre-release visibility"),!Arrow.Flying(1.49));
        TestTrue(TEXT("Hidden at impact"),!Arrow.Flying(Arrow.Arrival));
        const double Mid=(Arrow.Release+Arrow.Arrival)*.5;
        TestTrue(TEXT("Forty metres per second"),FMath::Abs(FVector::Distance(Arrow.Tail(Mid),Arrow.Tail(Arrow.Release))/(Mid-Arrow.Release)-4000)<.00001);
        FDragonBattleActionClock Clock;FString Error;
        TestTrue(TEXT("One original marker mapped to actual arrival"),Clock.Build(1.,{.5},0.,FMath::Max(2.1666667,Arrow.Arrival+.5),.3,{Arrow.Arrival},Error,{0}));
        TestTrue(TEXT("No damage at release"),Clock.SourceAt(Arrow.Release)<.5);
        TestTrue(TEXT("Original marker at tip arrival"),FMath::Abs(Clock.SourceAt(Arrow.Arrival)-.5)<.000001);
        for(double Fps:{12.,24.,60.,240.})
        {
            int32 Crossings=0;double Previous=0;
            for(double T=1./Fps;T<=Clock.Duration()+1./Fps;T+=1./Fps)
            {const double Now=Clock.SourceAt(T);if(Previous<.5&&Now>=.5)++Crossings;Previous=Now;}
            TestEqual(TEXT("Exactly one source crossing at every frame rate"),Crossings,1);
        }
    }
    FDragonAuthoredArrowMotion Invalid;
    TestFalse(TEXT("No negative flight"),Invalid.Build(FVector::ZeroVector,FVector(50,0,0),1.5,87.75,4000));
    TestFalse(TEXT("No zero speed"),Invalid.Build(FVector::ZeroVector,FVector(500,0,0),1.5,87.75,0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonMagicOrbFlightTest,"DragonSwords.Presentation.AuthoredMagicOrb",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonMagicOrbFlightTest::RunTest(const FString&)
{
    // M090 always launches from the enemy/right position. The three DOS
    // markers share one visual contact while retaining all source crossings.
    for(double Gap:{200.,600.,1200.})
    {
        FDragonAuthoredArrowMotion Orb;
        TestTrue(TEXT("Valid enemy orb"),Orb.Build(FVector(Gap,0,117.51),FVector(0,0,117.67),.633333333333,40.,3400.));
        TestTrue(TEXT("Enemy orb travels left"),Orb.Direction.X<0.);
        TestTrue(TEXT("Orb tip meets original visual contact"),Orb.Tip(Orb.Arrival).Equals(Orb.Contact,.00001));
        FDragonBattleActionClock Clock;FString Error;
        const TArray<double> Markers{.4,.5,.6};
        TestTrue(TEXT("All original markers share the one accepted contact"),Clock.Build(1.,Markers,0.,FMath::Max(1.625,Orb.Arrival+.5),.3,{Orb.Arrival},Error,{0,0,0}));
        TestTrue(TEXT("No source hit on release"),Clock.SourceAt(Orb.Release)<Markers[0]);
        for(double Fps:{12.,24.,60.,240.})
        {
            TArray<int32> Counts{0,0,0};double Previous=0.;
            for(double T=1./Fps;T<=Clock.Duration()+1./Fps;T+=1./Fps)
            {
                const double Now=Clock.SourceAt(T);
                for(int32 I=0;I<Markers.Num();++I)if(Previous<Markers[I]&&Now>=Markers[I])++Counts[I];
                Previous=Now;
            }
            for(int32 Count:Counts)TestEqual(TEXT("Each original marker crossed exactly once"),Count,1);
        }
    }
    return true;
}
