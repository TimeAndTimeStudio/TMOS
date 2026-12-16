// TMGit — API wrapper. Every non-GET request carries X-TMGit-Request: 1.
// Uploads use XHR because fetch cannot report upload progress.

let configCache = null;

/** GET /api/config, fetched once and cached (limits + Git version). */
export async function getConfig() {
  if (configCache) return configCache;
  const data = await api("GET", "/api/config");
  configCache = data;
  return configCache;
}

export function resetConfig() {
  configCache = null;
}

export async function api(method, path, body) {
  const headers = { Accept: "application/json" };
  const init = { method, headers, credentials: "same-origin" };
  if (method !== "GET" && method !== "HEAD") {
    headers["X-TMGit-Request"] = "1";
    if (body !== undefined && !(body instanceof FormData)) {
      headers["Content-Type"] = "application/json";
    }
  }
  if (body !== undefined) {
    init.body = body instanceof FormData ? body : JSON.stringify(body);
  }

  let res;
  try {
    res = await fetch(path, init);
  } catch {
    const err = new Error("Cannot reach the server.");
    err.status = 0;
    err.data = null;
    throw err;
  }

  let data = null;
  const text = await res.text();
  if (text) {
    try {
      data = JSON.parse(text);
    } catch {
      data = null;
    }
  }

  if (!res.ok) {
    const err = new Error((data && data.message) || `Request failed (${res.status}).`);
    err.status = res.status;
    err.data = data;
    err.code = data && data.code;
    throw err;
  }
  return data;
}

/**
 * Multipart upload with progress.
 * @param {string} url
 * @param {FormData} formData
 * @param {{onProgress?:(fraction:number, loaded:number, total:number)=>void, signal?:AbortSignal}} [opts]
 * @returns {Promise<any>}
 */
export function uploadWithProgress(url, formData, opts = {}) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", url, true);
    xhr.withCredentials = true;
    xhr.setRequestHeader("X-TMGit-Request", "1");
    xhr.setRequestHeader("Accept", "application/json");
    xhr.responseType = "text";

    const onAbort = () => xhr.abort();
    if (opts.signal) {
      if (opts.signal.aborted) {
        const err = new Error("Upload cancelled.");
        err.aborted = true;
        reject(err);
        return;
      }
      opts.signal.addEventListener("abort", onAbort, { once: true });
    }
    const cleanup = () => {
      if (opts.signal) opts.signal.removeEventListener("abort", onAbort);
    };

    xhr.upload.onprogress = (event) => {
      if (!opts.onProgress) return;
      const total = event.lengthComputable ? event.total : 0;
      const fraction = total > 0 ? event.loaded / total : 0;
      opts.onProgress(fraction, event.loaded, total);
    };

    xhr.onload = () => {
      cleanup();
      let data = null;
      try {
        data = xhr.responseText ? JSON.parse(xhr.responseText) : null;
      } catch {
        data = null;
      }
      if (xhr.status >= 200 && xhr.status < 300) {
        resolve(data);
        return;
      }
      const err = new Error((data && data.message) || `Upload failed (${xhr.status}).`);
      err.status = xhr.status;
      err.data = data;
      err.code = data && data.code;
      reject(err);
    };

    xhr.onerror = () => {
      cleanup();
      const err = new Error("Cannot reach the server.");
      err.status = 0;
      reject(err);
    };

    xhr.onabort = () => {
      cleanup();
      const err = new Error("Upload cancelled.");
      err.aborted = true;
      reject(err);
    };

    xhr.send(formData);
  });
}
