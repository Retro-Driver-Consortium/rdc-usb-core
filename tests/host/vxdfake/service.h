/* Service clock qualification fixtures for record 0115.
   Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#ifndef VXDFAKE_SERVICE_H
#define VXDFAKE_SERVICE_H

static volatile u32 service_interrupt_depth;
static volatile u32 service_irq0_serviced;
static int service_irq0_auto;

/* Fake IF enabled at an eligible IRQ0 service point. Tests can suppress
   the automatic update and inject service explicitly. */
static void service_irq0_observe(void)
{
    if (service_irq0_auto)
        service_irq0_serviced = fake_mod32(fake_serviced_ticks());
}

/* Fake IF-enabled pump/control. Report modeled timer service. */
static int service_evidence(void *context, RDCV_CLOCK_EVIDENCE *sample)
{
    double now = fake_reference_us();
    double period = fake_period_us();
    double ticks = now / period;
    u32 high = (u32)(ticks / 4294967296.0);
    u32 low = fake_mod32(ticks);
    (void)context;
    sample->Flags = fake_service_flags;
    if (fake_irq0_req) sample->Flags &= ~RDCV_CLOCK_IRQ0_VERIFIED;
    sample->ServiceGeneration = fake_service_generation;
    sample->ServicedTicks[0] = low - fake_service_missed;
    sample->ServicedTicks[1] = high - (low < fake_service_missed);
    sample->PhaseUs = (u32)(now - (high * 4294967296.0 + low) * period);
    sample->PhaseUncertaintyUs = fake_service_skew;
    return fake_service_proof;
}

/* Fake any context. Independent extended elapsed epoch. */
static int service_stop_reference(void *context, u32 us[2])
{
    (void)context;
    us[0] = fake_us;
    us[1] = (u32)(fake_reference_base / 4294967296.0);
    return 1;
}

/* Fake any context. Primary elapsed witness, with injected loss of proof. */
static int service_reference(void *context, u32 us[2])
{
    return service_stop_reference(context, us) && fake_service_continuity;
}

/* Fake any context. A proved delay from the independent test scheduler. */
static void service_stall(void *context, u32 us)
{
    (void)context;
    fake_advance(us);
}

/* Any IF, IRQ depth or contract lock. Most suites only need the default sink. */
static void service_stop_request(u32 generation, u32 reason)
{
    (void)generation;
    (void)reason;
}

/* Fake IF-enabled control. Populate the model's exact configuration. */

