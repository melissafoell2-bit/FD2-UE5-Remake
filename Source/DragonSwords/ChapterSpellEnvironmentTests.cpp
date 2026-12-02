#if WITH_DEV_AUTOMATION_TESTS
#include "DragonSpellVfx.h"
#include "DragonActionVfx.h"
#include "DragonDataRegistry.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
template <typename TComponent>
TComponent* SpawnEnvTestComponentActor(UWorld* World, const FName Name, AActor** OutActor = nullptr)
{
    AActor* Actor = World->SpawnActor<AActor>();
    TComponent* Comp = NewObject<TComponent>(Actor, Name);
    Actor->AddInstanceComponent(Comp);
    Actor->SetRootComponent(Comp);
    Comp->SetMobility(EComponentMobility::Movable);
    Comp->RegisterComponent();
    if (OutActor)
    {
        *OutActor = Actor;
    }
    return Comp;
}

template <typename TLightComponent>
TLightComponent* SpawnEnvTestLight(UWorld* World, const FName Name, float Intensity, float Scattering, AActor** OutActor = nullptr)
{
    TLightComponent* Light = SpawnEnvTestComponentActor<TLightComponent>(World, Name, OutActor);
    Light->SetIntensity(Intensity);
    Light->SetVolumetricScatteringIntensity(Scattering);
    return Light;
}

bool LoadSpellEnvironmentJson(const FString& Path, TSharedPtr<FJsonObject>& Out)
{
    FString Text;
    return FFileHelper::LoadFileToString(Text, *Path) &&
           FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
}

struct FUmapComponentInventory
{
    int32 DirectionalLights = 0;
    int32 SkyLights = 0;
    int32 PointLights = 0;
    int32 SpotLights = 0;
    int32 RectLights = 0;
    int32 HeightFogs = 0;
};

