/*
 * Firmware record cases on each shared-layer controller's register model
 * (design record 0073, section 7). The including suite supplies the small
 * R73 model hooks below. Work context throughout.
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */
extern void (*UsbLogTap)(const char *Line);
static int R73Malformed, R73Second, R73Outstanding;
static void R73Log(const char *line)
{
    if (strstr(line, "firmware did not answer an outstanding ownership request") != NULL) {
        R73Outstanding++;
    }
    if (strstr(line, "bios: a firmware record malformed or for another kind of controller, ignored") != NULL) {
        R73Malformed++;
    }
    if (strstr(line, "bios: a second firmware record, ignored") != NULL) {
        R73Second++;
    }
}

static void R73Release(void)
{
    CHECK(RdcuCtlStop(Ctl, RDCU_FALSE) == RDCU_TRUE, "0073: stopped");
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    Host.Cancel = RDCU_CANCEL_NONE;
}

static void R73New(const RDCU_PCI_ID *id)
{
    const RDCU_CORE *core = Hc->Head.Core;
    RdcuCtlDestroy(Ctl);
    CHECK(core->CtlCreate(&Host, id, &Ctl) == RDCU_OK, "0073: second owner created");
    Hc = (USB_HC *)(void *)Ctl;
    R73NewModel();
}

