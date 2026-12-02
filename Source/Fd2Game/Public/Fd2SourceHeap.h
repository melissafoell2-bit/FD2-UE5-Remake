#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fd2 {

struct SourceHeapRegion {
    std::uint32_t address=0;
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> known;
};
struct SourceHeapResult { bool ok=false; std::string message; };
enum class SourceSampleAction : std::uint8_t { Suppressed,StopOnly,ResetEmpty,Start };
struct SourceSampleRead {
    SourceSampleAction action=SourceSampleAction::Suppressed;
    unsigned channel=0;
    std::uint32_t address=0,length=0,loops=1;
    std::vector<std::uint8_t> pcm;
};
using SourceHeapSpanReader=std::function<SourceHeapResult(std::uint32_t,std::uint32_t,std::vector<std::uint8_t>&)>;
SourceHeapResult ResolveSourceSample(const SourceHeapSpanReader& read,bool allowed,
    std::uint32_t bank,std::int32_t sub,std::uint32_t loops,unsigned channel,SourceSampleRead& result);
struct SourceInventoryBuffers { std::array<std::uint32_t,3> pointers{}; bool active=false; };

// A byte owner for an explicitly imported source heap, not a bootstrap for
// existing semantic host allocations. Control is the original DS+27B0 address.
// Retired blocks remain ordinary physical memory; allocation never clears them.
class SourceHeap {
public:
    SourceHeapResult Import(std::uint32_t control,std::vector<SourceHeapRegion> regions);
    const std::vector<SourceHeapRegion>& Regions() const { return regions_; }
    std::uint32_t Control() const { return control_; }
    SourceHeapResult Read(std::uint32_t address,unsigned width,std::uint32_t& value) const;
    SourceHeapResult ReadBytes(std::uint32_t address,std::uint32_t length,
                              std::vector<std::uint8_t>& bytes) const;
    SourceHeapResult Write(std::uint32_t address,unsigned width,std::uint32_t value);
    SourceHeapResult WriteBytes(std::uint32_t address,std::span<const std::uint8_t> bytes,
                               std::span<const std::uint8_t> known={});
    SourceHeapResult CopyBytes(std::uint32_t destination,std::uint32_t source,std::uint32_t length);
    // No provider fallback: when3AD08 returns0, this reports the unbound arena
    // boundary rather than inventing DPMI memory or silently retrying elsewhere.
    SourceHeapResult AllocateExisting(std::uint32_t length,std::uint32_t& pointer);
    //3AD08 may return0 after updating its largest-block cache. Keep that
    // successful source return distinct from an unavailable known byte.
    SourceHeapResult TryAllocateExisting(std::uint32_t length,std::uint32_t& pointer);
    //3B02F receives this exact DPMI span before the allocator's first write.
    // Payload values/masks are supplied by its actual OS boundary owner.
    SourceHeapResult AdmitArena(SourceHeapRegion incoming);
    SourceHeapResult Release(std::uint32_t pointer);
    SourceHeapResult BeginInventory(std::span<const std::uint8_t> previous,
                                   std::span<const std::uint8_t> previousKnown,
                                   SourceInventoryBuffers& buffers);
    //15637/15C08 produce the caller-supplied completed new frame.15B51 final
    // copy leaves3C5B equal to3C63/VGA; the caller owns intervening screen steps.
    SourceHeapResult FinishInventoryFrame(const SourceInventoryBuffers& buffers,
                                         std::span<const std::uint8_t> frame,
                                         std::span<const std::uint8_t> known);
    SourceHeapResult InventoryTransition(const SourceInventoryBuffers& buffers,int phase);
    SourceHeapResult EndInventory(SourceInventoryBuffers& buffers);
    SourceHeapResult ResolveSample(bool allowed,std::uint32_t bank,std::int32_t sub,
                                   std::uint32_t loops,unsigned channel,SourceSampleRead& result) const;
    std::string Serialize() const;
    SourceHeapResult Deserialize(std::string_view bytes);
private:
    std::uint32_t control_=0;
    std::vector<SourceHeapRegion> regions_;
    SourceHeapResult AllocateImpl(std::uint32_t length,std::uint32_t& pointer);
    SourceHeapResult ReleaseImpl(std::uint32_t pointer);
};
} // namespace fd2
