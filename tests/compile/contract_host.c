/*
 * contract_host.c - a compile-only check of the host contract's first form
 * (src/include/rdcuhost.h, design record 0006, "The header's first form"):
 * a complete dummy host defining every service, and a caller of every entry
 * a core will define, so that each compiler checks every declaration
 * against a definition or a call; and the layout of each structure that
 * crosses the boundary asserted against stated sizes and offsets, the same
 * numbers for MSVC 6.0 and Open Watcom 2 on x86 (with either packing the
 * builds use), their own for WDK 7.1 on amd64. Nothing is linked or run:
 * the controller, device and pipe entries are not defined yet, and the log
 * entries are defined in src/common/usblogx.c. Since 0.10 it is also the
 * image of a host that links the four cores: it defines RdcuCoreList with
 * the cores' tables (record 0057, section 4); the cores' side of that
 * front is tests/compile/core_table.c.
 *
 * The streams meanings (src/include/rdcustream.h, design record 0027) are
 * included beside it, their types and bits asserted below.
 *
 * Built by tests/compile/build-contract.ps1, with and without
 * RDCU_TEST_BUILD and RDCU_REG_INLINE.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#include "rdcuhost.h"
#include "rdcutbt.h"
#include "rdcustream.h"
#include "rdcuxhc.h"

/* ---- The streams meanings (rdcustream.h) --------------------------- */

RDCU_C_ASSERT(StreamDeclIs32, sizeof(RDCU_STREAM_DECL) == 4);
RDCU_C_ASSERT(StreamAnswerIs32, sizeof(RDCU_STREAM_ANSWER) == 4);
RDCU_C_ASSERT(StreamReasonIs32, sizeof(RDCU_STREAM_REASON) == 4);
RDCU_C_ASSERT(StreamLimitFillsArray, RDCU_STREAM_LIMIT + RDCU_STREAM_ID_FIRST == 32);
RDCU_C_ASSERT(StreamDeclKnown, RDCU_STREAM_DECL_KNOWN == RDCU_STREAM_CLIENT_RECOVERS);
RDCU_C_ASSERT(StreamAnswerBitsApart, (RDCU_STREAM_HC_RESTRICTED & RDCU_STREAM_EP_ACKNOWLEDGED) == 0);
RDCU_C_ASSERT(StreamAnswerKnown, RDCU_STREAM_ANSWER_KNOWN == (RDCU_STREAM_HC_RESTRICTED | RDCU_STREAM_EP_ACKNOWLEDGED));
RDCU_C_ASSERT(StreamReasonsCounted, RDCU_STREAM_R_FAILED + 1 == RDCU_STREAM_R_COUNT);

/* ---- Layouts ------------------------------------------------------- */

#if defined(_WIN64) || defined(__LP64__) || defined(_LP64)
#define LAYOUT(x86, amd64)  (amd64)
#else
#define LAYOUT(x86, amd64)  (x86)
#endif

RDCU_C_ASSERT(EventSize, sizeof(RDCU_EVENT) == 32);
RDCU_C_ASSERT(IsoPacketSize, sizeof(RDCU_ISO_PACKET) == 16);
RDCU_C_ASSERT(IsoPacketStatus, RDCU_OFFSET(RDCU_ISO_PACKET, Status) == 12);

RDCU_C_ASSERT(XferSize, sizeof(RDCU_XFER) == LAYOUT(112, 176));
RDCU_C_ASSERT(XferComplete, RDCU_OFFSET(RDCU_XFER, Complete) == LAYOUT(12, 24));
RDCU_C_ASSERT(XferLength, RDCU_OFFSET(RDCU_XFER, Length) == LAYOUT(24, 48));
RDCU_C_ASSERT(XferCore, RDCU_OFFSET(RDCU_XFER, Core) == LAYOUT(32, 64));
RDCU_C_ASSERT(XferDevAddr, RDCU_OFFSET(RDCU_XFER, DevAddr) == LAYOUT(64, 128));
RDCU_C_ASSERT(XferStatus, RDCU_OFFSET(RDCU_XFER, Status) == LAYOUT(80, 144));
RDCU_C_ASSERT(XferStreamId, RDCU_OFFSET(RDCU_XFER, StreamId) == LAYOUT(96, 160));
RDCU_C_ASSERT(XferSetup, RDCU_OFFSET(RDCU_XFER, Setup) == LAYOUT(104, 168));

/* Kept transfers (record 0038): the status has rdc-usb-function-drivers'
   value of RDCUCL_E_KEPT. */
RDCU_C_ASSERT(KeptStatus, RDCU_E_KEPT == -15L);

/* The statuses of 0.8 (record 0057, step 4a): no bandwidth with
   rdc-usb-function-drivers' value of RDCUCL_E_NOBW, and the lost state on the
   next free value, apart from every other. */
RDCU_C_ASSERT(NobwStatus, RDCU_E_NOBW == -14L);
RDCU_C_ASSERT(LostStatus, RDCU_E_LOST == -16L);
RDCU_C_ASSERT(LostApart, RDCU_E_LOST != RDCU_E_KEPT && RDCU_E_LOST != RDCU_E_NOBW &&
              RDCU_E_LOST != RDCU_E_FAILED);

/* The version, checked by every change of the contract. */
RDCU_C_ASSERT(ContractMinor, RDCU_CONTRACT_MINOR == 51UL);
RDCU_C_ASSERT(CapDmaZeroed, RDCU_CAP_DMA_ZEROED == 0x00000040UL);
RDCU_C_ASSERT(StartSegStall, RDCU_START_SEG_STALL_US == 100UL);
RDCU_C_ASSERT(ZeroPiece, RDCU_ZERO_PIECE_PAGES == 4UL);
RDCU_C_ASSERT(PswApply, RDCU_XHCI_PSW_APPLY == 0UL);
RDCU_C_ASSERT(PswReapply, RDCU_XHCI_PSW_REAPPLY == 1UL);
RDCU_C_ASSERT(PswRestore, RDCU_XHCI_PSW_RESTORE == 2UL);
RDCU_C_ASSERT(PswGone, RDCU_XHCI_PSW_GONE == 3UL);

/* 0.19 (record 0066): the transaction translators appended to
   RDCU_DEV_INFO after MaxControl, every field before them where 0.18 had
   it, and no padding on either layout. */
RDCU_C_ASSERT(DevInfoHubMtt, RDCU_OFFSET(RDCU_DEV_INFO, HubMtt) == LAYOUT(76, 88));
RDCU_C_ASSERT(DevInfoTtPort, RDCU_OFFSET(RDCU_DEV_INFO, TtPort) == LAYOUT(80, 92));
/* 0.51 (record 0127): the address after them; amd64 pads the end. */
RDCU_C_ASSERT(DevInfoAddress, RDCU_OFFSET(RDCU_DEV_INFO, Address) == LAYOUT(84, 96));
RDCU_C_ASSERT(DevInfoSize, sizeof(RDCU_DEV_INFO) == LAYOUT(88, 104));

/* 0.20 (record 0067): the host's statement that a pass may run at once,
   a capability of its own beside the two before it. */
RDCU_C_ASSERT(CapPassAtOnce, RDCU_CAP_PASS_AT_ONCE == 0x00000004UL &&
              (RDCU_CAP_PASS_AT_ONCE & (RDCU_CAP_WORK_THREAD |
                                        RDCU_CAP_IRQ_STEERABLE)) == 0);

/* 0.23 (record 0071): the host's statement that it selects its devices'
   configurations, a capability of its own beside the three before it. */
RDCU_C_ASSERT(CapSelectsConfig, RDCU_CAP_SELECTS_CONFIG == 0x00000008UL &&
              (RDCU_CAP_SELECTS_CONFIG & (RDCU_CAP_WORK_THREAD |
                                          RDCU_CAP_IRQ_STEERABLE |
                                          RDCU_CAP_PASS_AT_ONCE)) == 0);

