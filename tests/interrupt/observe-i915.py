#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Summarise Valleyview interrupt-register reads already made by i915."""

import re
import tempfile
import time
from pathlib import Path

TRACEFS = Path("/sys/kernel/tracing")
VLV_IER = 0x1820A0
VLV_IIR = 0x1820A4
ISP_INTERRUPT = 1 << 22

event = Path("events/i915/i915_reg_rw")
samples = re.compile(r"i915_reg_rw:\s+read reg=(0x[0-9a-f]+), len=4, val=\((0x[0-9a-f]+),")

if not (TRACEFS / event / "format").is_file():
    raise SystemExit("The i915 register tracepoint is unavailable.")

instance = Path(tempfile.mkdtemp(prefix="atomisp-", dir=TRACEFS / "instances"))
try:
    (instance / "tracing_on").write_text("0")
    (instance / event / "filter").write_text(
        f"write == 0 && len == 4 && (reg == {VLV_IER} || reg == {VLV_IIR})"
    )
    (instance / event / "enable").write_text("1")
    (instance / "tracing_on").write_text("1")
    time.sleep(5)
    (instance / "tracing_on").write_text("0")
    counts = {VLV_IER: [0, 0], VLV_IIR: [0, 0]}
    with (instance / "trace").open() as trace:
        for line in trace:
            match = samples.search(line)
            if match:
                register, value = (int(field, 16) for field in match.groups())
                if register in counts:
                    counts[register][0] += 1
                    counts[register][1] += bool(value & ISP_INTERRUPT)
finally:
    (instance / "tracing_on").write_text("0")
    (instance / event / "enable").write_text("0")
    instance.rmdir()

for register, name in ((VLV_IER, "Enable register"), (VLV_IIR, "Identity register")):
    total, set_count = counts[register]
    print(f"{name}: {total} reads, AtomISP bit set in {set_count}")
if not any(total for total, _ in counts.values()):
    raise SystemExit("No matching reads were observed.")
