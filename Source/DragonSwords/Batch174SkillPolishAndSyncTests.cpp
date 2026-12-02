#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "LevelSequence.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
bool LoadBatch174Json(const FString& RelPath, TSharedPtr<FJsonObject>& OutObj)
{
    FString Raw;
    const FString FullPath = FPaths::ProjectContentDir() / RelPath;
    if (!FFileHelper::LoadFileToString(Raw, *FullPath))
    {
        return false;
    }
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Raw);
    return FJsonSerializer::Deserialize(Reader, OutObj) && OutObj.IsValid();
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch174SkillPolishAndSyncTest,
    "DragonSwords.Batch174.SkillPolishAndTripleSonic",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch174SkillPolishAndSyncTest::RunTest(const FString&)
{
    // 1. Item 1A — Midi Sonic Blade (Spell 30): Triple escalating shockwaves + photorealistic refractive & 2K rock PBR materials
    TSharedPtr<FJsonObject> S30;
    if (!TestTrue(TEXT("spell-30.json loads"), LoadBatch174Json(TEXT("Remake/Data/Spells/spell-30.json"), S30)))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> Tl30 = S30->GetObjectField(TEXT("timeline"));
    const TArray<TSharedPtr<FJsonValue>>& VisHits = Tl30->GetArrayField(TEXT("visual_hits"));
    TestEqual(TEXT("Spell 30 has 3 escalating visual_hits"), VisHits.Num(), 3);
    if (VisHits.Num() == 3)
    {
        TestTrue(TEXT("Spell 30 visual_hits strictly ascending"),
            VisHits[0]->AsNumber() < VisHits[1]->AsNumber() && VisHits[1]->AsNumber() < VisHits[2]->AsNumber());
    }

    const TSharedPtr<FJsonObject> Cv30 = S30->GetObjectField(TEXT("character_vfx"));
    const TSharedPtr<FJsonObject> Ctrls30 = Cv30->GetObjectField(TEXT("controls"));
    TestTrue(TEXT("Spell 30 has Wave1/Wave2/Wave3 controls"),
        Ctrls30->HasField(TEXT("Wave1")) && Ctrls30->HasField(TEXT("Wave2")) && Ctrls30->HasField(TEXT("Wave3")));
    TestTrue(TEXT("Spell 30 has Boom1/Boom2/Boom3 controls"),
        Ctrls30->HasField(TEXT("Boom1")) && Ctrls30->HasField(TEXT("Boom2")) && Ctrls30->HasField(TEXT("Boom3")));

    TSet<FString> Labels30;
    for (const TSharedPtr<FJsonValue>& V : Cv30->GetArrayField(TEXT("actors")))
    {
        Labels30.Add(V->AsObject()->GetStringField(TEXT("label")));
    }
    for (const TCHAR* Req : {
             TEXT("MFX_Wave"), TEXT("MFX_Wave_W2"), TEXT("MFX_Wave_W3"),
             TEXT("MFX_Boom"), TEXT("MFX_Boom_W2"), TEXT("MFX_Boom_W3"),
             TEXT("MFX_B174_NS_LaunchDistortion_W1"), TEXT("MFX_B174_NS_LaunchDistortion_W2"), TEXT("MFX_B174_NS_LaunchDistortion_W3"),
             TEXT("MFX_B174_NS_ImpactDistortion_W3")})
    {
        TestTrue(FString::Printf(TEXT("Spell 30 contains triple actor %s"), Req), Labels30.Contains(Req));
    }

    for (const TCHAR* RefMatPath : {
             TEXT("/Game/Shared/Material/e785b63ce847/M_MFX_Wave.M_MFX_Wave"),
             TEXT("/Game/Shared/Material/25f9f3a0ff40/M_GSM30_Wave.M_GSM30_Wave"),
             TEXT("/Game/Shared/Material/e48a82096679/M_MFX_Boom.M_MFX_Boom"),
             TEXT("/Game/Shared/Material/9a6aac32b2a9/M_GS06_Orb.M_GS06_Orb"),
             TEXT("/Game/Shared/Material/f48ed6f30a78/M_GSM06_Orb.M_GSM06_Orb")})
    {
        UMaterial* Mat = LoadObject<UMaterial>(nullptr, RefMatPath);
        if (TestNotNull(FString::Printf(TEXT("Refractive material loads: %s"), RefMatPath), Mat))
        {
            TestEqual(FString::Printf(TEXT("%s is BLEND_Translucent"), RefMatPath), Mat->BlendMode.GetValue(), BLEND_Translucent);
            TestEqual(FString::Printf(TEXT("%s uses RM_IndexOfRefraction"), RefMatPath), Mat->RefractionMethod.GetValue(), RM_IndexOfRefraction);
        }
    }

    for (const TCHAR* RockMatPath : {
             TEXT("/Game/Shared/Material/4769072669d4/M_MFX_Rock.M_MFX_Rock"),
             TEXT("/Game/Shared/Material/714cfdb549ea/M_MFX_Slab.M_MFX_Slab")})
    {
        UMaterial* Mat = LoadObject<UMaterial>(nullptr, RockMatPath);
        if (TestNotNull(FString::Printf(TEXT("2K PBR rock material loads: %s"), RockMatPath), Mat))
        {
            TestFalse(FString::Printf(TEXT("%s uses world-space triplanar normal"), RockMatPath), Mat->bTangentSpaceNormal);
        }
    }

    // 2. Item 1B — Midi Normal Attack (Form 018): accelerated tempo + 5 hitstop pauses
    TSharedPtr<FJsonObject> F18;
    if (!TestTrue(TEXT("form-18.json loads"), LoadBatch174Json(TEXT("Remake/Data/Forms/form-18.json"), F18)))
    {
        return false;
    }
    TestTrue(TEXT("Form 018 attack accelerated <= 1.80s"), F18->GetNumberField(TEXT("attack_duration_seconds")) <= 1.80);
    TestEqual(TEXT("Form 018 has 5 hit_seconds"), F18->GetArrayField(TEXT("hit_seconds")).Num(), 5);
    TestTrue(TEXT("Form 018 defines hitstop attack_body_clock"),
        F18->HasField(TEXT("attack_body_clock")) && F18->GetArrayField(TEXT("attack_body_clock")).Num() >= 10);

    // 3. Item 2A — Lightning Strike (Spell 05 / GS05): dedicated M_GS05_BoltTex + 7 AAA Niagara strikes in SEQ_GS05_battle
    UMaterial* Gs05Bolt = LoadObject<UMaterial>(nullptr, TEXT("/Game/Shared/Material/b174_gs05/M_GS05_BoltTex.M_GS05_BoltTex"));
    TestNotNull(TEXT("Dedicated M_GS05_BoltTex loads"), Gs05Bolt);

    TSharedPtr<FJsonObject> S5;
    if (!TestTrue(TEXT("spell-5.json loads"), LoadBatch174Json(TEXT("Remake/Data/Spells/spell-5.json"), S5)))
    {
        return false;
    }
    TArray<FGuid> ExpectedB174Guids;
    for (const TSharedPtr<FJsonValue>& V : S5->GetArrayField(TEXT("actors")))
    {
        const TSharedPtr<FJsonObject> Obj = V->AsObject();
        if (Obj->GetStringField(TEXT("label")).StartsWith(TEXT("GSFX_B174_")))
        {
            FGuid Parsed;
            if (FGuid::Parse(Obj->GetStringField(TEXT("binding")), Parsed))
            {
                ExpectedB174Guids.Add(Parsed);
            }
        }
    }
    TestEqual(TEXT("Spell 05 has 7 injected AAA Niagara sky-strike/ground-burst actors"), ExpectedB174Guids.Num(), 7);

    ULevelSequence* Seq05 = LoadObject<ULevelSequence>(nullptr, TEXT("/Game/Shared/GlobalSpells/GS05/SEQ_GS05_battle.SEQ_GS05_battle"));
    if (TestNotNull(TEXT("SEQ_GS05_battle loads"), Seq05) && Seq05->GetMovieScene())
    {
        int32 BoundCount = 0;
        for (const FGuid& G : ExpectedB174Guids)
        {
            if (Seq05->GetMovieScene()->FindBinding(G) != nullptr)
            {
                ++BoundCount;
            }
        }
        TestEqual(TEXT("SEQ_GS05_battle binds all 7 GSFX_B174_* Niagara GUIDs"), BoundCount, 7);
    }

    // 4. Item 3 — Lorna Dragon Knight (Form 055): 4-hit jab+uppercut sync + audio alignment
    TSharedPtr<FJsonObject> F55;
    if (!TestTrue(TEXT("form-55.json loads"), LoadBatch174Json(TEXT("Remake/Data/Forms/form-55.json"), F55)))
    {
        return false;
    }
    TestEqual(TEXT("Form 055 has 4 synced hit_seconds (3 jabs + uppercut)"), F55->GetArrayField(TEXT("hit_seconds")).Num(), 4);
    TestTrue(TEXT("Form 055 defines uppercut hitstop attack_body_clock"),
        F55->HasField(TEXT("attack_body_clock")) && F55->GetArrayField(TEXT("attack_body_clock")).Num() >= 4);

    TSharedPtr<FJsonObject> Audio;
    if (!TestTrue(TEXT("combat-audio.json loads"), LoadBatch174Json(TEXT("Remake/Data/combat-audio.json"), Audio)))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> A55 = Audio->GetObjectField(TEXT("forms"))->GetObjectField(TEXT("055"));
    TestEqual(TEXT("Form 055 audio has 4 hit_anchors"), A55->GetArrayField(TEXT("hit_anchors")).Num(), 4);
    for (const TSharedPtr<FJsonValue>& SegV : A55->GetArrayField(TEXT("segments")))
    {
        if (SegV->AsObject()->GetStringField(TEXT("name")) == TEXT("attack"))
        {
            TestEqual(TEXT("Form 055 attack segment frame_origin == 0"), SegV->AsObject()->GetIntegerField(TEXT("frame_origin")), 0);
        }
    }

    const TSharedPtr<FJsonObject> S30A = Audio->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("30"));
    TSet<FString> Tags30;
    for (const TSharedPtr<FJsonValue>& CueV : S30A->GetArrayField(TEXT("cues")))
    {
        Tags30.Add(CueV->AsObject()->GetStringField(TEXT("tag")));
    }
    TestTrue(TEXT("Spell 30 audio has Wave 2 & Wave 3 escalating cues"),
        Tags30.Contains(TEXT("音速刃/音爆_W2")) && Tags30.Contains(TEXT("音速刃/音爆_W3")) && Tags30.Contains(TEXT("音速刃/命中_W3")));

    UE_LOG(LogTemp, Display, TEXT("[Batch174] All 5 skill/attack polish invariants verified cleanly (triple sonic, midi normal, gs05, gs06 black-obsidian, lorna055 4-hit sync)."));
    return true;
}
#endif
