#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "PrologueController.generated.h"

// 鼠标左键 / 回车 / 空格 / 手柄 A = 推进对话；按住左 Ctrl = 快进
UCLASS()
class APrologueController : public APlayerController
{
	GENERATED_BODY()

public:
	APrologueController();

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;

private:
	void OnAdvance();
	void OnFastOn();
	void OnFastOff();
	class AStoryDirector* Director() const;
};