static void service_profile(RDCV_CLOCK_PROFILE *p, u32 version)
{
    memset(p, 0, sizeof(*p));
    th.period_ms = 2;
    th.host_size = sizeof(th);
    th.stop_request = service_stop_request;
    p->Version = RDCV_CLOCK_VERSION;
    p->Size = sizeof(*p);
    p->VmmVersion = fake_ver = version;
    p->Configuration = 1;
    p->CpuLeg = RDCV_CLOCK_CPU_EMULATED;
    p->CpuProof = 1;
    p->ReferenceErrorUs = 1;
    p->StallOverheadUs = 10;
    p->StopRead = service_stop_reference;
    p->StallPiece = service_stall;
    p->PitReload = fake_service_reload = 1193;
    fake_pic_mask = 0;
    fake_if_tsc_hook = NULL;
    fake_pic_read_us = fake_cli_step_us = fake_restore_step_us = 0;
    service_irq0_auto = 1;
    service_irq0_serviced = 0;
    fake_before_cli = fake_serve_now;
    fake_irq0_service = service_irq0_observe;
    p->Irq0Serviced = &service_irq0_serviced;
    p->Irq0Advance = 1;
    p->SystemTimeIncrement = 1;
    p->SystemTimeCarryDen = 1;
    p->TimerProof = p->BiosHandoff = p->SmiBounded = p->Continuity = 1;
    service_interrupt_depth = 0;
    p->InterruptDepth = &service_interrupt_depth;
    p->TransientPpm = version == 0x0300 ? 2000 : 5000;
    p->DeviationPpm = 5000;
    p->MeasurementPpm = 100;
    p->AnchorErrorUs = 10;
    p->PresentationErrorUs = 1500;
    p->MinWindowUs = version == 0x0300 ? 1000000 : 100000;
    p->MaxUncheckedUs = version == 0x0300 ? 1500000 : 240000;
    p->MaxCatchupUs = version == 0x0300 ? 15000 : 150000;
    p->MaxSampleGapUs = p->MaxUncheckedUs;
    p->MaxAnchorUs = version == 0x0300 ? 20000 : 0;
    p->ConvergenceUs = 3000;
    p->IrqLatencyUs = 100;
    p->DiagnosticHoldUs = 120000;
    p->StopReserveUs = 10000;
    p->TimeoutLateUs = 500;
    p->DispatchUs = 200;
    p->StopRequestUs = 100;
    p->DosStopCapUs = 2000;
    p->ContainUs = 40;
    p->VpicdEntryUs = 20;
    p->VpicdExitUs = 20;
    p->ForeignUs = 30;
    p->IrqArrivals = 1;
    p->IrqDepth = 1;
    p->MapUs = 60;
    p->ArmSetupUs = 100;
    p->TscReadUs = 1;
    p->EdgeUs = 2;
    p->StopSegmentUs = 1900;
    p->ForeignRateUs = 15;
    p->Irq0ServiceUs = 10;
    p->TickMs = 1;
    p->CallbackUs = th.callback_us;
    p->BoundaryUs = th.boundary_us;
    p->TailFixedUs = 20;
    p->TailSlotUs = 5;
    p->PumpTailUs = 75;
    p->InventoryCount = p->ActualCount = 1;
    p->Inventory[0].Controller = 1;
    p->Inventory[0].DeliveryMode = 1;
    p->SetLockUs = 500;
    p->Inventory[0].LockUs = p->SetLockUs - p->BoundaryUs;
    p->SetIfOffUs = 600;
    p->Inventory[0].IfOffUs = p->SetIfOffUs - p->BoundaryUs;
    p->Inventory[0].PciVendor = 0x8086;
    p->Inventory[0].PciDevice = 0x1234;
    p->Inventory[0].PciClass = 0x0C0300UL;
    p->Actual[0] = p->Inventory[0];
    fake_nfn = 1;
    fake_fn[0].bus = fake_fn[0].dev = fake_fn[0].fn = 0;
    fake_fn[0].cfg[0] = 0x12348086UL;
    fake_fn[0].cfg[1] = 0;
    fake_fn[0].cfg[2] = 0x0C030001UL;
    fake_fn[0].cfg[3] = 0;
    p->Evidence = service_evidence;
    p->ContinuityRead = service_reference;
    fake_service_proof = fake_service_continuity = fake_tsc_present = 1;
    fake_service_flags = RDCV_CLOCK_IRQ0_VERIFIED;
    fake_service_skew = 2;
    fake_read_us = fake_tsc_read_us = 1;
    fake_rt_limit = 6000000;
}

/* Choose the record's production source rules in a service clock fixture. */
#define service_tsc_select(p) do {                                     \
    (p)->WitnessSource = (p)->StallSource = RDCV_SOURCE_TSC;            \
    (p)->StopRead = NULL;                                             \
    (p)->StallPiece = NULL;                                           \
    (p)->StopReserveUs = 13000;                                       \
    (p)->DosStopCapUs = 6500;                                         \
} while (0)

#define service_admit(p) (rdcv_clock_qualify(&(p)) == RDCV_OK)
#define service_limits(limits) (memset(&(limits), 0, sizeof(limits)),       \
    (limits).Version = RDCV_CLOCK_VERSION, (limits).Size = sizeof(limits),  \
    rdcv_clock_get_limits(&(limits)) == RDCV_OK)
#define service_read(elapsed) (memset(&(elapsed), 0, sizeof(elapsed)),     \
    rdcv_elapsed_read(&(elapsed)) == RDCV_OK)
#define service_fine(e) ((double)(e).ClockFine[1] * 4294967296.0 + (e).ClockFine[0])

#endif