/* 0.40: the xHCI start's Bus Master Enable granted by the host (record
   0108), a bit of its own. */
RDCU_C_ASSERT(CapXhciRestoreBme, RDCU_CAP_XHCI_RESTORE_BME == 0x00000010UL &&
              (RDCU_CAP_XHCI_RESTORE_BME & (RDCU_CAP_WORK_THREAD |
                                            RDCU_CAP_IRQ_STEERABLE |
                                            RDCU_CAP_PASS_AT_ONCE |
                                            RDCU_CAP_SELECTS_CONFIG)) == 0);

RDCU_C_ASSERT(CapIntxOwned, RDCU_CAP_INTX_OWNED == 0x00000020UL &&
              (RDCU_CAP_INTX_OWNED & (RDCU_CAP_WORK_THREAD |
                                    RDCU_CAP_IRQ_STEERABLE |
                                    RDCU_CAP_PASS_AT_ONCE |
                                    RDCU_CAP_SELECTS_CONFIG |
                                    RDCU_CAP_XHCI_RESTORE_BME)) == 0);

/* 0.18 (record 0065): the presentation's second success, not negative and
   apart from RDCU_OK; the xHCI part's flag in the parts' bits, apart from
   the contract's own; its transfer the contract's at offset 0. */
RDCU_C_ASSERT(PresentDeferred, RDCU_PRESENT_DEFERRED == 1L);
RDCU_C_ASSERT(XhciUsbdFlag, RDCU_XFER_XHCI_USBD == 0x00010000UL &&
              (RDCU_XFER_XHCI_USBD & (RDCU_XFER_SHORT_OK | RDCU_XFER_ZERO_PACKET)) == 0);
RDCU_C_ASSERT(XhciXferFirst, RDCU_OFFSET(RDCU_XHCI_XFER, Xfer) == 0);

/* The isochronous slice (0.16; record 0063, section 4): a status of its
   own, apart from every other, and two structures of 32-bit words alone,
   the same on every target. */
RDCU_C_ASSERT(FrameStatus, RDCU_E_FRAME == -17L);
RDCU_C_ASSERT(FrameApart, RDCU_E_FRAME != RDCU_E_LOST && RDCU_E_FRAME != RDCU_E_PARAM &&
              RDCU_E_FRAME != RDCU_E_IO);
RDCU_C_ASSERT(FrameSize, sizeof(RDCU_FRAME) == 8);
RDCU_C_ASSERT(FrameMicro, RDCU_OFFSET(RDCU_FRAME, Microframe) == 4);
RDCU_C_ASSERT(NoMicroframe, RDCU_NO_MICROFRAME == 0xFFFFFFFFUL);
RDCU_C_ASSERT(IsoInfoSize, sizeof(RDCU_ISO_INFO) == 40);
RDCU_C_ASSERT(IsoInfoMaxPackets, RDCU_OFFSET(RDCU_ISO_INFO, MaxPackets) == 12);
RDCU_C_ASSERT(IsoInfoFlags, RDCU_OFFSET(RDCU_ISO_INFO, Flags) == 36);

/* Every status at its value (0.11; record 0057, section 8: a status
   reused crosses the seam's mapping and rdc-usb-function-drivers' adapter
   silently): the first nine WINUSB 1.4's, the rest RDCUCL_E_*'s. */
RDCU_C_ASSERT(StatusOk, RDCU_OK == 0L);
RDCU_C_ASSERT(StatusFirst, RDCU_E_STALL == -1L && RDCU_E_IO == -2L &&
              RDCU_E_TIMEOUT == -3L && RDCU_E_CANCELLED == -4L);
RDCU_C_ASSERT(StatusSecond, RDCU_E_GONE == -5L && RDCU_E_NOMEM == -6L &&
              RDCU_E_PARAM == -7L && RDCU_E_BABBLE == -8L);
RDCU_C_ASSERT(StatusThird, RDCU_E_BUSY == -9L && RDCU_E_REFUSED == -10L &&
              RDCU_E_NOT_SUPPLIED == -11L && RDCU_E_SHORT == -12L);
RDCU_C_ASSERT(StatusFourth, RDCU_E_FAILED == -13L);

/* The device layer (0.11, record 0057, section 5). The speeds and the
   reset's kinds have rdc-usb-function-drivers' values (its rdcuclle.h:
   RDCUCL_SPEED_LOW 0 to RDCUCL_SPEED_SUPER_PLUS 4, RDCUCL_RESET_PORT 1,
   RDCUCL_RESET_CYCLE 2); RDCU_DEV_INFO's first five fields lie where
   RDCUCL_DEV_INFO's do (Speed 0, Device 4, Reserved 22, Config 24,
   ConfigLength 28 on x86 and 32 on amd64, the offsets of its layout of
   ULONG, UCHAR[18], UCHAR[2], a pointer and ULONG), and the rest with no
   padding. */
RDCU_C_ASSERT(SpeedLow, RDCU_SPEED_LOW == 0UL);
RDCU_C_ASSERT(SpeedFull, RDCU_SPEED_FULL == 1UL);
RDCU_C_ASSERT(SpeedHigh, RDCU_SPEED_HIGH == 2UL);
RDCU_C_ASSERT(SpeedSuper, RDCU_SPEED_SUPER == 3UL);
RDCU_C_ASSERT(SpeedSuperPlus, RDCU_SPEED_SUPER_PLUS == 4UL);
RDCU_C_ASSERT(ResetPort, RDCU_RESET_PORT == 1UL);
RDCU_C_ASSERT(ResetCycle, RDCU_RESET_CYCLE == 2UL);
RDCU_C_ASSERT(DevInfoSpeed, RDCU_OFFSET(RDCU_DEV_INFO, Speed) == 0);
RDCU_C_ASSERT(DevInfoDevice, RDCU_OFFSET(RDCU_DEV_INFO, Device) == 4);
RDCU_C_ASSERT(DevInfoReserved, RDCU_OFFSET(RDCU_DEV_INFO, Reserved) == 22);
RDCU_C_ASSERT(DevInfoConfig, RDCU_OFFSET(RDCU_DEV_INFO, Config) == 24);
RDCU_C_ASSERT(DevInfoConfigLength, RDCU_OFFSET(RDCU_DEV_INFO, ConfigLength) == LAYOUT(28, 32));
RDCU_C_ASSERT(DevInfoPort, RDCU_OFFSET(RDCU_DEV_INFO, Port) == LAYOUT(32, 36));
RDCU_C_ASSERT(DevInfoParent, RDCU_OFFSET(RDCU_DEV_INFO, Parent) == LAYOUT(36, 40));
RDCU_C_ASSERT(DevInfoSerial, RDCU_OFFSET(RDCU_DEV_INFO, Serial) == LAYOUT(40, 48));
RDCU_C_ASSERT(DevInfoRoute, RDCU_OFFSET(RDCU_DEV_INFO, Route) == LAYOUT(44, 56));
RDCU_C_ASSERT(DevInfoSgMax, RDCU_OFFSET(RDCU_DEV_INFO, SgMax) == LAYOUT(60, 72));
RDCU_C_ASSERT(DevInfoMaxControl, RDCU_OFFSET(RDCU_DEV_INFO, MaxControl) == LAYOUT(72, 84));
RDCU_C_ASSERT(DevInfoSize, RDCU_OFFSET(RDCU_DEV_INFO, MaxControl) + 4 == LAYOUT(76, 88));

/* The front of several cores (0.10, record 0057, section 4): the class
   codes RdcuCtlCreate matches, in RDCU_PCI_ID.Class's form, and the
   image's list of the cores it links, which a host defines. */
RDCU_C_ASSERT(ClassUhci, RDCU_PCI_CLASS_UHCI == 0x000C0300UL);
RDCU_C_ASSERT(ClassOhci, RDCU_PCI_CLASS_OHCI == 0x000C0310UL);
RDCU_C_ASSERT(ClassEhci, RDCU_PCI_CLASS_EHCI == 0x000C0320UL);
RDCU_C_ASSERT(ClassXhci, RDCU_PCI_CLASS_XHCI == 0x000C0330UL);

