#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Fd2Core.h"
#include "Fd2SourceRuntime.h"

/** Binds the selected DOS resource database to the engine-independent rules. */
class FD2GAME_API FFd2DosDatabase
{
public:
    /** Publishes Out only after structural validation succeeds. Source gaps stay in unresolvedRules. */
    static bool Build(const TSharedPtr<FJsonObject>& Json, fd2::Database& Out, FString& Error);
    /** Raw source dispatcher/field memory and all 32 named constructor templates. */
    static bool BuildSourceRuntimeData(const TSharedPtr<FJsonObject>& Json, const fd2::Database& Data,
                                      fd2::SourceRuntimeData& Out, FString& Error);

    /** E398 source prototype; pure projection, including realform32..67 table reads. */
    static bool BuildSourceRosterPrototype(const TSharedPtr<FJsonObject>& Json,const fd2::Database& Data,
                                           std::span<const uint8> Raw26,fd2::Cell Cell,fd2::Unit& Out,FString& Error);

    /** Original glyph identities for a row in items/spells/party; never invents Unicode names. */
    static TArray<int32> NameGlyphs(const TSharedPtr<FJsonObject>& Json, const FString& Collection, int32 Id);
    /** Original FDTXT tokens, including control markers and terminator, for the renderer/VM. */
    static TArray<int32> TextTokens(const TSharedPtr<FJsonObject>& Json, int32 Chunk, int32 Entry);
};
