#pragma once
#include "Fd2SourceHeap.h"
#include "Fd2ScriptVm.h"

namespace fd2 {
enum class SourceHeapRole:std::uint32_t { Flags=0x3ad5,FieldBacking=0x3a49,Party=0x3bf7 };
enum class SourceAllocationKind:std::uint32_t { Buffer=0,Archive=1 };
struct SourceHeapAllocation {
    std::uint32_t address=0,length=0;
    SourceAllocationKind kind=SourceAllocationKind::Buffer;
    std::uint8_t archive=0;
    std::int32_t chunk=-1;
};
struct SourceHeapInstall {
    std::uint32_t control=0;
    std::vector<SourceHeapRegion> regions;
    std::vector<SourceHeapAllocation> allocations;
    std::string origin; // explicit source profile / capture stage; never an implicit save migration
};
struct SourceArchiveRead {
    std::uint32_t pointer=0,length=0,scratch=0,fileBuffer=0;
    struct FileWrite {std::uint32_t fileOffset=0,address=0,length=0;};
    std::vector<FileWrite> fileWrites;
};

// A synchronous original FILE lifetime; bytes remain exclusively in ScriptVm.
// The descriptor is transient caller state and never used to seed heap payload.
struct SourceHeapFile {
    std::uint32_t buffer=0,position=0,cursor=0,available=0;
    std::vector<SourceArchiveRead::FileWrite> writes;
};
using SourceHeapArenaProvider=std::function<SourceHeapResult(
    std::uint32_t requestedBytes,const std::vector<SourceHeapRegion>& admitted,SourceHeapRegion& returned)>;

// Stateless bridge. The VM owns bytes, masks and the small host-only registry.
// No F2HP mirror is retained across calls, clone/restore or raster handoffs.
class SourceHeapVm {
public:
    static constexpr std::uint32_t RegistryAddress=0x50500000u,RegistryLength=65536u;
    static bool Present(const ScriptVm& vm);
    static SourceHeapResult Install(ScriptVm& vm,SourceHeapInstall input);
    static SourceHeapResult Validate(const ScriptVm& vm);
    static bool OwnsAddress(const ScriptVm& vm,std::uint32_t address,std::uint32_t length);
    static SourceHeapResult Origin(const ScriptVm& vm,std::string& value);
    static SourceHeapResult CopyMemory(const ScriptVm& from,ScriptVm& to);
    static SourceHeapResult Allocation(const ScriptVm& vm,std::uint32_t address,SourceHeapAllocation& value);
    static SourceHeapResult BindRole(ScriptVm& vm,SourceHeapRole role,std::uint32_t pointer);
    static SourceHeapResult Role(const ScriptVm& vm,SourceHeapRole role,SourceHeapAllocation& value);
    static SourceHeapResult Snapshot(const ScriptVm& vm,std::uint32_t address,std::uint32_t length,SourceHeapRegion& value);
    static SourceHeapResult CopyWordsForward(ScriptVm& vm,std::uint32_t source,std::uint32_t destination,std::uint32_t words);
    static SourceHeapResult Allocate(ScriptVm& vm,std::uint32_t length,std::uint32_t& pointer,
                                    SourceAllocationKind kind=SourceAllocationKind::Buffer,
                                    std::uint8_t archive=0,std::int32_t chunk=-1,
                                    const SourceHeapArenaProvider& arenaProvider={});
    static SourceHeapResult AdmitArena(ScriptVm& vm,SourceHeapRegion incoming);
    static SourceHeapResult Release(ScriptVm& vm,std::uint32_t pointer);
    static SourceHeapResult InventoryTransition(ScriptVm& vm,const SourceInventoryBuffers& buffers,int phase);
    static SourceHeapResult SeekFile(ScriptVm& vm,std::span<const std::uint8_t> file,SourceHeapFile& state,
                                     std::uint32_t offset,const SourceHeapArenaProvider& provider={});
    static SourceHeapResult ReadFile(ScriptVm& vm,std::span<const std::uint8_t> file,SourceHeapFile& state,
                                     std::uint32_t destination,std::uint32_t length,const SourceHeapArenaProvider& provider={});
    static SourceHeapResult ReadFileKnown(ScriptVm& vm,std::span<const std::uint8_t> file,std::span<const std::uint8_t> known,
                                          SourceHeapFile& state,std::uint32_t destination,std::uint32_t length,
                                          const SourceHeapArenaProvider& provider={});
    static SourceHeapResult CloseFile(ScriptVm& vm,SourceHeapFile& state);
    // Original2246A(0): temporary malloc, tail copy, descending row copies,
    // head copy and free. Payload/known provenance share the existing VM.
    static SourceHeapResult RotateFieldBackground(ScriptVm& vm,std::uint32_t pointer,std::uint8_t rows,
                                                   const SourceHeapArenaProvider& provider={});
    static SourceHeapResult LoadArchive(ScriptVm& vm,std::span<const std::uint8_t> wholeArchive,
                                       std::uint8_t archive,std::uint32_t chunk,std::uint32_t previous,
                                       SourceArchiveRead& result,const SourceHeapArenaProvider& arenaProvider={});
};
} // namespace fd2
