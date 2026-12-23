#!/usr/bin/env python3
"""run_harness.py - build the harness images and run them in QEMU.

Design record 0008, section 7, step 7, and design record 0056, section 7,
step 8. Builds the bare-metal kernels of tests/harness: boot.S, cthost.c,
the host of the host contract (rdcuhost.h), and cttclass.c, the test class,
which runs through the presentation upcalls and the device layer, with the
units of src/common and the cores of src/ for each image (the UHCI, OHCI
and EHCI cores all together, and each one alone), then boots each
configuration in qemu-system-i386, headless, with the serial port and QMP
on local TCP sockets; drives it (the harness's serial commands, QEMU's
monitor: sendkey, mouse_move, device_add, device_del); writes every line
the kernel sends to a log; and judges the log: the controller found and
started, its root ports, each device enumerated at its speed with its
descriptors read, a control transfer, the device behind the hub, an
interrupt and a bulk transfer through the test class, the periodic
schedule each interrupt endpoint is linked into as the test class reads it
from memory (tsched; design record 0021), hot plug and unplug with the
device released, the test class's own accounting at the end, and each
controller stopped in the contract's order (the "tstop" command).

Every configuration's name ends in "-ct". The seam's images went with the
interim seam (design record 0056, step 11); the names are kept so that
earlier logs and records keep their meaning.

Tools are found by argument or environment variable, none by a fixed path:

    --cc     RDCU_HARNESS_CC    the C compiler, a command line ("gcc", or
                                "wsl -e gcc" on a Windows host)
    --ld     RDCU_HARNESS_LD    the linker ("ld", or "wsl -e ld")
    --qemu   RDCU_QEMU, QEMU    qemu-system-i386
    --work   RDCU_HARNESS_WORK  objects, kernels and logs (default: a new
                                temporary folder)
    --vm     RDCU_HARNESS_VM    the disk images (default: --work)
    --accel                     QEMU's accelerator (default: QEMU's own,
                                TCG); "whpx" needs a QEMU built with it
    --plant-irq masked|noack    a fault planted in the interrupt
                                configurations (design record 0049): the
                                lines left masked, or no core asked; they
                                must then fail

The configurations named "-irq-ct" (design record 0049) run the same
machines as the polled ones with RdcUsbUseInterrupts=1: the kernel takes
each controller's interrupt through the 8259s on its vector (cthost.c,
irqstub.S) and polls only after a claimed interrupt.

The configurations named "-sleep-ct" (design record 0042) suspend and
resume each EHCI with its devices kept: a sleep with nothing lost, one with
a device unplugged in it, and two that lose the controller's state
(CONFIGFLAG written 0, HCRESET), each lost one taken through the host's
fallback, the release and the start.

A compiler or linker run through "wsl" is given paths relative to the
repository's root (its working folder), so --work must be on the same
drive as the repository there.

Usage, from the repository's root:

    python tests/harness/run_harness.py [--only NAME ...] [--build-only] [--list]

The result is a table per configuration and results.json in --work. The
exit status is 0 when every check that was read passed.

Python 3, standard library only.

Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""

import argparse
import contextlib
import json
import os
import re
import shlex
import socket
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))

HC_FILES = {"uhci": "src/uhci/hcuhci.c", "ohci": "src/ohci/hcohci.c", "ehci": "src/ehci/hcehci.c"}

# The interrupt configurations (design record 0049): irqstub.S linked, and
# RdcUsbUseInterrupts set; --plant-irq sets RdcUsbHarnessIrqPlant to one of
# IRQ_PLANT's values.
IRQ_SETTING = "RdcUsbUseInterrupts"
IRQ_PLANT = {"masked": 1, "noack": 2}

# The images (design record 0056, step 8): the host of the host contract and
# its test class, the units of src/common the contract build links and the
# cores; with interrupts, irqstub.S and CT_IRQ as well.
CT_FILES = ["tests/harness/cthost.c", "tests/harness/cttclass.c"]
CT_SRC_FILES = ["src/common/rdcufront.c", "src/common/rdcuctl.c", "src/common/rdcudev.c",
                "src/common/rdcukept.c", "src/common/usbxfer.c", "src/common/usbclass.c",
                "src/common/usbenum.c", "src/common/usbhub.c", "src/common/dmapool.c",
                "src/common/usbutil.c", "src/common/usbsched.c", "src/common/usblogw.c",
                "src/common/usbiso.c", "src/common/rdcuiso.c"]

# WINUSB 1.4's harness/build.sh, line 7, with its include path ../src made src/include's
# and the harness's folders.
CFLAGS = ["-m32", "-ffreestanding", "-fno-builtin", "-nostdlib", "-O2", "-g", "-Wall", "-Wextra",
          "-Wno-unused-parameter", "-Wno-missing-field-initializers",
          "-Wdeclaration-after-statement", "-DUSB_HARNESS", "-fno-pic", "-fno-stack-protector",
          "-mno-sse", "-mno-mmx", "-Isrc/include", "-Itests/harness"]
LDFLAGS = ["-m", "elf_i386", "--no-warn-rwx-segments", "-z", "noexecstack",
           "-T", "tests/harness/link.ld"]

IMAGES = {"all": ["uhci", "ohci", "ehci"], "uhci": ["uhci"], "ohci": ["ohci"], "ehci": ["ehci"]}

KBD = "QEMU USB Keyboard"
MOUSE = "QEMU USB Mouse"
DISK = "QEMU USB HARDDRIVE"
HUB = "QEMU USB Hub"

SPEED = {0: "full", 1: "low", 2: "high", 3: "super"}

# The OHCI core's OUT packet budget (record 0009): 32 on every machine but
# ohci-out-unlimited, which reads the core with none (the parent's TDs).
OUT_BUDGET = 32
OUT_SETTING = "RdcUsbOhciOutPackets"
QEMU_LIMIT = "ohci: Too many endpoint descriptors in loop"


# ---------------------------------------------------------------------
# The configurations
# ---------------------------------------------------------------------

def dev(role, product, speed, hc, port, hub_port=None, qid=None, hci=None):
    """hci: the controller's index in the core's table (discovery order, the
    PCI functions in order), where a machine has two of a kind."""
    return {"role": role, "product": product, "speed": speed, "hc": hc, "port": port,
            "hub_port": hub_port, "qid": qid, "hci": hci}


def configs():
    """Each machine: its controllers (expected name, root ports), the
    devices at boot (role, product, speed, controller, root port, hub
    port), the hot-plugged device, and what is unplugged."""
    c = []
    # UHCI alone: two root ports, the hub on the second.
    uhci_devs = [dev("kbd", KBD, "full", "UHCI", 1, qid="kbd"),
                 dev("hub", HUB, "full", "UHCI", 2, qid="hub"),
                 dev("disk", DISK, "full", "UHCI", 2, 1, qid="disk"),
                 dev("mouse", MOUSE, "full", "UHCI", 2, 2, qid="mouse")]
    uhci_args = ["-device", "piix3-usb-uhci,id=hc",
                 "-device", "usb-kbd,bus=hc.0,port=1,id=kbd",
                 "-device", "usb-hub,bus=hc.0,port=2,id=hub",
                 "-drive", "if=none,id=d1,format=raw,file={disk1}",
                 "-device", "usb-storage,bus=hc.0,port=2.1,drive=d1,id=disk",
                 "-device", "usb-mouse,bus=hc.0,port=2.2,id=mouse"]
    uhci_plug = {"args": {"driver": "usb-kbd", "bus": "hc.0", "port": "2.3", "id": "hk"},
                 "expect": dev("plug", KBD, "full", "UHCI", 2, 3)}
    for image in ("all", "uhci"):
        c.append({"name": "uhci" if image == "all" else "uhci-only-image", "image": image,
                  "hcs": [("UHCI", 2)], "args": uhci_args, "devices": uhci_devs, "plugs": [uhci_plug]})
    # OHCI alone: three root ports; the hot-plugged device on the third.
    ohci_devs = [dev("kbd", KBD, "full", "OHCI", 1, qid="kbd"),
                 dev("hub", HUB, "full", "OHCI", 2, qid="hub"),
                 dev("disk", DISK, "full", "OHCI", 2, 1, qid="disk"),
                 dev("mouse", MOUSE, "full", "OHCI", 2, 2, qid="mouse")]
    ohci_args = ["-device", "pci-ohci,id=hc",
                 "-device", "usb-kbd,bus=hc.0,port=1,id=kbd",
                 "-device", "usb-hub,bus=hc.0,port=2,id=hub",
                 "-drive", "if=none,id=d1,format=raw,file={disk1}",
                 "-device", "usb-storage,bus=hc.0,port=2.1,drive=d1,id=disk",
                 "-device", "usb-mouse,bus=hc.0,port=2.2,id=mouse"]
    ohci_plug = {"args": {"driver": "usb-kbd", "bus": "hc.0", "port": "3", "id": "hk"},
                 "expect": dev("plug", KBD, "full", "OHCI", 3)}
    for image in ("all", "ohci"):
        c.append({"name": "ohci" if image == "all" else "ohci-only-image", "image": image,
                  "hcs": [("OHCI", 3)], "args": ohci_args, "devices": ohci_devs, "plugs": [ohci_plug]})
    # EHCI with three UHCI companions (ICH9: EHCI 1d.7, UHCI 1d.0-1d.2, two
    # ports each): high-speed devices on the EHCI, full-speed ones (the
    # keyboard as USB 1.1, the hub) handed to the companion of their port.
    comp_args_dev = ["-drive", "if=none,id=d1,format=raw,file={disk1}",
                     "-drive", "if=none,id=d2,format=raw,file={disk2}",
                     "-device", "usb-storage,bus=ehci.0,port=1,drive=d1,id=disk",
                     "-device", "usb-kbd,bus=ehci.0,port=2,usb_version=1,id=kbd",
                     "-device", "usb-mouse,bus=ehci.0,port=3,id=mouse",
                     "-device", "usb-hub,bus=ehci.0,port=4,id=hub",
                     "-device", "usb-storage,bus=ehci.0,port=4.1,drive=d2,id=disk2"]
    c.append({"name": "ehci-uhci", "image": "all",
              "hcs": [("EHCI", 6), ("UHCI", 2), ("UHCI", 2), ("UHCI", 2)],
              "args": ["-device", "ich9-usb-ehci1,id=ehci,addr=1d.7,multifunction=on",
                       "-device", "ich9-usb-uhci1,masterbus=ehci.0,firstport=0,addr=1d.0,multifunction=on",
                       "-device", "ich9-usb-uhci2,masterbus=ehci.0,firstport=2,addr=1d.1,multifunction=on",
                       "-device", "ich9-usb-uhci3,masterbus=ehci.0,firstport=4,addr=1d.2,multifunction=on"]
                      + comp_args_dev,
              "devices": [dev("disk", DISK, "high", "EHCI", 1, qid="disk"),
                          dev("kbd", KBD, "full", "UHCI", 2, qid="kbd", hci=0),
                          dev("mouse", MOUSE, "high", "EHCI", 3, qid="mouse"),
                          dev("hub", HUB, "full", "UHCI", 2, qid="hub", hci=1),
                          dev("disk2", DISK, "full", "UHCI", 2, 1, qid="disk2", hci=1)],
              "plugs": [{"args": {"driver": "usb-kbd", "bus": "ehci.0", "port": "5", "id": "hk"},
                         "expect": dev("plug", KBD, "high", "EHCI", 5)},
                        {"args": {"driver": "usb-kbd", "bus": "ehci.0", "port": "6", "usb_version": 1,
                                  "id": "hkf"},
                         "expect": dev("plug", KBD, "full", "UHCI", 2, hci=2)}]})
    # The same machine with the image that has UHCI alone: no core's table
    # takes the EHCI, so it is never configured and the full-speed devices
    # are the companions'. QEMU keeps a USB 2.0
    # device (the storage on port 1, the mouse on port 3) at 480 Mb/s on
    # the EHCI side then, and never shows it to a companion (its monitor's
    # "info usb"), so those two are not read here.
    c.append({"name": "ehci-uhci-uhci-only-image", "image": "uhci",
              "hcs": [("EHCI", 6), ("UHCI", 2), ("UHCI", 2), ("UHCI", 2)],
              "args": c[-1]["args"],
              "devices": [dev("kbd", KBD, "full", "UHCI", 2, qid="kbd", hci=0),
                          dev("hub", HUB, "full", "UHCI", 2, qid="hub", hci=1),
                          dev("disk2", DISK, "full", "UHCI", 2, 1, qid="disk2", hci=1)],
              "unread": [("disk, mouse (USB 2.0, EHCI ports 1 and 3)",
                          "QEMU keeps a USB 2.0 device at 480 Mb/s on an EHCI that was never "
                          "configured and does not show it to the companion")],
              "plugs": [{"args": {"driver": "usb-kbd", "bus": "ehci.0", "port": "5", "usb_version": 1,
                                  "id": "hk"},
                         "expect": dev("plug", KBD, "full", "UHCI", 1, hci=2),
                         "unread": "QEMU leaves a device plugged on a port of an EHCI that was never "
                                   "configured on the EHCI's bus (info usb: Device 0.0, port 5) and "
                                   "shows the companion no connection; read with the three controllers "
                                   "in configuration ehci-uhci"}]})
    # EHCI with one OHCI companion of six ports in the same PCI device.
    c.append({"name": "ehci-ohci", "image": "all",
              "hcs": [("EHCI", 6), ("OHCI", 6)],
              "args": ["-device", "ich9-usb-ehci1,id=ehci,addr=5.1",
                       "-device", "pci-ohci,masterbus=ehci.0,firstport=0,num-ports=6,addr=5.0,multifunction=on"]
                      + comp_args_dev,
              "devices": [dev("disk", DISK, "high", "EHCI", 1, qid="disk"),
                          dev("kbd", KBD, "full", "OHCI", 2, qid="kbd"),
                          dev("mouse", MOUSE, "high", "EHCI", 3, qid="mouse"),
                          dev("hub", HUB, "full", "OHCI", 4, qid="hub"),
                          dev("disk2", DISK, "full", "OHCI", 4, 1, qid="disk2")],
              "plugs": [{"args": {"driver": "usb-kbd", "bus": "ehci.0", "port": "5", "id": "hk"},
                         "expect": dev("plug", KBD, "high", "EHCI", 5)},
                        {"args": {"driver": "usb-kbd", "bus": "ehci.0", "port": "6", "usb_version": 1,
                                  "id": "hkf"},
                         "expect": dev("plug", KBD, "full", "OHCI", 6)}]})
    # EHCI alone: every device high speed; no hub (QEMU's usb-hub is a
    # full-speed device, which an EHCI with no companion cannot take).
    ehci_alone = {"args": ["-device", "usb-ehci,id=hc",
                           "-drive", "if=none,id=d1,format=raw,file={disk1}",
                           "-device", "usb-storage,bus=hc.0,port=1,drive=d1,id=disk",
                           "-device", "usb-kbd,bus=hc.0,port=2,id=kbd",
                           "-device", "usb-mouse,bus=hc.0,port=3,id=mouse"],
                  "hcs": [("EHCI", 6)],
                  "devices": [dev("disk", DISK, "high", "EHCI", 1, qid="disk"),
                              dev("kbd", KBD, "high", "EHCI", 2, qid="kbd"),
                              dev("mouse", MOUSE, "high", "EHCI", 3, qid="mouse")],
                  "plugs": [{"args": {"driver": "usb-kbd", "bus": "hc.0", "port": "4", "id": "hk"},
                             "expect": dev("plug", KBD, "high", "EHCI", 4)}],
                  "probes": [{"what": "a full-speed device on EHCI alone",
                              "args": {"driver": "usb-kbd", "bus": "hc.0", "port": "5", "id": "fsk",
                                       "usb_version": 1}},
                             {"what": "a hub on EHCI alone",
                              "args": {"driver": "usb-hub", "bus": "hc.0", "port": "6", "id": "fsh"}}]}
    for image in ("all", "ehci"):
        e = dict(ehci_alone)
        e.update({"name": "ehci" if image == "all" else "ehci-only-image", "image": image})
        c.append(e)
    # OHCI with the budget: transfers in parts, cancelled, cut short; a
    # control OUT of 2,048 bytes (usb-net's RNDIS) and an interrupt OUT
    # (u2f-emulated's).
    c.append({"name": "ohci-parts", "image": "ohci", "drive": "parts", "hcs": [("OHCI", 3)],
              "args": ["-device", "pci-ohci,id=hc",
                       "-drive", "if=none,id=d1,format=raw,file={disk1}",
                       "-device", "usb-storage,bus=hc.0,port=1,drive=d1,id=disk",
                       "-device", "usb-net,bus=hc.0,port=2,id=net",
                       "-device", "u2f-emulated,bus=hc.0,port=3,id=u2f"]})
    # OHCI with no budget: the parent's TDs. Its last case is the 64 KB
    # write, which QEMU 11.1.0 refuses (record 0009).
    c.append({"name": "ohci-out-unlimited", "image": "ohci", "drive": "unlimited", "append": "",
              "hcs": [("OHCI", 3)],
              "args": ["-device", "pci-ohci,id=hc",
                       "-drive", "if=none,id=d1,format=raw,file={disk1}",
                       "-device", "usb-storage,bus=hc.0,port=1,drive=d1,id=disk"]})
    # UHCI's control chain (design record 0055, section 11): three of the
    # test device usb-ctlsplit, which only the QEMU of --ctl-qemu has, and
    # usb-net's RNDIS, on piix3-usb-uhci: control packets of 8 bytes with a
    # configuration of 4,104 bytes (the enumeration's read more than the
    # 512 data packets of a chain) on port 1; behind the hub, 64 bytes with
    # 2,600 (above 2,048), 8 bytes with 65,535, and usb-net.
    c.append({"name": "uhci-chain", "image": "uhci", "drive": "uhcichain", "append": "", "ctl": True, "timeout": 900,
              "hcs": [("UHCI", 2)],
              "args": ["-device", "piix3-usb-uhci,id=hc",
                       "-device", "%s,bus=hc.0,port=1,small=on,cfglen=%u,id=csa" % (CTL_DEVICE, CTL_CFG[0][1]),
                       "-device", "usb-hub,bus=hc.0,port=2,id=hub",
                       "-device", "%s,bus=hc.0,port=2.1,cfglen=%u,id=csb" % (CTL_DEVICE, CTL_CFG[1][1]),
                       "-device", "%s,bus=hc.0,port=2.2,small=on,cfglen=%u,id=csc" % (CTL_DEVICE, CTL_CFG[2][1]),
                       "-device", "usb-net,bus=hc.0,port=2.3,id=net"]})
    for e in c:
        e.setdefault("append", "%s=%u" % (OUT_SETTING, OUT_BUDGET))
    polled = [e for e in c if not e.get("ctl")]
    c.extend(irq_configs(polled))
    c.extend(sleep_configs(polled))
    return ct_configs(c)


# The configurations (design record 0056, section 7, step 8): every polled,
# interrupt and sleep machine of the UHCI, OHCI and EHCI cores above, each
# on an image built on the host contract. Each name ends in "-ct", as the
# configurations were named when the seam's images stood beside these.
CT_OF = ["uhci", "uhci-only-image", "ohci", "ohci-only-image", "ehci-uhci", "ehci-uhci-uhci-only-image",
         "ehci-ohci", "ehci", "ehci-only-image", "ohci-parts", "ohci-out-unlimited", "uhci-chain",
         "uhci-irq", "ohci-irq", "ehci-irq", "ehci-uhci-irq", "ehci-ohci-irq",
         "ehci-sleep", "ehci-uhci-sleep", "ehci-ohci-sleep"]


def ct_configs(seam):
    out = []
    by_name = dict((e["name"], e) for e in seam)
    for name in CT_OF:
        e = dict(by_name[name])
        e["name"] = name + "-ct"
        e["ct"] = True
        out.append(e)
    return out


# The interrupt configurations (design record 0049, section 4): the same
# machines as these polled ones, each with RdcUsbUseInterrupts=1 and the
# image built with irqstub.S. ehci-uhci and ehci-ohci put an EHCI and its
# companions of one PCI device on the lines of that device.
IRQ_OF = ["uhci", "ohci", "ehci", "ehci-uhci", "ehci-ohci"]


def irq_configs(polled):
    out = []
    by_name = dict((e["name"], e) for e in polled)
    for name in IRQ_OF:
        e = dict(by_name[name])
        e["name"] = name + "-irq"
        e["irq"] = True
        e["append"] = (e["append"] + " " if e["append"] else "") + "%s=1" % IRQ_SETTING
        out.append(e)
    return out


# The sleep configurations (design record 0042; roadmap task 3.29): the
# machines of these polled ones, driven by drive_sleep through cthost.c's
# tsstate, tssusp, tsres, tslose and tsframes commands.
SLEEP_OF = [("ehci", "ehci-sleep"), ("ehci-uhci", "ehci-uhci-sleep"), ("ehci-ohci", "ehci-ohci-sleep")]


def sleep_configs(polled):
    out = []
    by_name = dict((e["name"], e) for e in polled)
    for name, new in SLEEP_OF:
        e = dict(by_name[name])
        e.update({"name": new, "sleep": True, "drive": "sleep"})
        e.pop("plugs", None)
        e.pop("probes", None)
        out.append(e)
    return out


# ---------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------

def tool_cmd(line):
    return shlex.split(line, posix=True)


def via_wsl(cmd):
    return os.path.basename(cmd[0]).lower() in ("wsl", "wsl.exe")


def path_for(cmd, path):
    """A path as the tool will read it: relative to the repository's root
    for a tool run through wsl (which starts in the same folder)."""
    if via_wsl(cmd):
        rel = os.path.relpath(os.path.abspath(path), ROOT)
        return rel.replace("\\", "/")
    return path


def variant(cfg):
    return "ct-irq" if cfg.get("irq") else "ct"


def image_key(image, var):
    return image + ("-" + var if var else "")


def prebuilt(args, image, var=""):
    """--prebuilt: the kernel an earlier --build-only left in --work."""
    key = image_key(image, var)
    k = os.path.join(args.work, "kernel-%s.elf" % key)
    return {"image": key, "ok": os.path.isfile(k), "kernel": k, "units": 0, "warnings": []}


def build(args, image, log, var=""):
    irq = var == "ct-irq"
    cc = tool_cmd(args.cc)
    ld = tool_cmd(args.ld)
    key = image_key(image, var)
    obj = os.path.join(args.work, "obj-" + key)
    os.makedirs(obj, exist_ok=True)
    hcs = IMAGES[image]
    defs = ["-DHAVE_" + h.upper() for h in hcs] + (["-DCT_IRQ"] if irq else [])
    units = ["tests/harness/boot.S"] + CT_FILES + CT_SRC_FILES + [HC_FILES[h] for h in hcs]
    if irq:
        units.append("tests/harness/irqstub.S")
    objs = []
    warnings = []
    ok = True
    for u in units:
        o = os.path.join(obj, os.path.splitext(os.path.basename(u))[0] + ".o")
        cmd = cc + CFLAGS + defs + ["-c", u, "-o", path_for(cc, o)]
        p = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = p.stdout.decode("ascii", "replace")
        log.write("$ %s\n%s" % (" ".join(cmd), out))
        if out.strip():
            warnings.append((u, out.strip()))
        if p.returncode != 0:
            ok = False
        objs.append(path_for(ld, o))
    kernel = os.path.join(args.work, "kernel-%s.elf" % key)
    if ok:
        cmd = ld + LDFLAGS + ["-o", path_for(ld, kernel)] + objs
        p = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = p.stdout.decode("ascii", "replace")
        log.write("$ %s\n%s" % (" ".join(cmd), out))
        if out.strip():
            warnings.append(("link", out.strip()))
        ok = p.returncode == 0 and os.path.isfile(kernel)
    return {"image": key, "ok": ok, "kernel": kernel, "units": len(units), "warnings": warnings}


# ---------------------------------------------------------------------
# QEMU
# ---------------------------------------------------------------------

def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


# The window in which QEMU's "DMA memory access failed" lines are the
# core's bus-mastering fence at work, not a fault (design record 0018,
# section 8, "What QEMU shows"; question 8): a start that found its
# controller running, up to the core's line after that controller's reset.
# A controller the firmware left running may finish its in-flight
# transfers after it reads halted (QEMU's xHCI does); the start turns its
# bus mastering off from the halt to the reset, so those accesses fail.
# QEMU's log and the serial lines are two streams with no common clock: the
# end of the window is the log's size read once the line after the reset
# has arrived (the accesses end before the reset, bus mastering being off
# only until then), but its start cannot be placed at the halt, since the
# serial lines come in bursts read after the guest has gone on; it is the
# end of the window before, or the log's start, so that the window covers
# the whole start of a controller found running. Any such line after the
# reset, and any other guest error, still fails.
DMA_FAILED = "DMA memory access failed"
WINDOW_OPEN = re.compile(r"^usbnt: (ehci|xhci): running as found \(.*\), halted$")
WINDOW_CLOSE = re.compile(r"^usbnt: (ehci|xhci): \d+ ports")


class Guest(object):
    def __init__(self, qemu, kernel, extra, serial_log, qemu_log, guest_log, append="", accel=None,
                 machine="pc"):
        self.sport = free_port()
        self.qport = free_port()
        cmd = [qemu, "-machine", machine, "-m", "256", "-display", "none", "-nodefaults",
               "-kernel", kernel,
               "-chardev", "socket,id=ser,host=127.0.0.1,port=%d,server=on,wait=on" % self.sport,
               "-serial", "chardev:ser",
               "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % self.qport,
               "-d", "guest_errors", "-D", guest_log] + (["-append", append] if append else []) + \
            (["-accel", accel] if accel else []) + extra
        self.guest_log = guest_log
        self.dma_windows = []       # byte ranges of guest_log, (from, to)
        self.window_from = None
        self.window_last = 0        # where the last window ended
        self.plant = False          # --plant-guest-error
        self.argv = cmd
        self.qlog = open(qemu_log, "w")
        self.qlog.write("$ %s\n" % " ".join(cmd))
        self.qlog.flush()
        self.proc = subprocess.Popen(cmd, stdout=self.qlog, stderr=subprocess.STDOUT)
        self.pid = self.proc.pid
        self.log = open(serial_log, "w")
        self.lines = []
        self.lock = threading.Lock()
        try:
            self.ser = self._connect(self.sport)
            self.qmp = self._connect(self.qport)
            self.qmp.settimeout(10)
            self.qbuf = b""
            self._qmp_read()
            self._qmp({"execute": "qmp_capabilities"})
        except Exception:
            # never leave a QEMU of ours running
            self.proc.kill()
            self.proc.wait(15)
            self.log.close()
            self.qlog.write("qemu pid %d exit %s\n" % (self.pid, self.proc.returncode))
            self.qlog.close()
            raise
        self.stop = False
        self.reader = threading.Thread(target=self._read_serial)
        self.reader.daemon = True
        self.reader.start()

    def _connect(self, port):
        for _ in range(400):
            if self.proc.poll() is not None:
                raise RuntimeError("qemu exited (%s)" % self.proc.returncode)
            try:
                return socket.create_connection(("127.0.0.1", port), timeout=1)
            except OSError:
                time.sleep(0.05)
        raise RuntimeError("cannot connect to 127.0.0.1:%d" % port)

    def _read_serial(self):
        buf = b""
        self.ser.settimeout(0.2)
        while not self.stop:
            try:
                data = self.ser.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            if not data:
                break
            buf += data
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("latin1").rstrip("\r")
                try:
                    # by the open file, not the directory entry, whose size
                    # Windows updates late for a file another process writes
                    with open(self.guest_log, "rb") as gf:
                        gf.seek(0, 2)
                        size = gf.tell()
                except OSError:
                    size = 0
                with self.lock:
                    self.lines.append(text)
                    if WINDOW_OPEN.match(text):
                        self.window_from = self.window_last
                    elif self.window_from is not None and WINDOW_CLOSE.match(text):
                        self.dma_windows.append((self.window_from, size))
                        self.window_from = None
                        self.window_last = size
                self.log.write(text + "\n")
                self.log.flush()

    def count(self):
        with self.lock:
            return len(self.lines)

    def since(self, mark):
        with self.lock:
            return self.lines[mark:]

    def wait(self, rx, mark=0, timeout=10.0):
        """The first line at or after mark that matches rx, or None."""
        r = re.compile(rx)
        end = time.time() + timeout
        seen = mark
        while True:
            with self.lock:
                new = self.lines[seen:]
            for i, l in enumerate(new):
                m = r.search(l)
                if m:
                    return m
            seen += len(new)
            if time.time() > end or self.proc.poll() is not None:
                return None
            time.sleep(0.05)

    def cmd(self, line, timeout=30.0):
        mark = self.count()
        self.ser.sendall((line + "\n").encode("ascii"))
        self.log.write("> %s\n" % line)
        self.log.flush()
        if self.wait(r"^READY$", mark, timeout) is None:
            return None
        return [l for l in self.since(mark) if l != "READY"]

    def _qmp_read(self):
        while True:
            while b"\n" in self.qbuf:
                line, self.qbuf = self.qbuf.split(b"\n", 1)
                msg = json.loads(line.decode("utf-8"))
                if "event" in msg:
                    self.qlog.write("qmp event %s\n" % json.dumps(msg))
                    continue
                return msg
            data = self.qmp.recv(65536)
            if not data:
                raise RuntimeError("qmp closed")
            self.qbuf += data

    def _qmp(self, obj):
        self.qmp.sendall((json.dumps(obj) + "\n").encode("utf-8"))
        msg = self._qmp_read()
        self.qlog.write("qmp %s -> %s\n" % (json.dumps(obj), json.dumps(msg)))
        self.qlog.flush()
        return msg

    def qmp_cmd(self, name, **args):
        self.log.write("> qmp %s %s\n" % (name, json.dumps(args)))
        self.log.flush()
        return self._qmp({"execute": name, "arguments": args})

    def hmp(self, line):
        return self.qmp_cmd("human-monitor-command", **{"command-line": line})

    def close(self):
        self.stop = True
        try:
            self.proc.kill()
        except OSError:
            pass
        try:
            self.proc.wait(15)
        except subprocess.TimeoutExpired:
            pass
        for s in (self.ser, self.qmp):
            try:
                s.close()
            except OSError:
                pass
        self.reader.join(2)
        self.log.close()
        self.qlog.write("qemu pid %d exit %s\n" % (self.pid, self.proc.returncode))
        self.qlog.close()
        return self.proc.poll() is not None


# ---------------------------------------------------------------------
# Reading the log
# ---------------------------------------------------------------------

CORE_DEV = re.compile(r"device (\d+): ([0-9a-f]{4}):([0-9a-f]{4}) class ([0-9a-f]{2}), (\w+) speed.*?, "
                      r"(\w+) port (\d+) (hub port|depth) (\d+), addr (\d+)")
ARRIVAL = re.compile(r"^TCLASS arrival dev (\d+) ([0-9a-f]{4}):([0-9a-f]{4}) hc (\d+) speed (\d+) "
                     r"hub (\d+) depth (\d+) port (\d+) product '(.*)'$")
# The contract images (cttclass.c): the device named by the test class's
# record, the core's slot beside it; the core's slots are each
# controller's own, so the host marks whose lines follow ("harness: hc").
CT_ARRIVAL = re.compile(r"^TCLASS arrival dev (\d+) ([0-9a-f]{4}):([0-9a-f]{4}) hc (\d+) speed (\d+) "
                        r"hub (\d+) depth (\d+) port (\d+) slot (\d+) product '(.*)'$")
CT_MARK = re.compile(r"^harness: hc (\d+) (\S+)$")


class Tracker(object):
    """The devices as the log tells them: each arrival with its index,
    product, speed, controller and place, and each removal."""

    def __init__(self, guest):
        self.g = guest

    def arrivals(self, mark=0):
        if getattr(self.g, "ct", False):
            return self.ct_arrivals(mark)
        out = []
        core = {}
        removed = {}
        for n, l in enumerate(self.g.since(0)):
            m = CORE_DEV.search(l)
            if m:
                core[int(m.group(1))] = {"line": l, "speed": m.group(5), "hc": m.group(6),
                                         "root": int(m.group(7)), "behind": m.group(8) == "hub port",
                                         "pos": int(m.group(9)), "addr": int(m.group(10))}
                continue
            m = ARRIVAL.search(l)
            if m:
                i = int(m.group(1))
                c = core.get(i, {})
                out.append({"n": n, "index": i, "product": m.group(9), "hci": int(m.group(4)),
                            "speed": int(m.group(5)), "depth": int(m.group(7)), "port": int(m.group(8)),
                            "core": c,
                            "line": l, "removed": None})
                continue
            m = re.search(r"device (\d+): removed$", l)
            if m:
                i = int(m.group(1))
                for a in reversed(out):
                    if a["index"] == i and a["removed"] is None:
                        a["removed"] = n
                        break
        return [a for a in out if a["n"] >= mark]

    def ct_arrivals(self, mark=0):
        """The contract images: a device's core line read with the
        controller the last marker names; a hub, which is the core's own
        and never presented (record 0056, question 1161), taken from its
        core line and named by no record (index None); a removal by the
        core's line of that controller's slot."""
        out = []
        core = {}
        cur = None
        lines = self.g.since(0)
        for n, l in enumerate(lines):
            m = CT_MARK.match(l)
            if m:
                cur = int(m.group(1))
                continue
            m = CORE_DEV.search(l)
            if m:
                slot = int(m.group(1))
                c = {"line": l, "speed": m.group(5), "hc": m.group(6), "root": int(m.group(7)),
                     "behind": m.group(8) == "hub port", "pos": int(m.group(9)), "addr": int(m.group(10))}
                core[(cur, slot)] = c
                if m.group(4) == "09":
                    product = ""
                    for l2 in lines[n + 1:n + 4]:
                        m2 = re.search(r"device %u: (\S+) (.*)$" % slot, l2)
                        if m2:
                            product = m2.group(2)
                            break
                    out.append({"n": n, "index": None, "slot": slot, "product": product, "hci": cur,
                                "speed": None, "depth": None, "port": None, "core": c, "line": l,
                                "removed": None, "hub": True})
                continue
            m = CT_ARRIVAL.search(l)
            if m:
                slot = int(m.group(9))
                hci = int(m.group(4))
                out.append({"n": n, "index": int(m.group(1)), "slot": slot, "product": m.group(10), "hci": hci,
                            "speed": int(m.group(5)), "depth": int(m.group(7)), "port": int(m.group(8)),
                            "core": core.get((hci, slot), {}), "line": l, "removed": None})
                continue
            m = re.search(r"device (\d+): removed$", l)
            if m:
                slot = int(m.group(1))
                for a in reversed(out):
                    if a["hci"] == cur and a["slot"] == slot and a["removed"] is None:
                        a["removed"] = n
                        break
        return [a for a in out if a["n"] >= mark]

    def find(self, spec, mark=0):
        for a in self.arrivals(mark):
            c = a["core"]
            if a["product"] != spec["product"] or not c:
                continue
            if c["root"] != spec["port"] or (spec.get("hci") is not None and a["hci"] != spec["hci"]):
                continue
            if spec["hub_port"] is None and c["behind"]:
                continue
            if spec["hub_port"] is not None and (not c["behind"] or c["pos"] != spec["hub_port"]):
                continue
            return a
        return None


class Judge(object):
    def __init__(self, name):
        self.name = name
        self.rows = []

    def add(self, what, device, ok, evidence):
        state = "not read" if ok is None else ("pass" if ok else "FAIL")
        self.rows.append({"config": self.name, "check": what, "device": device, "result": state,
                          "evidence": evidence})
        return ok


def run_config(args, cfg, kernel):
    j = Judge(cfg["name"])
    logs = os.path.join(args.work, "logs")
    os.makedirs(logs, exist_ok=True)
    vm = os.path.join(args.vm, cfg["name"])
    os.makedirs(vm, exist_ok=True)
    disks = {}
    for k in ("disk1", "disk2", "disk3", "disk4"):
        p = os.path.join(vm, k + ".img")
        with open(p, "wb") as f:
            f.truncate(16 * 1024 * 1024)
        disks[k] = p
    extra = [a.format(**disks) for a in cfg["args"]]
    serial = os.path.join(logs, cfg["name"] + ".serial.log")
    qlog = os.path.join(logs, cfg["name"] + ".qemu.log")
    glog = os.path.join(logs, cfg["name"] + ".guest-errors.log")
    t0 = time.time()
    try:
        g = Guest(args.ctl_qemu if cfg.get("ctl") else args.qemu, kernel, extra, serial, qlog, glog,
                  cfg["append"], args.accel, cfg.get("machine", "pc"))
    except RuntimeError as e:
        j.add("qemu starts", "-", False, str(e))
        return j, None
    g.plant = bool(args.plant_guest_error)
    g.ct = bool(cfg.get("ct"))
    pid = g.pid
    deadline = t0 + (args.timeout if args.timeout is not None else cfg.get("timeout", 240.0))
    try:
        {"parts": drive_parts, "unlimited": drive_unlimited, "uhcichain": drive_uhcichain,
         "sleep": drive_sleep}.get(cfg.get("drive"), drive)(j, g, cfg, deadline)
    except Exception as e:          # a failure is a finding: record it and go on
        j.add("the run completes", "-", False, "%s: %s" % (type(e).__name__, e))
    finally:
        gone = g.close()
    j.add("qemu process ended (pid %d)" % pid, "-", gone, "exit %s" % g.proc.returncode)
    return j, pid


def left(deadline):
    return max(1.0, deadline - time.time())


def drive(j, g, cfg, deadline):
    tr = Tracker(g)
    if g.wait(r"^harness: ready$", 0, min(120.0, left(deadline))) is None:
        j.add("harness ready", "-", False, "no 'harness: ready' line")
        return
    g.wait(r"^READY$", 0, 5)
    lines = g.since(0)
    ct = bool(cfg.get("ct"))
    if ct:
        reg = [l for l in lines if l.startswith("TCLASS on the contract")]
        j.add("test class on the presentation upcalls (contract)", "-", bool(reg), reg[0] if reg else "no line")
    else:
        reg = [l for l in lines if l.startswith("TCLASS registered")]
        j.add("test class registered", "-", bool(reg) and reg[0].startswith("TCLASS registered 0 0 0 entries 3"),
              reg[0] if reg else "no line")
    if cfg.get("irq"):
        check_irq_setup(j, g, cfg)

    # Controllers: found, started, root ports
    ls = g.cmd("ls") or []
    hcs_ls = [l for l in ls if l.startswith("HC ")]
    seen = {}
    for name, ports in cfg["hcs"]:
        # the k-th controller of a kind is read from the k-th line of its kind
        k = seen.get(name, 0)
        seen[name] = k + 1
        tag = name if [n for n, _ in cfg["hcs"]].count(name) == 1 else "%s %u" % (name, k + 1)
        expected_image = name.lower() in IMAGES[cfg["image"]]
        found = [l for l in lines if re.search(r"found %s at" % name, l)]
        j.add("controller found", tag, len(found) > k, found[k] if len(found) > k else "no 'found %s' line" % name)
        if expected_image:
            started = [l for l in lines if re.search(r"%s: %u ports" % (name.lower(), ports), l)]
            j.add("controller started", tag, len(started) > k, started[k] if len(started) > k else "no start line")
        else:
            failed = [l for l in lines if re.search(r"%s at .* no core in this image \(-11\)" % name, l)]
            j.add("left out of this image: no core's table takes it (RdcuCtlCreate, -11)", tag, len(failed) > k,
                  failed[k] if len(failed) > k else "no line of a create refused")
        if ct and expected_image:
            # the host's steps inside the start, in order (rdcuhost.h,
            # RdcuSvcCtlStep; record 0056, section 6.4)
            st = [l for l in lines if re.search(r"^harness: %s at .* started, .* steps (\d+)$" % name, l)]
            j.add("the host's steps at the start: before the reset, then before the enable", tag,
                  len(st) > k and st[k].endswith(" steps 12"), st[k] if len(st) > k else "no started line")
        if name == "OHCI" and expected_image:
            check_budget(j, lines, tag, cfg)
        want = [l for l in hcs_ls if re.match(r"HC \d+ %s %s ports=%u$" % (
            name, "running" if expected_image else "stopped", ports if expected_image else 0), l)]
        j.add("root ports (ls)", tag, len(want) > k, want[k] if len(want) > k else " | ".join(hcs_ls) or "no HC line")

    present = [d for d in cfg["devices"] if d["hc"].lower() in IMAGES[cfg["image"]] and
               (d["hub_port"] is None or any(h["hc"].lower() in IMAGES[cfg["image"]]
                                             for h in cfg["devices"] if h["role"] == "hub"))]
    absent = [d for d in cfg["devices"] if d not in present]
    for what, why in cfg.get("unread", []):
        r = g.hmp("info usb")
        usb = " / ".join(x.strip() for x in (r.get("return") or "").splitlines() if x.strip())
        j.add("device enumerated", what, None, "%s; info usb: %s" % (why, usb))
    for d in absent:
        j.add("device not served by this image", d["role"], None,
              "its controller %s is left out of image %s" % (d["hc"], cfg["image"]))

    # Devices at boot
    found = {}
    for d in present:
        a = tr.find(d)
        tag = "%s (%s, %s%s port %u%s)" % (d["role"], d["speed"], d["hc"],
                                            "" if d["hci"] is None else " #%u" % d["hci"], d["port"],
                                            "" if d["hub_port"] is None else ", hub port %u" % d["hub_port"])
        if a is None:
            j.add("device enumerated", tag, False, "no arrival of '%s' on that port" % d["product"])
            continue
        found[d["role"]] = a
        c = a["core"]
        j.add("device enumerated", tag, c["hc"] == d["hc"] and c["speed"] == d["speed"],
              "%s (controller #%u)" % (c["line"], a["hci"]))
        check_device(j, g, tag, a, d)
    hub = found.get("hub")
    if hub is not None:
        # on the contract a slot number is each controller's: read from the
        # hub's own line on
        hl = [l for l in g.since(hub["n"] if ct else 0) if re.search(r"device %u: hub with (\d+) ports" %
                                                                   hub.get("slot", hub["index"]), l)]
        j.add("hub class bound", "hub", bool(hl), hl[0] if hl else "no hub line")

    # Bulk: the storage devices through the test class
    for role in ("disk", "disk2", "disk3"):
        a = found.get(role)
        if a is None:
            continue
        out = g.cmd("tbot %u 1 %u" % (a["index"], 7 + a["index"]), 60) or []
        res = [l for l in out if "result" in l]
        inq = [l for l in out if " inquiry " in l]
        j.add("bulk: INQUIRY", role, bool(inq) and " inquiry 0 csw 0 len 36 type 00 vendor 'QEMU" in inq[0],
              inq[0] if inq else "no inquiry line")
        j.add("bulk: write and read one block", role, bool(res) and res[0].endswith("result pass"),
              " | ".join(l for l in out if " write " in l or " read " in l or "result" in l) or "no result")
        # many packets in one bulk OUT: 4 KB, then 64 KB, as a storage class writes a file
        for blocks in (8, 128):
            out = g.cmd("tbig %u 64 %u %u" % (a["index"], blocks, 3 + a["index"]), 60) or []
            res = [l for l in out if "result" in l]
            j.add("bulk: write and read %u KB in one command" % (blocks // 2), role,
                  bool(res) and res[0].endswith("result pass"),
                  " | ".join(l for l in out if l.startswith("TCLASS big")) or "no result")

    # Interrupt: keyboard and mouse reports
    a = found.get("kbd")
    if a is not None:
        mark = g.count()
        g.hmp("sendkey a")
        m = g.wait(r"^TCLASS int dev %u if \d+ report \d+ len 8 data 00 00 04" % a["index"], mark, 5)
        j.add("interrupt: key report", "kbd", m is not None,
              m.string if m else "no report with usage 04 ('a')")
    a = found.get("mouse")
    if a is not None:
        mark = g.count()
        g.hmp("mouse_move 10 -5")
        m = g.wait(r"^TCLASS int dev %u if \d+ report \d+ len \d+ data " % a["index"], mark, 5)
        j.add("interrupt: mouse report", "mouse", m is not None, m.string if m else "no report")

    check_sched(j, g, cfg, found)

    # Hot plug: a keyboard added and removed, each in turn
    for plug in cfg["plugs"]:
        e = plug["expect"]
        tag = "plugged kbd (%s, %s%s port %u%s)" % (e["speed"], e["hc"],
                                                   "" if e["hci"] is None else " #%u" % e["hci"], e["port"],
                                                   "" if e["hub_port"] is None else ", hub port %u" % e["hub_port"])
        if plug.get("unread"):
            j.add("hot plug: device enumerated", tag, None, plug["unread"])
            continue
        mark = g.count()
        r = g.qmp_cmd("device_add", **plug["args"])
        if "error" in r:
            j.add("hot plug: device_add", tag, False, json.dumps(r["error"]))
            continue
        g.wait(r"^TCLASS ctl dev ", mark, min(15.0, left(deadline)))
        time.sleep(0.5)
        a = tr.find(e, mark)
        j.add("hot plug: device enumerated", tag, a is not None and a["core"]["speed"] == e["speed"]
              and a["core"]["hc"] == e["hc"],
              "%s (controller #%u)" % (a["core"]["line"], a["hci"]) if a else "no arrival")
        if a is not None:
            check_device(j, g, tag, a, e)
            unplug(j, g, tr, plug["args"]["id"], tag, [a], deadline)
        else:
            g.qmp_cmd("device_del", id=plug["args"]["id"])

    # What QEMU refuses to attach (a full-speed device on an EHCI with no
    # companion): recorded as not read, with QEMU's answer
    for pr in cfg.get("probes", []):
        r = g.qmp_cmd("device_add", **pr["args"])
        if "error" in r:
            j.add(pr["what"], pr["args"]["driver"], None, "QEMU refused: " + r["error"].get("desc", ""))
        else:
            time.sleep(3)
            g.qmp_cmd("device_del", id=pr["args"]["id"])
            time.sleep(2)
            j.add(pr["what"], pr["args"]["driver"], None, "QEMU attached it; see the serial log")

    # Unplug: each device at boot, those behind the hub with it. A hub on a
    # UHCI companion of an EHCI loses every device behind it first: QEMU
    # 11.1.0 aborts when such a hub is removed with a device behind it
    # (record 0010, C, question 7 (a)), and that removal is not read.
    order = [d for d in present if d["role"] not in ("hub",) and d["hub_port"] is not None]
    on_companion = (hub is not None and any(d["role"] == "hub" and d["hc"] == "UHCI" for d in present)
                    and any(h == "EHCI" for h, _ in cfg["hcs"]))
    first = order if on_companion else order[:1]
    for d in first:
        a = found.get(d["role"])
        if a is not None:
            unplug(j, g, tr, d["qid"], d["role"], [a], deadline)
    if on_companion:
        j.add("unplug: hub with devices behind it on a UHCI companion", "hub", None,
              "not read: QEMU 11.1.0 aborts at that removal (record 0010, C); the devices behind "
              "the hub were removed before it")
    if hub is not None:
        children = [found[d["role"]] for d in present if d["hub_port"] is not None and d["role"] in found
                    and d not in first]
        unplug(j, g, tr, "hub", "hub and the devices behind it", [hub] + children, deadline)
    for d in present:
        if d["hub_port"] is None and d["role"] != "hub" and d["role"] in found:
            unplug(j, g, tr, d["qid"], d["role"], [found[d["role"]]], deadline)

    if cfg.get("irq"):
        check_irq_end(j, g, cfg, tr)

    # The test class's accounting, every device gone
    out = g.cmd("tacct") or []
    acct = [l for l in out if l.startswith("TCLASS acct")]
    ok = bool(acct) and re.search(r" devices 0 tracked 0 stale 0 .* open 0 ctlok \d+ ctlfail 0 ", acct[0]) is not None
    j.add("accounting: every device released, no pipe left open", "-", ok, acct[0] if acct else "no acct line")
    ls = g.cmd("ls") or []
    devs = [l for l in ls if l.startswith("DEV ")]
    j.add("no device left (ls)", "-", not devs, " | ".join(devs) or "no DEV line")
    errs = [l for l in g.since(0) if re.search(r"usbnt: .*(failed|error|timeout|did not)", l) and
            not re.search(r"usbnt: (%s) at .* failed to start \(-5\)$" % "|".join(
                n for n, _ in cfg["hcs"] if n.lower() not in IMAGES[cfg["image"]]), l)]
    j.add("no error line from the core", "-", not errs, " | ".join(errs[:4]) or "none")
    if ct:
        check_ct_stop(j, g, cfg)
    # QEMU's own log of what the guest did wrong (-d guest_errors), less the
    # fence's DMA failures between a start's halt and its reset
    gerr = guest_errors(g)
    if gerr is None:
        j.add("no guest error logged by QEMU", "-", None, "log not read")
    else:
        j.add("no guest error logged by QEMU", "-", not gerr, guest_evidence(g, gerr))


TSTOP = re.compile(r"^TSTOP hc (\d+) (\S+) (\S+) work (\d+) proven (\d) steps (\d+) kept (\d+) xferkept (\d+) "
                   r"keptdone (\d+) failed (\d+)$")


def check_ct_stop(j, g, cfg, failed=0):
    """The contract images (design record 0056, step 8): every controller
    that started stopped in the contract's order (rdcuhost.h; record 0056,
    section 5.5) by "tstop": the cancel word set, the work entry until
    idle, RdcuCtlStop with its halt proven, the step after the halt, the
    close, the release with its one notice that the kept transfers are
    told (none kept), the destroy; and no breach of the contract seen by the
    host in the whole run (cthost.c's "harness: contract:" lines). failed:
    the failure notices (RdcuSvcReportFailed) a controller is to have made,
    1 where QEMU stopped it (ohci-out-unlimited's emulator limit)."""
    started = []
    for l in g.since(0):
        s = re.match(r"^harness: (\S+) at (\S+) started, ", l)
        # a controller started again (a sleep's fallback) counted once
        if s and "%s %s" % (s.group(1), s.group(2)) not in started:
            started.append("%s %s" % (s.group(1), s.group(2)))
    out = g.cmd("tstop", 60) or []
    stops = [TSTOP.match(l) for l in out]
    stops = dict(("%s %s" % (m.group(2), m.group(3)), m) for m in stops if m)
    for name in started:
        m = stops.get(name)
        j.add("stopped in the contract's order: halt proven, steps 1-2-3, released with no kept transfer, "
              "destroyed%s" % (", its failure told once" if failed else ""), name,
              m is not None and m.group(5) == "1" and m.group(6) == "123" and m.group(7) == "0" and
              m.group(8) == "0" and m.group(9) == "1" and m.group(10) == str(failed),
              m.string if m else "no TSTOP line")
    done = [l for l in out if l.startswith("TSTOP done")]
    j.add("every controller stopped", "-", bool(started) and len(stops) == len(started) and bool(done),
          "%u started, %u stopped; %s" % (len(started), len(stops), done[0] if done else "no TSTOP done line"))
    breach = [l for l in g.since(0) if l.startswith("harness: contract:")]
    j.add("no breach of the contract seen by the host", "-", not breach, " | ".join(breach[:4]) or "none")


IRQ_FUNC = re.compile(r"^harness: irq: 00:([0-9a-f]{2})\.(\d) class ([0-9a-f]{6}) pin (\w) line (\d+) "
                      r"(level|edge) msi (on|off) msix (on|off)$")


def check_irq_setup(j, g, cfg):
    """Design record 0049, section 4.2: the 8259s remapped and interrupts
    on before the cores start; each controller function's line
    level-triggered, with MSI and MSI-X off."""
    lines = g.since(0)
    on = [l for l in lines if l.startswith("harness: irq: on,")]
    j.add("interrupts: 8259s at 20h-2Fh, interrupts on before the start", "-", bool(on),
          on[0] if on else "no 'harness: irq: on' line")
    funcs = [IRQ_FUNC.match(l) for l in lines]
    funcs = [m for m in funcs if m]
    j.add("interrupts: a line for each controller function", "-", len(funcs) == len(cfg["hcs"]),
          "%u lines for %u controllers" % (len(funcs), len(cfg["hcs"])))
    for m in funcs:
        j.add("interrupts: line level-triggered, MSI and MSI-X off",
              "00:%s.%s line %s" % (m.group(1), m.group(2), m.group(5)),
              m.group(6) == "level" and m.group(7) == "off" and m.group(8) == "off", m.string)


def check_irq_end(j, g, cfg, tr):
    """Design record 0049, section 4.2: tirq's counts at the end of the
    run. Each controller that served a device claimed its interrupt; no
    line was masked by the storm guard; every deferred run of the
    harness's poll points followed a claim; no processor exception."""
    out = g.cmd("tirq") or []
    head = [re.match(r"^TIRQ mode (\d+) plant (\d+) lines (\w+) elcr (\w+) polls (\d+) skipped (\d+) "
                     r"spurious7 (\d+) spurious15 (\d+)$", l) for l in out]
    head = [m for m in head if m]
    lns = [re.match(r"^TIRQ line (\d+) count (\d+) claimed (\d+) unclaimed (\d+) storm (\d+)$", l) for l in out]
    lns = [m for m in lns if m]
    hcs = [re.match(r"^TIRQ hc (\d+) (\S+) (\S+) line (\d+) (\w+) claims (\d+)$", l) for l in out]
    hcs = dict((int(m.group(1)), m) for m in hcs if m)
    if not head:
        j.add("interrupts: counts read (tirq)", "-", False, "no TIRQ line")
        return
    h = head[0]
    served = sorted(set(a["hci"] for a in tr.arrivals()))
    log = g.since(0)
    # each running controller switched on after UsbInit (design record
    # 0052, section 9.5)
    on = [re.match(r"^harness: irq: switched on (\S+) (\S+) \((-?\d+)\)$", l) for l in log]
    on = [m for m in on if m]
    j.add("interrupts: each controller switched on after its start (record 0052)", "-",
          bool(on) and all(m.group(3) == "0" for m in on), " | ".join(m.string for m in on) or "no switch logged")
    for i in served:
        m = hcs.get(i)
        j.add("interrupts: delivered and claimed", "%s #%u" % (m.group(2) if m else "?", i),
              m is not None and int(m.group(6)) > 0,
              m.string if m else "no TIRQ hc line for controller #%u" % i)
    storm = [m for m in lns if m.group(5) != "0"]
    j.add("interrupts: no line masked by the storm guard (1,000 unclaimed in a row)", "-",
          bool(lns) and not storm, " | ".join(m.string for m in lns) or "no TIRQ line line")
    claims = sum(int(m.group(6)) for m in hcs.values())
    polls, skipped = int(h.group(5)), int(h.group(6))
    j.add("interrupts: the harness's polls ran only after a claim", "-",
          h.group(1) == "1" and 0 < polls <= claims and skipped > 0,
          "%u deferred runs, %u claims, %u poll points passed with no claim pending" % (polls, claims, skipped))
    exc = [l for l in g.since(0) if l.startswith("harness: exception")]
    j.add("no processor exception", "-", not exc, exc[0] if exc else "none")


def sched_period(speed, interval):
    """The polling period in microframes of design record 0021, section 3,
    written here from USB 2.0, section 9.6.6 as the runner's own: full and
    low speed the largest power of two frames not above bInterval (0 read
    as 1), at most 32; high speed 2^(bInterval-1) microframes, bInterval
    within 1 to 16, at most 256."""
    if speed == 2:
        b = min(max(interval, 1), 16)
        return min(1 << (b - 1), 256)
    b = max(interval, 1)
    p = 1
    while p * 2 <= b and p * 2 <= 32:
        p *= 2
    return p * 8


def check_sched(j, g, cfg, found):
    """tsched (design record 0021): the UHCI, OHCI and EHCI cores' periodic
    lists of frames 0 to 31 as the test class reads them from memory, and
    each HID pipe reached in the frames, and on EHCI the microframes, of its
    period and no other. A reading of the core's layout in the emulator's
    memory, not of what the emulated controller visits. Every controller of
    those kinds the image runs must answer with its 32 frames, and the
    keyboard and the mouse found at boot each with a pipe record, or the
    check fails: no answer is not a pass."""
    out = g.cmd("tsched", 30) or []
    frames = {}
    for l in out:
        m = re.match(r"^TCLASS sched hc (\d+) (\w+) frame (\d+)((?: \S+)*) (end|more)$", l)
        if m:
            frames[(int(m.group(1)), int(m.group(3)))] = (m.group(2), m.group(4).split(), m.group(5))
    pipes = [re.match(r"^TCLASS sched pipe dev (\d+) hc (\d+) speed (\d+) ep (\w+) interval (\d+) desc (\w+)$", l)
             for l in out]
    pipes = [p for p in pipes if p]
    want_hcs = sorted(n for n, _ in cfg["hcs"]
                      if n in ("UHCI", "OHCI", "EHCI") and n.lower() in IMAGES[cfg["image"]])
    got_hcs = sorted(frames[k][0] for k in frames if k[1] == 0)
    want_devs = sorted(found[r]["index"] for r in ("kbd", "mouse")
                       if r in found and found[r]["core"]["hc"] in ("UHCI", "OHCI", "EHCI"))
    got_devs = sorted(set(int(p.group(1)) for p in pipes))
    if not want_hcs and not want_devs:
        return
    j.add("periodic tree (tsched): every controller and HID pipe answered", "-",
          bool(out) and any(l.startswith("TCLASS sched done") for l in out) and got_hcs == want_hcs
          and all(d in got_devs for d in want_devs),
          "controllers %s of %s, HID devices %s of %s" % (" ".join(got_hcs) or "none", " ".join(want_hcs) or "none",
                                                          " ".join(map(str, got_devs)) or "none",
                                                          " ".join(map(str, want_devs)) or "none"))
    hcs = sorted(set(k[0] for k in frames))
    for hc in hcs:
        name = frames[(hc, 0)][0]
        whole = all((hc, f) in frames and frames[(hc, f)][2] == "end" for f in range(32))
        smask = True
        if name == "EHCI":
            for f in range(32):
                for el in frames.get((hc, f), ("", [], ""))[1]:
                    if el.startswith("q") and el.endswith("/00"):
                        smask = False
        j.add("periodic tree (tsched): every frame's list read to its end%s" %
              (", no queue head with S-mask 0" if name == "EHCI" else ""), "%s #%u" % (name, hc),
              whole and smask, "%u frames read" % len([f for f in range(32) if (hc, f) in frames]))
    for p in pipes:
        dev, hc, speed, ep, interval, desc = (int(p.group(1)), int(p.group(2)), int(p.group(3)), p.group(4),
                                              int(p.group(5)), p.group(6))
        if (hc, 0) not in frames:
            continue
        name = frames[(hc, 0)][0]
        per = sched_period(speed, interval)
        polled = []
        for f in range(32):
            for el in frames[(hc, f)][1]:
                if el[1:9] != desc:
                    continue
                if name == "EHCI":
                    mask = int(el.split("/")[1], 16)
                    polled.extend(f * 8 + u for u in range(8) if mask & (1 << u))
                else:
                    polled.append(f * 8)
        want = 256 // per
        ok = len(polled) == want and all((x - polled[0]) % per == 0 for x in polled)
        j.add("periodic tree (tsched): interrupt endpoint polled every %u microframes" % per,
              "dev %u ep %s bInterval %u (%s #%u)" % (dev, ep, interval, name, hc), ok,
              "%u of 256 microframes of frames 0 to 31, first %s" % (len(polled), polled[0] if polled else "-"))


def check_budget(j, lines, tag, cfg):
    m = re.search(r"%s=(\d+)" % OUT_SETTING, cfg["append"])
    logged = [l for l in lines if "ohci: OUT transfers in parts of at most" in l]
    if m:
        ok = bool(logged) and logged[0].endswith("at most %s packets" % m.group(1))
        j.add("OUT packet budget set (%s=%s)" % (OUT_SETTING, m.group(1)), tag, ok,
              logged[0] if logged else "no budget line")
    else:
        j.add("no OUT packet budget", tag, not logged, logged[0] if logged else "no budget line")


def guest_errors(g):
    """QEMU's guest errors, each with its offset in the log, less the DMA
    failures inside a window of DMA_FAILED's (g.excused counts them); with
    --plant-guest-error, one DMA failure line planted past the log's end,
    outside every window, which must fail the check."""
    try:
        with open(g.guest_log, "rb") as f:
            data = f.read()
    except OSError:
        return None
    lines = []
    off = 0
    for raw in data.split(b"\n"):
        lines.append((off, raw.decode("latin1").strip()))
        off += len(raw) + 1
    if g.plant:
        lines.append((len(data) + 1, "xhci_dma_read_u32s: DMA memory access failed! (planted by --plant-guest-error)"))
    with g.lock:
        windows = list(g.dma_windows)
    out = []
    g.excused = 0
    for o, text in lines:
        if not text:
            continue
        if DMA_FAILED in text and any(a <= o < b for a, b in windows):
            g.excused += 1
            continue
        out.append(text)
    return out


def guest_evidence(g, gerr):
    note = "" if not getattr(g, "excused", 0) else "; %u DMA failure line(s) before the reset of a controller found running accepted" % g.excused
    return (" | ".join(gerr[:4]) or "none") + note


def boot(j, g, cfg, deadline):
    """Ready, the controller started and its budget line; the arrivals."""
    if g.wait(r"^harness: ready$", 0, min(120.0, left(deadline))) is None:
        j.add("harness ready", "-", False, "no 'harness: ready' line")
        return None
    g.wait(r"^READY$", 0, 5)
    time.sleep(1.0)
    g.cmd("work")
    lines = g.since(0)
    st = [l for l in lines if re.search(r"ohci: 3 ports", l)]
    j.add("controller started", "OHCI", bool(st), st[0] if st else "no start line")
    check_budget(j, lines, "OHCI", cfg)
    return Tracker(g).arrivals()


def bot_index(g, a):
    for l in g.since(0):
        m = re.match(r"^TCLASS bot dev (\d+) if ", l)
        if m:
            return int(m.group(1))
    return None


def drive_parts(j, g, cfg, deadline):
    arr = boot(j, g, cfg, deadline)
    if arr is None:
        return
    disk = bot_index(g, arr)
    net = [a for a in arr if a["core"] and "Network" in a["product"] or "RNDIS" in a["product"]]
    u2f = [a for a in arr if "U2F" in a["product"]]
    j.add("devices enumerated", "-", disk is not None and bool(net) and bool(u2f),
          " | ".join(a["line"] for a in arr) or "no arrival")
    if disk is not None:
        def tbot(what):
            out = g.cmd("tbot %u 1 9" % disk, 60) or []
            res = [l for l in out if "result" in l]
            j.add("bulk: one block written and read %s" % what, "disk", bool(res) and res[0].endswith("result pass"),
                  res[0] if res else "no result")
        tbot("first")
        out = g.cmd("tbig %u 64 128 11" % disk, 60) or []
        res = [l for l in out if "result" in l]
        j.add("bulk: 64 KB written in 32 parts and read, compared (the toggle carried across parts; "
              "QEMU does not check toggles)", "disk", bool(res) and res[0].endswith("result pass"),
              " | ".join(l for l in out if l.startswith("TCLASS big")) or "no result")
        for wait, what in ((20, "at a part boundary (20 ms, no poll)"), (0, "before the first part retired")):
            out = g.cmd("tcancel %u 256 8 %u" % (disk, wait), 60) or []
            line = [l for l in out if l.startswith("TCLASS cancel dev") and " completions " in l]
            m = re.search(r" queued (\d+) before (\d+) completions (\d+) status (-?\d+) len (\d+)", line[0]) \
                if line else None
            ok = m is not None and m.group(2) == "0" and m.group(3) == "1" and m.group(4) == "-4" \
                and m.group(5) == "0"
            j.add("cancel %s: one completion, aborted, length 0" % what, "disk", ok,
                  " | ".join(l for l in out if l.startswith("TCLASS cancel")) or "no result")
            tbot("after the cancel %s" % what)
        out = g.cmd("tover %u 512" % disk, 60) or []
        w = [l for l in out if " over dev " in l and " write " in l]
        r = [l for l in out if " over dev " in l and " read " in l]
        j.add("bulk: an error on the second part (4,096 sent, the device takes 2,048 and stalls): stall, length 2,048",
              "disk", bool(w) and " write -1 len 2048 " in w[0], " | ".join(l for l in out if "TCLASS over" in l)
              or "no result")
        j.add("bulk: the 2,048 bytes of the first part read back and compared", "disk",
              bool(r) and r[0].endswith(" bad 0") and " len 2048 " in r[0], r[0] if r else "no result")
        tbot("after the error")
    if net:
        out = g.cmd("tctlout %u 2048" % net[0]["index"], 60) or []
        line = [l for l in out if l.startswith("TCLASS ctlout")]
        ok = bool(line) and " send 0 len 2048 " in line[0] and " type 80000008 id %08x " % rndis_id(2048) in line[0]
        j.add("control OUT of 2,048 bytes (32 data packets) as one request, answered by its RequestID",
              "net", ok, line[0] if line else "no result")
    if u2f:
        out = g.cmd("tintout %u 4096" % u2f[0]["index"], 60) or []
        line = [l for l in out if l.startswith("TCLASS intout")]
        j.add("interrupt OUT of 4,096 bytes (64 packets)", "u2f",
              bool(line) and " send 0 len 4096" in line[0], line[0] if line else "no result")
    errs = [l for l in g.since(0) if re.search(r"usbnt: .*(failed|error|timeout|did not)", l)]
    j.add("no error line from the core", "-", not errs, " | ".join(errs[:4]) or "none")
    if cfg.get("ct"):
        check_ct_stop(j, g, cfg)
    gerr = guest_errors(g)
    j.add("no guest error logged by QEMU", "-", None if gerr is None else not gerr,
          "log not read" if gerr is None else guest_evidence(g, gerr))


def drive_unlimited(j, g, cfg, deadline):
    arr = boot(j, g, cfg, deadline)
    if arr is None:
        return
    disk = bot_index(g, arr)
    if disk is None:
        j.add("storage device bound", "disk", False, "no bot line")
        return
    out = g.cmd("tbot %u 1 9" % disk, 60) or []
    res = [l for l in out if "result" in l]
    j.add("bulk: one block written and read (8 packets)", "disk", bool(res) and res[0].endswith("result pass"),
          res[0] if res else "no result")
    # last on this machine: with no budget, the parent's TDs
    out = g.cmd("tbig %u 64 128 5" % disk, 60) or []
    res = [l for l in out if "result" in l]
    time.sleep(0.5)
    gerr = guest_errors(g) or []
    ev = " | ".join(l for l in out if l.startswith("TCLASS big")) or "no result"
    limit = False
    if bool(res) and res[0].endswith("result pass") and not gerr:
        j.add("bulk: 64 KB written with no budget", "disk", True, ev)
    elif any(QEMU_LIMIT in l for l in gerr):
        limit = True
        j.add("bulk: 64 KB written with no budget", "disk", None,
              "not read / emulator limit: QEMU stopped the controller (%s; QEMU commit 98e5a8eb); %s"
              % (QEMU_LIMIT, ev))
    else:
        j.add("bulk: 64 KB written with no budget", "disk", False, ev + " | " + " | ".join(gerr[:4]))
    if cfg.get("ct"):
        check_ct_stop(j, g, cfg, 1 if limit else 0)


# UHCI's control chain in a guest (design record 0055, section 11; roadmap
# task 3.35-2): the test device usb-ctlsplit, a device of an altered QEMU
# (docs/testing/control-data-split.md), named by --ctl-qemu.
CTL_DEVICE = "usb-ctlsplit"
CTL_PRODUCT = "ctlsplit test"
# (name, wTotalLength, control packet bytes, root port, hub port)
CTL_CFG = [("csa", 4104, 8, 1, None), ("csb", 2600, 64, 2, 1), ("csc", 65535, 8, 2, 2)]
UHCI_MAX_CONTROL = 4096
RDCU_OK, RDCU_E_STALL, RDCU_E_PARAM = 0, -1, -7
RDCU_CTL_NOT_SENT = 3
CTLLONG = re.compile(r"^TCLASS ctllong dev (\d+) op (\w+) len (\d+) arg (\d+) seed (\d+) maxpacket (\d+) "
                     r"submit (-?\d+) status (-?\d+) actual (\d+) bad (\d+) past (\d+) hash (\w+)$")
CTLCOUNTS = re.compile(r"^TCLASS ctlcounts dev (\d+) r (-?\d+) len (\d+) counts((?: \d+){12})$")
REFUSED = re.compile(r"UHCI client control length 4097 exceeds 4096$")
CTLENUM = re.compile(r"^TCLASS ctlenumcfg dev (\d+) len (\d+) total (\d+) hash (\w+)$")
# the device's counts (dev-ctlsplit.c, request C3h)
CN = dict((k, i) for i, k in enumerate(["setups", "ins", "out_good", "out_bad", "out_len", "out_wrong",
                                        "stalls", "cfg_reads", "cfg_len", "max_wlength", "last_extra_in",
                                        "last_status"]))


def rndis_id(length):
    """tctlout's RequestID for a message of length bytes (cttclass.c)"""
    return 0x12340000 | length


def ctl_config_bytes(total):
    """usb-ctlsplit's configuration descriptor of total bytes, as
    dev-ctlsplit.c builds it."""
    if total < 18 or total == 19:
        raise ValueError("no configuration of %u bytes: 18, or 20 and more" % total)
    c = bytearray(total)
    c[0:9] = bytes([9, 2, total & 0xFF, total >> 8, 1, 1, 0, 0xC0, 50])
    c[9:18] = bytes([9, 4, 0, 0, 0, 0xFF, 0xC5, 0, 0])
    o = 18
    while o < total:
        left_ = total - o
        n = 255 if left_ > 255 else left_
        if left_ > 255 and left_ - 255 < 2:
            n = 253
        c[o] = n
        c[o + 1] = 0xC5
        for k in range(2, n):
            c[o + k] = ((o + k) * 7 + ((o + k) >> 8) * 13) & 0xFF
        o += n
    return bytes(c)


def fnv1a(b):
    h = 0x811C9DC5
    for x in b:
        h = ((h ^ x) * 0x01000193) & 0xFFFFFFFF
    return h


def drive_uhcichain(j, g, cfg, deadline):
    def end_of(most):
        """the end of `most` seconds from now, none past the configuration's time"""
        return min(time.time() + most, deadline)

    def left(end):
        return max(0.0, end - time.time())

    # Guest.wait polls every 50 ms: a line found after its time is not taken
    end = end_of(120.0)
    if g.wait(r"^harness: ready$", 0, left(end)) is None or time.time() > end:
        j.add("harness ready", "-", False, "no 'harness: ready' line within the configuration's time")
        return
    end = end_of(5.0)
    if g.wait(r"^READY$", 0, left(end)) is None or time.time() > end:
        j.add("harness ready", "-", False, "no READY after 'harness: ready' within the configuration's time")
        return

    def cmd(line, timeout=60.0, until=None):
        end = min(deadline, until) if until is not None else deadline
        if end - time.time() < 1.0:
            raise RuntimeError("the time ran out before '%s'" % line)
        end = min(end, time.time() + timeout)
        most = left(end)
        out = g.cmd(line, most)
        if out is None or time.time() > end:
            # a late answer would be read as the next command's: stop here
            raise RuntimeError("no READY after '%s' within %.0f s" % (line, most))
        return out

    def at(root, pos):
        for a in arr:
            c = a["core"]
            if c and c["root"] == root and (c["behind"] if pos else not c["behind"]) and \
                    (pos is None or c["pos"] == pos):
                return a
        return None
    want = [(root, pos) for _, _, _, root, pos in CTL_CFG] + [(2, 3)]
    t_end = end_of(120.0)
    arr = []
    while True:
        if t_end - time.time() < 1.0:
            break
        cmd("work", until=t_end)
        arr = [a for a in Tracker(g).arrivals() if a.get("index") is not None]
        if all(at(r, p) for r, p in want):
            break
        time.sleep(max(0.0, min(1.0, t_end - time.time())))
    lines = g.since(0)
    st = [l for l in lines if re.search(r"uhci: 2 ports", l)]
    j.add("controller started", "UHCI", bool(st), st[0] if st else "no start line")
    devs = {}
    for name, total, mp, root, pos in CTL_CFG:
        a = at(root, pos)
        ok = a is not None and a["product"] == CTL_PRODUCT
        j.add("enumerated: %s, packets of %u, configuration of %u bytes" % (CTL_DEVICE, mp, total), name, ok,
              a["line"] if a else "no arrival")
        if ok:
            devs[name] = a["index"]
    net = at(2, 3)
    j.add("enumerated: usb-net", "net", net is not None and ("RNDIS" in net["product"] or
                                                             "Network" in net["product"]),
          net["line"] if net else "no arrival")
    seed = [1]
    logged = []         # of each request of 4,097 bytes, the core's lines in its own reply
    # the op each command's line names (cttclass.c): the request, "c" through RdcuDevControl
    ops = {"in": "c1", "dcin": "c1c", "out": "c2", "install": "c6", "outstall": "c7", "cfg": "06"}

    def run(name, op, length, arg=0):
        seed[0] = (seed[0] * 37 + 11) % 251
        # what the line must name: "cfg" sends its own wValue, the configuration's type, as the seed
        sent = (devs[name], ops[op], length, arg, 0x200 if op == "cfg" else seed[0])
        out = cmd("tctllong %u %s %u %u %u" % (devs[name], op, length, arg, seed[0]))
        if length == UHCI_MAX_CONTROL + 1:
            logged.append(sum(1 for l in out if REFUSED.search(l)))
        for l in out:
            m = CTLLONG.match(l)
            if m and (int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4)), int(m.group(5))) == sent:
                return {"submit": int(m.group(7)), "status": int(m.group(8)), "actual": int(m.group(9)),
                        "bad": int(m.group(10)), "past": int(m.group(11)), "hash": int(m.group(12), 16),
                        "maxpacket": int(m.group(6)), "line": l}
        return {"line": " | ".join(out[-2:]) or "no result"}

    def counts(name):
        out = cmd("tctllong %u counts 0 0 0" % devs[name], 30)
        for l in out:
            m = CTLCOUNTS.match(l)
            if m and int(m.group(1)) == devs[name] and int(m.group(2)) == 0 and int(m.group(3)) == 48:
                return [int(x) for x in m.group(4).split()], l
        return None, " | ".join(out[-2:]) or "no result"

    def whole(name, what):
        r = run(name, "in", UHCI_MAX_CONTROL, UHCI_MAX_CONTROL)
        j.add("after %s: a whole IN of 4,096 bytes" % what, name,
              r.get("status") == RDCU_OK and r.get("actual") == UHCI_MAX_CONTROL and r.get("bad") == 0 and
              r.get("past") == 0, r["line"])

    for name, total, mp, root, pos in CTL_CFG:
        if name not in devs:
            continue
        exp = ctl_config_bytes(total)
        # the enumeration's read: in batches where more than 512 packets
        out = cmd("tctllong %u enumcfg 0 0 0" % devs[name], 30)
        m = [CTLENUM.match(l) for l in out]
        m = [x for x in m if x and int(x.group(1)) == devs[name]]
        packets = (total + mp - 1) // mp
        j.add("enumeration read the configuration of %u bytes (%u packets of %u, %s): length and hash" %
              (total, packets, mp, "within the 512 data packets of a chain" if packets <= 512 else
               "more than the 512 data packets of a chain: the refill"), name,
              bool(m) and int(m[0].group(2)) == total and int(m[0].group(3)) == total and
              int(m[0].group(4), 16) == fnv1a(exp), m[0].group(0) if m else " | ".join(out[-2:]) or "no result")
        # a client's configuration read: 4,096 bytes or the whole
        want = min(total, UHCI_MAX_CONTROL)
        r = run(name, "cfg", UHCI_MAX_CONTROL)
        j.add("client GET_DESCRIPTOR(configuration) of 4,096: %u bytes in %u packets, length and hash" %
              (want, (want + mp - 1) // mp), name,
              r.get("status") == RDCU_OK and r.get("actual") == want and r.get("past") == 0 and
              r.get("hash") == fnv1a(exp[:want]), r["line"])
        if r.get("maxpacket") is not None:
            j.add("control packets of %u bytes" % mp, name, r["maxpacket"] == mp, r["line"])
        c0, ev = counts(name)
        outs = []
        for length in (2049, 4095, UHCI_MAX_CONTROL):
            r = run(name, "in", length, length)
            j.add("control IN of %u bytes (%u packets)" % (length, (length + mp - 1) // mp), name,
                  r.get("status") == RDCU_OK and r.get("actual") == length and r.get("bad") == 0 and
                  r.get("past") == 0, r["line"])
            r = run(name, "out", length)
            j.add("control OUT of %u bytes (%u packets), the device's compare good" %
                  (length, (length + mp - 1) // mp), name,
                  r.get("status") == RDCU_OK and r.get("actual") == length and r.get("bad") == 0 and
                  r.get("past") == 0, r["line"])
        c1, ev1 = counts(name)
        j.add("the device's counts: three OUTs taken good, none wrong, the last of 4,096 bytes", name,
              c0 is not None and c1 is not None and c1[CN["out_good"]] - c0[CN["out_good"]] == 3 and
              c1[CN["out_bad"]] == c0[CN["out_bad"]] and c1[CN["out_len"]] == UHCI_MAX_CONTROL and
              c1[CN["out_wrong"]] == 0, ev1)
        # 4,097: refused by the core, nothing at the device (its counts
        # cleared first, so that the largest wLength is of what follows)
        clr = cmd("tctllong %u clear 0 0 0" % devs[name], 30)
        j.add("the device's counts cleared", name, any(l == "TCLASS ctlclear dev %u r 0" % devs[name] for l in clr),
              " | ".join(clr) or "no result")
        r1 = run(name, "in", UHCI_MAX_CONTROL + 1, UHCI_MAX_CONTROL + 1)
        r2 = run(name, "out", UHCI_MAX_CONTROL + 1)
        r3 = run(name, "dcin", UHCI_MAX_CONTROL + 1, UHCI_MAX_CONTROL + 1)
        r4 = run(name, "cfg", UHCI_MAX_CONTROL + 1)
        c2, ev2 = counts(name)
        j.add("4,097 bytes IN, OUT and GET_DESCRIPTOR through RdcuXferSubmit: RDCU_E_PARAM, nothing moved", name,
              all(r.get("submit") == RDCU_E_PARAM and r.get("actual") == 0 and r.get("bad") == 0 and r.get("past") == 0
                  for r in (r1, r2, r4)), " | ".join(r["line"] for r in (r1, r2, r4)))
        j.add("4,097 bytes IN through RdcuDevControl: RDCU_CTL_NOT_SENT, 0 bytes", name,
              r3.get("submit") == RDCU_CTL_NOT_SENT and r3.get("actual") == 0, r3["line"])
        # the four refusals sent no SETUP: only the counts request, of 48
        # bytes, since the clear
        j.add("no SETUP of a refused request reached the device", name,
              c2 is not None and c2[CN["setups"]] == 1 and c2[CN["max_wlength"]] == 48, ev2)
        # short data stages in the middle of the chain, and at its end
        shorts = (1, 1001, 2048, 4095) if mp == 8 else (100, 2048, 4095)
        for n in shorts:
            r = run(name, "in", UHCI_MAX_CONTROL, n)
            j.add("control IN of 4,096 answered with %u bytes (short at packet %u of %u)" %
                  (n, n // mp + 1, UHCI_MAX_CONTROL // mp),
                  name, r.get("status") == RDCU_OK and r.get("actual") == n and r.get("bad") == 0 and
                  r.get("past") == 0, r["line"])
            # the device's count of IN tokens after the stage it cut short:
            # the zero-length packet where it ended at a whole packet, else none
            extra = 1 if n % mp == 0 else 0
            cs, evs = counts(name)
            j.add("the data ended at %u, %s, then its STATUS completed" %
                  (n, "at a whole packet: one IN token more, for the zero-length packet" if extra else
                   "in a short packet: no IN token more"),
                  name, cs is not None and cs[CN["last_extra_in"]] == extra and cs[CN["last_status"]] == 1, evs)
        whole(name, "the short INs (and the counts read after each)")
        # stalls in the middle of the chain
        stalls = ((2001, "install"), (3000, "outstall"), (0, "install"), (4095, "outstall")) if mp == 8 else \
            ((100, "install"), (0, "outstall"), (4000, "install"))
        for i, (at_, op) in enumerate(stalls):
            r = run(name, op, UHCI_MAX_CONTROL, at_)
            moved = (at_ // mp) * mp
            j.add("control %s of 4,096 stalled at byte %u: RDCU_E_STALL, the %u bytes before the stalled packet" %
                  ("IN" if op == "install" else "OUT", at_, moved), name,
                  r.get("status") == RDCU_E_STALL and r.get("actual") == moved and r.get("bad") == 0 and
                  r.get("past") == 0, r["line"])
            whole(name, "the stall at %u" % at_)
            # none before since the counts were cleared; a stall of the SETUP is not counted
            cs, evs = counts(name)
            j.add("the stall at %u was the device's, in the data stage" % at_, name,
                  cs is not None and cs[CN["stalls"]] == i + 1, evs)
    if net is not None:
        idx = net["index"]
        for ln in (2048, 4096):
            out = cmd("tctlout %u %u" % (idx, ln))
            line = [l for l in out if l.startswith("TCLASS ctlout dev %u " % idx)]
            ok = bool(line) and (" send 0 len %u " % ln) in line[0] and \
                (" len 16 type 80000008 id %08x rstatus 00000000 submit 0" % rndis_id(ln)) in line[0]
            j.add("RNDIS control OUT of %u bytes as one request, answered by its RequestID" % ln, "net", ok,
                  line[0] if line else "no result")
        out = cmd("tctlout %u %u" % (idx, UHCI_MAX_CONTROL + 1))
        logged.append(sum(1 for l in out if REFUSED.search(l)))
        line = [l for l in out if l.startswith("TCLASS ctlout dev %u " % idx)]
        # its read of a response gets the one zero byte of an empty queue: no
        # answer left over from a request before it that ran twice
        j.add("RNDIS control OUT of 4,097 bytes refused by the core: RDCU_E_PARAM at the submit, no response waiting",
              "net", bool(line) and " send -7 len 0 response 0 len 1 type 00000000 id 00000000 " in line[0] and
              line[0].endswith(" submit -7 first 00"),
              line[0] if line else " | ".join(out[-2:]))
    lines = g.since(0)
    refused = [l for l in lines if REFUSED.search(l)]
    j.add("the core's one line for each refusal of 4,097 (UHCI's MaxControl)", "-",
          len(logged) == 4 * len(devs) + (1 if net is not None else 0) and all(n == 1 for n in logged) and
          len(refused) == len(logged),
          "%u lines, by request %s: %s" % (len(refused), " ".join(str(n) for n in logged),
                                           refused[0] if refused else "none"))
    errs = [l for l in lines if re.search(r"usbnt: .*(failed|error|timeout|did not|too short)", l)]
    j.add("no error line from the core", "-", not errs, " | ".join(errs[:4]) or "none")
    check_ct_stop(j, g, cfg)
    gerr = guest_errors(g)
    j.add("no guest error logged by QEMU", "-", None if gerr is None else not gerr,
          "log not read" if gerr is None else guest_evidence(g, gerr))


def has_ctl_device(qemu):
    """(True, ...) where QEMU lists the device; (False, why) otherwise,
    the probe's own failure told apart from a list without it."""
    if not qemu:
        return False, "no --ctl-qemu"
    try:
        p = subprocess.run([qemu, "-device", "help"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    except (OSError, subprocess.SubprocessError) as e:
        return False, "%s -device help failed: %s" % (qemu, e)
    if p.returncode != 0:
        return False, "%s -device help exited %d" % (qemu, p.returncode)
    if ('"%s"' % CTL_DEVICE) not in p.stdout.decode("ascii", "replace"):
        return False, "%s lists no device %s" % (qemu, CTL_DEVICE)
    return True, qemu


SLEEP_HC = re.compile(r"^TSLEEP hc (\d+) (\S+) (\S+) running (\d) sleeping (\d) priv (\d) kept (\d) devices (\d+) "
                      r"cmd (\w+) sts (\w+) intr (\w+) configflag (\w+)$")
SLEEP_PORT = re.compile(r"^TSLEEP port (\d+) (\d+) portsc (\w+) dev (-?\d+)$")
LOSE = re.compile(r"^TSLEEP lose (\d+) (cf|reset) (done|timeout) configflag (\w+) cmd (\w+)$")
ERR_LOST = -12          # usbnt.h's USB_ERR_LOST
ERR_LOST_CT = -16       # rdcuhost.h's RDCU_E_LOST


def removed_since(g, tr, a, mark):
    """The removal line of a's device at or after mark: on the contract
    images the tracker's, which reads each controller's slots apart."""
    if getattr(g, "ct", False):
        for b in tr.arrivals():
            if b["n"] == a["n"] and b["removed"] is not None and b["removed"] >= mark:
                return g.since(0)[b["removed"]]
        return None
    rm = [l for l in g.since(mark) if re.search(r"device %u: removed$" % a["index"], l)]
    return rm[0] if rm else None
# EHCI 1.0, sections 2.3.1, 2.3.2 and 2.3.9
CMD_RS, CMD_SCHED, STS_HALTED = 0x1, 0x30, 0x1000
PORT_PED, PORT_FPR, PORT_SUSPEND, PORT_OWNER, PORT_CHANGES = 0x4, 0x40, 0x80, 0x2000, 0x2A


def sleep_state(out):
    """tsstate's lines: each EHCI's marks and registers, its ports, by
    index."""
    hcs = {}
    for l in out or []:
        m = SLEEP_HC.match(l)
        if m:
            k = ("running", "sleeping", "priv", "kept", "devices")
            h = dict(zip(k, (int(x) for x in m.groups()[3:8])))
            h.update(dict(zip(("cmd", "sts", "intr", "configflag"), (int(x, 16) for x in m.groups()[8:12]))))
            h.update({"at": m.group(3), "line": l, "ports": {}})
            hcs[int(m.group(1))] = h
            continue
        m = SLEEP_PORT.match(l)
        if m and int(m.group(1)) in hcs:
            hcs[int(m.group(1))]["ports"][int(m.group(2))] = (int(m.group(3), 16), int(m.group(4)))
    return hcs


def sleep_frames(g):
    """tsframes's pairs by index, and the number of its lines (a
    duplicate counted)."""
    out = {}
    n = 0
    for l in g.cmd("tsframes") or []:
        m = re.match(r"^TSLEEP frindex (\d+) (\w+) (\w+)$", l)
        if m:
            n += 1
            out[int(m.group(1))] = (int(m.group(2), 16), int(m.group(3), 16), l)
    return out, n


def sleep_whole(j, cfg, what, out, hcs, fr=None, ans=None):
    """Every record a judgement rests on present once: a state line for
    each EHCI of the inventory (its index and its number of ports, taken
    at boot from the first state, which must match the configuration's
    EHCIs), a line for each of its ports, and, where given, a frame pair
    and an answer for each; a command that timed out (no lines) fails here,
    as do a missing, a duplicate and an unexpected record."""
    want = sorted(p for n, p in cfg["hcs"] if n == "EHCI")
    lines = out or []
    n_hc = sum(1 for l in lines if SLEEP_HC.match(l))
    n_port = sum(1 for l in lines if SLEEP_PORT.match(l))
    if getattr(j, "sleep_inv", None) is None:
        j.sleep_inv = dict((i, len(h["ports"])) for i, h in hcs.items())
    inv = j.sleep_inv
    ok = sorted(inv.values()) == want and n_hc == len(inv) and n_port == sum(inv.values()) and \
        dict((i, len(h["ports"])) for i, h in hcs.items()) == inv and \
        all(sorted(h["ports"]) == list(range(1, len(h["ports"]) + 1)) for h in hcs.values())
    got = "EHCI %s expected (index: ports); %u state lines %s, %u port lines" % (
        inv, n_hc, sorted(hcs), n_port)
    if fr is not None:
        pairs, n_fr = fr
        ok = ok and n_fr == len(inv) and sorted(pairs) == sorted(inv)
        got += ", frame pairs %s" % sorted(pairs)
    if ans is not None:
        ok = ok and len(ans) == len(inv) and sorted(int(m.group(1)) for m in ans) == sorted(inv)
        got += ", answers %s" % sorted(int(m.group(1)) for m in ans)
    j.add("%s: one record of each EHCI and of each of its ports" % what, "EHCI", ok, got)


def sleep_ports(h):
    return " ".join("%u:%04x" % (p, sc & 0xFFFF) for p, (sc, _) in sorted(h["ports"].items()))


def sleep_suspend(j, g, cfg, what, awake):
    """tssusp, judged against the state before it (awake)."""
    out = g.cmd("tssusp", 60) or []
    ans = [m for m in (re.match(r"^TSLEEP suspend (\d+) answer (-?\d+) ms (\d+)$", l) for l in out) if m]
    j.add("%s: UsbSuspendController USB_OK" % what, "EHCI", len(ans) == len(awake) and
          all(int(m.group(2)) == 0 for m in ans), " | ".join(m.string for m in ans) or "no answer")
    hcs = sleep_state(out)
    fr = sleep_frames(g)
    sleep_whole(j, cfg, what, out, hcs, fr, ans)
    for i, h in sorted(hcs.items()):
        tag = "EHCI %s" % h["at"]
        j.add("%s: marked sleeping, still running, not kept, private state kept" % what, tag,
              (h["sleeping"], h["running"], h["kept"], h["priv"]) == (1, 1, 0, 1), h["line"])
        j.add("%s: halted, Run/Stop and the schedules clear, USBINTR 0, CONFIGFLAG 1" % what, tag,
              not h["cmd"] & (CMD_RS | CMD_SCHED) and bool(h["sts"] & STS_HALTED) and h["intr"] == 0 and
              h["configflag"] == 1, h["line"])
        bad = []
        n = 0
        for p, (sc, dev) in sorted(h["ports"].items()):
            was = awake.get(i, {}).get("ports", {}).get(p, (0, -1))[0]
            if was & PORT_OWNER:
                if (sc & ~PORT_CHANGES) != (was & ~PORT_CHANGES):
                    bad.append("port %u a companion's, %04x was %04x" % (p, sc, was))
            elif was & PORT_PED:
                n += 1
                if not (sc & PORT_SUSPEND and sc & PORT_PED):
                    bad.append("port %u %04x not suspended" % (p, sc))
        j.add("%s: each enabled port of its own suspended, a companion's unchanged but its change bits" % what,
              tag, n > 0 and not bad, "; ".join(bad) or "%u suspended: %s" % (n, sleep_ports(h)))
    for i, (a, b, l) in sorted(fr[0].items()):
        j.add("%s: the frame index stands still" % what, "EHCI %s" % hcs.get(i, {}).get("at", i), a == b, l)
    return hcs


def sleep_resume(j, g, cfg, what, lost):
    """tsres, judged; lost: the state was lost, USB_ERR_LOST and the
    fallback's release and start expected."""
    mark = g.count()
    out = g.cmd("tsres", 120) or []
    ans = [m for m in (re.match(r"^TSLEEP resume (\d+) answer (-?\d+) ms (\d+)$", l) for l in out) if m]
    ct = getattr(g, "ct", False)
    want = (ERR_LOST_CT if ct else ERR_LOST) if lost else 0
    j.add("%s: %s %s" % (what, "RdcuCtlResume" if ct else "UsbResumeController",
                         ("RDCU_E_LOST" if ct else "USB_ERR_LOST") if lost else ("RDCU_OK" if ct else "USB_OK")),
          "EHCI", bool(ans) and all(int(m.group(2)) == want for m in ans),
          " | ".join(m.string for m in ans) or "no answer")
    if lost:
        fb = [l for l in out if l.startswith("TSLEEP fallback ")]
        j.add("%s: the host's fallback: released, started" % what, "EHCI", len(fb) == len(ans) and
              all(l.endswith(" release 0 start 0") for l in fb), " | ".join(fb) or "no fallback")
        if ct:
            # the resume made the stop's steps 1 to 3 (the step after the
            # halt among them) and the release told the kept transfers
            # once, none kept (rdcuhost.h, RdcuCtlResume)
            rel = [l for l in g.since(mark) if " released after the state lost, " in l]
            j.add("%s: the stop's steps made by the resume (1-2-3), the release's one notice" % what, "EHCI",
                  len(rel) == len(ans) and all(l.endswith(" steps 123, kept transfers told 1") for l in rel),
                  " | ".join(rel) or "no line")
        cause = [l for l in g.since(mark) if "state lost in the sleep" in l]
        j.add("%s: the core's line names the loss" % what, "EHCI", len(cause) == len(ans),
              " | ".join(cause) or "none")
    hcs = sleep_state(out)
    fr = sleep_frames(g)
    sleep_whole(j, cfg, what, out, hcs, fr, ans)
    for i, h in sorted(hcs.items()):
        tag = "EHCI %s" % h["at"]
        j.add("%s: awake, running, not kept" % what, tag,
              (h["sleeping"], h["running"], h["kept"], h["priv"]) == (0, 1, 0, 1), h["line"])
        j.add("%s: running with both schedules, CONFIGFLAG 1" % what, tag,
              h["cmd"] & (CMD_RS | CMD_SCHED) == CMD_RS | CMD_SCHED and not h["sts"] & STS_HALTED and
              h["configflag"] == 1, h["line"])
        if not lost:
            bad = ["port %u %04x" % (p, sc) for p, (sc, dev) in sorted(h["ports"].items())
                   if not sc & PORT_OWNER and sc & (PORT_SUSPEND | PORT_FPR)]
            j.add("%s: no port of its own left suspended or resuming" % what, tag, not bad,
                  "; ".join(bad) or sleep_ports(h))
    for i, (a, b, l) in sorted(fr[0].items()):
        j.add("%s: the frame index advances" % what, "EHCI %s" % hcs.get(i, {}).get("at", i), a != b, l)
    return hcs


def sleep_kept(j, g, cfg, tr, found, mark, what, gone=()):
    """After a resume that kept the devices: none removed since mark but
    those of gone, none arrived again; a block on each stick, a key."""
    for d in cfg["devices"]:
        a = found.get(d["role"])
        if a is None:
            continue
        rm = removed_since(g, tr, a, mark)
        slot = a.get("slot", a["index"])
        if d["role"] in gone:
            j.add("%s: the device unplugged in the sleep detached" % what, d["role"], bool(rm),
                  rm if rm else "no removal line of device %u" % slot)
        else:
            again = tr.find(d, mark)
            j.add("%s: kept, not removed, not enumerated again" % what, d["role"], not rm and again is None,
                  (rm if rm else "") + (again["line"] if again else "") or "device %u kept" % slot)
    sleep_use(j, g, found, what, gone)


def sleep_use(j, g, found, what, gone=()):
    """A block written and read on each stick, a key read."""
    for role in ("disk", "disk2"):
        if role in found and role not in gone:
            out = g.cmd("tbot %u 1 %u" % (found[role]["index"], 11 + found[role]["index"]), 60) or []
            res = [l for l in out if "result" in l]
            j.add("%s: write and read one block" % what, role, bool(res) and res[0].endswith("result pass"),
                  res[0] if res else "no result")
    if "kbd" in found and "kbd" not in gone:
        m0 = g.count()
        g.hmp("sendkey a")
        m = g.wait(r"^TCLASS int dev %u if \d+ report \d+ len 8 data 00 00 04" % found["kbd"]["index"], m0, 5)
        j.add("%s: key report" % what, "kbd", m is not None, m.string if m else "no report with usage 04 ('a')")


def sleep_found(j, g, cfg, tr, mark, what):
    """Each device of cfg enumerated since mark, at its speed on its
    controller."""
    found = {}
    for d in cfg["devices"]:
        a = None
        end = time.time() + 20
        while a is None and time.time() < end:
            a = tr.find(d, mark)
            if a is None:
                time.sleep(0.5)
        j.add("%s: device enumerated" % what, d["role"], a is not None and a["core"]["speed"] == d["speed"] and
              a["core"]["hc"] == d["hc"], a["core"]["line"] if a else "no arrival of '%s'" % d["product"])
        if a is not None:
            found[d["role"]] = a
    return found


def drive_sleep(j, g, cfg, deadline):
    """Design record 0042 read in the emulator: each EHCI suspended and
    resumed with its devices kept; a device unplugged in the sleep; the
    state lost by CONFIGFLAG 0 and by HCRESET, each through the fallback."""
    tr = Tracker(g)
    if g.wait(r"^harness: ready$", 0, min(120.0, left(deadline))) is None:
        j.add("harness ready", "-", False, "no 'harness: ready' line")
        return
    g.wait(r"^READY$", 0, 5)
    found = sleep_found(j, g, cfg, tr, 0, "at boot")
    sleep_use(j, g, found, "at boot")
    out = g.cmd("tsstate")
    awake = sleep_state(out)
    sleep_whole(j, cfg, "at boot", out, awake)
    j.add("every EHCI running, awake", "-", bool(awake) and
          all((h["running"], h["sleeping"], h["configflag"]) == (1, 0, 1) for h in awake.values()),
          " | ".join(h["line"] for h in awake.values()) or "no EHCI")

    # 1: nothing lost; a key pressed in the sleep
    mark = g.count()
    sleep_suspend(j, g, cfg, "sleep", awake)
    if "kbd" in found:
        m0 = g.count()
        g.hmp("sendkey b")
        m = g.wait(r"^TCLASS int dev %u if \d+ report \d+ len 8 data 00 00 05" % found["kbd"]["index"], m0, 3)
        comp = [d for d in cfg["devices"] if d["role"] == "kbd"][0]["hc"] != "EHCI"
        j.add("sleep: a key pressed in it %s" % ("read by the companion, which does not sleep" if comp else
                                                 "not read while the EHCI sleeps"), "kbd",
              (m is not None) == comp, m.string if m else "no report with usage 05 ('b')")
    awake = sleep_resume(j, g, cfg, "resume", False)
    sleep_kept(j, g, cfg, tr, found, mark, "resume")
    errs = [l for l in g.since(mark) if re.search(r"usbnt: ehci: .*(did not|not seen|disabled)", l)]
    j.add("resume: no error line from the EHCI core", "-", not errs, " | ".join(errs[:4]) or "none")

    # 2: the mouse (high speed, an EHCI port) unplugged in the sleep
    mark = g.count()
    sleep_suspend(j, g, cfg, "sleep with an unplug", awake)
    r = g.qmp_cmd("device_del", id="mouse")
    j.add("sleep with an unplug: device_del", "mouse", "error" not in r, json.dumps(r.get("error", "ok")))
    time.sleep(1.0)
    awake = sleep_resume(j, g, cfg, "resume after the unplug", False)
    time.sleep(1.0)
    g.cmd("work")
    sleep_kept(j, g, cfg, tr, found, mark, "resume after the unplug", ("mouse",))
    devices = [d for d in cfg["devices"] if d["role"] != "mouse"]
    found.pop("mouse", None)

    # 3 and 4: the state lost, by CONFIGFLAG 0 and by HCRESET
    for how, what in (("cf", "CONFIGFLAG 0"), ("reset", "HCRESET")):
        mark = g.count()
        sleep_suspend(j, g, cfg, "sleep, then %s" % what, awake)
        # the window opens before the write: the guest's own loop may run
        # its worker before the runner has read the answer
        lm = g.count()
        out = g.cmd("tslose " + how) or []
        lose = [m for m in (LOSE.match(l) for l in out) if m]
        j.add("sleep, then %s: played on each EHCI, %s" % (
                  what, "the reset complete, CONFIGFLAG read 0" if how == "reset" else "CONFIGFLAG read 0"), "EHCI",
              len(lose) == len(j.sleep_inv) and sorted(int(m.group(1)) for m in lose) == sorted(j.sleep_inv) and
              all(m.group(2) == how and m.group(3) == "done" and int(m.group(4), 16) == 0 and
                  not (how == "reset" and int(m.group(5), 16) & 2) for m in lose),
              " | ".join(m.string for m in lose) or "no line")
        time.sleep(1.0)
        work = g.cmd("work")
        out = g.cmd("tsstate")
        routed = sleep_state(out)
        arr = [l for l in g.since(lm) if l.startswith("TCLASS arrival")]
        sleep_whole(j, cfg, "sleep, then %s, before the resume" % what, out, routed)
        j.add("sleep, then %s: still sleeping before the resume" % what, "EHCI", work is not None and
              bool(routed) and all(h["sleeping"] == 1 for h in routed.values()),
              " | ".join(h["line"] for h in routed.values()) or "no state")
        if how == "reset" and any(n != "EHCI" for n, _ in cfg["hcs"]):
            j.add("sleep, then HCRESET: every port given to the companions", "EHCI", bool(routed) and
                  all(sc & PORT_OWNER for h in routed.values() for sc, _ in h["ports"].values()),
                  " / ".join(sleep_ports(h) for h in routed.values()) or "no state")
        j.add("sleep, then %s: nothing enumerated while the EHCI sleeps" % what, "-", not arr,
              " | ".join(arr[:3]) or "none; EHCI ports " + " / ".join(sleep_ports(h) for h in routed.values()))
        awake = sleep_resume(j, g, cfg, "resume after %s" % what, True)
        time.sleep(1.0)
        g.cmd("work")
        for d in devices:
            if d["hc"] != "EHCI":
                continue
            a = found.get(d["role"])
            rm = a is not None and removed_since(g, tr, a, mark) is not None
            j.add("resume after %s: detached by the fallback" % what, d["role"], rm,
                  "device %u" % a.get("slot", a["index"]) if a else "not found before")
        again = sleep_found(j, g, dict(cfg, devices=devices), tr, mark, "resume after %s" % what)
        found.update(again)
        sleep_use(j, g, found, "resume after %s" % what)

    out = g.cmd("tacct") or []
    acct = [l for l in out if l.startswith("TCLASS acct")]
    j.add("accounting: no pipe left open of a device gone", "-",
          bool(acct) and re.search(r" stale 0 ", acct[0]) is not None, acct[0] if acct else "no acct line")
    if cfg.get("ct"):
        check_ct_stop(j, g, cfg)
    gerr = guest_errors(g)
    j.add("no guest error logged by QEMU", "-", None if gerr is None else not gerr,
          "log not read" if gerr is None else guest_evidence(g, gerr))


def check_device(j, g, tag, a, d):
    idx = a["index"]
    slot = a.get("slot", idx)
    lines = g.since(a["n"] - 8 if a["n"] >= 8 else 0)
    desc = [l for l in lines if re.search(r"device %u: QEMU %s$" % (slot, re.escape(d["product"])), l)]
    j.add("descriptors read (strings)", tag, bool(desc), desc[0] if desc else "no string line")
    if a.get("hub"):
        j.add("control transfer (GET_DESCRIPTOR, GET_STATUS)", tag, None,
              "a hub is the core's own on the contract, never presented (record 0056, question 1161)")
        return
    ctl = [l for l in g.since(a["n"]) if l.startswith("TCLASS ctl dev %u " % idx)]
    j.add("control transfer (GET_DESCRIPTOR, GET_STATUS)", tag,
          bool(ctl) and re.search(r"getdesc 0 len 18 same 1 getstatus 0 len 2", ctl[0]) is not None,
          ctl[0] if ctl else "no ctl line")


def unplug(j, g, tr, qid, tag, arrivals, deadline):
    mark = g.count()
    r = g.qmp_cmd("device_del", id=qid)
    if "error" in r:
        j.add("unplug: device_del", tag, False, json.dumps(r["error"]))
        return
    for a in arrivals:
        slot = a.get("slot", a["index"])
        m = g.wait(r"device %u: removed$" % slot, mark, min(10.0, left(deadline)))
        if a.get("hub"):
            # the core's own: removed, never presented, so no absence notice
            j.add("unplug detected and device released", "%s: slot %u" % (tag, slot), m is not None,
                  m.string if m else "no removal line")
            continue
        d = g.wait(r"^TCLASS detach dev %u pipes closed \d+$" % a["index"], mark, 3)
        j.add("unplug detected and device released", "%s: dev %u" % (tag, a["index"]),
              m is not None and d is not None,
              "%s | %s" % (m.string if m else "no removal line", d.string if d else "no detach line"))


# ---------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--cc", default=os.environ.get("RDCU_HARNESS_CC", "gcc"))
    ap.add_argument("--ld", default=os.environ.get("RDCU_HARNESS_LD", "ld"))
    ap.add_argument("--qemu", default=os.environ.get("RDCU_QEMU") or os.environ.get("QEMU") or
                    "qemu-system-i386")
    ap.add_argument("--work", default=os.environ.get("RDCU_HARNESS_WORK"))
    ap.add_argument("--vm", default=os.environ.get("RDCU_HARNESS_VM"))
    ap.add_argument("--timeout", type=float, default=None,
                    help="seconds per configuration (default 240, uhci-chain-ct 900)")
    ap.add_argument("--accel", help="QEMU's -accel (default: QEMU's own)")
    ap.add_argument("--only", nargs="*", help="configurations to run (default: all)")
    ap.add_argument("--build-only", action="store_true")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--plant-irq", choices=sorted(IRQ_PLANT),
                    help="plant a fault in the interrupt configurations (record 0049): they must fail")
    ap.add_argument("--ctl-qemu", default=os.environ.get("RDCU_CTL_QEMU"),
                    help="the QEMU with the test device %s, for uhci-chain-ct (record 0055, section 11): "
                         "without it that configuration is left out" % CTL_DEVICE)
    ap.add_argument("--prebuilt", action="store_true",
                    help="build nothing: run the kernels an earlier --build-only left in --work")
    ap.add_argument("--plant-guest-error", action="store_true",
                    help="plant a DMA failure line outside every accepted window: the guest error check must fail")
    args = ap.parse_args()
    cfgs = configs()
    if args.plant_irq:
        for c in cfgs:
            if c.get("irq"):
                c["append"] += " RdcUsbHarnessIrqPlant=%u" % IRQ_PLANT[args.plant_irq]
    if args.list:
        for c in cfgs:
            print("%-20s image %-9s %s" % (c["name"], image_key(c["image"], variant(c)),
                                            " ".join(h for h, _ in c["hcs"])))
        return 0
    if args.only:
        unknown = set(args.only) - set(c["name"] for c in cfgs)
        if unknown:
            sys.exit("unknown configuration: %s" % ", ".join(sorted(unknown)))
        cfgs = [c for c in cfgs if c["name"] in args.only]
        if any(c.get("ctl") for c in cfgs) and not args.ctl_qemu and not args.build_only:
            sys.exit("%s needs --ctl-qemu, a QEMU with the device %s" %
                     (", ".join(c["name"] for c in cfgs if c.get("ctl")), CTL_DEVICE))
    elif not args.ctl_qemu:
        cfgs = [c for c in cfgs if not c.get("ctl")]
    if not args.work:
        args.work = tempfile.mkdtemp(prefix="rdcu-harness-")
    args.work = os.path.abspath(args.work)
    args.vm = os.path.abspath(args.vm or args.work)
    os.makedirs(args.work, exist_ok=True)
    print("work folder: %s" % args.work)

    builds = {}
    # --prebuilt builds nothing: the log of the build that left the kernels is not opened
    with contextlib.nullcontext() if args.prebuilt else \
            open(os.path.join(args.work, "build.log"), "w", encoding="ascii", errors="replace") as log:
        wanted = (sorted(set((c["image"], variant(c)) for c in cfgs)) if not args.build_only
                  else [(i, "ct") for i in sorted(IMAGES)] + [("all", "ct-irq")])
        for image, var in wanted:
            b = prebuilt(args, image, var) if args.prebuilt else build(args, image, log, var)
            builds[b["image"]] = b
            print("build %-9s %s, %u units, %u with output%s" % (
                b["image"], "ok" if b["ok"] else "FAILED", b["units"], len(b["warnings"]),
                "" if not b["warnings"] else ": " + ", ".join(u for u, _ in b["warnings"])))
    if args.build_only:
        return 0 if all(b["ok"] for b in builds.values()) else 1

    rows = []
    pids = []
    ctl_ok, ctl_why = has_ctl_device(args.ctl_qemu) if any(c.get("ctl") for c in cfgs) else (False, "")
    for c in cfgs:
        b = builds[image_key(c["image"], variant(c))]
        if not b["ok"]:
            rows.append({"config": c["name"], "check": "build", "device": "-", "result": "FAIL",
                         "evidence": "image %s did not build" % b["image"]})
            continue
        if c.get("ctl") and not ctl_ok:
            # asked for by --ctl-qemu and not to be had: a failure, not a gap
            rows.append({"config": c["name"], "check": "the QEMU of --ctl-qemu has %s" % CTL_DEVICE, "device": "-",
                         "result": "FAIL", "evidence": ctl_why})
            continue
        t = time.time()
        j, pid = run_config(args, c, b["kernel"])
        if pid:
            pids.append(pid)
        rows.extend(j.rows)
        n_fail = sum(1 for r in j.rows if r["result"] == "FAIL")
        print("\n== %s (image %s, %.0f s): %u checks, %u failed" % (
            c["name"], b["image"], time.time() - t, len(j.rows), n_fail))
        for r in j.rows:
            print("  %-8s %-52s %-40s %s" % (r["result"], r["check"], r["device"], r["evidence"][:160]))
    with open(os.path.join(args.work, "results.json"), "w") as f:
        json.dump({"qemu": args.qemu, "ctl_qemu": args.ctl_qemu, "accel": args.accel, "plant_irq": args.plant_irq, "builds": builds, "rows": rows, "pids": pids},
                  f, indent=1)
    fails = sum(1 for r in rows if r["result"] == "FAIL")
    print("\n%u checks, %u failed; QEMU pids %s, each ended" % (len(rows), fails, pids))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
