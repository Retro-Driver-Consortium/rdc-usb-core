/*
 * rdcustream.h - what bulk streams mean, as the cores state it to every
 * host (design record 0027; rdc-usb-windows's design record 0011, section
 * 5.6, where the maintainers split the streams header: "Split as [an
 * independent review] says (Recommended)", that repository's roadmap
 * question 123).
 *
 * MEANINGS ONLY. This file carries the limits, the client's declaration,
 * the controller's restriction, the per-endpoint acknowledgment, the
 * reasons a stream operation is refused, and the guarantees of cancel,
 * reset and the lifetime of a stream's identity, in the core's own types
 * and names. It carries no request code of any operating system, no
 * signature, no version of a host's request, no request structure and no
 * host's handle: each host carries those in its own interface and maps
 * them to the names below, one row for each flag and reason, tested in
 * both directions (rdc-usb-windows: src/include/rdcu_streams.h and
 * tests/host/test_streams_map.c). The values below are the core's; a host
 * never passes them through to its clients as its own.
 *
 * UNSTABLE, as rdcuhost.h: version 0.x of the contract. A new header beside
 * rdcuhost.h, whose version it does not change; it includes rdcuhost.h
 * for the types and nothing else.
 *
 * THE MODEL (xHCI 1.2c section 4.12; primary streams only). A stream
 * endpoint is a SuperSpeed bulk endpoint whose streams are open. Each
 * stream has an identity of its own, the Stream ID from
 * RDCU_STREAM_ID_FIRST up, which the host hands its client as it hands any
 * route to an endpoint; Stream ID 0 is reserved (xHCI 1.2c 4.12 and
 * 6.2.4), so an endpoint with streams open has no stream 0. "The endpoint
 * itself" below is the endpoint's own route, as it was before its streams
 * were opened; "a stream" is one stream's.
 *
 * THE GUARANTEES, on an endpoint with streams open. Each is a meaning a
 * host's request carries; the host chooses the request.
 *   G1  A transfer on a stream is queued on that stream's ring and the
 *       doorbell is rung with its Stream ID.
 *   G2  A transfer on the endpoint itself is refused
 *       (RDCU_STREAM_R_NOT_ENDPOINT): there is no stream 0.
 *   G3  A cancel of one stream ends that stream's transfers as cancelled;
 *       the other streams run on (but G10), and every stream stays open
 *       and every identity valid.
 *   G4  A cancel of the endpoint itself ends every stream's transfers as
 *       cancelled; the streams stay open and every identity valid. No
 *       Configure Endpoint is sent and no CLEAR_FEATURE.
 *   G5  A reset of the endpoint, asked on the endpoint itself or on any
 *       stream, is the whole endpoint's: every stream's transfers end as
 *       cancelled, the endpoint is reset on both sides (CLEAR_FEATURE
 *       (ENDPOINT_HALT) to the device, USB 3.2 9.4.1), and the streams stay
 *       open, every identity valid.
 *   G6  A close of the streams ends every stream's transfers as cancelled
 *       and closes them: every stream's identity goes invalid and the
 *       endpoint is an ordinary bulk endpoint again. On an endpoint that
 *       carried data the device is sent CLEAR_FEATURE(ENDPOINT_HALT)
 *       first; if it refuses, the close fails and the streams stay open.
 *   G7  A reset of the device (the port reset a host makes for its client)
 *       restores the device with its streams open and every identity
 *       valid; what was in flight ends as cancelled.
 *   G8  A change of configuration, a change of the endpoint's interface
 *       setting, or the device's removal closes the endpoint and its
 *       streams with it; every identity goes invalid.
 *   G9  An open of streams first cancels what is pending on the endpoint
 *       itself. An open on a controller or endpoint without streams is
 *       refused with the reason saying which, and the endpoint is left as
 *       it was.
 *   G10 On an endpoint acknowledged (RDCU_STREAM_EP_ACKNOWLEDGED): a
 *       cancel that takes a transfer off a stream holds the whole endpoint,
 *       no doorbell rung for it, until the client's reset of the endpoint
 *       (G5) or of the device (G7); and the core sends no Set TR Dequeue
 *       Pointer command naming a stream of it (xHCI 1.2c 4.6.10). An
 *       endpoint not acknowledged keeps G3 on every controller.
 *
 * Contexts: these are constants; the functions that use them state their
 * own.
 *
 * C89, ASCII. Builds with the toolchains of rdcuhost.h (tests/compile,
 * build-contract.ps1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef RDCUSTREAM_H
#define RDCUSTREAM_H

#include "rdcuhost.h"

/* ------------------------------------------------------------------ */
/* The counts                                                          */
/* ------------------------------------------------------------------ */

