#if WITH_DEV_AUTOMATION_TESTS
#include "DragonDataRegistry.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace
{
FString ComputeSha256Hex(const TArray<uint8>& Data)
{
    static const uint32 K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    auto RotR = [](uint32 X, uint32 N) { return (X >> N) | (X << (32u - N)); };
    uint32 H[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    TArray<uint8> Msg = Data;
    const uint64 BitLen = uint64(Data.Num()) * 8ull;
    Msg.Add(0x80u);
    while ((Msg.Num() % 64) != 56) Msg.Add(0u);
    for (int32 I = 7; I >= 0; --I) Msg.Add(uint8((BitLen >> (I * 8)) & 0xffu));

    for (int32 Off = 0; Off < Msg.Num(); Off += 64)
    {
        uint32 W[64];
        for (int32 I = 0; I < 16; ++I)
        {
            const int32 P = Off + I * 4;
            W[I] = (uint32(Msg[P]) << 24) | (uint32(Msg[P + 1]) << 16) | (uint32(Msg[P + 2]) << 8) | uint32(Msg[P + 3]);
        }
        for (int32 I = 16; I < 64; ++I)
        {
            const uint32 S0 = RotR(W[I - 15], 7) ^ RotR(W[I - 15], 18) ^ (W[I - 15] >> 3);
            const uint32 S1 = RotR(W[I - 2], 17) ^ RotR(W[I - 2], 19) ^ (W[I - 2] >> 10);
            W[I] = W[I - 16] + S0 + W[I - 7] + S1;
        }
        uint32 A = H[0], B = H[1], C = H[2], D = H[3], E = H[4], F = H[5], G = H[6], HH = H[7];
        for (int32 I = 0; I < 64; ++I)
        {
            const uint32 S1 = RotR(E, 6) ^ RotR(E, 11) ^ RotR(E, 25);
            const uint32 Ch = (E & F) ^ ((~E) & G);
            const uint32 Temp1 = HH + S1 + Ch + K[I] + W[I];
            const uint32 S0 = RotR(A, 2) ^ RotR(A, 13) ^ RotR(A, 22);
            const uint32 Maj = (A & B) ^ (A & C) ^ (B & C);
            const uint32 Temp2 = S0 + Maj;
            HH = G; G = F; F = E; E = D + Temp1; D = C; C = B; B = A; A = Temp1 + Temp2;
        }
        H[0] += A; H[1] += B; H[2] += C; H[3] += D;
        H[4] += E; H[5] += F; H[6] += G; H[7] += HH;
    }
    return FString::Printf(TEXT("%08x%08x%08x%08x%08x%08x%08x%08x"),
        H[0], H[1], H[2], H[3], H[4], H[5], H[6], H[7]);
}

FString ToObjPath(const FString& P)
{
    return P.Contains(TEXT(".")) ? P : P + TEXT(".") + FPaths::GetBaseFilename(P);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonWaveERegistriesAndAssetsTest,
    "DragonSwords.WaveE.RegistriesAndAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonWaveERegistriesAndAssetsTest::RunTest(const FString&)
{
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();
    auto LoadJson = [&](const FString& FullPath, TSharedPtr<FJsonObject>& Out) -> bool
    {
        FString Text;
        return FFileHelper::LoadFileToString(Text, *FullPath) &&
               FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
    };

    TSharedPtr<FJsonObject> SkyKey, Ending, Tac, Portraits;
    if (!TestTrue(TEXT("Load sky-key.json"), LoadJson(DataDir / TEXT("sky-key.json"), SkyKey))) return false;
    if (!TestTrue(TEXT("Load ending-data.json"), LoadJson(DataDir / TEXT("ending-data.json"), Ending))) return false;
    if (!TestTrue(TEXT("Load tactical-registry.json"), LoadJson(DataDir / TEXT("tactical-registry.json"), Tac))) return false;
    if (!TestTrue(TEXT("Load DialoguePortraits/manifest.json"), LoadJson(FPaths::ProjectContentDir() / TEXT("Remake/UI/DialoguePortraits/manifest.json"), Portraits))) return false;

    const auto Assets = SkyKey->GetObjectField(TEXT("assets"));
    TestEqual(TEXT("sky-key.json has 30 canonical shared assets"), Assets->Values.Num(), 30);
    for (const auto& Pair : Assets->Values)
    {
        const FString ObjPath = ToObjPath(Pair.Value->AsString());
        const FString Pkg = FPackageName::ObjectPathToPackageName(ObjPath);
        TestTrue(FString::Printf(TEXT("sky-key asset %s is deduplicated under /Game/Shared/: %s"), *Pair.Key, *Pkg), Pkg.StartsWith(TEXT("/Game/Shared/")));
        if (!TestTrue(FString::Printf(TEXT("sky-key package exists: %s"), *Pkg), FPackageName::DoesPackageExist(Pkg))) return false;
        if (!TestNotNull(FString::Printf(TEXT("sky-key object loads cleanly: %s"), *ObjPath), LoadObject<UObject>(nullptr, *ObjPath))) return false;
    }

    const FString EndingLvl = Ending->GetStringField(TEXT("ending_level"));
    const FString Field30Lvl = Ending->GetStringField(TEXT("field30_level"));
    TestEqual(TEXT("ending_level canonical path"), EndingLvl, FString(TEXT("/Game/Story/Maps/L_Ending")));
    TestEqual(TEXT("field30_level canonical path"), Field30Lvl, FString(TEXT("/Game/Story/Maps/L_Field30")));
    TestTrue(TEXT("L_Ending package exists"), FPackageName::DoesPackageExist(EndingLvl));
    TestTrue(TEXT("L_Field30 package exists"), FPackageName::DoesPackageExist(Field30Lvl));
    TestEqual(TEXT("All 32 party epilogues present"), Ending->GetObjectField(TEXT("epilogues"))->Values.Num(), 32);

    for (const TCHAR* BranchKey : {TEXT("ending27"), TEXT("ending30")})
    {
        const auto Branch = Ending->GetObjectField(BranchKey);
        const auto& Caps = Branch->GetArrayField(TEXT("captions"));
        TestEqual(FString::Printf(TEXT("%s has 3 caption groups"), BranchKey), Caps.Num(), 3);
        for (int32 G = 0; G < Caps.Num(); ++G)
        {
            for (const auto& EntryV : Caps[G]->AsArray())
            {
                const auto& Segs = EntryV->AsArray();
                TestTrue(FString::Printf(TEXT("%s group %d entry has valid segment objects"), BranchKey, G), Segs.Num() > 0 && Segs[0]->AsObject().IsValid());
            }
        }
    }

    const auto MapsObj = Tac->GetObjectField(TEXT("maps"));
    TestEqual(TEXT("tactical-registry.json registers 31 maps (0..30)"), MapsObj->Values.Num(), 31);
    const auto Map30 = MapsObj->GetObjectField(TEXT("30"));
    TestEqual(TEXT("Map 30 level is L_Field30"), Map30->GetStringField(TEXT("level")), Field30Lvl);
    TestEqual(TEXT("Map 30 registers 126 forms"), Map30->GetObjectField(TEXT("forms"))->Values.Num(), 126);

    for (int32 M = 0; M <= 30; ++M)
    {
        const auto MapEntry = MapsObj->GetObjectField(FString::FromInt(M));
        const auto Silva = MapEntry->GetObjectField(TEXT("forms"))->GetObjectField(TEXT("24"));
        FString CastAnim;
        if (!TestTrue(FString::Printf(TEXT("Map %d Silva form 24 has cast anim"), M), Silva->TryGetStringField(TEXT("cast"), CastAnim) && !CastAnim.IsEmpty())) return false;
        const TSharedPtr<FJsonObject>* FP = nullptr;
        if (!TestTrue(FString::Printf(TEXT("Map %d Silva form 24 has float_prop"), M), Silva->TryGetObjectField(TEXT("float_prop"), FP))) return false;
        if (M == 20)
        {
            TestNotNull(TEXT("Silva cast animation loads"), LoadObject<UObject>(nullptr, *ToObjPath(CastAnim)));
            TestNotNull(TEXT("Silva floating staff mesh loads"), LoadObject<UObject>(nullptr, *ToObjPath((*FP)->GetStringField(TEXT("mesh")))));
        }
    }

    TestEqual(TEXT("All 134 CC DialoguePortraits registered"), Portraits->GetObjectField(TEXT("forms"))->Values.Num(), 134);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonWaveEFd2CoreZeroDriftTest,
    "DragonSwords.WaveE.Fd2CoreZeroDrift",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonWaveEFd2CoreZeroDriftTest::RunTest(const FString&)
{
    struct FExpectedHash { const TCHAR* RelPath; const TCHAR* Sha256; };
    static const FExpectedHash Expected[25] = {
        {TEXT("Source/Fd2Core/Fd2Core.Build.cs"), TEXT("70494b0898324e791c09a8388b1bb7f6e015ce78d91a7a944af97c3380d15b2b")},
        // Batch 181: 1-line DOS-fidelity fix in Game::UseItem (line 489) to use RayTargets() when item->useLine is true
        // (matching Fd2SourceAi.cpp:81 & DOS 12140/12FC8; previous hash 0bae845a71e066f722b8b18e3ce897fee03c558a464c5a0385860733a911e782).
        {TEXT("Source/Fd2Core/Private/Fd2Core.cpp"), TEXT("56b68b6f9568a1972ae8a622c773a87227a667deb4f724fa27b5cf323e0d95dc")},
        {TEXT("Source/Fd2Core/Private/Fd2CoreModule.cpp"), TEXT("d3bb6b1e07510da959fcf89965944e22763197bf07e8a0a6842eca1b2197d418")},
        {TEXT("Source/Fd2Core/Private/Fd2FieldEffects.cpp"), TEXT("270b56019fc487916dc202b5a6a5a17f7b6db68ddc6b05be351155b61b7527c3")},
        {TEXT("Source/Fd2Core/Private/Fd2FieldPhysical.cpp"), TEXT("410b99687b1d4d4835ca034265159c7ecc9aab7a86ecc0eca91ddb4a531fbbca")},
        {TEXT("Source/Fd2Core/Private/Fd2GridInternal.h"), TEXT("584efcc5868ef62342c5cab0b3d6cbc4a4e3bc9b8cc59229657919e2862b212e")},
        {TEXT("Source/Fd2Core/Private/Fd2PhysicalInternal.h"), TEXT("dc4f853b0c0b53e96f4a13f4ea6308161e74a17cc09a853186b4bef34805ac6c")},
        {TEXT("Source/Fd2Core/Private/Fd2Save.cpp"), TEXT("7c62b5b568abe0f01ca1783df0c4ba19ac3dcb58aaa19f28dc5ac85d5417fedb")},
        {TEXT("Source/Fd2Core/Private/Fd2ScriptVm.cpp"), TEXT("f1d23141fc178f75bcd2edbe5cfa1dcb7507e5b01c1afa9c24b0d092888b8f47")},
        // Batch 188: User-requested global enemy AI aggression fix in EvaluateAiParts (lines 105 & 109):
        // score=value>2?8:7 so enemies still actively attack overleveled/high-DEF heroes instead of freezing (score=0 < 6),
        // while still preferring spells/softer targets (8 > 7) and lethal strikes (18), with sign-safe Saul tie-break;
        // previous hash 5cccf1cb26cacec0144f2bc74e954766b9d9a0eed4b1a300bb3e11a92872a836.
        {TEXT("Source/Fd2Core/Private/Fd2SourceAi.cpp"), TEXT("5aeb59a7535bf655763e64a5386df9af8a50875e85eebc0fc9ff1219ce7bd83c")},
        {TEXT("Source/Fd2Core/Private/Fd2SourceItem.cpp"), TEXT("f5b9614a8c3b8908de77bb5a18399795947d4cacaba8dac98d0eadc6178744ab")},
        {TEXT("Source/Fd2Core/Private/Fd2SourceMove.cpp"), TEXT("69fa47eab5e62302a9708c8e3f6d55d0396182d05447c527e53c59af169fa57c")},
        {TEXT("Source/Fd2Core/Private/Fd2SourcePhase.cpp"), TEXT("0e4e3f2fdc7ec3cbeaf58df59b555659d7666c0961240849d6189a5abd32cf7f")},
        {TEXT("Source/Fd2Core/Private/Fd2SourcePhysical.cpp"), TEXT("3001fc7e33c5541f44409b4f7af1596685acfe630226bd4e5e0076a45097b7a6")},
        {TEXT("Source/Fd2Core/Private/Fd2SourcePlayerMove.cpp"), TEXT("9d49b26b33424bb78717033adb20e67eb3fdf2aa2aa8a70c8977a2970946bf18")},
        {TEXT("Source/Fd2Core/Private/Fd2SourcePromotion.cpp"), TEXT("1c0d1bb738d1cf15835ae175e4db42e7b41e842f3aea74fff64e05b339123f04")},
        {TEXT("Source/Fd2Core/Private/Fd2SourceRuntime.cpp"), TEXT("7e5f4c181f89069f3a1030510a385fc9f6518936e4faba19119cdf9a22325a87")},
        {TEXT("Source/Fd2Core/Private/Fd2SourceSpecial.cpp"), TEXT("8905a8f93776b7476367f63bae0b8feea04d8fdff978c666f6def2f19a379c22")},
        {TEXT("Source/Fd2Core/Private/Fd2SourceTarget.cpp"), TEXT("b4bf7020a5230a6f8835df8149972b830d6fc47ca027215790845b401cfa0310")},
        {TEXT("Source/Fd2Core/Private/Fd2SpecialCast.cpp"), TEXT("7a5ddf6416370b7f498fbef3524d5e0968ba0c8dbdd9ca04b541734d3e37389f")},
        {TEXT("Source/Fd2Core/Private/Fd2VmProgression.inl"), TEXT("e9adf04d1568dafc773499f05ac10413b9ddd96fb13849f9bd434ed8871f62d7")},
        {TEXT("Source/Fd2Core/Public/Fd2Core.h"), TEXT("99e3ab8e2e2a65b3d3d1c4658259685f500ab63aae8fd7d847df63a491519e02")},
        {TEXT("Source/Fd2Core/Public/Fd2ScriptVm.h"), TEXT("73829c4ea292cc31129bd0453e099b9c80e32cf25fd123a92fe46f80068a1dc1")},
        {TEXT("Source/Fd2Core/Public/Fd2SourceRuntime.h"), TEXT("a6eec85871529c06390840f15af15cb52227e09961894aa72dee8fe67eed4718")},
        {TEXT("Source/Fd2Core/Public/Fd2SourceTarget.h"), TEXT("b1ee244a79e898094a99ad6bde8aede6d4b197c40a52c7a9d5637afd8b54f17c")}
    };

    const FString Root = FPaths::ProjectDir();
    TArray<FString> FoundFiles;
    IFileManager::Get().FindFilesRecursive(FoundFiles, *(Root / TEXT("Source/Fd2Core")), TEXT("*"), true, false);
    int32 RealCount = 0;
    for (const FString& F : FoundFiles)
    {
        if (!FPaths::GetCleanFilename(F).StartsWith(TEXT("._"))) ++RealCount;
    }
    TestEqual(TEXT("Source/Fd2Core contains exactly 25 files"), RealCount, 25);

    for (const FExpectedHash& Item : Expected)
    {
        TArray<uint8> Bytes;
        if (!TestTrue(FString::Printf(TEXT("Read %s"), Item.RelPath), FFileHelper::LoadFileToArray(Bytes, *(Root / Item.RelPath))))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("SHA-256 unchanged: %s"), Item.RelPath), ComputeSha256Hex(Bytes), FString(Item.Sha256));
    }
    return true;
}
#endif
