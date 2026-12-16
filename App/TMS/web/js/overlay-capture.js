const params = new URLSearchParams(location.search);
const frame = document.getElementById('source');
function applyConfig(config) {
  const url = config.url ?? params.get('url');
  try {
    const parsed = new URL(url);
  if (!['http:', 'https:'].includes(parsed.protocol) || parsed.username || parsed.password)
    throw new Error('invalid overlay URL');
    if (frame.src !== parsed.href) frame.src = parsed.href;
    const layer = Number(config.layer ?? params.get('layer') ?? 0);
    const x = Number(config.x ?? params.get('x') ?? 0);
    const y = Number(config.y ?? params.get('y') ?? 0);
    const width = Number(config.width ?? params.get('width') ?? 640);
    const height = Number(config.height ?? params.get('height') ?? 360);
    const opacity = Number(config.opacity ?? params.get('opacity') ?? 100);
    const fps = Number(config.fps ?? params.get('fps') ?? 30);
    const viewportWidth = Number(config.viewportWidth ?? params.get('vw') ?? 640);
    const viewportHeight = Number(config.viewportHeight ?? params.get('vh') ?? 360);
    const crop = [['cropLeft','cl'],['cropTop','ct'],['cropRight','cr'],['cropBottom','cb']]
      .map(([key, parameter]) => Math.round(Number(config[key] ?? params.get(parameter) ?? 0) * 10000));
    if (crop.some(value => !Number.isInteger(value) || value < 0 || value >= 10000) ||
        crop[0] + crop[2] >= 10000 || crop[1] + crop[3] >= 10000) throw new Error('invalid crop');
    document.title = `TMS_OVERLAY:${layer},${x},${y},${width},${height},${opacity},${fps},${viewportWidth},${viewportHeight},${crop.join(',')}`;
  } catch {
    document.body.replaceChildren();
  }
}
window.addEventListener('message', event => {
  if (event.origin !== location.origin || event.data?.type !== 'tms-overlay-config') return;
  applyConfig(event.data);
});
applyConfig({});