/* The first Stream ID; 0 is reserved (xHCI 1.2c 4.12, 6.2.4). */
#define RDCU_STREAM_ID_FIRST        1UL

/* The streams one endpoint is given, at most: Stream IDs 1 to 31. The
   IMPLEMENTATION LIMIT of the cores as they stand (it bounds the memory a
   stream endpoint costs: a 32-entry array, one ring per stream), not a
   contract: neither the controller nor the device sets it, and a later
   core may raise it. A host does not build it into what its clients see;
   it reports the count below. */
#define RDCU_STREAM_LIMIT           31UL

/* The count an endpoint is allowed is the smallest of:
     - the controller's: its Primary Stream Array's entries,
       2^(MaxPSASize+1) (xHCI 1.2c 5.3.6, HCCPARAMS1 bits 15:12), less the
       reserved entry 0; none when MaxPSASize is 0;
     - the endpoint's: 2^MaxStreams from its SuperSpeed Endpoint Companion
       descriptor (USB 3.2 9.6.7, bmAttributes bits 4:0 of a bulk
       endpoint); none when MaxStreams is 0 or no companion follows;
     - RDCU_STREAM_LIMIT.
   What a client asks for is granted when it is within that count; what a
   host does with an ask beyond it (refuse it, or grant the count) is the
   host's request's rule, not a meaning of the core. */

/* ------------------------------------------------------------------ */
/* The client's declaration (in) and the core's answer (out)           */
/* ------------------------------------------------------------------ */

/* Two words, each its own type, never or-ed together: a declaration is
   what the client tells the core about one endpoint before its streams are
   opened; an answer is what the core tells the client. */
typedef RDCU_U32 RDCU_STREAM_DECL;
typedef RDCU_U32 RDCU_STREAM_ANSWER;

/* The client runs the stream recovery itself (a reset of the endpoint or
   of the device), since it alone knows whether a task on the device has
   ended. Declared per endpoint; it holds for every later open of that
   endpoint's streams until the client declares again or the endpoint
   closes (G8). */
#define RDCU_STREAM_CLIENT_RECOVERS 0x00000001UL
#define RDCU_STREAM_DECL_KNOWN      0x00000001UL    /* every bit above */

/* The controller's restriction: on this controller a Set TR Dequeue
   Pointer for one stream leaves the positions of the endpoint's other
   streams untrustworthy, so this controller would acknowledge a client
   that declares RDCU_STREAM_CLIENT_RECOVERS. A fact of the controller,
   answered whatever the client declared; reading it binds nothing. */
#define RDCU_STREAM_HC_RESTRICTED   0x00000001UL

/* This endpoint is held to G10, as the open of its streams decided: the
   controller is restricted, the client declared, and the open succeeded.
   Answered per endpoint, never derived by a host from the bit above (a
   restricted controller acknowledges only an endpoint whose client
   declared), and never set on an endpoint without streams open. */
#define RDCU_STREAM_EP_ACKNOWLEDGED 0x00000002UL

#define RDCU_STREAM_ANSWER_KNOWN    0x00000003UL    /* every bit above */

/* ------------------------------------------------------------------ */
/* Why a stream operation is refused                                   */
/* ------------------------------------------------------------------ */

typedef RDCU_U32 RDCU_STREAM_REASON;

#define RDCU_STREAM_R_NONE          0UL /* not refused */
#define RDCU_STREAM_R_NO_HC         1UL /* the controller has no streams
                                           (MaxPSASize 0) */
#define RDCU_STREAM_R_NO_EP         2UL /* not a SuperSpeed bulk endpoint
                                           with MaxStreams above 0 */
#define RDCU_STREAM_R_NOT_ENDPOINT  3UL /* not an open endpoint of this
                                           device, or a stream where the
                                           endpoint itself is needed (G2) */
#define RDCU_STREAM_R_BAD_REQUEST   4UL /* a count of 0 or above
                                           RDCU_STREAM_LIMIT, or an
                                           operation the core does not
                                           know */
#define RDCU_STREAM_R_ALREADY_OPEN  5UL /* streams open where none may be */
#define RDCU_STREAM_R_NOT_OPEN      6UL /* no streams open where they must
                                           be */
#define RDCU_STREAM_R_NO_RESOURCES  7UL /* memory, or the controller's
                                           Resource Error */
#define RDCU_STREAM_R_FAILED        8UL /* a command or the device failed,
                                           or the device left */
#define RDCU_STREAM_R_COUNT         9UL /* the number of reasons above */

#endif /* RDCUSTREAM_H */
