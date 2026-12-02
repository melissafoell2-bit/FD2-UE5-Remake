#if WITH_DEV_AUTOMATION_TESTS
#include "BattleMotionCurves.h"
#include "DragonDataRegistry.h"
#include "DragonSurfaceSampling.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonAllSpellsCasterTargetAuditTest,
    "DragonSwords.Architecture.AllSpellsCasterTargetAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonAllSpellsCasterTargetAuditTest::RunTest(const FString&)
{
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();
    FDragonDataRegistry Registry;
    FString InitError;
    if (!TestTrue(TEXT("Initialize sharded data registry for full spell audit"), Registry.Initialize(DataDir, InitError)))
    {
        AddError(InitError);
        return false;
    }

    auto LoadJson = [&](const FString& Path, TSharedPtr<FJsonObject>& Out) -> bool
    {
        FString Text;
        return FFileHelper::LoadFileToString(Text, *Path) &&
               FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
    };

    TSharedPtr<FJsonObject> SpellIdx, FormIdx, TacRegistry;
    if (!TestTrue(TEXT("Load global-spells-index.json"), LoadJson(DataDir / TEXT("global-spells-index.json"), SpellIdx)) ||
        !TestTrue(TEXT("Load battle-character-index.json"), LoadJson(DataDir / TEXT("battle-character-index.json"), FormIdx)) ||
        !TestTrue(TEXT("Load tactical-registry.json"), LoadJson(DataDir / TEXT("tactical-registry.json"), TacRegistry)))
    {
        return false;
    }

    auto SocketExists = [](const USkeletalMesh* Mesh, const FName SocketName) -> bool
    {
        if (!Mesh || SocketName.IsNone())
        {
            return false;
        }
        return Mesh->GetRefSkeleton().FindBoneIndex(SocketName) != INDEX_NONE ||
               Mesh->FindSocket(SocketName) != nullptr;
    };

    TMap<int32, TSharedPtr<FJsonObject>> Forms;
    TMap<int32, USkeletalMesh*> FormMeshes;
    int32 MissingBattleCpuAccess = 0;
    for (const auto& Pair : FormIdx->GetObjectField(TEXT("forms"))->Values)
    {
        const int32 FormId = FCString::Atoi(*Pair.Key);
        const auto Shard = Registry.GetForm(FormId);
        if (!TestTrue(FString::Printf(TEXT("Load battle form %d"), FormId), Shard.IsValid()))
        {
            return false;
        }
        const FString MeshPath = Shard->GetStringField(TEXT("mesh"));
        auto* Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
        if (!TestNotNull(FString::Printf(TEXT("Form %d mesh loads (%s)"), FormId, *MeshPath), Mesh))
        {
            return false;
        }
        if (!UDragonSurfaceSampling::HasNativeSurfaceSampling(Mesh))
        {
            ++MissingBattleCpuAccess;
            AddError(FString::Printf(TEXT("Battle Form %d mesh lacks CPU surface sampling: %s"), FormId, *MeshPath));
        }
        Forms.Add(FormId, Shard);
        FormMeshes.Add(FormId, Mesh);
    }
    TestEqual(TEXT("All 125 battle form meshes have native CPU surface sampling"), MissingBattleCpuAccess, 0);

    int32 MissingTacticalCpuAccess = 0;
    const auto TacForms = TacRegistry->GetObjectField(TEXT("forms"));
    for (const auto& Pair : TacForms->Values)
    {
        const auto TForm = Pair.Value->AsObject();
        const FString SkPkg = TForm->GetStringField(TEXT("sk"));
        FString SkName;
        SkPkg.Split(TEXT("/"), nullptr, &SkName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
        const FString SkObjPath = SkPkg + TEXT(".") + SkName;
        auto* Mesh = LoadObject<USkeletalMesh>(nullptr, *SkObjPath);
        if (!TestNotNull(FString::Printf(TEXT("Tactical form %s mesh loads (%s)"), *Pair.Key, *SkObjPath), Mesh))
        {
            return false;
        }
        if (!UDragonSurfaceSampling::HasNativeSurfaceSampling(Mesh))
        {
            ++MissingTacticalCpuAccess;
            AddError(FString::Printf(TEXT("Tactical form %s mesh lacks CPU surface sampling: %s"), *Pair.Key, *SkObjPath));
        }
    }
    TestEqual(TEXT("All tactical form meshes have native CPU surface sampling"), MissingTacticalCpuAccess, 0);

    static const TArray<FString> RequiredStormKeys = {
        TEXT("head"), TEXT("neck"), TEXT("chest"), TEXT("pelvis"),
        TEXT("upperarm_l"), TEXT("upperarm_r"), TEXT("lowerarm_l"), TEXT("lowerarm_r"),
        TEXT("hand_l"), TEXT("hand_r"), TEXT("thigh_l"), TEXT("thigh_r"),
        TEXT("calf_l"), TEXT("calf_r"), TEXT("foot_l"), TEXT("foot_r")
    };

    int32 Failures = 0;
    auto CheckSpellBlock = [&](int32 SpellId, const TSharedPtr<FJsonObject>& Block, const TCHAR* BlockLabel)
    {
        const TSharedPtr<FJsonObject>* CharVfx = nullptr;
        if (Block->TryGetObjectField(TEXT("character_vfx"), CharVfx))
        {
            TArray<int32> ReqForms;
            const TArray<TSharedPtr<FJsonValue>>* ReqArr = nullptr;
            if (Block->TryGetArrayField(TEXT("required_forms"), ReqArr))
            {
                for (const auto& V : *ReqArr) ReqForms.Add(FMath::RoundToInt(V->AsNumber()));
            }
            else if (Block->HasField(TEXT("required_form")))
            {
                ReqForms.Add(Block->GetIntegerField(TEXT("required_form")));
            }
            for (const int32 Fid : ReqForms)
            {
                const auto* FShard = Forms.Find(Fid);
                const TSharedPtr<FJsonObject>* Profiles = nullptr;
                if (!FShard || !(*FShard)->TryGetObjectField(TEXT("cast_profiles"), Profiles) ||
                    !(*Profiles)->HasField(FString::FromInt(SpellId)))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell %d (%s) required form %d lacks cast_profiles[%d]"), SpellId, BlockLabel, Fid, SpellId));
                }
            }
            return;
        }

        FString Route;
        Block->TryGetStringField(TEXT("rule_route"), Route);
        if (Route == TEXT("map_field"))
        {
            return;
        }

        // Collect all caster forms that bind this spell in cast_profiles
        TArray<int32> CasterForms;
        for (const auto& Pair : Forms)
        {
            const TSharedPtr<FJsonObject>* Profiles = nullptr;
            if (Pair.Value->TryGetObjectField(TEXT("cast_profiles"), Profiles) &&
                (*Profiles)->HasField(FString::FromInt(SpellId)))
            {
                CasterForms.Add(Pair.Key);
            }
        }
        if (CasterForms.IsEmpty())
        {
            ++Failures;
            AddError(FString::Printf(TEXT("Spell %d (%s) has zero caster forms in cast_profiles"), SpellId, BlockLabel));
        }

        // Check caster outlets, holy outlets, and role == "caster" actor attachments
        const TSharedPtr<FJsonObject>* CasterOutlets = nullptr;
        const bool bHasCasterOutlets = Block->TryGetObjectField(TEXT("caster_outlets"), CasterOutlets);
        const TSharedPtr<FJsonObject>* Holy = nullptr;
        const bool bHasHoly = Block->TryGetObjectField(TEXT("holy"), Holy);
        const TSharedPtr<FJsonObject>* Storm = nullptr;
        const bool bHasStorm = Block->TryGetObjectField(TEXT("storm"), Storm);
        const TArray<TSharedPtr<FJsonValue>>* Actors = nullptr;
        Block->TryGetArrayField(TEXT("actors"), Actors);

        for (const int32 CasterId : CasterForms)
        {
            const auto& CasterArt = Forms[CasterId];
            const auto* CasterMesh = FormMeshes[CasterId];
            const FString CasterMeshPath = CasterMesh->GetPathName();

            if (bHasCasterOutlets)
            {
                const TSharedPtr<FJsonObject>* Outlet = nullptr;
                if ((*CasterOutlets)->TryGetObjectField(CasterMeshPath, Outlet))
                {
                    const FString Space = (*Outlet)->GetStringField(TEXT("space"));
                    const FName Bone(*(*Outlet)->GetStringField(TEXT("bone")));
                    if ((Space != TEXT("bone") && Space != TEXT("character")) || !SocketExists(CasterMesh, Bone))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Spell %d (%s) caster %d invalid caster_outlets bone/space (%s)"), SpellId, BlockLabel, CasterId, *Bone.ToString()));
                    }
                }
                else if (!CasterArt->HasField(TEXT("cast_outlet")) && !SocketExists(CasterMesh, TEXT("hand_r")))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell %d (%s) caster %d (%s) has no caster_outlet, cast_outlet curve, or hand_r"), SpellId, BlockLabel, CasterId, *CasterMeshPath));
                }
            }

            if (bHasHoly)
            {
                const TSharedPtr<FJsonObject>* Outlet = nullptr;
                if ((*Holy)->GetObjectField(TEXT("outlets"))->TryGetObjectField(CasterMeshPath, Outlet))
                {
                    const FName Bone(*(*Outlet)->GetStringField(TEXT("bone")));
                    if (!SocketExists(CasterMesh, Bone))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Spell %d (%s) caster %d invalid holy outlet bone (%s)"), SpellId, BlockLabel, CasterId, *Bone.ToString()));
                    }
                }
                else if (!SocketExists(CasterMesh, TEXT("hand_r")) && !CasterArt->HasField(TEXT("cast_outlet")))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell %d (%s) caster %d (%s) lacks holy outlet"), SpellId, BlockLabel, CasterId, *CasterMeshPath));
                }
            }

            if (Actors)
            {
                for (const auto& Val : *Actors)
                {
                    const auto ActorDef = Val->AsObject();
                    const TSharedPtr<FJsonObject>* Att = nullptr;
                    if (!ActorDef->TryGetObjectField(TEXT("attachment"), Att) || (*Att)->GetStringField(TEXT("role")) != TEXT("caster"))
                    {
                        continue;
                    }
                    const FString SrcSock = (*Att)->GetStringField(TEXT("socket"));
                    FString Resolved = SrcSock;
                    const TSharedPtr<FJsonObject>* Socks = nullptr;
                    if (CasterArt->TryGetObjectField(TEXT("vfx_sockets"), Socks))
                    {
                        (*Socks)->TryGetStringField(SrcSock, Resolved);
                    }
                    if (Resolved == TEXT("@cast_outlet"))
                    {
                        if (!CasterArt->HasField(TEXT("cast_outlet")))
                        {
                            ++Failures;
                            AddError(FString::Printf(TEXT("Spell %d (%s) caster %d maps %s -> @cast_outlet without cast_outlet curve"), SpellId, BlockLabel, CasterId, *SrcSock));
                        }
                    }
                    else if (!Resolved.IsEmpty() && !SocketExists(CasterMesh, FName(*Resolved)))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Spell %d (%s) caster %d missing socket %s"), SpellId, BlockLabel, CasterId, *Resolved));
                    }
                }
            }
        }

        // Check ALL 125 target battle forms!
        bool bCasterOnly = false;
        Block->TryGetBoolField(TEXT("caster_only"), bCasterOnly);
        if (bCasterOnly)
        {
            return;
        }
        bool bSupport = false;
        Block->TryGetBoolField(TEXT("support"), bSupport);
        const TArray<TSharedPtr<FJsonValue>>* ImpactReactions = nullptr;
        Block->TryGetArrayField(TEXT("impact_reactions"), ImpactReactions);

        for (const auto& TargetPair : Forms)
        {
            const int32 TargetId = TargetPair.Key;
            const auto& TargetArt = TargetPair.Value;
            const auto* TargetMesh = FormMeshes[TargetId];
            const FString TargetMeshPath = TargetMesh->GetPathName();

            if (bHasStorm)
            {
                const TSharedPtr<FJsonObject>* Rig = nullptr;
                if (!(*Storm)->GetObjectField(TEXT("rigs"))->TryGetObjectField(TargetMeshPath, Rig))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell %d (%s) target %d (%s) missing storm.rigs entry"), SpellId, BlockLabel, TargetId, *TargetMeshPath));
                }
                else
                {
                    for (const FString& Key : RequiredStormKeys)
                    {
                        FString BoneName;
                        if (!(*Rig)->TryGetStringField(Key, BoneName) || !SocketExists(TargetMesh, FName(*BoneName)))
                        {
                            ++Failures;
                            AddError(FString::Printf(TEXT("Spell %d (%s) target %d storm bone %s -> '%s' invalid"), SpellId, BlockLabel, TargetId, *Key, *BoneName));
                        }
                    }
                }
            }

            if (bHasHoly)
            {
                FString BoneName;
                if (!(*Holy)->GetObjectField(TEXT("target_bones"))->TryGetStringField(TargetMeshPath, BoneName) ||
                    !SocketExists(TargetMesh, FName(*BoneName)))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell %d (%s) target %d (%s) missing/invalid holy.target_bones ('%s')"), SpellId, BlockLabel, TargetId, *TargetMeshPath, *BoneName));
                }
            }

            if (Actors)
            {
                for (const auto& Val : *Actors)
                {
                    const auto ActorDef = Val->AsObject();
                    const TSharedPtr<FJsonObject>* Att = nullptr;
                    if (!ActorDef->TryGetObjectField(TEXT("attachment"), Att) || (*Att)->GetStringField(TEXT("role")) != TEXT("target"))
                    {
                        continue;
                    }
                    const FString SrcSock = (*Att)->GetStringField(TEXT("socket"));
                    FString Resolved = SrcSock;
                    const TSharedPtr<FJsonObject>* Socks = nullptr;
                    if (TargetArt->TryGetObjectField(TEXT("target_vfx_sockets"), Socks))
                    {
                        (*Socks)->TryGetStringField(SrcSock, Resolved);
                    }
                    else if (TargetArt->TryGetObjectField(TEXT("vfx_sockets"), Socks))
                    {
                        FString Candidate;
                        if ((*Socks)->TryGetStringField(SrcSock, Candidate) && Candidate != TEXT("@cast_outlet"))
                        {
                            Resolved = Candidate;
                        }
                    }
                    if (Resolved == TEXT("@cast_outlet") || (!Resolved.IsEmpty() && !SocketExists(TargetMesh, FName(*Resolved))))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Spell %d (%s) target %d (%s) missing target socket %s -> '%s'"), SpellId, BlockLabel, TargetId, *TargetMeshPath, *SrcSock, *Resolved));
                    }
                }
            }

            if (!bSupport && ImpactReactions)
            {
                for (const auto& RVal : *ImpactReactions)
                {
                    const FString Name = RVal->AsString();
                    const FString ClipKey = Name == TEXT("knockdown") ? TEXT("defeat") : Name;
                    if (!TargetArt->GetObjectField(TEXT("clips"))->HasField(ClipKey))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Spell %d (%s) target %d missing reaction clip '%s'"), SpellId, BlockLabel, TargetId, *ClipKey));
                    }
                }
            }

            if (SpellId == 27)
            {
                const TSharedPtr<FJsonObject>* HurtObj = nullptr;
                if (!TargetArt->GetObjectField(TEXT("clips"))->TryGetObjectField(TEXT("hurt"), HurtObj) ||
                    !LoadObject<UAnimSequence>(nullptr, *(*HurtObj)->GetStringField(TEXT("asset"))))
                {
                    ++Failures;
                    AddError(FString::Printf(TEXT("Spell 27 target %d missing loadable hurt clip"), TargetId));
                }
            }
        }
    };

    for (const auto& Pair : SpellIdx->GetObjectField(TEXT("spells"))->Values)
    {
        const int32 SpellId = FCString::Atoi(*Pair.Key);
        const auto Shard = Registry.GetSpell(SpellId);
        if (!TestTrue(FString::Printf(TEXT("Load spell %d"), SpellId), Shard.IsValid()))
        {
            return false;
        }
        CheckSpellBlock(SpellId, Shard, TEXT("main"));
        const TSharedPtr<FJsonObject>* MissVar = nullptr;
        if (Shard->TryGetObjectField(TEXT("miss_variant"), MissVar) && MissVar && (*MissVar).IsValid())
        {
            CheckSpellBlock(SpellId, *MissVar, TEXT("miss_variant"));
        }
    }

    // Verify BattleDirector.cpp uses !SingleActorCast() (not !bCasterOnlyCast) for CastRootCurve FitForwardWithin,
    // and verify all non-single-actor two-side formations across all 30 chapters satisfy FitForwardWithin!
    FString BattleDirSource;
    if (!TestTrue(TEXT("Load BattleDirector.cpp source"), FFileHelper::LoadFileToString(BattleDirSource, *(FPaths::ProjectDir() / TEXT("Source/DragonSwords/BattleDirector.cpp")))))
    {
        return false;
    }
    TestFalse(
        TEXT("BattleDirector.cpp must not gate CastRootCurve FitForwardWithin on !bCasterOnlyCast (breaks bSelfCast support spells)"),
        BattleDirSource.Contains(TEXT("!bCasterOnlyCast&&!FDragonBattleMotion::FitForwardWithin")));

    TSharedPtr<FJsonObject> BattleEnvs;
    if (!TestTrue(TEXT("Load battle-environments.json"), LoadJson(DataDir / TEXT("battle-environments.json"), BattleEnvs)))
    {
        return false;
    }
    double MaxInset = 0.0;
    for (const auto& Pair : Forms)
    {
        double Inset = 0.0;
        Pair.Value->TryGetNumberField(TEXT("home_inset_cm"), Inset);
        MaxInset = FMath::Max(MaxInset, Inset);
    }
    for (const auto& ChPair : BattleEnvs->GetObjectField(TEXT("chapters"))->Values)
    {
        const auto& FormArr = ChPair.Value->AsObject()->GetArrayField(TEXT("formation"));
        const auto ReadVec = [](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key) -> FVector
        {
            const auto& V = Obj->GetArrayField(Key);
            return FVector(V[0]->AsNumber(), V[1]->AsNumber(), V[2]->AsNumber());
        };
        const FVector L0 = ReadVec(FormArr[0]->AsObject(), TEXT("location"));
        const FVector L1 = ReadVec(FormArr[1]->AsObject(), TEXT("location"));
        const FVector R0 = ReadVec(FormArr[0]->AsObject(), TEXT("rotation"));
        const FVector R1 = ReadVec(FormArr[1]->AsObject(), TEXT("rotation"));
        const FVector Dir01 = (L1 - L0).GetSafeNormal2D();
        for (const auto& FormPair : Forms)
        {
            const TSharedPtr<FJsonObject>* Profiles = nullptr;
            if (!FormPair.Value->TryGetObjectField(TEXT("cast_profiles"), Profiles))
            {
                continue;
            }
            double InsetA = 0.0;
            FormPair.Value->TryGetNumberField(TEXT("home_inset_cm"), InsetA);
            for (const auto& CpPair : (*Profiles)->Values)
            {
                const auto Cp = CpPair.Value->AsObject();
                const TArray<TSharedPtr<FJsonValue>>* RootKeys = nullptr;
                if (!Cp->TryGetArrayField(TEXT("root_cm"), RootKeys) || RootKeys->IsEmpty())
                {
                    continue;
                }
                double MinGap = 0.0;
                Cp->TryGetNumberField(TEXT("minimum_gap_cm"), MinGap);
                for (int32 SideIdx = 0; SideIdx < 2; ++SideIdx)
                {
                    TArray<FVector4> Curve;
                    for (const auto& V : *RootKeys)
                    {
                        const auto& K = V->AsArray();
                        Curve.Emplace(K[0]->AsNumber(), K[1]->AsNumber(), K[2]->AsNumber(), K[3]->AsNumber());
                    }
                    const FVector HomeA = (SideIdx == 0 ? L0 : L1) + (SideIdx == 0 ? Dir01 : -Dir01) * InsetA;
                    const FVector HomeB = (SideIdx == 0 ? L1 : L0) - (SideIdx == 0 ? Dir01 : -Dir01) * MaxInset;
                    const FRotator FacingA = SideIdx == 0 ? FRotator(R0.X, R0.Y, R0.Z) : FRotator(R1.X, R1.Y, R1.Z);
                    const double Gap = FVector::DotProduct(HomeB - HomeA, FacingA.Quaternion().RotateVector(FVector::RightVector));
                    if (!FDragonBattleMotion::FitForwardWithin(Curve, Gap, MinGap))
                    {
                        ++Failures;
                        AddError(FString::Printf(TEXT("Ch %s side %d Form %d spell %s failed FitForwardWithin (Gap=%.1f < MinGap=%.1f)"),
                            *ChPair.Key, SideIdx, FormPair.Key, *CpPair.Key, Gap, MinGap));
                    }
                }
            }
        }
    }

    TestEqual(TEXT("Zero caster/target socket, rig, outlet, spacing, or reaction failures across all 35 spells x 125 forms"), Failures, 0);
    return Failures == 0 && MissingBattleCpuAccess == 0 && MissingTacticalCpuAccess == 0;
}
#endif