const RDCU_CORE *const RdcuCoreList[] = {
    &RdcuCoreUhci, &RdcuCoreOhci, &RdcuCoreEhci, &RdcuCoreXhci, RDCU_NULL
};

/* The log's export (0.9, record 0037): the cursor and the ask, and the
   image's fixed numbers, which a reader takes as bytes. */
RDCU_C_ASSERT(LogCursorSize, sizeof(RDCU_LOG_CURSOR) == 16);
RDCU_C_ASSERT(LogAskSize, sizeof(RDCU_LOG_ASK) == LAYOUT(32, 48));
RDCU_C_ASSERT(LogAskCtls, RDCU_OFFSET(RDCU_LOG_ASK, Ctls) == 16);
RDCU_C_ASSERT(LogAskCursorCount, RDCU_OFFSET(RDCU_LOG_ASK, CursorCount) == LAYOUT(28, 40));
RDCU_C_ASSERT(LogMagic, RDCU_LOG_MAGIC == 0x584C4452UL);
RDCU_C_ASSERT(LogSizes, RDCU_LOG_HEADER_BYTES == 64UL && RDCU_LOG_ENTRY_BYTES == 48UL && RDCU_LOGC_WORDS == 7);
RDCU_C_ASSERT(LogHeaderWords, RDCU_LOGH_MODE == 12 && RDCU_LOGE_UNITS == 10);

/* The table of settings, version 7 (records 0121 and 0129): each index
   once, in order, never renumbered, and the count one past the last. */
RDCU_C_ASSERT(SetTableVersion, RDCU_SET_TABLE_VERSION == 7UL);
RDCU_C_ASSERT(SetXhciTimeout, RDCU_SET_XHCI_COMMAND_TIMEOUT_MS == 0UL);
RDCU_C_ASSERT(SetOhciOut, RDCU_SET_OHCI_OUT_PACKETS == 1UL);
RDCU_C_ASSERT(SetDebugLevel, RDCU_SET_DEBUG_LEVEL == 2UL);
RDCU_C_ASSERT(SetHubMultiTt, RDCU_SET_HUB_MULTI_TT == 3UL);
RDCU_C_ASSERT(SetUsb3Hubs, RDCU_SET_USB3_HUBS == 4UL);
RDCU_C_ASSERT(SetVendorConfig, RDCU_SET_VENDOR_CONFIG == 5UL);
RDCU_C_ASSERT(SetAmdSmbusRev, RDCU_SET_AMD_SMBUS_REV == 6UL);
RDCU_C_ASSERT(SetMaxPciBus, RDCU_SET_MAX_PCI_BUS == 7UL);
RDCU_C_ASSERT(SetXhciExtendedTbc, RDCU_SET_XHCI_EXTENDED_TBC == 8UL);
RDCU_C_ASSERT(SetIsoQueueMs, RDCU_SET_ISO_QUEUE_MS == 9UL);
RDCU_C_ASSERT(SetIsoQueueMsDefault, RDCU_SET_ISO_QUEUE_MS_DEFAULT == 0UL);
RDCU_C_ASSERT(SetXhciPacketAlign, RDCU_SET_XHCI_PACKET_ALIGN == 10UL);
RDCU_C_ASSERT(SetXhciPacketAlignDefault, RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT == 1UL);
RDCU_C_ASSERT(SetXhciDoorbellReadback, RDCU_SET_XHCI_DOORBELL_READBACK == 11UL);
RDCU_C_ASSERT(SetXhciDoorbellReadbackDefault, RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT == 1UL);
RDCU_C_ASSERT(SetIsoBeforeInterrupt, RDCU_SET_ISO_BEFORE_INTERRUPT == 12UL);
RDCU_C_ASSERT(SetIsoBeforeInterruptDefault, RDCU_SET_ISO_BEFORE_INTERRUPT_DEFAULT == 1UL);
RDCU_C_ASSERT(SetCount, RDCU_SET_COUNT == 13UL);

/* The hand-back's outcomes (record 0057, step 4b): usbnt.h's USB_BIOS_*
   values, one each, so that a core's outcome crosses unmapped. */
RDCU_C_ASSERT(BiosNotified, RDCU_BIOS_NOTIFIED == 1UL);
RDCU_C_ASSERT(BiosSilent, RDCU_BIOS_SILENT == 2UL);
RDCU_C_ASSERT(BiosTaken, RDCU_BIOS_TAKEN == 3UL);
RDCU_C_ASSERT(BiosNoProtocol, RDCU_BIOS_NO_PROTOCOL == 4UL);
RDCU_C_ASSERT(BiosNoAnswer, RDCU_BIOS_NO_ANSWER == 5UL);
RDCU_C_ASSERT(BiosResetFailed, RDCU_BIOS_RESET_FAILED == 6UL);
RDCU_C_ASSERT(BiosNotAcquired, RDCU_BIOS_NOT_ACQUIRED == 7UL);
RDCU_C_ASSERT(BiosNoCapability, RDCU_BIOS_NO_CAPABILITY == 8UL);
RDCU_C_ASSERT(BiosRefused, RDCU_BIOS_REFUSED == 9UL);

/* The connection manager's part (rdcutbt.h, record 0051). */
RDCU_C_ASSERT(TbtStartSize, sizeof(RDCU_TBT_START) == LAYOUT(68, 88));
RDCU_C_ASSERT(TbtStartBar, RDCU_OFFSET(RDCU_TBT_START, Bar0) == LAYOUT(28, 32));
RDCU_C_ASSERT(TbtStartFine, RDCU_OFFSET(RDCU_TBT_START, FineRate) == LAYOUT(60, 76));
RDCU_C_ASSERT(TbtStartCarry, RDCU_OFFSET(RDCU_TBT_START, Carry) == LAYOUT(64, 80));
RDCU_C_ASSERT(TbtCarrySize, sizeof(RDCU_TBT_CARRY) == 512);
RDCU_C_ASSERT(TbtStartedSize, sizeof(RDCU_TBT_STARTED) == 16);
RDCU_C_ASSERT(TbtNeedsSize, sizeof(RDCU_TBT_NEEDS) == 12);
RDCU_C_ASSERT(TbtActionSize, sizeof(RDCU_TBT_ACTION) == 36);
RDCU_C_ASSERT(TbtSettings, RDCU_TBT_SET_PCIE_TUNNEL + 1 == RDCU_TBT_SET_COUNT);

/* The hot plug's part (rdcutbt.h from 0.12, record 0059, section 6). */
RDCU_C_ASSERT(PciHpGrantSize, sizeof(RDCU_PCIHP_GRANT) == LAYOUT(28, 40));
RDCU_C_ASSERT(PciHpGrantSettings, RDCU_OFFSET(RDCU_PCIHP_GRANT, Settings) == LAYOUT(16, 24));
RDCU_C_ASSERT(PciHpGrantVersion, RDCU_OFFSET(RDCU_PCIHP_GRANT, SettingsVersion) == LAYOUT(24, 36));
RDCU_C_ASSERT(PciHpEventSize, sizeof(RDCU_PCIHP_EVENT) == 40);
RDCU_C_ASSERT(PciHpEventStart, RDCU_OFFSET(RDCU_PCIHP_EVENT, Start) == 24);
RDCU_C_ASSERT(PciHpNeedsSize, sizeof(RDCU_PCIHP_NEEDS) == 4);
RDCU_C_ASSERT(PciHpSettings, RDCU_PCIHP_SET_ENABLE + 1 == RDCU_PCIHP_SET_COUNT);
RDCU_C_ASSERT(PciHpLocation, RDCU_PCIHP_LOC(0x12, 0x1F, 7) == 0x12FFUL);

/* The transfer's flags (record 0045, section 2.6): the zero-length packet
   has rdc-usb-function-drivers' value of RDCUCL_XF_ZERO_PACKET, and is a bit
   apart from the short IN's. */
