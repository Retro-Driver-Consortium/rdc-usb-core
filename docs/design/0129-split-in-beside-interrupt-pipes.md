# 0129 - A split isochronous IN beside interrupt pipes, ordered by their times

Status: agreed. The contract goes to 0.51 for one setting. It lifts most of the limit record 0126 names under "What it does not reach".

## Why

Behind a high-speed hub one keyboard is enough to refuse a stereo microphone at 48 kHz (192 bytes, 209 with overhead, two bus microframes). The keyboard's pipe is opened first and stands in microframe 0. Record 0126 lets a long IN start neither there nor in the two microframes after it, and the next is too late for the IN's own complete-splits. Windows' own driver opens this microphone.

The two microframes after it are kept free for the order of the complete-splits: the controller runs a frame's siTDs before its queue heads, so in a microframe that has a complete-split of both, the IN's would come first although its start-split came later. But the controller sends no complete-split any more once the keyboard's transaction has given its result, and a keyboard's transaction in Y0 has given it in the first of the three.

## The ways

**1. Interrupt pipes later in the frame.** The pipe is open before the microphone, so either every keyboard and mouse takes another place in advance, or a running queue head is moved. The first changes the schedule of every keyboard behind every hub, with sound or without. The second changes the masks of a queue head in use (EHCI 1.0, section 4.12.2.5, the I-bit), or takes the pipe off the schedule for two frames.

**2. The siTD's back pointer.** The IN could start in microframe 3 and end in the next frame (EHCI 1.0, section 4.12.3.3.2). But a playback stream stands in bus microframes Y3 to Y5 or Y4 and Y5 by then and is not moved either, so the bytes are mostly gone. It also needs a siTD after the last one of every run, and a part of the controller this core has never used.

**3. The IN in the interrupt pipe's microframe, sent before it.** The interrupt transaction then runs one or two microframes later than its start-split and complete-splits are for (USB 2.0, section 11.18.4, rules 2b and 3b), and two interrupt pipes can end in one microframe that did not before.

**4. The IN one or two microframes after the interrupt pipe, when that has surely ended.** Start-splits, budgets and complete-splits are those the rules ask for. No interrupt pipe is moved, changed or delayed.

Windows XP's own `usbehci.sys`, read in the emulator with playback of 576 bytes, a microphone of 392 and a keyboard and a mouse behind one hub, uses the first three together: it moves both interrupt pipes from microframe 0 to 3 when a stream opens and back when it closes, starts the feedback endpoint, the microphone and both interrupt pipes in microframe 3, the siTDs first, and gives the microphone a complete-split in the next frame's microframe 0.

No real hub was tested, with that driver or with this core.

The fourth is taken, and the third where the fourth has no place, while such a microphone is open and at no other time. Then an interrupt transaction does run later than budgeted, but within what the translator and the pipe's complete-splits allow: a translator may run it in any of the three microframes after its start-split and gives it up at the fourth (USB 2.0, sections 11.18.6 and 11.18.7, Figure 11-66), and the core's three complete-splits fetch the result of each. This departs from the letter of section 11.18.4 for one pipe. Rule 2b puts its start-split in the microframe before the one its best-case budget starts in, and rule 3b its complete-splits in the three after that. Here the budget starts one microframe later than the pipe's masks are for. Its purpose, a start-split early enough and a complete-split wherever the result can be, holds. The pipes in later microframes stay within the rule. That each ends in time is computed with worst-case times and not taken from the budget. The interrupt pipe's masks and its place in the list stay as they are here too.

## What must hold

A translator keeps a result for one microframe only, and a complete-split that finds a later result than the first frees those before it (USB 2.0, section 11.18.8, case 3). An interrupt IN that was acknowledged to the device and freed that way is lost, and its data toggle with it: a key press or release would be missing. So the order counts where two results can stand in one microframe, and only there.

