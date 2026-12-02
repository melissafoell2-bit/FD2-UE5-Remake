#pragma once
#include "Fd2SourceDriverLibrary.h"

namespace fd2 {
struct SourceMdi502Config {std::uint32_t address=0,length=0;};
struct SourceMdi502Ports {
    // Original port protocol only. The consumer owns OPL synthesis and timing.
    std::function<bool(std::uint16_t,std::uint8_t)> write;
    //2AEA/2AF6 read only for I/O delay. Their AL result remains unknown and
    //must never reach an external memory write, port write or branch.
    std::function<bool(std::uint16_t)> delayRead;
};
struct SourceMdi502Stats {std::uint64_t instructions=0,reads=0,writes=0,portWrites=0,delayReads=0;};
// Executes the original16-bit502 reachable instruction domain. Mutable MDI
// state stays in the caller's physical memory; private stack starts unknown.
// As in3C85B, input[0/1] are unused: AX is502 and BX comes from MDI+32.
CommandResult ExecuteSourceMdi502(const SourceMdi502Config&,const SourceDriverMemory&,const SourceMdi502Ports&,
                                 const SourceDriverCommand&,SourceDriverReply&,SourceMdi502Stats&);
}
