#if WITH_DEV_AUTOMATION_TESTS
#include "DragonRenderReadiness.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureLODSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

namespace
{
FString ToBatch153ObjectPath(const FString& PkgPath)
{
    return PkgPath.Contains(TEXT(".")) ? PkgPath : PkgPath + TEXT(".") + FPaths::GetBaseFilename(PkgPath);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonSpellVfxTexturesNeverStreamAndLosslessTest,
    "DragonSwords.Spell.VfxTexturesNeverStreamAndLossless",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonSpellVfxTexturesNeverStreamAndLosslessTest::RunTest(const FString&)
{
    // 1. Verify [Mac DeviceProfile] protects TEXTUREGROUP_Effects & EffectsNotFiltered with TLCA_None
    UDeviceProfile* MacProfile = UDeviceProfileManager::Get().FindProfile(TEXT("Mac"), false);
    if (!TestNotNull(TEXT("Mac DeviceProfile exists"), MacProfile))
    {
        return false;
    }
    const UTextureLODSettings* LodSettings = MacProfile->GetTextureLODSettings();
    if (!TestNotNull(TEXT("Mac DeviceProfile TextureLODSettings resolves"), LodSettings))
    {
        return false;
    }

    const FTextureLODGroup& EffectsGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_Effects);
    TestEqual(TEXT("TEXTUREGROUP_Effects LossyCompressionAmount is TLCA_None"),
              EffectsGroup.LossyCompressionAmount.GetValue(), TLCA_None);
    const FTextureLODGroup& EffectsUnfilteredGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_EffectsNotFiltered);
    TestEqual(TEXT("TEXTUREGROUP_EffectsNotFiltered LossyCompressionAmount is TLCA_None"),
              EffectsUnfilteredGroup.LossyCompressionAmount.GetValue(), TLCA_None);

    // 2. Verify representative high-frequency lightning, fire SubUV, smoke flipbook, pentacle, LUT, color atlas & Pyro textures
    for (const TCHAR* ParticleTexPkg : {
             TEXT("/Game/Shared/Texture2D/caae8fa0a6fa/T_Lightning_01"),
             TEXT("/Game/Shared/Texture2D/d18b6b93d8e6/T_Lightning_03"),
             TEXT("/Game/Shared/Texture2D/b3e8c0e34c97/T_Lightning_04"),
             TEXT("/Game/Shared/Texture2D/e94434723c6a/T_Lightning_05"),
             TEXT("/Game/Shared/Texture2D/cacd66180f04/T_Electric_01"),
             TEXT("/Game/Shared/Texture2D/dda8453112a0/T_Fire_SubUV_01"),
             TEXT("/Game/Shared/Texture2D/c7cfbff44cdc/T_Fire_SubUV_02"),
             TEXT("/Game/Shared/Texture2D/10e43fc3aec9/T_Shockwave_SubUV"),
             TEXT("/Game/Shared/Texture2D/5c34923e689a/T_VFX_SmokePuff_Animated_NonDir01"),
             TEXT("/Game/Shared/Texture2D/ca94b7c0f870/T_VFX_FireMagic_Pentacle"),
             TEXT("/Game/Shared/Texture2D/0fc334628551/T_MagicCircle_sky_04"),
             TEXT("/Game/Shared/Texture2D/035a61718002/T_VFX_LUT_Rainbow_01"),
             TEXT("/Game/Shared/CurveLinearColorAtlas/112eedb79aab/CA_Flame"),
             TEXT("/Game/Shared/CurveLinearColorAtlas/941908d1bb97/CA_Explosions"),
             TEXT("/Game/MegaMagicVFXBundle/VFX/MagicalExplosionsVFX/Essentials/Textures/T_TiledFire"),
             TEXT("/Game/ThrusterVFX/Resource/Texture/T_oilFire_01_4k"),
             TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_01"),
             TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_02")})
    {
        UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, *ToBatch153ObjectPath(ParticleTexPkg));
        if (!TestNotNull(FString::Printf(TEXT("Spell/VFX particle texture loads: %s"), ParticleTexPkg), Tex))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Spell/VFX particle texture has NeverStream=True: %s"), ParticleTexPkg),
                 Tex->NeverStream != 0);
#if WITH_EDITORONLY_DATA
        TestEqual(FString::Printf(TEXT("Spell/VFX particle texture has lossless TLCA_None: %s"), ParticleTexPkg),
                  Tex->LossyCompressionAmount.GetValue(), TLCA_None);
#endif
    }

