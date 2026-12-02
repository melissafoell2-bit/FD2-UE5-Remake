#include "Fd2DosGameMode.h"
#include "GameFramework/PlayerController.h"

AFd2DosGameMode::AFd2DosGameMode()
{
    DefaultPawnClass = nullptr;
    HUDClass = nullptr;
    PlayerControllerClass = APlayerController::StaticClass();
}
