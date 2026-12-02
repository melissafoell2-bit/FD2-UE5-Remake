#if WITH_DEV_AUTOMATION_TESTS
#include "DragonSurfaceSampling.h"

#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureLODSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "TextureEncodingSettings.h"

namespace
{
FString ToBatch152ObjectPath(const TCHAR* PkgPath)
{
    const FString PathStr(PkgPath);
    return PathStr.Contains(TEXT(".")) ? PathStr : PathStr + TEXT(".") + FPaths::GetBaseFilename(PathStr);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonOptimizationAssetsTest,
    "DragonSwords.Optimization.Batch152AssetsAndCookConfig",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonOptimizationAssetsTest::RunTest(const FString& Parameters)
{
    // 1. Verify Oodle Texture RDO supercompression settings (Report §4.2 & §5.2)
    const FResolvedTextureEncodingSettings& Enc = FResolvedTextureEncodingSettings::Get();
    TestTrue(TEXT("Oodle Texture RDO enabled on Final speed"), Enc.Project.bFinalUsesRDO != 0);
    TestEqual(TEXT("Oodle Texture FinalRDOLambda is 25"), static_cast<int32>(Enc.Project.FinalRDOLambda), 25);
    TestEqual(TEXT("Oodle Texture FinalEffortLevel is Normal"), Enc.Project.FinalEffortLevel, ETextureEncodeEffort::Normal);
    TestTrue(TEXT("Oodle Texture RDO disabled on Fast editor iteration speed"), Enc.Project.bFastUsesRDO == 0);
    TestEqual(TEXT("CookUsesSpeed resolves to Final"), Enc.Project.CookUsesSpeed, ETextureEncodeSpeed::Final);

    // 2. Verify DefaultEngine.ini streaming pool unpinning, skin cache & untouched PCM audio redline
    int32 FullyLoadCfg = 0;
    const bool bHasFullyLoadInSysSettings = GConfig->GetInt(
        TEXT("SystemSettings"),
        TEXT("r.Streaming.FullyLoadUsedTextures"),
        FullyLoadCfg,
        GEngineIni);
    TestTrue(
        TEXT("Global r.Streaming.FullyLoadUsedTextures=1 removed from [SystemSettings]"),
        !bHasFullyLoadInSysSettings || FullyLoadCfg == 0);
    if (IConsoleVariable* FullyLoadCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streaming.FullyLoadUsedTextures")))
    {
        TestEqual(TEXT("Runtime CVar r.Streaming.FullyLoadUsedTextures is 0"), FullyLoadCVar->GetInt(), 0);
    }

    int32 PoolSizeMB = 0;
    TestTrue(TEXT("r.Streaming.PoolSize present in [SystemSettings]"),
             GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.Streaming.PoolSize"), PoolSizeMB, GEngineIni));
    TestEqual(TEXT("r.Streaming.PoolSize remains 4000 MB"), PoolSizeMB, 4000);

    int32 SkinCacheLimitMB = 0;
    TestTrue(TEXT("r.SkinCache.SceneMemoryLimitInMB configured in [SystemSettings]"),
             GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.SkinCache.SceneMemoryLimitInMB"), SkinCacheLimitMB, GEngineIni));
    TestTrue(TEXT("r.SkinCache.SceneMemoryLimitInMB >= 384 MB"), SkinCacheLimitMB >= 384);

    if (IConsoleVariable* Bone16CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GPUSkin.Support16BitBoneIndex")))
    {
        TestTrue(TEXT("r.GPUSkin.Support16BitBoneIndex enabled"), Bone16CVar->GetInt() != 0);
    }

    FString AudioCompType;
    TestTrue(TEXT("DefaultAudioCompressionType remains configured"),
             GConfig->GetString(TEXT("/Script/Engine.AudioSettings"), TEXT("DefaultAudioCompressionType"), AudioCompType, GEngineIni));
    TestEqual(TEXT("Batch 214 DefaultAudioCompressionType switched to UE 5.8 native BinkAudio (4-6x smaller SFX; per-asset PCM overrides preserved)"),
              AudioCompType, FString(TEXT("BinkAudio")));

    bool bRayTracing = true;
    TestTrue(TEXT("DefaultEngine.ini configures r.RayTracing"),
             GConfig->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.RayTracing"), bRayTracing, GEngineIni));
    TestFalse(TEXT("Batch 214 disables unused project RayTracing shaders (r.RayTracing=False)"), bRayTracing);

    bool bHairStrands = true;
    TestTrue(TEXT("DefaultEngine.ini configures r.HairStrands.Enable"),
             GConfig->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.HairStrands.Enable"), bHairStrands, GEngineIni));
    TestFalse(TEXT("Batch 214 disables unused HairStrands shaders (0 Groom assets)"), bHairStrands);

    // 3. Verify both [Mac DeviceProfile] and [Windows DeviceProfile] 4K/2K Nyquist TextureLODGroups & 8K Cinematic Red Dragon exemption
    for (const TCHAR* ProfileName : {TEXT("Mac"), TEXT("Windows")})
    {
        UDeviceProfile* Profile = UDeviceProfileManager::Get().FindProfile(ProfileName, false);
        if (!TestNotNull(*FString::Printf(TEXT("%s DeviceProfile exists"), ProfileName), Profile))
        {
            return false;
        }
        const UTextureLODSettings* LodSettings = Profile->GetTextureLODSettings();
        if (!TestNotNull(*FString::Printf(TEXT("%s DeviceProfile TextureLODSettings resolves"), ProfileName), LodSettings))
        {
            return false;
        }

        const FTextureLODGroup& CinematicGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_Cinematic);
        TestEqual(*FString::Printf(TEXT("%s TEXTUREGROUP_Cinematic MaxLODSize is 8192"), ProfileName), CinematicGroup.MaxLODSize, 8192);
        TestEqual(*FString::Printf(TEXT("%s TEXTUREGROUP_Cinematic OptionalMaxLODSize is 8192"), ProfileName), CinematicGroup.OptionalMaxLODSize, 8192);
        TestEqual(*FString::Printf(TEXT("%s TEXTUREGROUP_Cinematic LossyCompressionAmount is TLCA_Low"), ProfileName),
                  CinematicGroup.LossyCompressionAmount.GetValue(), TLCA_Low);

        const FTextureLODGroup& UiGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_UI);
        TestEqual(*FString::Printf(TEXT("%s TEXTUREGROUP_UI MaxLODSize is 8192"), ProfileName), UiGroup.MaxLODSize, 8192);
        TestEqual(*FString::Printf(TEXT("%s TEXTUREGROUP_UI LossyCompressionAmount is TLCA_Lowest"), ProfileName),
                  UiGroup.LossyCompressionAmount.GetValue(), TLCA_Lowest);

        for (const TextureGroup DiffuseGroupId : {TEXTUREGROUP_World, TEXTUREGROUP_Character, TEXTUREGROUP_Weapon})
        {
            const FTextureLODGroup& Grp = LodSettings->GetTextureLODGroup(DiffuseGroupId);
            TestEqual(*FString::Printf(TEXT("%s Standard 3D diffuse group MaxLODSize is 4096"), ProfileName), Grp.MaxLODSize, 4096);
            TestEqual(*FString::Printf(TEXT("%s Standard 3D diffuse group OptionalMaxLODSize is 4096"), ProfileName), Grp.OptionalMaxLODSize, 4096);
        }

        for (const TextureGroup NormSpecGroupId : {
                 TEXTUREGROUP_WorldNormalMap,
                 TEXTUREGROUP_WorldSpecular,
                 TEXTUREGROUP_CharacterNormalMap,
                 TEXTUREGROUP_CharacterSpecular,
                 TEXTUREGROUP_WeaponNormalMap,
                 TEXTUREGROUP_WeaponSpecular})
        {
            const FTextureLODGroup& Grp = LodSettings->GetTextureLODGroup(NormSpecGroupId);
            TestEqual(*FString::Printf(TEXT("%s Normal/Specular group MaxLODSize is 4096"), ProfileName), Grp.MaxLODSize, 4096);
            TestEqual(*FString::Printf(TEXT("%s Normal/Specular group pinned to TLCA_Low (Lambda=10)"), ProfileName),
                      Grp.LossyCompressionAmount.GetValue(), TLCA_Low);
        }

        const FTextureLODGroup& ChibiDiffuseGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_Project01);
        TestEqual(*FString::Printf(TEXT("%s Pure Chibi diffuse group Project01 MaxLODSize is 2048"), ProfileName), ChibiDiffuseGroup.MaxLODSize, 2048);
        const FTextureLODGroup& ChibiOrmGroup = LodSettings->GetTextureLODGroup(TEXTUREGROUP_Project02);
        TestEqual(*FString::Printf(TEXT("%s Pure Chibi ORM group Project02 MaxLODSize is 2048"), ProfileName), ChibiOrmGroup.MaxLODSize, 2048);
        TestEqual(*FString::Printf(TEXT("%s Pure Chibi ORM group Project02 pinned to TLCA_Low"), ProfileName),
                  ChibiOrmGroup.LossyCompressionAmount.GetValue(), TLCA_Low);
    }

    // 4. Verify 8K Title Red Dragon close-up plates exemption (TitleRedDragonTests & TitleGameMode gate)
    UTexture2D* PlatesC = LoadObject<UTexture2D>(nullptr, *ToBatch152ObjectPath(TEXT("/Game/Title/Tex/T_DS_Plates_C")));
    if (!TestNotNull(TEXT("Title 8K Red Dragon T_DS_Plates_C loads"), PlatesC))
    {
        return false;
    }
    TestEqual(TEXT("T_DS_Plates_C assigned to TEXTUREGROUP_Cinematic"),
              PlatesC->LODGroup.GetValue(), TEXTUREGROUP_Cinematic);
    TestTrue(TEXT("T_DS_Plates_C NeverStream enabled"), PlatesC->NeverStream != 0);
    TestEqual(TEXT("T_DS_Plates_C imported width remains 8192"), PlatesC->GetImportedSize().X, 8192);
    TestEqual(TEXT("T_DS_Plates_C imported height remains 8192"), PlatesC->GetImportedSize().Y, 8192);
    if (!GUsingNullRHI && PlatesC->GetResource() != nullptr)
    {
        TestEqual(TEXT("T_DS_Plates_C runtime width remains 8192"), PlatesC->GetSizeX(), 8192);
        TestEqual(TEXT("T_DS_Plates_C runtime height remains 8192"), PlatesC->GetSizeY(), 8192);
    }
#if WITH_EDITORONLY_DATA
    TestEqual(TEXT("T_DS_Plates_C LossyCompressionAmount is TLCA_Low"),
              PlatesC->LossyCompressionAmount.GetValue(), TLCA_Low);
#endif

    // 5. Verify NeverStream protection on representative world-space / high-tiling ground, slab & carpet textures
    for (const TCHAR* GroundPkg : {
             TEXT("/Game/Chapters/Ch01/Texture2D/60d010429e56/T01c_map_splat_v3"),
             TEXT("/Game/Chapters/Ch09/Texture2D/37414e81b89a/T09c_map_splat"),
             TEXT("/Game/Shared/Texture2D/da5a9ecde028/T_T01_GroundMask_c1q"),
             TEXT("/Game/Shared/Texture2D/035ae54a17cf/T09_GroundNear_0_basecolor"),
             TEXT("/Game/Shared/Texture2D/31db58162d65/T_KB3D_ENC_CobblestoneFloorB_basecolor"),
             TEXT("/Game/Prologue/P32/Tex/T_P32v2_carpet_B"),
             TEXT("/Game/Flowers_and_Plants_Nature_Pack/Textures/Landscape/T_Grass01_4096_B")})
    {
        UTexture2D* GroundTex = LoadObject<UTexture2D>(nullptr, *ToBatch152ObjectPath(GroundPkg));
        if (!TestNotNull(FString::Printf(TEXT("Ground/carpet texture loads: %s"), GroundPkg), GroundTex))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Ground/carpet texture protected with NeverStream: %s"), GroundPkg),
                 GroundTex->NeverStream != 0);
    }

    // Verify pure top-down tactical chibi-exclusive 2K group assignment
    if (UTexture2D* ChibiBase = LoadObject<UTexture2D>(
            nullptr, *ToBatch152ObjectPath(TEXT("/Game/Shared/Texture2D/1b59891e69fc/T_SaulHr_BaseColor"))))
    {
        TestEqual(TEXT("Pure Chibi T_SaulHr_BaseColor uses TEXTUREGROUP_Project01"),
                  ChibiBase->LODGroup.GetValue(), TEXTUREGROUP_Project01);
    }
    if (UTexture2D* ChibiOrm = LoadObject<UTexture2D>(
            nullptr, *ToBatch152ObjectPath(TEXT("/Game/Shared/Texture2D/8d74ba24d9d0/T_SaulHr_ORM"))))
    {
        TestEqual(TEXT("Pure Chibi T_SaulHr_ORM uses TEXTUREGROUP_Project02"),
                  ChibiOrm->LODGroup.GetValue(), TEXTUREGROUP_Project02);
    }

    // 6. Verify AnimatedSparseVolumeTexture integrity (distinct breath vs cloud fire frame counts preserved)
    auto* FireBreath = LoadObject<UStreamableSparseVolumeTexture>(
        nullptr, TEXT("/Game/Shared/AnimatedSparseVolumeTexture/22be812ff7c8/fire.fire"));
    auto* FireCloud = LoadObject<UStreamableSparseVolumeTexture>(
        nullptr, TEXT("/Game/Shared/AnimatedSparseVolumeTexture/15bb13d13f5d/fire.fire"));
    if (!TestNotNull(TEXT("GS02 breath SVT loads"), FireBreath) ||
        !TestNotNull(TEXT("GS02 cloud SVT loads"), FireCloud))
    {
        return false;
    }
    TestEqual(TEXT("GS02 breath SVT retains 134 frames"), FireBreath->GetNumFrames(), 134);
    TestEqual(TEXT("GS02 cloud SVT retains 145 frames"), FireCloud->GetNumFrames(), 145);

    // 7. Verify non-combat shopkeeper SkeletalMesh CPU buffer diet & far rock Nanite fallback diet
    for (const TCHAR* ShopSkPkg : {
             TEXT("/Game/Shared/SkeletalMesh/5d80c6d2dc22/SK_K128_forge_v4"),
             TEXT("/Game/Shared/SkeletalMesh/96c27abf9a9e/SK_K130_potion_v4"),
             TEXT("/Game/Shared/SkeletalMesh/78336428dc6a/SK_K131c_demo_m_v5"),
             TEXT("/Game/Shared/SkeletalMesh/a99a0d4e8a58/SK_K132_coin_v4")})
    {
        USkeletalMesh* ShopSk = LoadObject<USkeletalMesh>(nullptr, *ToBatch152ObjectPath(ShopSkPkg));
        if (!TestNotNull(FString::Printf(TEXT("Shopkeeper SkeletalMesh loads: %s"), ShopSkPkg), ShopSk))
        {
            return false;
        }
        TestFalse(FString::Printf(TEXT("Non-combat shopkeeper CPU vertex buffer stripped: %s"), ShopSkPkg),
                  UDragonSurfaceSampling::HasNativeSurfaceSampling(ShopSk));
    }

    for (const TCHAR* RockSmPkg : {
             TEXT("/Game/Shared/StaticMesh/e5d798b03df9/SM18_CH18_rock_tunnel_generated"),
             TEXT("/Game/Shared/StaticMesh/6c27f3dac9d5/SM17_rock_mc")})
    {
        UStaticMesh* RockSm = LoadObject<UStaticMesh>(nullptr, *ToBatch152ObjectPath(RockSmPkg));
        if (!TestNotNull(FString::Printf(TEXT("Far rock StaticMesh loads: %s"), RockSmPkg), RockSm))
        {
            return false;
        }
        TestFalse(FString::Printf(TEXT("Far rock StaticMesh allow_cpu_access disabled: %s"), RockSmPkg),
                  RockSm->bAllowCPUAccess != 0);
#if WITH_EDITORONLY_DATA
        const FMeshNaniteSettings& NaniteCfg = RockSm->GetNaniteSettings();
        if (NaniteCfg.bEnabled)
        {
            TestEqual(FString::Printf(TEXT("Far rock Nanite FallbackTarget is RelativeError: %s"), RockSmPkg),
                      NaniteCfg.FallbackTarget, ENaniteFallbackTarget::RelativeError);
            TestTrue(FString::Printf(TEXT("Far rock Nanite FallbackRelativeError >= 4.0: %s"), RockSmPkg),
                     NaniteCfg.FallbackRelativeError >= 3.99f);
        }
#endif
    }

    return true;
}
#endif
