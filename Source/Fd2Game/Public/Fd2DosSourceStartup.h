#pragma once
#include "CoreMinimal.h"
#include "Fd2SourceStartup.h"
class FJsonObject;
// Immutable DOS driver/OS profile reader. It retains no heap or resource bytes.
class FFd2DosSourceStartup
{
public:
    static bool ReadMusicIrq(const TSharedPtr<FJsonObject>& Profile,fd2::SourceHeapRegion& Out,FString& Error);
    static bool ReadMusicDriver(const TSharedPtr<FJsonObject>& Profile,fd2::SourceHeapRegion& Out,FString& Error);
    static bool ReadMusicSampleOpl(const TSharedPtr<FJsonObject>& Profile,std::vector<uint8>& Out,FString& Error);
    static bool ReadRasterScratch(const TSharedPtr<FJsonObject>& Profile,fd2::SourceHeapRegion& Out,FString& Error);
    static bool Read(const TSharedPtr<FJsonObject>& Profile,fd2::SourceStartupInput& Input,FString& Error);
    static fd2::SourceHeapArenaProvider ArenaProvider(const TSharedPtr<FJsonObject>& Profile);
    static fd2::SourceHeapArenaProvider ArenaProvider(const fd2::ScriptVm& Machine);
};
