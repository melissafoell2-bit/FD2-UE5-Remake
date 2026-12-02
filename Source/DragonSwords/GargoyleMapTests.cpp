#include "Misc/AutomationTest.h"
#include "GargoyleMapTimeline.h"
#include "DragonSfx.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonGargoyleMapTimelineTest,"DragonSwords.Spell.GargoyleMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonGargoyleMapTimelineTest::RunTest(const FString&)
{
    const FVector Center(0.,0.,3.);
    auto Make=[&](int32 Slot,FIntPoint Tile,FVector Pos,double Pan,bool bMiss=false){
        FDragonForbidMoment M;
        M.Slot=Slot;
        M.Tile=Tile;
        M.Position=Pos;
        M.Pan=Pan;
        M.bMiss=bMiss;
        return M;
    };

    // 1. Reproduce 4-bandit authored 35m schedule: Pass0 [0,150), Pass1 [150,284), Pass2 [284,407], Total=407.
    TArray<FDragonForbidMoment> Base4={
        Make(10,{0,0},{0.,0.,3.},0.),
        Make(11,{1,0},{100.,0.,3.},0.),
        Make(8,{0,1},{0.,120.,3.},0.),
        Make(9,{-1,1},{-100.,130.,3.},0.)
    };
    TArray<FDragonForbidMoment> M2Pass0=Base4; M2Pass0[2].bMiss=true; // 3 hits + 1 miss (ordinal 2)
    TArray<FDragonForbidMoment> M2Pass1=Base4; M2Pass1[1].bMiss=true; M2Pass1[3].bMiss=true; // ordinals 1,3 miss
    TArray<FDragonForbidMoment> M2Pass2=Base4; M2Pass2[0].bMiss=true; // ordinal 0 miss

    FDragonGargoyleMapTimeline T4;
    TestTrue(TEXT("4-enemy Gargoyle 3-pass timeline builds cleanly"),T4.Build(M2Pass0,M2Pass1,M2Pass2,Center));
    TestNearlyEqual(TEXT("Pass 0 ends at frame 150"),T4.PassEndGlobal[0],150.,1e-6);
    TestNearlyEqual(TEXT("Pass 1 starts at frame 150"),T4.PassStartGlobal[1],150.,1e-6);
    TestNearlyEqual(TEXT("Pass 1 ends at frame 284"),T4.PassEndGlobal[1],284.,1e-6);
    TestNearlyEqual(TEXT("Pass 2 starts at frame 284"),T4.PassStartGlobal[2],284.,1e-6);
    TestNearlyEqual(TEXT("Total frames matches authored 407"),T4.TotalFrames,407.,1e-6);

    double Local=0.;
    TestEqual(TEXT("Global frame 0 resolves to Pass 0"),T4.ResolveActivePass(0.,Local),0);
    TestNearlyEqual(TEXT("Global frame 0 maps to local 0"),Local,0.,1e-6);
    TestEqual(TEXT("Global frame 150 resolves to Pass 1"),T4.ResolveActivePass(150.,Local),1);
    TestNearlyEqual(TEXT("Global frame 150 maps to local 22"),Local,22.,1e-6);
    TestEqual(TEXT("Global frame 284 resolves to Pass 2"),T4.ResolveActivePass(284.,Local),2);
    TestNearlyEqual(TEXT("Global frame 284 maps to local 33"),Local,33.,1e-6);
    TestEqual(TEXT("Global frame 407 resolves to Pass 2 end"),T4.ResolveActivePass(407.,Local),2);
    TestNearlyEqual(TEXT("Global frame 407 maps to local 156"),Local,156.,1e-6);

    // 2. Verify 13-tile diamond pad window (dist 0 -> on=6, off=74; dist 2 -> on=10, off=78).
    double On0=0.,Off0=0.,On2=0.,Off2=0.;
    FDragonGargoyleMapTimeline::ComputePadWindow(0,On0,Off0);
    FDragonGargoyleMapTimeline::ComputePadWindow(2,On2,Off2);
    TestNearlyEqual(TEXT("Center pad turns on at frame 6"),On0,6.,1e-6);
    TestNearlyEqual(TEXT("Center pad begins fade at frame 74"),Off0,74.,1e-6);
    TestNearlyEqual(TEXT("Outer radius-2 pad turns on at frame 10"),On2,10.,1e-6);
    TestNearlyEqual(TEXT("Outer radius-2 pad begins fade at frame 78"),Off2,78.,1e-6);

    // 3. Load actual combat-audio.json spells["35m"] and prove 0.000-frame delta across all 28 cues.
    FString AudioJsonText;
    TSharedPtr<FJsonObject> AudioRoot;
    const FString AudioPath=FPaths::ProjectContentDir()/TEXT("Remake/Data/combat-audio.json");
    if(!TestTrue(TEXT("Load combat-audio.json"),
        FFileHelper::LoadFileToString(AudioJsonText,*AudioPath)&&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(AudioJsonText),AudioRoot)&&AudioRoot.IsValid()))
        return false;

    const auto Spell35m=AudioRoot->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("35m"));
    TestTrue(TEXT("35m marked runtime_bound"),Spell35m->GetBoolField(TEXT("runtime_bound")));
    TArray<FDragonSfxCue> Source35m;
    for(const auto& V:Spell35m->GetArrayField(TEXT("cues")))
        Source35m.Add(FDragonSfxCue::Read(V->AsObject()));
    TestEqual(TEXT("35m source bank has 28 cues"),Source35m.Num(),28);

    TArray<FDragonSfxCue> RetimedM2;
    FString Error;
    if(!TestTrue(TEXT("m2 4-enemy 35m cue retiming succeeds"),DragonGargoyleMapCues(T4,Source35m,-1.f,RetimedM2,Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("m2 retiming produces exact 28 cues (5 + 5*4 + 3)"),RetimedM2.Num(),28);

    auto SortBySignature=[](TArray<FDragonSfxCue>& Arr){
        Arr.StableSort([](const FDragonSfxCue& A,const FDragonSfxCue& B){
            if(!FMath::IsNearlyEqual(A.Anchor,B.Anchor,1e-6))return A.Anchor<B.Anchor;
            return A.Asset<B.Asset;
        });
    };
    TArray<FDragonSfxCue> SortedSrc=Source35m,SortedOut=RetimedM2;
    SortBySignature(SortedSrc);
    SortBySignature(SortedOut);
    double MaxFrameDelta=0.;
    for(int32 I=0;I<28;++I)
    {
        TestEqual(FString::Printf(TEXT("Cue %d asset matches 35m"),I),SortedOut[I].Asset,SortedSrc[I].Asset);
        MaxFrameDelta=FMath::Max(MaxFrameDelta,FMath::Abs(SortedOut[I].Anchor-SortedSrc[I].Anchor)*24.);
    }
    TestNearlyEqual(TEXT("All 28 cues match 35m anchors to 0.000 frames"),MaxFrameDelta,0.,1e-5);

    // 4. Verify all-miss (5 + 5*4 = 25) and all-hit (5 + 6*4 = 29) cue counts.
    TArray<FDragonForbidMoment> AllMiss4=Base4;
    for(auto& R:AllMiss4)R.bMiss=true;
    FDragonGargoyleMapTimeline TAllMiss,TAllHit;
    TestTrue(TEXT("All-miss timeline builds"),TAllMiss.Build(AllMiss4,AllMiss4,AllMiss4,Center));
    TestTrue(TEXT("All-hit timeline builds"),TAllHit.Build(Base4,Base4,Base4,Center));

    TArray<FDragonSfxCue> OutMiss,OutHit;
    TestTrue(TEXT("All-miss cue retiming succeeds"),DragonGargoyleMapCues(TAllMiss,Source35m,1.f,OutMiss,Error));
    TestEqual(TEXT("All-miss emits 25 cues (5 + 5*4)"),OutMiss.Num(),25);
    TestTrue(TEXT("All-hit cue retiming succeeds"),DragonGargoyleMapCues(TAllHit,Source35m,1.f,OutHit,Error));
    TestEqual(TEXT("All-hit emits 29 cues (5 + 6*4)"),OutHit.Num(),29);

    // 5. Verify 12-enemy scaling inside |dx|+|dy|<=2 diamond & reject |dx|+|dy|>2.
    TArray<FDragonForbidMoment> Twelve;
    const FIntPoint Offsets12[]={{0,0},{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1},{-2,0},{2,0},{0,-2}};
    for(int32 I=0;I<12;++I)
        Twelve.Add(Make(11+I,Offsets12[I],FVector(Offsets12[I].X*100.,Offsets12[I].Y*100.,3.),0.));
    FDragonGargoyleMapTimeline T12;
    TestTrue(TEXT("12-enemy full diamond timeline builds cleanly"),T12.Build(Twelve,Twelve,Twelve,Center));
    // Each pass adds 3*(12-4)=24 frames: 407 + 72 = 479 frames.
    TestNearlyEqual(TEXT("12-enemy total frames scales deterministically to 479"),T12.TotalFrames,479.,1e-6);
    TArray<FDragonSfxCue> Out12;
    TestTrue(TEXT("12-enemy cue retiming succeeds"),DragonGargoyleMapCues(T12,Source35m,1.f,Out12,Error));
    TestEqual(TEXT("12-enemy all-hit emits 77 cues (5 + 6*12)"),Out12.Num(),77);

    FDragonGargoyleMapTimeline Invalid;
    TArray<FDragonForbidMoment> OutOfRange={Make(11,{2,1},{200.,100.,3.},0.)};
    TestFalse(TEXT("Out-of-diamond |dx|+|dy|=3 tile rejected"),Invalid.Build(OutOfRange,OutOfRange,OutOfRange,Center));
    return true;
}
