// Horizontal scrollbar for TMF's wide tables.
// Native Chromium scrollbars page on track clicks and cannot be intercepted
// from the page, so the table gets a slim rail whose track jumps immediately
// and whose thumb can be dragged. The vertical native scrollbar is unchanged.

const MIN_THUMB = 24;

export function initHorizontalScrollbar({scroller, rail, thumb}) {
  if (!scroller || !rail || !thumb)
    return {update() {}};

  let dragging = false;
  let pointerStart = 0;
  let scrollStart = 0;
  let thumbSize = MIN_THUMB;

  const maxScroll = () => Math.max(0, scroller.scrollWidth - scroller.clientWidth);
  const travel = () => Math.max(1, rail.clientWidth - thumbSize);

  function update() {
    const max = maxScroll();
    rail.hidden = max <= 1;
    if (rail.hidden)
      return;

    const viewport = Math.max(1, scroller.clientWidth);
    const content = Math.max(viewport, scroller.scrollWidth);
    thumbSize = Math.max(MIN_THUMB, Math.round(viewport * viewport / content));
    const space = travel();
    const left = max > 0 ? scroller.scrollLeft / max * space : 0;

    thumb.style.width = `${thumbSize}px`;
    thumb.style.transform = `translateX(${left}px)`;
    rail.setAttribute('aria-valuemax', String(Math.round(max)));
    rail.setAttribute('aria-valuenow', String(Math.round(scroller.scrollLeft)));
    rail.setAttribute('aria-valuetext', `${Math.round(scroller.scrollLeft)} of ${Math.round(max)} pixels`);
  }

  function jumpTo(clientX) {
    const bounds = rail.getBoundingClientRect();
    const max = maxScroll();
    const target = Math.max(0, Math.min(max,
      (clientX - bounds.left - thumbSize / 2) / travel() * max));
    scroller.scrollLeft = target;
    update();
  }

  scroller.addEventListener('scroll', update, {passive: true});
  window.addEventListener('resize', update);

  if (typeof ResizeObserver === 'function')
    new ResizeObserver(update).observe(scroller);
  if (typeof MutationObserver === 'function')
    new MutationObserver(update).observe(scroller, {childList: true, subtree: true});

  rail.addEventListener('pointerdown', event => {
    if (rail.hidden || event.button !== 0)
      return;
    if (event.target === thumb) {
      dragging = true;
      pointerStart = event.clientX;
      scrollStart = scroller.scrollLeft;
    } else {
      jumpTo(event.clientX);
    }
    rail.setPointerCapture(event.pointerId);
    event.preventDefault();
  });

  rail.addEventListener('pointermove', event => {
    if (!dragging)
      return;
    const max = maxScroll();
    scroller.scrollLeft = scrollStart +
      (event.clientX - pointerStart) / travel() * max;
  });

  const stopDragging = () => { dragging = false; };
  rail.addEventListener('pointerup', stopDragging);
  rail.addEventListener('pointercancel', stopDragging);

  rail.addEventListener('wheel', event => {
    if (maxScroll() <= 0)
      return;
    scroller.scrollLeft += event.deltaX + event.deltaY;
    event.preventDefault();
  }, {passive: false});

  rail.addEventListener('keydown', event => {
    const page = Math.max(1, scroller.clientWidth);
    const actions = {
      ArrowLeft: -40,
      ArrowRight: 40,
      PageUp: -page,
      PageDown: page,
      Home: -Infinity,
      End: Infinity,
    };
    if (!(event.key in actions))
      return;
    event.preventDefault();
    const value = actions[event.key];
    scroller.scrollLeft = value === -Infinity ? 0
      : value === Infinity ? scroller.scrollWidth
        : scroller.scrollLeft + value;
  });

  update();
  return {update};
}