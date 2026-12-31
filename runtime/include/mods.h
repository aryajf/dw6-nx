// Replacement files of the DW6 Overhaul mod (runtime/src/mods.cpp), used by the file functions in win32.cpp.
#pragma once
#include <cstdio>
#include <string>
#include "host.h"
struct ModFile { FILE* f = nullptr; const void* which = nullptr; void close() { if (f) fclose(f); f = nullptr; which = nullptr; } };   // the loose file read last through one handle
bool mods_archive(const std::string& name);
u64 mods_open(u64 real_size);
int mods_virtual(const std::string& path);    // a file the archive does not have; it gets a place behind the end. Returns an id or -1. Only before the archive is opened
bool mods_virtual_range(int id, u32* offset, u32* size); bool mods_placed();
void mods_when_opened(u32 guest_function); // called once, when the places are known
bool mods_read(ModFile& f, u64 at, u8* to, u32 n);
