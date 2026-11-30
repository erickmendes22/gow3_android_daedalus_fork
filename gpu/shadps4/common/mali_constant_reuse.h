#pragma once
#include <cstdint>
#include <cstring>
namespace Common::MaliConstantReuse {
// Reuse only a live allocation of exactly the same bytes and alignment.
// This predicate is also used by the normal hashed cache lookup.
template<class Entry>
inline bool Matches(const Entry& e, std::uint64_t tick, const void* data,
                    std::uint32_t size, std::uint64_t alignment) {
    return e.tick==tick && e.size==size && size &&
           (!alignment || e.offset%alignment==0) &&
           std::memcmp(e.bytes.data(),data,size)==0;
}
}
