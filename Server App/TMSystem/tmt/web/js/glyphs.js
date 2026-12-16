// Owner: Time And Time Studio

// Draw terminal graphics from cell geometry, independently of font bearings.
// See VTE src/minifont.cc for the same rendering principle; this is a separate
// SVG implementation for the web renderer. Original Unicode text stays selectable.

// Arms in up/right/down/left order: 0 none, 1 light, 2 heavy, 3 double.
const BOX_CONNECTIONS = [
  '0101', '0202', '1010', '2020', '0101', '0202', '1010', '2020', '0101', '0202', '1010', '2020', '0110', '0210', '0120', '0220',
  '0011', '0012', '0021', '0022', '1100', '1200', '2100', '2200', '1001', '1002', '2001', '2002', '1110', '1210', '2110', '1120',
  '2120', '2210', '1220', '2220', '1011', '1012', '2011', '1021', '2021', '2012', '1022', '2022', '0111', '0112', '0211', '0212',
  '0121', '0122', '0221', '0222', '1101', '1102', '1201', '1202', '2101', '2102', '2201', '2202', '1111', '1112', '1211', '1212',
  '2111', '1121', '2121', '2112', '2211', '1122', '1221', '2212', '1222', '2122', '2221', '2222', '0101', '0202', '1010', '2020',
  '0303', '3030', '0310', '0130', '0330', '0013', '0031', '0033', '1300', '3100', '3300', '1003', '3001', '3003', '1310', '3130',
  '3330', '1013', '3031', '3033', '0313', '0131', '0333', '1303', '3101', '3303', '1313', '3131', '3333', '0110', '0011', '1001',
  '1100', '0000', '0000', '0000', '0001', '1000', '0100', '0010', '0002', '2000', '0200', '0020', '0201', '1020', '0102', '2010',
];

const QUADRANTS = [4, 8, 1, 13, 9, 7, 11, 2, 6, 14];
const svgCache = new Map();

function rect(x, y, width, height, extra = '') {
  return `<rect x="${x}" y="${y}" width="${width}" height="${height}"${extra}/>`;
}

function block(cp) {
  if (cp === 0x2580) return rect(0, 0, 8, 4);
  if (cp <= 0x2588) {
    const height = cp - 0x2580;
    return rect(0, 8 - height, 8, height);
  }
  if (cp <= 0x258f) return rect(0, 0, 0x2590 - cp, 8);
  if (cp === 0x2590) return rect(4, 0, 4, 8);
  if (cp <= 0x2593) return rect(0, 0, 8, 8, ` fill-opacity="${(cp - 0x2590) / 4}"`);
  if (cp === 0x2594) return rect(0, 0, 8, 1);
  if (cp === 0x2595) return rect(7, 0, 1, 8);
  const mask = QUADRANTS[cp - 0x2596];
  let shapes = '';
  for (let i = 0; i < 4; i += 1) {
    if (mask & (1 << i)) shapes += rect((i % 2) * 4, (i >> 1) * 4, 4, 4);
  }
  return shapes;
}

function stroke(path, width = 1, extra = '') {
  return `<path d="${path}" fill="none" stroke="currentColor" stroke-width="${width}" vector-effect="non-scaling-stroke"${extra}/>`;
}

function box(cp) {
  if (cp >= 0x2571 && cp <= 0x2573) {
    return stroke(`${cp !== 0x2572 ? 'M0 16L8 0' : ''}${cp !== 0x2571 ? 'M0 0L8 16' : ''}`);
  }
  if (cp >= 0x256d && cp <= 0x2570) {
    return stroke([
      'M4 16V12Q4 8 8 8', 'M0 8Q4 8 4 12V16',
      'M0 8Q4 8 4 4V0', 'M4 0V4Q4 8 8 8',
    ][cp - 0x256d], 1, ' shape-rendering="geometricPrecision"');
  }
  const arms = [...BOX_CONNECTIONS[cp - 0x2500]].map(Number);
  let shapes = '';
  const dashed = (cp >= 0x2504 && cp <= 0x250b) || (cp >= 0x254c && cp <= 0x254f);
  if (dashed) {
    const horizontal = arms[1] > 0;
    const count = cp >= 0x254c ? 2 : cp >= 0x2508 ? 4 : 3;
    const length = horizontal ? 8 : 16;
    for (let i = 0; i < count; i += 1) {
      const start = i * length / count;
      const end = start + length / count * 0.65;
      shapes += stroke(horizontal ? `M${start} 8H${end}` : `M4 ${start}V${end}`, Math.max(...arms));
    }
    return shapes;
  }
  // Double line corners need two continuous parallel paths through the bend.
  const doubles = {
    0x2554: 'M8 6H3V16M8 10H5V16',
    0x2557: 'M0 6H5V16M0 10H3V16',
    0x255a: 'M3 0V10H8M5 0V6H8',
    0x255d: 'M5 0V10H0M3 0V6H0',
  };
  if (doubles[cp]) return stroke(doubles[cp]);
  for (let direction = 0; direction < 4; direction += 1) {
    const weight = arms[direction];
    if (!weight) continue;
    if (weight === 3) {
      for (const offset of [-1, 1]) {
        shapes += stroke(direction === 0 ? `M${4 + offset} 8V0`
          : direction === 1 ? `M4 ${8 + offset * 2}H8`
          : direction === 2 ? `M${4 + offset} 8V16` : `M4 ${8 + offset * 2}H0`);
      }
    } else {
      shapes += stroke(['M4 8V0', 'M4 8H8', 'M4 8V16', 'M4 8H0'][direction], weight,
        ' stroke-linecap="square"');
    }
  }
  return shapes;
}

export function graphicToHtml(text) {
  if (text.length !== 1) return null;
  const cp = text.codePointAt(0);
  if (cp < 0x2500 || cp > 0x259f) return null;
  let svg = svgCache.get(cp);
  if (!svg) {
    const isBlock = cp >= 0x2580;
    svg = `<svg aria-hidden="true" focusable="false" viewBox="0 0 8 ${isBlock ? 8 : 16}" preserveAspectRatio="none" shape-rendering="crispEdges" fill="currentColor">${isBlock ? block(cp) : box(cp)}</svg>`;
    svgCache.set(cp, svg);
  }
  return `<span class="glyph-source">${text}</span>${svg}`;
}
