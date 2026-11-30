"""vwrig.py - one leg of the readings of the VxD helpers' waits (tests/vxdwait;
design record 0035, section 13, questions 1218 to 1221, 1258 to 1260 and
1302 to 1304;
roadmap task 8.5): the test VxD started on a Windows 3.0, 3.1, 95 or 98 SE
guest in QEMU, its port E9h log read, and the leg's verdict given by
verdict.py.

  python tests/vxdwait/vwrig.py --leg LEG --base IMG --pkg DIR --run DIR
                                --qemu EXE [--port N] [--boot-minutes M]
                                [--shots N] [--images LIST]

--pkg holds RDCVWT.386, RDCVWS.386, RDCVWN.386 and verdict.py. --qemu is
QEMU's executable, a path or a name found on PATH, and qemu-img is looked
for beside it. For each start the leg needs, the run's disk is a copy of
the base (a raw copy; a qcow2 base is converted to raw), the base only
read; the image is written into
C:\\WINDOWS\\SYSTEM, a device= line added to SYSTEM.INI's [386Enh], and on
Windows 3.x CD \\WINDOWS and C:\\WINDOWS\\WIN /3 added to AUTOEXEC.BAT, so
that Windows starts from its own folder. The Windows 3.0 base's AUTOEXEC.BAT
ends in C:\\WINSRC, which holds Setup's compressed modules (the files begin
SZDD); started there, Windows 3.0 went back to DOS (question 1302). QEMU runs
headless with isa-debugcon on port E9h to debugcon-<image>.log and the CMOS
clock on QEMU's virtual clock; the start ends at the VxD's end line, at the
helpers' stop line, or at the time limit, with a screendump either way; QEMU is
ended by QMP and the disk deleted. Then verdict.py gives the leg's verdict on
the logs. Exit: verdict.py's code (0 a pass, 1 a fail), 3 a start with no end
line, 4 a fault of the rig. Needs pyfatfs on PYTHONPATH."""
import argparse
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import warnings
warnings.filterwarnings("ignore")
from pyfatfs.PyFatFS import PyFatFS  # noqa: E402

# leg: system kind, the images in start order, QEMU's machine
LEGS = {
    "s1-w30": ("w3x", ["RDCVWT", "RDCVWN"], ["-cpu", "pentium", "-m", "16"]),
    "s2-w31": ("w3x", ["RDCVWT", "RDCVWS"], ["-cpu", "pentium", "-m", "32"]),
    "s3-w95": ("9x", ["RDCVWT"], ["-cpu", "pentium", "-m", "32", "-icount", "shift=2"]),
    "s4-w98se": ("9x", ["RDCVWT"], ["-cpu", "pentium3", "-m", "256"]),
}


def say(msg):
    print(time.strftime("%H:%M:%S ") + msg, flush=True)


def qmp(port, command, arguments=None, timeout=30.0):
    s = socket.create_connection(("127.0.0.1", port), timeout=10.0)
    try:
        s.settimeout(timeout)
        f = s.makefile("rwb")
        f.readline()
        f.write(b'{"execute":"qmp_capabilities"}\r\n')
        f.flush()
        while True:
            r = json.loads(f.readline().decode("ascii", "replace"))
            if "event" not in r:
                break
        o = {"execute": command}
        if arguments is not None:
            o["arguments"] = arguments
        f.write(json.dumps(o).encode("ascii") + b"\r\n")
        f.flush()
        while True:
            line = f.readline()
            if not line:
                return None
            r = json.loads(line.decode("ascii", "replace"))
            if "event" in r:
                continue
            return r
    finally:
        s.close()


def ppm_to_png(ppm, png):
    import zlib
    data = open(ppm, "rb").read()
    parts, i = [], 0
    while len(parts) < 4:
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        parts.append(data[i:j])
        i = j
    i += 1
    w, h = int(parts[1]), int(parts[2])
    rgb = data[i:i + w * h * 3]
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw.extend(rgb[y * w * 3:(y + 1) * w * 3])

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    open(png, "wb").write(out)


def shot(port, path):
    ppm = path + ".ppm"
    try:
        qmp(port, "screendump", {"filename": ppm})
        for _ in range(25):
            if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
                break
            time.sleep(0.2)
        time.sleep(0.5)
        ppm_to_png(ppm, path)
        os.remove(ppm)
    except Exception as e:      # a screen is evidence only
        say("screendump failed: %s" % e)


