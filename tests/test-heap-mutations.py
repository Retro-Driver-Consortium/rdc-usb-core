#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Exercise record 0116 allocator regressions in isolated host-suite copies."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
HEAP = "rdcvheap.c"
VMM = "rdcvvmm.c"
EXEC = "rdcvexec.c"
CLOCK = "rdcvclk.c"
MUTATIONS = (
    (HEAP, "base = dma_phys_base / 4096;", "base = dma_linear / 4096;",
     "physical alignment with different linear alignment"),
    (HEAP, "if (boundary && pages > boundary - ((base + start) & (boundary - 1)))",
     "if (boundary && pages > boundary)", "boundary moves the run to the next window"),
    (HEAP, "run = &dma_runs[first];\n    if (run->pages != pages) goto invalid;",
     "run = &dma_runs[first];\n    if (!run->pages) run = &dma_runs[0];", "interior pointer refused"),
    (HEAP, "if (run->state != DMA_USED) goto invalid;",
     "if (run->state == DMA_SCRUBBING) goto invalid;", "duplicate before scrub refused"),
    (HEAP, "if (dma_kept & (1UL << run->owner)) goto done;",
     "if (dma_kept & (1UL << run->owner)) goto invalid;", "kept owner's free is silent"),
    (HEAP, "f = cpu_save_cli();\n    if (dma_runs) dma_kept",
     "f = cpu_flags();\n    if (dma_runs) dma_kept", "keep publishes its owner bit with IF clear"),
    (HEAP, "run->state = DMA_PENDING;",
     "dma_mark(first, run->pages, 0);\n    run->state = DMA_PENDING;",
     "pending pages cannot be allocated"),
    (HEAP, "dma_zero_page(dma_linear + first * 4096, DMA_WORK_ZERO);",
     "(void)first;", "first scrub zeros exactly four pages"),
    (HEAP, "dma_zero_page(rdcv_host->dma_lin + offset, DMA_WORK_CALIBRATE);",
     "(void)offset;", "prepare zeroed the supplied range"),
    (VMM, "result = prepare_clock();\n    if (result != RDCV_OK) goto drop;\n    rdcv_dma_publish();",
     "rdcv_dma_publish();\n    result = prepare_clock();\n    if (result != RDCV_OK) goto drop;",
     "PCI refusal leaves range poisoned"),
    (HEAP, "bytes > 0xFFFFFFFFUL - lin || bytes > 0xFFFFFFFFUL - phys",
     "(lin + bytes > 0xFFFFF000UL) || (phys + bytes > 0xFFFFF000UL)",
     "invalid DMA shape refused before VMM allocation"),
    (HEAP, "return lin < dma_end && dma_lin < lin + bytes;", "(void)dma_end;\n    return 0;",
     "overlap frees pool before touching range"),
    (HEAP, "(phys + bytes - 1) / 4096 > rdcv_host->max_phys_page",
     "0", "invalid DMA shape refused before VMM allocation"),
    (VMM, "0x02 | 0x04 | 0x08", "0x08", "legacy and zero triple use existing pool flags"),
    (VMM, "return prepare_host(0);", "return rdcv_host->dma_lin ? RDCV_ERR_DMA : prepare_host(0);",
     "legacy and zero triple use existing pool flags"),
    (HEAP, "word < RDCV_DMA_MAX_PAGES / 32 && word * 32 < total",
     "word * 32 < total", "fragmented bitmap scan stays within word cap"),
    (HEAP, "room = rdcv_dma_scrub_room();", "room = rdcv_dma_scrub_room() + 200;",
     "short reservation skips scrub"),
    (HEAP, "run->owner, room, origin, &reservation",
     "run->owner, rdcv_host->callback_us, origin, &reservation", "scrub work uses capped SYNC"),
    (HEAP, "run = &dma_runs[first];\n    run->next",
     "if (dma_pending_head && !dma_runs[dma_pending_head - 1].scrubbed)\n"
     "        dma_pending_head = first + 1;\n    run = &dma_runs[first];\n    run->next",
     "pending claim survives insertion"),
    (HEAP, "run = &dma_runs[first];\n    run->next",
     "if (dma_pending_head && dma_runs[dma_pending_head - 1].scrubbed)\n"
     "        dma_pending_head = first + 1;\n    run = &dma_runs[first];\n    run->next",
     "resume survives insertion"),
    (HEAP, "dma_pending_head = run->next;", "(void)run->next;",
     "completion advances to the next pending run"),
    (HEAP, "if (!dma_length || (dma_kept & (1UL << owner))) return NULL;",
     "if (!dma_length) return NULL;\n    dma_kept &= ~(1UL << owner);",
     "kept owner refuses allocation"),
    (EXEC, "remaining_tail -= dma_scrub_tail;", "(void)dma_scrub_tail;",
     "pump tail debits the scrub reservation"),
    (HEAP, "(first == edge || (bits & 1))", "1",
     "first fit spans into a word of isolated holes"),
    (HEAP, "release = (i + remaining - 1) % 32 + 1;", "release = remaining;",
     "clean scrub releases only one budgeted bitmap word"),
    (HEAP, "if (pages > 1 && bits &&", "if (pages > 32 && bits &&",
     "alternating bitmap rejects short extents by word"),
    (HEAP, "dma_page_us = rdcv_clock_dma_us(dma_zero_ticks);",
     "dma_page_us = rdcv_clock_dma_us(1);",
     "short pump tail admits a smaller scrub with interrupt time"),
    (HEAP, "if (dma_page_us + rdcv_clock_dma_overhead(tail, 1) <= tail)",
     "if (rdcv_clock_dma_overhead(tail, 1) <= tail)",
     "arm logs insufficient room for one scrub page"),
    (HEAP, "if (!extents) return total;\n                extents--;",
     "(void)extents;", "fragmented allocation fits the callback on a slow CPU"),
    (HEAP, "dma_page_us += dma_page_us / DMA_ZERO_HEADROOM_DIV + 1;",
     "dma_page_us += 1;", "scrub sizing preserves the measured rate and headroom"),
    (CLOCK, "deferred = limits->TailFixedUs + RDCV_DEFER_SLOTS * limits->TailSlotUs;",
     "deferred = limits->TailFixedUs;",
     "scrub charges planning and admission and leaves the full deferred scan"),
    (HEAP, "done:\n    rdcv_reserve_end(&reservation);",
     "done:\n    *charged = maximum;\n    rdcv_reserve_end(&reservation);",
     "scrub charges planning and admission and leaves the full deferred scan"),
    (VMM, "if (qualified) rdcv_dma_scrub_arm();\n    f = cpu_save_cli();",
     "f = cpu_save_cli();\n    if (qualified) rdcv_dma_scrub_arm();",
     "arm calibrates scrub with interrupts enabled"),
    (HEAP, "dma_capacity = pages;", "dma_capacity = pages - 1;",
     "run table has one row for every page"),
)


