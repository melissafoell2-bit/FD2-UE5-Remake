#include "Misc/AutomationTest.h"
#include "SeraphMapTimeline.h"
#include "DragonSfx.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "DragonDataRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#if WITH_EDITOR
#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#endif
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSeraphMapTimelineTest,"DragonSwords.Spell.SeraphMapTimeline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSeraphMapTimelineTest::RunTest(const FString&)
{
    const FVector Center(0.,0.,3.);
    auto Make=[&](int32 Slot,FIntPoint Tile,FVector Pos,bool bMiss,bool bLethal,double Pan){
        FDragonSeraphMoment M;M.Slot=Slot;M.Tile=Tile;M.Position=Pos;M.bMiss=bMiss;M.bLethal=bLethal;M.Pan=Pan;return M;
    };

    // 1. Reproduce 5-bandit authored Ch02_GS32 schedule (10 rods, TsLast=116, Erupt=128, Vanish[4]=178, Exit0=186, Exit1=204, Frames=240).
    FDragonSeraphMapTimeline T5;
    TArray<FDragonSeraphMoment> Five={
        Make(20,{2,1},{200.,100.,3.},false,true,.25),
        Make(10,{0,0},{0.,0.,3.},false,true,0.),
        Make(11,{1,0},{100.,0.,3.},false,true,-.15),
        Make(8,{-1,1},{-100.,100.,3.},false,true,-.22),
        Make(9,{2,0},{200.,0.,3.},false,true,.18)
    };
    TestTrue(TEXT("5-bandit Ch02_GS32 build succeeds"),T5.Build(Center,Five));
    TestEqual(TEXT("Recipient count"),T5.Recipients.Num(),5);
    TestEqual(TEXT("Rod count (2*N)"),T5.Rods.Num(),10);
    TestEqual(TEXT("Closest slot ordered first"),T5.Recipients[0].Slot,10);
    TestEqual(TEXT("Farthest slot ordered last"),T5.Recipients[4].Slot,20);
    TestEqual(TEXT("First rod strike matches seed=32 authored frame 79"),T5.Rods[0].StrikeFrame,79.);
    TestEqual(TEXT("Last rod strike matches seed=32 authored frame 116"),T5.TsLast,116.);
    TestEqual(TEXT("Erupt frame is 128"),T5.Erupt,128.);
    TestEqual(TEXT("Last vanish is 178"),T5.LastVanish,178.);
    TestEqual(TEXT("Exit0 is 186"),T5.Exit0,186.);
    TestEqual(TEXT("Exit1 is 204"),T5.Exit1,204.);
    TestEqual(TEXT("Total frames is 240"),T5.Frames,240.);

    // 2. Mixed 6-target roster (lethal + durable survivor + genuine Fd2Core MISS) & dynamic audio retiming.
    FDragonSeraphMapTimeline T6;
    TArray<FDragonSeraphMoment> Six={
        Make(10,{0,0},{0.,0.,3.},false,true,0.),
        Make(11,{1,0},{100.,0.,3.},false,false,-.2),
        Make(12,{-1,0},{-100.,0.,3.},false,true,.2),
        Make(13,{0,1},{0.,100.,3.},false,false,-.1),
        Make(14,{0,-1},{0.,-100.,3.},false,true,.1),
        Make(15,{2,1},{200.,100.,3.},true,false,.35)
    };
    TestTrue(TEXT("6-target mixed+miss build succeeds"),T6.Build(Center,Six));
    TestEqual(TEXT("Hit count is 5"),T6.HitCount,5);
    TestEqual(TEXT("Miss count is 1"),T6.MissCount,1);
    TestEqual(TEXT("Lethal count is 3"),T6.LethalCount,3);
    TestEqual(TEXT("12 rods generated"),T6.Rods.Num(),12);

    const auto* Lethal=T6.Find(10);
    const auto* Surv=T6.Find(11);
    const auto* Miss=T6.Find(15);
    TestNotNull(TEXT("Lethal found"),Lethal);
    TestNotNull(TEXT("Survivor found"),Surv);
    TestNotNull(TEXT("Miss found"),Miss);

    const FVector Side(1.,0.,0.);
    const auto PoseMissMid=FDragonSeraphMapTimeline::EvaluateUnitPose(*Miss,Side,Miss->Erupt+5.);
    TestTrue(TEXT("Miss recipient sidesteps at eruption"),PoseMissMid.Offset.X>15.);
    const auto PoseMissEnd=FDragonSeraphMapTimeline::EvaluateUnitPose(*Miss,Side,T6.Frames);
    TestFalse(TEXT("Miss recipient never vanishes"),PoseMissEnd.bHidden);
    const auto PoseSurvEnd=FDragonSeraphMapTimeline::EvaluateUnitPose(*Surv,Side,T6.Frames);
    TestFalse(TEXT("Durable survivor never vanishes"),PoseSurvEnd.bHidden);
    TestEqual(TEXT("Durable survivor scale stays 1"),PoseSurvEnd.ScaleMultiplier,1.);
    const auto PoseLethalEnd=FDragonSeraphMapTimeline::EvaluateUnitPose(*Lethal,Side,T6.Frames);
    TestTrue(TEXT("Lethal target hidden after vanish+1"),PoseLethalEnd.bHidden);

    // Build 26-cue 32m bank & verify 4 intro + 12 rods (templates 0..9 + 0..1 -> 14 + 3 = 17 cues) + 3 erupt + 3 lethal deaths = 27 cues.
    TArray<FDragonSfxCue> Bank;
    const TCHAR* IntroTags[4]={TEXT("施法/天门"),TEXT("天堂钟声"),TEXT("六翼展开"),TEXT("六翼/扇")};
    for(int32 I=0;I<4;++I)
    {
        FDragonSfxCue C;C.Key=I;C.Tag=IntroTags[I];C.Anchor=(8+I*6)/24.;C.Start=C.Anchor;C.Pan=.3f;
        if(I==1){C.bHasCut=true;C.Cut=138./24.;C.CutSeconds=.5;}
        Bank.Add(C);
    }
    const TCHAR* RodTags[14]={
        TEXT("羽刃1"),TEXT("羽刃1/圣"),TEXT("羽刃2"),TEXT("羽刃3"),TEXT("羽刃4"),TEXT("羽刃4/圣"),
        TEXT("羽刃5"),TEXT("羽刃6"),TEXT("羽刃7"),TEXT("羽刃7/圣"),TEXT("羽刃8"),TEXT("羽刃9"),TEXT("羽刃10"),TEXT("羽刃10/圣")
    };
    const double RodFrames[14]={79,79,85,88,91,91,97,99,104,104,107,111,116,116};
    for(int32 I=0;I<14;++I)
    {
        FDragonSfxCue C;C.Key=4+I;C.Tag=RodTags[I];C.Anchor=RodFrames[I]/24.;C.Start=C.Anchor-.02;Bank.Add(C);
    }
    const TCHAR* EruptTags[3]={TEXT("圣焰审判"),TEXT("圣焰/火"),TEXT("圣焰/雷")};
    const double EruptFrames[3]={128,128,130};
    for(int32 I=0;I<3;++I)
    {
        FDragonSfxCue C;C.Key=18+I;C.Tag=EruptTags[I];C.Anchor=EruptFrames[I]/24.;C.Start=C.Anchor-.05;Bank.Add(C);
    }
    for(int32 I=0;I<5;++I)
    {
        FDragonSfxCue C;C.Key=21+I;C.Tag=FString::Printf(TEXT("Bandit%d/退场"),I);C.Anchor=(160+3*I)/24.;C.Start=C.Anchor-.1;Bank.Add(C);
    }

    TArray<FDragonSfxCue> Out;FString Error;
    TestTrue(TEXT("Dynamic 32m audio retiming succeeds"),DragonSeraphMapCues(T6,Bank,-.5f,Out,Error));
    TestEqual(TEXT("Cue count matches 4 intro + 17 rod + 3 erupt + 3 lethal death = 27"),Out.Num(),27);

    int32 DeathCues=0;bool bSurvivorDeath=false,bMissDeath=false;
    for(const auto& C:Out)
    {
        if(C.Tag.EndsWith(TEXT("/退场")))++DeathCues;
        bSurvivorDeath|=(C.Tag==TEXT("slot11/退场")||C.Tag==TEXT("slot13/退场"));
        bMissDeath|=(C.Tag==TEXT("slot15/退场"));
    }
    TestEqual(TEXT("Only 3 lethal targets emit death cues"),DeathCues,3);
    TestFalse(TEXT("Survivors emit zero death cues"),bSurvivorDeath);
    TestFalse(TEXT("Miss recipient emits zero death cues"),bMissDeath);

    // 3. Reject out-of-diamond tile (|dx|+|dy| > 3) or contradictory miss+lethal.
    FDragonSeraphMapTimeline Invalid;
    TestFalse(TEXT("Out-of-diamond tile rejected"),Invalid.Build(Center,{Make(1,{3,1},{300.,100.,3.},false,true,0.)}));
    TestFalse(TEXT("Miss+lethal contradiction rejected"),Invalid.Build(Center,{Make(1,{0,0},{0.,0.,3.},true,true,0.)}));
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonSeraphExposureCalibrationTest,
    "DragonSwords.Spell.SeraphExposureCalibration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDragonSeraphExposureCalibrationTest::RunTest(const FString&)
{
    FDragonDataRegistry Registry;
    FString InitError;
    if (!TestTrue(TEXT("Initialize data registry for Spell 32 Seraphim audit"),
                  Registry.Initialize(FDragonDataRegistry::DefaultDataDir(), InitError)))
    {
        AddError(InitError);
        return false;
    }

    const TSharedPtr<FJsonObject> Spell32 = Registry.GetSpell(32);
    if (!TestTrue(TEXT("Spell 32 (Seraphim) shard loads"), Spell32.IsValid()))
    {
        return false;
    }
    TestEqual(TEXT("Spell 32 route is summon_world"), Spell32->GetStringField(TEXT("rule_route")), FString(TEXT("summon_world")));

    // 1. Verify Summoner Yuni (Form 52) eligibility on Spell 32.
    bool bHasForm52 = false;
    const TArray<TSharedPtr<FJsonValue>>* ReqForms = nullptr;
    if (Spell32->TryGetArrayField(TEXT("required_forms"), ReqForms) && ReqForms)
    {
        for (const auto& V : *ReqForms)
        {
            if (int32(V->AsNumber()) == 52)
            {
                bHasForm52 = true;
            }
        }
    }
    TestTrue(TEXT("Spell 32 requires Summoner Yuni (Form 52)"), bHasForm52);

    // 2. Verify 3D battle camera AutoExposureBias & BloomIntensity curves prevent white-out clipping.
    const TSharedPtr<FJsonObject> CamCurves = Spell32->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"));
    const TArray<TSharedPtr<FJsonValue>>* ExposureKeys = nullptr;
    if (!TestTrue(TEXT("Spell 32 camera has PostProcessSettings.AutoExposureBias curve"),
                  CamCurves->TryGetArrayField(TEXT("PostProcessSettings.AutoExposureBias"), ExposureKeys) && ExposureKeys && !ExposureKeys->IsEmpty()))
    {
        return false;
    }
    double MaxExposureBias = -999.0;
    double MinExposureBias = 999.0;
    for (const auto& PairVal : *ExposureKeys)
    {
        const auto& Pt = PairVal->AsArray();
        if (Pt.Num() >= 2)
        {
            MaxExposureBias = FMath::Max(MaxExposureBias, Pt[1]->AsNumber());
            MinExposureBias = FMath::Min(MinExposureBias, Pt[1]->AsNumber());
        }
    }
    TestTrue(FString::Printf(TEXT("Spell 32 AutoExposureBias peak is calibrated against white-out (got %.4f, expected [0.25, 0.50])"), MaxExposureBias),
             MaxExposureBias >= 0.25 && MaxExposureBias <= 0.50);
    TestTrue(TEXT("Spell 32 AutoExposureBias baseline stays >= 0.0"), MinExposureBias >= -1e-4);

    const TArray<TSharedPtr<FJsonValue>>* BloomKeys = nullptr;
    if (!TestTrue(TEXT("Spell 32 camera has PostProcessSettings.BloomIntensity curve"),
                  CamCurves->TryGetArrayField(TEXT("PostProcessSettings.BloomIntensity"), BloomKeys) && BloomKeys && !BloomKeys->IsEmpty()))
    {
        return false;
    }
    double MaxBloom = 0.0;
    for (const auto& PairVal : *BloomKeys)
    {
        const auto& Pt = PairVal->AsArray();
        if (Pt.Num() >= 2)
        {
            MaxBloom = FMath::Max(MaxBloom, Pt[1]->AsNumber());
        }
    }
    TestTrue(FString::Printf(TEXT("Spell 32 BloomIntensity peak is capped <= 0.90 (got %.4f)"), MaxBloom),
             MaxBloom >= 0.50 && MaxBloom <= 0.90);

    // 3. Verify Tactical Map configuration stays clean (30 chapters, 25-tile diamond area=3, no exposure spike).
    const TSharedPtr<FJsonObject>* MapBlock = nullptr;
    if (!TestTrue(TEXT("Spell 32 carries map block"), Spell32->TryGetObjectField(TEXT("map"), MapBlock) && MapBlock && MapBlock->IsValid()))
    {
        return false;
    }
    TestEqual(TEXT("Spell 32 map diamond area radius is 3"), int32((*MapBlock)->GetNumberField(TEXT("area"))), 3);
    TestEqual(TEXT("Spell 32 map lights_by_level covers all 30 chapters"), (*MapBlock)->GetObjectField(TEXT("lights_by_level"))->Values.Num(), 30);

#if WITH_EDITOR
    // 4. Verify exclusive Seraphim Body & Head MaterialInstances carry soft-shoulder highlight compression & roughness floor,
    //    while MI_A32_Wings remains isolated on M_Wings.
    auto* MasterA32 = LoadObject<UMaterial>(nullptr, TEXT("/Game/Shared/Material/ab46545420f4/M_GFX_A32PBR.M_GFX_A32PBR"));
    auto* MiBody = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/dfdb95ef9c5a/MI_A32_Body.MI_A32_Body"));
    auto* MiHead = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/d1488081a5a6/MI_A32_Head.MI_A32_Head"));
    auto* MiWings = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/5ff410ed3ffa/MI_A32_Wings.MI_A32_Wings"));
    if (!TestNotNull(TEXT("M_GFX_A32PBR loads"), MasterA32) ||
        !TestNotNull(TEXT("MI_A32_Body loads"), MiBody) ||
        !TestNotNull(TEXT("MI_A32_Head loads"), MiHead) ||
        !TestNotNull(TEXT("MI_A32_Wings loads"), MiWings))
    {
        return false;
    }

    TestEqual(TEXT("MI_A32_Body root material is M_GFX_A32PBR"),
              static_cast<const UMaterial*>(MiBody->GetMaterial()), static_cast<const UMaterial*>(MasterA32));
    TestEqual(TEXT("MI_A32_Head root material is M_GFX_A32PBR"),
              static_cast<const UMaterial*>(MiHead->GetMaterial()), static_cast<const UMaterial*>(MasterA32));
    TestNotEqual(TEXT("MI_A32_Wings stays isolated from M_GFX_A32PBR"),
                 static_cast<const UMaterial*>(MiWings->GetMaterial()), static_cast<const UMaterial*>(MasterA32));

    struct FSeraphMiExpectation
    {
        UMaterialInstanceConstant* Mi;
        const TCHAR* Name;
        float Gain;
        float Knee;
        float Gamma;
        float GoldPreserve;
        float MinRoughness;
        float SpecularScale;
    };
    const FSeraphMiExpectation Specs[] = {
        {MiBody, TEXT("MI_A32_Body"), 1.16f, 1.66f, 0.96f, 1.32f, 0.72f, 0.34f},
        {MiHead, TEXT("MI_A32_Head"), 0.92f, 1.12f, 1.15f, 1.28f, 0.78f, 0.32f},
    };
    for (const FSeraphMiExpectation& S : Specs)
    {
        for (const TCHAR* TexParam : {TEXT("BaseTex"), TEXT("ORMTex"), TEXT("NormalTex")})
        {
            UTexture* Tex = nullptr;
            if (!TestTrue(FString::Printf(TEXT("%s resolves texture '%s'"), S.Name, TexParam),
                          S.Mi->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(TexParam)), Tex) && Tex != nullptr))
            {
                return false;
            }
        }
        auto CheckScalar = [&](const TCHAR* ParamName, float Expected) -> bool
        {
            float Actual = -1.f;
            if (!TestTrue(FString::Printf(TEXT("%s resolves scalar '%s'"), S.Name, ParamName),
                          S.Mi->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(ParamName)), Actual)))
            {
                return false;
            }
            return TestTrue(FString::Printf(TEXT("%s.%s == %.3f (got %.3f)"), S.Name, ParamName, Expected, Actual),
                            FMath::IsNearlyEqual(Actual, Expected, 0.02f));
        };
        if (!CheckScalar(TEXT("AlbedoGain"), S.Gain) ||
            !CheckScalar(TEXT("AlbedoKnee"), S.Knee) ||
            !CheckScalar(TEXT("AlbedoGamma"), S.Gamma) ||
            !CheckScalar(TEXT("GoldPreserve"), S.GoldPreserve) ||
            !CheckScalar(TEXT("MinRoughness"), S.MinRoughness) ||
            !CheckScalar(TEXT("SpecularScale"), S.SpecularScale))
        {
            return false;
        }
    }
#endif
    return true;
}
#endif
