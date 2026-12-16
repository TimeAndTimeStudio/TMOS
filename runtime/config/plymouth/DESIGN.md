# TMOS Plymouth themes

All TMOS Plymouth themes are static. They show the TMOS mark on a black
background; the installer may show `INSTALLER`, and the Server profile may
show `Server`. Shutdown and reboot show only the mark.

The themes contain no loader, spinner, progress animation, fade, haze, moving
sprite, timed intro, or end animation. Theme scripts only place the static
artwork after Plymouth reports a framebuffer refresh.

`build/generate-installer-splash.cjs` generates the 112×112 logo and stages
the installer, workstation, and Server script themes under
`TMOS-data/work/TMOS/installer-artwork/`.
