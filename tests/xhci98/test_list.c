/*
 * test_list.c - the list link of xhci_list.h, as a host build with no kit
 * gets it: insertion at either end, removal of an entry and of the head's
 * first, emptiness, and CONTAINING_RECORD back to a record. Written new for
 * the records' split of rdc-usb-windows's note on the executor's move,
 * section 12.3.
 */

#include <stdio.h>
#include "xhci_list.h"
#define XHCI_TEST_CHECK_ONLY
#include "test_harness.h"

typedef struct _TEST_REC {
    ULONG Tag;
    LIST_ENTRY Link;
} TEST_REC;

static void test_list_order(void)
{
    LIST_ENTRY head;
    TEST_REC a, b, c;
    PLIST_ENTRY e;

    a.Tag = 1;
    b.Tag = 2;
    c.Tag = 3;
    InitializeListHead(&head);
    CHECK(IsListEmpty(&head), "a list made empty is empty");
    InsertTailList(&head, &a.Link);
    InsertTailList(&head, &b.Link);
    InsertHeadList(&head, &c.Link);
    CHECK(!IsListEmpty(&head), "a list with entries is not empty");
    CHECK(head.Flink == &c.Link, "the entry inserted at the head is first");
    CHECK(head.Blink == &b.Link, "the last inserted at the tail is last");
    CHECK(c.Link.Flink == &a.Link && a.Link.Blink == &c.Link,
          "the order is head, then the tail's in their order");
    e = RemoveHeadList(&head);
    CHECK(CONTAINING_RECORD(e, TEST_REC, Link)->Tag == 3,
          "the head's first comes back as its record");
    CHECK(!RemoveEntryList(&b.Link), "removing one of two leaves the list not empty");
    CHECK(head.Flink == &a.Link && head.Blink == &a.Link, "the one left is linked both ways");
    CHECK(RemoveEntryList(&a.Link), "removing the last says the list is empty");
    CHECK(IsListEmpty(&head), "and it is");
}

int main(void)
{
    test_list_order();
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures;
}
