#if WITH_DEV_AUTOMATION_TESTS
#include "BattleMotionCurves.h"
#include "HeroMoonMotion.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonHeroSpacing,"DragonSwords.Presentation.HeroProjectileSpacing",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonHeroSpacing::RunTest(const FString&)
{
    const double Launch=55./24,Muzzle=122.91481968189247,Flight=285.1570880360837;
    const TArray<FVector4> Source={FVector4(0,0,0,0),FVector4(Launch,12,326,0),FVector4(74./24,18,346.46,0)};
    for(double Gap:{435.2,512.1,670.5,782.,849.})
    {
        auto Curve=Source;TestTrue(TEXT("Current formation fits"),FDragonBattleMotion::FitForwardWithin(Curve,Gap,85,Launch,Muzzle,Flight));
        TestTrue(TEXT("Never enlarges CC advance"),Curve.Last().Z<=Source.Last().Z);
        TestTrue(TEXT("Moon retains original size and minimum flight"),Gap-FDragonBattleMotion::Sample(Curve,Launch).Y-Muzzle>=Flight-1e-6);
        TestTrue(TEXT("Body remains on own side"),Gap-Curve.Last().Z>=85-1e-6);
        for(int32 I=0;I<Curve.Num();++I){TestEqual(TEXT("Clock unchanged"),Curve[I].X,Source[I].X);TestEqual(TEXT("Lateral motion unchanged"),Curve[I].Y,Source[I].Y);}
    }
    auto Impossible=Source;TestFalse(TEXT("Too short for native moon rejected"),FDragonBattleMotion::FitForwardWithin(Impossible,400,85,Launch,Muzzle,Flight));
    TestEqual(TEXT("Failed fit does not mutate motion"),Impossible.Last().Z,Source.Last().Z);
    // Independent oracle: CC's accepted S14 ground-front Sequencer keys,
    // read back before adapting the project. They cover both growth segments.
    const double NativeGap=401.2520456314087,NativeEnd=386.2520456314087;
    const double V=(NativeGap-230*FDragonMoonMotion::Growth(7.5/24,.6))/FDragonMoonMotion::Integral(7.5/24,1);
    const double NativeKeys[]={.41554728150367737,.8275553584098816,1.2360972166061401,1.6412442922592163,2.0430665016174316,
        2.4159154891967773,2.605226755142212,2.791414499282837,2.9745430946350098,3.1546761989593506,3.3318748474121094,
        3.506200075149536,3.677711009979248,3.8464653491973877,3.862520456314087};
    for(int32 I=0;I<UE_ARRAY_COUNT(NativeKeys);++I)
        TestTrue(TEXT("Moon reproduces frozen CC ground-front key"),FMath::Abs(FMath::Min(NativeEnd,FDragonMoonMotion::Front((I+1)*.5/24,V,.6,1,230))/100-NativeKeys[I])<.0001);
    for(double Gap:{Flight,310.,NativeGap,600.})
    {
        const double Speed=(Gap-230*FDragonMoonMotion::Growth(7.5/24,.6))/FDragonMoonMotion::Integral(7.5/24,1);
        TestTrue(TEXT("Native moon front arrives on source contact"),FMath::Abs(FDragonMoonMotion::Front(7.5/24,Speed,.6,1,230)-Gap)<1e-7);
        TestTrue(TEXT("Short-distance ground adapts to particle front"),FDragonMoonMotion::Front(2./24,Speed,.6,1,230)/Gap<1);
    }
    return true;
}
#endif
