#include "DragonDataRegistry.h"
#include "Async/Async.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
bool LoadJsonObjectFile(const FString& FilePath, TSharedPtr<FJsonObject>& OutObject)
{
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *FilePath))
    {
        return false;
    }
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), OutObject) && OutObject.IsValid();
}
}

FDragonDataRegistry::FDragonDataRegistry()
    : CacheState(MakeShared<FSharedCacheState, ESPMode::ThreadSafe>())
{
}

FDragonDataRegistry::~FDragonDataRegistry()
{
    FScopeLock Lock(&CacheState->Mutex);
    CacheState->bAlive = false;
    ++CacheState->Generation;
}

int32 FDragonDataRegistry::CachedSpellCount() const
{
    FScopeLock Lock(&CacheState->Mutex);
    return CacheState->LoadedSpells.Num();
}

int32 FDragonDataRegistry::CachedFormCount() const
{
    FScopeLock Lock(&CacheState->Mutex);
    return CacheState->LoadedForms.Num();
}

FString FDragonDataRegistry::DefaultDataDir()
{
    return FPaths::ProjectContentDir() / TEXT("Remake/Data");
}

bool FDragonDataRegistry::Initialize(const FString& InDataDir, FString& OutError)
{
    {
        FScopeLock Lock(&CacheState->Mutex);
        ++CacheState->Generation;
        CacheState->LoadedSpells.Empty();
        CacheState->LoadedForms.Empty();
        CacheState->InFlightSpells.Empty();
        CacheState->InFlightForms.Empty();
    }
    DataDir = InDataDir;
    SpellRoutes.Empty();
    FormShards.Empty();
    bHasShardIndex = false;
    LegacySpellRegistry.Reset();
    LegacyFormRegistry.Reset();
    BossInstances.Reset();

    TSharedPtr<FJsonObject> RuntimeIndex;
    if (LoadJsonObjectFile(DataDir / TEXT("runtime-shard-index.json"), RuntimeIndex))
    {
        const TSharedPtr<FJsonObject>* SpellsObj = nullptr;
        if (RuntimeIndex->TryGetObjectField(TEXT("spells"), SpellsObj))
        {
            SpellRoutes.Reserve((*SpellsObj)->Values.Num());
            for (const auto& Pair : (*SpellsObj)->Values)
            {
                const auto Meta = Pair.Value->AsObject();
                if (!Meta.IsValid()) continue;
                FSpellRouteEntry Entry;
                Meta->TryGetStringField(TEXT("shard"), Entry.Shard);
                FString Route;
                Meta->TryGetStringField(TEXT("rule_route"), Route);
                Entry.bFieldRoute = (Route == TEXT("field"));
                SpellRoutes.Add(FCString::Atoi(*Pair.Key), MoveTemp(Entry));
            }
        }
        const TSharedPtr<FJsonObject>* FormsObj = nullptr;
        if (RuntimeIndex->TryGetObjectField(TEXT("forms"), FormsObj))
        {
            FormShards.Reserve((*FormsObj)->Values.Num());
            for (const auto& Pair : (*FormsObj)->Values)
            {
                FString ShardRel;
                if (Pair.Value->TryGetString(ShardRel))
                {
                    FormShards.Add(FCString::Atoi(*Pair.Key), MoveTemp(ShardRel));
                }
            }
        }
        bHasShardIndex = true;
        LoadJsonObjectFile(DataDir / TEXT("boss-instances.json"), BossInstances);
        return true;
    }

    TSharedPtr<FJsonObject> SpellIndex;
    const FString SpellIndexPath = DataDir / TEXT("global-spells-index.json");
    if (LoadJsonObjectFile(SpellIndexPath, SpellIndex))
    {
        const TSharedPtr<FJsonObject>* SpellsObj = nullptr;
        if (SpellIndex->TryGetObjectField(TEXT("spells"), SpellsObj))
        {
            for (const auto& Pair : (*SpellsObj)->Values)
            {
                const auto Meta = Pair.Value->AsObject();
                if (!Meta.IsValid()) continue;
                FSpellRouteEntry Entry;
                Meta->TryGetStringField(TEXT("shard"), Entry.Shard);
                FString Route;
                Meta->TryGetStringField(TEXT("rule_route"), Route);
                Entry.bFieldRoute = (Route == TEXT("field"));
                SpellRoutes.Add(FCString::Atoi(*Pair.Key), MoveTemp(Entry));
            }
        }
        bHasShardIndex = true;
    }
    else
    {
        const FString LegacySpellsPath = DataDir / TEXT("global-spells.json");
        if (!LoadJsonObjectFile(LegacySpellsPath, LegacySpellRegistry))
        {
            OutError = FString::Printf(TEXT("Cannot load spell registry index: %s"), *SpellIndexPath);
            return false;
        }
    }

    TSharedPtr<FJsonObject> FormIndex;
    const FString FormIndexPath = DataDir / TEXT("battle-character-index.json");
    if (LoadJsonObjectFile(FormIndexPath, FormIndex))
    {
        const TSharedPtr<FJsonObject>* FormsObj = nullptr;
        if (FormIndex->TryGetObjectField(TEXT("forms"), FormsObj))
        {
            for (const auto& Pair : (*FormsObj)->Values)
            {
                const auto Meta = Pair.Value->AsObject();
                if (!Meta.IsValid()) continue;
                FString ShardRel;
                if (Meta->TryGetStringField(TEXT("shard"), ShardRel))
                {
                    FormShards.Add(FCString::Atoi(*Pair.Key), MoveTemp(ShardRel));
                }
            }
        }
        bHasShardIndex = true;
    }
    else
    {
        const FString LegacyFormsPath = DataDir / TEXT("battle-character-registry.json");
        if (!LoadJsonObjectFile(LegacyFormsPath, LegacyFormRegistry))
        {
            OutError = FString::Printf(TEXT("Cannot load character registry index: %s"), *FormIndexPath);
            return false;
        }
    }

    LoadJsonObjectFile(DataDir / TEXT("boss-instances.json"), BossInstances);
    return true;
}

