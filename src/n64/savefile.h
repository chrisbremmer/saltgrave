// Cartridge saves: the character profile in a 4 kbit EEPROM, written to two
// alternating slots so an interrupted write never costs the only good copy.
#ifndef SAVEFILE_H
#define SAVEFILE_H

#include "game/save.h"

// Probe the EEPROM and read whatever is stored. Call once at boot.
void savefile_init(void);

bool savefile_available(void);            // false: no EEPROM, play without saving
const char *savefile_type_name(void);     // for the boot log

// The newest valid profile on the cartridge. False if there is none.
bool savefile_load(Profile *out);

// Store a profile. Returns false if saving is unavailable. The data reaches
// the chip in the background over the next few hundred milliseconds.
bool savefile_write(const Profile *p);
uint32_t savefile_seq(void);              // sequence number of the newest save

// Once per displayed frame; drives the "Saving" indicator.
void savefile_frame(void);
bool savefile_indicator(void);

#endif
