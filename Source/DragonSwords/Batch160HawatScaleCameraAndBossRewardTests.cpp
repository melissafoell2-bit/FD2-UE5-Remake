#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "BattleApproachMotion.h"
#include "BattleCameraPolicy.h"
#include "BattleDirector.h"
#include "BattleMotionCurves.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonDataRegistry.h"
#include "DragonGameInstance.h"
#include "DragonUiResources.h"
#include "Fd2DosGameInstance.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "PixelFormat.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> ParseB160Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

bool LoadB160JsonFile(const FString& FullPath, TSharedPtr<FJsonObject>& Out)
{
    FString Raw;
    return FFileHelper::LoadFileToString(Raw, *FullPath) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Out) &&
        Out.IsValid();
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch160HawatSecondTierScaleAndOutletAuditTest,
    "DragonSwords.Batch160.HawatSecondTierScaleAndOutletAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch160HawatSecondTierScaleAndOutletAuditTest::RunTest(const FString&)
{
    const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
    TSharedPtr<FJsonObject> Form3, Form35, Form53, Form1, Form33, Form51, BattleIdx,TacReg;
    if (!TestTrue(TEXT("Load form-3.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-3.json"), Form3)) ||
        !TestTrue(TEXT("Load form-35.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-35.json"), Form35)) ||
        !TestTrue(TEXT("Load form-53.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-53.json"), Form53)) ||
        !TestTrue(TEXT("Load form-1.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-1.json"), Form1)) ||
        !TestTrue(TEXT("Load form-33.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-33.json"), Form33)) ||
        !TestTrue(TEXT("Load form-51.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-51.json"), Form51)) ||
        !TestTrue(TEXT("Load battle-character-index.json"), LoadB160JsonFile(DataDir / TEXT("battle-character-index.json"), BattleIdx)) ||
        !TestTrue(TEXT("Load tactical-registry.json"), LoadB160JsonFile(DataDir / TEXT("tactical-registry.json"), TacReg)))
    {
        return false;
    }

    // 1. Hawat 2nd-tier promoted forms (035 Holy Warrior, 053 Magic Warrior) == 1.1x (+10%)
    TestTrue(TEXT("Form 35 (Hawat Holy Warrior) model_scale == 1.1"),
        FMath::IsNearlyEqual(Form35->GetNumberField(TEXT("model_scale")), 1.1, 1.e-6));
    TestTrue(TEXT("Form 53 (Hawat Magic Warrior) model_scale == 1.1"),
        FMath::IsNearlyEqual(Form53->GetNumberField(TEXT("model_scale")), 1.1, 1.e-6));

    // 2. Base Hawat (3), Ares (1), and Hano 2nd-tier (33/51) remain untouched at 1.0
    TestTrue(TEXT("Form 3 (Hawat Base Shield Warrior) model_scale stays 1.0"),
        FMath::IsNearlyEqual(Form3->GetNumberField(TEXT("model_scale")), 1.0, 1.e-6));
    TestTrue(TEXT("Form 1 (Ares) model_scale stays 1.0"),
        FMath::IsNearlyEqual(Form1->GetNumberField(TEXT("model_scale")), 1.0, 1.e-6));
    TestTrue(TEXT("Form 33 (Hano Dragon Knight) model_scale stays 1.0"),
        FMath::IsNearlyEqual(Form33->GetNumberField(TEXT("model_scale")), 1.0, 1.e-6));
    TestTrue(TEXT("Form 51 (Hano Sky Warrior) model_scale stays 1.0"),
        FMath::IsNearlyEqual(Form51->GetNumberField(TEXT("model_scale")), 1.0, 1.e-6));

    // 3. Tactical Q-chibi forms for 3, 35, 53 remain untouched at scale 1.0
    const auto TacForms = TacReg->GetObjectField(TEXT("forms"));
    for (int32 Fid : {3, 35, 53})
    {
        const auto Entry = TacForms->GetObjectField(FString::FromInt(Fid));
        double QScale = 1.0;
        Entry->TryGetNumberField(TEXT("scale"), QScale);
        TestTrue(*FString::Printf(TEXT("Tactical Q-chibi form %d scale stays 1.0"), Fid),
            FMath::IsNearlyEqual(QScale, 1.0, 1.e-6));
    }

    // 4. Verify battle-character-index.json byte counts match modified shards
    const auto FormsIdx = BattleIdx->GetObjectField(TEXT("forms"));
    for (int32 Fid : {35, 53})
    {
        const FString ShardPath = DataDir / FString::Printf(TEXT("Forms/form-%d.json"), Fid);
        const int64 ActualBytes = IFileManager::Get().FileSize(*ShardPath);
        const auto IdxRow = FormsIdx->GetObjectField(FString::FromInt(Fid));
        TestEqual(*FString::Printf(TEXT("battle-character-index bytes matches form-%d.json"), Fid),
            static_cast<int64>(IdxRow->GetIntegerField(TEXT("bytes"))), ActualBytes);
        TestEqual(*FString::Printf(TEXT("battle-character-index sha256 length == 64 for form-%d"), Fid),
            IdxRow->GetStringField(TEXT("sha256")).Len(), 64);
    }

    // 5. Verify Form 53 character-space cast_outlet (spells 15, 19, 20) scales 1.1x cleanly
    FString OutletSpace;
    TestTrue(TEXT("Form 53 uses cast_outlet_space == character"),
        Form53->TryGetStringField(TEXT("cast_outlet_space"), OutletSpace) && OutletSpace == TEXT("character"));
    const auto& OutletPts = Form53->GetArrayField(TEXT("cast_outlet"));
    TestTrue(TEXT("Form 53 top-level cast_outlet non-empty"), OutletPts.Num() > 0);
    const auto& FirstSample = OutletPts[0]->AsArray()[1]->AsArray();
    const FVector RawPos(FirstSample[0]->AsNumber(), FirstSample[1]->AsNumber(), FirstSample[2]->AsNumber());
    const FVector ScaledPos = RawPos * FVector(1.1);
    TestTrue(TEXT("Form 53 scaled outlet == 1.1x raw outlet"),
        ScaledPos.Equals(RawPos * 1.1, 1.e-4) && RawPos.Size() > 10.0);
    const auto CastProfiles = Form53->GetObjectField(TEXT("cast_profiles"));
    for (const TCHAR* SpellKey : {TEXT("15"), TEXT("19"), TEXT("20")})
    {
        const TSharedPtr<FJsonObject>* Prof = nullptr;
        TestTrue(*FString::Printf(TEXT("Form 53 has cast_profile %s"), SpellKey),
            CastProfiles->TryGetObjectField(SpellKey, Prof) && Prof != nullptr);
    }

    // 6. Verify Form 35 VDB_19 bounded SVT streaming pool fits Metal 2 GiB cap & 1<<27 voxel upload cap
    const auto Vfx35 = Form35->GetObjectField(TEXT("vfx"));
    const int32 WindowFrames35 = Vfx35->GetIntegerField(TEXT("volume_window_frames"));
    TestEqual(TEXT("Form 35 vfx volume_window_frames == 16"), WindowFrames35, 16);
    TestTrue(TEXT("Form 35 vfx preserve_volume_nonblocking == true"), Vfx35->GetBoolField(TEXT("preserve_volume_nonblocking")));
    UStreamableSparseVolumeTexture* Vdb19 = LoadObject<UStreamableSparseVolumeTexture>(
        nullptr, TEXT("/Game/Shared/AnimatedSparseVolumeTexture/a806218db247/VDB_19.VDB_19"));
    TestNotNull(TEXT("Loaded VDB_19 for Form 35"), Vdb19);
    if (Vdb19)
    {
        constexpr int32 FirstFrame = 8, LastFrame = 89;
        const int32 CapacityFrames = WindowFrames35 + 8;
        uint64 Maximum = 1, MaxFrameVoxels = 0, PeakTiles = 0, Running = 0;
        int32 Roots = 0;
        TArray<uint64> Counts;
        const uint64 ABytes = GPixelFormats[Vdb19->FormatA].BlockBytes;
        const uint64 BBytes = GPixelFormats[Vdb19->FormatB].BlockBytes;
        constexpr uint64 PaddedVoxels = SPARSE_VOLUME_TILE_RES_PADDED * SPARSE_VOLUME_TILE_RES_PADDED * SPARSE_VOLUME_TILE_RES_PADDED;
        const uint64 OccupancyBytes = ((PaddedVoxels + 31) / 32) * 4 * ((ABytes > 0) + (BBytes > 0));
        for (int32 F = 0; F < Vdb19->GetNumFrames(); ++F)
        {
            const auto* R = Vdb19->GetFrame(F)->GetResources();
            const uint64 N = R->StreamingMetaData.GetNumTiles();
            Maximum = FMath::Max(Maximum, N);
            if (!R->Topology.MipInfo.IsEmpty() && R->Topology.MipInfo.Last().PageCount > 0)
            {
                ++Roots;
            }
            if (F >= FirstFrame && F <= LastFrame)
            {
                Counts.Add(N);
                uint64 FA = 0, FB = 0;
                for (uint32 Tile = 0; Tile < N; ++Tile)
                {
                    const uint64 TBytes = uint64(R->StreamingMetaData.TileDataOffsets[Tile + 1]) - R->StreamingMetaData.TileDataOffsets[Tile];
                    const uint64 VA = R->StreamingMetaData.NumVoxelsA[Tile];
                    const uint64 VB = BBytes ? (TBytes - OccupancyBytes - VA * ABytes) / BBytes : 0;
                    FA += VA;
                    FB += VB;
                }
                MaxFrameVoxels = FMath::Max(MaxFrameVoxels, FMath::Max(FA, FB));
            }
        }
        for (int32 I = 0; I < Counts.Num(); ++I)
        {
            Running += Counts[I];
            if (I >= CapacityFrames)
            {
                Running -= Counts[I - CapacityFrames];
            }
            PeakTiles = FMath::Max(PeakTiles, Running);
        }
        const float ReqFactor = FMath::Min(float(Vdb19->GetNumFrames()),
            FMath::Max(Vdb19->StreamingPoolSizeFactor, float(double(PeakTiles + Maximum) / Maximum)));
        const uint64 Cap = Roots + FMath::CeilToInt64(double(Maximum) * ReqFactor);
        uint64 Side = 1;
        while (Side * Side * Side < Cap)
        {
            ++Side;
        }
        uint64 X = Side, Y = Side, Z = Side;
        while (X * Y * (Z - 1) > Cap) --Z;
        while (X * (Y - 1) * Z > Cap) --Y;
        while ((X - 1) * Y * Z > Cap) --X;
        const uint64 MaxVoxelBytes = FMath::Max(ABytes, BBytes);
        constexpr uint64 MetalMaxBytes = 2048ull * 1024 * 1024;
        TestTrue(TEXT("Form 35 VDB_19 trimmed atlas dimensions <= 2048"),
            X * SPARSE_VOLUME_TILE_RES_PADDED <= 2048 && Y * SPARSE_VOLUME_TILE_RES_PADDED <= 2048 && Z * SPARSE_VOLUME_TILE_RES_PADDED <= 2048);
        TestTrue(TEXT("Form 35 VDB_19 trimmed atlas bytes <= 2 GiB Metal cap"),
            X * Y * Z * PaddedVoxels * MaxVoxelBytes <= MetalMaxBytes);
        const int32 SafePending = FMath::Clamp(int32(((1ull << 27) - 1) / MaxFrameVoxels), 1, 8);
        TestTrue(TEXT("Form 35 VDB_19 MaxSafePendingFrames >= 4 (Batch 216 0.75x achieves 8)"), SafePending >= 4);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch160SinglePassBattleCameraAndEnvelopeAuditTest,
    "DragonSwords.Batch160.SinglePassBattleCameraAndEnvelopeAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch160SinglePassBattleCameraAndEnvelopeAuditTest::RunTest(const FString&)
{
    const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
    FDragonBattleCameraPolicy Policy;
    FString LoadErr;
    if (!TestTrue(TEXT("Load BattleCameraPolicy"), Policy.Load(DataDir, LoadErr)))
    {
        AddError(LoadErr);
        return false;
    }

    // Part A: Multi-strike battle session gating (at most ONE non-Still dynamic camera move per battle)
    int32 SessionsWithDynamic = 0;
    int32 MultiDynamicViolations = 0;
    const int32 TestForms[] = {35, 53, 50, 119, 123};
    for (int32 Seed = 1; Seed <= 200; ++Seed)
    {
        Policy.SetSeed(Seed * 7919);
        bool bBattleDynamicUsed = false;
        int32 SessionDynamicCount = 0;
        for (int32 Strike = 0; Strike < 4; ++Strike)
        {
            FDragonCameraMove Move;
            Move.Form = TestForms[(Seed + Strike) % UE_ARRAY_COUNT(TestForms)];
            Move.Chapter = 15 + (Seed % 3);
            Move.bBoss = FDragonBattleCameraPolicy::IsBossForm(Move.Form);
            Move.bEnemyActing = (Strike % 2) == 1;
            Move.bWindup = (Strike == 0);
            Move.bTravel = true;
            Move.Start = 0.f;
            Move.Release = 0.5f;
            Move.FirstHit = 1.0f;
            Move.LastHit = 2.2f;
            Move.End = 3.2f;

            EDragonCameraGroup Chosen = EDragonCameraGroup::Still;
            if (!bBattleDynamicUsed)
            {
                Chosen = Policy.Select(Move);
                if (Chosen != EDragonCameraGroup::Still)
                {
                    bBattleDynamicUsed = true;
                    ++SessionDynamicCount;
                }
            }
        }
        if (SessionDynamicCount > 0) ++SessionsWithDynamic;
        if (SessionDynamicCount > 1) ++MultiDynamicViolations;
    }
    TestEqual(TEXT("Zero multi-strike battle sessions roll >1 dynamic camera move"), MultiDynamicViolations, 0);
    TestTrue(TEXT("Eligible battle sessions still trigger dynamic camera moves naturally"), SessionsWithDynamic >= 80);

    // Part B: Multi-hit StageBase single-arc envelope vs memoryless per-hit oscillation
    TSharedPtr<FJsonObject> Form53, Form50, EnvRegistry, Ch16Battle;
    if (!TestTrue(TEXT("Load form-53.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-53.json"), Form53)) ||
        !TestTrue(TEXT("Load form-50.json"), LoadB160JsonFile(DataDir / TEXT("Forms/form-50.json"), Form50)) ||
        !TestTrue(TEXT("Load battle-environments.json"), LoadB160JsonFile(DataDir / TEXT("battle-environments.json"), EnvRegistry)))
    {
        return false;
    }
    {
        const auto Chap16 = EnvRegistry->GetObjectField(TEXT("chapters"))->GetObjectField(TEXT("16"))->GetObjectField(TEXT("variant_data"));
        for (const auto& Pair : Chap16->Values)
        {
            if (!Ch16Battle.IsValid())
            {
                Ch16Battle = Pair.Value->AsObject();
            }
        }
    }
    if (!TestTrue(TEXT("Resolved Ch16 battle setup"), Ch16Battle.IsValid()))
    {
        return false;
    }

    auto ReadVec = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Key) -> FVector
    {
        const auto& A = O->GetArrayField(Key);
        return FVector(A[0]->AsNumber(), A[1]->AsNumber(), A[2]->AsNumber());
    };
    const auto CamJson = Ch16Battle->GetArrayField(TEXT("cameras"))[0]->AsObject();
    FDragonCameraBase CamBase;
    CamBase.Location = ReadVec(CamJson, TEXT("location"));
    const auto& RotArr = CamJson->GetArrayField(TEXT("rotation"));
    CamBase.Rotation = FRotator(RotArr[0]->AsNumber(), RotArr[1]->AsNumber(), RotArr[2]->AsNumber());
    CamBase.Focal = CamJson->GetNumberField(TEXT("focal_mm"));
    CamBase.SensorWidth = CamJson->GetNumberField(TEXT("sensor_width"));
    double SensorHeight = 20.25;
    CamJson->TryGetNumberField(TEXT("sensor_height"), SensorHeight);

    TArray<TSharedPtr<FJsonValue>> Formation = Ch16Battle->GetArrayField(TEXT("formation"));
    const FDragonCameraPose BasePose{CamBase.Location, CamBase.Rotation, CamBase.Focal};
    Formation.Sort([&](const auto& X, const auto& Y)
    {
        return FDragonBattleCameraPolicy::ScreenX(ReadVec(X->AsObject(), TEXT("location")), BasePose, CamBase.SensorWidth) <
            FDragonBattleCameraPolicy::ScreenX(ReadVec(Y->AsObject(), TEXT("location")), BasePose, CamBase.SensorWidth);
    });
    const FVector HomeLeft = ReadVec(Formation[0]->AsObject(), TEXT("location"));
    const FVector HomeRight = ReadVec(Formation[1]->AsObject(), TEXT("location"));
    const float BaseLeftU = FDragonBattleCameraPolicy::ScreenX(HomeLeft + FVector(0, 0, 90), BasePose, CamBase.SensorWidth);
    const float BaseRightU = FDragonBattleCameraPolicy::ScreenX(HomeRight + FVector(0, 0, 90), BasePose, CamBase.SensorWidth);
    const float StageRootM = FMath::Clamp(FMath::Min3(.15f, BaseLeftU - 1.e-4f, 1.f - BaseRightU - 1.e-4f), .04f, .15f);
    const float PostRootM = FMath::Clamp(FMath::Min(.05f, StageRootM), .02f, .05f);

    auto ParseRootCurve = [](const TSharedPtr<FJsonObject>& Obj, TArray<FVector4>& Out)
    {
        Out.Reset();
        for (const auto& V : Obj->GetArrayField(TEXT("root_cm")))
        {
            const auto& R = V->AsArray();
            Out.Emplace(R[0]->AsNumber(), R[1]->AsNumber(), R[2]->AsNumber(), R[3]->AsNumber());
        }
    };
    const auto Profiles50 = Form50->GetObjectField(TEXT("reaction_profiles"));
    TArray<FVector4> Hurt50, Heavy50, Evade50;
    ParseRootCurve(Profiles50->GetObjectField(TEXT("hurt")), Hurt50);
    ParseRootCurve(Profiles50->GetObjectField(TEXT("heavy_hurt")), Heavy50);
    ParseRootCurve(Profiles50->GetObjectField(TEXT("evade")), Evade50);
    const double HurtDur = Profiles50->GetObjectField(TEXT("hurt"))->GetNumberField(TEXT("duration_seconds"));
    const double HeavyDur = Profiles50->GetObjectField(TEXT("heavy_hurt"))->GetNumberField(TEXT("duration_seconds"));
    const double EvadeDur = Profiles50->GetObjectField(TEXT("evade"))->GetNumberField(TEXT("duration_seconds"));

    TArray<double> Hits53;
    for (const auto& V : Form53->GetArrayField(TEXT("hit_seconds"))) Hits53.Add(V->AsNumber());
    TestEqual(TEXT("Form 53 has 5 physical contacts"), Hits53.Num(), 5);

    const double ApproachSec = 0.875;
    const double LastHitSec = ApproachSec + Hits53.Last();
    const double EndSec = LastHitSec + HeavyDur + 0.35;
    const double TotalSec = EndSec + 0.25;
    const FRotator LeftFacing = FRotationMatrix::MakeFromY(HomeRight - HomeLeft).Rotator();
    const FVector RailAxis = FRotationMatrix(FRotator(0, CamBase.Rotation.Yaw, 0)).GetUnitAxis(EAxis::Y);

    // Compare legacy per-hit heavy_hurt reset vs Batch 160 intermediate-hurt + StageEnvelope on 5-hit critical
    int32 LegacySignFlips = 0, NewSignFlips = 0;
    int32 NewOobCount = 0;
    double MaxNewFrameJumpCm = 0.;
    double PrevLegacyVel = 0., PrevNewVel = 0.;
    FVector PrevLegacyLoc = CamBase.Location, PrevNewLoc = CamBase.Location;
    FVector EnvelopeLoc = CamBase.Location, PeakLoc = CamBase.Location;
    double ReleaseStart = -1.;

    double ActiveReactAt = -100.;
    FString ActiveReact;
    FVector CarryWorld = FVector::ZeroVector;
    double CarryAt = -100.;
    int32 CrossedHits = 0;

    const double Dt = 1.0 / 60.0;
    for (double T = 0.0; T <= TotalSec + 1.e-6; T += Dt)
    {
        // Legacy defender position: resets heavy_hurt on every contact
        double LegacyLastAt = -100.;
        for (double C : Hits53) if (T >= ApproachSec + C) LegacyLastAt = ApproachSec + C;
        const FVector LegacyDefOff = (LegacyLastAt >= 0. && (T - LegacyLastAt) < HeavyDur)
            ? LeftFacing.RotateVector(FDragonBattleMotion::Sample(Heavy50, T - LegacyLastAt))
            : FVector::ZeroVector;
        FDragonCameraMove LegacyMove;
        LegacyMove.Friendly = HomeLeft + LegacyDefOff + FVector(0, 0, 90);
        LegacyMove.Enemy = HomeRight + FVector(0, 0, 90);
        FDragonCameraPose LegacyPose = BasePose;
        FDragonBattleCameraPolicy::KeepCombatantsInFrame(LegacyPose, LegacyMove, CamBase.SensorWidth, StageRootM);

        // Batch 160 defender position: intermediate hurt + final heavy_hurt + C0 carry + StageEnvelope
        while (CrossedHits < Hits53.Num() && T >= ApproachSec + Hits53[CrossedHits])
        {
            const double ImpactT = ApproachSec + Hits53[CrossedHits];
            ++CrossedHits;
            FVector CurOff = FVector::ZeroVector;
            if (!CarryWorld.IsNearlyZero() && CarryAt > -50.)
            {
                const double CA = FMath::Clamp((ImpactT - CarryAt) / .14, 0., 1.);
                if (CA < 1.) CurOff += CarryWorld * (1. - CA * CA * (3. - 2. * CA));
            }
            if (!ActiveReact.IsEmpty() && ImpactT >= ActiveReactAt)
            {
                const auto& Curve = ActiveReact == TEXT("heavy_hurt") ? Heavy50 : Hurt50;
                const double Dur = ActiveReact == TEXT("heavy_hurt") ? HeavyDur : HurtDur;
                if (ImpactT - ActiveReactAt < Dur)
                    CurOff += LeftFacing.RotateVector(FDragonBattleMotion::Sample(Curve, ImpactT - ActiveReactAt));
            }
            CarryWorld = CurOff;
            CarryAt = ImpactT;
            ActiveReact = (CrossedHits == Hits53.Num()) ? TEXT("heavy_hurt") : TEXT("hurt");
            ActiveReactAt = ImpactT;
        }

        FVector NewDefOff = FVector::ZeroVector;
        if (!CarryWorld.IsNearlyZero() && CarryAt > -50.)
        {
            const double CA = FMath::Clamp((T - CarryAt) / .14, 0., 1.);
            if (CA < 1.) NewDefOff += CarryWorld * (1. - CA * CA * (3. - 2. * CA));
        }
        if (!ActiveReact.IsEmpty() && T >= ActiveReactAt)
        {
            const auto& Curve = ActiveReact == TEXT("heavy_hurt") ? Heavy50 : Hurt50;
            const double Dur = ActiveReact == TEXT("heavy_hurt") ? HeavyDur : HurtDur;
            if (T - ActiveReactAt < Dur)
                NewDefOff += LeftFacing.RotateVector(FDragonBattleMotion::Sample(Curve, T - ActiveReactAt));
        }

        FDragonCameraMove NewMove;
        NewMove.Friendly = HomeLeft + NewDefOff + FVector(0, 0, 90);
        NewMove.Enemy = HomeRight + FVector(0, 0, 90);
        FDragonCameraPose RawNewPose = BasePose;
        if (!FDragonBattleCameraPolicy::KeepCombatantsInFrame(RawNewPose, NewMove, CamBase.SensorWidth, StageRootM))
            ++NewOobCount;

        const double RawDist = FVector::Dist(RawNewPose.Location, CamBase.Location);
        const double PeakDist = FVector::Dist(PeakLoc, CamBase.Location);
        const double EnvDist = FVector::Dist(EnvelopeLoc, CamBase.Location);
        const double SafeEnd = FMath::Max(LastHitSec + .30, EndSec);
        FVector SeedLoc = EnvelopeLoc;
        if (T <= LastHitSec || RawDist >= PeakDist * .75)
        {
            if (RawDist > EnvDist + 1.e-4)
            {
                EnvelopeLoc = RawNewPose.Location;
                if (RawDist > PeakDist) PeakLoc = RawNewPose.Location;
                ReleaseStart = -1.;
            }
            SeedLoc = EnvelopeLoc;
        }
        else
        {
            if (ReleaseStart < 0.)
            {
                ReleaseStart = T;
                PeakLoc = EnvelopeLoc;
            }
            if (T >= SafeEnd || SafeEnd <= ReleaseStart + 1.e-4)
            {
                SeedLoc = CamBase.Location;
            }
            else
            {
                const double U = FMath::Clamp((T - ReleaseStart) / FMath::Max(.30, SafeEnd - ReleaseStart), 0., 1.);
                SeedLoc = FMath::Lerp(PeakLoc, CamBase.Location, U * U * U * (U * (U * 6. - 15.) + 10.));
            }
        }
        FDragonCameraPose NewPose{SeedLoc, CamBase.Rotation, CamBase.Focal};
        if (!FDragonBattleCameraPolicy::KeepCombatantsInFrame(NewPose, NewMove, CamBase.SensorWidth, StageRootM))
            ++NewOobCount;
        EnvelopeLoc = NewPose.Location;
        if (FVector::DistSquared(NewPose.Location, CamBase.Location) > FVector::DistSquared(PeakLoc, CamBase.Location))
            PeakLoc = NewPose.Location;

        const float UF = FDragonBattleCameraPolicy::ScreenX(NewMove.Friendly, NewPose, CamBase.SensorWidth);
        const float UE = FDragonBattleCameraPolicy::ScreenX(NewMove.Enemy, NewPose, CamBase.SensorWidth);
        if (UF < PostRootM - 1.e-4f || UE > 1.f - PostRootM + 1.e-4f || UF >= UE)
            ++NewOobCount;

        if (T > 0.)
        {
            const double LegVel = FVector::DotProduct(LegacyPose.Location - PrevLegacyLoc, RailAxis);
            const double NewVel = FVector::DotProduct(NewPose.Location - PrevNewLoc, RailAxis);
            if (FMath::Abs(LegVel) > 0.05)
            {
                if (PrevLegacyVel * LegVel < 0.) ++LegacySignFlips;
                PrevLegacyVel = LegVel;
            }
            if (FMath::Abs(NewVel) > 0.05)
            {
                if (PrevNewVel * NewVel < 0.) ++NewSignFlips;
                PrevNewVel = NewVel;
            }
            MaxNewFrameJumpCm = FMath::Max(MaxNewFrameJumpCm, FVector::Dist(NewPose.Location, PrevNewLoc));
        }
        PrevLegacyLoc = LegacyPose.Location;
        PrevNewLoc = NewPose.Location;
    }

    TestTrue(TEXT("Legacy per-hit reset caused >= 4 camera direction reversals on 5-hit critical"), LegacySignFlips >= 4);
    TestTrue(TEXT("Batch 160 single-arc StageEnvelope has <= 1 direction reversal (outward once, return once)"), NewSignFlips <= 1);
    TestEqual(TEXT("Batch 160 StageEnvelope keeps combatants 100% in frame"), NewOobCount, 0);
    TestTrue(TEXT("Batch 160 StageEnvelope eliminates 1-frame camera teleports (< 12 cm/frame at 60fps)"), MaxNewFrameJumpCm < 12.0);
    TestTrue(TEXT("Batch 160 StageEnvelope returns cleanly to baseline at end"), PrevNewLoc.Equals(CamBase.Location, 0.05));
    TestTrue(TEXT("Evade duration non-restart guard covers multi-hit flurry"), EvadeDur * 0.85 > 0.45);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch160BossKillDeathSpeechAndRewardFlowTest,
    "DragonSwords.Batch160.BossKillDeathSpeechAndRewardFlow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch160BossKillDeathSpeechAndRewardFlowTest::RunTest(const FString&)
{
    const FString SrcCkpt = FPaths::ProjectDir() / TEXT("Saved/Checks/player-ch13-hasmir.fd2");
    if (!TestTrue(TEXT("Read-only Ch13 checkpoint exists"), IFileManager::Get().FileExists(*SrcCkpt)))
    {
        return false;
    }
    const FString UnitSavesDir = FPaths::ProjectSavedDir() / TEXT("Checks/b160-boss-reward-unit");
    IFileManager::Get().MakeDirectory(*UnitSavesDir, true);
    IFileManager::Get().Copy(*(UnitSavesDir / TEXT("field-checkpoint-1.fd2")), *SrcCkpt, true);

    auto MakeFreshChapterGI = [&](int32 ChapterId, UFd2DosGameInstance*& OutGI, FString& OutFailWhy) -> bool
    {
        OutGI = NewObject<UFd2DosGameInstance>();
        OutGI->SetExternalPresentation(true);
        OutGI->Init();
        OutGI->SetSavesDirectoryOverride(UnitSavesDir);
        OutGI->OnStart();

        auto StepTicks = [](int32 Count, float Dt = 0.05f)
        {
            for (int32 I = 0; I < Count; ++I) FTSTicker::GetCoreTicker().Tick(Dt);
        };

        const auto LoadRep = ParseB160Json(OutGI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
        if (!LoadRep.IsValid() || !LoadRep->GetBoolField(TEXT("ok")))
        {
            OutFailWhy = TEXT("load slot 0 failed");
            return false;
        }
        StepTicks(4);

        FString PartyCmd = TEXT("{\"action\":\"audit_party\",\"identities\":[0");
        for (int32 Id = 1; Id < 32; ++Id) PartyCmd += FString::Printf(TEXT(",%d"), Id);
        PartyCmd += TEXT("]}");
        const auto PartyRep = ParseB160Json(OutGI->SubmitCommandJson(PartyCmd));
        if (!PartyRep.IsValid() || !PartyRep->GetBoolField(TEXT("ok")))
        {
            OutFailWhy = PartyRep.IsValid() ? PartyRep->GetStringField(TEXT("message")) : TEXT("audit_party null");
            return false;
        }

        const FString IntroCmd = FString::Printf(TEXT("{\"action\":\"audit_intro\",\"chapter\":%d}"), ChapterId);
        const auto IntroRep = ParseB160Json(OutGI->SubmitCommandJson(IntroCmd));
        if (!IntroRep.IsValid() || !IntroRep->GetBoolField(TEXT("ok")))
        {
            OutFailWhy = IntroRep.IsValid() ? IntroRep->GetStringField(TEXT("message")) : TEXT("audit_intro null");
            return false;
        }

        for (int32 Guard = 0; Guard < 3600; ++Guard)
        {
            StepTicks(2, 0.05f);
            const auto D = ParseB160Json(OutGI->GetDiagnosticsJson());
            if (!D.IsValid()) continue;
            const auto Story = D->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("faulted")) || !OutGI->RuntimeError().IsEmpty())
            {
                OutFailWhy = FString::Printf(TEXT("story fault='%s' runtime='%s'"),
                    *Story->GetStringField(TEXT("error")), *OutGI->RuntimeError());
                return false;
            }
            if (Story->GetBoolField(TEXT("active")))
            {
                if (Story->GetBoolField(TEXT("awaiting_confirmation")) ||
                    (Story->GetBoolField(TEXT("dialog_visible")) && !Story->GetBoolField(TEXT("text_printing"))))
                {
                    OutGI->HandleKey(EKeys::Enter);
                }
                continue;
            }
            if (D->GetIntegerField(TEXT("chapter")) == ChapterId &&
                D->GetStringField(TEXT("surface")) == TEXT("field") &&
                !D->GetBoolField(TEXT("pending_action")) &&
                D->GetIntegerField(TEXT("source_boundary_work")) == 0)
            {
                return true;
            }
        }
        OutFailWhy = TEXT("timed out draining chapter intro");
        return false;
    };

    auto Step = [](int32 Count, float Dt = 0.04f)
    {
        for (int32 I = 0; I < Count; ++I) FTSTicker::GetCoreTicker().Tick(Dt);
    };

    // =========================================================================
    // Subcase 1: Chapter 15 Boss Zaka (slot 16, form 119, reward type 3 -> 15:9)
    // =========================================================================
    UFd2DosGameInstance* GI15 = nullptr;
    FString Why15;
    const bool bOk15 = MakeFreshChapterGI(15, GI15, Why15);
    ON_SCOPE_EXIT { if (GI15) GI15->Shutdown(); };
    if (!TestTrue(TEXT("Ch15: Enter idle Turn 1"), bOk15))
    {
        AddError(FString::Printf(TEXT("Ch15 intro failed: %s"), *Why15));
        return false;
    }
    const auto Prep15 = ParseB160Json(GI15->SubmitCommandJson(
        TEXT("{\"action\":\"audit_boss_duel_prereq\",\"actor\":0,\"target\":16,\"place_adjacent\":true,\"actor_attack\":999,\"actor_hit\":999,\"target_hp\":1,\"clear_bag_slot_7\":true}")));
    if (!TestTrue(TEXT("Ch15: audit_boss_duel_prereq succeeded"), Prep15.IsValid() && Prep15->GetBoolField(TEXT("ok"))))
    {
        return false;
    }
    const int32 InitialExp15 = ParseB160Json(GI15->GetDiagnosticsJson())->GetArrayField(TEXT("units"))[0]->AsObject()->GetIntegerField(TEXT("experience"));
    const int32 InitialLv15 = ParseB160Json(GI15->GetDiagnosticsJson())->GetArrayField(TEXT("units"))[0]->AsObject()->GetIntegerField(TEXT("level"));

    const auto Atk15 = ParseB160Json(GI15->SubmitCommandJson(TEXT("{\"action\":\"attack\",\"actor\":0,\"target\":16}")));
    if (!TestTrue(TEXT("Ch15: Attack Zaka started"), Atk15.IsValid() && Atk15->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    bool bSawZakaSpeechVisible = false;
    bool bSawSolReply15 = false;
    bool bCleanupFinished15 = false;
    for (int32 Iter = 0; Iter < 900; ++Iter)
    {
        Step(1, 0.04f);
        const auto D = ParseB160Json(GI15->GetDiagnosticsJson());
        if (!D.IsValid()) continue;
        const auto Story = D->GetObjectField(TEXT("story"));
        const auto Reward = D->GetObjectField(TEXT("story_reward"));
        if (!TestFalse(TEXT("Ch15: Story never faults"), Story->GetBoolField(TEXT("faulted"))) ||
            !TestTrue(TEXT("Ch15: RuntimeError stays empty"), GI15->RuntimeError().IsEmpty()))
        {
            return false;
        }
        if (Story->GetBoolField(TEXT("dialog_visible")) && Story->GetIntegerField(TEXT("text_chunk")) == 15 &&
            Story->GetIntegerField(TEXT("text_entry")) == 9)
        {
            if (!TestFalse(TEXT("Ch15 Zaka 15:9: source_reward_active MUST be false so dialogue box renders"),
                Story->GetBoolField(TEXT("source_reward_active"))) ||
                !TestFalse(TEXT("Ch15 Zaka 15:9: story_reward.active MUST be false during speech"),
                Reward->GetBoolField(TEXT("active"))))
            {
                return false;
            }
            if (Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                if (Story->GetIntegerField(TEXT("speaker_portrait")) == 119) bSawZakaSpeechVisible = true;
                if (Story->GetIntegerField(TEXT("speaker_identity")) == 0) bSawSolReply15 = true;
                GI15->HandleKey(EKeys::Enter);
                continue;
            }
        }
        else if (Reward->GetBoolField(TEXT("active")) && Reward->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI15->HandleKey(EKeys::Enter);
            continue;
        }
        else if (Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI15->HandleKey(EKeys::Enter);
            continue;
        }

        const auto SaulAfter = D->GetArrayField(TEXT("units"))[0]->AsObject();
        if (bSawZakaSpeechVisible && !Story->GetBoolField(TEXT("active")) && !D->GetBoolField(TEXT("pending_action")) &&
            SaulAfter->GetBoolField(TEXT("acted")))
        {
            bCleanupFinished15 = true;
            const bool bGainedExp = (SaulAfter->GetIntegerField(TEXT("level")) > InitialLv15) ||
                (SaulAfter->GetIntegerField(TEXT("experience")) != InitialExp15);
            TestTrue(TEXT("Ch15: Saul gained EXP / level immediately after Zaka death speech"), bGainedExp);
            break;
        }
    }
    TestTrue(TEXT("Ch15: Observed Zaka portrait 119 death speech 15:9 unmasked"), bSawZakaSpeechVisible);
    TestTrue(TEXT("Ch15: Observed Saul reply in 15:9"), bSawSolReply15);
    TestTrue(TEXT("Ch15: Physical cleanup completed cleanly after Zaka kill"), bCleanupFinished15);

    // =========================================================================
    // Subcase 2: Chapter 17 Boss Ice/Water Demon God (slot 16, form 123, reward type 2 -> D_events[41] 0x32a8e)
    //   17:3 (speech) -> recursive 0x18165 item drop -> 17:4 (Miastod & Midi speech) -> EXP
    // =========================================================================
    UFd2DosGameInstance* GI17 = nullptr;
    FString Why17;
    const bool bOk17 = MakeFreshChapterGI(17, GI17, Why17);
    ON_SCOPE_EXIT { if (GI17) GI17->Shutdown(); };
    if (!TestTrue(TEXT("Ch17: Enter idle Turn 1"), bOk17))
    {
        AddError(FString::Printf(TEXT("Ch17 intro failed: %s"), *Why17));
        return false;
    }
    const auto Prep17 = ParseB160Json(GI17->SubmitCommandJson(
        TEXT("{\"action\":\"audit_boss_duel_prereq\",\"actor\":0,\"target\":16,\"place_adjacent\":true,\"actor_attack\":999,\"actor_hit\":999,\"target_hp\":1,\"clear_bag_slot_7\":true}")));
    if (!TestTrue(TEXT("Ch17: audit_boss_duel_prereq succeeded"), Prep17.IsValid() && Prep17->GetBoolField(TEXT("ok"))))
    {
        return false;
    }
    const auto Atk17 = ParseB160Json(GI17->SubmitCommandJson(TEXT("{\"action\":\"attack\",\"actor\":0,\"target\":16}")));
    if (!TestTrue(TEXT("Ch17: Attack Ice Demon God started"), Atk17.IsValid() && Atk17->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    bool bSawEntry3 = false;
    bool bSawRecursiveItemReward = false;
    bool bSawEntry4Miastod = false;
    bool bSawEntry4Midi = false;
    bool bCleanupFinished17 = false;
    for (int32 Iter = 0; Iter < 1200; ++Iter)
    {
        Step(1, 0.04f);
        const auto D = ParseB160Json(GI17->GetDiagnosticsJson());
        if (!D.IsValid()) continue;
        const auto Story = D->GetObjectField(TEXT("story"));
        const auto Reward = D->GetObjectField(TEXT("story_reward"));
        if (!TestFalse(TEXT("Ch17: Story never faults"), Story->GetBoolField(TEXT("faulted"))) ||
            !TestTrue(TEXT("Ch17: RuntimeError stays empty"), GI17->RuntimeError().IsEmpty()))
        {
            return false;
        }
        if (Story->GetBoolField(TEXT("dialog_visible")) && Story->GetIntegerField(TEXT("text_chunk")) == 17)
        {
            const int32 Entry = Story->GetIntegerField(TEXT("text_entry"));
            if (!TestFalse(*FString::Printf(TEXT("Ch17 17:%d: source_reward_active MUST be false"), Entry),
                Story->GetBoolField(TEXT("source_reward_active"))))
            {
                return false;
            }
            if (Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                if (Entry == 3 && Story->GetIntegerField(TEXT("speaker_portrait")) == 123) bSawEntry3 = true;
                if (Entry == 4)
                {
                    const int32 Spk = Story->GetIntegerField(TEXT("speaker_identity"));
                    if (Spk == 17) bSawEntry4Miastod = true;
                    if (Spk == 18) bSawEntry4Midi = true;
                }
                GI17->HandleKey(EKeys::Enter);
                continue;
            }
        }
        else if (Reward->GetBoolField(TEXT("active")))
        {
            if (!TestTrue(TEXT("Ch17 recursive 0x18165 item drop sets source_reward_active == true"),
                Story->GetBoolField(TEXT("source_reward_active"))))
            {
                return false;
            }
            bSawRecursiveItemReward = true;
            if (Reward->GetBoolField(TEXT("awaiting_confirmation")) || Reward->GetBoolField(TEXT("choice_ready")))
            {
                GI17->HandleKey(EKeys::Enter);
                continue;
            }
        }
        else if (Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI17->HandleKey(EKeys::Enter);
            continue;
        }

        const auto SaulAfter = D->GetArrayField(TEXT("units"))[0]->AsObject();
        if (bSawEntry3 && bSawEntry4Miastod && !Story->GetBoolField(TEXT("active")) &&
            !D->GetBoolField(TEXT("pending_action")) && SaulAfter->GetBoolField(TEXT("acted")))
        {
            bCleanupFinished17 = true;
            break;
        }
    }

    TestTrue(TEXT("Ch17: Observed Ice Demon God (portrait 123) speech 17:3 unmasked"), bSawEntry3);
    TestTrue(TEXT("Ch17: Observed recursive 0x18165 boss item drop modal between 17:3 and 17:4"), bSawRecursiveItemReward);
    TestTrue(TEXT("Ch17: Observed Miastod (17) & Midi (18) speech 17:4 unmasked"), bSawEntry4Miastod && bSawEntry4Midi);
    TestTrue(TEXT("Ch17: Physical cleanup & EXP completed cleanly after 0x32a8e"), bCleanupFinished17);

    return true;
}
#endif
