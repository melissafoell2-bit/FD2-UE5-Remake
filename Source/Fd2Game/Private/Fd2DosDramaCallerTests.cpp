#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalDramaCallerTest,"Fd2.Dos.OriginalDramaCaller",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalDramaCallerTest::RunTest(const FString&)
{
    // Source component review, not natural reachability: each original record
    // starts independently from the exact natural C5T10 52-unit save. The
    // complete10DB2/4C290/2F978/1C8CB CPU returns through its original RET.
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-drama49");
    const FString SavePath=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2");
    FString Text,Error;TSharedPtr<FJsonObject> Save,Oracle;
    if(!FFileHelper::LoadFileToString(Text,*SavePath)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Save)||
       !FFileHelper::LoadFileToString(Text,*(Root/TEXT("source-drama.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Oracle))
    {AddError(TEXT("Missing independent original10DB2 input or frame fixture"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)){AddError(Error);return false;}
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    int32 TotalCopies=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();const int32 Record=Case->GetIntegerField(TEXT("record"));
        fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Live;TArray<uint8> CoreBytes;
        if(!FBase64::Decode(Save->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
           !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
           !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        if(Game.State().chapter.value!=5||Game.State().turn!=10||Game.State().rng!=53427||Game.State().units.size()!=52)
        {AddError(TEXT("Original drama component did not retain the actual T10 input"));return false;}
        auto& Source=Story.Context;Field.Initialize(Assets.Data());Field.SetSourceState(&Source.State());Field.SetSourceContext(&Source);
        Field.SetSourceMemoryReader([&](uint32 A,unsigned W,uint32& V,FString& Why){return Story.ReadSourceMemory(A,W,V,Why);});
        Field.SetIconResourceResolver([&](int32 S){return Story.SourceFieldIconResource(S);});
        Field.SetIconFrameResolver([&](int32 S,int32 D,int32 F){return Story.SourceFieldIconFrame(S,D,F);});
        TArray<FColor> Colors;uint32 Palette=0;
        if(!Story.ReadSourcePalette(Source,Story.Vm,Colors,Palette,Error)){AddError(Error);return false;}
        Live.SetPalette(Colors);Story.DrawSourceDialogueVga(Live);
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        const auto Before=Case->GetObjectField(TEXT("before"));
        const double Start=Before->GetNumberField(TEXT("seconds"));
        Story.SourceClockSeconds=Story.SourceExecutionSeconds=Start;
        Story.TextSkipKeyPending=Story.EndingKeyPending=true;
        Story.PullSourcePresentation();Story.View.Active=true;Story.View.Completed=false;Story.View.Primitive=0x10db2;
        const auto Frames=Case->GetArrayField(TEXT("frames"));const auto FullModes=Case->GetArrayField(TEXT("full_modes"));
        int32 Copies=0,FullDraws=0;bool Compared=true;
        const auto CompareUnits=[&](const FString& UnitFile,const FString& KnownFile,FString& Why){
            TArray<uint8> Bytes,Known;
            if(!FFileHelper::LoadFileToArray(Bytes,*(Root/UnitFile))||!FFileHelper::LoadFileToArray(Known,*(Root/KnownFile))||Bytes.Num()!=4160||Known.Num()!=4160)
            {Why=TEXT("Original drama unit snapshot is incomplete");return false;}
            for(int32 I=0;I<Bytes.Num();++I){uint32 V=0;
                const auto R=Source.ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+I,1,V);
                const bool Present=R==fd2::VmMemoryResult::Handled;
                if(Present!=(Known[I]!=0)||(Present&&V!=Bytes[I]))
                {Why=FString::Printf(TEXT("Drama%d copy%d raw slot%d+0x%x actual %u known%d expected %u known%d"),Record,Copies,I/80,I%80,V,Present,Bytes[I],Known[I]);return false;}}
            return true;};
        const auto CompareState=[&](const TSharedPtr<FJsonObject>& S,FString& Why){
            const uint32 Addresses[]={0x4132,0x3afb,0x3aa9,0x3aad,0x3ab1,0x3ab5,0x3ab9,0x3abd,0x3c07,0x3c0b,0x3c0f,0x3a2c,0x1a83,0x3a08,0x3a04};
            for(const uint32 A:Addresses){const FString Key=FString::Printf(TEXT("0x%x"),A);double Expected=0;if(!S->TryGetNumberField(Key,Expected))continue;
                uint32 Actual=0;if(!Story.ReadSourceMemory(A,A==0x4132||A==0x3a04?1:4,Actual,Why))return false;
                if(Actual!=static_cast<uint32>(Expected))
                {Why=FString::Printf(TEXT("Drama%d copy%d global0x%x actual%u expected%.0f at%.12f"),Record,Copies,A,Actual,Expected,Story.SourceExecutionSeconds);return false;}}
            const bool Keys=S->GetIntegerField(TEXT("0x41c"))!=S->GetIntegerField(TEXT("0x41a"));
            if(Game.State().rng!=uint16(S->GetIntegerField(TEXT("rng")))||Story.EndingKeyPending!=Keys||Story.TextSkipKeyPending!=Keys||
               !FMath::IsNearlyEqual(Story.SourceExecutionSeconds,S->GetNumberField(TEXT("seconds")),1.e-7))
            {Why=FString::Printf(TEXT("Drama%d copy%d clock/RNG/keys differ actual%.12f expected%.12f keys%d/%d expected%d"),Record,Copies,Story.SourceExecutionSeconds,S->GetNumberField(TEXT("seconds")),Story.EndingKeyPending,Story.TextSkipKeyPending,Keys);return false;}
            return true;};
        const auto DrawActor=[&](FFd2IndexedCanvas& Out,int32 Slot,double At,FString& Why){
            const auto& V=Story.Presentation();const auto* A=V.Actors.FindByPredicate([&](const FFd2DosStoryActor& Row){return Row.RuntimeSlot==Slot;});
            if(!A){Why=TEXT("Original FF28 exact raw slot absent");return false;}
            Field.AdvanceSpriteClock(At); // FF39 precedes source visibility bounds
            if(A->Cell.X<V.CameraCell.X-1||A->Cell.X>V.CameraCell.X+13||A->Cell.Y<V.CameraCell.Y-1||A->Cell.Y>V.CameraCell.Y+9)return true;
            uint32 Flags=0,Status=0;const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+Slot*80;
            if(Source.ReadMemory(Base+5,1,Flags)!=fd2::VmMemoryResult::Handled||Source.ReadMemory(Base+0x26,1,Status)!=fd2::VmMemoryResult::Handled)
            {Why=TEXT("Original FF28 flags/status has unknown source bytes");return false;}
            const auto* Sprite=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(Slot,A->Facing,Status?0:A->IconFrame)));
            if(!Sprite){Why=TEXT("Original FF28 icon cache index absent");return false;}
            Out.Blit(*Sprite,4+A->Cell.X*24+FMath::RoundToInt(A->PixelOffset.X)-V.CameraCell.X*24+(Status?Field.ParalyzeOffset():0),
                4+A->Cell.Y*24+FMath::RoundToInt(A->PixelOffset.Y)-V.CameraCell.Y*24-6,(Flags&0x80)!=0);return true;};
        Story.SetSourceCommandDrawHosts({},DrawActor);
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
            [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
                const auto& V=Story.Presentation();const FIntPoint Camera=V.CameraCell*24;
                Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);Field.SetBackgroundAlgorithmMap(4);
                Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);
                if(Part==EFd2FieldEffectDrawPart::ForegroundOnly)return Field.DrawForeground(4,Camera,At,Assets,Out,Rows,&Why);
                if(Part==EFd2FieldEffectDrawPart::Full){if(FullDraws>=FullModes.Num()||Cycle!=(FullModes[FullDraws]->AsNumber()==0))
                    {Why=TEXT("Original10DB2 F3F4(0/1) call order differs");return false;}++FullDraws;if(Cycle)Field.ApplyPaletteCycle(At,Out,true);}
                FFd2SourceFieldCoordinates Coordinates;Coordinates.TileCamera=V.CameraCell;Coordinates.TileCount={13,8};
                if((Part==EFd2FieldEffectDrawPart::Full||Part==EFd2FieldEffectDrawPart::TerrainOnly)&&
                   !Field.DrawBase(4,Camera,At,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&Coordinates))return false;
                if(Part==EFd2FieldEffectDrawPart::Full){uint32 Mode=0;if(!Story.ReadSourceMemory(0x1a83,4,Mode,Why)||!Field.DrawCursor(V.CameraCell,V.CursorCell,Mode,Assets,Out,Why))return false;}
                if(Part!=EFd2FieldEffectDrawPart::TerrainOnly){for(const auto& A:V.Actors)if(!A.Dead&&!DrawActor(Out,A.RuntimeSlot,At,Why))return false;
                    if(!Field.DrawForeground(4,Camera,At,Assets,Out,Rows,&Why))return false;}
                if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(4,Camera,V.CursorCell,Game,Assets,Out,true);return true;
            },[&](const FFd2IndexedCanvas& Out,int32){
                Live=Out;if(!Compared)return;
                if(Copies>=Frames.Num()){Error=TEXT("Original10DB2 emitted an extra VGA copy");Compared=false;return;}
                const auto Expected=Frames[Copies]->AsObject();TArray<uint8> Pixels,Known;
                Compared=CompareState(Expected->GetObjectField(TEXT("state")),Error)&&
                    CompareUnits(Expected->GetStringField(TEXT("unit_file")),Expected->GetStringField(TEXT("known_file")),Error)&&
                    FFileHelper::LoadFileToArray(Pixels,*(Root/Expected->GetStringField(TEXT("vga_file"))))&&
                    FFileHelper::LoadFileToArray(Known,*(Root/Expected->GetStringField(TEXT("vga_known_file"))));
                if(Compared){if(Pixels.Num()!=64000||Known.Num()!=64000){Error=TEXT("Original VGA oracle is incomplete");Compared=false;}
                    else for(int32 I=0;I<64000;++I)if(Live.SourceKnownMask()[I]!=(Known[I]!=0)||(Known[I]&&Live.Pixels()[I]!=Pixels[I]))
                    {Error=FString::Printf(TEXT("Drama%d copy%d VGA(%d,%d) actual%u known%d expected%u known%d"),Record,Copies,I%320,I/320,Live.Pixels()[I],Live.SourceKnownMask()[I],Pixels[I],Known[I]);Compared=false;break;}}
                ++Copies;
            });
        if(!Story.BeginSourceDrama(Record,Error)||!Compared){AddError(Error);return false;}
        FString ContextSave,VmSave,SaveError;
        if(Story.SourceDrama.Active()&&Story.SaveRuntimeState(ContextSave,VmSave,SaveError)){AddError(TEXT("Active original drama allowed a field checkpoint"));return false;}
        for(int32 N=0;Story.SourceDrama.Active()&&N<1000;++N)
        {const double End=Story.SourceDrama.WaitUntil();if(!Story.SourceDrama.Advance(End,Error)||!Compared){AddError(Error);return false;}}
        if(Story.SourceDrama.Active()||Copies!=Frames.Num()||FullDraws!=FullModes.Num()||
           !CompareState(Case->GetObjectField(TEXT("after")),Error)||
           !CompareUnits(Case->GetStringField(TEXT("final_unit_file")),Case->GetStringField(TEXT("final_known_file")),Error))
        {AddError(Error.IsEmpty()?TEXT("Original10DB2 did not complete all source copies and RET"):Error);return false;}
        TotalCopies+=Copies;
    }
    TestEqual(TEXT("three complete original caller VGA sequences"),TotalCopies,84);
    return true;
}
#endif
