#pragma once
#include "CoreMinimal.h"

// Original136CC input, shared by the native Town caller and Story text owner.
// This request creates no chapter-VM call and contains no implicit extra wait.
struct FFd2DosExternalTextRequest
{
    int32 Chunk=0,Entry=-1;
    uint32 Destination=0xa951f;
    int32 Foreground=205,Shadow=76,Background=74,LineAdvance=19;
    bool Timed=true;
    bool FlushKeysBefore=false; // explicit caller4BAC9 before136CC
};
