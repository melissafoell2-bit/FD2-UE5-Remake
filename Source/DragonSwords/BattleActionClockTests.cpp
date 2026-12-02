#if WITH_DEV_AUTOMATION_TESTS
#include "BattleActionClock.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonBattleClockContract,"DragonSwords.Presentation.BattleActionClock",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonBattleClockContract::RunTest(const FString&)
{
    const double Bios=65536./1193182.;FString Error;FDragonBattleActionClock Clock;
    // Original Saul has 22 ticks and one hit after 12 ticks. The accepted v6
    // animation has six contacts: none may introduce additional rule commits.
    const TArray<double> Contacts={.40625,.873458,1.2255,1.509917,2.085417,2.139583};
    if(!TestTrue(TEXT("Build original Saul / accepted v6 timing"),Clock.Build(22*Bios,{12*Bios},29./24,68.9/24,34.4/24,Contacts,Error)))return false;
    const double Impact=29./24+Contacts.Last();
    TestTrue(TEXT("No source hit before the final authored contact"),Clock.SourceAt(Impact-.0001)<12*Bios);
    TestTrue(TEXT("Source hit coincides with the final contact"),FMath::IsNearlyEqual(Clock.SourceAt(Impact),12*Bios,1.e-9));
    for(double Rate:{15.,30.,60.,240.})
    {
        double Before=0;int32 Crossings=0;
        for(double T=0;T<=Clock.Duration()+1/Rate;T+=1/Rate)
        {
            const double Source=Clock.SourceAt(T);
            if(Before<12*Bios&&Source>=12*Bios)++Crossings;
            if(Source<Before||Source>22*Bios){AddError(TEXT("Presentation clock rewound or exceeded original duration"));return false;}
            Before=Source;
        }
        TestEqual(TEXT("One original hit at every render cadence"),Crossings,1);
        TestTrue(TEXT("Full original duration consumed"),FMath::IsNearlyEqual(Before,22*Bios,1.e-9));
    }
    TestFalse(TEXT("An incomplete contact binding is rejected"),Clock.Build(2,{.3,.6,.9},1,2,1,{.5,.8},Error));
    TestEqual(TEXT("Rejected timeline cannot advance source rules"),Clock.SourceAt(10),0.);
    const TArray<double> SwordMarkers={8*Bios,10*Bios,12*Bios,26*Bios};
    const TArray<double> SwordContacts={29./24,44./24};
    if(!TestTrue(TEXT("S32 four original markers bind to two authored contacts"),
        Clock.Build(36*Bios,SwordMarkers,0,63./24,17./24,SwordContacts,Error,{0,0,0,1})))return false;
    TestTrue(TEXT("First source marker has not fired before the flash"),Clock.SourceAt(SwordContacts[0]-.0001)<SwordMarkers[0]);
    TestTrue(TEXT("Flash consumes exactly the three early original markers"),FMath::IsNearlyEqual(Clock.SourceAt(SwordContacts[0]),SwordMarkers[2],1.e-9));
    TestTrue(TEXT("Delayed contact consumes the last original marker"),FMath::IsNearlyEqual(Clock.SourceAt(SwordContacts[1]),SwordMarkers[3],1.e-9));
    for(double Rate:{15.,30.,60.,240.})
    {
        TArray<int32> Counts;Counts.Init(0,SwordMarkers.Num());double Before=0;
        for(double T=0;T<=Clock.Duration()+1/Rate;T+=1/Rate)
        {
            const double Now=Clock.SourceAt(T);
            TestTrue(TEXT("Grouped source time is monotonic"),Now>=Before);
            for(int32 I=0;I<SwordMarkers.Num();++I)if(Before<SwordMarkers[I]&&Now>=SwordMarkers[I])++Counts[I];
            Before=Now;
        }
        for(int32 Count:Counts)TestEqual(TEXT("Each grouped original marker is crossed once"),Count,1);
    }
    TestFalse(TEXT("Grouping cannot reorder original markers"),Clock.Build(36*Bios,SwordMarkers,0,63./24,17./24,SwordContacts,Error,{0,1,0,1}));
    return true;
}
#endif
