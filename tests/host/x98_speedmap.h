/* Traced capabilities reused from tests/xhci98/test_caps.c's
 * test_replay_e460 and test_replay_vl805 (xHCI98 issues 11 and 13).
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
static ULONG SpeedBar[512];
static ULONG SpeedRead(PVOID context, ULONG offset)
{
    (void)context;
    return offset < sizeof(SpeedBar) ? SpeedBar[offset / 4] : 0xFFFFFFFFUL;
}
static ULONG SpeedMap(XHCI_PORT_MAP *map, int via)
{
    memset(SpeedBar, 0, sizeof(SpeedBar));
    if (via) {
        /* Issue 13, docs/issues/13-via-vl805-usb2-integrated-hub-speed-ids.md:
         * DW2 10060101, HS-only PSI 01E00023, USB3 PSI 00050134. */
        SpeedBar[0x2C] = 0x02000802UL;
        SpeedBar[0x2D] = 0x20425355UL;
        SpeedBar[0x2E] = 0x10060101UL;
        SpeedBar[0x30] = 0x01E00023UL;
        SpeedBar[0x34] = 0x03000002UL;
        SpeedBar[0x35] = 0x20425355UL;
        SpeedBar[0x36] = 0x10000402UL;
        SpeedBar[0x38] = 0x00050134UL;
        return XhciParseExtendedCaps(SpeedRead, NULL, 0x2C, sizeof(SpeedBar), 5, map);
    }
    /* Issue 11, docs/issues/11-sunrise-point-ssic-psi-table.md,
     * E460, test_replay_e460: PSIC=3 counts SSIC IDs 1-3,
     * while 00050134 (ID 4) follows outside that count. PORTSC 00001203. */
    SpeedBar[0x180] = 0x00010201UL;
    SpeedBar[0x182] = 0x02000802UL;
    SpeedBar[0x183] = 0x20425355UL;
    SpeedBar[0x184] = 0x30000C01UL;
    SpeedBar[0x186] = 0x000C0021UL;
    SpeedBar[0x187] = 0x05DC0012UL;
    SpeedBar[0x188] = 0x01E00023UL;
    SpeedBar[0x18A] = 0x03000002UL;
    SpeedBar[0x18B] = 0x20425355UL;
    SpeedBar[0x18C] = 0x3000060DUL;
    SpeedBar[0x18E] = 0x04E00121UL;
    SpeedBar[0x18F] = 0x09C00122UL;
    SpeedBar[0x190] = 0x13800123UL;
    SpeedBar[0x191] = 0x00050134UL;
    SpeedBar[0x192] = 0x05B10125UL;
    SpeedBar[0x193] = 0x0B630126UL;
    SpeedBar[0x194] = 0x16C60127UL;
    return XhciParseExtendedCaps(SpeedRead, NULL, 0x180, sizeof(SpeedBar), 18, map);
}