RDCU_C_ASSERT(FlagShortOk, RDCU_XFER_SHORT_OK == 0x00000001UL);
RDCU_C_ASSERT(FlagZeroPacket, RDCU_XFER_ZERO_PACKET == 0x00000002UL);
RDCU_C_ASSERT(FlagsApart, (RDCU_XFER_SHORT_OK & RDCU_XFER_ZERO_PACKET) == 0);

/* The host's steps (record 0039): their values. */
RDCU_C_ASSERT(StepBeforeReset, RDCU_STEP_BEFORE_RESET == 1UL);
RDCU_C_ASSERT(StepBeforeEnable, RDCU_STEP_BEFORE_ENABLE == 2UL);
RDCU_C_ASSERT(StepHalted, RDCU_STEP_HALTED == 3UL);

RDCU_C_ASSERT(WindowSize, sizeof(RDCU_WINDOW) == LAYOUT(16, 24));
RDCU_C_ASSERT(WindowKind, RDCU_OFFSET(RDCU_WINDOW, Kind) == LAYOUT(8, 16));
RDCU_C_ASSERT(PciIdSize, sizeof(RDCU_PCI_ID) == 16);
RDCU_C_ASSERT(SettingSize, sizeof(RDCU_SETTING) == 12);
RDCU_C_ASSERT(SettingValue, RDCU_OFFSET(RDCU_SETTING, Value) == 4);

RDCU_C_ASSERT(StartSize, sizeof(RDCU_START) == LAYOUT(164, 224));
RDCU_C_ASSERT(StartWindows, RDCU_OFFSET(RDCU_START, Windows) == 24);
RDCU_C_ASSERT(StartSettings, RDCU_OFFSET(RDCU_START, Settings) == LAYOUT(120, 168));
RDCU_C_ASSERT(StartSettingsVersion, RDCU_OFFSET(RDCU_START, SettingsVersion) == LAYOUT(128, 180));
RDCU_C_ASSERT(StartCaps, RDCU_OFFSET(RDCU_START, Caps) == LAYOUT(148, 200));
/* Appended at 0.8 (record 0057, step 4b): every earlier offset kept. */
RDCU_C_ASSERT(StartPciCommand, RDCU_OFFSET(RDCU_START, PciCommand) == LAYOUT(152, 204));
RDCU_C_ASSERT(StartPciCommandValid, RDCU_OFFSET(RDCU_START, PciCommandValid) == LAYOUT(156, 208));

RDCU_C_ASSERT(StartedSize, sizeof(RDCU_STARTED) == 16);
RDCU_C_ASSERT(FailPlaceSize, sizeof(RDCU_FAIL_PLACE) == 20);
RDCU_C_ASSERT(FailPlaceVidPid, RDCU_OFFSET(RDCU_FAIL_PLACE, VidPid) == 16);

#if defined(RDCU_TEST_BUILD)
RDCU_C_ASSERT(HooksSize, sizeof(RDCU_HOOKS) == LAYOUT(20, 32));
RDCU_C_ASSERT(HooksCommand, RDCU_OFFSET(RDCU_HOOKS, Command) == 8);
#endif

/* ---- The dummy host: every service defined ------------------------ */

struct RdcuHost {
    RDCU_U32    Cancel;
    RDCU_U32    Clock;
    RDCU_U32    Lock;
};

static RDCU_U8 DummyPool[64];

void *RdcuSvcMemAlloc(RDCU_SIZE size)
{
    return size <= sizeof(DummyPool) ? (void *)DummyPool : RDCU_NULL;
}

void RdcuSvcMemFree(void *p)
{
    (void)p;
}

void *RdcuSvcDmaAlloc(RDCU_HOST *host, RDCU_SIZE size, RDCU_SIZE align,
                      RDCU_SIZE boundary, RDCU_DEVADDR *devaddr)
{
    (void)host;
    (void)align;
    (void)boundary;
    *devaddr = 0;
    return RdcuSvcMemAlloc(size);
}

void RdcuSvcDmaFree(RDCU_HOST *host, void *p, RDCU_SIZE size)
{
    (void)host;
    (void)size;
    RdcuSvcMemFree(p);
}

void RdcuSvcDmaKeep(RDCU_HOST *host)
{
    (void)host;
}

RDCU_STATUS RdcuSvcBusMasterOff(RDCU_HOST *host)
{
    (void)host;
    return RDCU_OK;
}

RDCU_TOKEN RdcuSvcCtlLock(RDCU_HOST *host)
{
    host->Lock++;
    return (RDCU_TOKEN)host->Lock;
}

void RdcuSvcCtlUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    (void)token;
    host->Lock--;
}

RDCU_TOKEN RdcuSvcPollLock(RDCU_HOST *host)
{
    return RdcuSvcCtlLock(host);
}

void RdcuSvcPollUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    RdcuSvcCtlUnlock(host, token);
}

RDCU_TOKEN RdcuSvcStageLock(RDCU_HOST *host)
{
    return RdcuSvcCtlLock(host);
}

void RdcuSvcStageUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    RdcuSvcCtlUnlock(host, token);
}

/* The timer lock (0.13; record 0061, gap T1). */
RDCU_TOKEN RdcuSvcTimerLock(RDCU_HOST *host)
{
    return RdcuSvcCtlLock(host);
}

void RdcuSvcTimerUnlock(RDCU_HOST *host, RDCU_TOKEN token)
{
    RdcuSvcCtlUnlock(host, token);
}

RDCU_BOOL RdcuSvcSerialHold(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_TRUE;
}

void RdcuSvcSerialUnhold(RDCU_HOST *host)
{
    (void)host;
}

RDCU_U32 RdcuSvcAtomicAdd(volatile RDCU_U32 *p, RDCU_I32 delta)
{
    *p += (RDCU_U32)delta;
    return *p;
}

RDCU_U32 RdcuSvcAtomicXchg(volatile RDCU_U32 *p, RDCU_U32 value)
{
    RDCU_U32 old = *p;
    *p = value;
    return old;
}

RDCU_U32 RdcuSvcIrqSync(RDCU_HOST *host, RDCU_IRQ_FN fn, void *context)
{
    (void)host;
    return fn(context);
}

void RdcuSvcDeliveryPolled(RDCU_HOST *host)
{
    (void)host;
}

void RdcuSvcStall(RDCU_U32 us)
{
    (void)us;
}

RDCU_U32 RdcuSvcSleep(RDCU_HOST *host, RDCU_U32 ms)
{
    host->Clock += ms;
    return host->Cancel != RDCU_CANCEL_NONE ? RDCU_WAIT_CANCELLED : RDCU_WAIT_ELAPSED;
}

RDCU_U32 RdcuSvcClockMs(void)
{
    return 0;
}

void RdcuSvcClockFine(RDCU_U32 *lo, RDCU_U32 *hi, RDCU_U32 *cpu)
{
    *lo = 0;
    *hi = 0;
    *cpu = 0;
}

void RdcuSvcKick(RDCU_HOST *host)
{
    (void)host;
}

void RdcuSvcWakeWork(RDCU_HOST *host)
{
    (void)host;
}

void RdcuSvcDeferAt(RDCU_HOST *host, RDCU_U32 ms)
{
    (void)host;
    (void)ms;
}

void RdcuSvcTickWant(RDCU_HOST *host, RDCU_U32 us)
{
    (void)host;
    (void)us;
}

void RdcuSvcEventInit(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 kind)
{
    (void)host;
    ev->Storage[4] = (RDCU_U8)kind;
    ev->AlignU32 = 0;
}

void RdcuSvcEventSet(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host;
    ev->AlignU32 = 1;
}

void RdcuSvcEventReset(RDCU_HOST *host, RDCU_EVENT *ev)
{
    (void)host;
    ev->AlignU32 = 0;
}

