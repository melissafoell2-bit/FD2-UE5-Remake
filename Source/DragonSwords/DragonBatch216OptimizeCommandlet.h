#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "DragonBatch216OptimizeCommandlet.generated.h"

UCLASS()
class UDragonBatch216OptimizeCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    UDragonBatch216OptimizeCommandlet();
    virtual int32 Main(const FString& Params) override;
};
