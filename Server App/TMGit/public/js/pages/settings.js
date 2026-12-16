// TMGit — Settings page: storage location & repository deletion.
import { api } from "../api.js";
import {
  el,
  clear,
  fill,
  toast,
  confirmDialog,
  errorMessage,
  commitWord,
} from "../ui.js";

export async function renderSettings(view) {
  const pathInput = el("input", {
    class: "input mono",
    type: "text",
    name: "dataDir",
    autocomplete: "off",
    spellcheck: "false",
    placeholder: "/path/to/tmgit-data",
    "aria-label": "Storage directory",
  });
  const reposRootHint = el("p", { class: "hint mono" });
  const storageErr = el("p", { class: "err", role: "alert" });
  const saveBtn = el("button", { class: "btn primary", type: "submit", text: "Save" });

  const listHost = el("div", { class: "stack" });

  async function loadSettings() {
    const data = await api("GET", "/api/settings");
    pathInput.value = data.dataDir || "";
    reposRootHint.textContent = `Repositories folder: ${data.reposRoot || ""}`;
  }

  function loadRepos() {
    return fill(listHost, () => api("GET", "/api/repos"), {
      skeleton: 3,
      render: (data) => {
        const repos = (data && data.repos) || [];
        if (repos.length === 0) return null;
        return el(
          "div",
          { class: "rows" },
          repos.map((repo) => {
            const delBtn = el("button", {
              class: "btn danger sm",
              type: "button",
              text: "Delete",
              onClick: async () => {
                const ok = await confirmDialog({
                  title: `Delete "${repo.name}"?`,
                  body: "This permanently deletes the repository, all commit history, and all release assets. This cannot be undone.",
                  confirmLabel: "Delete",
                  danger: true,
                });
                if (!ok) return;
                delBtn.disabled = true;
                try {
                  await api("DELETE", `/api/repos/${encodeURIComponent(repo.name)}`);
                  toast(`Deleted "${repo.name}".`);
                  loadRepos();
                } catch (err) {
                  delBtn.disabled = false;
                  toast(errorMessage(err), "error");
                }
              },
            });
            return el(
              "div",
              { class: "item" },
              el(
                "div",
                { class: "item-main" },
                el("span", { class: "item-title", text: repo.name }),
                el("span", { class: "item-meta" }, el("span", { class: "badge muted", text: commitWord(repo.commitCount) })),
              ),
              el("div", { class: "item-actions" }, delBtn),
            );
          }),
        );
      },
      empty: () =>
        el(
          "div",
          { class: "empty" },
          el("p", { text: "No repositories in this storage location." }),
        ),
    });
  }

  const storageForm = el(
    "form",
    {
      class: "stack sm",
      onSubmit: async (ev) => {
        ev.preventDefault();
        storageErr.textContent = "";
        const nextDir = pathInput.value.trim();
        if (!nextDir) {
          storageErr.textContent = "Please enter a directory path.";
          pathInput.focus();
          return;
        }
        saveBtn.disabled = true;
        try {
          const updated = await api("PUT", "/api/settings", { dataDir: nextDir });
          pathInput.value = updated.dataDir || nextDir;
          reposRootHint.textContent = `Repositories folder: ${updated.reposRoot || ""}`;
          toast("Storage location updated.");
          loadRepos();
        } catch (err) {
          storageErr.textContent = errorMessage(err);
        } finally {
          saveBtn.disabled = false;
        }
      },
    },
    el("div", { class: "row gap" }, pathInput, saveBtn),
    reposRootHint,
    storageErr,
  );

  clear(view);
  view.append(
    el(
      "div",
      { class: "page" },
      el(
        "div",
        { class: "page-head" },
        el("a", { class: "back", href: "#repos", text: "Repositories" }),
        el("h1", { text: "Settings" }),
        el("p", { class: "hint", text: "Manage where TMGit stores repositories and delete repositories you no longer need." }),
      ),
      el(
        "section",
        { class: "card stack" },
        el("h2", { text: "Storage location" }),
        el("p", { class: "hint", text: "Choose the directory where TMGit stores repositories and temporary upload files. Supports absolute paths or ~/..." }),
        storageForm,
      ),
      el(
        "section",
        { class: "card stack" },
        el("h2", { text: "Delete repositories" }),
        el("p", { class: "hint", text: "Permanently remove a repository and all of its commits and releases." }),
        listHost,
      ),
    ),
  );

  await loadSettings();
  await loadRepos();
}