RDCU_U32 RdcuSvcEventWait(RDCU_HOST *host, RDCU_EVENT *ev, RDCU_U32 ms)
{
    if (host->Cancel != RDCU_CANCEL_NONE)
        return RDCU_WAIT_CANCELLED;
    if (ev->AlignU32 != 0)
        return RDCU_WAIT_SIGNALLED;
    host->Clock += ms;
    return RDCU_WAIT_TIMED_OUT;
}

void RdcuSvcWaitCancel(RDCU_HOST *host, RDCU_U32 reason)
{
    if (reason > host->Cancel)
        host->Cancel = reason;
}

RDCU_U32 RdcuSvcWaitCancelled(RDCU_HOST *host)
{
    return host->Cancel;
}

RDCU_STATUS RdcuSvcPciRead(RDCU_HOST *host, RDCU_U32 offset, void *buffer,
                           RDCU_U32 length, RDCU_U32 *moved)
{
    RDCU_U8 *b = (RDCU_U8 *)buffer;
    RDCU_U32 i;

    (void)host;
    (void)offset;
    for (i = 0; i < length; i++)
        b[i] = 0;
    *moved = 0;
    return RDCU_E_FAILED;
}

RDCU_STATUS RdcuSvcPciWrite(RDCU_HOST *host, RDCU_U32 offset,
                            const void *buffer, RDCU_U32 length,
                            RDCU_U32 *moved)
{
    (void)host;
    (void)offset;
    (void)buffer;
    (void)length;
    *moved = 0;
    return RDCU_E_FAILED;
}

RDCU_STATUS RdcuSvcPciReadAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device,
                             RDCU_U32 function, RDCU_U32 offset,
                             void *buffer, RDCU_U32 length, RDCU_U32 *moved)
{
    (void)bus;
    (void)device;
    (void)function;
    (void)RdcuSvcPciRead(host, offset, buffer, length, moved);
    return RDCU_E_NOT_SUPPLIED;
}

RDCU_STATUS RdcuSvcPciWriteAt(RDCU_HOST *host, RDCU_U32 bus, RDCU_U32 device,
                              RDCU_U32 function, RDCU_U32 offset,
                              const void *buffer, RDCU_U32 length,
                              RDCU_U32 *moved)
{
    (void)host;
    (void)bus;
    (void)device;
    (void)function;
    (void)offset;
    (void)buffer;
    (void)length;
    *moved = 0;
    return RDCU_E_NOT_SUPPLIED;
}

RDCU_STATUS RdcuSvcPhysMap(RDCU_HOST *host, RDCU_U32 address,
                           RDCU_SIZE length, volatile void **va)
{
    (void)host;
    (void)address;
    (void)length;
    *va = RDCU_NULL;
    return RDCU_E_NOT_SUPPLIED;
}

void RdcuSvcPhysUnmap(RDCU_HOST *host, volatile void *va, RDCU_SIZE length)
{
    (void)host;
    (void)va;
    (void)length;
}

RDCU_STATUS RdcuSvcXbufMap(RDCU_HOST *host, RDCU_XFER *xfer,
                           RDCU_SIZE offset, RDCU_SIZE length, void **va)
{
    (void)host;
    (void)length;
    *va = (RDCU_U8 *)xfer->Buffer + offset;
    return RDCU_OK;
}

void RdcuSvcXbufUnmap(RDCU_HOST *host, RDCU_XFER *xfer, void *va)
{
    (void)host;
    (void)xfer;
    (void)va;
}

RDCU_U32 RdcuSvcConfigPut(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 value, RDCU_U32 keep)
{
    (void)host;
    (void)setting;
    (void)value;
    return keep == RDCU_KEEP_BOOT ? RDCU_STORE_FAILED : RDCU_STORE_NOT_KEPT;
}

RDCU_U32 RdcuSvcConfigGet(RDCU_HOST *host, RDCU_U32 setting,
                          RDCU_U32 keep, RDCU_U32 *value)
{
    (void)host;
    (void)setting;
    (void)keep;
    *value = 0;
    return RDCU_STORE_ABSENT;
}

void RdcuSvcReportFailed(RDCU_HOST *host, RDCU_U32 reason,
                         const RDCU_FAIL_PLACE *place)
{
    (void)host;
    (void)reason;
    (void)place;
}

void RdcuSvcXferKept(RDCU_HOST *host, RDCU_XFER *xfer)
{
    (void)host;
    (void)xfer;
}

void RdcuSvcKeptDone(RDCU_HOST *host)
{
    (void)host;
}

RDCU_STATUS RdcuSvcCtlStep(RDCU_HOST *host, RDCU_U32 step)
{
    (void)host;
    (void)step;
    return RDCU_OK;
}

RDCU_STATUS RdcuSvcDevPresent(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_OK;
}

RDCU_U32 RdcuSvcDevAbsent(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return 0;
}

/* No resume keep clients. Context: serialized work, no contract lock. */
RDCU_U32 RdcuSvcDevClientState(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return 0;
}

/* Context: deferred/work, controller lock held; no host request queue. */
RDCU_BOOL RdcuSvcDevRequestsIdle(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_TRUE;
}

RDCU_BOOL RdcuSvcDevAbsentDone(RDCU_HOST *host, RDCU_U32 ticket)
{
    (void)host;
    (void)ticket;
    return RDCU_TRUE;
}

RDCU_STATUS RdcuSvcDevRefunction(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_OK;
}

void RdcuSvcDevDormantAll(RDCU_HOST *host)
{
    (void)host;
}

void RdcuSvcDevResetBegin(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
}

RDCU_STATUS RdcuSvcDevResetRestore(RDCU_HOST *host, RDCU_DEV *dev)
{
    (void)host;
    (void)dev;
    return RDCU_OK;
}

void RdcuSvcDevResetEnd(RDCU_HOST *host, RDCU_DEV *dev, RDCU_STATUS status)
{
    (void)host;
    (void)dev;
    (void)status;
}

RDCU_BOOL RdcuSvcLogLine(const char *text)
{
    (void)text;
    return RDCU_FALSE;
}

#if !defined(RDCU_REG_INLINE)
RDCU_U8 RdcuSvcRegRead8(volatile void *base, RDCU_U32 offset)
{
    return *((volatile RDCU_U8 *)base + offset);
}

RDCU_U16 RdcuSvcRegRead16(volatile void *base, RDCU_U32 offset)
{
    return *(volatile RDCU_U16 *)((volatile RDCU_U8 *)base + offset);
}

RDCU_U32 RdcuSvcRegRead32(volatile void *base, RDCU_U32 offset)
{
    return *(volatile RDCU_U32 *)((volatile RDCU_U8 *)base + offset);
}

void RdcuSvcRegWrite8(volatile void *base, RDCU_U32 offset, RDCU_U8 value)
{
    *((volatile RDCU_U8 *)base + offset) = value;
}

void RdcuSvcRegWrite16(volatile void *base, RDCU_U32 offset, RDCU_U16 value)
{
    *(volatile RDCU_U16 *)((volatile RDCU_U8 *)base + offset) = value;
}

void RdcuSvcRegWrite32(volatile void *base, RDCU_U32 offset, RDCU_U32 value)
{
    *(volatile RDCU_U32 *)((volatile RDCU_U8 *)base + offset) = value;
}
#endif

RDCU_U8 RdcuSvcIoIn8(RDCU_U32 port)
{
    return (RDCU_U8)port;
}

RDCU_U16 RdcuSvcIoIn16(RDCU_U32 port)
{
    return (RDCU_U16)port;
}

RDCU_U32 RdcuSvcIoIn32(RDCU_U32 port)
{
    return port;
}

void RdcuSvcIoOut8(RDCU_U32 port, RDCU_U8 value)
{
    (void)port;
    (void)value;
}

void RdcuSvcIoOut16(RDCU_U32 port, RDCU_U16 value)
{
    (void)port;
    (void)value;
}

void RdcuSvcIoOut32(RDCU_U32 port, RDCU_U32 value)
{
    (void)port;
    (void)value;
}

