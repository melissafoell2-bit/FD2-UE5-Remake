#include "DragonSfxSource.h"

double FDragonSfxSourceSettings::Envelope(double T,double Gate,double GateSeconds,double Cut,double CutSeconds,bool HasGate,bool HasCut)
{
    double Gain=1;
    if(HasGate)Gain*=GateSeconds>0?FMath::Clamp((T-Gate)/GateSeconds,0.,1.):double(T>=Gate);
    if(HasCut)Gain*=CutSeconds>0?FMath::Clamp(1-(T-Cut)/CutSeconds,0.,1.):double(T<Cut);
    return Gain;
}
void FDragonSfxSource::Init(const FSoundEffectSourceInitData& Data)
{Rate=Data.SampleRate;Channels=Data.NumSourceChannels;Frame=0;bIsActive=true;}
void FDragonSfxSource::OnPresetChanged()
{
    GET_EFFECT_SETTINGS(DragonSfxSource);
    ActiveSettings=Settings;
    const float Angle=(FMath::Clamp(Settings.Pan,-1.f,1.f)+1)*PI*.25f;
    // CC preserves the original stereo channels and uses sqrt(2) equal-power
    // gains. A centered cue is exactly unity on both channels, not -3 dB.
    Left=FMath::Cos(Angle)*UE_SQRT_2;Right=FMath::Sin(Angle)*UE_SQRT_2;
}
void FDragonSfxSource::ProcessAudio(const FSoundEffectSourceInputData& Data,float* Output)
{
    for(int32 I=0;I<Data.NumSamples;I+=Channels,++Frame)
    {
        const float Gain=FDragonSfxSourceSettings::Envelope(ActiveSettings.StartOffset+double(Frame)/Rate,
            ActiveSettings.Gate,ActiveSettings.GateSeconds,ActiveSettings.Cut,ActiveSettings.CutSeconds,ActiveSettings.bHasGate,ActiveSettings.bHasCut);
        for(int32 C=0;C<Channels;++C)Output[I+C]=Data.InputSourceEffectBufferPtr[I+C]*Gain*(C==0?Left:Right);
    }
}
void UDragonSfxSourcePreset::SetSettings(const FDragonSfxSourceSettings& InSettings)
{Settings=InSettings;UpdateSettings(InSettings);}
