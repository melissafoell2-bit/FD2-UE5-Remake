#pragma once
#include "SparseVolumeTexture/ISparseVolumeTextureStreamingManager.h"

// Separate accepted packages can both be called "fire". Match the actual
// streaming instance as well as the name/frame count; a display name alone
// can make the readiness gate inspect a different texture forever.
inline bool DragonSvtMatches(const UE::SVT::FStreamingDebugInfo::FSVT& Info,FName Name,int32 NumFrames,uint32 InstanceKey)
{
    if(Info.AssetName!=Name||Info.NumFrames!=NumFrames)return false;
    for(int32 I=0;I<Info.NumInstances;++I)if(Info.Instances[I].Key==InstanceKey)return true;
    return false;
}
