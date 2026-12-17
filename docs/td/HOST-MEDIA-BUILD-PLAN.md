# Plan: build the locked media stack once, then reuse it

Status: **active** — the cache, the lock and the skip wiring are in place. The
build root must match the image target (see "Build root" below), so on a
Fedora 44 host building a Fedora 45 image the artifacts are produced once by
the QEMU guest and imported from there.

## Build root must match the image target

- Cache manifests record `buildFedora`; a manifest is only valid when
  `buildFedora` equals the lock's `fedora`.
- Reason: Mesa/FFmpeg link against release-specific LLVM/glibc sonames. A
  Fedora 44 build needs `llvm22-*` on Fedora 45, which drags a second LLVM
  (~500 MB) into the image. The host build refuses this with a clear message.
- On a host whose release differs from the target, the first build compiles
  media inside the QEMU guest (correct target ABI). The controller imports the
  five RPMs into `TMOS-data/work/media/host-<target>/` (`build/media-import.sh`),
  and later rounds skip the media compiles.
- When the host release matches the target, `build/host-media-build.sh build`
  produces the same cache without a guest round trip.

## Goal

Build the GPU/media stack **once on the build host**, cache the artifacts, and
let every later image build reuse them. Versions are pinned by the owner in a
lock file; builds never auto-bump. This removes the repeated Mesa/Intel/FFmpeg
compiles from every QEMU round (the largest wall-clock cost today).

## Files

| Path | Purpose |
|---|---|
| `config/media-versions.lock.json` | single source of truth: mesa, intel-media, gmmlib, libva, ffmpeg tags/versions |
| `tools/media-version-check.sh` | report locked vs upstream; `--strict` fail for CI; `--update` owner-only |
| `TMOS-data/work/media/host-<fedora>/<component>/` | host build output per locked version (new layout) |
| `TMOS-data/work/media/host-<fedora>/manifest.json` | tag/commit/sha256 of every produced RPM + payload |

## Lock semantics

- The lock is **the** version: `build.sh` reads it and refuses to compile any
  other tag.
- `tools/media-version-check.sh` (no args) prints e.g.:

```
mesa               mesa-26.3.2          mesa-26.3.2          pinned
gmmlib             intel-gmmlib-22.10.2 intel-gmmlib-22.10.2 pinned
intel-media        intel-media-26.3.5   intel-media-26.4.4   NEWER AVAILABLE (owner must bump)
libva              2.24.1               2.24.1               pinned
ffmpeg             n9.1                 n9.1                 pinned
```

- Only the owner updates: `TMOS_MEDIA_LOCK_UPDATE=1 tools/media-version-check.sh --update`
  (rewrites the lock; never runs during builds).
- A newer upstream tag is **informational**. Builds stay on the lock.

## Host build (one time per lock version)

1. `build/check-host.sh` already validates the host; add a media dependency
   group (meson, ninja, gcc, rust/bindgen for Rusticl, python3-mako, bison,
   flex, glslang, libdrm-devel, libva-devel, pkgconf, zstd).
2. Run the existing builders on the host instead of the guest:
   - `build/build-amd-mesa.sh` (RADV/Rusticl payload + RPM)
   - `build/build-intel-media-stack.sh` (media-driver + gmmlib)
   - `build/build-intel-mesa.sh` (Intel Mesa payload)
   - `install-dep-ffmpeg.sh` + FFmpeg builders (already host-capable)
3. Store outputs under `TMOS-data/work/media/host-<fedora>/<component>/` and
   write `manifest.json` (`tag`, `commit`, rpm name, sha256).
4. Reprovisioning is keyed by the lock: if `manifest.json` matches the lock and
   every sha256 verifies, the step is skipped.

## build.sh integration (after this round)

- Steps 14–17 (`Intel VA drivers`, `FFmpeg dependencies`, `AMD Mesa`,
  `Intel Mesa`) become *cache checks*:
  - lock matches + manifest verifies → `usb_prepare_step` and continue,
  - otherwise build on the host once, then continue.
- The guest no longer installs the Mesa build toolchain and no longer compiles
  Mesa/FFmpeg; it only receives the RPMs/payloads.
- `node` in the guest is still needed for the remaining build `.cjs` scripts
  until the Node→C plan completes; the media toolchain (rustc, bindgen, meson,
  ninja, llvm-devel) is dropped from the guest.

## Expected savings

| Stage | Today (guest, every round) | With host cache |
|---|---|---|
| Mesa AMD (RADV+Rusticl) | 25–40 min | 0 (first run only) |
| Intel media + Mesa | 15–25 min | 0 |
| FFmpeg | 10–20 min | 0 |
| VM dnf for build deps | 5–10 min | 1–2 min |
| **Per round** | **~60–90 min** | **~20–35 min** (RPM/USB/verify only) |

## Invariants / risks

- Never build a tag that is not in the lock; `--strict` in CI catches drift.
- Host artifacts must be reproducible: record commit + sha256 in the manifest.
- Reusing a stale cache is prevented by the manifest/lock hash check.
- The guest keeps only runtime RPMs; driver ABI stays tied to the lock.
- USB assembly and verification remain guest steps (they need the Fedora
  environment and RPM database).

## Rollout order

1. Land the lock + checker (done).
2. Move AMD Mesa to the host cache; run a full build; compare image manifests.
3. Move Intel media + Intel Mesa; same verification.
4. Move FFmpeg; verify `ffmpeg -hwaccels`/VAAPI in the built image.
5. Delete the guest toolchain install phases; document in `BUILD-STEP-RISKS.md`.
## Implementation status (2026-12-16)

Landed:

```
config/media-versions.lock.json      owner lock
tools/media-version-check.sh         report/--strict/--update
build/media-lock.sh                  lock -> env vars (lock sha256)
build/media-cache.sh                 per-component manifest + sha256 verify
build/host-media-build.sh status     lock + cache overview (runner pending)
```

Evidence (host):

```
$ build/host-media-build.sh status
lock: config/media-versions.lock.json (fedora 45, sha256 a529b5e3e811…)
mesa mesa-26.3.2 · intel-media intel-media-26.3.5 · gmmlib intel-gmmlib-22.10.2 · libva 2.24.1 · ffmpeg n9.1
amd-mesa     missing/stale
intel-media  missing/stale
intel-mesa   missing/stale
ffmpeg       missing/stale

$ media_cache_record + media_cache_ok cycle
verify=ok
tamper=detected
```

Landed since:

- `host-media-build.sh build` runs the AMD Mesa / Intel media / Intel Mesa /
  FFmpeg builders with the lock env and records each RPM into the cache
  (skips any component whose manifest still matches the lock).
- `build/media-prepare.sh` verifies/creates the cache and copies the RPMs into
  `TMOS-data/output/TMOS/packages` for the image build.
- `tests/test-media-lock.sh` (wired into preflight) checks lock parsing, cache
  verify, tamper detection and the owner-only `--update` guard.

Still to wire (after the running image build finishes):

1. Call `build/media-prepare.sh` from `build.sh` before steps 14–17 and make the
   guest skip its compile phases when the cache is present.
2. Drop the guest media toolchain install phase.
