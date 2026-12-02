#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "PrologueGameMode.generated.h"

// 没有可操作的角色：玩家控制器只负责点击推进，镜头由剧本导演摆
UCLASS()
class APrologueGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	APrologueGameMode();
	virtual void StartPlay() override;
};
