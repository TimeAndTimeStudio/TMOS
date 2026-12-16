// TMGit — Files tab: GitHub-style folder browsing, short search bar, rename/delete for folders.
import { api } from "../api.js";
import {
  el,
  clear,
  fill,
  toast,
  confirmDialog,
  formatBytes,
  errorMessage,
  svgIcon,
} from "../ui.js";

function parseFolderTree(files, currentFolder) {
  const prefix = currentFolder ? `${currentFolder}/` : "";
  const foldersMap = new Map();
  const directFiles = [];

  for (const f of files) {
    if (prefix && !f.path.startsWith(prefix)) continue;
    const rel = prefix ? f.path.slice(prefix.length) : f.path;
    const slashIdx = rel.indexOf("/");
    if (slashIdx >= 0) {
      const folderName = rel.slice(0, slashIdx);
      const existing = foldersMap.get(folderName) || { count: 0, size: 0 };
      existing.count += 1;
      existing.size += f.size || 0;
      foldersMap.set(folderName, existing);
    } else {
      directFiles.push(f);
    }
  }

  const folders = Array.from(foldersMap.entries())
    .map(([name, info]) => ({
      name,
      path: prefix ? `${prefix}${name}` : name,
      count: info.count,
      size: info.size,
    }))
    .sort((a, b) => a.name.localeCompare(b.name));

  directFiles.sort((a, b) => a.path.localeCompare(b.path));
  return { folders, files: directFiles };
}

function folderRow(folder, repoName, { onOpen, onRenamed, onDeleted }) {
  const row = el("div", { class: "item" });

  function renderNormal() {
    clear(row);
    const icon = el(
      "span",
      {
        class: "item-icon folder folder-clickable",
        onClick: () => onOpen(folder.path),
      },
      svgIcon("folder", 32),
    );

    const main = el(
      "div",
      {
        class: "item-main files-item-main folder-clickable",
        onClick: () => onOpen(folder.path),
      },
      el("span", {
        class: "item-title",
        text: folder.name,
      }),
      el("span", {
        class: "item-meta mono file-size-tag",
        text: `${folder.count} ${folder.count === 1 ? "file" : "files"} · ${formatBytes(folder.size)}`,
      }),
    );

    const side = el(
      "div",
      { class: "item-side" },
      el(
        "button",
        {
          class: "btn secondary",
          type: "button",
          title: `Rename folder ${folder.name}`,
          onClick: () => renderRename(),
        },
        svgIcon("edit", 14),
        el("span", { text: "Rename" }),
      ),
      el(
        "button",
        {
          class: "btn primary",
          type: "button",
          title: `Delete folder ${folder.name}`,
          text: "Delete",
          onClick: async () => {
            const ok = await confirmDialog({
              title: `Delete folder "${folder.name}"?`,
              body: `Are you sure you want to delete folder "${folder.path}" and all ${folder.count} file(s) inside it? This will create a new commit.`,
              confirm: "Delete folder",
              danger: true,
            });
            if (!ok) return;
            try {
              const encRepo = encodeURIComponent(repoName);
              await api("DELETE", `/api/repos/${encRepo}/folder`, { path: folder.path });
              toast(`Deleted folder "${folder.name}".`);
              onDeleted();
            } catch (err) {
              toast(errorMessage(err), "error");
            }
          },
        },
      ),
    );

    row.append(icon, main, side);
  }

  function renderRename() {
    clear(row);
    const input = el("input", {
      class: "input rename-input",
      type: "text",
      value: folder.name,
    });

    const form = el(
      "form",
      {
        class: "row rename-form",
        onSubmit: async (e) => {
          e.preventDefault();
          const targetName = input.value.trim().replace(/^\/+|\/+$/g, "");
          if (!targetName || targetName === folder.name) {
            renderNormal();
            return;
          }
          const parent = folder.path.includes("/") ? folder.path.slice(0, folder.path.lastIndexOf("/")) : "";
          const targetPath = parent ? `${parent}/${targetName}` : targetName;
          try {
            const encRepo = encodeURIComponent(repoName);
            await api("POST", `/api/repos/${encRepo}/rename-folder`, {
              from: folder.path,
              to: targetPath,
            });
            toast(`Renamed folder to "${targetName}".`);
            onRenamed();
          } catch (err) {
            toast(errorMessage(err), "error");
          }
        },
      },
      input,
      el("button", { class: "btn primary", type: "submit", text: "Save" }),
      el("button", {
        class: "btn secondary",
        type: "button",
        text: "Cancel",
        onClick: () => renderNormal(),
      }),
    );

    row.append(form);
    input.focus();
  }

  renderNormal();
  return row;
}

