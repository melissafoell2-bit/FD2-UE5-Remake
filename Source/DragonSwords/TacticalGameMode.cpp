#include "TacticalGameMode.h"
#include "StoryDirector.h"
#include "DragonUnitStatusVfx.h"
#include "Kismet/GameplayStatics.h"
ATacticalGameMode::ATacticalGameMode(){DefaultPawnClass=nullptr;}
void ATacticalGameMode::StartPlay()
{
    Super::StartPlay();
    auto* D=GetWorld()->SpawnActorDeferred<AStoryDirector>(AStoryDirector::StaticClass(),FTransform::Identity);
    D->bTactical=true;
    auto* StatusVfx=NewObject<UDragonUnitStatusVfxComponent>(D,TEXT("TacticalUnitStatusVfx"));
    D->AddInstanceComponent(StatusVfx);
    UGameplayStatics::FinishSpawningActor(D,FTransform::Identity);
    if(!StatusVfx->IsRegistered())StatusVfx->RegisterComponent();
}
