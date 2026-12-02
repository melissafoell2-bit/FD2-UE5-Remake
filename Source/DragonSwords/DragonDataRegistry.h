#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HAL/ThreadSafeBool.h"

/**
 * Sharded Lazy Registry for Battle Character Forms and Global Spells.
 *
 * Cold boot (OnStart) loads only compact <80 KiB index manifests
 * (global-spells-index.json & battle-character-index.json) plus boss-instances.json.
 * Per-ID curve/VFX shards (Spells/spell-<id>.json, Forms/form-<id>.json) are
 * loaded lazily on first demand (or preloaded asynchronously on chapter entry)
 * and cached thread-safely per session/chapter.
 */
class FDragonDataRegistry
{
public:
    FDragonDataRegistry();
    ~FDragonDataRegistry();
    FDragonDataRegistry(const FDragonDataRegistry&) = delete;
    FDragonDataRegistry& operator=(const FDragonDataRegistry&) = delete;

    bool Initialize(const FString& InDataDir, FString& OutError);
    void EvictCachedShards();
    // Batch 214: Preload chapter forms & spells on background ThreadPool to eliminate GameThread JSON parse spikes.
    void PreloadShardsAsync(const TArray<int32>& Forms, const TArray<int32>& Spells) const;

    bool SpellIsFieldRoute(int32 Spell) const;
    TSharedPtr<FJsonObject> GetSpell(int32 Spell) const;
    TSharedPtr<FJsonObject> GetForm(int32 Form) const;
    TSharedPtr<FJsonObject> GetBossInstances() const { return BossInstances; }

    int32 CachedSpellCount() const;
    int32 CachedFormCount() const;

    static FString DefaultDataDir();
    static TSharedPtr<FJsonObject> LoadSpellFromDisk(int32 Spell, const FString& InDataDir = DefaultDataDir());
    static TSharedPtr<FJsonObject> LoadFormFromDisk(int32 Form, const FString& InDataDir = DefaultDataDir());
    static void GatherNativeReferences(const TSharedPtr<FJsonValue>& Value, TSet<FString>& OutReferences);

private:
    struct FSpellRouteEntry
    {
        FString Shard;
        bool bFieldRoute = false;
    };

    struct FSharedCacheState
    {
        FCriticalSection Mutex;
        bool bAlive = true;
        uint64 Generation = 0;
        TSet<int32> InFlightSpells;
        TSet<int32> InFlightForms;
        TMap<int32, TSharedPtr<FJsonObject>> LoadedSpells;
        TMap<int32, TSharedPtr<FJsonObject>> LoadedForms;
    };

    FString DataDir;
    TMap<int32, FSpellRouteEntry> SpellRoutes;
    TMap<int32, FString> FormShards;
    bool bHasShardIndex = false;
    TSharedPtr<FJsonObject> LegacySpellRegistry;
    TSharedPtr<FJsonObject> LegacyFormRegistry;
    TSharedPtr<FJsonObject> BossInstances;

    mutable TSharedRef<FSharedCacheState, ESPMode::ThreadSafe> CacheState;
};
