#pragma once

#include "Fd2Core.h"
#include <cstddef>

namespace fd2::internal {
struct FloodResult { std::vector<int> remaining,predecessor; };

// Iterative form of original4BAD8/4BB74/4BC06: right,left,down,up depth-first
// relaxation, accepting strictly better remaining points, with entry costs.
inline FloodResult SourceFlood(int width,int height,Cell origin,int budget,const std::vector<int>& costs,const std::vector<unsigned>& flags){
    const int size=width*height;FloodResult result;result.remaining.assign(static_cast<std::size_t>(size),-1);result.predecessor.assign(static_cast<std::size_t>(size),-1);
    if(width<=0 || height<=0 || origin.x<0 || origin.y<0 || origin.x>=width || origin.y>=height || costs.size()!=std::size_t(size) || flags.size()!=std::size_t(size))return result;
    struct Frame{int index,remaining,direction;};std::vector<Frame> stack;
    const int first=origin.y*width+origin.x;result.remaining[first]=budget;stack.push_back({first,budget,0});
    constexpr Cell directions[]={{1,0},{-1,0},{0,1},{0,-1}};
    while(!stack.empty()){
        auto& frame=stack.back();if(frame.direction==4){stack.pop_back();continue;}
        const auto direction=directions[frame.direction++];const Cell next{frame.index%width+direction.x,frame.index/width+direction.y};
        if(next.x<0 || next.y<0 || next.x>=width || next.y>=height)continue;
        const int index=next.y*width+next.x,cost=costs[index];if(cost<0 || frame.remaining<cost)continue;
        int remaining=frame.remaining-cost;if(remaining<=result.remaining[index] || (flags[index]&0x40))continue;
        if(flags[index]&0x80)remaining=0;
        result.remaining[index]=remaining;result.predecessor[index]=frame.index;stack.push_back({index,remaining,0});
    }
    return result;
}
struct PathResult { bool found=false;Cell target;std::vector<Cell> path; };
// Source4BC3E: mode0 records shortest step-count target paths; mode1 also
// accepts equal-cost paths with more direction changes; mode2 selects the
// last improved hostile cell reached by the original traversal.
inline PathResult SourcePath(int width,int height,Cell origin,Cell target,int budget,unsigned mode,const std::vector<int>& costs,const std::vector<unsigned>& flags){
    PathResult result;result.target=target;const int size=width*height;
    if(width<=0 || height<=0 || origin.x<0 || origin.y<0 || origin.x>=width || origin.y>=height || costs.size()!=std::size_t(size) || flags.size()!=std::size_t(size))return result;
    std::vector<int> remaining(static_cast<std::size_t>(size),-1),turns(static_cast<std::size_t>(size),0);
    struct Frame{int index,remaining,nextDirection,direction,turns;};std::vector<Frame> stack;
    const int first=origin.y*width+origin.x;remaining[first]=budget;stack.push_back({first,budget,0,-1,0});
    constexpr Cell directions[]={{1,0},{-1,0},{0,1},{0,-1}};std::size_t bestLength=256;
    if(mode!=2 && origin==target){result.found=true;result.path={origin};bestLength=0;}
    while(!stack.empty()){
        auto& frame=stack.back();if(frame.nextDirection==4){stack.pop_back();continue;}
        const int direction=frame.nextDirection++;const Cell next{frame.index%width+directions[direction].x,frame.index/width+directions[direction].y};
        if(next.x<0 || next.y<0 || next.x>=width || next.y>=height)continue;
        const int index=next.y*width+next.x,cost=costs[index];if(cost<0 || frame.remaining<cost)continue;
        int points=frame.remaining-cost;const int changes=frame.turns+(frame.direction!=direction);
        if(points<remaining[index] || (points==remaining[index] && (mode!=1 || changes<=turns[index])))continue;
        turns[index]=changes;
        if(mode!=2){if(flags[index]&0x40)continue;if(flags[index]&0x80)points=0;}
        remaining[index]=points;
        const bool targetHit=mode==2?(flags[index]&0x40)!=0:next==target;
        if(targetHit && (mode==2 || stack.size()<=bestLength)){
            result.found=true;result.target=next;bestLength=stack.size();result.path.clear();
            for(const auto& step:stack)result.path.push_back({step.index%width,step.index/width});result.path.push_back(next);
        }
        stack.push_back({index,points,0,direction,changes});
    }
    return result;
}
} // namespace fd2::internal
