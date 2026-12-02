#include "Misc/AutomationTest.h"
#include "OdinMapTimeline.h"
#include "DragonSfx.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonOdinMapTimelineTest,"DragonSwords.Spell.OdinMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonOdinMapTimelineTest::RunTest(const FString&)
{
    const FVector Center(0.,0.,3.);
    const FQuat Basis=FQuat::Identity;
    auto Make=[&](int32 Slot,FIntPoint Tile,FVector Pos,double Pan,bool bMiss=false){
        FDragonBuffMoment M;
        M.Slot=Slot;
        M.Tile=Tile;
        M.Position=Pos;
        M.Pan=Pan;
        M.bMiss=bMiss;
        return M;
    };

    // 1. Reproduce 4-ally authored 34m schedule: Pass0 [0,180), Pass1 [180,341), Pass2 [341,460], Total=460.
    TArray<FDragonBuffMoment> Four0={
        Make(1,{1,0},{100.,0.,3.},-.20),
        Make(2,{-1,0},{-100.,0.,3.},.20),
        Make(3,{0,1},{0.,100.,3.},-.10),
        Make(4,{0,-1},{0.,-100.,3.},.10)
    };
    FDragonOdinMapTimeline T4;
    TestTrue(TEXT("4-ally Odin 3-pass timeline builds cleanly"),T4.Build(Four0,Four0,Four0,Center,Basis));
    TestNearlyEqual(TEXT("Pass 0 ends at frame 180"),T4.PassEndGlobal[0],180.,1e-6);
    TestNearlyEqual(TEXT("Pass 1 starts at frame 180"),T4.PassStartGlobal[1],180.,1e-6);
    TestNearlyEqual(TEXT("Pass 1 ends at frame 341"),T4.PassEndGlobal[1],341.,1e-6);
    TestNearlyEqual(TEXT("Pass 2 starts at frame 341"),T4.PassStartGlobal[2],341.,1e-6);
    TestNearlyEqual(TEXT("Total frames matches authored 460"),T4.TotalFrames,460.,1e-6);

    double Local=0.;
    TestEqual(TEXT("Global frame 0 resolves to Pass 0"),T4.ResolveActivePass(0.,Local),0);
    TestNearlyEqual(TEXT("Global frame 0 maps to local 0"),Local,0.,1e-6);
    TestEqual(TEXT("Global frame 180 resolves to Pass 1"),T4.ResolveActivePass(180.,Local),1);
    TestNearlyEqual(TEXT("Global frame 180 maps to local 31"),Local,31.,1e-6);
    TestEqual(TEXT("Global frame 341 resolves to Pass 2"),T4.ResolveActivePass(341.,Local),2);
    TestNearlyEqual(TEXT("Global frame 341 maps to local 31"),Local,31.,1e-6);
    TestEqual(TEXT("Global frame 460 resolves to Pass 2 end"),T4.ResolveActivePass(460.,Local),2);
    TestNearlyEqual(TEXT("Global frame 460 maps to local 150"),Local,150.,1e-6);

    // 2. Verify 25-tile diamond pad window (dist 0 -> on=4, off=41; dist 3 -> on=8, off=47).
    double On0=0.,Off0=0.,On3=0.,Off3=0.;
    FDragonOdinMapTimeline::ComputePadWindow(0,On0,Off0);
    FDragonOdinMapTimeline::ComputePadWindow(3,On3,Off3);
    TestNearlyEqual(TEXT("Center pad turns on at frame 4"),On0,4.,1e-6);
    TestNearlyEqual(TEXT("Center pad begins fade at frame 41"),Off0,41.,1e-6);
    TestNearlyEqual(TEXT("Outer radius-3 pad turns on at frame 8"),On3,8.,1e-6);
    TestNearlyEqual(TEXT("Outer radius-3 pad begins fade at frame 47"),Off3,47.,1e-6);

    // 3. Verify 30-cue 34m retiming on 4-ally all-hit vs mixed (slot 2 MISS on Pass 1 only).
    TArray<FDragonSfxCue> Bank;
    auto AddCue=[&](int32 Key,const TCHAR* Tag,double Frame,float Pan=0.f){
        FDragonSfxCue C;C.Key=Key;C.Tag=Tag;C.Anchor=Frame/24.;C.Start=C.Anchor-.02;C.Pan=Pan;
        Bank.Add(C);
    };
    AddCue(0,TEXT("攻击/施法"),8.,-.3f);
    AddCue(1,TEXT("攻击/虚影"),33.);
    AddCue(2,TEXT("攻击/金属1"),39.);
    AddCue(6,TEXT("攻击/收进1"),77.);
    AddCue(9,TEXT("攻击/Char_Saul"),86.);
    AddCue(10,TEXT("攻击/Char_Hano"),88.);
    AddCue(11,TEXT("攻击/Char_Gaia"),89.);
    AddCue(12,TEXT("攻击/Char_Ares"),92.);
    AddCue(13,TEXT("攻击/余韵"),118.);
    AddCue(14,TEXT("防御/盾显"),182.);
    AddCue(15,TEXT("防御/锁死"),232.);
    AddCue(17,TEXT("防御/水罩"),244.);
    AddCue(18,TEXT("防御/Char_Gaia"),281.);
    AddCue(19,TEXT("防御/Char_Hano"),282.);
    AddCue(20,TEXT("防御/Char_Ares"),283.);
    AddCue(21,TEXT("防御/Char_Saul"),284.);
    AddCue(22,TEXT("速度/第1拍"),345.);
    AddCue(23,TEXT("速度/第2拍"),356.);
    AddCue(24,TEXT("速度/第3拍"),364.);
    AddCue(25,TEXT("速度/大环"),368.);
    AddCue(26,TEXT("速度/Char_Gaia"),368.);
    AddCue(27,TEXT("速度/Char_Hano"),369.);
    AddCue(28,TEXT("速度/Char_Ares"),370.);
    AddCue(29,TEXT("速度/Char_Saul"),371.);

    TArray<FDragonSfxCue> OutAll;
    FString Error;
    TestTrue(TEXT("All-hit 4-ally 34m cue retiming succeeds"),DragonOdinMapCues(T4,Bank,1.f,OutAll,Error));
    // 12 common cues in synthetic bank + 4*3 recipient cues = 24
    TestEqual(TEXT("All-hit cue count has 12 recipient cues"),OutAll.Num(),24);

    // Mixed: slot 2 has pre-existing Def-Up -> MISS on Pass 1 only.
    TArray<FDragonBuffMoment> Four1Mixed=Four0;
    Four1Mixed[1].bMiss=true;
    FDragonOdinMapTimeline TMixed;
    TestTrue(TEXT("Mixed 4-ally Odin timeline builds cleanly"),TMixed.Build(Four0,Four1Mixed,Four0,Center,Basis));
    TArray<FDragonSfxCue> OutMixed;
    TestTrue(TEXT("Mixed 4-ally 34m cue retiming succeeds"),DragonOdinMapCues(TMixed,Bank,-1.f,OutMixed,Error));
    TestEqual(TEXT("Mixed cue count suppresses exactly 1 MISS cue on Pass 1"),OutMixed.Num(),23);
    TestNull(TEXT("Slot 2 defense cue is omitted on MISS"),OutMixed.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("slot2/防御");}));
    TestNotNull(TEXT("Slot 2 attack cue still fires"),OutMixed.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("slot2/攻击");}));
    TestNotNull(TEXT("Slot 2 speed cue still fires"),OutMixed.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("slot2/速度");}));

    // 4. Reject out-of-diamond tile (|dx|+|dy| > 3).
    FDragonOdinMapTimeline Invalid;
    TArray<FDragonBuffMoment> OutOfRange={Make(1,{2,2},{200.,200.,3.},0.)};
    TestFalse(TEXT("Out-of-diamond tile rejected"),Invalid.Build(OutOfRange,OutOfRange,OutOfRange,Center,Basis));
    return true;
}
