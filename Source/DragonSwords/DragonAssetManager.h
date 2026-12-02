#pragma once
#include "CoreMinimal.h"
#include "Engine/AssetManager.h"
#include "DragonAssetManager.generated.h"

UCLASS()
class UDragonAssetManager : public UAssetManager
{
    GENERATED_BODY()
#if WITH_EDITOR
public:
    virtual void ModifyCook(TConstArrayView<const ITargetPlatform*> TargetPlatforms,TArray<FName>& PackagesToCook,TArray<FName>& PackagesToNeverCook)override;
#endif
};
