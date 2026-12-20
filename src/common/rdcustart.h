/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef RDCUSTART_H
#define RDCUSTART_H

#include "rdcuhost.h"

/* Start work, without a contract lock. Keep this private to the two
   controller entry implementations, which also build into separate images. */
static RDCU_BOOL RdcuStartSettingsValid(const RDCU_START *start)
{
    char line[] = "rdcu: start supplied/required (hex): contract 00000000/00000000 settings version 00000000/00000000 entry count 00000000/00000000\n";
    static const char digits[] = "0123456789abcdef";
    RDCU_U32 values[6];
    RDCU_U32 i;
    RDCU_U32 value;
    char *field;
    char *end;

    if (start == RDCU_NULL || start->Size < sizeof(*start)) {
        return RDCU_FALSE;
    }
    if (start->Version != RDCU_CONTRACT_VERSION ||
        start->SettingsVersion < RDCU_SET_TABLE_VERSION ||
        start->SettingCount < RDCU_SET_COUNT) {
        values[0] = start->Version;
        values[1] = RDCU_CONTRACT_VERSION;
        values[2] = start->SettingsVersion;
        values[3] = RDCU_SET_TABLE_VERSION;
        values[4] = start->SettingCount;
        values[5] = RDCU_SET_COUNT;
        field = line;
        for (i = 0; i < 6; i++) {
            while (*field != '0') {
                field++;
            }
            end = field + 8;
            value = values[i];
            field = end;
            while (end != field - 8) {
                *--end = digits[value & 15UL];
                value >>= 4;
            }
        }
        (void)RdcuSvcLogLine(line);
        return RDCU_FALSE;
    }
    if (start->Settings == RDCU_NULL) {
        return RDCU_FALSE;
    }
    for (i = 0; i < RDCU_SET_COUNT; i++) {
        if (start->Settings[i].Id != i) {
            return RDCU_FALSE;
        }
    }
    return RDCU_TRUE;
}

#endif
