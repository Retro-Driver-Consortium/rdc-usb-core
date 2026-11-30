# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Prepare a private RDCUQUAL copy for the paired USB3 DOS reading.

Use build-rdcuqual.ps1 -FixtureUsb3 or pass the rdcuqual directory produced by scripts/build-rdcuqual.ps1 under
out/. Run build.cmd in the prepared copy to run the host suites and
rebuild the affected objects. This fixture is for qmodel-c's power-on
state and shared slot type for USB2 and USB3. See design record 0028.
"""
import argparse
from pathlib import Path


def replace(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError("RDCUQUAL fixture insertion point changed: " + old)
    return text.replace(old, new)


def prepare(dest):
    def get(name):
        return (dest / name).read_text(encoding="ascii")

    bringup = get("bringup.c")
    devid = get("devid.c")
    report = get("report.c")
    report_test = get("test/test_report.c")
    main = get("main.c")
    qual = get("qual.h")
    before, c6 = bringup.split("int qual_ports(CTRL *c, int wait_secs)\n", 1)
    c6, after = c6.split("/* C7 -", 1)
    c6 = replace(c6, "port_is_usb2(c, port)", "fixture_port(c, port)", 4)
    c6 = replace(c6, "power up the USB2 ports C6 exercises; USB3 ports stay unpowered",
                 "power up the USB2 ports and their USB3 companions")
    c6 = replace(c6, "    if (c->ppc) {",
                 """    /* QEMU's PORTSC PP is writable even with PPC clear. Cycle only
     * connected USB3 companions so the guest proves a real PP change. */
    for (port = 1; port <= c->maxports; port++) {
        if (c->portclass[port] != PC_USB3_PAIRED)
            continue;
        v = portsc_read(c, port);
        if (!(v & PSC_CCS))
            continue;
        /* Retain wake enables while clearing PP. The other fields are
         * read-only, reserved, or strobes and all take zero here. */
        WR32(c->op + XOP_PORTSC(port), v & (7UL << 25));
        v = portsc_read(c, port);
        qprintf("  USB3 fixture: port %d after power off PP=%u\\n",
                port, (unsigned)!!(v & PSC_PP));
        portsc_write(c, port, PSC_PP);
        msleep(50);
    }
    if (c->ppc) {""")
    c6 = replace(c6, "        qprintf(\"  C6: port %d connect",
                 """        if (c->portclass[port] == PC_USB3_PAIRED)
            qprintf("  USB3 fixture: port %d PP=%u CCS=%u\\n",
                    port, (unsigned)!!(v & PSC_PP),
                    (unsigned)!!(v & PSC_CCS));
        qprintf("  C6: port %d connect""")
    c6 = replace(c6, "Plug a USB2 device", "Plug a fixture device")
    c6 = replace(c6, "no USB2 connect observed", "no fixture connect observed")
    bringup = before + """static int fixture_port(CTRL *c, int port)
{
    return port_is_usb2(c, port) || c->portclass[port] == PC_USB3_PAIRED;
}

int qual_ports(CTRL *c, int wait_secs)
""" + c6 + "/* C7 -" + after
    bringup = replace(bringup, "SuperSpeed (not tested here)", "SuperSpeed", 2)
    devid = replace(devid, "    return (speed_class == USB_SPEED_HIGH) ? 64 : 8;",
                    """    if (speed_class == USB_SPEED_SUPER)
        return 512;  /* USB 3.x EP0 uses 2^9 bytes. */
    return (speed_class == USB_SPEED_HIGH) ? 64 : 8;""")
    devid = replace(devid, "        d->speed_class != USB_SPEED_HIGH)",
                    "        d->speed_class != USB_SPEED_HIGH &&\n"
                    "        d->speed_class != USB_SPEED_SUPER)")
    devid = replace(devid, "no USB2 speed-class mapping", "no fixture speed-class mapping")
    devid = replace(devid, "        if (!port_is_usb2(c, port))",
                    "        if (!port_is_usb2(c, port) &&\n"
                    "            c->portclass[port] != PC_USB3_PAIRED)")
    devid = replace(devid, "no enabled USB2 port to identify", "no enabled fixture port")
    old_label = "USB3 companion (not tested here)"
    new_label = "USB3 companion (fixture enabled)"
    report = replace(report, old_label, new_label)
    report_test = replace(report_test, old_label, new_label)
    main = replace(main, "no USB2 ports, which C6/C8 need",
                   "no USB2 protocol ports, which the fixture needs for pairing")
    main = replace(main, "C6 PASS with USB2 device", "C6 PASS with a fixture device")
    main = replace(main, "USB2 ports, so C6/C8 could not run",
                   "USB2 protocol ports required for fixture pairing")
    main = replace(main, "no USB2 protocol ports, so C6 and C8 cannot ",
                   "no USB2 protocol ports for pairing, so C6 and C8 cannot ")
    qual = replace(qual, "not exercised here (C6/C8 use USB2 ports)",
                   "also exercised by the paired USB3 fixture")
    devid = replace(devid, "for each USB2 port that passed the C6 reset",
                    "for each fixture port that passed the C6 reset")

    for name, contents in (("bringup.c", bringup), ("devid.c", devid),
                           ("report.c", report), ("test/test_report.c", report_test),
                           ("main.c", main), ("qual.h", qual)):
        (dest / name).write_text(contents, encoding="ascii", newline="\r\n")
        (dest / name).with_suffix(".obj").unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("copy", type=Path)
    args = parser.parse_args()
    copy = args.copy.resolve()
    out = Path(__file__).resolve().parents[2] / "out"
    if (copy.name.lower() != "rdcuqual" or copy.parent == out or
            out not in copy.parents):
        parser.error("expected this repository's rdcuqual build copy below out/")
    prepare(copy)
