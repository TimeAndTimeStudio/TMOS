# TD — TMOS Desktop build system (phase M0)
#
# Pure make + shell + cc.  No foreign-language build system.
#
#   make            validate module.conf, then build all 27 modules
#   make test       run every module's unit tests (headless)
#   make validate   check module.conf (missing dep / dep cycle are rejected)
#   make check-deps fail if any artifact links a forbidden/non-allowed library
#   make pack       pack each built module (build/packages/*.tar.gz)
#   make clean      remove build outputs

TD_ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))

.PHONY: all build test validate check-deps pack clean tool-test verify asan m8-boot m8-desktop m8-desktop-negative m8-desktop-run td-full-image td-full-desktop td-full-negative acceptance

all: validate build

validate:
	bash tools/validate-module-conf.sh

build: validate
	bash tools/build-all.sh

test:
	bash tools/run-all-tests.sh

tool-test:
	bash tests/run-tool-tests.sh

# AddressSanitizer/leak run over every module test (needs an existing ASan
# runtime; see tools/asan-test.sh).  Not part of `verify`.
asan: build
	bash tools/asan-test.sh

# Full M0 gate: build, unit tests, ABI/dep tooling, allow-ABI check.
verify: validate build test tool-test check-deps
	@printf 'verify: M0 gate passed\n'

# M8 boot gate: build a root image, boot it with systemd as PID 1 under QEMU,
# run the installed-payload checks inside the booted system, then prove the
# harness fails a deliberately broken image. Not part of `verify` (needs KVM
# and a host kernel; see tools/m8-boot-test.sh).
m8-boot: build
	bash tools/m8-boot-test.sh

# M8 desktop gate: compose the desktop image (session + KMS scanout + panel),
# boot it with virtio-gpu/keyboard/tablet, inject real input through QMP and
# require the guest to report [desk] RESULT PASS.
m8-desktop: build
	bash tools/qemu-m8-desktop.sh

# Negative control for the desktop gate: same image, no injected input; the
# guest must fail its input checks.
m8-desktop-negative: build
	bash tools/qemu-m8-desktop.sh --negative

# Boot the same image on a visible display for manual use: no check unit and no
# auto poweroff.  Close the QEMU window to stop.  TD_QEMU_DISPLAY=gtk|sdl.
m8-desktop-run: build
	bash tools/qemu-m8-desktop.sh --interactive

# Full GNOME-free image: compose a Fedora root filesystem from the M8 desktop
# profile (rootless, RPM download + extraction) and layer the TD payload.
td-full-image: build
	bash tools/td-full-rootfs.sh build/td-full-rootfs

# Boot the full image and run the same installed-desktop gate.
td-full-desktop: build
	bash tools/qemu-m8-desktop.sh --full

td-full-negative: build
	bash tools/qemu-m8-desktop.sh --full --negative

# M9 acceptance summary over a qemu-m1-guest.sh log (hardware stays NOT RUN).
#   make acceptance QEMU_LOG=/tmp/qemu-....log
#   make acceptance QEMU_LOG=... DESKTOP_LOG=.../serial.log   (adds the
#   installed systemd desktop gate)
acceptance:
	bash tools/m9-acceptance.sh $(if $(QEMU_LOG),--log $(QEMU_LOG),) \
	  $(if $(DESKTOP_LOG),--desktop-log $(DESKTOP_LOG),)

check-deps:
	bash tools/check-deps.sh

pack:
	@for d in $(TD_ROOT)/modules/*/; do bash tools/module-pack.sh "$${d%/}"; done

clean:
	rm -rf $(TD_ROOT)/modules/*/build $(TD_ROOT)/build
