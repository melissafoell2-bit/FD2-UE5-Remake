#if WITH_DEV_AUTOMATION_TESTS
#include "BattleApproachMotion.h"
#include "DragonDataRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonApproachTests,"DragonSwords.Presentation.ApproachMotion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonApproachTests::RunTest(const FString&)
{
    FDragonApproachMotion Stationary;Stationary.Speed=0;
    for(double T:{0.,.633333333,1.7,6.})
    {
        TestEqual(TEXT("Stationary mage has no run pose time even at zero speed"),Stationary.BodyTime(T),0.);
        TestEqual(TEXT("Stationary character is already at its attack anchor"),Stationary.Progress(T),1.);
    }
    FDragonApproachMotion M;M.Distance=525.4072715219021;M.Speed=366.8298041171098;
    M.BoostDuration=9./24;M.BoostFactor=1.45;M.BoostRamp=3./24;M.Duration=M.ChooseDuration();
    TestEqual(TEXT("Accepted Gaia B approach has 34 frames"),M.Duration,34./24);
    // Independent golden samples executed from the frozen CC run_dist/run_phase
    // functions, with the accepted B calibration, before runtime registration.
    const double Frames[]={0,3,6,12,25,28,31,34};
    const double Progress[]={0,.021818181818181813,.08727272727272727,.2618181818181818,.64,.7469090909090909,.8734545454545454,1};
    const double Body[]={0,.125,.25,.5,1.0416666666666667,1.1947916666666667,1.3760416666666666,1.5572916666666667};
    for(int32 I=0;I<8;++I)
    {
        TestTrue(TEXT("CC world trajectory golden sample"),FMath::Abs(M.Progress(Frames[I]/24)-Progress[I])<1.e-8);
        TestTrue(TEXT("CC body clock golden sample"),FMath::Abs(M.BodyTime(Frames[I]/24)-Body[I])<1.e-8);
    }
    const double SourceDuration=M.Duration;M.Duration=2.25;
    for(int32 I=0;I<=100;++I)
    {
        const double T=M.Duration*I/100;
        TestTrue(TEXT("VFX and SFX phase maps are inverses"),FMath::Abs(M.TimeFromSource(M.SourceTime(T,SourceDuration),SourceDuration)-T)<1.e-8);
    }
    TestTrue(TEXT("Changing the initial distance keeps the nine-frame boost"),FMath::Abs(M.SourceTime(M.Duration-9./24,SourceDuration)-(SourceDuration-9./24))<1.e-8);
    M.BoostDuration=0;M.Distance=500;M.Speed=500;M.Duration=1.25;
    TestTrue(TEXT("Existing uniform approach keeps half-distance midpoint"),FMath::Abs(M.Progress(.625)-.5)<1.e-8);
    TestTrue(TEXT("Existing run phase remains distance-driven"),FMath::Abs(M.BodyTime(.625)-.5)<1.e-8);
    TestTrue(TEXT("Approach starts and ends at exact anchors"),M.Progress(0)==0&&M.Progress(M.Duration)==1);
    // Independent values obtained by executing CC's frozen Blender run-lock
    // functions on accepted w1r03. Read the same canonical table the game uses.
    const auto Hawat=FDragonDataRegistry::LoadFormFromDisk(3);
    if(!Hawat)return false;
    FDragonApproachMotion H;H.Distance=548.5;H.Speed=497.30579720085143;H.Duration=H.ChooseDuration();
    for(const auto& V:Hawat->GetArrayField(TEXT("approach_stance_distance")))
    {const auto& P=V->AsArray();H.StanceDistance.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    H.EndPhase=Hawat->GetNumberField(TEXT("approach_end_phase_seconds"));
    if(!TestTrue(TEXT("Accepted Hawat stance curve matches source cycle"),H.PrepareStanceClock(.7)))return false;
    TestEqual(TEXT("Accepted Hawat approach has 33 frames"),H.Duration,33./24);
    const double HF[]={0,3,6,12,18,24,27,30,33};
    const double HB[]={.299265684633433,.339378672477638,.4333349551929103,.775915599744762,1.0865552619934697,1.398935295047614,1.5755578313416747,1.6932203454891284,1.7333333333333334};
    for(int32 I=0;I<9;++I)TestTrue(TEXT("CC support-foot phase golden sample"),FMath::Abs(H.BodyTime(HF[I]/24)-HB[I])<1.e-8);
    H.ArrivalSourceDuration=1.375;H.ArrivalSourceDistance=548.5;H.ArrivalStart=(73.-50.6)/24;
    for(double D:{300.,548.5,900.})
    {
        H.Distance=D;H.Duration=H.ChooseDuration();TestTrue(TEXT("Different battle gap prepares same source cycle"),H.PrepareStanceClock(.7));
        TestTrue(TEXT("Every distance ends on the accepted lead foot"),FMath::Abs(FMath::Fmod(H.BodyTime(H.Duration),.7)-1./3)<1.e-8);
        double Last=-1;
        for(int32 I=0;I<=100;++I)
        {
            const double T=H.Duration*I/100,Now=H.BodyTime(T);TestTrue(TEXT("Foot clock never goes backwards"),Now>=Last);Last=Now;
            double Arrival=0;
            if(H.ArrivalTime(T,Arrival))
            {
                FDragonApproachMotion Source;Source.Duration=H.ArrivalSourceDuration;
                TestTrue(TEXT("Arrival pose and feet share the remaining distance"),FMath::Abs(D*(1-H.Progress(T))-548.5*(1-Source.Progress(H.ArrivalStart+Arrival)))<1.e-5);
            }
        }
    }
    auto Invalid=H;Invalid.StanceDistance[4].Y=Invalid.StanceDistance[3].Y;
    TestFalse(TEXT("Flat distance segment is rejected before inverse sampling"),Invalid.PrepareStanceClock(.7));
    TestFalse(TEXT("Wrong animation cycle is rejected"),H.PrepareStanceClock(.6));
    // Frozen S068 run_dist: 34 source frames, five-frame ramps, 4.088m.
    // src_time advances by k / .8 at 24fps, independently of eased distance.
    FDragonApproachMotion S;S.Distance=408.8;S.Speed=340;S.Ramp=5./24;S.bElapsedBodyClock=true;
    S.Duration=S.ChooseDuration();TestEqual(TEXT("S068 accepted run has 34 frames"),S.Duration,34./24);
    TestTrue(TEXT("S068 elapsed body clock is valid"),S.PrepareStanceClock(35./30));
    const double SF[]={0,2,5,17,29,32,34};
    const double SP[]={0,.013793103448275862,.08620689655172414,.5,.9137931034482759,.9862068965517241,1};
    for(int32 I=0;I<7;++I)
    {
        TestTrue(TEXT("S068 source world trajectory golden sample"),FMath::Abs(S.Progress(SF[I]/24)-SP[I])<1.e-8);
        TestTrue(TEXT("S068 source body clock remains elapsed during ramps"),FMath::Abs(S.BodyTime(SF[I]/24)-SF[I]/24)<1.e-8);
    }
    for(double D:{250.,408.8,850.})
    {
        S.Distance=D;S.Duration=S.ChooseDuration();
        TestTrue(TEXT("Elapsed body clock remains valid across battle gaps"),S.PrepareStanceClock(35./30));
        TestTrue(TEXT("Feet SFX and pose share elapsed endpoint"),FMath::Abs(S.BodyTime(S.Duration)-S.Duration)<1.e-8);
    }
    S.StanceDistance={{0,0},{35./30,400}};
    TestFalse(TEXT("Elapsed and support-foot clocks cannot both own animation"),S.PrepareStanceClock(35./30));
    S.StanceDistance.Empty();S.BoostDuration=.2;
    TestFalse(TEXT("Elapsed and boost clocks cannot both own animation"),S.PrepareStanceClock(35./30));
    // Form 018 (Sword Saint Midi): fixed 15-frame (0.625s) blink-dash approach curve.
    const auto Midi=FDragonDataRegistry::LoadFormFromDisk(18);
    if(!Midi)return false;
    FDragonApproachMotion MD;
    MD.FixedDuration=Midi->GetNumberField(TEXT("approach_duration_seconds"));
    MD.bElapsedBodyClock=Midi->GetBoolField(TEXT("approach_elapsed_body_clock"));
    for(const auto& V:Midi->GetArrayField(TEXT("approach_progress")))
    {const auto& P=V->AsArray();MD.ProgressCurve.Add({P[0]->AsNumber(),P[1]->AsNumber()});}
    for(double D:{280.,485.,920.})
    {
        MD.Distance=D;MD.Duration=MD.ChooseDuration();
        TestEqual(TEXT("Midi blink approach keeps fixed accelerated 0.40s duration across battle gaps"),MD.Duration,.4);
        TestTrue(TEXT("Midi blink approach curve validates against 15-frame clip"),MD.PrepareStanceClock(.625));
        TestEqual(TEXT("Midi blink starts at home"),MD.Progress(0.),0.);
        TestEqual(TEXT("Midi blink ends at attack anchor"),MD.Progress(.4),1.);
        TestEqual(TEXT("Midi body clock runs at 1x elapsed"),MD.BodyTime(.2),.2);
        double Prev=0.;
        for(int32 I=0;I<=30;++I)
        {
            const double P=MD.Progress(.4*I/30.);
            TestTrue(TEXT("Midi blink progress is monotonic non-decreasing"),P>=Prev-1.e-8);
            Prev=P;
        }
    }
    auto BadCurve=MD;BadCurve.ProgressCurve[5].Y=BadCurve.ProgressCurve[4].Y-.02;
    TestFalse(TEXT("Backwards progress curve is rejected"),BadCurve.PrepareStanceClock(.625));
    return true;
}
#endif
