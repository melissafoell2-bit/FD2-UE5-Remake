#include "Misc/AutomationTest.h"
#include "FairyMapTimeline.h"
#include "DragonSfx.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonFairyMapTimelineTest,"DragonSwords.Spell.FairyMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonFairyMapTimelineTest::RunTest(const FString&)
{
    const FVector Center(0.,0.,3.);
    auto Make=[&](int32 Slot,FIntPoint Tile,FVector Pos,int64 Heal,double Pan,bool bPois=false,bool bPara=false,bool bForb=false){
        FDragonFairyMoment M;
        M.Slot=Slot;M.Tile=Tile;M.Position=Pos;M.DisplayAmount=Heal;M.Pan=Pan;
        M.bPrePoison=bPois;M.bPreParalysis=bPara;M.bPreForbid=bForb;
        return M;
    };

    // 1. Reproduce 4-ally authored Ch02_GS33 schedule (Wind=[83,83,84,84], FairyOut=[102,118], Sky1=128, Frames=172).
    FDragonFairyMapTimeline T4;
    TArray<FDragonFairyMoment> Four={
        Make(1,{1,1},{100.,100.,3.},764,-.20,true,false,false),   // Saul (dist ~141.4 -> Wind=84, Poison)
        Make(3,{1,0},{100.,0.,3.},743,-.10,false,false,false),    // Gaia (dist 100 -> Wind=83)
        Make(2,{-1,1},{-100.,100.,3.},726,.22,false,true,false),  // Ares (dist ~141.4 -> Wind=84, Paralysis)
        Make(4,{0,-1},{0.,-100.,3.},781,.12,false,false,true)     // Hano (dist 100 -> Wind=83, Forbid)
    };
    TestTrue(TEXT("4-ally Ch02_GS33 build succeeds"),T4.Build(Center,Four));
    TestEqual(TEXT("Recipient count is 4"),T4.Recipients.Num(),4);
    TestEqual(TEXT("Closest allies ordered first (Gaia slot 3)"),T4.Recipients[0].Slot,3);
    TestEqual(TEXT("Second closest ally preserves receipt tie order (Hano slot 4)"),T4.Recipients[1].Slot,4);
    TestEqual(TEXT("FirstWind matches authored frame 83"),T4.FirstWind,83.);
    TestEqual(TEXT("LastWind matches authored frame 84"),T4.LastWind,84.);
    TestEqual(TEXT("FairyOut0 matches authored frame 102"),T4.FairyOut0,102.);
    TestEqual(TEXT("FairyOut1 matches authored frame 118"),T4.FairyOut1,118.);
    TestEqual(TEXT("Sky1 matches authored frame 128"),T4.Sky1,128.);
    TestEqual(TEXT("Total frames matches authored 172"),T4.Frames,172.);
    TestEqual(TEXT("Cured poison count is 1"),T4.CuredPoisonCount,1);
    TestEqual(TEXT("Cured paralysis count is 1"),T4.CuredParalysisCount,1);
    TestEqual(TEXT("Cured forbid count is 1"),T4.CuredForbidCount,1);

    // 2. Verify spiral flight endpoints & paralysis freeze/unfreeze at WindFrame.
    const FVector CamLoc(0.,-900.,1100.);
    const FVector PStart=T4.EvaluateFairyPosition(36.,CamLoc);
    const FVector PMid=T4.EvaluateFairyPosition(76.,CamLoc);
    const FVector PEnd=T4.EvaluateFairyPosition(118.,CamLoc);
    TestNearlyEqual(TEXT("Fairy starts at sky circle Z=263"),PStart.Z,263.,1e-3);
    TestTrue(TEXT("Fairy orbits radially around party at frame 76"),FVector::Dist2D(PMid,Center)>150.);
    TestNearlyEqual(TEXT("Fairy returns to sky circle center XY at frame 118"),FVector::Dist2D(PEnd,Center),0.,1e-3);
    TestNearlyEqual(TEXT("Fairy returns to sky circle Z=263 at frame 118"),PEnd.Z,263.,1e-3);

    const auto* Ares=T4.Find(2);
    TestNotNull(TEXT("Paralyzed Ares found"),Ares);
    TestTrue(TEXT("Paralyzed unit paused before WindFrame"),FDragonFairyMapTimeline::EvaluateUnitPose(*Ares,20.).bPauseAnim);
    TestFalse(TEXT("Paralyzed unit unfreezes at WindFrame"),FDragonFairyMapTimeline::EvaluateUnitPose(*Ares,Ares->WindFrame).bPauseAnim);

    // 3. Verify 13-cue 33m dynamic retiming (solo 1-unit -> 10 cues, 5-unit -> 14 cues).
    TArray<FDragonSfxCue> Bank;
    const TCHAR* FixedTags[8]={
        TEXT("施法"),TEXT("风声底"),TEXT("天空阵亮开"),
        TEXT("光翼飘下1"),TEXT("光翼飘下2"),TEXT("光翼飘下3"),TEXT("绿风"),TEXT("治愈")
    };
    const double FixedFrames[8]={8,20,22,40,46,52,76,83};
    for(int32 I=0;I<8;++I)
    {
        FDragonSfxCue C;C.Key=I;C.Tag=FixedTags[I];C.Anchor=FixedFrames[I]/24.;C.Start=C.Anchor-.02;C.Pan=-.3f;
        if(I==1){C.bHasCut=true;C.Cut=128./24.;C.CutSeconds=.3;}
        Bank.Add(C);
    }
    const TCHAR* UnitTags[4]={TEXT("Char_Gaia/风过"),TEXT("Char_Hano/风过"),TEXT("Char_Ares/风过"),TEXT("Char_Saul/风过")};
    const double UnitAnchors[4]={83,84,86,87};
    for(int32 I=0;I<4;++I)
    {
        FDragonSfxCue C;C.Key=8+I;C.Tag=UnitTags[I];C.Anchor=UnitAnchors[I]/24.;C.Start=C.Anchor-.05;Bank.Add(C);
    }
    {
        FDragonSfxCue C;C.Key=12;C.Tag=TEXT("光翼飞回");C.Anchor=102./24.;C.Start=C.Anchor-.05;Bank.Add(C);
    }

    TArray<FDragonSfxCue> Out4;FString Error;
    TestTrue(TEXT("4-unit 33m audio retiming succeeds"),DragonFairyMapCues(T4,Bank,.5f,Out4,Error));
    TestEqual(TEXT("4-unit cue count is 9 + 4 = 13"),Out4.Num(),13);

    FDragonFairyMapTimeline T1;
    TestTrue(TEXT("Solo self-cast build succeeds"),T1.Build(Center,{Make(0,{0,0},{0.,0.,3.},755,0.)}));
    TArray<FDragonSfxCue> Out1;
    TestTrue(TEXT("Solo 33m audio retiming succeeds"),DragonFairyMapCues(T1,Bank,-1.f,Out1,Error));
    TestEqual(TEXT("Solo cue count is 9 + 1 = 10"),Out1.Num(),10);

    // 4. Reject out-of-diamond tile (|dx|+|dy| > 3) or non-positive display amount.
    FDragonFairyMapTimeline Invalid;
    TestFalse(TEXT("Out-of-diamond tile rejected"),Invalid.Build(Center,{Make(1,{2,2},{200.,200.,3.},750,0.)}));
    TestFalse(TEXT("Zero heal amount rejected"),Invalid.Build(Center,{Make(1,{0,0},{0.,0.,3.},0,0.)}));
    return true;
}
