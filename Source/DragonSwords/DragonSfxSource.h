#pragma once
#include "Sound/SoundEffectSource.h"
#include "DragonSfxSource.generated.h"

// Times are in output seconds, after the cue's authored pitch conversion.
// The render thread applies CC's envelope per sample, independently of FPS.
USTRUCT()
struct FDragonSfxSourceSettings
{
    GENERATED_BODY()
    float Pan=0;
    double StartOffset=0,Gate=-1,GateSeconds=0,Cut=-1,CutSeconds=0;
    bool bHasGate=false,bHasCut=false;
    static double Envelope(double Time,double Gate,double GateSeconds,double Cut,double CutSeconds,bool HasGate,bool HasCut);
};

class FDragonSfxSource : public FSoundEffectSource
{
public:
    virtual void Init(const FSoundEffectSourceInitData& Data)override;
    virtual void OnPresetChanged()override;
    virtual void ProcessAudio(const FSoundEffectSourceInputData& Data,float* Output)override;
private:
    FDragonSfxSourceSettings ActiveSettings;
    double Rate=48000;
    uint64 Frame=0;
    int32 Channels=2;
    float Left=1,Right=1;
};

UCLASS()
class UDragonSfxSourcePreset : public USoundEffectSourcePreset
{
    GENERATED_BODY()
public:
    EFFECT_PRESET_METHODS(DragonSfxSource)
    void SetSettings(const FDragonSfxSourceSettings& InSettings);
    FDragonSfxSourceSettings Settings;
};