/* ---- Every entry called, as a host would --------------------------- */

static void DummyDone(RDCU_XFER *xfer)
{
    xfer->Context = RDCU_NULL;
}

static RDCU_STATUS DummyPsw(void *context, RDCU_U32 phase)
{
    return context != RDCU_NULL && phase == RDCU_XHCI_PSW_APPLY
        ? RDCU_OK : RDCU_E_PARAM;
}

static RDCU_U32 DummyIrqFn(void *context)
{
    return context != RDCU_NULL ? 1UL : 0UL;
}

#if defined(RDCU_TEST_BUILD)
static RDCU_BOOL DummyHookCommand(RDCU_CTL *ctl, const RDCU_U32 *trb,
                                  RDCU_U32 *control, RDCU_U32 *code)
{
    (void)ctl;
    *control = trb[3];
    *code = 1;
    return RDCU_FALSE;
}

static RDCU_U32 DummyHookEpState(RDCU_CTL *ctl, RDCU_U32 slot, RDCU_U32 dci,
                                 RDCU_U32 state)
{
    (void)ctl;
    (void)slot;
    (void)dci;
    return state;
}

static void DummyHookRendezvous(RDCU_CTL *ctl, RDCU_U32 point)
{
    (void)ctl;
    (void)point;
}
#endif

/* Each call's result is folded into the value returned, so that no
   compiler finds a result unused. */
