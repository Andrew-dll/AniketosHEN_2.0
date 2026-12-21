async function jpegInfo(file) {
  const info = { orientation: 1, width: 0, height: 0 };
  const head = new Uint8Array(await file.slice(0, 131072).arrayBuffer());
  if (head.length < 4 || head[0] !== 0xff || head[1] !== 0xd8) return info;
  const u16 = (p, little) => little
    ? head[p] | (head[p + 1] << 8)
    : (head[p] << 8) | head[p + 1];
  const u32 = (p, little) => (little
    ? (head[p] | (head[p + 1] << 8) | (head[p + 2] << 16) | (head[p + 3] << 24))
    : ((head[p] << 24) | (head[p + 1] << 16) | (head[p + 2] << 8) | head[p + 3])) >>> 0;
  let at = 2;
  while (at + 2 <= head.length) {
    if (head[at] !== 0xff) break;
    while (at < head.length && head[at] === 0xff) at++;
    if (at >= head.length) break;
    const marker = head[at++];
    if (marker === 0xd8 || marker === 0x01 || (marker >= 0xd0 && marker <= 0xd7)) continue;
    if (marker === 0xda || marker === 0xd9) break;
    if (at + 2 > head.length) break;
    const length = u16(at, false);
    if (length < 2) break;
    const body = at + 2;
    const end = at + length;
    if (end > head.length) break;
    if (marker === 0xe1 && length >= 8 &&
        head[body] === 0x45 && head[body + 1] === 0x78 &&
        head[body + 2] === 0x69 && head[body + 3] === 0x66 &&
        head[body + 4] === 0 && head[body + 5] === 0) {
      const tiff = body + 6;
      if (tiff + 8 <= end) {
        const little = head[tiff] === 0x49 && head[tiff + 1] === 0x49;
        if (u16(tiff + 2, little) === 0x2a) {
          const ifd = tiff + u32(tiff + 4, little);
          if (ifd + 2 <= end) {
            const count = u16(ifd, little);
            for (let i = 0; i < count; i++) {
              const entry = ifd + 2 + i * 12;
              if (entry + 12 > end) break;
              if (u16(entry, little) !== 0x0112) continue;
              const type = u16(entry + 2, little);
              const value = type === 3 ? u16(entry + 8, little)
                : type === 4 ? u32(entry + 8, little)
                : type === 1 ? head[entry + 8] : 1;
              if (value >= 1 && value <= 8) info.orientation = value;
            }
          }
        }
      }
    } else if ((marker >= 0xc0 && marker <= 0xc3) ||
               (marker >= 0xc5 && marker <= 0xc7) ||
               (marker >= 0xc9 && marker <= 0xcb) ||
               (marker >= 0xcd && marker <= 0xcf)) {
      if (body + 5 <= end) {
        info.height = u16(body + 1, false);
        info.width = u16(body + 3, false);
      }
    }
    at = end;
  }
  return info;
}

function loadImage(file) {
  return new Promise((resolve, reject) => {
    const url = URL.createObjectURL(file);
    const image = new Image();
    image.onload = () => {
      URL.revokeObjectURL(url);
      resolve(image);
    };
    image.onerror = () => {
      URL.revokeObjectURL(url);
      reject(new Error('image decode failed'));
    };
    image.src = url;
  });
}

export async function normalizeImageOrientation(file) {
  if (!file || !/\.(jpe?g)$/i.test(file.name) || typeof Image !== 'function' ||
      typeof document === 'undefined' || typeof URL === 'undefined')
    return file;
  let info = { orientation: 1, width: 0, height: 0 };
  try { info = await jpegInfo(file); } catch { return file; }
  const orientation = info.orientation;
  if (orientation === 1) return file;
  let image;
  try { image = await loadImage(file); } catch { return file; }
  try {
    const width = image.naturalWidth || image.width;
    const height = image.naturalHeight || image.height;
    if (!width || !height) return file;
    const swapped = orientation >= 5 && orientation <= 8;
    const browserOriented = !swapped || info.width <= 0 || info.height <= 0 ||
      info.width === info.height ||
      (width === info.height && height === info.width);
    if (browserOriented) {
      const canvas = document.createElement('canvas');
      canvas.width = width;
      canvas.height = height;
      const ctx = canvas.getContext('2d');
      if (!ctx) return file;
      ctx.drawImage(image, 0, 0, width, height);
      const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', 0.95));
      if (!blob || !blob.size) return file;
      return new File([blob], file.name, { type: 'image/jpeg', lastModified: file.lastModified || Date.now() });
    }
    const canvas = document.createElement('canvas');
    canvas.width = swapped ? height : width;
    canvas.height = swapped ? width : height;
    const ctx = canvas.getContext('2d');
    if (!ctx) return file;
    switch (orientation) {
    case 2: ctx.transform(-1, 0, 0, 1, width, 0); break;
    case 3: ctx.transform(-1, 0, 0, -1, width, height); break;
    case 4: ctx.transform(1, 0, 0, -1, 0, height); break;
    case 5: ctx.transform(0, 1, 1, 0, 0, 0); break;
    case 6: ctx.transform(0, 1, -1, 0, height, 0); break;
    case 7: ctx.transform(0, -1, -1, 0, height, width); break;
    case 8: ctx.transform(0, -1, 1, 0, 0, width); break;
    default: break;
    }
    ctx.drawImage(image, 0, 0);
    const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', 0.95));
    if (!blob || !blob.size) return file;
    return new File([blob], file.name, { type: 'image/jpeg', lastModified: file.lastModified || Date.now() });
  } catch {
    return file;
  }
}
