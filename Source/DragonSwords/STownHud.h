#pragma once
#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
class ATownGameMode;
class SDragonTownHud : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SDragonTownHud){} SLATE_ARGUMENT(ATownGameMode*,Town) SLATE_END_ARGS()
    void Construct(const FArguments& A){Town=A._Town;}
    virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1200};}
    virtual bool SupportsKeyboardFocus()const override{return true;}
    virtual void Tick(const FGeometry& G,double Now,float Dt)override;
    virtual FReply OnKeyDown(const FGeometry& G,const FKeyEvent& E)override;
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E)override;
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)override;
    virtual FReply OnMouseWheel(const FGeometry& G,const FPointerEvent& E)override;
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const override;
private:
    TWeakObjectPtr<ATownGameMode> Town;
    bool bFocused=false;
    struct FHit{FSlateRect Rect;FVector2D Original;};
    mutable TArray<FHit> Hits;
    mutable TSharedPtr<class FJsonObject> CachedSaveSlots;
    mutable uint64 CachedSaveSlotsRevision=0;
    mutable int32 CachedSaveSlotsPage=-1;
    FVector2D LastMouse=FVector2D(-1,-1);
    FReply Mouse(const FGeometry&,const FPointerEvent&,bool Click);
};