RDCU_U32 ContractHostProbe(RDCU_HOST *host, RDCU_PIPE *pipe, RDCU_DEV *dev)
{
    static const RDCU_U8 setup[8] = { 0x80, 6, 0, 1, 0, 0, 18, 0 };
    RDCU_SETTING settings[RDCU_SET_COUNT];
    RDCU_ISO_PACKET packets[2];
    RDCU_BIOS_RECORD firmware;
    RDCU_START start;
    RDCU_STARTED started;
    RDCU_XFER xfer;
    RDCU_DEV_INFO info;
    RDCU_PIPE *opened = RDCU_NULL;
    RDCU_CTL *ctl = RDCU_NULL;
    RDCU_SIZE bytes = 0;
    RDCU_U32 notBefore = 0;
    RDCU_U32 got = 0;
    RDCU_U32 outcome = 0;
    RDCU_U32 sum = 0;
    char text[80];
    static char ring[4096];
    RDCU_LOG_ASK ask;
    RDCU_LOG_CURSOR cursor;
    RDCU_U8 data[18];
    RDCU_U32 i;
    RDCU_STATUS (*bindPsw)(RDCU_CTL *,
                          RDCU_STATUS (*)(void *, RDCU_U32), void *);
#if defined(RDCU_TEST_BUILD)
    RDCU_HOOKS hooks;

    hooks.Size = (RDCU_U32)sizeof(hooks);
    hooks.Version = RDCU_HOOKS_VERSION;
    hooks.Command = DummyHookCommand;
    hooks.EpState = DummyHookEpState;
    hooks.Rendezvous = DummyHookRendezvous;
    sum += (RDCU_U32)RdcuCoreHooks(&hooks);
#endif

    settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Id = RDCU_SET_XHCI_COMMAND_TIMEOUT_MS;
    settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].Value = RDCU_SET_XHCI_COMMAND_TIMEOUT_DEFAULT;
    settings[RDCU_SET_XHCI_COMMAND_TIMEOUT_MS].State = RDCU_SET_ABSENT;
    settings[RDCU_SET_OHCI_OUT_PACKETS].Id = RDCU_SET_OHCI_OUT_PACKETS;
    settings[RDCU_SET_OHCI_OUT_PACKETS].Value = RDCU_SET_OHCI_OUT_PACKETS_DEFAULT;
    settings[RDCU_SET_OHCI_OUT_PACKETS].State = RDCU_SET_ABSENT;
    settings[RDCU_SET_DEBUG_LEVEL].Value = RDCU_SET_DEBUG_LEVEL_DEFAULT;
    settings[RDCU_SET_HUB_MULTI_TT].Value = RDCU_SET_HUB_MULTI_TT_DEFAULT;
    settings[RDCU_SET_USB3_HUBS].Value = RDCU_SET_USB3_HUBS_DEFAULT;
    settings[RDCU_SET_VENDOR_CONFIG].Value = RDCU_SET_VENDOR_CONFIG_DEFAULT;
    settings[RDCU_SET_AMD_SMBUS_REV].Value = RDCU_SET_AMD_SMBUS_REV_DEFAULT;
    settings[RDCU_SET_MAX_PCI_BUS].Value = RDCU_SET_MAX_PCI_BUS_DEFAULT;
    settings[RDCU_SET_XHCI_EXTENDED_TBC].Value = RDCU_SET_XHCI_EXTENDED_TBC_DEFAULT;
    settings[RDCU_SET_ISO_QUEUE_MS].Value = RDCU_SET_ISO_QUEUE_MS_DEFAULT;
    settings[RDCU_SET_XHCI_PACKET_ALIGN].Value = RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT;
    settings[RDCU_SET_XHCI_DOORBELL_READBACK].Value = RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT;
    for (i = RDCU_SET_DEBUG_LEVEL; i < RDCU_SET_COUNT; i++) {
        settings[i].Id = i;
        settings[i].State = RDCU_SET_ABSENT;
    }

    start.Version = RDCU_CONTRACT_VERSION;
    start.Size = (RDCU_U32)sizeof(start);
    start.Id.Vendor = 0x1033;
    start.Id.Device = 0x0194;
    start.Id.Class = RDCU_PCI_CLASS_XHCI;
    start.Id.Revision = 3;
    for (i = 0; i < RDCU_WINDOWS_MAX; i++) {
        start.Windows[i].Base = RDCU_NULL;
        start.Windows[i].Length = 0;
        start.Windows[i].Kind = RDCU_WINDOW_NONE;
        start.Windows[i].Port = 0;
    }
    start.Settings = settings;
    start.SettingCount = RDCU_SET_COUNT;
    start.SettingsVersion = RDCU_SET_TABLE_VERSION;
    start.IrqMode = RDCU_IRQ_LINE;
    start.ClockResolutionMs = 10;
    start.TickMs = 10;
    start.FineRate = 0;
    start.Caps = RDCU_CAP_WORK_THREAD;
    start.PciCommand = 0x0006;
    start.PciCommandValid = RDCU_TRUE;
    start.Firmware = &firmware;

    sum += RdcuCoreVersion();
    if (RdcuCtlCreate(host, &start.Id, &ctl) != RDCU_OK)
        return sum;
    bindPsw = RdcuXhciPswBind;
    sum += (RDCU_U32)bindPsw(ctl, DummyPsw, host);
    if (RdcuCtlStart(ctl, &start, &started) != RDCU_OK) {
        RdcuCtlDestroy(ctl);
        return sum;
    }
    sum += started.DeferredPeriodMs + started.WorkPeriodMs +
           started.TimerCount + started.WorkStackBytes;

    sum += RdcuCtlInterrupt(ctl);
    RdcuCtlDeferred(ctl);
    sum += RdcuCtlWork(ctl, &notBefore) + notBefore;
    sum += (RDCU_U32)RdcuCtlDelivery(ctl, RDCU_IRQ_NONE);
    sum += RdcuCtlInterrupt(ctl);
    RdcuCtlDeferred(ctl);
    sum += (RDCU_U32)RdcuCtlDelivery(ctl, RDCU_IRQ_LINE);
    sum += (RDCU_U32)RdcuCtlSuspend(ctl);
    sum += (RDCU_U32)RdcuCtlResume(ctl);

    packets[0].Offset = 0;
    packets[0].Length = 8;
    packets[1].Offset = 8;
    packets[1].Length = 8;
    xfer.Pipe = pipe;
    xfer.Buffer = data;
    xfer.Pages = RDCU_NULL;
    xfer.Complete = DummyDone;
    xfer.Context = host;
    xfer.Packets = packets;
    xfer.Length = sizeof(data);
    xfer.Actual = 0;
    xfer.DevAddr = 0x00100000UL;
    xfer.PageCount = 0;
    xfer.PageOffset = 0;
    xfer.Direction = RDCU_DIR_IN;
    xfer.Status = RDCU_OK;
    xfer.PacketCount = 2;
    xfer.StartPolicy = RDCU_ISO_ASAP;
    xfer.StartFrame = 0;
    xfer.StreamId = 0;
    xfer.Flags = RDCU_XFER_SHORT_OK | RDCU_XFER_ZERO_PACKET;
    for (i = 0; i < 8; i++)
        xfer.Setup[i] = setup[i];
    sum += (RDCU_U32)RdcuXferSubmit(pipe, &xfer);
    sum += RdcuXferCancelRequest(pipe);
    sum += RdcuXferCancelOne(pipe, &xfer);
    sum += (RDCU_U32)RdcuXferCancel(pipe);

    sum += RdcuDevControl(dev, setup, 18, RDCU_CTL_POLICY_RECOVER, &got);
    sum += RdcuDevControlData(dev, data, got);

    /* The device layer (0.11): a client's control transfer with an OUT
       data stage on the default pipe, then a pipe of the configuration. */
    if (RdcuDevInfo(dev, &info) == RDCU_OK && info.Config != RDCU_NULL) {
        sum += info.Speed + info.ConfigLength + info.Port + info.Route +
               info.Generation + info.SerialLength + info.MaxTransfer +
               info.SgMax + info.IsoOk + info.QueueOk + info.MaxControl;
        sum += info.Parent != RDCU_NULL ? 1UL : 0UL;
        sum += info.Serial != RDCU_NULL ? info.Serial[0] : 0UL;
        xfer.Pipe = RdcuDevPipe0(dev);
        xfer.Direction = RDCU_DIR_OUT;
        xfer.PacketCount = 0;
        xfer.Packets = RDCU_NULL;
        xfer.Setup[0] = 0x21;
        sum += (RDCU_U32)RdcuXferSubmit(xfer.Pipe, &xfer);
        if (RdcuPipeOpen(dev, info.Config + 18, &opened) == RDCU_OK) {
            sum += (RDCU_U32)RdcuPipeReset(opened);
            sum += (RDCU_U32)RdcuPipeClose(opened);
        }
        sum += (RDCU_U32)RdcuDevSelectAlt(dev, 0, 1);
        {
            /* 0.23 (record 0071): a selection of interface 0 at
               alternate 1 by the ordered pairs, then the unconfigure. */
            static const RDCU_U8 pairs[2] = { 0, 1 };

            sum += (RDCU_U32)RdcuDevSelectConfig(dev, info.Config,
                                                 info.ConfigLength, pairs, 1);
            sum += (RDCU_U32)RdcuDevSelectConfig(dev, RDCU_NULL, 0, RDCU_NULL, 0);
        }
        sum += (RDCU_U32)RdcuDevReset(dev, RDCU_RESET_PORT);
        /* the isochronous slice (0.16): the frame, a pipe's limits, a
           transfer at a frame */
        {
            RDCU_FRAME now;
            RDCU_ISO_INFO iso;

            if (RdcuCtlFrame(RDCU_NULL, &now) == RDCU_OK) {
                sum += now.Frame + (now.Microframe != RDCU_NO_MICROFRAME ? now.Microframe : 0UL);
            }
            if (RdcuPipeIsoInfo(xfer.Pipe, &iso) == RDCU_OK) {
                sum += iso.Frame + iso.Microframe + iso.IntervalUframes + iso.MaxPackets +
                       iso.MaxPacketBytes + iso.Lead + iso.Ahead + iso.Behind + iso.Span +
                       ((iso.Flags & RDCU_ISOF_MOVES) != 0 ? 1UL : 0UL);
                xfer.StartPolicy = RDCU_ISO_AT_FRAME;
                xfer.StartFrame = iso.Frame + iso.Lead;
                if (RdcuXferSubmit(xfer.Pipe, &xfer) == RDCU_E_FRAME) {
                    sum++;
                }
            }
        }
        sum += (RDCU_U32)RdcuDevReset(dev, RDCU_RESET_CYCLE);
    }

    /* The xHCI part (0.18; record 0065): the handles' records and back, and
       an isochronous transfer whose host names its words for the packets'
       USBD statuses */
    {
        RDCU_XHCI_XFER wrapped;
        RDCU_U32 words[2];

        sum += RdcuXhciCore(ctl) != RDCU_NULL ? 1UL : 0UL;
        sum += RdcuXhciDevHandle(RdcuXhciDev(dev)) == dev ? 1UL : 0UL;
        sum += RdcuXhciPipeHandle(RdcuXhciPipe(pipe)) == pipe ? 1UL : 0UL;
        wrapped.Xfer = xfer;
        wrapped.Xfer.Packets = packets;
        wrapped.Xfer.PacketCount = 2;
        wrapped.Xfer.StartPolicy = RDCU_ISO_ASAP;
        wrapped.Xfer.Flags |= RDCU_XFER_XHCI_USBD;
        wrapped.Usbd = words;
        sum += (RDCU_U32)RdcuXferSubmit(pipe, &wrapped.Xfer);
    }

    sum += (RDCU_U32)RdcuCtlSnapshot(ctl, data, sizeof(data), &bytes);
    sum += (RDCU_U32)bytes;
    sum += (RDCU_U32)RdcuLogRead(text, sizeof(text), RDCU_LOG_TEXT_OLDEST);
    sum += (RDCU_U32)RdcuLogSetup(ring, sizeof(ring));
    RdcuLogPut("line\n");
    cursor.Kind = RDCU_LOG_KIND_TEXT;
    cursor.Instance = 0;
    cursor.Epoch = 0;
    cursor.Next = 0;
    ask.Size = (RDCU_U32)sizeof(ask);
    ask.Version = RDCU_LOG_ASK_VERSION;
    ask.Mode = RDCU_LOG_FROM_CURSORS;
    ask.CtlCount = 1;
    ask.Ctls = &ctl;
    ask.Instances = &got;
    ask.Cursors = &cursor;
    ask.CursorCount = 1;
    sum += (RDCU_U32)RdcuLogExport(&ask, data, sizeof(data), &bytes);
    sum += (RDCU_U32)RdcuLogClear(&ctl, 1, RDCU_LOG_CLEAR_TEXT | RDCU_LOG_CLEAR_NOTES);
    sum += RdcuSvcIrqSync(host, DummyIrqFn, host);

    RdcuSvcWaitCancel(host, RDCU_CANCEL_STOPPING);
    sum += RdcuCtlWork(ctl, &notBefore);
    sum += RdcuCtlShutdown(ctl);
    sum += RdcuCtlHalt(ctl);
    sum += RdcuCtlStop(ctl, RDCU_FALSE);
    RdcuCtlClose(ctl);
    RdcuCtlRelease(ctl);
    sum += (RDCU_U32)RdcuCtlBiosReturn(ctl, &outcome) + outcome;
    sum += (RDCU_U32)RdcuCtlBiosRecord(ctl, &firmware);
    RdcuCtlDestroy(ctl);
    return sum;
}

/* Every service's address, so that a missing definition or a definition
   of another type stops the compile here as well as at the call. */
typedef void (*ANY_FN)(void);

