# xHCI Gone port withdrawal tickets (record 0114)

Host-only checks for [record 0114](../design/0114-xhci-gone-port-ticket-repoll.md),
release 2 task 4.14. The suites used scripted controller and host responses.
No guest or hardware run was made.

## The cases

| Suite | Cases | Checks passed per run |
|---|---|---:|
| `test_xhci_adapt` | Start clears a stale removal policy before settings. Contract-only start and restart enable the sweep, and the part-host model keeps it disabled. Powered work returns IDLE and reaches enumeration on the advertised 100 ms schedule without requesting a wake or timer. Stopped work does not reach enumeration. Zero from absence requires no completion query. | 2330 |
| `test_x98_enumport` | A pending root ticket holds the port in Gone. A fresh device is reset and presented once when it connects after completion, when its connect change was acknowledged while Gone, and when it connects on the completion pass. With polling disabled, a removal indication settles the root wait. Later passes do not query a retired ticket. | 162 |
| `test_xhci_enumctl` | The same three connect timings lead to one downstream reset and fresh presentation. A draining hub stays retained after the upstream ticket retires and only its upstream port is inspected once the last child settles. A stuck ticket gets one query per eligible pass while another port makes progress. | 83521 |

The root-port suite checks that ticket queries run with the controller lock
released. The enumeration checks also cover completion during stop, a wait
surviving restart, detach clearing waits, and work before root-hub start or
without scratch, power or a running controller. The recovery pass settles a
completed wait before the invalidation-wide inspection. The part-host
model still settles a live hub on a removal indication and leaves a
serial-only root wait to its own indication. An idle pass with no waits
makes no completion query or port inspection.

The enumeration suite's hub-free fake checks that the caller settles waits
on served downstream ports before freeing the draining hub. The hub-control
suite (`test_xhci_hubctl`) calls the real `HcdHubFree` with both wait fields seeded
on every backing port, verifies that free clears both fields, and starts a
new hub in the same slot through `HcdHubStart`.

## The runs and warnings

The host runner rebuilt and ran the three suites with both configured
host compilers. All six suite executions exited zero, with zero build
warnings in each. The table gives total suite check counts for each
compiler run.
The hub-control suite also passed on both compilers with zero build warnings.
