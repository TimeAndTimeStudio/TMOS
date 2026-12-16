# TMS native media telemetry

The native engine emits one JSON object per status report on FD 3 (or
`TMS_MEDIA_STATUS_FD`). `monotonicNs` is an exact decimal **string**, so JavaScript
never rounds a nanosecond timestamp before calculating counter deltas. Existing
status fields and consumers are unchanged; this is an additive field.

Record the native status FD from **one engine process** on the AMD test host.
Do not mix it with stderr, concatenate separate runs, or use wall-clock log
prefixes as capture timestamps. The older media binary lacks this timestamp and
must be rebuilt before using this tool. The Node server's normal log is not a
substitute for the native JSONL status stream.

For a standalone native test, add `3>media-status.jsonl` to the existing media
command. Keep stdout directed to its intended media consumer/file and stderr to
its own diagnostic log. Do not launch a second engine alongside an active TMS
capture; they share preview sockets. This document does not start or install any
process, privileged service or Chromium build.

```bash
node App/TMS/scripts/summarize-media-status.mjs --help
node App/TMS/scripts/summarize-media-status.mjs \
  --warmup 120 --duration 120 /absolute/path/media-status.jsonl
```

The tool streams the file and keeps only the first/last measured counters and
aggregate flags. Defaults discard 120 seconds of warm-up then measure at least
120 seconds, ending at the first status report crossing that interval. It rejects
malformed records, unsafe counters, backward timestamps, counter resets and FPS
changes. Non-media JSON records are ignored. Empty/incomplete recordings fail.

It reports delta rates for KMS samples, composition, encoding and actual preview
presentation callbacks. An engine must encode and have a connected native
preview to meet all telemetry thresholds; preview-only tests intentionally do
not pass the encoding threshold. Report gaps over 2.5 seconds fail. Capture
pause or preview disconnect during the measurement fails. Thresholds are ≥59
FPS for 60 mode, ≥29 FPS for 30 mode, and ≤1% drops. Composition drops use
`dropped / (captured + dropped)`; preview drops are reported separately against
composited frames. These are stage diagnostics, not proof of loss at the source.

Exit codes: `0` telemetry thresholds met, `1` incomplete/unmet, `2` invalid input.
All reports retain `hardwareAcceptance: "unverified"`, including exit 0.
KMS sample counts can include repeated images, preview callbacks do not prove
physical scanout latency, and a status report cannot verify colors, alpha or
cursor. Numbered source-frame analysis, real pixels, P95 latency, RTMP/A/V sync,
lock/unlock and the 30-minute soak remain separate required hardware evidence.