    // 3. Verify summon PBR textures (Seraph A32) and Nanite grass / Ch09 lawn textures carry NeverStream=True & RDO protection
    for (const TCHAR* SummonTexPkg : {
             TEXT("/Game/Shared/Texture2D/91dceafdaba1/T_A32_body_base"),
             TEXT("/Game/Shared/Texture2D/932dae36eb3f/T_A32_head_base"),
             TEXT("/Game/Shared/Texture2D/f6eb6157d5be/T_A32_body_orm"),
             TEXT("/Game/Shared/Texture2D/2b97ed8b585f/T_A32_head_orm"),
             TEXT("/Game/DZ_Assets/DZ_Grasses/Textures/Grass/T_Grass_Blades_diffuse"),
             TEXT("/Game/DZ_Assets/DZ_Grasses/Textures/Grass/T_Grass_Blades_normal"),
             TEXT("/Game/DZ_Assets/DZ_Grasses/Textures/Other/T_MacroVariation"),
             TEXT("/Game/DZ_Assets/DZ_Grasses/Textures/Other/T_Overlay_500m"),
             TEXT("/Game/DZ_Assets/DZ_Grasses/Textures/Other/T_Spring_Colors_G"),
             TEXT("/Game/Chapters/Ch09/Texture2D/a444cc636ced/springGrass_Albedo_8k_I"),
             TEXT("/Game/Chapters/Ch09/Texture2D/096c9df881b2/springGrass_Opacity_8k")})
    {
        UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, *ToBatch153ObjectPath(SummonTexPkg));
        if (!TestNotNull(FString::Printf(TEXT("Seraph summon texture loads: %s"), SummonTexPkg), Tex))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Seraph summon texture has NeverStream=True: %s"), SummonTexPkg),
                 Tex->NeverStream != 0);
#if WITH_EDITORONLY_DATA
        TestTrue(FString::Printf(TEXT("Seraph summon texture protected from TLCA_Default: %s"), SummonTexPkg),
                 Tex->LossyCompressionAmount.GetValue() == TLCA_Low || Tex->LossyCompressionAmount.GetValue() == TLCA_None);
#endif
    }

    // 4. Transitive AssetRegistry dependency audit across representative spell sequences & persistent status VFX
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    TArray<FName> Queue = {
        FName(TEXT("/Game/Shared/GlobalSpells/GS02/SEQ_GS02_battle")),
        FName(TEXT("/Game/Shared/GlobalSpells/GS03/SEQ_GS03_battle")),
        FName(TEXT("/Game/Shared/GlobalSpells/GS07/SEQ_GS07_battle")),
        FName(TEXT("/Game/Shared/GlobalSpells/GS12/SEQ_GS12_battle")),
        FName(TEXT("/Game/Shared/GlobalSpells/GS27/SEQ_GS27")),
        FName(TEXT("/Game/Shared/GlobalSpells/GS32/SEQ_GS32_battle")),
        FName(TEXT("/Game/Shared/NiagaraSystem/b81e034cbb70/NS_Lightnings_Skeletal_01_NoLight_U9873")),
        FName(TEXT("/Game/Shared/NiagaraSystem/5335b7cafd5a/NS_Lightnings_Skeletal_01_NoLight_U4806")),
        FName(TEXT("/Game/Shared/NiagaraSystem/f03521527b47/NS_Trail_Soul_Move_NoLight_Off6717_U1471_NoLight")),
        FName(TEXT("/Game/Shared/NiagaraSystem/435f29acc707/NS_Soul_Ring_NoLight_U7686")),
        FName(TEXT("/Game/Shared/NiagaraSystem/dea05167ff99/NS_Trail_Soul_Move_NoLight_Off5433_U2374_NoLight"))
    };
    TSet<FName> Visited;
    for (const FName& S : Queue) Visited.Add(S);
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const FName Cur = Queue[Head];
        TArray<FName> Deps;
        AssetRegistry.GetDependencies(Cur, Deps, UE::AssetRegistry::EDependencyCategory::Package);
        for (const FName& Dep : Deps)
        {
            const FString DepStr = Dep.ToString();
            if (!DepStr.StartsWith(TEXT("/Game/")) || Visited.Contains(Dep)) continue;
            if (DepStr.Contains(TEXT("/Maps/")) || DepStr.Contains(TEXT("/SkeletalMesh/")) ||
                DepStr.Contains(TEXT("/AnimSequence/")) || DepStr.Contains(TEXT("/CharacterTextures/")) ||
                DepStr.Contains(TEXT("/Audio/")) || DepStr.Contains(TEXT("/SoundWave/")))
            {
                continue;
            }
            if (FPackageName::DoesPackageExist(DepStr))
            {
                Visited.Add(Dep);
                Queue.Add(Dep);
            }
        }
    }

    int32 AuditedTexCount = 0;
    int32 MissingNeverStreamCount = 0;
    for (const FName& Pkg : Visited)
    {
        TArray<FAssetData> Assets;
        AssetRegistry.GetAssetsByPackageName(Pkg, Assets, true);
        for (const FAssetData& AD : Assets)
        {
            if (AD.AssetClassPath == UTexture2D::StaticClass()->GetClassPathName())
            {
                if (UTexture2D* Tex = Cast<UTexture2D>(AD.GetAsset()))
                {
                    ++AuditedTexCount;
                    if (Tex->NeverStream == 0)
                    {
                        ++MissingNeverStreamCount;
                        AddError(FString::Printf(TEXT("Spell/Status VFX Texture2D missing NeverStream: %s"), *Pkg.ToString()));
                    }
                }
            }
        }
    }
    TestTrue(FString::Printf(TEXT("Audited >= 60 transitive spell/status Texture2Ds (got %d)"), AuditedTexCount),
             AuditedTexCount >= 60);
    TestEqual(TEXT("Zero transitive spell/status Texture2Ds left with NeverStream=False"),
              MissingNeverStreamCount, 0);