bool ScanUmapComponentInventory(const FString& PackagePath, FUmapComponentInventory& Out, FString& OutError)
{
    FString Filename;
    if (!FPackageName::DoesPackageExist(PackagePath, &Filename))
    {
        OutError = FString::Printf(TEXT("Missing map package on disk: %s"), *PackagePath);
        return false;
    }
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Filename) || Bytes.Num() < 128)
    {
        OutError = FString::Printf(TEXT("Unable to read map bytes: %s"), *Filename);
        return false;
    }
    auto ReadI32 = [&](int64 Offset) -> int32
    {
        int32 Val = 0;
        if (Offset >= 0 && Offset + 4 <= Bytes.Num())
        {
            FMemory::Memcpy(&Val, Bytes.GetData() + Offset, 4);
        }
        return Val;
    };
    auto ReadU32 = [&](int64 Offset) -> uint32
    {
        uint32 Val = 0;
        if (Offset >= 0 && Offset + 4 <= Bytes.Num())
        {
            FMemory::Memcpy(&Val, Bytes.GetData() + Offset, 4);
        }
        return Val;
    };
    auto ReadFStr = [&](int64& Pos, FString& StrOut) -> bool
    {
        if (Pos + 4 > Bytes.Num())
        {
            return false;
        }
        const int32 Len = ReadI32(Pos);
        Pos += 4;
        if (Len == 0)
        {
            StrOut.Empty();
            return true;
        }
        if (Len > 0)
        {
            if (Pos + Len > Bytes.Num())
            {
                return false;
            }
            FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Pos), Len - 1);
            StrOut = FString(Conv.Length(), Conv.Get());
            Pos += Len;
            return true;
        }
        const int32 WideCount = -Len;
        if (Pos + WideCount * 2 > Bytes.Num())
        {
            return false;
        }
        StrOut.Empty(WideCount);
        for (int32 I = 0; I < WideCount - 1; ++I)
        {
            uint16 Ch = 0;
            FMemory::Memcpy(&Ch, Bytes.GetData() + Pos + I * 2, 2);
            StrOut.AppendChar(TCHAR(Ch));
        }
        Pos += int64(WideCount) * 2;
        return true;
    };

    if (ReadU32(0) != 0x9E2A83C1u || ReadI32(4) != -9)
    {
        OutError = FString::Printf(TEXT("Unexpected UE package header in %s"), *Filename);
        return false;
    }
    int64 Pos = 48;
    const int32 CustomVerCount = ReadI32(Pos);
    Pos += 4 + int64(CustomVerCount) * 20;
    FString Tmp;
    if (!ReadFStr(Pos, Tmp))
    {
        OutError = TEXT("Failed reading package name");
        return false;
    }
    Pos += 4;
    const int32 NameCount = ReadI32(Pos);
    const int32 NameOffset = ReadI32(Pos + 4);
    Pos += 16;
    if (!ReadFStr(Pos, Tmp))
    {
        OutError = TEXT("Failed reading localization id");
        return false;
    }
    Pos += 8;
    const int32 ExportCount = ReadI32(Pos);
    const int32 ExportOffset = ReadI32(Pos + 4);
    Pos += 8;
    const int32 ImportCount = ReadI32(Pos);
    const int32 ImportOffset = ReadI32(Pos + 4);

    TArray<FString> Names;
    Names.Reserve(NameCount);
    int64 NamePos = NameOffset;
    for (int32 I = 0; I < NameCount; ++I)
    {
        FString Entry;
        if (!ReadFStr(NamePos, Entry))
        {
            OutError = TEXT("Failed reading name table");
            return false;
        }
        NamePos += 4;
        Names.Add(MoveTemp(Entry));
    }
    auto ResolveFName = [&](int32 Idx, int32 Num) -> FString
    {
        if (!Names.IsValidIndex(Idx))
        {
            return FString();
        }
        return Num > 0 ? FString::Printf(TEXT("%s_%d"), *Names[Idx], Num - 1) : Names[Idx];
    };

    TArray<FString> ImportObjectNames;
    ImportObjectNames.Reserve(ImportCount);
    for (int32 I = 0; I < ImportCount; ++I)
    {
        const int64 Off = int64(ImportOffset) + int64(I) * 40;
        ImportObjectNames.Add(ResolveFName(ReadI32(Off + 20), ReadI32(Off + 24)));
    }

    TArray<FString> ExportObjectNames;
    ExportObjectNames.Reserve(ExportCount);
    for (int32 I = 0; I < ExportCount; ++I)
    {
        const int64 Off = int64(ExportOffset) + int64(I) * 112;
        ExportObjectNames.Add(ResolveFName(ReadI32(Off + 16), ReadI32(Off + 20)));
    }

    Out = FUmapComponentInventory{};
    for (int32 I = 0; I < ExportCount; ++I)
    {
        const int64 Off = int64(ExportOffset) + int64(I) * 112;
        const int32 ClassIdx = ReadI32(Off);
        const uint32 ObjFlags = ReadU32(Off + 24);
        if ((ObjFlags & 0x30u) != 0)
        {
            continue;
        }
        FString ClassName;
        if (ClassIdx < 0 && ImportObjectNames.IsValidIndex(-ClassIdx - 1))
        {
            ClassName = ImportObjectNames[-ClassIdx - 1];
        }
        else if (ClassIdx > 0 && ExportObjectNames.IsValidIndex(ClassIdx - 1))
        {
            ClassName = ExportObjectNames[ClassIdx - 1];
        }

        if (ClassName == TEXT("DirectionalLightComponent")) ++Out.DirectionalLights;
        else if (ClassName == TEXT("SkyLightComponent")) ++Out.SkyLights;
        else if (ClassName == TEXT("PointLightComponent")) ++Out.PointLights;
        else if (ClassName == TEXT("SpotLightComponent")) ++Out.SpotLights;
        else if (ClassName == TEXT("RectLightComponent")) ++Out.RectLights;
        else if (ClassName == TEXT("ExponentialHeightFogComponent")) ++Out.HeightFogs;
    }
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonChapterSpellEnvironmentFallbackTest,
    "DragonSwords.SpellEnvironment.CaveAndFallbackLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonChapterSpellEnvironmentFallbackTest::RunTest(const FString&)
{
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();
    FDragonDataRegistry Registry;
    FString InitError;
    if (!TestTrue(TEXT("Initialize data registry for spell environment fallback test"), Registry.Initialize(DataDir, InitError)))
    {
        AddError(InitError);
        return false;
    }

    const TArray<int32> EnvSpellIds = {5, 6, 7, 10, 11, 12};

    // Subcase 1: Cave scene without DirectionalLight (SkyLight + PointLight + dynamic Torch + SpotLight + RectLight
    // + excluded combatant prop light + excluded ActionVfx owner light + excluded spell Effects light + hidden/disabled lights)
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        if (!TestNotNull(TEXT("Create transient cave world"), World))
        {
            return false;
        }

        USkyLightComponent* SkyFill = SpawnEnvTestLight<USkyLightComponent>(World, TEXT("SkyFill"), 0.3f, 0.0f);
        UPointLightComponent* CaveGlow = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("F1v15_Glow_0"), 1000.0f, 0.6f);
        UPointLightComponent* TorchDynamic = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("FIRE_fireA"), 0.0f, 1.0f);
        USpotLightComponent* ShaftSpot = SpawnEnvTestLight<USpotLightComponent>(World, TEXT("SHAFT_0"), 15000.0f, 7.5f);
        URectLightComponent* KeyRect = SpawnEnvTestLight<URectLightComponent>(World, TEXT("KEY_Fighters"), 220.0f, 0.0f);

        AActor* HiddenLightActor = nullptr;
        UPointLightComponent* HiddenLight = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("HiddenCaveLight"), 777.0f, 1.0f, &HiddenLightActor);
        HiddenLightActor->SetActorHiddenInGame(true);

        UPointLightComponent* DisabledWorldLight = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("DisabledWorldLight"), 888.0f, 1.0f);
        DisabledWorldLight->bAffectsWorld = false;

        UExponentialHeightFogComponent* ChapterFog = SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(World, TEXT("CaveHeightFog"));
        ChapterFog->SetVisibility(true);

        ASkeletalMeshActor* Caster = World->SpawnActor<ASkeletalMeshActor>();
        ASkeletalMeshActor* Target = World->SpawnActor<ASkeletalMeshActor>();
        Caster->GetSkeletalMeshComponent()->SetReceivesDecals(true);
        Target->GetSkeletalMeshComponent()->SetReceivesDecals(true);

        AActor* CasterPropActor = nullptr;
        UPointLightComponent* CasterPropLight = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("CasterWeaponGlow"), 333.0f, 1.0f, &CasterPropActor);
        CasterPropActor->AttachToActor(Caster, FAttachmentTransformRules::KeepRelativeTransform);

        AActor* DirectorOwner = World->SpawnActor<AActor>();
        USceneComponent* DirectorRoot = NewObject<USceneComponent>(DirectorOwner, TEXT("DirectorRoot"));
        DirectorOwner->AddInstanceComponent(DirectorRoot);
        DirectorOwner->SetRootComponent(DirectorRoot);
        DirectorRoot->RegisterComponent();

        UDragonActionVfx* ActionVfx = NewObject<UDragonActionVfx>(DirectorOwner, TEXT("MockActionVfx"));
        DirectorOwner->AddInstanceComponent(ActionVfx);
        ActionVfx->RegisterComponent();

        UPointLightComponent* ActionOwnerLight = NewObject<UPointLightComponent>(DirectorOwner, TEXT("ActionVfxLight"));
        DirectorOwner->AddInstanceComponent(ActionOwnerLight);
        ActionOwnerLight->SetupAttachment(DirectorRoot);
        ActionOwnerLight->SetMobility(EComponentMobility::Movable);
        ActionOwnerLight->SetIntensity(444.0f);
        ActionOwnerLight->SetVolumetricScatteringIntensity(1.0f);
        ActionOwnerLight->RegisterComponent();

        UDragonSpellVfx* SpellVfx = NewObject<UDragonSpellVfx>(DirectorOwner, TEXT("CaveSpellVfx"));
        DirectorOwner->AddInstanceComponent(SpellVfx);
        SpellVfx->RegisterComponent();

        AActor* SpellEffectLightActor = nullptr;
        UPointLightComponent* SpellEffectLight = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("GSFX_LightHit"), 555.0f, 2.0f, &SpellEffectLightActor);

        AActor* SpellOwnedFogActor = nullptr;
        SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(World, TEXT("GSFX_VolFog"), &SpellOwnedFogActor);

        for (const int32 SpellId : EnvSpellIds)
        {
            const TSharedPtr<FJsonObject> SpellDef = Registry.GetSpell(SpellId);
            if (!TestTrue(FString::Printf(TEXT("Load GS%02d definition"), SpellId), SpellDef.IsValid()))
            {
                World->DestroyWorld(false);
                return false;
            }
            bool bReplaceFog = true;
            SpellDef->TryGetBoolField(TEXT("environment_replace_fog"), bReplaceFog);

            TArray<AActor*> OwnedActors = {SpellEffectLightActor};
            if (bReplaceFog)
            {
                OwnedActors.Add(SpellOwnedFogActor);
            }

            FString Error;
            if (!TestTrue(
                    FString::Printf(TEXT("GS%02d PrepareEnvironment succeeds in cave without DirectionalLight (%s)"), SpellId, *Error),
                    SpellVfx->PrepareEnvironmentForAudit(SpellDef, Caster, Target, OwnedActors, Error)))
            {
                AddError(Error);
                World->DestroyWorld(false);
                return false;
            }

            TestEqual(
                FString::Printf(TEXT("GS%02d chapter fog visibility matches environment_replace_fog"), SpellId),
                ChapterFog->IsVisible(),
                !bReplaceFog);
            TestFalse(TEXT("Caster mesh disables decal reception during spell"), bool(Caster->GetSkeletalMeshComponent()->bReceivesDecals));
            TestFalse(TEXT("Target mesh disables decal reception during spell"), bool(Target->GetSkeletalMeshComponent()->bReceivesDecals));

            const TSharedRef<FJsonObject> Diag0 = SpellVfx->EnvironmentDiagnostics();
            const TArray<TSharedPtr<FJsonValue>>& BoundLights = Diag0->GetArrayField(TEXT("lights"));
            TestEqual(FString::Printf(TEXT("GS%02d binds exactly 5 cave scene lights (1 Sky + 4 fallback local)"), SpellId), BoundLights.Num(), 5);
            int32 FallbackCount = 0;
            for (const auto& Entry : BoundLights)
            {
                if (Entry->AsObject()->GetBoolField(TEXT("fallback_local")))
                {
                    ++FallbackCount;
                }
            }
            TestEqual(FString::Printf(TEXT("GS%02d marks 4 local cave lights as fallback_local"), SpellId), FallbackCount, 4);

            const double TotalFrames = SpellDef->GetNumberField(TEXT("frames"));
            const double MidFrame = FMath::Clamp(SpellDef->GetNumberField(TEXT("hit")), 1.0, TotalFrames);
            SpellVfx->StepEnvironmentForAudit(MidFrame);

            // Non-environment lights must never be touched
            TestEqual(TEXT("Caster attached prop light untouched"), CasterPropLight->Intensity, 333.0f);
            TestEqual(TEXT("Owner ActionVfx light untouched"), ActionOwnerLight->Intensity, 444.0f);
            TestEqual(TEXT("Spell Effects GSFX_LightHit untouched"), SpellEffectLight->Intensity, 555.0f);
            TestEqual(TEXT("Hidden scene light untouched"), HiddenLight->Intensity, 777.0f);
            TestEqual(TEXT("bAffectsWorld=false light untouched"), DisabledWorldLight->Intensity, 888.0f);

            // Volumetric scattering safety check
            if (bReplaceFog)
            {
                TestEqual(FString::Printf(TEXT("GS%02d zeroes cave local light scattering during authored VolFog"), SpellId), ShaftSpot->VolumetricScatteringIntensity, 0.0f);
                TestEqual(FString::Printf(TEXT("GS%02d zeroes cave point light scattering during authored VolFog"), SpellId), CaveGlow->VolumetricScatteringIntensity, 0.0f);
            }
            else
            {
                TestEqual(FString::Printf(TEXT("GS%02d preserves zero scattering on SkyFill"), SpellId), SkyFill->VolumetricScatteringIntensity, 0.0f);
                TestEqual(FString::Printf(TEXT("GS%02d preserves zero scattering on RectLight"), SpellId), KeyRect->VolumetricScatteringIntensity, 0.0f);
                TestEqual(FString::Printf(TEXT("GS%02d preserves 0.6 scattering on PointLight"), SpellId), CaveGlow->VolumetricScatteringIntensity, 0.6f);
                TestEqual(FString::Printf(TEXT("GS%02d preserves 7.5 scattering on Shaft SpotLight"), SpellId), ShaftSpot->VolumetricScatteringIntensity, 7.5f);
            }

            // Simulate chapter LevelSequence (e.g. SEQ_Ch10) animating FIRE_fireA mid-cast during TG_PrePhysics,
            // followed by OnWorldPostActorTick re-applying the spell dimming ratio before rendering.
            const float ExpectedRatioFromGlow = CaveGlow->Intensity / 1000.0f;
            TorchDynamic->SetIntensity(120.0f);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60.0f);
            TestTrue(
                FString::Printf(TEXT("GS%02d OnWorldPostActorTick modulates Sequencer-animated torch proportionally"), SpellId),
                FMath::IsNearlyEqual(TorchDynamic->Intensity, 120.0f * ExpectedRatioFromGlow, 0.01f));

            const TSharedRef<FJsonObject> DiagMid = SpellVfx->EnvironmentDiagnostics();
            for (const auto& Entry : DiagMid->GetArrayField(TEXT("lights")))
            {
                const auto Row = Entry->AsObject();
                TestTrue(
                    FString::Printf(TEXT("GS%02d live intensity matches expected_intensity"), SpellId),
                    FMath::Abs(Row->GetNumberField(TEXT("intensity")) - Row->GetNumberField(TEXT("expected_intensity"))) < 1e-3);
            }

            SpellVfx->RestoreEnvironment();

            // Exact bit-identical restoration of all lights, fogs, and body decal flags
            TestEqual(TEXT("SkyFill intensity restored"), SkyFill->Intensity, 0.3f);
            TestEqual(TEXT("SkyFill scattering restored"), SkyFill->VolumetricScatteringIntensity, 0.0f);
            TestEqual(TEXT("CaveGlow intensity restored"), CaveGlow->Intensity, 1000.0f);
            TestEqual(TEXT("CaveGlow scattering restored"), CaveGlow->VolumetricScatteringIntensity, 0.6f);
            TestEqual(TEXT("TorchDynamic intensity restored to pre-spell 0.0f"), TorchDynamic->Intensity, 0.0f);
            TestEqual(TEXT("TorchDynamic scattering restored"), TorchDynamic->VolumetricScatteringIntensity, 1.0f);
            TestEqual(TEXT("ShaftSpot intensity restored"), ShaftSpot->Intensity, 15000.0f);
            TestEqual(TEXT("ShaftSpot scattering restored"), ShaftSpot->VolumetricScatteringIntensity, 7.5f);
            TestEqual(TEXT("KeyRect intensity restored"), KeyRect->Intensity, 220.0f);
            TestEqual(TEXT("KeyRect scattering restored"), KeyRect->VolumetricScatteringIntensity, 0.0f);
            TestTrue(TEXT("ChapterFog visibility restored"), ChapterFog->IsVisible());
            TestTrue(TEXT("Caster bReceivesDecals restored"), bool(Caster->GetSkeletalMeshComponent()->bReceivesDecals));
            TestTrue(TEXT("Target bReceivesDecals restored"), bool(Target->GetSkeletalMeshComponent()->bReceivesDecals));

            // Post-restore OnWorldPostActorTick must be a complete no-op
            TorchDynamic->SetIntensity(95.0f);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60.0f);
            TestEqual(TEXT("OnWorldPostActorTick detached after RestoreEnvironment"), TorchDynamic->Intensity, 95.0f);
            TorchDynamic->SetIntensity(0.0f);
        }

        // Verify missing owned VolFog on ReplaceFog=true still fails closed cleanly without mutating chapter fog
        {
            const TSharedPtr<FJsonObject> Gs06 = Registry.GetSpell(6);
            FString ExpectedFogError;
            TestFalse(
                TEXT("GS06 without owned GSFX_VolFog fails cleanly"),
                SpellVfx->PrepareEnvironmentForAudit(Gs06, Caster, Target, {}, ExpectedFogError));
            TestEqual(TEXT("Missing VolFog error message preserved"), ExpectedFogError, FString(TEXT("法術原生體積霧演員缺失或重複")));
            TestTrue(TEXT("ChapterFog remains visible on atomic validation failure"), ChapterFog->IsVisible());
        }

        World->DestroyWorld(false);
    }

    // Subcase 2: Pure underground chamber with NO DirectionalLight, NO SkyLight, and NO chapter fog (PointLight + RectLight only),
    // PLUS purely emissive void with 0 lights and 0 fogs.
    for (int32 Mode = 0; Mode < 2; ++Mode)
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        UPointLightComponent* LocalPt = (Mode == 0) ? SpawnEnvTestLight<UPointLightComponent>(World, TEXT("UndergroundPt"), 180.0f, 0.8f) : nullptr;
        URectLightComponent* LocalRect = (Mode == 0) ? SpawnEnvTestLight<URectLightComponent>(World, TEXT("UndergroundRect"), 90.0f, 0.0f) : nullptr;
        AActor* FogEffectActor = nullptr;
        SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(World, TEXT("GSFX_VolFog"), &FogEffectActor);

        AActor* Host = World->SpawnActor<AActor>();
        UDragonSpellVfx* SpellVfx = NewObject<UDragonSpellVfx>(Host);
        Host->AddInstanceComponent(SpellVfx);
        SpellVfx->RegisterComponent();

        for (const int32 SpellId : EnvSpellIds)
        {
            const TSharedPtr<FJsonObject> SpellDef = Registry.GetSpell(SpellId);
            bool bReplaceFog = true;
            SpellDef->TryGetBoolField(TEXT("environment_replace_fog"), bReplaceFog);
            TArray<AActor*> Owned;
            if (bReplaceFog)
            {
                Owned.Add(FogEffectActor);
            }
            FString Error;
            TestTrue(
                FString::Printf(TEXT("Mode %d GS%02d succeeds without SkyLight or chapter fog"), Mode, SpellId),
                SpellVfx->PrepareEnvironmentForAudit(SpellDef, nullptr, nullptr, Owned, Error));
            SpellVfx->StepEnvironmentForAudit(24.0);
            SpellVfx->RestoreEnvironment();
            if (Mode == 0)
            {
                TestEqual(TEXT("UndergroundPt restored"), LocalPt->Intensity, 180.0f);
                TestEqual(TEXT("UndergroundPt scattering restored"), LocalPt->VolumetricScatteringIntensity, 0.8f);
                TestEqual(TEXT("UndergroundRect restored"), LocalRect->Intensity, 90.0f);
                TestEqual(TEXT("UndergroundRect scattering restored"), LocalRect->VolumetricScatteringIntensity, 0.0f);
            }
        }
        World->DestroyWorld(false);
    }

    // Subcase 3: Outdoor scene with DirectionalLight + SkyLight + decorative PointLight/RectLight
    // Verifies decorative local lights are NOT bound when DirectionalLight is present (100% Batch 150 parity).
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        UDirectionalLightComponent* Sun = SpawnEnvTestLight<UDirectionalLightComponent>(World, TEXT("Sun"), 5.4f, 1.0f);
        USkyLightComponent* Sky = SpawnEnvTestLight<USkyLightComponent>(World, TEXT("Sky"), 1.0f, 1.0f);
        UPointLightComponent* Brazier = SpawnEnvTestLight<UPointLightComponent>(World, TEXT("OutdoorBrazier"), 250.0f, 1.0f);
        URectLightComponent* WindowFill = SpawnEnvTestLight<URectLightComponent>(World, TEXT("OutdoorFill"), 80.0f, 0.0f);
        AActor* FogEffectActor = nullptr;
        SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(World, TEXT("GSFX_VolFog"), &FogEffectActor);

        AActor* Host = World->SpawnActor<AActor>();
        UDragonSpellVfx* SpellVfx = NewObject<UDragonSpellVfx>(Host);
        Host->AddInstanceComponent(SpellVfx);
        SpellVfx->RegisterComponent();

        const TSharedPtr<FJsonObject> Gs07 = Registry.GetSpell(7);
        FString Error;
        TestTrue(TEXT("Outdoor GS07 PrepareEnvironment succeeds"), SpellVfx->PrepareEnvironmentForAudit(Gs07, nullptr, nullptr, {FogEffectActor}, Error));
        TestEqual(TEXT("Outdoor scene binds only DirectionalLight + SkyLight"), SpellVfx->EnvironmentDiagnostics()->GetArrayField(TEXT("lights")).Num(), 2);
        SpellVfx->StepEnvironmentForAudit(Gs07->GetNumberField(TEXT("hit")));
        TestEqual(TEXT("Outdoor decorative PointLight untouched when DirectionalLight exists"), Brazier->Intensity, 250.0f);
        TestEqual(TEXT("Outdoor decorative RectLight untouched when DirectionalLight exists"), WindowFill->Intensity, 80.0f);
        SpellVfx->RestoreEnvironment();
        TestEqual(TEXT("Outdoor Sun restored"), Sun->Intensity, 5.4f);
        TestEqual(TEXT("Outdoor Sky restored"), Sky->Intensity, 1.0f);
        World->DestroyWorld(false);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonAllChaptersSpellEnvironmentMatrixTest,
    "DragonSwords.SpellEnvironment.AllChaptersAndSpellsMatrixAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonAllChaptersSpellEnvironmentMatrixTest::RunTest(const FString&)
{
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();
    FDragonDataRegistry Registry;
    FString InitError;
    if (!TestTrue(TEXT("Initialize data registry for all-chapter spell environment audit"), Registry.Initialize(DataDir, InitError)))
    {
        AddError(InitError);
        return false;
    }

    TSharedPtr<FJsonObject> SpellIdx, BattleEnvs, TacRegistry;
    if (!TestTrue(TEXT("Load global-spells-index.json"), LoadSpellEnvironmentJson(DataDir / TEXT("global-spells-index.json"), SpellIdx)) ||
        !TestTrue(TEXT("Load battle-environments.json"), LoadSpellEnvironmentJson(DataDir / TEXT("battle-environments.json"), BattleEnvs)) ||
        !TestTrue(TEXT("Load tactical-registry.json"), LoadSpellEnvironmentJson(DataDir / TEXT("tactical-registry.json"), TacRegistry)))
    {
        return false;
    }

    TArray<int32> AllSpellIds;
    TArray<int32> BattleEnvSpellIds;
    TArray<int32> MapLightSpellIds;
    for (const auto& Pair : SpellIdx->GetObjectField(TEXT("spells"))->Values)
    {
        const int32 Sid = FCString::Atoi(*Pair.Key);
        AllSpellIds.Add(Sid);
        const TSharedPtr<FJsonObject> Shard = Registry.GetSpell(Sid);
        if (!TestTrue(FString::Printf(TEXT("Load spell shard GS%02d"), Sid), Shard.IsValid()))
        {
            return false;
        }
        if (Shard->HasField(TEXT("environment_lights")))
        {
            BattleEnvSpellIds.Add(Sid);
        }
        const TSharedPtr<FJsonObject>* MapBlock = nullptr;
        if (Shard->TryGetObjectField(TEXT("map"), MapBlock) && MapBlock && (*MapBlock)->HasField(TEXT("lights_by_level")))
        {
            MapLightSpellIds.Add(Sid);
        }
    }
    AllSpellIds.Sort();
    BattleEnvSpellIds.Sort();
    MapLightSpellIds.Sort();
    TestEqual(TEXT("Exactly 6 battle spells carry environment_lights (GS05-07, GS10-12)"), BattleEnvSpellIds.Num(), 6);
    TestEqual(TEXT("Exactly 10 map spells carry lights_by_level"), MapLightSpellIds.Num(), 10);

    // 1. Scan all 32 real battle .umap files from battle-environments.json on disk, verify Ch10/25/26/27 have 0 DirectionalLight,
    //    and run full multi-frame Prepare -> Step -> Restore cycles across every battle scene (all 35 spells on Ch10; all 6 env spells on all 32 scenes).
    const TSharedPtr<FJsonObject> ChaptersObj = BattleEnvs->GetObjectField(TEXT("chapters"));
    int32 ScannedScenes = 0;
    int32 CaveFallbackScenes = 0;
    int32 TotalLifecycleRuns = 0;

    for (int32 Chap = 1; Chap <= 30; ++Chap)
    {
        const TSharedPtr<FJsonObject> ChEntry = ChaptersObj->GetObjectField(FString::FromInt(Chap));
        TArray<FString> MapPackages;
        const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
        if (ChEntry->TryGetArrayField(TEXT("variants"), Variants) && Variants && !Variants->IsEmpty())
        {
            for (const auto& V : *Variants)
            {
                MapPackages.Add(V->AsString());
            }
        }
        else
        {
            MapPackages.Add(ChEntry->GetStringField(TEXT("level")));
        }

        for (int32 VarIdx = 0; VarIdx < MapPackages.Num(); ++VarIdx)
        {
            FUmapComponentInventory Inv;
            FString ScanError;
            if (!TestTrue(
                    FString::Printf(TEXT("Scan battle umap Ch%02d(v%d) %s"), Chap, VarIdx, *MapPackages[VarIdx]),
                    ScanUmapComponentInventory(MapPackages[VarIdx], Inv, ScanError)))
            {
                AddError(ScanError);
                return false;
            }
            ++ScannedScenes;
            if (Inv.DirectionalLights == 0)
            {
                ++CaveFallbackScenes;
            }
            if (Chap == 10)
            {
                TestEqual(TEXT("Ch10_Cave.umap on disk has 0 DirectionalLightComponents"), Inv.DirectionalLights, 0);
                TestEqual(TEXT("Ch10_Cave.umap on disk has 1 SkyLightComponent"), Inv.SkyLights, 1);
                TestEqual(TEXT("Ch10_Cave.umap on disk has 5 PointLightComponents"), Inv.PointLights, 5);
                TestEqual(TEXT("Ch10_Cave.umap on disk has 6 RectLightComponents"), Inv.RectLights, 6);
                TestEqual(TEXT("Ch10_Cave.umap on disk has 1 ExponentialHeightFogComponent"), Inv.HeightFogs, 1);
            }

            UWorld* SceneWorld = UWorld::CreateWorld(EWorldType::Game, false);
            TArray<TPair<ULightComponentBase*, FVector2f>> SavedLightTruth;
            TArray<UExponentialHeightFogComponent*> SavedFogs;

            for (int32 I = 0; I < Inv.DirectionalLights; ++I)
            {
                const float IntVal = (I == 0) ? 4.5f : 0.4f;
                const float ScatVal = (I == 0) ? 1.0f : 0.0f;
                SavedLightTruth.Add({SpawnEnvTestLight<UDirectionalLightComponent>(SceneWorld, NAME_None, IntVal, ScatVal), FVector2f(IntVal, ScatVal)});
            }
            for (int32 I = 0; I < Inv.SkyLights; ++I)
            {
                const float ScatVal = (Chap == 27) ? 0.0f : 1.0f;
                SavedLightTruth.Add({SpawnEnvTestLight<USkyLightComponent>(SceneWorld, NAME_None, 0.5f, ScatVal), FVector2f(0.5f, ScatVal)});
            }
            for (int32 I = 0; I < Inv.PointLights; ++I)
            {
                const float IntVal = (I == 0 && (Chap == 10 || Chap == 25)) ? 0.0f : (15.0f + float(I));
                SavedLightTruth.Add({SpawnEnvTestLight<UPointLightComponent>(SceneWorld, NAME_None, IntVal, 0.6f), FVector2f(IntVal, 0.6f)});
            }
            for (int32 I = 0; I < Inv.SpotLights; ++I)
            {
                SavedLightTruth.Add({SpawnEnvTestLight<USpotLightComponent>(SceneWorld, NAME_None, 1200.0f, 7.5f), FVector2f(1200.0f, 7.5f)});
            }
            for (int32 I = 0; I < Inv.RectLights; ++I)
            {
                const float ScatVal = (Chap >= 27) ? 0.0f : 1.0f;
                SavedLightTruth.Add({SpawnEnvTestLight<URectLightComponent>(SceneWorld, NAME_None, 120.0f + float(I), ScatVal), FVector2f(120.0f + float(I), ScatVal)});
            }
            for (int32 I = 0; I < Inv.HeightFogs; ++I)
            {
                UExponentialHeightFogComponent* Fog = SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(SceneWorld, NAME_None);
                Fog->SetVisibility(true);
                SavedFogs.Add(Fog);
            }

            ASkeletalMeshActor* Caster = SceneWorld->SpawnActor<ASkeletalMeshActor>();
            ASkeletalMeshActor* Target = SceneWorld->SpawnActor<ASkeletalMeshActor>();
            AActor* OwnedFogActor = nullptr;
            SpawnEnvTestComponentActor<UExponentialHeightFogComponent>(SceneWorld, TEXT("GSFX_VolFog"), &OwnedFogActor);
            AActor* Host = SceneWorld->SpawnActor<AActor>();
            UDragonSpellVfx* SpellVfx = NewObject<UDragonSpellVfx>(Host);
            Host->AddInstanceComponent(SpellVfx);
            SpellVfx->RegisterComponent();

            const int32 ExpectedBoundLights = (Inv.DirectionalLights > 0)
                ? (Inv.DirectionalLights + Inv.SkyLights)
                : (Inv.SkyLights + Inv.PointLights + Inv.SpotLights + Inv.RectLights);

            const TArray<int32>& SpellsToRun = (Chap == 10) ? AllSpellIds : BattleEnvSpellIds;
            for (const int32 Sid : SpellsToRun)
            {
                const TSharedPtr<FJsonObject> Def = Registry.GetSpell(Sid);
                const bool bHasEnv = Def->HasField(TEXT("environment_lights"));
                bool bReplaceFog = true;
                Def->TryGetBoolField(TEXT("environment_replace_fog"), bReplaceFog);
                TArray<AActor*> Owned;
                if (bHasEnv && bReplaceFog)
                {
                    Owned.Add(OwnedFogActor);
                }
                FString Error;
                if (!TestTrue(
                        FString::Printf(TEXT("Ch%02d(v%d) x GS%02d PrepareEnvironment (%s)"), Chap, VarIdx, Sid, *Error),
                        SpellVfx->PrepareEnvironmentForAudit(Def, Caster, Target, Owned, Error)))
                {
                    SceneWorld->DestroyWorld(false);
                    return false;
                }
                if (bHasEnv && SpellVfx->EnvironmentDiagnostics()->GetArrayField(TEXT("lights")).Num() != ExpectedBoundLights)
                {
                    AddError(FString::Printf(TEXT("Ch%02d(v%d) x GS%02d bound light count mismatch"), Chap, VarIdx, Sid));
                    SceneWorld->DestroyWorld(false);
                    return false;
                }
                const double EndFrame = Def->HasField(TEXT("frames")) ? Def->GetNumberField(TEXT("frames")) : 60.0;
                const double HitFrame = Def->HasField(TEXT("hit")) ? Def->GetNumberField(TEXT("hit")) : (EndFrame * 0.5);
                SpellVfx->StepEnvironmentForAudit(HitFrame * 0.5);
                SpellVfx->StepEnvironmentForAudit(HitFrame);
                SpellVfx->StepEnvironmentForAudit(EndFrame);
                SpellVfx->RestoreEnvironment();

                for (const auto& Pair : SavedLightTruth)
                {
                    if (Pair.Key->Intensity != Pair.Value.X || Pair.Key->VolumetricScatteringIntensity != Pair.Value.Y)
                    {
                        AddError(FString::Printf(TEXT("Ch%02d(v%d) x GS%02d failed exact light restoration"), Chap, VarIdx, Sid));
                        SceneWorld->DestroyWorld(false);
                        return false;
                    }
                }
                for (UExponentialHeightFogComponent* Fog : SavedFogs)
                {
                    if (!Fog->IsVisible())
                    {
                        AddError(FString::Printf(TEXT("Ch%02d(v%d) x GS%02d failed fog restoration"), Chap, VarIdx, Sid));
                        SceneWorld->DestroyWorld(false);
                        return false;
                    }
                }
                ++TotalLifecycleRuns;
            }
            SceneWorld->DestroyWorld(false);
        }
    }
    TestEqual(TEXT("All 32 battle .umap scenes scanned from disk"), ScannedScenes, 32);
    TestEqual(TEXT("Exactly 4 cave/corridor battle scenes (Ch10, Ch25, Ch26, Ch27) use local-light fallback"), CaveFallbackScenes, 4);
    TestEqual(TEXT("All Ch10x35 + 31x6 = 221 spell environment lifecycles passed"), TotalLifecycleRuns, 221);

    // 2. Verify all 30 playable tactical maps (Map00..Map29) x 10 map-light spells have valid SUN / CHAR_FILL / SKYLIGHT bindings
    const TSharedPtr<FJsonObject> TacMaps = TacRegistry->GetObjectField(TEXT("maps"));
    int32 VerifiedMapSpellPairs = 0;
    for (int32 MapId = 0; MapId < 30; ++MapId)
    {
        const TSharedPtr<FJsonObject> MapEntry = TacMaps->GetObjectField(FString::FromInt(MapId));
        const FString LevelPkg = MapEntry->GetStringField(TEXT("level"));
        FUmapComponentInventory TacInv;
        FString TacErr;
        if (!TestTrue(FString::Printf(TEXT("Scan playable tactical map %d: %s"), MapId, *LevelPkg), ScanUmapComponentInventory(LevelPkg, TacInv, TacErr)))
        {
            AddError(TacErr);
            return false;
        }
        TestTrue(FString::Printf(TEXT("Tactical map %s has DirectionalLight and SkyLight"), *LevelPkg), TacInv.DirectionalLights >= 2 && TacInv.SkyLights >= 1);

        for (const int32 Sid : MapLightSpellIds)
        {
            const TSharedPtr<FJsonObject> Shard = Registry.GetSpell(Sid);
            const TSharedPtr<FJsonObject> LightsByLevel = Shard->GetObjectField(TEXT("map"))->GetObjectField(TEXT("lights_by_level"));
            const TSharedPtr<FJsonObject>* LevelLights = nullptr;
            if (!LightsByLevel->TryGetObjectField(LevelPkg, LevelLights) || !LevelLights || !LevelLights->IsValid())
            {
                AddError(FString::Printf(TEXT("Tactical map %s missing lights_by_level in GS%02d"), *LevelPkg, Sid));
                return false;
            }
            for (const TCHAR* Role : {TEXT("SUN"), TEXT("CHAR_FILL"), TEXT("SKYLIGHT")})
            {
                const TSharedPtr<FJsonObject>* RoleObj = nullptr;
                if (!(*LevelLights)->TryGetObjectField(Role, RoleObj) || !RoleObj || !RoleObj->IsValid() ||
                    (*RoleObj)->GetStringField(TEXT("actor")).IsEmpty() || (*RoleObj)->GetStringField(TEXT("component")).IsEmpty())
                {
                    AddError(FString::Printf(TEXT("Tactical map %s missing valid %s binding in GS%02d"), *LevelPkg, Role, Sid));
                    return false;
                }
            }
            ++VerifiedMapSpellPairs;
        }
    }
    TestEqual(TEXT("All 30 playable tactical maps x 10 map-light spells = 300 bindings valid"), VerifiedMapSpellPairs, 300);

    return true;
}
#endif
