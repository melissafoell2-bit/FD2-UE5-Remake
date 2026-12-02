#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TacticalGameMode.generated.h"
UCLASS()
class ATacticalGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ATacticalGameMode();
    virtual void StartPlay() override;
};