const ANY_FN ContractHostServices[] = {
    (ANY_FN)RdcuSvcMemAlloc, (ANY_FN)RdcuSvcMemFree, (ANY_FN)RdcuSvcDmaAlloc,
    (ANY_FN)RdcuSvcDmaFree, (ANY_FN)RdcuSvcDmaKeep, (ANY_FN)RdcuSvcBusMasterOff,
    (ANY_FN)RdcuSvcCtlLock, (ANY_FN)RdcuSvcCtlUnlock, (ANY_FN)RdcuSvcPollLock,
    (ANY_FN)RdcuSvcPollUnlock, (ANY_FN)RdcuSvcStageLock, (ANY_FN)RdcuSvcStageUnlock,
    (ANY_FN)RdcuSvcTimerLock, (ANY_FN)RdcuSvcTimerUnlock,
    (ANY_FN)RdcuSvcSerialHold, (ANY_FN)RdcuSvcSerialUnhold,
    (ANY_FN)RdcuSvcAtomicAdd, (ANY_FN)RdcuSvcAtomicXchg,
    (ANY_FN)RdcuSvcIrqSync, (ANY_FN)RdcuSvcDeliveryPolled,
    (ANY_FN)RdcuSvcStall, (ANY_FN)RdcuSvcSleep, (ANY_FN)RdcuSvcClockMs,
    (ANY_FN)RdcuSvcClockFine, (ANY_FN)RdcuSvcClockUnits,
    (ANY_FN)RdcuSvcRetryFacts,
    (ANY_FN)RdcuSvcKick, (ANY_FN)RdcuSvcWakeWork, (ANY_FN)RdcuSvcDeferAt,
    (ANY_FN)RdcuSvcTickWant,
    (ANY_FN)RdcuSvcEventInit, (ANY_FN)RdcuSvcEventSet, (ANY_FN)RdcuSvcEventReset,
    (ANY_FN)RdcuSvcEventWait, (ANY_FN)RdcuSvcWaitCancel, (ANY_FN)RdcuSvcWaitCancelled,
    (ANY_FN)RdcuSvcPciRead, (ANY_FN)RdcuSvcPciWrite, (ANY_FN)RdcuSvcPciReadAt,
    (ANY_FN)RdcuSvcPciWriteAt,
    (ANY_FN)RdcuSvcPhysMap, (ANY_FN)RdcuSvcPhysUnmap,
    (ANY_FN)RdcuSvcXbufMap, (ANY_FN)RdcuSvcXbufUnmap,
    (ANY_FN)RdcuSvcConfigPut, (ANY_FN)RdcuSvcConfigGet,
    (ANY_FN)RdcuSvcReportFailed,
    (ANY_FN)RdcuSvcXferKept, (ANY_FN)RdcuSvcKeptDone, (ANY_FN)RdcuSvcCtlStep,
    (ANY_FN)RdcuSvcDevPresent, (ANY_FN)RdcuSvcDevAbsent, (ANY_FN)RdcuSvcDevAbsentDone,
    (ANY_FN)RdcuSvcDevClientState,
    (ANY_FN)RdcuSvcDevRequestsIdle, (ANY_FN)RdcuSvcDevRefunction, (ANY_FN)RdcuSvcDevDormantAll,
    (ANY_FN)RdcuSvcDevResetBegin, (ANY_FN)RdcuSvcDevResetRestore,
    (ANY_FN)RdcuSvcDevResetEnd,
    (ANY_FN)RdcuSvcLogLine,
#if !defined(RDCU_REG_INLINE)
    (ANY_FN)RdcuSvcRegRead8, (ANY_FN)RdcuSvcRegRead16, (ANY_FN)RdcuSvcRegRead32,
    (ANY_FN)RdcuSvcRegWrite8, (ANY_FN)RdcuSvcRegWrite16, (ANY_FN)RdcuSvcRegWrite32,
#endif
    (ANY_FN)RdcuSvcIoIn8, (ANY_FN)RdcuSvcIoIn16, (ANY_FN)RdcuSvcIoIn32,
    (ANY_FN)RdcuSvcIoOut8, (ANY_FN)RdcuSvcIoOut16, (ANY_FN)RdcuSvcIoOut32
};

/* Every entry of the connection manager's part, called with the types it
   declares. */
RDCU_U32 ContractHostTbt(RDCU_HOST *host, const RDCU_TBT_START *start,
                         RDCU_TBT_CARRY *carry)
{
    RDCU_TBT *tbt;
    RDCU_TBT_NEEDS needs;
    RDCU_TBT_STARTED started;
    RDCU_TBT_ACTION action;
    RDCU_STATUS status;
    RDCU_U32 not_before;
    RDCU_U32 sum;

    sum = 0;
    if (RdcuTbtCreate(host, &tbt, &needs) != RDCU_OK)
        return sum;
    sum += needs.WorkStackBytes + needs.LongestRunUs + needs.StoppingRunUs;
    if (RdcuTbtAsk(tbt, RDCU_TBT_ASK_START, start) == RDCU_OK)
        sum += RdcuTbtWork(tbt, &not_before) + not_before;
    if (RdcuTbtEnded(tbt, RDCU_TBT_ASK_START, &status, &started))
        sum += started.Kind + (RDCU_U32)status;
    while (RdcuTbtNextAction(tbt, &action))
        sum += action.Kind + action.Port;
    if (RdcuTbtAsk(tbt, RDCU_TBT_ASK_STOP, RDCU_NULL) == RDCU_OK)
        sum += RdcuTbtWork(tbt, &not_before);
    if (RdcuTbtCarry(tbt, carry) == RDCU_OK)
        sum += carry->Word[0];
    if (RdcuTbtDestroy(tbt) != RDCU_OK)
        sum++;
    return sum;
}

/* Every entry of the hot plug's part, called with the types it declares. */
RDCU_U32 ContractHostPciHp(RDCU_HOST *host, const RDCU_PCIHP_GRANT *grant)
{
    RDCU_PCIHP *hp;
    RDCU_PCIHP_NEEDS needs;
    RDCU_PCIHP_EVENT event;
    RDCU_U32 refused;
    RDCU_U32 not_before;
    RDCU_U32 sum;

    sum = 0;
    if (RdcuPciHpCreate(host, grant, &hp, &needs, &refused) != RDCU_OK)
        return refused;
    sum += needs.WorkStackBytes;
    sum += RdcuPciHpWork(hp, &not_before) + not_before;
    while (RdcuPciHpEvent(hp, &event))
        sum += event.Kind + event.Location + event.Generation + (RDCU_U32)event.Start;
    sum += (RDCU_U32)RdcuPciHpKick(hp, RDCU_PCIHP_LOC(0, 1, 0));
    sum += (RDCU_U32)RdcuPciHpClaim(hp, RDCU_PCIHP_LOC(1, 0, 0), 1);
    sum += (RDCU_U32)RdcuPciHpStopped(hp, RDCU_PCIHP_LOC(1, 0, 0), 1);
    sum += (RDCU_U32)RdcuPciHpStopRefused(hp, RDCU_PCIHP_LOC(1, 0, 0), 1,
                                          RDCU_PCIHP_STOP_UNWRITTEN);
    if (RdcuPciHpDestroy(hp) != RDCU_OK)
        sum++;
    return sum;
}

#if defined(RDCU_REG_INLINE)
/* The inline accessors, used once each. */
RDCU_U32 ContractHostRegs(volatile void *base)
{
    RdcuSvcRegWrite8(base, 0, 1);
    RdcuSvcRegWrite16(base, 2, 2);
    RdcuSvcRegWrite32(base, 4, 3);
    return RdcuSvcRegRead8(base, 0) + RdcuSvcRegRead16(base, 2) +
           RdcuSvcRegRead32(base, 4);
}
#endif

/* Synthetic retry clock; context: any, no lock acquired. */
RDCU_U32 RdcuSvcClockUnits(void) { return 0; }
/* Retry disabled model; context: work/deferred, controller lock held. */
void RdcuSvcRetryFacts(RDCU_HOST *host, RDCU_RETRY_FACTS *out)
{
    (void)host;
    out->MessageLost = 0;
    out->MessageBarred = 0;
    out->MessageQueryReleased = 0;
    out->MessageRemoval = 0;
    out->Powered = 0;
    out->SuspendedWhilePowered = 0;
    out->Started = 0;
    out->WindowLive = 0;
    out->LifetimeAdmitted = 0;
}
