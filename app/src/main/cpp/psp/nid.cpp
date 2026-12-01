// nid.cpp - PSP NID to symbol name lookup.

#include "psp/nid.h"

#include <cstring>

namespace gameport {
namespace psp {

#include "psp/nid_table_data.inc"

u32 nidTableSize() {
    return static_cast<u32>(sizeof(kNidNames) / sizeof(kNidNames[0]));
}

const char *nidName(u32 nid) {
    // The table is sorted by NID, so a binary search finds the entry.
    u32 low = 0;
    u32 high = nidTableSize();
    while (low < high) {
        const u32 middle = low + (high - low) / 2;
        if (kNidNames[middle].nid == nid) {
            return kNidNames[middle].name;
        }
        if (kNidNames[middle].nid < nid) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return nullptr;
}

u32 nidForName(const char *name) {
    if (name == nullptr) {
        return 0;
    }
    for (u32 i = 0; i < nidTableSize(); ++i) {
        if (std::strcmp(kNidNames[i].name, name) == 0) {
            return kNidNames[i].nid;
        }
    }
    return 0;
}

} // namespace psp
} // namespace gameport