void FDragonDataRegistry::EvictCachedShards()
{
    FScopeLock Lock(&CacheState->Mutex);
    ++CacheState->Generation;
    CacheState->LoadedSpells.Empty();
    CacheState->LoadedForms.Empty();
    CacheState->InFlightSpells.Empty();
    CacheState->InFlightForms.Empty();
}

void FDragonDataRegistry::PreloadShardsAsync(const TArray<int32>& Forms, const TArray<int32>& Spells) const
{
    if (!bHasShardIndex)
    {
        return;
    }
    TArray<TPair<int32, FString>> FormJobs;
    TArray<TPair<int32, FString>> SpellJobs;
    uint64 Gen = 0;
    TSharedRef<FSharedCacheState, ESPMode::ThreadSafe> State = CacheState;
    {
        FScopeLock Lock(&State->Mutex);
        Gen = State->Generation;
        for (int32 Form : Forms)
        {
            if (Form < 0 || State->LoadedForms.Contains(Form) || State->InFlightForms.Contains(Form)) continue;
            if (const FString* ShardRel = FormShards.Find(Form); ShardRel && !ShardRel->IsEmpty())
            {
                State->InFlightForms.Add(Form);
                FormJobs.Emplace(Form, DataDir / *ShardRel);
            }
        }
        for (int32 Spell : Spells)
        {
            if (Spell < 0 || State->LoadedSpells.Contains(Spell) || State->InFlightSpells.Contains(Spell)) continue;
            if (const FSpellRouteEntry* Entry = SpellRoutes.Find(Spell); Entry && !Entry->Shard.IsEmpty())
            {
                State->InFlightSpells.Add(Spell);
                SpellJobs.Emplace(Spell, DataDir / Entry->Shard);
            }
        }
    }
    if (FormJobs.IsEmpty() && SpellJobs.IsEmpty())
    {
        return;
    }

    Async(EAsyncExecution::ThreadPool, [State, Gen, FormJobs = MoveTemp(FormJobs), SpellJobs = MoveTemp(SpellJobs)]()
    {
        auto IsCancelled = [&State, Gen]() -> bool
        {
            FScopeLock Lock(&State->Mutex);
            return !State->bAlive || State->Generation != Gen;
        };
        for (const auto& Job : FormJobs)
        {
            if (IsCancelled()) return;
            TSharedPtr<FJsonObject> Parsed;
            const bool bOk = LoadJsonObjectFile(Job.Value, Parsed);
            FScopeLock Lock(&State->Mutex);
            if (!State->bAlive || State->Generation != Gen) return;
            State->InFlightForms.Remove(Job.Key);
            if (bOk && Parsed.IsValid() && !State->LoadedForms.Contains(Job.Key))
            {
                State->LoadedForms.Add(Job.Key, MoveTemp(Parsed));
            }
        }
        for (const auto& Job : SpellJobs)
        {
            if (IsCancelled()) return;
            TSharedPtr<FJsonObject> Parsed;
            const bool bOk = LoadJsonObjectFile(Job.Value, Parsed);
            FScopeLock Lock(&State->Mutex);
            if (!State->bAlive || State->Generation != Gen) return;
            State->InFlightSpells.Remove(Job.Key);
            if (bOk && Parsed.IsValid() && !State->LoadedSpells.Contains(Job.Key))
            {
                State->LoadedSpells.Add(Job.Key, MoveTemp(Parsed));
            }
        }
    });
}

