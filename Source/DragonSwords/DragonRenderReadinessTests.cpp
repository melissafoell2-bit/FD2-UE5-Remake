#include "DragonRenderReadiness.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonRenderGateTest,"DragonSwords.Presentation.RenderReadiness",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonRenderGateTest::RunTest(const FString&)
{
    FDragonRenderGateState G;
    for(int32 I=0;I<40;++I)TestFalse(TEXT("No amount of elapsed frames bypasses missing dependencies"),G.Observe(false,0,0,0,0,true));
    TestFalse(TEXT("Unfinished PSOs block"),G.Observe(true,7,0,0,0,true));
    TestFalse(TEXT("Shader work blocks even with an empty PSO queue"),G.Observe(true,0,1,0,0,true));
    TestFalse(TEXT("Asset application blocks"),G.Observe(true,0,0,1,0,true));
    TestFalse(TEXT("Texture streaming blocks"),G.Observe(true,0,0,0,1,true));
    TestFalse(TEXT("Render registration fence must complete"),G.Observe(true,0,0,0,0,false));
    TestFalse(TEXT("One quiet frame is insufficient"),G.Observe(true,0,0,0,0,true));
    TestFalse(TEXT("Two quiet frames are insufficient"),G.Observe(true,0,0,0,0,true));
    TestFalse(TEXT("Late PSOs invalidate settling"),G.Observe(true,2,0,0,0,true));
    TestFalse(TEXT("Settle again 1"),G.Observe(true,0,0,0,0,true));
    TestFalse(TEXT("Settle again 2"),G.Observe(true,0,0,0,0,true));
    TestTrue(TEXT("All dependencies + three quiet rendered frames"),G.Observe(true,0,0,0,0,true));
    TestEqual(TEXT("Peak is an observed count, not a fabricated total"),G.PeakPSOs,7);
    FDragonRenderGateState Fresh;
    for(int32 I=0;I<11;++I)TestFalse(TEXT("Warm-up survives an initially empty queue"),Fresh.Observe(true,0,0,0,0,true));
    TestTrue(TEXT("Initial render history has settled"),Fresh.Observe(true,0,0,0,0,true));
    return true;
}