static void TestFirmwareRecord(void)
{
    RDCU_BIOS_RECORD rec, out, untouched;
    RDCU_PCI_ID id;
    RDCU_U32 outcome;
    USB_BIOS_STATE bios;
    int mode, bad, before, dma;

    for (mode = 0; mode < 4; mode++) {
        R73Fresh();
        R73Firmware(mode & 1);
        id = Hc->Id;
        memset(&out, 0xA5, sizeof(out));
        untouched = out;
        CHECK(RdcuCtlBiosRecord(Ctl, NULL) == RDCU_E_PARAM, "0073: null output refused");
        CHECK(RdcuCtlBiosRecord(Ctl, &out) == RDCU_E_REFUSED &&
              memcmp(&out, &untouched, sizeof(out)) == 0, "0073: before a start, output untouched");
        bios = Hc->Bios;
        dma = FhDmaLive;
        before = R73Accesses();
        Start.Size = RDCU_OFFSET(RDCU_START, Firmware);
        CHECK(R73Start() == RDCU_E_PARAM && R73Accesses() == before && FhDmaLive == dma &&
              memcmp(&bios, &Hc->Bios, sizeof(bios)) == 0 && Host.StepCount == 0,
              "0073: 0.24 start refused, no controller or firmware state touched");
        Start.Size = sizeof(Start);
        Start.PciCommand = 3;
        CHECK(R73Start() == RDCU_OK, "0073: first owner started");
        R73Release();
        CHECK(RdcuCtlBiosRecord(Ctl, &rec) == RDCU_OK && rec.Version == RDCU_CONTRACT_VERSION &&
              rec.Size == sizeof(rec) && memcmp(&rec.Id, &id, sizeof(id)) == 0 &&
              rec.Owed == 1 && rec.CmdValid == 1 && rec.PciCmd == 3 &&
              rec.Reserved[0] == 0 && rec.Reserved[1] == 0 && rec.Reserved[2] == 0,
              "0073: first owner's record after stop and release");
        R73New(&id);
        Start.PciCommand = 7;
        Start.Firmware = mode == 0 ? NULL : &rec;
        CHECK(R73Start() == RDCU_OK, "0073: second owner started");
        R73Release();
        if (mode == 3) {
            Start.Firmware = NULL;
            Start.PciCommand = 0;
            CHECK(R73Start() == RDCU_OK, "0073: second owner restarted without a record");
            R73Release();
        }
        CHECK(RdcuCtlBiosRecord(Ctl, &out) == RDCU_OK &&
              out.PciCmd == (mode == 0 ? 7UL : 3UL), "0073: PCI Command kept over starts");
        R73Return(mode, &rec);
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    /* Each malformed field separately, so omitting any one check is seen.
       Keep ordinary messages off: these two lines must be LOG_ERR. */
    for (bad = 0; bad < R73_BAD_COUNT; bad++) {
        R73Fresh();
        id = Hc->Id;
        memset(&rec, 0, sizeof(rec));
        rec.Size = sizeof(rec);
        rec.Id = id;
        rec.Owed = rec.CmdValid = 1;
        rec.PciCmd = 0;
        switch (bad) {
        case 0: rec.Id.Vendor++; break;
        case 1: rec.Id.Device++; break;
        case 2: rec.Id.Class++; break;
        case 3: rec.Id.Revision++; break;
        case 4: rec.Size--; break;
        case 5: rec.Reserved[0] = 1; break;
        case 6: rec.Reserved[1] = 1; break;
        case 7: rec.Reserved[2] = 1; break;
        case 8: rec.Owed = 2; break;
        case 9: rec.Offered = 2; break;
        case 10: rec.CmdValid = 2; break;
        default: rec.Legsup = 1; break;
        }
        Start.Firmware = &rec;
        Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_ERR;
        R73Malformed = R73Second = 0;
        UsbLogTap = R73Log;
        CHECK(R73Start() == RDCU_OK && !Hc->Bios.Given &&
              Hc->Bios.PciCmd == Start.PciCommand && R73Malformed == 1 && R73Second == 0,
              "0073: malformed field ignored, error logged, ordinary start continued");
        UsbLogTap = NULL;
        R73Release();
        CHECK(RdcuCtlBiosReturn(Ctl, &outcome) == RDCU_OK, "0073: ordinary hand-back after ignored record");
        RdcuCtlDestroy(Ctl);
        NoViolation();
    }

    R73Fresh();
    memset(&rec, 0, sizeof(rec));
    rec.Size = sizeof(rec) + 4; /* larger records and a foreign Version are accepted */
    rec.Version = 0xFFFFFFFFUL;
    rec.Id = Hc->Id;
    Start.Firmware = &rec;
    CHECK(R73Start() == RDCU_OK && Hc->Bios.Given && Hc->Bios.Noted,
          "0073: zero flags taken and noted, including a future sized record");
    R73Release();
    rec.CmdValid = 1;
    rec.PciCmd = 0xFFFF;
    R73Second = R73Malformed = 0;
    UsbLogTap = R73Log;
    Settings[RDCU_SET_DEBUG_LEVEL].Value = LOG_ERR;
    CHECK(R73Start() == RDCU_OK && Hc->Bios.PciCmd == Start.PciCommand &&
          R73Second == 1 && R73Malformed == 0,
          "0073: a second record after zero flags ignored and error logged");
    UsbLogTap = NULL;
    R73Release();
    RdcuCtlDestroy(Ctl);
    NoViolation();

    /* Joining a zero debt must not erase a debt already acquired. */
    R73Fresh();
    R73Firmware(1);
    CHECK(R73Start() == RDCU_OK, "0073: an ordinary take-over");
    R73Release();
    memset(&rec, 0, sizeof(rec));
    rec.Size = sizeof(rec);
    rec.Id = Hc->Id;
    rec.Offered = 0;
    Start.Firmware = &rec;
    CHECK(R73Start() == RDCU_OK && Hc->Bios.Owed,
          "0073: zero debt joins existing debt");
    R73Release();
    CHECK(RdcuCtlBiosRecord(Ctl, &out) == RDCU_OK && out.Owed == 1,
          "0073: joined debt can be read");
    RdcuCtlDestroy(Ctl);
    NoViolation();

    R73Fresh();
    memset(&rec, 0, sizeof(rec));
    rec.Size = sizeof(rec);
    rec.Id = Hc->Id;
    rec.Offered = 1;
    Start.Firmware = &rec;
    R73Outstanding = 0;
    UsbLogTap = R73Log;
    Host.StepAnswer[RDCU_STEP_BEFORE_RESET] = RDCU_E_REFUSED;
    CHECK(R73Start() == RDCU_E_REFUSED && RdcuCtlBiosRecord(Ctl, &out) == RDCU_OK &&
          R73OfferCheck(out),
          "0073: a failed start also permits a record read, and Offered was copied");
    UsbLogTap = NULL;
    RdcuCtlClose(Ctl);
    RdcuCtlRelease(Ctl);
    RdcuCtlDestroy(Ctl);
    NoViolation();
}