function fileRow(file, repoName, { onDeleted, onRenamed, showFullPath }) {
  const row = el("div", { class: "item" });
  const displayName = showFullPath ? file.path : file.path.split("/").pop();

  function renderNormal() {
    clear(row);
    const encRepo = encodeURIComponent(repoName);
    const encPath = encodeURIComponent(file.path);
    const downloadUrl = `/api/repos/${encRepo}/file?path=${encPath}`;

    const icon = el(
      "span",
      {
        class: "item-icon file",
      },
      svgIcon("file", 32),
    );

    const main = el(
      "div",
      {
        class: "item-main files-item-main",
      },
      el("span", {
        class: "item-title",
        text: displayName,
        title: file.path,
      }),
      el(
        "span",
        { class: "item-meta mono file-size-tag" },
        showFullPath ? el("span", { text: file.path }) : null,
        showFullPath ? el("span", { text: "·" }) : null,
        el("span", { text: formatBytes(file.size) }),
      ),
    );

    const side = el(
      "div",
      { class: "item-side" },
      el(
        "a",
        {
          class: "btn secondary",
          href: downloadUrl,
          download: file.path.split("/").pop(),
          title: "Download file",
        },
        svgIcon("download", 14),
        el("span", { text: "Download" }),
      ),
      el(
        "button",
        {
          class: "btn secondary",
          type: "button",
          title: "Rename file",
          onClick: () => renderRename(),
        },
        svgIcon("edit", 14),
        el("span", { text: "Rename" }),
      ),
      el(
        "button",
        {
          class: "btn primary",
          type: "button",
          title: "Delete file",
          text: "Delete",
          onClick: async () => {
            const ok = await confirmDialog({
              title: "Delete file?",
              body: `Are you sure you want to delete "${file.path}"? This will create a new commit.`,
              confirm: "Delete",
              danger: true,
            });
            if (!ok) return;
            try {
              await api("DELETE", `/api/repos/${encRepo}/file`, { path: file.path });
              toast(`Deleted ${file.path}`);
              onDeleted();
            } catch (err) {
              toast(errorMessage(err), "error");
            }
          },
        },
      ),
    );

    row.append(icon, main, side);
  }

  function renderRename() {
    clear(row);
    const input = el("input", {
      class: "input rename-input",
      type: "text",
      value: file.path,
    });

    const form = el(
      "form",
      {
        class: "row rename-form",
        onSubmit: async (e) => {
          e.preventDefault();
          const target = input.value.trim();
          if (!target || target === file.path) {
            renderNormal();
            return;
          }
          try {
            const encRepo = encodeURIComponent(repoName);
            await api("POST", `/api/repos/${encRepo}/rename`, {
              from: file.path,
              to: target,
            });
            toast(`Renamed to ${target}`);
            onRenamed();
          } catch (err) {
            toast(errorMessage(err), "error");
          }
        },
      },
      input,
      el("button", { class: "btn primary", type: "submit", text: "Save" }),
      el("button", {
        class: "btn secondary",
        type: "button",
        text: "Cancel",
        onClick: () => renderNormal(),
      }),
    );

    row.append(form);
    input.focus();
  }

  renderNormal();
  return row;
}

