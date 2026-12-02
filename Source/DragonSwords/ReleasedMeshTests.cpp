#if WITH_DEV_AUTOMATION_TESTS
#include "AuthoredReleaseClock.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonReleaseClockTest,"DragonSwords.Presentation.ReleasedMeshClock",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonReleaseClockTest::RunTest(const FString&)
{
    // Two authored releases per idle loop, including one exactly on a frame
    // boundary. Fine/coarse updates and repeated paused frames must agree.
    for(double Rate:{3.,15.,24.,60.,240.})
    {
        TArray<double> Events;double Previous=-1.e-8;
        for(int32 Frame=0;Frame<=FMath::CeilToInt(20*Rate);++Frame)
        {
            const double Current=FMath::Min(20.,Frame/Rate);
            for(double At:{1./24.,49./24.})Events.Append(FDragonAuthoredReleaseClock::Crossed(Previous,Current,At,58./24.));
            for(double At:{1./24.,49./24.})TestTrue(TEXT("Paused updates cannot release twice"),FDragonAuthoredReleaseClock::Crossed(Current,Current,At,58./24.).IsEmpty());
            Previous=Current;
        }
        Events.Sort();TestEqual(TEXT("20 seconds crosses exactly 17 idle wing events"),Events.Num(),17);
        for(int32 I=1;I<Events.Num();++I)TestTrue(TEXT("Each release has one distinct occurrence"),Events[I]>Events[I-1]);
    }
    TestEqual(TEXT("A stalled frame includes every loop crossing"),FDragonAuthoredReleaseClock::Crossed(0.,8.,1.,2.).Num(),4);
    TestEqual(TEXT("A new action may emit at time zero"),FDragonAuthoredReleaseClock::Crossed(-1.e-8,0.,0.).Num(),1);
    TestTrue(TEXT("Repeated frame zero cannot emit twice"),FDragonAuthoredReleaseClock::Crossed(0.,0.,0.).IsEmpty());
    TestTrue(TEXT("A clip clock jump never rewinds a released particle"),FDragonAuthoredReleaseClock::Crossed(7.,0.,0.).IsEmpty());
    return true;
}
#endif
