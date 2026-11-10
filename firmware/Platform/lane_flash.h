#ifndef LANE_FLASH_H
#define LANE_FLASH_H
#include "journal.h"
JournalIO lane_flash_io(void);
bool lane_flash_erase(void);
#endif
