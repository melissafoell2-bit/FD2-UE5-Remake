#include "TeleportNativeCurve.h"
#include "Dom/JsonObject.h"
bool FDragonTeleportNativeCurve::Read(const TSharedPtr<FJsonObject>& Data,FString& Error)
{
    TickRate=Data->GetNumberField(TEXT("tick_rate"));
    if(TickRate<=0||TickRate!=FMath::RoundToDouble(TickRate)){Error=TEXT("傳送原生曲線時基無效");return false;}
    Channel.SetTickResolution(FFrameRate(int32(TickRate),1));TArray<FFrameNumber> Times;TArray<FMovieSceneFloatValue> Values;
    for(const auto& V:Data->GetArrayField(TEXT("keys")))
    {
        const auto R=V->AsObject();const int32 Time=R->GetIntegerField(TEXT("tick"));
        if(!Times.IsEmpty()&&Time<=Times.Last().Value){Error=TEXT("傳送原生曲線關鍵幀未排序");return false;}
        Times.Add(FFrameNumber(Time));FMovieSceneFloatValue K(R->GetNumberField(TEXT("value")));
        K.InterpMode=static_cast<ERichCurveInterpMode>(R->GetIntegerField(TEXT("interp")));
        K.TangentMode=static_cast<ERichCurveTangentMode>(R->GetIntegerField(TEXT("tangent_mode")));
        K.Tangent.ArriveTangent=R->GetNumberField(TEXT("arrive"));K.Tangent.LeaveTangent=R->GetNumberField(TEXT("leave"));
        K.Tangent.TangentWeightMode=static_cast<ERichCurveTangentWeightMode>(R->GetIntegerField(TEXT("weight_mode")));
        K.Tangent.ArriveTangentWeight=R->GetNumberField(TEXT("arrive_weight"));K.Tangent.LeaveTangentWeight=R->GetNumberField(TEXT("leave_weight"));Values.Add(K);
    }
    if(Times.IsEmpty()){Error=TEXT("傳送原生曲線沒有關鍵幀");return false;}
    Channel.Set(MoveTemp(Times),MoveTemp(Values));return true;
}
float FDragonTeleportNativeCurve::AtFrame(double Frame)const
{
    float Value=0;Channel.Evaluate(FFrameTime::FromDecimal(Frame*TickRate/24.),Value);return Value;
}
