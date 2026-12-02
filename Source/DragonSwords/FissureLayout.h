#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// Presentation only. Inputs are positions from the already committed roster;
// grouping never selects damage targets or consumes the original game RNG.
namespace DragonFissure
{
struct FTarget
{
    int Ordinal;
    double X,Y;
};
struct FBranch
{
    double Angle,Length,WidthStart,WidthGrowth,StartFrame,Speed,Phase;
    double DirectionX,DirectionY;
    std::vector<int> Ordinals;
};
inline std::vector<FBranch> Group(const std::vector<FTarget>& Targets,double CasterX,double CasterY)
{
    constexpr double Pi=3.141592653589793238462643383279502884;
    struct FAngle { double Angle,Distance;int Ordinal; };
    std::vector<FAngle> Angles;
    for(const auto& Target:Targets)
    {
        const double X=Target.X-CasterX,Y=Target.Y-CasterY,Distance=std::hypot(X,Y);
        if(Distance>60.)Angles.push_back({std::fmod(std::atan2(Y,X)*180./Pi+360.,360.),Distance,Target.Ordinal});
    }
    std::stable_sort(Angles.begin(),Angles.end(),[](const auto& A,const auto& B)
    {
        if(A.Angle!=B.Angle)return A.Angle<B.Angle;
        if(A.Distance!=B.Distance)return A.Distance<B.Distance;
        return A.Ordinal<B.Ordinal;
    });
    std::vector<std::vector<FAngle>> Groups;
    for(const auto& A:Angles)
    {
        if(!Groups.empty()&&A.Angle-Groups.back().back().Angle<=25.)Groups.back().push_back(A);
        else Groups.push_back({A});
    }
    if(Groups.size()>1&&Groups.front().front().Angle+360.-Groups.back().back().Angle<=25.)
    {
        auto Wrapped=Groups.back();for(auto& A:Wrapped)A.Angle-=360.;
        Wrapped.insert(Wrapped.end(),Groups.front().begin(),Groups.front().end());
        Groups.front()=std::move(Wrapped);Groups.pop_back();
    }
    const auto Farthest=[](const auto& G){double D=0.;for(const auto& A:G)D=std::max(D,A.Distance);return D;};
    std::stable_sort(Groups.begin(),Groups.end(),[&](const auto& A,const auto& B){return Farthest(A)>Farthest(B);});
    if(Groups.size()>6)Groups.resize(6);
    std::vector<FBranch> Branches;
    for(const auto& G:Groups)
    {
        double Angle=0.;for(const auto& A:G)Angle+=A.Angle;Angle/=G.size();
        const double Length=Farthest(G)+60.,Radians=Angle*Pi/180.;
        FBranch B{Angle,Length,13.,24.*std::min(1.,Length/600.),36.+2.*Branches.size(),50.,.7+1.7*Branches.size(),std::cos(Radians),std::sin(Radians),{}};
        for(const auto& A:G)B.Ordinals.push_back(A.Ordinal);
        Branches.push_back(std::move(B));
    }
    return Branches;
}
inline double Bend(const FBranch& B,double Along)
{
    return .6*(22.*std::sin(.011*Along+B.Phase)+12.*std::sin(.029*Along+2.*B.Phase)+6.*std::sin(.071*Along+3.*B.Phase));
}
inline double Width(const FBranch& B,double Along,double Open)
{
    const double T=std::clamp((Along-.8*B.Length)/(.2*B.Length),0.,1.);
    return (B.WidthStart+B.WidthGrowth*std::clamp(Along/B.Length,0.,1.))*Open*(1.-.75*T*T*(3.-2.*T));
}
inline double Arrival(const FBranch& B,double Along){return B.StartFrame+Along/B.Speed;}
}
