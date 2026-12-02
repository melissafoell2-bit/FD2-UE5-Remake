#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Misc/SecureHash.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosStory.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"

namespace
{
FString LateHash(const TArray<uint8>& Bytes)
{uint8 Hash[20];FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash);return BytesToHex(Hash,20).ToLower();}
bool LateJson(const TSharedRef<FJsonObject>& Json,const FString& Path)
{FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));return FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalLateFieldReviewTest,"Fd2.Dos.OriginalLateFieldReview",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalLateFieldReviewTest::RunTest(const FString&)
{
    const FString Output=FPaths::ProjectDir()/TEXT("work/field-review24/results");
    IFileManager::Get().MakeDirectory(*Output,true);
    FFd2DosAssets Assets;fd2::Database Data;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    // This retained component begins directly at B0 and declares later
    // party/gate facts below. It has no Title allocator or palette history;
    // retain its explicit legacy field domain, as in OriginalEndingFlow.
    const auto FixtureData=MakeShared<FJsonObject>(*Assets.Data());
    FixtureData->RemoveField(TEXT("source_startup"));
    TArray<TSharedPtr<FJsonValue>> Cases;
    for(const int32 Scenario:{22,24})
    {
        fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Presented;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
           !Story.Initialize(FixtureData,Game,Error) || !Story.BeginIntro(1,Error))
        {AddError(Error.IsEmpty()?TEXT("Cannot run originalB0 before late field fixture"):Error);return false;}
        double Time=0.;
        for(int32 I=0;I<30000 && Story.Presentation().Active;++I)
        {
            Time+=.0625;Story.Advance(.0625,Time);
            if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        }
        if(!TestTrue(TEXT("OriginalB0 returns before explicit late-state fixture"),Story.Presentation().Completed))return false;
        auto* Context=Story.SourceRuntime();if(!Context){AddError(TEXT("Lost source context"));return false;}
        // Explicit late-state inputs, not recruitment or chapter progression.
        // E9ED constructs only missing named records needed by the actual
        // FDTXT23/8..17 and25/1..2 consumers. A22's identities22/19 and B24's
        //125/runtime16 come from the source map roster, not named fallbacks.
        for(const uint8 Identity:{3,6,8,16,18,21,24,27})
        {
            bool Found=false;for(const auto& P:Game.State().party)Found|=P.sourceIdentityByte8==Identity;if(Found)continue;
            fd2::ScriptVm Arguments;const auto M=Arguments.MapMemory(0x60000000,{0,0,0,0,Identity,0,0,0});
            if(!M.ok){AddError(UTF8_TO_TCHAR(M.message.c_str()));return false;}
            Arguments.SetRegister(fd2::VmRegister::Esp,0x60000000);
            const auto Result=Context->Call(Arguments,{0xe9ed,0,0});
            if(Result.disposition!=fd2::VmCallDisposition::Completed){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        }
        Field.Initialize(Assets.Data());Field.SetSourceContext(Context);Field.SetSourceState(&Context->State());
        Field.SetIconResourceResolver([&](int32 Slot){return Story.SourceFieldIconResource(Slot);});
        if(const auto* P=Assets.Palette(TEXT("master")))Presented.SetPalette(*P);
        Presented.Clear(0x53);
        TArray<TSharedPtr<FJsonValue>> Draws,Copies;TSet<uint32> RippleSites,ShakeSites;
        int32 RippleFrames=0,ClearBytes=-1;bool CallbackValid=true,InsideRipple=false;uint32 ActiveSite=0;
        const auto Read=[&](uint32 Address,uint32& Value)
        {
            const auto R=Context->ReadGlobal(Address,4,Value);
            if(!R.ok)
            {
                Error=FString::Printf(TEXT("Late field read0x%X width4: %s"),Address,UTF8_TO_TCHAR(R.message.c_str()));
                auto Failure=MakeShared<FJsonObject>();Failure->SetNumberField(TEXT("address"),Address);
                Failure->SetNumberField(TEXT("scenario_map"),Scenario);Failure->SetStringField(TEXT("error"),Error);
                LateJson(Failure,Output/TEXT("setup-error.json"));return false;
            }
            return true;
        };
        const int32 SourceOverrideDefault=Assets.Data()->GetObjectField(TEXT("field_compositor"))->GetObjectField(TEXT("highlight"))->GetIntegerField(TEXT("phase_override_default"));
        if(!TestEqual(TEXT("Pinned Object2 file76AA7 keeps optional highlight override disabled"),SourceOverrideDefault,-1))return false;
        const auto ConfigureField=[&]()
        {
            const auto& V=Story.Presentation();uint32 Algorithm=0,BoundPhase=0;
            if(!Read(0x3c03,Algorithm))return false;
            // Match ConfigureFieldSource: this optional context override is
            // absent in the normal program domain. Pinned Object2 at76AA7 is
            // FFFFFFFF; the source-derived default is -1, not a new Bind0.
            const int32 Phase=Context->ReadGlobal(0x1a93,4,BoundPhase).ok?static_cast<int32>(BoundPhase):SourceOverrideDefault;
            Field.SetSourceContext(Context);Field.SetSourceState(&Context->State());
            Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);Field.SetBackgroundAlgorithmMap(Algorithm);
            Field.SetBackgroundScrollSpeed(V.BackgroundScrollSpeed);Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(Phase);
            return true;
        };
        const auto DrawActors=[&](FFd2IndexedCanvas& Dest,FIntPoint Camera,double Seconds,FString& Why)
        {
            // Match the actual GI field callback: runtime-slot painter order,
            // source raw flags/paralysis and entry animation over the icon.
            TArray<const FFd2DosStoryActor*> Actors;
            for(const auto& A:Story.Presentation().Actors)if(!A.Dead)Actors.Add(&A);
            Actors.Sort([](const FFd2DosStoryActor& A,const FFd2DosStoryActor& B){return A.RuntimeSlot<B.RuntimeSlot;});
            if(!Actors.IsEmpty())Field.AdvanceSpriteClock(Seconds);
            for(const auto* A:Actors)
            {
                if(A->IconResource<0){Why=TEXT("Actual late actor has no source icon cache identity");return false;}
                const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+A->RuntimeSlot*80;
                uint32 Flags=0,Paralyzed=0;
                if(Context->ReadMemory(Base+5,1,Flags)!=fd2::VmMemoryResult::Handled ||
                   Context->ReadMemory(Base+0x26,1,Paralyzed)!=fd2::VmMemoryResult::Handled)
                {Why=TEXT("Actual late actor flags/paralysis are unbound");return false;}
                const int32 X=4+A->Cell.X*24+FMath::RoundToInt(A->PixelOffset.X)-Camera.X;
                const int32 Y=4+A->Cell.Y*24+FMath::RoundToInt(A->PixelOffset.Y)-Camera.Y;
                if(A->EntryEffectFrame<0 || A->EntryEffectFrame>=6)
                    if(const auto* Image=Assets.Image(FString::Printf(TEXT("icons/%04d"),A->IconResource*12+A->Facing*3+(Paralyzed?0:A->IconFrame))))
                        Dest.Blit(*Image,X+(Paralyzed?Field.ParalyzeOffset():0),Y-6,(Flags&0x80)!=0);
                if(A->EntryEffectFrame>=0)
                    if(const auto* Image=Assets.Image(FString::Printf(TEXT("ui/009/%03d"),A->EntryEffectFrame)))
                        Dest.Blit(*Image,X+(24-Image->Width)/2,Y);
            }
            return true;
        };
        const auto DrawField=[&](FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool CyclePalette,FString& Why)
        {
            const auto& V=Story.Presentation();uint32 X=0,Y=0,CX=0,CY=0,Algorithm=0;
            if(!Read(0x3aa9,X)||!Read(0x3aad,Y)||!Read(0x3ab1,CX)||!Read(0x3ab5,CY)||!Read(0x3c03,Algorithm)){Why=Error;return false;}
            if(V.CameraCell!=FIntPoint(X,Y) || V.CursorCell!=FIntPoint(CX,CY))
            {Why=TEXT("Field callback received stale source camera/cursor");CallbackValid=false;return false;}
            if(!ConfigureField()){Why=Error;return false;}
            const FIntPoint Camera=V.CameraCell*24;
            const uint32 Primitive=Story.Vm.State().pendingCall.address,Site=Story.Vm.State().pendingCall.callSite;
            auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("callsite"),Site);Row->SetNumberField(TEXT("primitive"),Primitive);
            Row->SetNumberField(TEXT("part"),static_cast<int32>(Part));Row->SetNumberField(TEXT("rows"),Rows);Row->SetBoolField(TEXT("cycle_palette"),CyclePalette);
            Row->SetNumberField(TEXT("source_seconds"),Seconds);Row->SetNumberField(TEXT("source_map"),Algorithm);
            Row->SetNumberField(TEXT("field_map"),V.CurrentMap);Row->SetNumberField(TEXT("cell_resource"),Context->State().cellResourceMap.value);
            Row->SetNumberField(TEXT("shape_resource"),Context->State().shapeResourceMap.value);Row->SetNumberField(TEXT("background_resource"),V.BackgroundResourceMap);
            Row->SetNumberField(TEXT("camera_x"),X);Row->SetNumberField(TEXT("camera_y"),Y);
            if(Primitive==0x1efe2)
            {
                InsideRipple=true;ActiveSite=Site;RippleSites.Add(Site);
                if(!TestTrue(TEXT("OriginalA22 three ripple call sites"),Site==0x220c0 || Site==0x2210c || Site==0x22158))CallbackValid=false;
                if(!TestTrue(TEXT("A22 uses live algorithm23 over retained map22 resources"),Algorithm==23 && V.CurrentMap==22 && Context->State().cellResourceMap.value==22 && Context->State().shapeResourceMap.value==22 && V.BackgroundResourceMap==22))CallbackValid=false;
                if(!TestEqual(TEXT("Original formation camera reaches ripple"),V.CameraCell,FIntPoint(14,14)))CallbackValid=false;
                const auto* Actor=Game.FindUnit(fd2::RuntimeSlot(1));
                if(!Actor || Actor->cell!=fd2::Cell{20,17}){Why=TEXT("A22 actor1 did not reach original formation cell20,17");return false;}
                Row->SetNumberField(TEXT("actor_x"),Actor->cell.x);Row->SetNumberField(TEXT("actor_y"),Actor->cell.y);
            }
            if(Primitive==0x22295 && Part==EFd2FieldEffectDrawPart::TerrainOnly)
            {
                ShakeSites.Add(Site);
                if(Scenario==24 && Site==0x3113d)
                {
                    fd2::VmMemoryRegion S;if(!FFd2DosSourceRaster::CaptureFieldBacking(Story.Vm,S,Why))return false;
                    ClearBytes=0;for(size_t I=0;I<S.bytes.size();++I)if(S.initialized[I] && S.bytes[I]==0)++ClearBytes;
                    if(!TestEqual(TEXT("B24 original35058 initializes and clears complete456x336 allocation"),ClearBytes,153216))CallbackValid=false;
                    if(!TestEqual(TEXT("OriginalB24 camera before shake"),V.CameraCell,FIntPoint(5,0)))CallbackValid=false;
                }
            }
            if(Part==EFd2FieldEffectDrawPart::Full && CyclePalette)Field.ApplyPaletteCycle(Seconds,Dest,true);
            if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)
                Field.DrawBase(V.CurrentMap,Camera,Seconds,Assets,Dest,FIntPoint::ZeroValue,Rows);
            if(Part==EFd2FieldEffectDrawPart::Full)
            {
                uint32 Mode=0;if(!Read(0x1a83,Mode)){Why=Error;return false;}
                if(Mode==1 || Mode==2)if(const auto* Image=Assets.Image(FString::Printf(TEXT("ui/001/%03d"),Mode-1)))
                    Dest.Blit(*Image,4+V.CursorCell.X*24-Camera.X,4+V.CursorCell.Y*24-Camera.Y);
            }
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
            {
                if(!DrawActors(Dest,Camera,Seconds,Why))return false;
                if(Part!=EFd2FieldEffectDrawPart::UnitsOnly)Field.DrawForeground(V.CurrentMap,Camera,Seconds,Assets,Dest,Rows);
            }
            if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(V.CurrentMap,Camera,V.CursorCell,Game,Assets,Dest,true);
            Row->SetStringField(TEXT("indices_sha1"),LateHash(Dest.Pixels()));Draws.Add(MakeShared<FJsonValueObject>(Row));return CallbackValid;
        };
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Dest){Dest=Presented;},DrawField,
            [&](const FFd2IndexedCanvas& Frame,int32 Index)
            {
                const auto& V=Story.Presentation();const uint32 Primitive=Story.Vm.State().pendingCall.address,Site=Story.Vm.State().pendingCall.callSite;
                auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("callsite"),Site);Row->SetNumberField(TEXT("primitive"),Primitive);
                Row->SetNumberField(TEXT("copy_index"),Index);Row->SetStringField(TEXT("indices_sha1"),LateHash(Frame.Pixels()));
                const FString Name=FString::Printf(TEXT("map%d-copy%03d-%x-%d.idx"),Scenario,Copies.Num(),Site,Index);
                Row->SetStringField(TEXT("path"),Name);FFileHelper::SaveArrayToFile(Frame.Pixels(),*(Output/Name));
                TArray<uint8> Palette;for(const auto& C:Frame.PaletteColors()){Palette.Add(C.R);Palette.Add(C.G);Palette.Add(C.B);}
                Row->SetStringField(TEXT("palette_path"),Name+TEXT(".rgb"));Row->SetStringField(TEXT("palette_sha1"),LateHash(Palette));
                FFileHelper::SaveArrayToFile(Palette,*(Output/(Name+TEXT(".rgb"))));
                int32 Known=0;const auto& Mask=Frame.SourceKnownMask();
                for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)if(Mask.IsValidIndex(Y*320+X)&&Mask[Y*320+X])++Known;
                Row->SetNumberField(TEXT("known_viewport_pixels"),Known);
                if(!TestEqual(TEXT("Every source copy is covered by real writes or known retained backing"),Known,312*192))CallbackValid=false;
                if(Primitive==0x1efe2){++RippleFrames;if(!TestTrue(TEXT("ripple source copy belongs to its synchronous caller"),InsideRipple && Site==ActiveSite && V.CameraCell==FIntPoint(14,14)))CallbackValid=false;if(Index==10)InsideRipple=false;}
                Copies.Add(MakeShared<FJsonValueObject>(Row));Presented=Frame;FFd2DosField::ClipViewport(Presented);
            });
        // Actual GI DrawStory layer order between timed actions. Full F3F4
        // callbacks above separately own their cursor/HUD/palette consumers.
        const auto DrawCurrent=[&]()
        {
            const auto& V=Story.Presentation();
            const FIntPoint Offset(FMath::RoundToInt(V.CameraPixelOffset.X),FMath::RoundToInt(V.CameraPixelOffset.Y));
            const FIntPoint Camera=V.CameraCell*24+Offset;
            if(!ConfigureField())return false;
            if(!Story.ImportSourceFieldViewport(Presented,Story.SourceFieldRasterHeight(),Error))return false;
            Field.DrawBase(V.CurrentMap,Camera,Time,Assets,Presented,Offset,Story.SourceFieldRasterHeight());
            Story.DrawSourceUnderlay(Assets,Presented);
            if(!DrawActors(Presented,Camera,Time,Error))return false;
            Field.DrawForeground(V.CurrentMap,Camera,Time,Assets,Presented,Story.SourceFieldRasterHeight());
            if(!Story.ExportSourceFieldViewport(Presented,Story.SourceFieldRasterHeight(),Error) ||
               !Story.ImportSourceFieldViewport(Presented,Story.SourceFieldRasterHeight(),Error,true))return false;
            Story.DrawSourceOverlay(Assets,Presented);FFd2DosField::ClipViewport(Presented);
            Story.DrawSourceDialogue(Assets,Presented);Story.DrawSourcePalette(Assets,Presented);return true;
        };
        const auto SaveFixture=[&](const FString& Filename)
        {
            FString Source,Machine;if(!Story.SaveRuntimeState(Source,Machine,Error) || !Story.ValidateRuntimeState(Game,Source,Machine,Error))return false;
            auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("format"),TEXT("fd2-dos-unreal-checkpoint"));D->SetNumberField(TEXT("version"),1);
            const auto CoreBytes=Game.Serialize();D->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(CoreBytes.data()),CoreBytes.size()));
            D->SetNumberField(TEXT("chapter"),Game.State().chapter.value);D->SetBoolField(TEXT("campaign_bound"),true);
            D->SetStringField(TEXT("source_context"),Source);D->SetStringField(TEXT("source_vm"),Machine);
            D->SetNumberField(TEXT("camera_x"),Story.Presentation().CameraCell.X*24);D->SetNumberField(TEXT("camera_y"),Story.Presentation().CameraCell.Y*24);
            D->SetNumberField(TEXT("cursor_x"),Story.Presentation().CursorCell.X);D->SetNumberField(TEXT("cursor_y"),Story.Presentation().CursorCell.Y);
            D->SetStringField(TEXT("surface"),TEXT("field"));D->SetStringField(TEXT("fixture_scope"),TEXT("Explicit late-state original constructors and gate inputs; not natural campaign progression"));
            return LateJson(D,Output/Filename);
        };
        if(Scenario==22)
        {
            Story.SetGlobal(0x3c03,22);if(!Story.ReloadField(Error)){AddError(Error);return false;}
            Story.Actions.Reset();Story.ActionStarted=false; // input declares post-loader displayed fade
            // Original B22 calls E296(1) at30F68 before control returns. This
            // explicit post-intro fixture must construct that source group,
            // including runtime18, before declaring its defeated state.
            if(!Story.ActivateGroup(1,Error)){AddError(Error);return false;}
            if(!TestTrue(TEXT("A22 fixture includes actual B22 group1 runtime18"),Game.FindUnit(fd2::RuntimeSlot(18))!=nullptr))return false;
            for(const auto& U:Game.State().units)if(U.camp!=fd2::Camp::Friend)
                if(Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+U.slot.value*80+5,1,1)!=fd2::VmMemoryResult::Handled)
                {AddError(TEXT("Cannot set explicit late enemy defeat facts"));return false;}
            for(const int32 Slot:{0,1,16,17}){const auto* U=Game.FindUnit(fd2::RuntimeSlot(Slot));if(!U || U->dead){AddError(TEXT("A22 gate fixture lacks its four required living source slots"));return false;}}
            // A legal idle checkpoint, so MCP can load it and invoke the real
            // gate through a normal player action; it is never written to a slot.
            Story.PullSourcePresentation();if(!DrawCurrent() || !SaveFixture(TEXT("a22-before-gate.fd2"))){AddError(Error);return false;}
            if(!Story.BeginGate(0,Error,false)){AddError(Error);return false;}
        }
        else if(!Story.BeginIntro(25,Error)){AddError(Error);return false;}
        int32 Ticks=0;
        for(;Ticks<60000 && Story.Presentation().Active;++Ticks)
        {
            Time+=1./60.;Story.Advance(1./60.,Time);
            if(Story.Presentation().Faulted)break;
            if(!DrawCurrent()){CallbackValid=false;break;}
            if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            // The selected source family is complete before A22 enters the
            // later map23 outro/deployment path. Never fabricate its return.
            if(Scenario==22 && RippleSites.Num()==3 && RippleFrames==33)break;
        }
        auto Result=MakeShared<FJsonObject>();Result->SetNumberField(TEXT("scenario_map"),Scenario);Result->SetNumberField(TEXT("ticks"),Ticks);
        Result->SetStringField(TEXT("scope"),TEXT("Actual Story/Field/Assets and original handlers; explicit late party and enemy defeat setup; not natural campaign play"));
        Result->SetArrayField(TEXT("draws"),Draws);Result->SetArrayField(TEXT("copies"),Copies);Result->SetNumberField(TEXT("clear_initialized_zero_bytes"),ClearBytes);
        Result->SetNumberField(TEXT("ripple_source_sites"),RippleSites.Num());Result->SetNumberField(TEXT("ripple_copies"),RippleFrames);
        Result->SetNumberField(TEXT("shake_source_sites"),ShakeSites.Num());Result->SetNumberField(TEXT("source_pc"),Story.Vm.State().pc);
        Result->SetBoolField(TEXT("source_faulted"),Story.Presentation().Faulted);Result->SetStringField(TEXT("error"),Story.Presentation().Faulted?Story.Presentation().Error:Error);
        Cases.Add(MakeShared<FJsonValueObject>(Result));LateJson(Result,Output/FString::Printf(TEXT("map%d-result.json"),Scenario));
        if(Story.Presentation().Faulted || !CallbackValid){AddError(Story.Presentation().Faulted?Story.Presentation().Error:Error);return false;}
        if(Scenario==22)
        {if(!TestEqual(TEXT("Three actual A22 source ripple sites"),RippleSites.Num(),3) || !TestEqual(TEXT("Three times eleven source copies"),RippleFrames,33))return false;}
        else
        {
            if(!TestTrue(TEXT("Original B24 intro returns to player control"),Story.Presentation().Completed) || !TestEqual(TEXT("Four original B24 shake callers"),ShakeSites.Num(),4))return false;
            if(!SaveFixture(TEXT("b24-after-intro.fd2"))){AddError(Error);return false;}
        }
    }
    auto Report=MakeShared<FJsonObject>();Report->SetArrayField(TEXT("cases"),Cases);Report->SetBoolField(TEXT("passed"),!HasAnyErrors());
    LateJson(Report,Output/TEXT("late-field-review.json"));return !HasAnyErrors();
}
#endif
