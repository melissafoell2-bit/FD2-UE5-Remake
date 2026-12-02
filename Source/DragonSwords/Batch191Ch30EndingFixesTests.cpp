#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "DragonDataRegistry.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch191Ch30EndingFixesTest,
    "DragonSwords.Batch191.Ch30EndingFixes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch191Ch30EndingFixesTest::RunTest(const FString& Parameters)
{
    const FString ProjectDir = FPaths::ProjectDir();
    const FString DataDir = FDragonDataRegistry::DefaultDataDir();

    // =========================================================================
    // 1. 4K REDESIGNED T_TheEnd ASSET CONTRACT (3840x2160, BC7, NO MIPS, NEVERSTREAM)
    // =========================================================================
    {
        UTexture2D* TheEnd = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Shared/Texture2D/35ab655b2567/T_TheEnd.T_TheEnd"));
        if (TestNotNull(TEXT("Load 4K T_TheEnd texture"), TheEnd))
        {
            const int32 W = TheEnd->Source.IsValid() ? TheEnd->Source.GetSizeX() : TheEnd->GetSizeX();
            const int32 H = TheEnd->Source.IsValid() ? TheEnd->Source.GetSizeY() : TheEnd->GetSizeY();
            TestEqual(TEXT("T_TheEnd width == 3840"), W, 3840);
            TestEqual(TEXT("T_TheEnd height == 2160"), H, 2160);
            TestTrue(TEXT("T_TheEnd SRGB"), (bool)TheEnd->SRGB);
            TestTrue(TEXT("T_TheEnd NeverStream"), (bool)TheEnd->NeverStream);
            TestEqual(TEXT("T_TheEnd CompressionSettings == TC_BC7"), TheEnd->CompressionSettings.GetValue(), TC_BC7);
            TestEqual(TEXT("T_TheEnd MipGenSettings == TMGS_NoMipmaps"), TheEnd->MipGenSettings.GetValue(), TMGS_NoMipmaps);
            TestEqual(TEXT("T_TheEnd LODGroup == TEXTUREGROUP_UI"), TheEnd->LODGroup.GetValue(), TEXTUREGROUP_UI);
        }
    }

    // =========================================================================
    // 2. 1-BASED EPILOGUE JOB STRING TABLE CONTRACT (150 + U.job)
    // =========================================================================
    {
        FString Text;
        TSharedPtr<FJsonObject> UiText;
        if (TestTrue(TEXT("Load ui-text.json"),
                FFileHelper::LoadFileToString(Text, *(DataDir / TEXT("ui-text.json")))
                && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), UiText)
                && UiText.IsValid()))
        {
            const auto& Strings = UiText->GetArrayField(TEXT("strings"));
            struct FJobExpect { int32 JobId; const TCHAR* Expected; };
            const FJobExpect Cases[] = {
                {  1, TEXT("\u528d\u58eb") },       // 劍士
                {  2, TEXT("\u6230\u58eb") },       // 戰士
                {  9, TEXT("\u528d\u8056") },       // 劍聖
                { 11, TEXT("\u8056\u9a0e\u58eb") }, // 聖騎士
                { 13, TEXT("\u5927\u6cd5\u5e2b") }, // 大法師
                { 14, TEXT("\u796d\u5e2b") },       // 祭師
                { 17, TEXT("\u82f1\u96c4") },       // 英雄
                { 19, TEXT("\u9f8d\u9a0e\u58eb") }, // 龍騎士
                { 20, TEXT("\u795e\u5c04\u624b") }, // 神射手
                { 21, TEXT("\u53ec\u559a\u5e2b") }, // 召喚師
                { 22, TEXT("\u8056\u8005") },       // 聖者
                { 23, TEXT("\u5fcd\u8005") },       // 忍者
                { 24, TEXT("\u6b66\u8056") },       // 武聖
                { 25, TEXT("\u6a5f\u5175") },       // 機兵
                { 28, TEXT("\uff1f\uff1f\uff1f") }, // ？？？
            };
            for (const FJobExpect& C : Cases)
            {
                const int32 Idx = 150 + C.JobId;
                if (TestTrue(FString::Printf(TEXT("ui-text strings[%d] valid"), Idx), Strings.IsValidIndex(Idx)))
                {
                    TestEqual(FString::Printf(TEXT("150 + job(%d) == %s"), C.JobId, C.Expected),
                        Strings[Idx]->AsString(), FString(C.Expected));
                }
            }
        }
    }

    // =========================================================================
    // 3. SOURCE REGRESSION GUARDS: EPILOGUE 150+job & MARA CONTINENT FIELD 30 IMMEDIATE ending_true
    // =========================================================================
    {
        FString GiSrc, TacSrc;
        if (TestTrue(TEXT("Read DragonGameInstance.cpp"), FFileHelper::LoadFileToString(GiSrc, *(ProjectDir / TEXT("Source/DragonSwords/DragonGameInstance.cpp")))))
        {
            TestTrue(TEXT("BeginEndingSequence uses 150+job"), GiSrc.Contains(TEXT("UI->String(150+U->GetIntegerField(TEXT(\"job\")))")));
            TestFalse(TEXT("BeginEndingSequence removed off-by-one 151+job bug"), GiSrc.Contains(TEXT("UI->String(151+U->GetIntegerField(TEXT(\"job\")))")));
            TestTrue(TEXT("EnterTacticalMap plays ending_true immediately on Field 30 (Map==30 && outcome!=0)"),
                GiSrc.Contains(TEXT("bTrueEndingMaraField")) && GiSrc.Contains(TEXT("Play(TEXT(\"ending_true\"),0.25f)")));
        }
        if (TestTrue(TEXT("Read TacticalPresentation.cpp"), FFileHelper::LoadFileToString(TacSrc, *(ProjectDir / TEXT("Source/DragonSwords/TacticalPresentation.cpp")))))
        {
            TestTrue(TEXT("TacticalPresentation preserves ending_true on MapId==30 when Span==-1"),
                TacSrc.Contains(TEXT("bTrueEndingMaraField=(MapId==30")) && TacSrc.Contains(TEXT("Play(TEXT(\"ending_true\"),0.25f)")));
        }
    }

    // =========================================================================
    // 4. ENDING DATA ROUTE INTEGRITY
    // =========================================================================
    {
        FString Text;
        TSharedPtr<FJsonObject> ED;
        if (TestTrue(TEXT("Load ending-data.json"),
                FFileHelper::LoadFileToString(Text, *(DataDir / TEXT("ending-data.json")))
                && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), ED)
                && ED.IsValid()))
        {
            TestEqual(TEXT("ending30 bgm == ending_true"), ED->GetObjectField(TEXT("ending30"))->GetStringField(TEXT("bgm")), FString(TEXT("ending_true")));
            TestEqual(TEXT("music_span_map[15] == ending_true"), ED->GetObjectField(TEXT("music_span_map"))->GetStringField(TEXT("15")), FString(TEXT("ending_true")));
            TestEqual(TEXT("field30_level == /Game/Story/Maps/L_Field30"), ED->GetStringField(TEXT("field30_level")), FString(TEXT("/Game/Story/Maps/L_Field30")));
        }
    }

    return true;
}
#endif
