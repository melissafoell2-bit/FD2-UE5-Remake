#if WITH_DEV_AUTOMATION_TESTS
#include "BattleActionClock.h"
#include "DragonDataRegistry.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonShardedRegistryIntegrityTest,
    "DragonSwords.Architecture.ShardedRegistryIntegrity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonShardedRegistryIntegrityTest::RunTest(const FString&)
{
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();
    FDragonDataRegistry Registry;
    FString InitError;

    const double StartSeconds = FPlatformTime::Seconds();
    if (!TestTrue(TEXT("Initialize sharded data registry"), Registry.Initialize(DataDir, InitError)))
    {
        AddError(InitError);
        return false;
    }
    const double BootMs = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
    TestEqual(TEXT("Zero spell shards loaded at cold boot"), Registry.CachedSpellCount(), 0);
    TestEqual(TEXT("Zero form shards loaded at cold boot"), Registry.CachedFormCount(), 0);
    TestTrue(TEXT("Cold-boot index load stays under 50ms"), BootMs < 50.0);
    TestFalse(TEXT("Negative spell id short-circuits without shard load"), Registry.SpellIsFieldRoute(-1));
    TestEqual(TEXT("Still zero spell shards after negative check"), Registry.CachedSpellCount(), 0);

    auto LoadIndex = [&](const TCHAR* Name, TSharedPtr<FJsonObject>& Out) -> bool
    {
        FString Text;
        return FFileHelper::LoadFileToString(Text, *(DataDir / Name)) &&
               FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
    };

    TSharedPtr<FJsonObject> SpellIdx, FormIdx;
    if (!TestTrue(TEXT("Read global-spells-index.json"), LoadIndex(TEXT("global-spells-index.json"), SpellIdx)))
    {
        return false;
    }
    if (!TestTrue(TEXT("Read battle-character-index.json"), LoadIndex(TEXT("battle-character-index.json"), FormIdx)))
    {
        return false;
    }

    const auto SpellsMap = SpellIdx->GetObjectField(TEXT("spells"));
    TestEqual(TEXT("All 35 active spells indexed"), SpellsMap->Values.Num(), 35);
    for (const auto& Pair : SpellsMap->Values)
    {
        const int32 SpellId = FCString::Atoi(*Pair.Key);
        const auto Meta = Pair.Value->AsObject();
        const auto Shard = Registry.GetSpell(SpellId);
        if (!TestTrue(FString::Printf(TEXT("Lazy load spell shard %d"), SpellId), Shard.IsValid()))
        {
            return false;
        }
        FString ShardRoute;
        Shard->TryGetStringField(TEXT("rule_route"), ShardRoute);
        TestEqual(FString::Printf(TEXT("Spell %d rule_route matches index"), SpellId), Meta->GetStringField(TEXT("rule_route")), ShardRoute);
        TestEqual(FString::Printf(TEXT("Spell %d field-route query matches"), SpellId), Registry.SpellIsFieldRoute(SpellId), ShardRoute == TEXT("field"));

        TSet<FString> ActualRefs, IndexedRefs;
        FDragonDataRegistry::GatherNativeReferences(MakeShared<FJsonValueObject>(Shard), ActualRefs);
        for (const auto& V : Meta->GetArrayField(TEXT("native_references")))
        {
            IndexedRefs.Add(V->AsString());
            const FString Pkg = FPackageName::ObjectPathToPackageName(V->AsString());
            if (!TestTrue(FString::Printf(TEXT("Spell %d native package exists: %s"), SpellId, *Pkg), FPackageName::DoesPackageExist(Pkg)))
            {
                return false;
            }
        }
        if (!TestEqual(FString::Printf(TEXT("Spell %d native_references count matches shard"), SpellId), ActualRefs.Num(), IndexedRefs.Num()) ||
            !TestTrue(FString::Printf(TEXT("Spell %d native_references set equals shard"), SpellId), ActualRefs.Difference(IndexedRefs).IsEmpty()))
        {
            return false;
        }
    }

    const auto FormsMap = FormIdx->GetObjectField(TEXT("forms"));
    TestEqual(TEXT("All 125 battle forms indexed"), FormsMap->Values.Num(), 125);
    for (const auto& Pair : FormsMap->Values)
    {
        const int32 FormId = FCString::Atoi(*Pair.Key);
        const auto Meta = Pair.Value->AsObject();
        const auto Shard = Registry.GetForm(FormId);
        if (!TestTrue(FString::Printf(TEXT("Lazy load form shard %d"), FormId), Shard.IsValid()))
        {
            return false;
        }

        TSet<FString> ActualRefs, IndexedRefs;
        FDragonDataRegistry::GatherNativeReferences(MakeShared<FJsonValueObject>(Shard), ActualRefs);
        for (const auto& V : Meta->GetArrayField(TEXT("native_references")))
        {
            IndexedRefs.Add(V->AsString());
            const FString Pkg = FPackageName::ObjectPathToPackageName(V->AsString());
            if (!TestTrue(FString::Printf(TEXT("Form %d native package exists: %s"), FormId, *Pkg), FPackageName::DoesPackageExist(Pkg)))
            {
                return false;
            }
        }
        if (!TestEqual(FString::Printf(TEXT("Form %d native_references count matches shard"), FormId), ActualRefs.Num(), IndexedRefs.Num()) ||
            !TestTrue(FString::Printf(TEXT("Form %d native_references set equals shard"), FormId), ActualRefs.Difference(IndexedRefs).IsEmpty()))
        {
            return false;
        }
    }

    // Verify FDragonBattleActionClock::Build against DOS db.json markers across all attack-capable forms
    FString DosDbText;
    TSharedPtr<FJsonObject> DosDb;
    if (!TestTrue(TEXT("Read Content/Dos/db.json for full-125 action clock check"),
        FFileHelper::LoadFileToString(DosDbText, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(DosDbText), DosDb) && DosDb.IsValid()))
    {
        return false;
    }
    const double BiosTick = 65536.0 / 1193182.0;
    TMap<int32, TPair<double, TArray<double>>> DosAnims;
    for (const auto& AnimVal : DosDb->GetArrayField(TEXT("animations")))
    {
        const auto AnimObj = AnimVal->AsObject();
        const int32 AnimId = AnimObj->GetIntegerField(TEXT("id"));
        double Ticks = 0.0;
        TArray<double> Markers;
        for (const auto& FrVal : AnimObj->GetArrayField(TEXT("frames")))
        {
            const auto FrObj = FrVal->AsObject();
            double RawHit = 0.0;
            bool bIsHit = false;
            const bool bHit = (FrObj->TryGetNumberField(TEXT("hit_flag_raw"), RawHit) ? (FMath::RoundToInt(RawHit) != 0) :
                              (FrObj->TryGetBoolField(TEXT("is_hit"), bIsHit) && bIsHit));
            if (bHit)
            {
                Markers.Add(Ticks * BiosTick);
            }
            double Lat = 0.0;
            FrObj->TryGetNumberField(TEXT("latency"), Lat);
            Ticks += Lat;
        }
        DosAnims.Add(AnimId, TPair<double, TArray<double>>(Ticks * BiosTick, MoveTemp(Markers)));
    }

    int32 VerifiedClockForms = 0;
    int32 ReactionOnlyForms = 0;
    int32 PromotionOnlyForms = 0;
    for (const auto& Pair : FormsMap->Values)
    {
        const int32 FormId = FCString::Atoi(*Pair.Key);
        const auto Shard = Registry.GetForm(FormId);
        bool bReactionOnly = false;
        Shard->TryGetBoolField(TEXT("reaction_only"), bReactionOnly);
        if (bReactionOnly)
        {
            ++ReactionOnlyForms;
            continue;
        }
        const auto* DosEntry = DosAnims.Find(FormId * 3 + 1);
        if (!DosEntry || DosEntry->Value.IsEmpty())
        {
            TestEqual(TEXT("Only promotion-table-only form 48 lacks FIGHT.LIB slot"), FormId, 48);
            ++PromotionOnlyForms;
            continue;
        }
        TArray<TSharedPtr<FJsonObject>> Profiles;
        const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
        if (Shard->TryGetArrayField(TEXT("attack_variants"), Variants) && Variants->Num() > 0)
        {
            for (const auto& V : *Variants)
            {
                const auto VObj = V->AsObject();
                const TSharedPtr<FJsonObject>* ProfObj = nullptr;
                Profiles.Add(VObj->TryGetObjectField(TEXT("profile"), ProfObj) ? *ProfObj : VObj);
            }
        }
        else
        {
            Profiles.Add(Shard);
        }
        for (int32 PIdx = 0; PIdx < Profiles.Num(); ++PIdx)
        {
            const auto& Prof = Profiles[PIdx];
            const TSharedPtr<FJsonObject>* ClipsObj = nullptr;
            if (!Prof->TryGetObjectField(TEXT("clips"), ClipsObj))
            {
                Shard->TryGetObjectField(TEXT("clips"), ClipsObj);
            }
            double Rate = 1.0;
            Prof->TryGetNumberField(TEXT("attack_rate"), Rate);
            double AttackSec = 0.0;
            if (ClipsObj && (*ClipsObj)->HasField(TEXT("attack")))
            {
                AttackSec = (*ClipsObj)->GetObjectField(TEXT("attack"))->GetNumberField(TEXT("duration")) / FMath::Max(0.01, Rate);
            }
            Prof->TryGetNumberField(TEXT("attack_duration_seconds"), AttackSec);
            double RecHold = 0.0;
            Prof->TryGetNumberField(TEXT("recovery_hold_seconds"), RecHold);
            FString RetClip = TEXT("retreat");
            Prof->TryGetStringField(TEXT("return_clip"), RetClip);
            double RetDur = 0.0;
            const TSharedPtr<FJsonObject>* RetClipObj = nullptr;
            if (ClipsObj && (*ClipsObj)->TryGetObjectField(RetClip, RetClipObj))
            {
                RetDur = (*RetClipObj)->GetNumberField(TEXT("duration"));
            }
            Prof->TryGetNumberField(TEXT("return_duration_seconds"), RetDur);
            double VfxTail = 0.0;
            const TSharedPtr<FJsonObject>* VfxObj = nullptr;
            if (Prof->TryGetObjectField(TEXT("vfx"), VfxObj) || Shard->TryGetObjectField(TEXT("vfx"), VfxObj))
            {
                (*VfxObj)->TryGetNumberField(TEXT("retreat_tail_seconds"), VfxTail);
            }
            bool bStationary = false;
            Prof->TryGetBoolField(TEXT("stationary"), bStationary);
            const double ApproachSec = bStationary ? 0.0 : 0.6;
            const double RecoverySec = RecHold + RetDur + VfxTail;
            TArray<double> Contacts;
            for (const auto& CVal : Prof->GetArrayField(TEXT("hit_seconds")))
            {
                Contacts.Add(CVal->AsNumber());
            }
            TArray<int32> ContactIndices;
            const TArray<TSharedPtr<FJsonValue>>* IdxArr = nullptr;
            if (Prof->TryGetArrayField(TEXT("source_marker_contact_indices"), IdxArr))
            {
                for (const auto& IVal : *IdxArr)
                {
                    ContactIndices.Add(FMath::RoundToInt(IVal->AsNumber()));
                }
            }
            FDragonBattleActionClock Clock;
            FString ClockError;
            if (!TestTrue(FString::Printf(TEXT("Form %d (profile %d) FDragonBattleActionClock::Build: %s"), FormId, PIdx, *ClockError),
                Clock.Build(DosEntry->Key, DosEntry->Value, ApproachSec, AttackSec, RecoverySec, Contacts, ClockError, ContactIndices)))
            {
                AddError(FString::Printf(TEXT("Form %d profile %d ActionClock failed: %s"), FormId, PIdx, *ClockError));
                return false;
            }
        }
        ++VerifiedClockForms;
    }
    TestEqual(TEXT("Three Canaan reaction-only forms (133, 134, 135)"), ReactionOnlyForms, 3);
    TestEqual(TEXT("One promotion-table-only form (48)"), PromotionOnlyForms, 1);
    TestEqual(TEXT("All 121 DOS-marker-backed forms pass ActionClock::Build"), VerifiedClockForms, 121);
    TestEqual(TEXT("All 125 indexed forms accounted for in ActionClock audit"), VerifiedClockForms + ReactionOnlyForms + PromotionOnlyForms, 125);

    // Verify vfx.dependencies residency completeness (/Game/ and /Engine/) across all 125 forms
    int32 MissingVfxDeps = 0;
    TFunction<void(const TSharedPtr<FJsonValue>&, TSet<FString>&)> CollectAssetRefs =
        [&](const TSharedPtr<FJsonValue>& Val, TSet<FString>& OutRefs)
    {
        if (!Val.IsValid()) return;
        if (Val->Type == EJson::String)
        {
            const FString S = Val->AsString();
            if ((S.StartsWith(TEXT("/Game/")) || S.StartsWith(TEXT("/Engine/"))) && S.Contains(TEXT(".")))
            {
                OutRefs.Add(S);
            }
        }
        else if (Val->Type == EJson::Array)
        {
            for (const auto& Elem : Val->AsArray()) CollectAssetRefs(Elem, OutRefs);
        }
        else if (Val->Type == EJson::Object)
        {
            for (const auto& Pair : Val->AsObject()->Values)
            {
                if (Pair.Key == TEXT("dependencies")) continue;
                CollectAssetRefs(Pair.Value, OutRefs);
            }
        }
    };
    for (const auto& Kvp : FormsMap->Values)
    {
        const int32 FormId = FCString::Atoi(*Kvp.Key);
        const auto FormObj = Registry.GetForm(FormId);
        if (!FormObj.IsValid()) continue;
        const TSharedPtr<FJsonObject>* VfxObj = nullptr;
        if (FormObj->TryGetObjectField(TEXT("vfx"), VfxObj) && VfxObj && (*VfxObj).IsValid())
        {
            TSet<FString> DeclaredDeps;
            const TArray<TSharedPtr<FJsonValue>>* DepsArr = nullptr;
            if ((*VfxObj)->TryGetArrayField(TEXT("dependencies"), DepsArr))
            {
                for (const auto& DVal : *DepsArr) DeclaredDeps.Add(DVal->AsString());
            }
            TSet<FString> ReferencedAssets;
            CollectAssetRefs(MakeShared<FJsonValueObject>(*VfxObj), ReferencedAssets);
            for (const FString& Ref : ReferencedAssets)
            {
                if (!DeclaredDeps.Contains(Ref))
                {
                    ++MissingVfxDeps;
                    AddError(FString::Printf(TEXT("Form %d vfx.dependencies missing %s"), FormId, *Ref));
                }
            }
        }
    }
    TestEqual(TEXT("Zero missing /Game/ or /Engine/ refs in vfx.dependencies across all 125 forms"), MissingVfxDeps, 0);

    // Verify Spell 25 (Rewind) map caster_variants cover all required_forms (11, 43, 61)
    {
        const auto Sp25Obj = Registry.GetSpell(25);
        if (TestTrue(TEXT("Load Spell 25 shard"), Sp25Obj.IsValid()))
        {
            FString TacText;
            TSharedPtr<FJsonObject> TacJson;
            if (TestTrue(TEXT("Read tactical-registry.json"),
                FFileHelper::LoadFileToString(TacText, *(DataDir / TEXT("tactical-registry.json")))) &&
                FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TacText), TacJson) && TacJson.IsValid())
            {
                const auto TacForms = TacJson->GetObjectField(TEXT("forms"));
                const auto MapObj = Sp25Obj->GetObjectField(TEXT("map"));
                TSet<FString> MapDeps;
                for (const auto& D : MapObj->GetArrayField(TEXT("dependencies"))) MapDeps.Add(D->AsString());
                TMap<FString, TSharedPtr<FJsonObject>> VariantsBySk;
                const TArray<TSharedPtr<FJsonValue>>* VarArr = nullptr;
                if (MapObj->TryGetArrayField(TEXT("caster_variants"), VarArr))
                {
                    for (const auto& V : *VarArr)
                    {
                        const auto VObj = V->AsObject();
                        if (VObj.IsValid()) VariantsBySk.Add(VObj->GetStringField(TEXT("skeletal_mesh")), VObj);
                    }
                }
                auto VerifyFormSk = [&](const FString& ContextLabel, const FString& SkRaw)
                {
                    FString SkObjPath = SkRaw;
                    if (!SkObjPath.Contains(TEXT(".")))
                    {
                        FString SkName;
                        SkObjPath.Split(TEXT("/"), nullptr, &SkName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
                        SkObjPath = SkObjPath + TEXT(".") + SkName;
                    }
                    const auto* FoundVar = VariantsBySk.Find(SkObjPath);
                    if (TestTrue(FString::Printf(TEXT("Spell 25 caster_variants covers %s (%s)"), *ContextLabel, *SkObjPath), FoundVar != nullptr))
                    {
                        const FString AnimObj = (*FoundVar)->GetStringField(TEXT("caster_animation"));
                        TestTrue(FString::Printf(TEXT("Spell 25 map dependencies preloads %s"), *AnimObj), MapDeps.Contains(AnimObj));
                        for (const auto& MatVal : (*FoundVar)->GetArrayField(TEXT("materials")))
                        {
                            TestTrue(FString::Printf(TEXT("Spell 25 map dependencies preloads %s"), *MatVal->AsString()), MapDeps.Contains(MatVal->AsString()));
                        }
                        if (USkeletalMesh* SkMesh = LoadObject<USkeletalMesh>(nullptr, *SkObjPath))
                        {
                            UAnimSequence* CastAnim = LoadObject<UAnimSequence>(nullptr, *AnimObj);
                            TestTrue(FString::Printf(TEXT("Spell 25 ACT06 loads & skeleton matches %s"), *ContextLabel),
                                CastAnim != nullptr && CastAnim->GetSkeleton() == SkMesh->GetSkeleton() && CastAnim->GetPlayLength() > 1.0f);
                            const auto& MatArr = (*FoundVar)->GetArrayField(TEXT("materials"));
                            TestEqual(FString::Printf(TEXT("Spell 25 material slot count matches %s"), *ContextLabel),
                                MatArr.Num(), SkMesh->GetMaterials().Num());
                        }
                    }
                };
                for (const auto& RFVal : Sp25Obj->GetArrayField(TEXT("required_forms")))
                {
                    const FString FidStr = FString::FromInt(FMath::RoundToInt(RFVal->AsNumber()));
                    const auto TForm = TacForms->GetObjectField(FidStr);
                    VerifyFormSk(FString::Printf(TEXT("global form %s"), *FidStr), TForm->GetStringField(TEXT("sk")));
                    const TSharedPtr<FJsonObject>* MapsObj = nullptr;
                    if (TacJson->TryGetObjectField(TEXT("maps"), MapsObj) && MapsObj && MapsObj->IsValid())
                    {
                        for (const auto& MapPair : (*MapsObj)->Values)
                        {
                            const TSharedPtr<FJsonObject>* MapEntry = nullptr;
                            const TSharedPtr<FJsonObject>* MapForms = nullptr;
                            const TSharedPtr<FJsonObject>* MapFormEntry = nullptr;
                            if (MapPair.Value->TryGetObject(MapEntry) && (*MapEntry)->TryGetObjectField(TEXT("forms"), MapForms) &&
                                (*MapForms)->TryGetObjectField(FidStr, MapFormEntry))
                            {
                                VerifyFormSk(FString::Printf(TEXT("map[%s] form %s"), *MapPair.Key, *FidStr), (*MapFormEntry)->GetStringField(TEXT("sk")));
                            }
                        }
                    }
                }
            }
        }
    }

    Registry.EvictCachedShards();
    TestEqual(TEXT("Evict clears cached spells"), Registry.CachedSpellCount(), 0);
    TestEqual(TEXT("Evict clears cached forms"), Registry.CachedFormCount(), 0);
    AddInfo(FString::Printf(TEXT("Sharded registry cold-boot index load: %.3f ms; verified %d spells and %d forms"),
        BootMs, SpellsMap->Values.Num(), FormsMap->Values.Num()));
    return true;
}
#endif
