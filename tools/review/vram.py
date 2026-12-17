"""Sample Windows process-local dedicated GPU memory for a running Stalwart window.

Example: python -I tools/review/vram.py 1234 --samples 30 --out review/gothic/vram.json
Recorded bytes include every GPU Process Memory instance for the supplied PID.
"""
import argparse
import datetime
import json
from pathlib import Path
import subprocess


def collect(pid, samples, interval):
    script = rf"""
$ErrorActionPreference = 'Stop'
Get-Process -Id {pid} | Out-Null
$pattern = '^pid_{pid}_'
Get-Counter -Counter '\GPU Process Memory(*)\Dedicated Usage' -SampleInterval {interval} -MaxSamples {samples} |
    ForEach-Object {{
        $instances = @($_.CounterSamples | Where-Object {{ $_.InstanceName -match $pattern }})
        if (!$instances.Count) {{ throw 'No dedicated GPU memory counter for process {pid}' }}
        $bytes = ($instances | Measure-Object -Property CookedValue -Sum).Sum
        [pscustomobject]@{{ utc = $_.Timestamp.ToUniversalTime().ToString('o'); dedicated_bytes = [UInt64]$bytes }} |
            ConvertTo-Json -Compress
    }}
"""
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        encoding="utf-8", errors="replace", timeout=samples * interval + 20,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or "Windows GPU memory counter failed")
    return [json.loads(line) for line in result.stdout.splitlines() if line.strip()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int)
    parser.add_argument("--samples", type=int, default=8)
    parser.add_argument("--interval", type=int, default=1, help="whole seconds between readings")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    if min(args.pid, args.samples, args.interval) < 1:
        parser.error("pid, sample count and interval must be positive")
    readings = collect(args.pid, args.samples, args.interval)
    if len(readings) != args.samples:
        parser.exit(1, f"Received {len(readings)} of {args.samples} GPU counter readings\n")
    values = [sample["dedicated_bytes"] for sample in readings]
    report = {
        "pid": args.pid,
        "sampled_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "samples": readings,
    }
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"VRAM PID {args.pid}: {values[0] / 2**20:.1f} MiB first, "
          f"{values[-1] / 2**20:.1f} MiB last, {max(values) / 2**20:.1f} MiB peak")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (RuntimeError, subprocess.TimeoutExpired) as error:
        raise SystemExit(str(error)) from error
