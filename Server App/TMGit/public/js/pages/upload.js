// TMGit — Upload tab: pickers, drag-and-drop, preview, progress, commit.
import { api, getConfig, uploadWithProgress } from "../api.js";
import { el, clear, toast, errorMessage, formatBytes, commitWord, svgIcon } from "../ui.js";

const PREVIEW_LIMIT = 100;

export async function renderUploadTab(panel, name, { setCommitCount }) {
  const cfg = await getConfig();
  const limits = cfg.limits;
  const repoUrl = `/api/repos/${encodeURIComponent(name)}`;

  /** @type {Map<string, {path:string, file:File}>} path → entry (later picks replace) */
  const selection = new Map();
  /** @type {Map<string, {fill:HTMLElement, track:HTMLElement, pctLabel:HTMLElement, size:number}>} */
  const fileProgressMap = new Map();
  let busy = false;

  const err = el("p", { class: "err", role: "alert" });
  const previewHost = el("div", { class: "stack" });
  const statsHost = el("div", { class: "stats" });
  const fileInput = el("input", {
    type: "file",
    multiple: true,
    class: "sr-only",
    onChange: (event) => {
      addPaths([...event.target.files].map((file) => ({ path: file.name, file })));
      event.target.value = "";
    },
  });
  const folderInput = el("input", {
    type: "file",
    webkitdirectory: "",
    directory: "",
    class: "sr-only",
    onChange: (event) => {
      addPaths(
        [...event.target.files].map((file) => ({
          path: file.webkitRelativePath || file.name,
          file,
        })),
      );
      event.target.value = "";
    },
  });

  const messageInput = el("input", {
    class: "input",
    type: "text",
    id: "commitMessage",
    name: "message",
    maxlength: String(limits.maxMessageLength),
    autocomplete: "off",
    placeholder: `Upload: 0 files`,
    "aria-label": "Commit message (optional)",
  });

  const cancelBtn = el("button", {
    class: "btn secondary shrink",
    type: "button",
    hidden: true,
    text: "Cancel",
  });
  const submitBtn = el("button", {
    class: "btn primary shrink",
    type: "submit",
    text: "Upload & commit",
  });
  const clearBtn = el("button", {
    class: "btn secondary shrink",
    type: "button",
    text: "Clear",
    onClick: () => {
      selection.clear();
      err.textContent = "";
      renderPreview();
    },
  });

  function distinctFolders(paths) {
    const dirs = new Set();
    for (const p of paths) {
      const idx = p.lastIndexOf("/");
      if (idx > 0) dirs.add(p.slice(0, idx));
    }
    return dirs.size;
  }

  function problems() {
    const entries = [...selection.values()];
    const paths = entries.map((e) => e.path);
    const issues = [];
    if (entries.length > limits.maxFiles) {
      issues.push(`Too many files (limit ${limits.maxFiles}).`);
    }
    let total = 0;
    for (const { path, file } of entries) {
      total += file.size;
      if (file.size > limits.maxFileBytes) {
        issues.push(`File too large (limit ${formatBytes(limits.maxFileBytes)}): ${path}`);
      }
    }
    if (total > limits.maxTotalBytes) {
      issues.push(`Upload too large (limit ${formatBytes(limits.maxTotalBytes)}).`);
    }
    return { issues, total, paths };
  }

  function renderPreview() {
    const { issues, total, paths } = problems();
    const files = selection.size;

    statsHost.replaceChildren(
      stat(String(files), "Files"),
      stat(String(distinctFolders(paths)), "Folders"),
      stat(formatBytes(total), "Size"),
    );

    messageInput.placeholder = `Upload: ${files} ${files === 1 ? "file" : "files"}`;
    submitBtn.disabled = busy || files === 0 || issues.length > 0;
    clearBtn.disabled = files === 0;

    err.textContent = issues.join(" ");

    clear(previewHost);
    if (files === 0) {
      return;
    }
    fileProgressMap.clear();
    const rows = el("div", { class: "rows" });
    const shown = paths.slice(0, PREVIEW_LIMIT);
    for (const path of shown) {
      const entry = selection.get(path);
      const fill = el("div", { class: "file-progress-fill" });
      const track = el("div", { class: "file-progress-bar" }, fill);
      const pctLabel = el("span", { class: "mono file-progress-pct", text: formatBytes(entry.file.size) });
      const removeBtn = el(
        "button",
        {
          class: "file-remove-btn",
          type: "button",
          title: "Remove file",
          "aria-label": `Remove ${path}`,
          disabled: busy,
          onClick: () => {
            if (busy) return;
            selection.delete(path);
            renderPreview();
          },
        },
        svgIcon("trash", 16),
      );

      const item = el(
        "div",
        { class: "upload-file-box" },
        el("span", { class: "upload-file-name", text: path, title: path }),
        track,
        pctLabel,
        removeBtn,
      );

      fileProgressMap.set(path, { fill, track, pctLabel, size: entry.file.size });
      rows.append(item);
    }
    if (paths.length > shown.length) {
      rows.append(
        el("div", { class: "item" }, el("span", {
          class: "item-meta",
          text: `+ ${paths.length - shown.length} more`,
        })),
      );
    }
    previewHost.append(rows);
  }

  function stat(value, label) {
    return el("div", { class: "stat" }, el("strong", { text: value }), el("span", { text: label }));
  }

  function addPaths(entries) {
    for (const entry of entries) {
      if (!entry || !entry.file) continue;
      selection.set(entry.path, entry);
    }
    err.textContent = "";
    renderPreview();
  }

  // ── drag and drop (walks directories, chunked readEntries) ───────────
  function readAllEntries(reader) {
    return new Promise((resolve, reject) => {
      const all = [];
      const step = () => {
        reader.readEntries(
          (batch) => {
            if (batch.length === 0) resolve(all);
            else {
              all.push(...batch);
              step();
            }
          },
          (error) => reject(error),
        );
      };
      step();
    });
  }

  async function walkEntry(entry, prefix) {
    if (entry.isFile) {
      const file = await new Promise((resolve, reject) => entry.file(resolve, reject));
      return [{ path: prefix + entry.name, file }];
    }
    if (!entry.isDirectory) return [];
    const childPrefix = `${prefix}${entry.name}/`;
    const children = await readAllEntries(entry.createReader());
    const nested = await Promise.all(children.map((child) => walkEntry(child, childPrefix)));
    return nested.flat();
  }

  async function entriesFromDataTransfer(dataTransfer) {
    const items = dataTransfer.items ? [...dataTransfer.items] : [];
    const entries = [];
    for (const item of items) {
      if (item.kind !== "file") continue;
      const entry = item.webkitGetAsEntry ? item.webkitGetAsEntry() : null;
      if (entry) entries.push(entry);
    }
    if (entries.length > 0) {
      const walked = await Promise.all(entries.map((entry) => walkEntry(entry, "")));
      return walked.flat();
    }
    return [...dataTransfer.files].map((file) => ({ path: file.name, file }));
  }

  const dropzone = el(
    "div",
    {
      class: "dropzone",
      onDragOver: (event) => {
        event.preventDefault();
        dropzone.classList.add("over");
      },
      onDragLeave: () => dropzone.classList.remove("over"),
      onDrop: async (event) => {
        event.preventDefault();
        dropzone.classList.remove("over");
        try {
          const dropped = await entriesFromDataTransfer(event.dataTransfer);
          addPaths(dropped);
        } catch {
          err.textContent = "Could not read the dropped files.";
        }
      },
    },
    el("span", { class: "dz-title", text: "Drop files or folders here" }),
    el(
      "div",
      { class: "dz-actions" },
      el("button", {
        class: "btn secondary",
        type: "button",
        text: "Choose files",
        onClick: () => fileInput.click(),
      }),
      el("button", {
        class: "btn secondary",
        type: "button",
        text: "Choose folder",
        onClick: () => folderInput.click(),
      }),
    ),
    fileInput,
    folderInput,
  );

  function setBusy(next) {
    busy = next;
    submitBtn.disabled = next || selection.size === 0;
    clearBtn.disabled = next || selection.size === 0;
    messageInput.disabled = next;
  }

  const form = el(
    "form",
    {
      class: "stack",
      novalidate: true,
      onSubmit: async (event) => {
        event.preventDefault();
        if (busy || selection.size === 0) return;
        err.textContent = "";
        const { issues } = problems();
        if (issues.length > 0) {
          err.textContent = issues.join(" ");
          toast(issues[0], "error");
          return;
        }

        setBusy(true);
        cancelBtn.hidden = false;
        for (const info of fileProgressMap.values()) {
          info.track.hidden = false;
          info.fill.style.width = "0%";
          info.pctLabel.textContent = `0% · ${formatBytes(info.size)}`;
        }

        const formData = new FormData();
        const message = messageInput.value.trim();
        if (message) formData.append("message", message);
        for (const { path, file } of selection.values()) {
          formData.append("path", path);
          formData.append("file", file, file.name);
        }

        const totalBytes = [...selection.values()].reduce((acc, e) => acc + e.file.size, 0) || 1;
        const controller = new AbortController();
        const request = uploadWithProgress(`${repoUrl}/uploads`, formData, {
          signal: controller.signal,
          onProgress: (fraction) => {
            const loadedBytes = fraction * totalBytes;
            let accumulated = 0;
            for (const [path, info] of fileProgressMap) {
              info.track.hidden = false;
              const fileStart = accumulated;
              const fileEnd = fileStart + info.size;
              accumulated = fileEnd;

              if (loadedBytes >= fileEnd) {
                info.fill.style.width = "100%";
                info.pctLabel.textContent = `100% · ${formatBytes(info.size)}`;
              } else if (loadedBytes <= fileStart) {
                info.fill.style.width = "0%";
                info.pctLabel.textContent = `0% · ${formatBytes(info.size)}`;
              } else {
                const filePct = Math.min(99, Math.round(((loadedBytes - fileStart) / info.size) * 100));
                info.fill.style.width = `${filePct}%`;
                info.pctLabel.textContent = `${filePct}% · ${formatBytes(info.size)}`;
              }
            }
          },
        });
        cancelBtn.onclick = () => controller.abort();

        try {
          const result = await request;
          if (result.committed) {
            toast(`Committed ${result.commit.shortHash} · ${result.fileCount} ${
              result.fileCount === 1 ? "file" : "files"
            }`);
          } else {
            toast("No changes — files are identical to the current version.");
          }
          selection.clear();
          messageInput.value = "";
          renderPreview();
          try {
            const summary = await api("GET", repoUrl);
            setCommitCount(summary.repo.commitCount);
          } catch {
            /* badge refresh is best-effort */
          }
        } catch (error) {
          if (error.aborted) {
            toast("Upload cancelled.");
          } else {
            err.textContent = errorMessage(error);
            toast(errorMessage(error), "error");
          }
        } finally {
          setBusy(false);
          cancelBtn.hidden = true;
          renderPreview();
        }
      },
    },
    dropzone,
    statsHost,
    previewHost,
    el(
      "div",
      { class: "field" },
      el("label", { for: "commitMessage", text: "Commit message (optional)" }),
      messageInput,
    ),
    err,
    el(
      "div",
      { class: "row sticky-actions", style: "justify-content: flex-end; gap: 12px;" },
      clearBtn,
      cancelBtn,
      submitBtn,
    ),
  );

  clear(panel);
  panel.append(
    form,
  );
  renderPreview();
}
