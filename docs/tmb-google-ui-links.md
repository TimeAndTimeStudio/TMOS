# TMB browser-owned Google links — 2026-11-12

## Scope

TMB removes selected Google-owned help, store, and account links from Chromium's own browser UI. This prevents those controls from navigating to Google pages when users click them. The patch is scoped to known browser-owned controls; it does not claim to remove every Google URL in Chromium or block links in ordinary websites.

The following browser UI controls are removed or made inert:

| Browser surface | Change |
|---|---|
| Redirect-loop error page | Removed the “Try deleting your cookies” link to `support.google.com/chrome?p=rl_error` and its localized variants. The error message and Reload action remain. |
| Accessibility settings | Removed the Web Store link. |
| About TMB | Removed Google help/privacy and updater links. |
| Extension details | Removed Web Store, review, and Manifest V2 help links. |
| Bookmarks toolbar | Removed the Help Center command. |
| Payment methods | Removed remote Google Payments/Wallet edit links; local card operations remain. |
| Passkey upgrade bubble | Removed the Google help link and localized equivalents. |

This is a browser-owned UI change. It does not filter websites, bookmarks, downloads, or user-provided URLs. Existing TMB desktop-isolation behavior remains responsible for external application handoffs.

## Implementation

- `App/TMB/scripts/remove_google_ui_links_tmb.cjs` applies the source changes, validates expected upstream anchors, and is idempotent.
- Both `App/TMB/scripts/build_tmb.sh` and `App/TMB/scripts/setup_tmb.sh` run the patch so fresh and incremental TMB checkouts receive it.
- Localized strings are handled where the same control appears in translated resources. If upstream source anchors change, the patch stops instead of silently producing a partial edit.

## Build and verification

The TMB Chromium shell was incrementally built and packaged, then included in the Fedora 45 TMOS image. The installed development-host app was not replaced.

- Archive: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (225 MiB)
- Build log: `/home/timeandtime/Documents/EDIT/TMOS-data/log/TMA/build/20261112-091133-17745/output.log`
- Full guest/image build log: `/home/timeandtime/Documents/EDIT/TMOS-data/work/TMOS/qemu-build/20261112T022432Z-22045/guest-build.log`
- Package: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (235,676,799 bytes)
- SHA-256 of built, staged and archived `tmb-bin`: `fd233b832fd9371e3878abffdc2dafc40abc2df2d35a9225070fd5e6a54e6efc`
- Archive build/package completed; redirect-loop and build-version regression test suites passed. The TMB binary hash is recorded in the Fedora 45 image manifest.
- The image release SHA-256 is `8a216d71d3e932fc6aa10b0779ad748463529bbe93e8b27f0062925c9b2b97e4`; see [Fedora image build](fedora-image-build.md).

The checks confirm the selected strings/URLs are absent from the built binary/resources covered by the patch. Changed screens were not all exercised in a live GUI, so this is source/build evidence rather than full interactive UI certification.

## Recheck after Chromium updates

The patch script expects a Chromium source directory argument and has no standalone `--check` mode. Re-run it through `App/TMB/scripts/setup_tmb.sh` or `App/TMB/scripts/build_tmb.sh`, then run the regression tests. Review any anchor mismatch before changing the patch. Rebuild and package from the same Chromium build output, and verify the archive member hash before distributing it.

See [work.md](../work.md), section “TMB Google-owned browser UI links and Fedora 45 image (2026-11-12),” for the complete run record.
