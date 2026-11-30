/*
 * xhci_list.h - the doubly linked list link the records of the bus
 * driver's transfer layer chain themselves with (a pipe's records waiting
 * for it, the map queue, the staging queues, the done list), for the core
 * built where no kit supplies one (record 0006; rdc-usb-windows's note on
 * the executor's move, section 12.3). A list link is a plain structure of
 * two pointers, not an operating system's object: on a driver build the
 * kit's LIST_ENTRY and its operations are used as they are; on a host
 * build (XHCI_HOST_TEST) and on a host with no kit, this file gives the
 * same names with the kit's layout and meaning, so that moved code keeps
 * its text. Written new.
 *
 * The operations as the kit gives them: a list's head is a LIST_ENTRY
 * whose two pointers name itself when the list is empty; an entry is
 * inserted before the head (at the tail) or after it (at the head), and
 * removed by joining its neighbours. Context: any; the caller holds the
 * lock that guards the list.
 */

#ifndef XHCI_LIST_H
#define XHCI_LIST_H

#include "xhci_types.h"

#if !defined(_NTDEF_)

typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

#define CONTAINING_RECORD(address, type, field) \
    ((type *)((PUCHAR)(address) - (ULONG_PTR)(&((type *)0)->field)))

#endif

#if !defined(_NTDDK_) && !defined(_WDMDDK_)

/* Watcom reports unused non-inline static functions in headers. */
#if defined(__WATCOMC__)
#define XHCI_LIST_INLINE static __inline
#else
#define XHCI_LIST_INLINE static
#endif

XHCI_LIST_INLINE void InitializeListHead(PLIST_ENTRY head)
{
    head->Flink = head;
    head->Blink = head;
}

XHCI_LIST_INLINE int IsListEmpty(const LIST_ENTRY *head)
{
    return head->Flink == head;
}

XHCI_LIST_INLINE int RemoveEntryList(PLIST_ENTRY entry)
{
    PLIST_ENTRY next;
    PLIST_ENTRY prev;

    next = entry->Flink;
    prev = entry->Blink;
    prev->Flink = next;
    next->Blink = prev;
    return next == prev;
}

XHCI_LIST_INLINE PLIST_ENTRY RemoveHeadList(PLIST_ENTRY head)
{
    PLIST_ENTRY entry;

    entry = head->Flink;
    (void)RemoveEntryList(entry);
    return entry;
}

XHCI_LIST_INLINE void InsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry)
{
    PLIST_ENTRY prev;

    prev = head->Blink;
    entry->Flink = head;
    entry->Blink = prev;
    prev->Flink = entry;
    head->Blink = entry;
}

XHCI_LIST_INLINE void InsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry)
{
    PLIST_ENTRY next;

    next = head->Flink;
    entry->Flink = next;
    entry->Blink = head;
    next->Blink = entry;
    head->Flink = entry;
}

#undef XHCI_LIST_INLINE

#endif /* no kit's list operations */

#endif