export async function renderFilesTab(panel, name, { setCommitCount }) {
  const base = `/api/repos/${encodeURIComponent(name)}`;
  const listHost = el("div", { class: "stack" });
  const summaryHost = el("div", { class: "item-meta mono files-summary-host" });

  let allFiles = [];
  let currentFolder = "";
  let filterQuery = "";

  const filterInput = el("input", {
    class: "input files-search-input",
    type: "text",
    placeholder: "Filter files in list (Ctrl+F)",
    onInput: (e) => {
      filterQuery = e.target.value.toLowerCase().trim();
      renderContent();
    },
  });

  const onGlobalKey = (e) => {
    if ((e.ctrlKey || e.metaKey) && (e.key === "f" || e.key === "F")) {
      e.preventDefault();
      filterInput.focus();
      filterInput.select();
    }
  };
  window.addEventListener("keydown", onGlobalKey);

  async function loadFiles() {
    const data = await api("GET", `${base}/files`);
    allFiles = data.files || [];
    return allFiles;
  }

  async function updateRepoCount() {
    try {
      const data = await api("GET", base);
      if (data && data.repo) setCommitCount(data.repo.commitCount);
    } catch {
      // ignore
    }
  }

  async function reload() {
    await loadFiles();
    await updateRepoCount();
    renderContent();
  }

  function renderContent() {
    clear(listHost);

    // If searching across all folders
    if (filterQuery) {
      const matches = allFiles.filter((f) => f.path.toLowerCase().includes(filterQuery));
      summaryHost.textContent = `Found ${matches.length} matching file(s) across all folders`;
      if (matches.length === 0) {
        listHost.append(
          el("div", { class: "notice", text: `No files matching "${filterQuery}".` }),
        );
        return;
      }
      const rows = el("div", { class: "rows" });
      matches.forEach((f) =>
        rows.append(
          fileRow(f, name, {
            showFullPath: true,
            onDeleted: reload,
            onRenamed: reload,
          }),
        ),
      );
      listHost.append(rows);
      return;
    }

    // GitHub-style folder view
    const { folders, files } = parseFolderTree(allFiles, currentFolder);
    const totalBytes = files.reduce((acc, f) => acc + (f.size || 0), 0);
    const parts = [];
    if (folders.length > 0) {
      parts.push(`${folders.length} ${folders.length === 1 ? "folder" : "folders"}`);
    }
    if (files.length > 0) {
      parts.push(`${files.length} ${files.length === 1 ? "file" : "files"}`);
    }
    summaryHost.textContent = parts.length > 0 ? `${parts.join(", ")} · ${formatBytes(totalBytes)}` : "";

    const rows = el("div", { class: "rows" });

    // If inside a subfolder, show a big back icon row at the top (no ".." text)
    if (currentFolder) {
      const parent = currentFolder.includes("/") ? currentFolder.slice(0, currentFolder.lastIndexOf("/")) : "";
      const backRow = el(
        "div",
        {
          class: "item back-row",
          title: "Back to parent folder",
          onClick: () => {
            currentFolder = parent;
            renderContent();
          },
        },
        el(
          "div",
          { class: "back-icon-wrap" },
          svgIcon("arrow-left", 30),
        ),
      );
      rows.append(backRow);
    }

    if (folders.length === 0 && files.length === 0) {
      if (!currentFolder) {
        listHost.append(
          el(
            "div",
            { class: "empty" },
            el("h2", { text: "No files yet" }),
            el("p", { class: "hint", text: "Upload files using the Upload tab." }),
            el(
              "a",
              {
                class: "btn secondary",
                href: `#repo/${encodeURIComponent(name)}/upload`,
                style: "display: inline-block; margin-top: 12px;",
                text: "Go to Upload",
              },
            ),
          ),
        );
        return;
      }
    }

    // Render folders first (GitHub style), with only Rename and Delete
    folders.forEach((folder) =>
      rows.append(
        folderRow(folder, name, {
          onOpen: (path) => {
            currentFolder = path;
            renderContent();
          },
          onRenamed: reload,
          onDeleted: reload,
        }),
      ),
    );

    // Render files second
    files.forEach((f) =>
      rows.append(
        fileRow(f, name, {
          showFullPath: false,
          onDeleted: reload,
          onRenamed: reload,
        }),
      ),
    );

    listHost.append(rows);
  }

  async function renderList() {
    await fill(listHost, loadFiles, {
      skeleton: 3,
      render: () => {
        renderContent();
        return document.createDocumentFragment();
      },
    });
  }

  clear(panel);
  panel.append(
    el(
      "div",
      {
        class: "section-header-row files-header-bar",
      },
      el("h2", {
        class: "section-label files-header-title",
        text: "Files",
      }),
      filterInput,
    ),
    summaryHost,
    listHost,
  );

  await renderList();
}
