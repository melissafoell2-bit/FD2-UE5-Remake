#include "Misc/AutomationTest.h"
#include "SonicMapTimeline.h"
#include "DragonSfx.h"
#include "BattleCameraPolicy.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSonicMapTimelineTest,"DragonSwords.Spell.SonicMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSonicMapTimelineTest::RunTest(const FString&)
{
    // 1. Reproduce Ch02_GS30 3-bandit west ray (distances 2m, 3m, 4m) & verify frame-exact schedule (37, 40, 43; vanish 79, 82, 85; exit 91..109; 136 frames).
    FDragonSonicMapTimeline T;
    const FVector C0(0.,0.,2.);
    const FVector WestDir(1.,0.,0.); // +world X corresponds to -grid X in Ch02
    auto Make=[&](int32 Slot,int32 Step,FIntPoint Tile,FVector Pos,bool bLethal,double Pan){
        FDragonSonicMoment M;M.Slot=Slot;M.RayStepIndex=Step;M.Tile=Tile;M.Position=Pos;M.bLethal=bLethal;M.Pan=Pan;return M;
    };
    TArray<FDragonSonicMoment> Rows={
        Make(19,4,{2,0},{400.,0.,2.},true,-.35),
        Make(11,2,{0,0},{200.,0.,2.},true,0.),
        Make(15,3,{1,0},{300.,0.,2.},true,-.18)
    };
    TestTrue(TEXT("Ch02_GS30 3-target west ray build succeeds"),T.Build(C0,WestDir,4,Rows));
    TestEqual(TEXT("Recipient count"),T.Recipients.Num(),3);
    TestEqual(TEXT("Order[0] slot (2m)"),T.Recipients[0].Slot,11);
    TestEqual(TEXT("Order[1] slot (3m)"),T.Recipients[1].Slot,15);
    TestEqual(TEXT("Order[2] slot (4m)"),T.Recipients[2].Slot,19);
    TestEqual(TEXT("Hit[0]"),T.Recipients[0].Hit,37.);
    TestEqual(TEXT("Hit[1]"),T.Recipients[1].Hit,40.);
    TestEqual(TEXT("Hit[2]"),T.Recipients[2].Hit,43.);
    TestEqual(TEXT("Vanish[2]"),T.Recipients[2].Vanish,85.);
    TestEqual(TEXT("Exit0"),T.Exit0,91.);
    TestEqual(TEXT("Exit1"),T.Exit1,109.);
    TestEqual(TEXT("Frames"),T.Frames,136.);

    // 2. Verify all 4 cardinal world directions (+X, -X, +Y, -Y) & 4-recipient penetrating ray.
    for(const FVector Cardinal:{FVector(1.,0.,0.),FVector(-1.,0.,0.),FVector(0.,1.,0.),FVector(0.,-1.,0.)})
    {
        TArray<FDragonSonicMoment> Four;
        for(int32 Step=1;Step<=4;++Step)
            Four.Add(Make(10+Step,Step,{Step-1,0},C0+Cardinal*(Step*100.),Step%2==0,0.));
        FDragonSonicMapTimeline TC;
        TestTrue(TEXT("4-cardinal ray build succeeds"),TC.Build(C0,Cardinal,4,Four));
        TestEqual(TEXT("4-recipient count"),TC.Recipients.Num(),4);
        TestEqual(TEXT("Hit[0] at 1m"),TC.Recipients[0].Hit,34.);
        TestEqual(TEXT("Hit[3] at 4m"),TC.Recipients[3].Hit,43.);
        TestEqual(TEXT("Lethal count is 2"),TC.LethalCount,2);

        const auto* Surv=TC.Find(13);
        const auto* Lethal=TC.Find(14);
        TestNotNull(TEXT("Survivor at step 3 found"),Surv);
        TestNotNull(TEXT("Lethal at step 4 found"),Lethal);
        const auto PoseSurv=FDragonSonicMapTimeline::EvaluateUnitPose(*Surv,TC.Dir,TC.Side,TC.Frames);
        TestFalse(TEXT("Survivor remains visible"),PoseSurv.bHidden);
        TestEqual(TEXT("Survivor scale remains 1"),PoseSurv.ScaleMultiplier,1.);
        const auto PoseLethal=FDragonSonicMapTimeline::EvaluateUnitPose(*Lethal,TC.Dir,TC.Side,TC.Frames);
        TestTrue(TEXT("Lethal unit hidden after vanish+1"),PoseLethal.bHidden);
    }

    // 3. Verify dynamic audio cue retiming for mixed survivor + lethal (survivors emit zero /退场 cues).
    FDragonSonicMapTimeline Mixed;
    TestTrue(TEXT("Mixed 2-target build succeeds"),Mixed.Build(C0,WestDir,4,{
        Make(3,1,{0,0},{100.,0.,2.},false,.1),
        Make(4,4,{3,0},{400.,0.,2.},true,-.3)
    }));
    TArray<FDragonSfxCue> Bank;
    const TCHAR* CasterTags[5]={TEXT("蓄势"),TEXT("举剑"),TEXT("斜劈"),TEXT("剑波"),TEXT("音爆")};
    for(int32 I=0;I<5;++I){FDragonSfxCue C;C.Key=I;C.Tag=CasterTags[I];C.Anchor=(8+I*6)/24.;C.Start=C.Anchor;C.Pan=.3f;Bank.Add(C);}
    const double HitFrames[3]={37.,40.,43.};
    for(int32 K=0;K<3;++K)
    {
        FDragonSfxCue A;A.Key=5+2*K;A.Tag=FString::Printf(TEXT("t%d/命中"),K);A.Anchor=HitFrames[K]/24.;A.Start=A.Anchor-.01;Bank.Add(A);
        FDragonSfxCue B;B.Key=6+2*K;B.Tag=FString::Printf(TEXT("t%d/翻地"),K);B.Anchor=HitFrames[K]/24.;B.Start=B.Anchor-.02;Bank.Add(B);
    }
    {FDragonSfxCue D;D.Key=11;D.Tag=TEXT("碎石落");D.Anchor=46.7/24.;D.Start=D.Anchor;Bank.Add(D);}
    const double DeathFrames[3]={73.,76.,79.};
    for(int32 K=0;K<3;++K)
    {
        FDragonSfxCue V;V.Key=12+K;V.Tag=FString::Printf(TEXT("t%d/退场"),K);V.Anchor=DeathFrames[K]/24.;V.Start=V.Anchor-.1;Bank.Add(V);
    }
    {FDragonSfxCue F;F.Key=15;F.Tag=TEXT("收势");F.Anchor=91./24.;F.Start=F.Anchor;F.Pan=.3f;Bank.Add(F);}

    TArray<FDragonSfxCue> Out;FString Error;
    TestTrue(TEXT("Dynamic sonic audio retiming succeeds"),DragonSonicMapCues(Mixed,Bank,-.5f,Out,Error));
    // 5 caster + 2*2 hit/furrow + 1 debris + 1 lethal death + 1 finish = 12 cues.
    TestEqual(TEXT("Cue count excludes survivor death"),Out.Num(),12);
    bool bHasSlot3Death=false,bHasSlot4Death=false;
    for(const auto& C:Out)
    {
        bHasSlot3Death|=C.Tag==TEXT("slot3/退场");
        bHasSlot4Death|=C.Tag==TEXT("slot4/退场");
    }
    TestFalse(TEXT("Survivor emits zero death cue"),bHasSlot3Death);
    TestTrue(TEXT("Lethal recipient emits death cue"),bHasSlot4Death);

    // 4. Reject invalid step index (> ray_count) or backwards target.
    FDragonSonicMapTimeline Invalid;
    TestFalse(TEXT("Step > 4 rejected"),Invalid.Build(C0,WestDir,4,{Make(1,5,{4,0},{500.,0.,2.},true,0.)}));
    TestFalse(TEXT("Backwards target rejected"),Invalid.Build(C0,WestDir,4,{Make(1,1,{0,0},{-100.,0.,2.},true,0.)}));

    // 5. Verify BattleCameraPolicy grants big-spell camera eligibility to Skill 30.
    FDragonBattleCameraPolicy CamPolicy;
    TestTrue(TEXT("Load camera rules"),CamPolicy.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),Error));
    FDragonCameraMove Move;Move.Spell=30;Move.bWindup=true;Move.bTravel=true;
    const auto Weights=CamPolicy.Weights(Move);
    TestTrue(TEXT("Skill 30 has non-zero dynamic camera weights"),Weights.Num()==5&&(Weights[1]+Weights[2]+Weights[3]+Weights[4])>0.f);
    return true;
}
