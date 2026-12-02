#if WITH_DEV_AUTOMATION_TESTS
#include "SvtResidencyIdentity.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSvtIdentityTest,"DragonSwords.Presentation.SvtResidencyIdentity",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSvtIdentityTest::RunTest(const FString&)
{
    UE::SVT::FStreamingDebugInfo::FSVT::FInstance A{},B{};A.Key=101;B.Key=202;
    UE::SVT::FStreamingDebugInfo::FSVT Cloud{},Breath{};
    Cloud.AssetName=Breath.AssetName=TEXT("fire");Cloud.NumFrames=145;Breath.NumFrames=134;
    Cloud.NumInstances=Breath.NumInstances=1;Cloud.Instances=&A;Breath.Instances=&B;
    TestTrue(TEXT("Actual cloud instance accepted"),DragonSvtMatches(Cloud,TEXT("fire"),145,101));
    TestFalse(TEXT("Same-name breath cannot stand in for cloud"),DragonSvtMatches(Breath,TEXT("fire"),145,101));
    Breath.NumFrames=145;
    TestFalse(TEXT("Same name AND frame count still require the correct native instance"),DragonSvtMatches(Breath,TEXT("fire"),145,101));
    TestTrue(TEXT("A different actual instance remains independently queryable"),DragonSvtMatches(Breath,TEXT("fire"),145,202));
    TestFalse(TEXT("A not-yet-requested instance must stay unready"),DragonSvtMatches(Cloud,TEXT("fire"),145,303));return true;
}
#endif
