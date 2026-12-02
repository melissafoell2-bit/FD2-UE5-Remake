#include "BattleGameMode.h"
#include "BattleDirector.h"
#include "Engine/World.h"
ABattleGameMode::ABattleGameMode(){DefaultPawnClass=nullptr;}
void ABattleGameMode::StartPlay()
{Super::StartPlay();GetWorld()->SpawnActor<ABattleDirector>();}