#if WITH_EDITORONLY_DATA
    // 5. Verify Ch09 battle Nanite grass & turf meshes pin full RootPage residency (TargetMinimumResidencyInKB >= 65536)
    for (const TCHAR* GrassSmPkg : {
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Medium_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Dense_Medium_1"),
             TEXT("/Game/Shared/StaticMesh/e9805013e66f/SM09_TurfLawnCut"),
             TEXT("/Game/Shared/StaticMesh/148b9e0ea85e/SM09_TurfGardenCut")})
    {
        UStaticMesh* GrassSm = LoadObject<UStaticMesh>(nullptr, *ToBatch153ObjectPath(GrassSmPkg));
        if (!TestNotNull(FString::Printf(TEXT("Ch09 grass StaticMesh loads: %s"), GrassSmPkg), GrassSm))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Ch09 grass StaticMesh pins Nanite TargetMinimumResidencyInKB >= 65536: %s"), GrassSmPkg),
                 GrassSm->GetNaniteSettings().TargetMinimumResidencyInKB >= 65536);
    }
#endif

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonWarmReentryStreamingAndNiagaraGuardTest,
    "DragonSwords.Spell.WarmReentryStreamingAndNiagaraAutoActivateGuard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonWarmReentryStreamingAndNiagaraGuardTest::RunTest(const FString&)
{
    // 1. Warm reentry must NEVER report ready while texture streaming resources are pending (Streaming > 0)
    //    nor before 6 consecutive quiet frames (> r.Streaming.FramesForFullUpdate = 5).
    FDragonRenderGateState WarmGate;
    TestFalse(TEXT("Warm reentry frame 1 blocked while Streaming == 5"), WarmGate.ObserveWarmReentry(true, 0, 0, 0, false, 5));
    TestFalse(TEXT("Warm reentry frame 2 blocked even if fence complete while Streaming == 2"), WarmGate.ObserveWarmReentry(true, 0, 0, 0, true, 2));
    for (int32 QuietIdx = 1; QuietIdx <= 5; ++QuietIdx)
    {
        TestFalse(FString::Printf(TEXT("Warm reentry quiet frame %d (< 6) blocked within 5-frame streaming scan window"), QuietIdx),
                  WarmGate.ObserveWarmReentry(true, 0, 0, 0, true, 0));
    }
    TestTrue(TEXT("Warm reentry ready after 6 consecutive quiet frames with Streaming == 0"), WarmGate.ObserveWarmReentry(true, 0, 0, 0, true, 0));

    // 2. Verify post-registration ANiagaraActor spawners never call no-op SetAutoActivate(false) before SetAsset
    const FString SrcDir = FPaths::ProjectDir() / TEXT("Source/DragonSwords");
    for (const TCHAR* RelCpp : {
             TEXT("DragonUnitStatusVfx.cpp"),
             TEXT("StoryDirector.cpp"),
             TEXT("DragonMapSpellBlaze.cpp"),
             TEXT("DragonMapSpellSonic.cpp"),
             TEXT("DragonMapSpellFairy.cpp"),
             TEXT("DragonMapSpellSeraph.cpp")})
    {
        FString Code;
        if (!TestTrue(FString::Printf(TEXT("Load %s"), RelCpp), FFileHelper::LoadFileToString(Code, *(SrcDir / RelCpp))))
        {
            return false;
        }
        TestFalse(FString::Printf(TEXT("%s must not call post-registration SetAutoActivate(false) on ANiagaraActor"), RelCpp),
                  Code.Contains(TEXT("->SetAutoActivate(false)")));
    }

    return true;
}
#endif
