#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "DragonMusic.h"
#include "DragonRenderReadiness.h"
#include "DragonResidencySubsystem.h"
#include "DragonSpellVfx.h"
#include "DragonUiResources.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonOptBgmFlacParityTest,
    "DragonSwords.Optimization.BgmFlacLosslessParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonOptBgmFlacParityTest::RunTest(const FString&)
{
    FString JsonText;
    const FString ManifestPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/music.json");
    TestTrue(TEXT("music.json loads"), FFileHelper::LoadFileToString(JsonText, *ManifestPath));
    TSharedPtr<FJsonObject> Manifest;
    TestTrue(TEXT("music.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Manifest) && Manifest.IsValid());
    if (!Manifest) return false;

    TMap<FString, int32> UniqueTracks;
    for (const auto& Pair : Manifest->GetObjectField(TEXT("tracks"))->Values)
    {
        const TSharedPtr<FJsonObject> Track = Pair.Value->AsObject();
        for (const TCHAR* PartKey : {TEXT("intro"), TEXT("loop"), TEXT("full")})
        {
            const TSharedPtr<FJsonObject>* Part = nullptr;
            if (Track->TryGetObjectField(PartKey, Part) && Part && (*Part).IsValid())
            {
                UniqueTracks.Add((*Part)->GetStringField(TEXT("path")), (*Part)->GetIntegerField(TEXT("frames")));
            }
        }
    }
    TestEqual(TEXT("All 37 unique BGM tracks registered"), UniqueTracks.Num(), 37);

    for (const auto& Item : UniqueTracks)
    {
        const FString OpusPath = FPaths::ChangeExtension(FPaths::ProjectContentDir() / Item.Key, TEXT("opus"));
        const FString FlacPath = FPaths::ChangeExtension(FPaths::ProjectContentDir() / Item.Key, TEXT("flac"));
        TestTrue(*FString::Printf(TEXT("Encoded BGM (.opus or .flac) exists: %s"), *Item.Key),
            FPaths::FileExists(OpusPath) || FPaths::FileExists(FlacPath));
    }

    // Decode representative tracks and verify exact frame count parity against music.json
    for (const TCHAR* SampleRel : {
             TEXT("Remake/Audio/Music/town02.wav"),
             TEXT("Remake/Audio/Music/ch01.wav")})
    {
        const int32* ExpectedFrames = UniqueTracks.Find(SampleRel);
        TestNotNull(*FString::Printf(TEXT("Track registered in music.json: %s"), SampleRel), ExpectedFrames);
        if (!ExpectedFrames) continue;
        TArray<int16> Pcm;
        FString Err;
        const bool bOk = DragonReadMusicPcm(FPaths::ProjectContentDir() / SampleRel, Pcm, Err);
        TestTrue(*FString::Printf(TEXT("Decoded %s without error (%s)"), SampleRel, *Err), bOk && Err.IsEmpty());
        TestEqual(*FString::Printf(TEXT("Exact stereo PCM16 sample count for %s"), SampleRel), Pcm.Num(), (*ExpectedFrames) * 2);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonOptRdgParallelGuardTest,
    "DragonSwords.Optimization.RdgParallelExecuteScopedGuard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonOptRdgParallelGuardTest::RunTest(const FString&)
{
    FString MacIni;
    const FString IniPath = FPaths::ProjectConfigDir() / TEXT("Mac/MacEngine.ini");
    TestTrue(TEXT("MacEngine.ini readable"), FFileHelper::LoadFileToString(MacIni, *IniPath));
    TestTrue(TEXT("MacEngine.ini pins global r.RDG.ParallelExecute=0 on Metal SM6"), MacIni.Contains(TEXT("\nr.RDG.ParallelExecute=0")) || MacIni.StartsWith(TEXT("r.RDG.ParallelExecute=0")));
    TestFalse(TEXT("MacEngine.ini does not set global r.RDG.ParallelExecute=2"), MacIni.Contains(TEXT("\nr.RDG.ParallelExecute=2")) || MacIni.StartsWith(TEXT("r.RDG.ParallelExecute=2")));

    auto MakeSpellDef = [](int32 SpellId, const TCHAR* Seq)
    {
        auto Obj = MakeShared<FJsonObject>();
        Obj->SetNumberField(TEXT("spell"), SpellId);
        Obj->SetStringField(TEXT("sequence"), Seq);
        return Obj;
    };

    TestTrue(TEXT("GS15 requires RDG serial guard"), UDragonSpellVfx::RequiresRdgSerialGuard(MakeSpellDef(15, TEXT("/Game/Shared/GlobalSpells/GS15/SEQ_GS15.SEQ_GS15"))));
    TestTrue(TEXT("GS16 requires RDG serial guard"), UDragonSpellVfx::RequiresRdgSerialGuard(MakeSpellDef(16, TEXT("/Game/Shared/GlobalSpells/GS16/SEQ_GS16.SEQ_GS16"))));
    TestFalse(TEXT("GS01 does not require extra RDG serial guard"), UDragonSpellVfx::RequiresRdgSerialGuard(MakeSpellDef(1, TEXT("/Game/Shared/GlobalSpells/GS01/SEQ_GS01.SEQ_GS01"))));

    IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.ParallelExecute"));
    TestNotNull(TEXT("r.RDG.ParallelExecute CVar exists"), CVar);
    if (!CVar) return false;

    const int32 OrigVal = CVar->GetInt();

    // (a) Starting from default 0: Acquire -> 0 -> Release preserves 0 (never erroneously elevates to 2)
    CVar->Set(0, ECVF_SetByCode);
    bool bDefaultGuard = false;
    UDragonSpellVfx::AcquireScopedRdgSerialGuard(bDefaultGuard);
    TestEqual(TEXT("Default-0 Acquire keeps RDG at 0"), CVar->GetInt(), 0);
    TestEqual(TEXT("Default-0 guard refcount == 1"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 1);
    UDragonSpellVfx::ReleaseScopedRdgSerialGuard(bDefaultGuard);
    TestFalse(TEXT("Default-0 ownership cleared"), bDefaultGuard);
    TestEqual(TEXT("Default-0 Release preserves RDG at 0"), CVar->GetInt(), 0);
    TestEqual(TEXT("Default-0 guard refcount == 0"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 0);

    // (b) Starting from manual 2: nested Acquire -> 0 -> inner Release keeps 0 -> outer Release restores 2
    CVar->Set(2, ECVF_SetByCode);
    bool bOuter = false;
    bool bInner = false;
    UDragonSpellVfx::AcquireScopedRdgSerialGuard(bOuter);
    TestEqual(TEXT("Outer GS15/16 guard serializes RDG to 0"), CVar->GetInt(), 0);
    TestEqual(TEXT("Guard refcount == 1"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 1);

    UDragonSpellVfx::AcquireScopedRdgSerialGuard(bInner);
    TestEqual(TEXT("Nested variant guard keeps RDG at 0"), CVar->GetInt(), 0);
    TestEqual(TEXT("Guard refcount == 2"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 2);

    UDragonSpellVfx::ReleaseScopedRdgSerialGuard(bInner);
    TestFalse(TEXT("Inner ownership cleared"), bInner);
    TestEqual(TEXT("Outer guard still holds RDG at 0"), CVar->GetInt(), 0);
    TestEqual(TEXT("Guard refcount == 1 after inner release"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 1);

    UDragonSpellVfx::ReleaseScopedRdgSerialGuard(bOuter);
    TestFalse(TEXT("Outer ownership cleared"), bOuter);
    TestEqual(TEXT("RDG restored to pre-guard value 2"), CVar->GetInt(), 2);
    TestEqual(TEXT("Guard refcount == 0"), UDragonSpellVfx::ActiveRdgSerialGuardCount(), 0);

    // Idempotent double release check
    UDragonSpellVfx::ReleaseScopedRdgSerialGuard(bOuter);
    TestEqual(TEXT("Idempotent release keeps RDG at 2"), CVar->GetInt(), 2);

    CVar->Set(OrigVal, ECVF_SetByCode);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonOptCrispUiPrebakedTest,
    "DragonSwords.Optimization.CrispUiPrebakedMips",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonOptCrispUiPrebakedTest::RunTest(const FString&)
{
    const FString UiRoot = FPaths::ProjectContentDir() / TEXT("Remake/UI");
    TestTrue(TEXT("Theme PNG preserved for SHA-256 gates"), FPaths::FileExists(UiRoot / TEXT("Theme/camp_friend.png")));
    TestTrue(TEXT("Theme prebaked CMIP exists"), FPaths::FileExists(UiRoot / TEXT("Theme/camp_friend.cmip")));

    TArray<uint8> ThemeCmipBytes;
    TestTrue(TEXT("Load Theme CMIP"), FFileHelper::LoadFileToArray(ThemeCmipBytes, *(UiRoot / TEXT("Theme/camp_friend.cmip"))));
    TArray<FDragonCrispUiMipData> ThemeMips;
    FString Err;
    TestTrue(TEXT("Decode Theme CMIP without error"), DragonDecodeCrispUiContainerBytes(ThemeCmipBytes, ThemeMips, Err));
    TestTrue(TEXT("Theme CMIP has full mip chain down to 1x1"), ThemeMips.Num() > 1 && ThemeMips.Last().Width == 1 && ThemeMips.Last().Height == 1);

    TArray<FString> PortraitCmips;
    IFileManager::Get().FindFiles(PortraitCmips, *(UiRoot / TEXT("DialoguePortraits/*.cmip")), true, false);
    TestEqual(TEXT("All 878 DialoguePortraits prebaked to CMIP"), PortraitCmips.Num(), 878);
    if (!PortraitCmips.IsEmpty())
    {
        TArray<uint8> PortraitBytes;
        TestTrue(TEXT("Load DialoguePortrait CMIP"), FFileHelper::LoadFileToArray(PortraitBytes, *(UiRoot / TEXT("DialoguePortraits") / PortraitCmips[0])));
        TArray<FDragonCrispUiMipData> PortraitMips;
        TestTrue(TEXT("Decode 1024x1024 DialoguePortrait CMIP"), DragonDecodeCrispUiContainerBytes(PortraitBytes, PortraitMips, Err));
        TestEqual(TEXT("1024x1024 portrait has 11 mips"), PortraitMips.Num(), 11);
        TestEqual(TEXT("Base mip width 1024"), PortraitMips[0].Width, 1024);
        TestEqual(TEXT("Base mip height 1024"), PortraitMips[0].Height, 1024);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonOptRenderGateAndResidencyTest,
    "DragonSwords.Optimization.ResidencyCacheAndWarmRenderGate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonOptRenderGateAndResidencyTest::RunTest(const FString&)
{
    FDragonRenderGateState WarmGate;
    TestFalse(TEXT("Warm reentry waits if PSOs > 0"), WarmGate.ObserveWarmReentry(true, 3, 0, 0, true));
    for (int32 QuietIdx = 1; QuietIdx <= 5; ++QuietIdx)
    {
        TestFalse(FString::Printf(TEXT("Warm reentry quiet frame %d (< 6) not yet ready"), QuietIdx),
                  WarmGate.ObserveWarmReentry(true, 0, 0, 0, true));
    }
    TestTrue(TEXT("Warm reentry ready on frame >= 6 and 6 quiet frames once PSOs/shaders/assets/streaming == 0"),
             WarmGate.ObserveWarmReentry(true, 0, 0, 0, true));

    UStaticMesh* Sphere = DragonResolveOrLoad<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    TestNotNull(TEXT("DragonResolveOrLoad resolves Engine Sphere"), Sphere);
    return true;
}
#endif
