/*
 * xhci_model.h - a model of an xHCI controller with one SuperSpeed bulk
 * streams device, for test_xhci_streams_e2e.c: the registers, the command
 * ring, the event ring, the device and stream contexts and the transfer
 * rings the core writes, read through the fake host's DMA memory. Written
 * from the xHCI 1.2 specification with its own constants, none of the
 * core's headers, so that a mistake of the core's is not the model's too.
 *
 * What it holds the core to, each a fault counted (ModelFaults): no access to
 * memory that is not a DMA block held at that moment; a command the model
 * understands, on a slot and endpoint that are enabled; Set TR Dequeue only
 * on an endpoint Stopped or in Error; no endpoint Running is dropped by a
 * Configure Endpoint, and none Running with work left at a Disable Slot. A
 * stream's transfer moves only when the
 * test says so (ModelCompleteStream), and only after a doorbell for that
 * stream since the endpoint last stopped.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef XHCI_MODEL_H
#define XHCI_MODEL_H

#include "rdcuhost.h"

#define MODEL_WINDOW        0x2000UL
#define MODEL_STREAMS       8
#define MODEL_EPS           32
#define MODEL_LOG           256

/* The command TRB types the test names. */
#define MODEL_CMD_ENABLE_SLOT   9
#define MODEL_CMD_DISABLE_SLOT  10
#define MODEL_CMD_ADDRESS       11
#define MODEL_CMD_CONFIGURE     12
#define MODEL_CMD_EVALUATE      13
#define MODEL_CMD_RESET_EP      14
#define MODEL_CMD_STOP_EP       15
#define MODEL_CMD_SET_DEQ       16
#define MODEL_CMD_RESET_DEVICE  17
#define MODEL_CMD_NOOP          23

#define MODEL_CC_SUCCESS        1
#define MODEL_CC_STOPPED        26
#define MODEL_CC_STOPPED_LENGTH 27

typedef struct {
    RDCU_U32 Type;          /* MODEL_CMD_* */
    RDCU_U32 Slot;
    RDCU_U32 Dci;
    RDCU_U32 Stream;        /* Set TR Dequeue's */
    RDCU_U32 Pointer;       /* Set TR Dequeue's */
    RDCU_U32 Code;          /* the completion posted, 0 when none */
    RDCU_U32 Array;         /* Configure Endpoint's: the stream array its
                               input context names for DCI 3, 0 none */
} MODEL_COMMAND;

extern MODEL_COMMAND ModelLog[MODEL_LOG];
extern int ModelLogCount;
extern int ModelFaults;
extern char ModelFaultText[128];
extern int ModelResets;             /* HCRST writes */
extern int ModelAborts;             /* command ring aborts */

/* The Nth command (from 1) of this type from now is taken and never
   completed, the command ring left running; 0 none. */
extern RDCU_U32 ModelHangType;
extern int ModelHangCount;
extern RDCU_U32 ModelHungPointer;   /* the TRB of the command hung */
/* The next command of this type completes with this code and changes
   nothing; 0 none. */
extern RDCU_U32 ModelRefuseType;
extern RDCU_U32 ModelRefuseCode;
/* The next CLEAR_FEATURE(ENDPOINT_HALT) is stalled, endpoint 0 halting;
   and those received. */
extern int ModelStallClear;
extern int ModelClears;
/* HCCPARAMS1.MaxPSASize, and the bulk IN companion's MaxStreams (USB 3.2,
   9.6.7); ModelInit sets 4 and 2. */
extern RDCU_U32 ModelMaxPsa;
extern RDCU_U8 ModelMaxStreams;
/* 1: an abort of the command ring is not answered either. */
extern int ModelAbortDead;

/* The stream the controller is executing when a Stop Endpoint arrives: it
   gets the Stopped transfer event. 0: none. */
extern RDCU_U32 ModelActiveStream;

/* A transfer event posted before the completion of the next Set TR
   Dequeue, so after the Stop Endpoint's: LateCode 0 none. */
extern RDCU_U32 ModelLateCode;
extern RDCU_U32 ModelLatePointer;

/* Run when a command is taken, before it acts: the test's look at memory. */
typedef void (*MODEL_COMMAND_HOOK)(const MODEL_COMMAND *command);
extern MODEL_COMMAND_HOOK ModelCommandHook;
/* Run at an HCRST, before the model forgets what the controller held. */
extern void (*ModelResetHook)(void);

void ModelInit(void);               /* power on: nothing connected */
void ModelConnect(void);            /* the device on the SuperSpeed port */
void ModelDisconnect(void);
RDCU_U32 ModelRegRead(volatile void *base, RDCU_U32 offset, int width);
void ModelRegWrite(volatile void *base, RDCU_U32 offset, int width, RDCU_U32 value);
void ModelStep(void);               /* commands and endpoint 0 work owed */
int ModelInterrupt(void);           /* the line asserted */

/* The bulk IN endpoint with streams (DCI 3), once configured. */
RDCU_U32 ModelSlot(void);
RDCU_DEVADDR ModelStreamArray(void);                /* 0 none */
RDCU_U32 ModelStreamTd(RDCU_U32 stream);            /* its next TD's TRB, 0 none */
RDCU_U32 ModelStreamDoorbells(RDCU_U32 stream);
RDCU_U32 ModelEndpointState(RDCU_U32 dci);          /* from the output context */
/* The stream's next TD moved: its data filled with `seed` on, its event
   posted; stream 0 is the ring of the endpoint with no streams. 0 when the
   controller would not execute it now. */
int ModelCompleteStream(RDCU_U32 stream, RDCU_U8 seed);
void ModelPostTransfer(RDCU_U32 pointer, RDCU_U32 code, RDCU_U32 residual,
                       RDCU_U32 dci);

#endif
