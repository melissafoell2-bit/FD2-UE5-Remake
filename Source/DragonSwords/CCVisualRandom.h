#pragma once

#include <array>
#include <cassert>
#include <cstdint>

// Presentation-only integer-seed Random stream compatible with CC's Python
// authoring scripts. No access to the original game's outcome RNG. Keeping
// rejection draws at runtime preserves geometry-dependent skip/avoid rules.
// Supports the non-negative uint32 seeds and <=32-bit draws used by GS11.
class FDragonCCVisualRandom
{
    std::array<std::uint32_t,624> State{};
    std::uint32_t Index=624;
    std::uint32_t Word()
    {
        if(Index==624)
        {
            for(std::uint32_t I=0;I<624;++I)
            {
                const auto Y=(State[I]&0x80000000u)|(State[(I+1)%624]&0x7fffffffu);
                State[I]=State[(I+397)%624]^(Y>>1)^((Y&1u)?0x9908b0dfu:0u);
            }
            Index=0;
        }
        auto Y=State[Index++];
        Y^=Y>>11;Y^=(Y<<7)&0x9d2c5680u;Y^=(Y<<15)&0xefc60000u;Y^=Y>>18;
        return Y;
    }
public:
    explicit FDragonCCVisualRandom(std::uint32_t Seed)
    {
        State[0]=19650218u;
        for(std::uint32_t I=1;I<624;++I)State[I]=1812433253u*(State[I-1]^(State[I-1]>>30))+I;
        std::uint32_t I=1;
        for(std::uint32_t K=0;K<624;++K)
        {
            State[I]=(State[I]^((State[I-1]^(State[I-1]>>30))*1664525u))+Seed;
            if(++I==624){State[0]=State[623];I=1;}
        }
        for(std::uint32_t K=0;K<623;++K)
        {
            State[I]=(State[I]^((State[I-1]^(State[I-1]>>30))*1566083941u))-I;
            if(++I==624){State[0]=State[623];I=1;}
        }
        State[0]=0x80000000u;
    }
    double Random()
    {
        const auto A=Word()>>5,B=Word()>>6;
        return (double(A)*67108864.0+double(B))/9007199254740992.0;
    }
    double Uniform(double Min,double Max)
    {
        // Match two Python double operations, including on ARM with FMA.
        volatile double Product=(Max-Min)*Random();
        return Min+Product;
    }
    std::uint32_t Bits(std::uint32_t Count)
    {
        assert(Count<=32);
        return Count?Word()>>(32-Count):0u;
    }
    std::uint32_t Below(std::uint32_t N)
    {
        if(!N)return 0;
        std::uint32_t K=0;
        for(auto V=N;V;V>>=1)++K;
        auto R=Bits(K);
        while(R>=N)R=Bits(K);
        return R;
    }
    std::int32_t RandInt(std::int32_t Min,std::int32_t Max)
    {
        assert(Max>=Min&&std::int64_t(Max)-Min<0xffffffffLL);
        return std::int32_t(std::int64_t(Min)+Below(std::uint32_t(std::int64_t(Max)-Min+1)));
    }
};
