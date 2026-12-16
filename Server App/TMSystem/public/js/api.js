// TMSystem — Client API Utilities
// Date: 2026-11-16

export class ApiError extends Error {
  constructor(status, code, message, data = {}) {
    super(message || code || 'API Request Failed');
    this.name = 'ApiError';
    this.status = status;
    this.code = code;
    this.data = data;
  }
}

export async function api(method, path, body = null, options = {}) {
  const headers = {
    'X-TMSystem-Request': '1',
    ...(options.headers || {}),
  };

  let serializedBody = null;
  if (body !== null && body !== undefined) {
    if (typeof body === 'object' && !(body instanceof Blob) && !(body instanceof ArrayBuffer)) {
      headers['Content-Type'] = 'application/json';
      serializedBody = JSON.stringify(body);
    } else {
      serializedBody = body;
    }
  }

  const res = await fetch(path, {
    method: method.toUpperCase(),
    headers,
    body: serializedBody,
    signal: options.signal,
  });

  if (res.status === 204) {
    return null;
  }

  let data = null;
  const contentType = res.headers.get('content-type') || '';
  if (contentType.includes('application/json')) {
    try {
      data = await res.json();
    } catch {
      data = null;
    }
  } else {
    data = await res.text();
  }

  if (!res.ok) {
    const code = (data && data.code) || `HTTP_${res.status}`;
    const message = (data && data.message) || res.statusText || 'Request failed';
    throw new ApiError(res.status, code, message, data);
  }

  return data;
}

export function uploadFileXHR(url, file, onProgress, signal) {
  let xhrRef = null;
  const promise = new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhrRef = xhr;
    xhr.open('PUT', url, true);
    xhr.setRequestHeader('X-TMSystem-Request', '1');
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');

    const handleAbort = () => {
      try { xhr.abort(); } catch {}
      reject(new DOMException('Upload aborted', 'AbortError'));
    };

    if (signal) {
      if (signal.aborted) {
        handleAbort();
        return;
      }
      if (typeof signal.addEventListener === 'function') {
        signal.addEventListener('abort', handleAbort, { once: true });
      }
    }

    xhr.onabort = () => {
      reject(new DOMException('Upload aborted', 'AbortError'));
    };

    if (xhr.upload && onProgress) {
      xhr.upload.onprogress = (evt) => {
        if (evt.lengthComputable) {
          onProgress(evt.loaded, evt.total);
        }
      };
    }

    xhr.onload = () => {
      if (xhr.status >= 200 && xhr.status < 300) {
        resolve();
      } else {
        let errData = {};
        try {
          errData = JSON.parse(xhr.responseText);
        } catch {}
        reject(new ApiError(xhr.status, errData.code || 'UPLOAD_FAILED', errData.message || 'File upload failed', errData));
      }
    };

    xhr.onerror = () => {
      reject(new ApiError(0, 'NETWORK_ERROR', 'Network error during upload'));
    };

    xhr.send(file);
  });

  promise.xhr = xhrRef;
  promise.abort = () => {
    if (xhrRef) {
      try { xhrRef.abort(); } catch {}
    }
  };
  return promise;
}
