#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalDramaPaletteDeliveryTest,"Fd2.Dos.OriginalDramaPaletteDelivery",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalDramaPaletteDeliveryTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    FString Text,Error;TSharedPtr<FJsonObject> Input;TArray<uint8> CoreBytes;
    FFd2IndexedCanvas Display;int32 Writes=0;
    // GI binds once before Initialize/Reset and later restore. No source
    // copy or BIOS/palette-cycle callback is used to deliver a DAC write.
    Story.SetSourcePaletteWriteObserver([&](const TArray<FColor>& Colors){Display.SetPalette(Colors);++Writes;});
    const auto Ok=[&](const fd2::CommandResult& Result){if(!Result.ok)AddError(UTF8_TO_TCHAR(Result.message.c_str()));return Result.ok;};
    const FString Path=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2");
    if(!FFileHelper::LoadFileToString(Text,*Path)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Input)||
       !Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Input->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Input->GetStringField(TEXT("source_context")),Input->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error.IsEmpty()?TEXT("Original source palette input unavailable"):Error);return false;}
    TArray<FColor> Original;
    if(!Story.SourceBasePalette(Original,Error)||Original.Num()!=256){AddError(Error);return false;}
    bool Nonblack=false;for(const auto& C:Original)Nonblack|=(C.R||C.G||C.B);
    if(!TestTrue(TEXT("actual original FDOTHER palette is not a black fixture"),Nonblack))return false;
    const auto Copies=Story.SourceFieldCopies;const auto Rng=Game.State().rng;
    if(!Story.SourceDramaLeaf(0xf488,{0,255,64},12.,Error)){AddError(Error);return false;}
    bool Black=true;for(const auto& C:Display.PaletteColors())Black&=!(C.R||C.G||C.B);
    if(!TestEqual(TEXT("first actual DAC write delivered"),Writes,1)||!TestTrue(TEXT("F488 subtract64 is black"),Black))return false;
    if(!Story.SourceDramaLeaf(0xf488,{0,255,0},13.,Error)){AddError(Error);return false;}
    if(!TestEqual(TEXT("terminal subtract0 is an actual DAC write"),Writes,2)||
       !TestTrue(TEXT("subtract0 restores original768-byte source palette"),Display.PaletteColors()==Original))return false;
    const auto Invoke=[&](uint32 Pc,uint8 Level)
    {
        fd2::ScriptVm Args;
        const auto Mapped=Args.MapMemory(0x60000000,{0,0,0,0,0,0,0,0,255,0,0,0,Level,0,0,0});
        if(!Ok(Mapped))return false;Args.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Result=Story.Call(Args,{Pc,0,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed){AddError(TEXT("Original synchronous palette caller did not return"));return false;}
        return true;
    };
    if(!Invoke(0xf53a,64))return false;
    bool White=true;for(const auto& C:Display.PaletteColors())White&=(C.R==252&&C.G==252&&C.B==252);
    if(!TestTrue(TEXT("F53A full white reaches actual DAC observer"),White)||!Invoke(0xf53a,0))return false;
    if(!TestTrue(TEXT("B26 synchronous F53A0 restores original DAC before drama81"),Display.PaletteColors()==Original)||
       !TestEqual(TEXT("each original write delivered once"),Writes,4))return false;
    if(!Invoke(0xf488,64)||!Invoke(0xf488,0)||
       !TestTrue(TEXT("ordinary synchronous F488 also restores its zero endpoint"),Display.PaletteColors()==Original))return false;
    Story.DrawSourcePalette(Assets,Display);
    if(!TestTrue(TEXT("retained render preserves final DAC"),Display.PaletteColors()==Original)||
       !TestEqual(TEXT("DAC delivery is not an additional F5F8 copy"),Story.SourceFieldCopies,Copies)||
       !TestEqual(TEXT("DAC delivery does not consume random values"),Game.State().rng,Rng))return false;
    return true;
}
#endif
