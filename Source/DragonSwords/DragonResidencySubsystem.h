#pragma once
#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "DragonResidencySubsystem.generated.h"

struct FStreamableHandle;
enum class EDragonResidencyTier : uint8 { Global, Chapter, Combat, Transient };

// Asset references here belong to one explicit lifetime. No world/actor references
// are retained across travel. The chapter host owns registered streaming levels.
UCLASS()
class UDragonResidencySubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Deinitialize() override;
    bool RequestManifest(FName Scope, const FString& File, EDragonResidencyTier Tier);
    bool Request(FName Scope, const TArray<FSoftObjectPath>& Assets, EDragonResidencyTier Tier, int32 Priority=0);
    bool IsReady(FName Scope) const;
    float Progress(FName Scope) const;
    FString Error(FName Scope) const;
    void Release(FName Scope);
    void ReleaseTier(EDragonResidencyTier Tier);
    UObject* ResolveCached(const FSoftObjectPath& Path) const;
    int32 CachedObjectCount() const;
    FString Diagnostics() const;
private:
    struct FLease
    {
        EDragonResidencyTier Tier=EDragonResidencyTier::Transient;
        TArray<FSoftObjectPath> Paths;
        TSharedPtr<FStreamableHandle> Handle;
        FString Failure;
        double Started=0;
    };
    void PopulateCacheForPaths(const TArray<FSoftObjectPath>& Paths) const;
    void PruneStaleCacheEntries() const;
    TMap<FName,FLease> Leases;
    mutable TMap<FSoftObjectPath,TWeakObjectPtr<UObject>> ResolvedCache;
};

UObject* DragonResolveOrLoadRaw(const UGameInstance* GI, const FString& ObjectPathStr);

template<typename T>
T* DragonResolveOrLoad(const UGameInstance* GI, const FString& ObjectPathStr)
{
    return Cast<T>(DragonResolveOrLoadRaw(GI, ObjectPathStr));
}
