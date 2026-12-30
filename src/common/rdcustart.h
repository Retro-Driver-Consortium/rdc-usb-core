/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef RDCUSTART_H
#define RDCUSTART_H

#include "rdcuhost.h"

#define RDCU_START_MIN_SETTINGS_VERSION 5UL
#define RDCU_START_MIN_SETTING_COUNT    RDCU_SET_XHCI_PACKET_ALIGN

/* Start work, without a contract lock. Check before indexing either
   version 6 entry because an older host can pass a shorter array. */
static RDCU_BOOL RdcuStartHasXhciSettings(const RDCU_START *start)
{
    return start->SettingsVersion >= 6UL &&
           start->SettingCount > RDCU_SET_XHCI_DOORBELL_READBACK;
}

/* The same for the version 7 entry (record 0129). */
static RDCU_BOOL RdcuStartHasIsoSetting(const RDCU_START *start)
{
    return start->SettingsVersion >= 7UL &&
           start->SettingCount > RDCU_SET_ISO_BEFORE_INTERRUPT;
}

/* The values of RdcUsbXhciPacketAlign and RdcUsbXhciDoorbellReadback
   (record 0121, section 8): the rule off, on for the listed controllers
   only, or on for every xHCI controller. */
#define RDCU_START_XHCI_RULE_OFF        0UL
#define RDCU_START_XHCI_RULE_LISTED     1UL
#define RDCU_START_XHCI_RULE_ALL        2UL

/* Start work after validating the table, without a contract lock. The
   value to use, 0 to 2: an entry an older table does not supply, an
   absent or invalid one, or a found value above 2 takes the default, as a
   host that cannot read a value gives the default. */
static RDCU_U32 RdcuStartXhciSetting(const RDCU_START *start, RDCU_U32 index,
                                    RDCU_U32 defaultValue)
{
    if (RdcuStartHasXhciSettings(start) &&
        start->Settings[index].State == RDCU_SET_FOUND &&
        start->Settings[index].Value <= RDCU_START_XHCI_RULE_ALL) {
        return start->Settings[index].Value;
    }
    return defaultValue;
}

/* Start work, without a contract lock. Keep this private to the two
   controller entry implementations, which also build into separate images. */
static RDCU_BOOL RdcuStartSettingsValid(const RDCU_START *start)
{
    char line[] = "rdcu: start supplied/required (hex): contract 00000000/00000000 settings version 00000000/00000000 entry count 00000000/00000000\n";
    static const char digits[] = "0123456789abcdef";
    RDCU_U32 values[6];
    RDCU_U32 count;
    RDCU_U32 i;
    RDCU_U32 value;
    char *field;
    char *end;

    if (start == RDCU_NULL || start->Size < sizeof(*start)) {
        return RDCU_FALSE;
    }
    if (start->Version != RDCU_CONTRACT_VERSION ||
        start->SettingsVersion < RDCU_START_MIN_SETTINGS_VERSION ||
        start->SettingCount < RDCU_START_MIN_SETTING_COUNT) {
        values[0] = start->Version;
        values[1] = RDCU_CONTRACT_VERSION;
        values[2] = start->SettingsVersion;
        values[3] = RDCU_START_MIN_SETTINGS_VERSION;
        values[4] = start->SettingCount;
        values[5] = RDCU_START_MIN_SETTING_COUNT;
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
    count = RdcuStartHasIsoSetting(start) ? RDCU_SET_COUNT :
            RdcuStartHasXhciSettings(start) ? RDCU_SET_ISO_BEFORE_INTERRUPT
                                            : RDCU_START_MIN_SETTING_COUNT;
    for (i = 0; i < count; i++) {
        if (start->Settings[i].Id != i) {
            return RDCU_FALSE;
        }
    }
    return RDCU_TRUE;
}

#endif
