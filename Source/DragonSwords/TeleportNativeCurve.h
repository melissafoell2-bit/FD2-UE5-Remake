#pragma once
#include "CoreMinimal.h"
#include "Channels/MovieSceneFloatChannel.h"

// Retains CC's native interpolation/tangents in tick units. Material parameter
// tracks use cubic keys even when a source-script comment calls them linear.
struct FDragonTeleportNativeCurve
{
    bool Read(const TSharedPtr<FJsonObject>& Data,FString& Error);
    float AtFrame(double Frame)const;
    FMovieSceneFloatChannel Channel;
    double TickRate=24000.;
};
