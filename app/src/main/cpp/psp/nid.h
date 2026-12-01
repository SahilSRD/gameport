// nid.h - PSP NID to symbol name lookup.
//
// A PSP function is identified by a 32-bit "NID". The runtime uses the
// table to work out which PSP API an import stub refers to, and therefore
// which host implementation has to be bound to it.

#ifndef GAMEPORT_PSP_NID_H
#define GAMEPORT_PSP_NID_H

#include "psp/types.h"

namespace gameport {
namespace psp {

struct NidName {
    u32 nid;
    const char *name;
};

// The number of entries in the generated table.
u32 nidTableSize();

// Returns the symbol name for a NID, or nullptr when it is unknown.
const char *nidName(u32 nid);

// Returns the NID of a symbol name, or 0 when it is unknown.
//
// A PSP NID is the first four bytes of the SHA-1 of the symbol name read
// as a little-endian 32-bit word, so the reverse lookup is exact for the
// SDK names.
u32 nidForName(const char *name);

} // namespace psp
} // namespace gameport

#endif // GAMEPORT_PSP_NID_H
