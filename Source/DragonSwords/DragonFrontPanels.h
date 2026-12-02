#pragma once
#include "CoreMinimal.h"
class UDragonGameInstance;
class SWidget;
enum class EDragonFrontPanelMode : uint8
{
    NewGame,
    LoadTavern,
    ContinueField
};
namespace DragonFrontPanels
{
    TSharedRef<SWidget> Create(UDragonGameInstance* Game,EDragonFrontPanelMode Mode,TFunction<void()> Close,TFunction<void()> Accepted);
}
