#include "Misc/AutomationTest.h"
#include "BlazeMapTimeline.h"
#include "DragonSfx.h"
#include "BattleCameraPolicy.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonBlazeMapTimelineTest,"DragonSwords.Spell.BlazeMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonBlazeMapTimelineTest::RunTest(const FString&)
{
    // 1. Reproduce Ch02_GS29 4-bandit reference geometry & verify frame-exact schedule (42, 45, 48, 52; exit 104..122; 136 frames).
    FDragonBlazeMapTimeline T;
    const FVector C0(-515.,-315.,2.);
    TArray<FDragonBlazeMoment> Rows;
    auto Make=[&](int32 Slot,FIntPoint Tile,FVector Pos,bool bLethal,double Pan){
        FDragonBlazeMoment M;M.Slot=Slot;M.Tile=Tile;M.Position=Pos;M.bLethal=bLethal;M.Pan=Pan;return M;
    };
    Rows.Add(Make(11,{1,1},{-600.,-400.,2.},true,-.2));
    Rows.Add(Make(8,{-2,0},{-300.,-300.,2.},true,.35));
    Rows.Add(Make(10,{2,0},{-700.,-300.,2.},true,-.35));
    Rows.Add(Make(9,{-1,1},{-400.,-400.,2.},true,.2));
    TestTrue(TEXT("Ch02_GS29 4-target build succeeds"),T.Build(C0,Rows));
    TestEqual(TEXT("Recipient count"),T.Recipients.Num(),4);
    TestEqual(TEXT("Order[0] slot"),T.Recipients[0].Slot,11);
    TestEqual(TEXT("Order[1] slot"),T.Recipients[1].Slot,9);
    TestEqual(TEXT("Order[2] slot"),T.Recipients[2].Slot,10);
    TestEqual(TEXT("Order[3] slot"),T.Recipients[3].Slot,8);
    TestEqual(TEXT("Erupt[0]"),T.Recipients[0].Erupt,42.);
    TestEqual(TEXT("Erupt[1]"),T.Recipients[1].Erupt,45.);
    TestEqual(TEXT("Erupt[2]"),T.Recipients[2].Erupt,48.);
    TestEqual(TEXT("Erupt[3]"),T.Recipients[3].Erupt,52.);
    TestEqual(TEXT("Vanish[3]"),T.Recipients[3].Vanish,98.);
    TestEqual(TEXT("Exit0"),T.Exit0,104.);
    TestEqual(TEXT("Exit1"),T.Exit1,122.);
    TestEqual(TEXT("Frames"),T.Frames,136.);

    // 2. Verify lethal vs survivor pose & dynamic audio cue retiming (survivors stay visible and emit zero /退场 cues).
    FDragonBlazeMapTimeline Surv;
    TArray<FDragonBlazeMoment> Mixed={
        Make(3,{1,0},{-415.,-315.,2.},false,.15),
        Make(4,{0,2},{-515.,-115.,2.},true,0.)
    };
    TestTrue(TEXT("Mixed survivor+lethal build succeeds"),Surv.Build(C0,Mixed));
    const auto* MSurv=Surv.Find(3);
    const auto* MLethal=Surv.Find(4);
    TestNotNull(TEXT("Survivor found"),MSurv);
    TestNotNull(TEXT("Lethal found"),MLethal);
    const auto PoseSurvEnd=FDragonBlazeMapTimeline::EvaluateUnitPose(*MSurv,C0,Surv.Frames);
    TestFalse(TEXT("Survivor never hidden"),PoseSurvEnd.bHidden);
    TestEqual(TEXT("Survivor scale remains 1"),PoseSurvEnd.ScaleMultiplier,1.);
    const auto PoseLethalEnd=FDragonBlazeMapTimeline::EvaluateUnitPose(*MLethal,C0,Surv.Frames);
    TestTrue(TEXT("Lethal unit hidden after vanish+1"),PoseLethalEnd.bHidden);

    TArray<FDragonSfxCue> Bank;
    const TCHAR* CommonTags[6]={TEXT("剑上起火"),TEXT("下挥"),TEXT("插地"),TEXT("地裂"),TEXT("地鸣"),TEXT("火柱持续")};
    for(int32 I=0;I<6;++I){FDragonSfxCue C;C.Key=I;C.Tag=CommonTags[I];C.Anchor=I*.2;C.Start=C.Anchor;if(I>=4){C.bHasCut=true;C.Cut=3.0;}Bank.Add(C);}
    const double EruptFrames[4]={42.,45.,48.,52.};
    for(int32 K=0;K<4;++K)
    {
        FDragonSfxCue A;A.Key=6+2*K;A.Tag=FString::Printf(TEXT("t%d/火柱炸"),K);A.Anchor=EruptFrames[K]/24.;A.Start=A.Anchor-.01;Bank.Add(A);
        FDragonSfxCue B;B.Key=7+2*K;B.Tag=FString::Printf(TEXT("t%d/喷"),K);B.Anchor=EruptFrames[K]/24.;B.Start=B.Anchor-.05;Bank.Add(B);
    }
    const double DeathFrames[4]={82.,85.,88.,92.};
    for(int32 K=0;K<4;++K)
    {
        FDragonSfxCue D;D.Key=14+K;D.Tag=FString::Printf(TEXT("t%d/退场"),K);D.Anchor=DeathFrames[K]/24.;D.Start=D.Anchor-.1;Bank.Add(D);
    }
    TArray<FDragonSfxCue> Out;FString Error;
    TestTrue(TEXT("Dynamic audio retiming succeeds"),DragonBlazeMapCues(Surv,Bank,-.5f,Out,Error));
    // 6 common + 2*2 erupt + 1 lethal death = 11 cues (0 death cues for slot 3).
    TestEqual(TEXT("Cue count excludes survivor death"),Out.Num(),11);
    bool bHasSlot3Death=false,bHasSlot4Death=false;
    for(const auto& C:Out)
    {
        bHasSlot3Death|=C.Tag==TEXT("slot3/退场");
        bHasSlot4Death|=C.Tag==TEXT("slot4/退场");
    }
    TestFalse(TEXT("Survivor emits zero death cue"),bHasSlot3Death);
    TestTrue(TEXT("Lethal recipient emits death cue"),bHasSlot4Death);

    // 3. Verify up to 12 diamond targets supported and invalid outside-diamond tile rejected.
    TArray<FDragonBlazeMoment> Full12;
    int32 NextSlot=20;
    for(int32 Dx=-2;Dx<=2;++Dx)for(int32 Dy=-2;Dy<=2;++Dy)
    {
        if((Dx==0&&Dy==0)||FMath::Abs(Dx)+FMath::Abs(Dy)>2)continue;
        Full12.Add(Make(NextSlot++,{Dx,Dy},C0+FVector(Dx*100.,Dy*100.,0.),false,0.));
    }
    TestEqual(TEXT("Full diamond has 12 recipient cells"),Full12.Num(),12);
    FDragonBlazeMapTimeline T12;
    TestTrue(TEXT("12-recipient diamond build succeeds"),T12.Build(C0,Full12));
    TestEqual(TEXT("All-survivor lethal count is 0"),T12.LethalCount,0);

    FDragonBlazeMapTimeline Invalid;
    TestFalse(TEXT("Tile outside area=2 diamond rejected"),Invalid.Build(C0,{Make(1,{2,1},C0+FVector(200.,100.,0.),true,0.)}));

    // 4. Verify BattleCameraPolicy grants big-spell camera eligibility to Skill 29.
    FDragonBattleCameraPolicy CamPolicy;
    TestTrue(TEXT("Load camera rules"),CamPolicy.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),Error));
    FDragonCameraMove Move;Move.Spell=29;Move.bWindup=true;Move.bTravel=true;
    const auto Weights=CamPolicy.Weights(Move);
    TestTrue(TEXT("Skill 29 has non-zero dynamic camera weights"),Weights.Num()==5&&(Weights[1]+Weights[2]+Weights[3]+Weights[4])>0.f);
    return true;
}
