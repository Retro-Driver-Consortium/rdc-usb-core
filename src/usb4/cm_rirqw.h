/*
 * cm_rirqw.h - the ring interrupt word of the connection manager's query
 * answer: how the interrupt of the host interface's rings is delivered, why
 * it is polled and the message's number, as tier A's cm_rirq.c encodes it
 * and its suite decodes it (design record 0051, section 3). Made from the
 * word's block of xHCI98's src/cm/cm_query.h (lines 155 to 189 in the
 * xHCI98 3.6.0.0 snapshot) by scripts/arrival/cm-ranges.json;
 * the rest of cm_query.h, the tools' answer layouts, is rdc-usb-windows's.
 * A unit that includes this file and cm_query.h sees the same definitions
 * twice, a benign redefinition; a value that came to differ would be one
 * the compiler reports.
 *
 * C89, ASCII.
 */

#ifndef CM_RIRQW_H
#define CM_RIRQW_H

/* CM_Q_RM_IRQ: how 7:0 (cm_qnet.h's CM_QN_KIND_*: 0 polled, 1 the line,
 * 2 a message, 3 the line, value 2 yielding to the USB controllers' mode
 * 4); why it is polled 15:8 (CM_Q_IRQ_WHY_*, 0 while it is on); the
 * message's number 23:16 - the vector, or with CM_Q_IRQ_IS_IRQ the ISA
 * IRQ claimed for it (2000 and XP); CM_Q_IRQ_PRESENT in every word of a
 * driver that fills it. */
#define CM_Q_IRQ_PRESENT        0x80000000UL
#define CM_Q_IRQ_IS_IRQ         0x01000000UL
#define CM_Q_IRQ_KIND(w)        ((w) & 0xFFUL)
#define CM_Q_IRQ_WHY(w)         (((w) >> 8) & 0xFFUL)
#define CM_Q_IRQ_NUMBER(w)      (((w) >> 16) & 0xFFUL)

#define CM_Q_IRQ_WHY_NONE       0UL     /* on, or nothing known            */
#define CM_Q_IRQ_WHY_OFF        1UL     /* the value is 0                  */
#define CM_Q_IRQ_WHY_VALUE      2UL     /* the value was refused           */
#define CM_Q_IRQ_WHY_NO_LINE_9X 3UL     /* 98 SE / ME: no line             */
#define CM_Q_IRQ_WHY_NO_LINE    4UL     /* Windows gave it no interrupt    */
#define CM_Q_IRQ_WHY_NOT_9X     5UL     /* 2 on 98 SE / ME: not available  */
#define CM_Q_IRQ_WHY_OLD        6UL     /* a version check failed          */
#define CM_Q_IRQ_WHY_NO_MSI     7UL     /* no message capability           */
#define CM_Q_IRQ_WHY_REFUSED    8UL     /* refused until the restart       */
#define CM_Q_IRQ_WHY_NO_VECTOR  9UL     /* no free vector, or ISA IRQ      */
#define CM_Q_IRQ_WHY_IN_USE     10UL    /* the message in use              */
#define CM_Q_IRQ_WHY_HANDOFF    11UL    /* MSI-X Enable not proven clear   */
#define CM_Q_IRQ_WHY_CONNECT    12UL    /* could not be connected          */
#define CM_Q_IRQ_WHY_ARM        13UL    /* the arm failed                  */
#define CM_Q_IRQ_WHY_SELFTEST   14UL    /* the self-test failed            */
#define CM_Q_IRQ_WHY_LOST       15UL    /* it stopped arriving             */
#define CM_Q_IRQ_WHY_STORM      16UL    /* it came too often               */
#define CM_Q_IRQ_WHY_BRAKED     17UL    /* the storm brake stopped it      */
#define CM_Q_IRQ_WHY_REARM      18UL    /* the re-arm after a sleep failed */
#define CM_Q_IRQ_WHY_INTX       19UL    /* Interrupt Disable found set     */
#define CM_Q_IRQ_WHY_RINGS      20UL    /* no ring to watch                */
#define CM_Q_IRQ_WHY_WAIT       21UL    /* not set up yet                  */
#define CM_Q_IRQ_WHY_TEARDOWN   22UL    /* an order down not proven silent */

#endif /* CM_RIRQW_H */