`TtClear` looks at one translator in each frame slot the new pipe reaches. The latest end of what starts in bus microframe u is computed from the worst-case times of record 0022 (bit stuffing, turnaround, the hub's think time): the end of what started before or the beginning of u, whichever is later, then the isochronous pipes that start in u, then every interrupt pipe that does. From u = 1 on the translator may have begun a bulk or control transaction while it had nothing periodic to do, so the beginning of u counts with one such transaction after it, the longest there is: 8 bytes at low speed, about 122 microseconds, whatever is attached now, since a low-speed device can be connected at any time. In Y0, where the frame begins, there is none; the start of frame and its jitter count as 4 microseconds. A low-speed transaction counts 2 microseconds more than record 0022's formula, which takes the least time a hub may need to turn a port to low speed, for one behind a further full-speed hub. USB 2.0 gives no longest time for that (section 8.6.5), so this one value is an assumption and not a bound. It requires:

1. **An interrupt pipe before an isochronous IN** that starts one or two microframes later: the latest end of the first is not after the beginning of the IN's microframe.
2. **An interrupt pipe before another of a longer period** that starts one or two microframes later in the same frame: the same. The controller goes from the longer periods to the shorter (record 0021's tree), so it would ask for the second first. Within one period it goes in the order of the start-splits (record 0130, which this one needs).
3. **Every interrupt pipe** ends by the end of the third microframe from its own, Yu+2, when the translator gives it up.
4. **An IN placed by this record** ends before the bus microframe in which its last complete-split is sent begins: a complete-split fetches what stood at the end of the microframe before.

A complete-split damaged on the high-speed bus does not change this. The controller tries again at once, in the same microframe (section 11.18.4, rule 6), as long as its error count and the time left allow. When that does not succeed, the translator has dropped the result by the next microframe, in whatever order it is asked then.

Further apart than two microframes the complete-splits of the two do not meet. The bounds stay true when a pipe is closed or sends less. They hold as long as the controller sends the splits it was given: a hub's status pipe placed over the budget can also take that from it (record 0022).

## Opening

**An isochronous IN** is placed as in record 0126. Only when that refuses it, the search runs again with `TtClear` in place of the microframes kept out of for the order. The first place with room in which it holds is taken: in microframes where no interrupt pipe starts, and only when there is none, before one that does.

**The keyboard first, then the microphone** is this case. Nothing is chosen in advance and nothing is moved.

**`RdcUsbIsoBeforeInterrupt`** turns the third way off: with 0 such a microphone is refused, as before this record, and the fourth way stays. It is setting 12 of the start's table, version 7; absent, or in a table of an earlier version, it is 1. The core reads it at the start.

**What a real hub does with it** can be read in the driver's log, which the USB Tree's report carries. The open of an IN placed before an interrupt pipe writes one line with its device and endpoint and the setting's name. Its close writes how many interrupt transactions on that translator the controller saw fail meanwhile, by the transaction error and missed microframe bits of their tokens (EHCI 1.0, section 3.5.3), those that went through at a later try included. It counts one for each transfer descriptor and leaves out a request cancelled meanwhile, so it is a sign and not an exact figure. On a hub that runs them in time the count is 0 or as low as without sound.

**A pipe that stands where record 0126 would have kept it out** is marked (`USB_SPLIT.Timed`), and `ETT` counts them. While one is open, no pipe is charged on that translator before `TtClear` holds for its place, also one record 0126 would admit. Each phase and microframe is tried by itself. When no place is clear the pipe is refused with the line in the log.

**A hub's status pipe** is never refused. It takes, in this order: a clear place with room; a clear place over the budget; the place it would get today. The last two are logged as over the budget. The last keeps the hub reachable, as record 0022 decided, and can cost an interrupt pipe a report. It needs a translator on which no phase of 32 frames has a clear microframe.

**With no marked pipe on a translator** nothing is checked. This covers every translator without an isochronous IN: interrupt pipes there get the nodes and masks they get now.

**At a close** the charges go back as before. The interrupt pipes of a translator are on a list of its own from the charge to its return, so that a queue head off the schedule for a moment is counted.

## Cases, a microphone of 192 bytes

| On the translator | |
|---|---|
| one full-speed keyboard, any period, with or without a feedback endpoint | microframe 1, after it |
| one low-speed keyboard | microframe 1; with a feedback endpoint microframe 2 |
| a low-speed keyboard and mouse | microframe 1; with a feedback endpoint refused, as before |
| a full-speed keyboard and mouse, or a receiver with three interrupt pipes, or a hub, a keyboard and a mouse, or three pipes of 1 ms | microframe 0, before the first |
| a hub, a low-speed keyboard and mouse and one pipe more | refused, as before: the bytes are missing |
| a translator for each port | each looked at alone |

Playback of 192 bytes and its feedback endpoint open beside them in every order, and the interrupt pipes too when they are opened last. The exception: with interrupt pipes in microframes 0, 1 and 2 and the microphone opened before the playback, a feedback endpoint opened after both is refused.

## What it does not reach

- The refusals above. They would need interrupt pipes moved, as Windows' own driver does.
- 392 bytes (96 kHz, stereo) beside an interrupt pipe and a playback stream of more than 376: the bytes are missing.
- Two interrupt pipes of different periods, the shorter starting first, with no marked pipe on their translator: their order is not looked at, as before.

## Tests

- `test_ehci_ctsched`, a table of fourteen sets of interrupt pipes: the microphone's masks, playback, feedback and microphone in every order, the interrupt pipes before or after them; their masks, nodes and links the same before and after the streams.
- With no isochronous IN, 8,000 steps of opens and closes compared with the plain search of record 0022: node, masks and all three budgets.
- 4,000 steps of everything together, and after each the budgets, and while a pipe is marked a model of a translator written for the test from USB 2.0: transactions at full length or shorter, a control transaction in front or not. It counts results freed by a later complete-split and pipes that end after their last one.
- `TtClear` at each of its limits and one nanosecond past it.
- The setting off and on over the same table; the two lines of the log, and the count.
- Altered copies, one for each requirement above.
- Guests: rdc-usb-windows, `docs/testing/ehci-audio-behind-hub.md`.
