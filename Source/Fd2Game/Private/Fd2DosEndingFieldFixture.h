#pragma once
// Only the two existing declared late component tests use this renderer host.
// It draws independent original map assets into the caller-provided allocation;
// it never fills unknown temporary payload or imports a screenshot as input.
#include "Fd2DosFieldEffects.h"
#include "Fd2DosField.h"
#include "Fd2DosStory.h"

inline void BindEndingFieldFixture(FFd2DosStory& Story,FFd2DosField& Field,
                                  FFd2DosAssets& Assets,fd2::Game& Game,FFd2IndexedCanvas& Presented)
{
    Story.SetSourceFieldSurface(Assets,[&Presented](FFd2IndexedCanvas& Frame){Frame=Presented;},
        [&Story,&Field,&Assets,&Game](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool Palette,FString& Error)
        {
            auto* Context=Story.SourceRuntime();
            if(!Context){Error=TEXT("Late component field has no source context");return false;}
            const auto& View=Story.Presentation();const FIntPoint Camera=View.CameraCell*24;
            Field.SetSourceContext(Context);Field.SetSourceState(&Context->State());
            Field.SetIconResourceResolver([&Story](int32 Slot){return Story.SourceFieldIconResource(Slot);});
            Field.SetSourceMemoryReader([&Story](uint32 Address,unsigned Width,uint32& Value,FString& Why)
            {return Story.ReadSourceMemory(Address,Width,Value,Why);});
            Field.SetBackgroundResource(View.BackgroundResourceMap,View.BackgroundRevision);
            uint32 Algorithm=0;
            if(!Story.ReadSourceMemory(0x3c03,4,Algorithm,Error))return false;
            Field.SetBackgroundAlgorithmMap(static_cast<int32>(Algorithm));Field.SetBackgroundScrollSpeed(View.BackgroundScrollSpeed);
            FFd2SourceFieldCoordinates Coordinates;Coordinates.TileCamera=View.CameraCell;
            Coordinates.TileCount={13,Rows==193?9:8};
            if(Algorithm==17 || Algorithm==21 || Algorithm==22 || Algorithm==27)
            {
                uint32 X=0,Y=0;
                if(!Story.ReadSourceMemory(0x3b07,4,X,Error)||!Story.ReadSourceMemory(0x3b0b,4,Y,Error))return false;
                Coordinates.BackgroundStep={static_cast<int32>(X),static_cast<int32>(Y)};
            }
            if(Part==EFd2FieldEffectDrawPart::Full && Palette)Field.ApplyPaletteCycle(Seconds,Frame,true);
            if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)
                if(!Field.DrawBase(View.CurrentMap,Camera,Seconds,Assets,Frame,FIntPoint::ZeroValue,Rows,&Error,&Coordinates))return false;
            if(Part==EFd2FieldEffectDrawPart::Full)
            {
                uint32 Mode=0;if(!Story.ReadSourceMemory(0x1a83,4,Mode,Error) ||
                    !Field.DrawCursor(View.CameraCell,View.CursorCell,Mode,Assets,Frame,Error))return false;
            }
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
            {
                Field.AdvanceSpriteClock(Seconds); // FF28, no100C5 in FEF1
                uint32 Units=0,Cx=0,Cy=0,Cols=0,VisibleRows=0;
                if(!Story.ReadSourceMemory(0x3a45,4,Units,Error) || !Story.ReadSourceMemory(0x3aa9,4,Cx,Error) ||
                   !Story.ReadSourceMemory(0x3aad,4,Cy,Error) || !Story.ReadSourceMemory(0x1a87,4,Cols,Error) ||
                   !Story.ReadSourceMemory(0x1a8b,4,VisibleRows,Error))return false;
                for(const auto& Actor:View.Actors)
                {
                    if(Actor.Dead)continue;
                    const uint32 Address=Units+static_cast<uint32>(Actor.RuntimeSlot)*80;
                    uint32 Position=0,Flags=0,Paralyzed=0;
                    if(!Story.ReadSourceMemory(Address,2,Position,Error) || !Story.ReadSourceMemory(Address+5,1,Flags,Error) ||
                       !Story.ReadSourceMemory(Address+0x26,1,Paralyzed,Error))return false;
                    const int64 X=Position&255,Y=(Position>>8)&255;
                    if(X<static_cast<int32>(Cx)-1 || X>static_cast<int32>(Cx)+static_cast<int64>(Cols) ||
                       Y<static_cast<int32>(Cy)-1 || Y>static_cast<int32>(Cy)+static_cast<int64>(VisibleRows)+1)continue;
                    const auto* Image=Assets.Image(FString::Printf(TEXT("icons/%04d"),Actor.IconResource*12+Actor.Facing*3+(Paralyzed?0:Actor.IconFrame)));
                    if(!Image){Error=TEXT("Late component source icon is unavailable");return false;}
                    Frame.Blit(*Image,4+Actor.Cell.X*24+FMath::RoundToInt(Actor.PixelOffset.X)-Camera.X+(Paralyzed?Field.ParalyzeOffset():0),
                        4+Actor.Cell.Y*24+FMath::RoundToInt(Actor.PixelOffset.Y)-Camera.Y-6,(Flags&0x80)!=0);
                }
                if(Part!=EFd2FieldEffectDrawPart::UnitsOnly &&
                   !Field.DrawForeground(View.CurrentMap,Camera,Seconds,Assets,Frame,Rows,&Error))return false;
            }
            if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(View.CurrentMap,Camera,View.CursorCell,Game,Assets,Frame,false);
            return true;
        },[&Presented](const FFd2IndexedCanvas& Frame,int32){Presented=Frame;FFd2DosField::ClipViewport(Presented);});
}