bool FDragonDataRegistry::SpellIsFieldRoute(int32 Spell) const
{
    if (Spell < 0)
    {
        return false;
    }
    if (bHasShardIndex)
    {
        const FSpellRouteEntry* Entry = SpellRoutes.Find(Spell);
        return Entry && Entry->bFieldRoute;
    }
    const auto Definition = GetSpell(Spell);
    FString Route;
    return Definition.IsValid() && Definition->TryGetStringField(TEXT("rule_route"), Route) && Route == TEXT("field");
}

TSharedPtr<FJsonObject> FDragonDataRegistry::GetSpell(int32 Spell) const
{
    if (Spell < 0)
    {
        return nullptr;
    }
    {
        FScopeLock Lock(&CacheState->Mutex);
        if (const TSharedPtr<FJsonObject>* Cached = CacheState->LoadedSpells.Find(Spell))
        {
            return *Cached;
        }
    }
    if (bHasShardIndex)
    {
        if (const FSpellRouteEntry* Entry = SpellRoutes.Find(Spell))
        {
            TSharedPtr<FJsonObject> Loaded;
            if (!Entry->Shard.IsEmpty() && LoadJsonObjectFile(DataDir / Entry->Shard, Loaded))
            {
                FScopeLock Lock(&CacheState->Mutex);
                if (const TSharedPtr<FJsonObject>* Existing = CacheState->LoadedSpells.Find(Spell))
                {
                    return *Existing;
                }
                CacheState->LoadedSpells.Add(Spell, Loaded);
                return Loaded;
            }
        }
        return nullptr;
    }
    if (LegacySpellRegistry.IsValid())
    {
        const TSharedPtr<FJsonObject>* SpellsObj = nullptr;
        const TSharedPtr<FJsonObject>* Data = nullptr;
        if (LegacySpellRegistry->TryGetObjectField(TEXT("spells"), SpellsObj) &&
            (*SpellsObj)->TryGetObjectField(FString::FromInt(Spell), Data))
        {
            return *Data;
        }
    }
    return nullptr;
}

TSharedPtr<FJsonObject> FDragonDataRegistry::GetForm(int32 Form) const
{
    if (Form < 0)
    {
        return nullptr;
    }
    {
        FScopeLock Lock(&CacheState->Mutex);
        if (const TSharedPtr<FJsonObject>* Cached = CacheState->LoadedForms.Find(Form))
        {
            return *Cached;
        }
    }
    if (bHasShardIndex)
    {
        if (const FString* ShardRel = FormShards.Find(Form))
        {
            TSharedPtr<FJsonObject> Loaded;
            if (!ShardRel->IsEmpty() && LoadJsonObjectFile(DataDir / *ShardRel, Loaded))
            {
                FScopeLock Lock(&CacheState->Mutex);
                if (const TSharedPtr<FJsonObject>* Existing = CacheState->LoadedForms.Find(Form))
                {
                    return *Existing;
                }
                CacheState->LoadedForms.Add(Form, Loaded);
                return Loaded;
            }
        }
        return nullptr;
    }
    if (LegacyFormRegistry.IsValid())
    {
        const TSharedPtr<FJsonObject>* FormsObj = nullptr;
        const TSharedPtr<FJsonObject>* Data = nullptr;
        if (LegacyFormRegistry->TryGetObjectField(TEXT("forms"), FormsObj) &&
            (*FormsObj)->TryGetObjectField(FString::FromInt(Form), Data))
        {
            return *Data;
        }
    }
    return nullptr;
}

TSharedPtr<FJsonObject> FDragonDataRegistry::LoadSpellFromDisk(int32 Spell, const FString& InDataDir)
{
    FDragonDataRegistry Temp;
    FString Error;
    if (!Temp.Initialize(InDataDir, Error))
    {
        return nullptr;
    }
    return Temp.GetSpell(Spell);
}

TSharedPtr<FJsonObject> FDragonDataRegistry::LoadFormFromDisk(int32 Form, const FString& InDataDir)
{
    FDragonDataRegistry Temp;
    FString Error;
    if (!Temp.Initialize(InDataDir, Error))
    {
        return nullptr;
    }
    return Temp.GetForm(Form);
}

void FDragonDataRegistry::GatherNativeReferences(const TSharedPtr<FJsonValue>& Value, TSet<FString>& OutReferences)
{
    if (!Value.IsValid())
    {
        return;
    }
    if (Value->Type == EJson::String)
    {
        const FString Str = Value->AsString();
        if (Str.StartsWith(TEXT("/Game/")) || Str.StartsWith(TEXT("/Engine/")))
        {
            OutReferences.Add(Str);
        }
    }
    else if (Value->Type == EJson::Object)
    {
        for (const auto& Pair : Value->AsObject()->Values)
        {
            GatherNativeReferences(Pair.Value, OutReferences);
        }
    }
    else if (Value->Type == EJson::Array)
    {
        for (const auto& Child : Value->AsArray())
        {
            GatherNativeReferences(Child, OutReferences);
        }
    }
}
