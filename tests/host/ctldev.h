/*
 * ctldev.h - the device side of a control transfer, for the host tests of
 * a control data stage in several descriptors (design record 0055, section
 * 8): test_ehci_ctlsplit.c and test_ohci_ctlsplit.c, whose controller
 * models give it one packet at a time.
 *
 * USB 2.0, section 8.5.3: a SETUP of DATA0, data packets from DATA1
 * alternating, a status packet of DATA1 in the other direction. The device
 * sends DevLen bytes on an IN (the last packet short when DevLen is not a
 * whole number of packets or is below the wLength asked for, of 0 bytes
 * when it is a whole number), takes Want bytes on an OUT, and fails the
 * data packet numbered FailAt or the status packet as asked. What the test
 * reads afterwards: that the toggles alternated across descriptors, that
 * the bytes lay one after another from Base, and how many there were.
 * Nothing is moved: only addresses are followed.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
 */

#ifndef CTLDEV_H
#define CTLDEV_H

#define DEV_OK          0
#define DEV_STALL       1
#define DEV_ERROR       2           /* no answer, or a bad one, until the controller gives up */
#define DEV_BABBLE      3           /* more than a packet */

typedef struct {
    ULONG Mps;
    ULONG Want;                     /* the data stage asked for */
    ULONG DevLen;                   /* IN: the bytes the device has */
    ULONG Base;                     /* the buffer */
    int DirIn;
    long FailAt;                    /* the data packet that fails, -1 none */
    int FailHow;
    int FailStatus;                 /* DEV_* for the status packet */
    /* what happened */
    ULONG Moved;
    ULONG Next;                     /* the address the next byte must be at */
    long Packets;
    int Toggle;                     /* the next data packet's */
    int Setups;
    int Statuses;
    int DataAfterEnd;               /* a data packet asked for after a short one */
    int BadToggle, BadAddr, BadStage;
    int Ended;                      /* a short packet, or all of it */
} CTLDEV;

static CTLDEV Cd;

static void CdArm(ULONG Mps, ULONG Base, ULONG Want, ULONG DevLen, int DirIn)
{
    memset(&Cd, 0, sizeof(Cd));
    Cd.Mps = Mps;
    Cd.Want = Want;
    Cd.DevLen = DevLen;
    Cd.Base = Base;
    Cd.DirIn = DirIn;
    Cd.FailAt = -1;
}

static void CdSetup(int Toggle, ULONG Len)
{
    if (Toggle != 0 || Len != 8 || Cd.Setups != 0) {
        Cd.BadStage++;
    }
    Cd.Setups++;
    Cd.Toggle = 1;
    Cd.Next = Cd.Base;
    Cd.Moved = 0;
    Cd.Packets = 0;
    Cd.Ended = (Cd.Want == 0);
}

/* One data packet: Room is what the descriptor still holds; *Got the bytes
   that move. DEV_*. */
static int CdData(int In, int Toggle, ULONG Room, ULONG *Got)
{
    ULONG n;

    *Got = 0;
    if (Cd.Setups != 1 || In != Cd.DirIn || Cd.Statuses != 0) {
        Cd.BadStage++;
        return DEV_STALL;
    }
    if (Cd.Ended) {
        Cd.DataAfterEnd++;
        return DEV_STALL;
    }
    if (Toggle != Cd.Toggle) {
        Cd.BadToggle++;
    }
    if (Cd.Packets == Cd.FailAt) {
        return Cd.FailHow;
    }
    if (In) {
        n = Cd.DevLen - Cd.Moved;
        if (n > Cd.Mps) {
            n = Cd.Mps;
        }
        if (n > Room) {
            return DEV_BABBLE;      /* a packet across two descriptors */
        }
        if (n < Cd.Mps || Cd.Moved + n == Cd.Want) {
            Cd.Ended = 1;
        }
    } else {
        n = (Room < Cd.Mps) ? Room : Cd.Mps;
        if (n < Cd.Mps && Cd.Moved + n != Cd.Want) {
            Cd.BadStage++;          /* a short OUT packet before the end */
        }
        if (Cd.Moved + n == Cd.Want) {
            Cd.Ended = 1;
        }
    }
    Cd.Packets++;
    Cd.Toggle ^= 1;
    Cd.Moved += n;
    *Got = n;
    return DEV_OK;
}

/* where the controller put, or took, N bytes */
static void CdAt(ULONG Addr, ULONG N)
{
    if (N == 0) {
        return;
    }
    if (Addr != Cd.Next) {
        Cd.BadAddr++;
    }
    Cd.Next = Addr + N;
}

static int CdStatus(int In, int Toggle, ULONG Len)
{
    Cd.Statuses++;
    if (Cd.Setups != 1 || Toggle != 1 || Len != 0 || In != (Cd.Want == 0 || !Cd.DirIn) ||
        !Cd.Ended || Cd.Statuses != 1) {
        Cd.BadStage++;
    }
    return Cd.FailStatus;
}

/* no rule of the bus broken */
static int CdGood(void)
{
    return Cd.Setups == 1 && Cd.BadToggle == 0 && Cd.BadAddr == 0 && Cd.BadStage == 0 && Cd.DataAfterEnd == 0;
}

#endif