def part_offset(img):
    with open(img, "rb") as f:
        mbr = f.read(512)
    return struct.unpack("<I", mbr[446 + 8:446 + 12])[0] * 512


def qemu_exe(qemu):
    """the QEMU executable: a name is found on PATH"""
    found = shutil.which(qemu)
    return os.path.abspath(found if found is not None else qemu)


def qemu_img(qemu):
    """qemu-img beside the QEMU executable"""
    return os.path.join(os.path.dirname(qemu_exe(qemu)), "qemu-img.exe" if os.name == "nt" else "qemu-img")


def make_disk(base, disk, qemu):
    if os.path.exists(disk):
        raise SystemExit("rig: %s exists already" % disk)
    if base.lower().endswith(".qcow2"):
        subprocess.check_call([qemu_img(qemu), "convert", "-U", "-f", "qcow2", "-O", "raw", base, disk])
    else:
        with open(base, "rb") as f, open(disk, "xb") as g:
            shutil.copyfileobj(f, g, 1 << 20)


def ini_add_device(text, line):
    """line added to [386Enh] after its last device= line (or at its head)"""
    rows = text.replace("\r\n", "\n").split("\n")
    sec, at = None, None
    for i, r in enumerate(rows):
        s = r.strip()
        if s.startswith("[") and s.endswith("]"):
            sec = s.lower()
            if sec == "[386enh]" and at is None:
                at = i + 1
            continue
        if sec == "[386enh]" and s.lower().startswith("device="):
            at = i + 1
    if at is None:
        raise SystemExit("rig: no [386Enh] in SYSTEM.INI")
    rows.insert(at, line)
    return "\r\n".join(rows)


def prepare(disk, kind, image, pkg, rec):
    fs = PyFatFS(disk, offset=part_offset(disk))
    if image == "NONE":
        # the control: no VxD, Windows as the base has it, WIN /3 only
        try:
            if kind == "w3x":
                with fs.openbin("/AUTOEXEC.BAT", "r") as f:
                    ab = f.read().decode("cp437").rstrip("\r\n\x1a ")
                ab += "\r\nCD \\WINDOWS\r\nC:\\WINDOWS\\WIN /3\r\n"
                with fs.openbin("/AUTOEXEC.BAT", "w") as f:
                    f.write(ab.encode("cp437"))
                rec["autoexec.bat"] = ab
        finally:
            fs.close()
        return
    try:
        data = open(os.path.join(pkg, image + ".386"), "rb").read()
        with fs.openbin("/WINDOWS/SYSTEM/%s.386" % image, "w") as f:
            f.write(data)
        with fs.openbin("/WINDOWS/SYSTEM.INI", "r") as f:
            ini = f.read().decode("cp437")
        ini = ini_add_device(ini, "device=C:\\WINDOWS\\SYSTEM\\%s.386" % image)
        with fs.openbin("/WINDOWS/SYSTEM.INI", "w") as f:
            f.write(ini.encode("cp437"))
        rec["system.ini [386Enh] device"] = "C:\\WINDOWS\\SYSTEM\\%s.386" % image
        if kind == "w3x":
            with fs.openbin("/AUTOEXEC.BAT", "r") as f:
                ab = f.read().decode("cp437").rstrip("\r\n\x1a ")
            ab += "\r\nCD \\WINDOWS\r\nC:\\WINDOWS\\WIN /3\r\n"
            with fs.openbin("/AUTOEXEC.BAT", "w") as f:
                f.write(ab.encode("cp437"))
            rec["autoexec.bat"] = ab
    finally:
        fs.close()