def run_suite(tree, suite):
    shell = shutil.which("powershell") or shutil.which("pwsh")
    return subprocess.run(
        [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
         str(tree / "scripts/test-usb.ps1"), "-Suite", suite, "-Rebuild"],
        cwd=tree / "tests" / "host", stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        errors="replace", timeout=120, check=False,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="heap-mutations-", dir=args.work_dir) as directory:
        tree = Path(directory)
        for part in ("hostlib", "scripts", "src", "tests"):
            shutil.copytree(ROOT / part, tree / part)
        for suite in ("test_vxd_heap", "test_vxd_pump"):
            baseline = run_suite(tree, suite)
            if baseline.returncode:
                print(baseline.stdout)
                raise SystemExit(f"ordinary {suite} suite must pass")
        for file, old, new, target in MUTATIONS:
            path = tree / "hostlib/vxd" / file
            original = path.read_bytes()
            source = original.decode("ascii").replace("\r\n", "\n")
            if source.count(old) != 1:
                raise SystemExit(f"{file}: expected one match for {old!r}")
            suite = "test_vxd_pump" if file == EXEC else "test_vxd_heap"
            try:
                path.write_bytes(source.replace(old, new).replace("\n", "\r\n").encode("ascii"))
                result = run_suite(tree, suite)
            finally:
                path.write_bytes(original)
            failed = [line for line in result.stdout.splitlines()
                      if line.lstrip().startswith("FAIL ") and target in line]
            if result.returncode != 1 or len(failed) < 2 or any(
                f"{kit} {suite}: exit 1, 0 build warnings" not in result.stdout
                for kit in ("msvc6", "ow")
            ):
                print(result.stdout)
                raise SystemExit(f"altered copy did not reach its assertion: {target}")
            print(f"Rejected: {target}", flush=True)
    print(f"test-heap-mutations: {len(MUTATIONS)} altered copies rejected")


if __name__ == "__main__":
    main()
