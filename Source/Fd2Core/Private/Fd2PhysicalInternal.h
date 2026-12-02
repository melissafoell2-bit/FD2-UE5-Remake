#pragma once
#include "Fd2Core.h"
#include <algorithm>

namespace fd2::physical_detail {
struct Inputs { Number attack=0,defense=0,accuracy=0;int critical=0; };
inline Inputs Read(const Unit& a,const Unit& d,const Item* weapon,int attackerTerrain,int defenderTerrain,int critical) {
    return {IsFlying(a)?a.attack:TerrainAttack(a.attack,attackerTerrain),
        IsFlying(d)?d.defense:TerrainDefense(d.defense,defenderTerrain),a.hit-d.evade,
        critical+(weapon && weapon->special==4?weapon->specialChance:0)};
}
inline void Poison(Unit& d,const Item* weapon,std::uint16_t& rng,StrikeResult& result) {
    result.doubleStrike=weapon && weapon->special==3;
    if(weapon && weapon->special==2 && RandomModulo(rng,100)<weapon->specialChance) {
        result.poisonRounds=RandomModulo(rng,4)+2;
        d.status[static_cast<unsigned>(Status::Poison)]=static_cast<std::uint8_t>(result.poisonRounds);
    }
}
inline void Accuracy(const Inputs& in,std::uint16_t& rng,StrikeResult& result) {
    result.hit=RandomModulo(rng,100)<in.accuracy;
}
inline void Critical(const Inputs& in,std::uint16_t& rng,StrikeResult& result) {
    if(result.hit)result.critical=RandomModulo(rng,100)<in.critical;
}
inline void Damage(const Unit& a,Unit& d,const Inputs& in,std::uint16_t& rng,StrikeResult& result) {
    if(result.hit) {
        const Number defense=result.critical?in.defense/2:in.defense;
        const Number base=Max(0,((in.attack-defense)*9)/10);
        result.damage=base+RandomModulo(rng,base/9);
    }
    d.hp=Max(0,d.hp-result.damage);result.killed=d.hp==0;
    if(a.camp==Camp::Friend && d.form.value>=68) {
        const Number divisor=Max(1,a.level+((a.job>=9 && a.job<=24)||a.sourceIdentityByte8==28?30:0));
        result.experience=d.level*d.expPerLevel/divisor;
        if(!result.killed)result.experience=result.experience*result.damage/Max(1,d.maxHp);
    }
}
} // namespace fd2::physical_detail