def boot(a, kind, image, machine, rec):
    tag = image.lower()
    disk = os.path.join(a.run, "disk-%s.raw" % tag)
    dbg = os.path.join(a.run, "debugcon-%s.log" % tag)
    say("start %s: the disk" % image)
    qemu = qemu_exe(a.qemu)
    make_disk(a.base, disk, qemu)
    prepare(disk, kind, image, a.pkg, rec)
    cmd = [qemu, "-machine", "pc,usb=off"] + machine + [
        "-rtc", "base=localtime,clock=vm", "-nic", "none", "-vga", "std", "-display", "none",
        "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % a.port, "-monitor", "none", "-serial", "none",
        "-parallel", "none", "-chardev", "file,id=dbg,path=" + dbg, "-device", "isa-debugcon,iobase=0xe9,chardev=dbg",
        "-drive", "file=%s,format=raw,if=ide,index=0" % disk, "-boot", "c"]
    rec["qemu"] = subprocess.list2cmdline(cmd)
    cmd[1:1] = ["-d", "cpu_reset,guest_errors", "-D", os.path.join(a.run, "qemu-d-%s.log" % tag)]
    out = open(os.path.join(a.run, "qemu-%s.out" % tag), "wb")
    p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
    say("start %s: QEMU pid %d" % (image, p.pid))
    t0 = time.time()
    ended = False
    stopped_at = None
    last_shot = -1e9
    last_png = None
    tl = open(os.path.join(a.run, "timeline-%s.txt" % tag), "w")
    while time.time() - t0 < a.boot_minutes * 60:
        if p.poll() is not None:
            break
        el = time.time() - t0
        try:
            with open(dbg, "rb") as f:
                text = f.read().decode("latin-1")
            done = text.split("\n")[:-1]
            tl.write("%7.1f %d %s\n" % (el, len(done), done[-1][:60] if done else ""))
            tl.flush()
            if any(l.startswith("RDCVWT end ") for l in done):
                ended = True
                break
            if stopped_at is None and any(l.startswith("RDCVWT stop ") for l in done):
                stopped_at = el
            if stopped_at is not None and el - stopped_at > 20:
                break
        except OSError:
            pass
        if a.shots and el - last_shot >= a.shots:
            last_shot = el
            png = os.path.join(a.run, "shot-%s-%04d.png" % (tag, int(el)))
            shot(a.port, png)
            try:
                data = open(png, "rb").read()
                if last_png is not None and data == last_png:
                    os.remove(png)
                else:
                    last_png = data
            except OSError:
                pass
        time.sleep(2)
    tl.close()
    rec["stop line at"] = stopped_at
    rec["seconds"] = int(time.time() - t0)
    rec["end line"] = ended
    if p.poll() is None:
        time.sleep(2)
        shot(a.port, os.path.join(a.run, "screen-%s.png" % tag))
        try:
            qmp(a.port, "quit")
        except Exception as e:
            say("QMP quit failed: %s" % e)
        try:
            p.wait(30)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(30)
    else:
        rec["qemu exit"] = p.returncode
    out.close()
    os.remove(disk)
    say("start %s: %s after %d s" % (image, "the end line" if ended else "NO end line", rec["seconds"]))
    return dbg, ended


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--leg", required=True, choices=sorted(LEGS))
    ap.add_argument("--base", required=True)
    ap.add_argument("--pkg", required=True)
    ap.add_argument("--run", required=True)
    ap.add_argument("--qemu", required=True)
    ap.add_argument("--port", type=int, default=4780)
    ap.add_argument("--boot-minutes", type=float, default=15)
    ap.add_argument("--shots", type=float, default=0, help="a screen every N seconds, kept when it changed")
    ap.add_argument("--images", default="", help="comma-separated images in place of the leg's")
    a = ap.parse_args()
    if os.path.exists(a.run) and os.listdir(a.run):
        raise SystemExit("rig: the run folder %s is not new" % a.run)
    os.makedirs(a.run, exist_ok=True)
    kind, images, machine = LEGS[a.leg]
    if a.images:
        images = a.images.split(",")
    result = {"leg": a.leg, "base": os.path.abspath(a.base), "starts": {}}
    logs, all_ended = [], True
    for image in images:
        rec = {}
        result["starts"][image] = rec
        dbg, ended = boot(a, kind, image, machine, rec)
        logs.append(dbg)
        all_ended = all_ended and ended
    with open(os.path.join(a.run, "rig.json"), "w") as f:
        json.dump(result, f, indent=1)
    v = subprocess.run([sys.executable, os.path.join(a.pkg, "verdict.py"), "--leg", a.leg] + logs +
                       ["--json", os.path.join(a.run, "verdict.json")], capture_output=True, text=True)
    with open(os.path.join(a.run, "verdict.txt"), "w") as f:
        f.write(v.stdout + v.stderr)
    print(v.stdout + v.stderr, flush=True)
    if not all_ended:
        say("rig: a start gave no end line")
        return 3
    return v.returncode


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SystemExit:
        raise
    except Exception as e:
        say("rig fault: %r" % e)
        sys.exit(4)
