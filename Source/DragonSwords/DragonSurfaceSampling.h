#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "DragonSurfaceSampling.generated.h"
class USkeletalMesh;
class UMaterialInstanceConstant;
// Source-model array values exposed to Python are snapshots in UE5.8.
// Mutate native LOD records in place so bulk mesh data is never copied.
UCLASS()
class UDragonSurfaceSampling:public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static bool ConfigureNativeSurfaceSampling(USkeletalMesh* Mesh,const TArray<bool>& OriginalUniformSampling);
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static bool EnableNativeCpuAccess(USkeletalMesh* Mesh);
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static bool HasNativeSurfaceSampling(const USkeletalMesh* Mesh);
    // Batch 214: Lossless MIC static-switch deduplication helpers (Editor-only).
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static int32 StripRedundantStaticSwitches(UMaterialInstanceConstant* MIC);
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static FString GetActiveStaticSwitchSignature(const UMaterialInstanceConstant* MIC);
    UFUNCTION(BlueprintCallable,Category="FD2|Editor")
    static bool CopyStaticSwitchesToSharedParent(UMaterialInstanceConstant* TargetSharedParent,const UMaterialInstanceConstant* SourceMIC);
};
