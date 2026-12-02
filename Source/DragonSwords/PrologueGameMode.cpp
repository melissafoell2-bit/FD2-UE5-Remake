#include "PrologueGameMode.h"
#include "PrologueController.h"
#include "StoryDirector.h"
#include "EngineUtils.h"

APrologueGameMode::APrologueGameMode()
{
	PlayerControllerClass = APrologueController::StaticClass();
	DefaultPawnClass = nullptr;
}

void APrologueGameMode::StartPlay()
{
	Super::StartPlay();
	if (!TActorIterator<AStoryDirector>(GetWorld()))
	{
		GetWorld()->SpawnActor<AStoryDirector>();
	}
}
