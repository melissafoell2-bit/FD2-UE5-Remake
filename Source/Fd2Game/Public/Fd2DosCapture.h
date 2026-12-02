#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class SWidget;
class UGameViewportClient;

struct FFd2DosCaptureResult
{
    bool Succeeded = false;
    FString Backend;
    FString Error;
    TSharedRef<FJsonObject> Evidence = MakeShared<FJsonObject>();

    TSharedRef<FJsonObject> ToJson() const;
};

// Both paths use Slate's real RHI renderer. The offscreen path repaints the
// existing live widget and is explicitly not a presented-window backbuffer.
class FD2GAME_API FFd2DosCapture
{
public:
    static bool Capture(UGameViewportClient& Client, const TSharedRef<SWidget>& LiveGameWidget,
                        const FString& Path, FFd2DosCaptureResult& Result);
};
