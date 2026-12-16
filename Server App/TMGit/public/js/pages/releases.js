// TMGit — Releases tab: GitHub-style releases list, tag creation, asset downloads & restore flow.
import { api } from "../api.js";
import {
  el,
  clear,
  fill,
  toast,
  errorMessage,
  formatDate,
  formatBytes,
  confirmDialog,
  svgIcon,
} from "../ui.js";

function releaseWord(count) {
  return `${count} ${count === 1 ? "release" : "releases"}`;
}

export async function renderReleasesTab(panel, repoName, { setCommitCount }) {
  const base = `/api/repos/${encodeURIComponent(repoName)}`;
  const listHost = el("div", { class: "stack lg" });
  const countBadge = el("span", { class: "repo-commit-badge", hidden: true });
  const formHost = el("div", { class: "stack", hidden: true });

  let editingRelease = null;
  let allCommits = [];

  function updateCountBadge(n) {
    clear(countBadge);
    countBadge.hidden = false;
    countBadge.append(svgIcon("tag", 13), el("span", { text: releaseWord(n) }));
  }

  async function loadCommits() {
    try {
      const data = await api("GET", `${base}/commits?limit=30`);
      allCommits = data.commits || [];
    } catch {
      allCommits = [];
    }
  }

  async function loadReleases() {
    const data = await api("GET", `${base}/releases`);
    return data.releases || [];
  }

  function createCommitDropdown(selectedHash, disabled) {
    let currentHash = selectedHash || (allCommits[0] ? allCommits[0].hash : "");

    const wrap = el("div", { class: "custom-select-wrap" });
    const trigger = el("button", {
      type: "button",
      class: "input custom-select-trigger",
      disabled: Boolean(disabled),
      "aria-haspopup": "listbox",
      "aria-expanded": "false",
    });

    const triggerContent = el("div", { class: "custom-select-val" });
    const chevron = el("span", { class: "custom-select-chevron" }, svgIcon("chevron-down", 13));
    trigger.append(triggerContent, chevron);

    const menu = el("div", { class: "custom-select-menu", role: "listbox", hidden: true });

    function updateTrigger() {
      clear(triggerContent);
      const found = allCommits.find((c) => c.hash === currentHash) || allCommits[0];
      if (found) {
        currentHash = found.hash;
        triggerContent.append(
          el("span", { class: "mono-hash", text: found.shortHash }),
          el("span", { class: "truncate-text", text: found.subject }),
        );
      } else if (currentHash) {
        triggerContent.append(
          el("span", { class: "mono-hash", text: currentHash.slice(0, 7) }),
          el("span", { class: "truncate-text", text: "Selected commit" }),
        );
      } else {
        triggerContent.append(
          el("span", { class: "truncate-text muted", text: "No commits available" }),
        );
      }
    }

    function renderOptions(filter = "") {
      clear(menu);
      const query = filter.toLowerCase().trim();

      if (allCommits.length > 5) {
        const searchInput = el("input", {
          type: "text",
          class: "input custom-select-search",
          placeholder: "Filter commits...",
          value: filter,
          onClick: (e) => e.stopPropagation(),
          onInput: (e) => renderOptions(e.target.value),
        });
        menu.append(searchInput);
        if (filter) {
          setTimeout(() => searchInput.focus(), 0);
        }
      }

      const filtered = query
        ? allCommits.filter(
            (c) =>
              c.shortHash.toLowerCase().includes(query) ||
              c.subject.toLowerCase().includes(query) ||
              (c.author && c.author.toLowerCase().includes(query)),
          )
        : allCommits;

      for (const c of filtered) {
        const isSelected = currentHash === c.hash;
        const opt = el(
          "div",
          {
            class: `custom-select-option ${isSelected ? "selected" : ""}`,
            role: "option",
            "aria-selected": String(isSelected),
            onClick: (e) => {
              e.stopPropagation();
              currentHash = c.hash;
              updateTrigger();
              close();
            },
          },
          el("span", { class: "mono-hash", text: c.shortHash }),
          el(
            "div",
            { class: "option-info" },
            el("span", { class: "option-subject", text: c.subject }),
            el("span", { class: "option-meta mono muted", text: formatDate(c.date) }),
          ),
          isSelected ? el("span", { class: "option-check" }, svgIcon("check", 13)) : null,
        );
        menu.append(opt);
      }

      if (filtered.length === 0) {
        menu.append(el("div", { class: "custom-select-empty muted", text: "No matching commits" }));
      }
    }

    function open() {
      if (disabled) return;
      menu.hidden = false;
      trigger.setAttribute("aria-expanded", "true");
      trigger.classList.add("open");
      renderOptions();
      document.addEventListener("click", onDocClick);
      document.addEventListener("keydown", onKeyDown);
    }

    function close() {
      menu.hidden = true;
      trigger.setAttribute("aria-expanded", "false");
      trigger.classList.remove("open");
      document.removeEventListener("click", onDocClick);
      document.removeEventListener("keydown", onKeyDown);
    }

    function onDocClick(e) {
      if (!wrap.contains(e.target)) close();
    }

    function onKeyDown(e) {
      if (e.key === "Escape") close();
    }

    trigger.addEventListener("click", (e) => {
      e.preventDefault();
      e.stopPropagation();
      if (menu.hidden) open();
      else close();
    });

    updateTrigger();
    wrap.append(trigger, menu);

    return {
      node: wrap,
      getValue: () => currentHash,
    };
  }

  function showForm(releaseToEdit = null) {
    editingRelease = releaseToEdit;
    clear(formHost);
    formHost.hidden = false;

    const isEdit = Boolean(editingRelease);
    const formTitle = el("h2", {
      class: "section-label",
      text: isEdit ? `Edit release ${editingRelease.tag}` : "New release",
    });

    const tagInput = el("input", {
      class: "input",
      type: "text",
      placeholder: "e.g. v1.0.0",
      value: isEdit ? editingRelease.tag : "",
      disabled: isEdit,
    });

    const commitDropdown = createCommitDropdown(isEdit ? editingRelease.commit : "", isEdit);

    const titleInput = el("input", {
      class: "input",
      type: "text",
      placeholder: "Release title",
      value: isEdit ? editingRelease.title : "",
    });

    const notesInput = el("textarea", {
      class: "input",
      placeholder: "Describe this release...",
      rows: 5,
    });
    if (isEdit && editingRelease.notes) {
      notesInput.value = editingRelease.notes;
    }

    const prereleaseCheckbox = el("input", {
      type: "checkbox",
      id: "chk-prerelease",
      checked: isEdit ? editingRelease.prerelease : false,
    });
    const prereleaseLabel = el(
      "label",
      { for: "chk-prerelease", class: "checkbox-label" },
      prereleaseCheckbox,
      el("span", { text: "Set as a pre-release (identify as non-production ready)" }),
    );

    const errBox = el("p", { class: "err", text: "" });

    const submitBtn = el("button", {
      class: "btn primary",
      type: "submit",
      text: isEdit ? "Save changes" : "Publish release",
    });

    const cancelBtn = el("button", {
      class: "btn secondary",
      type: "button",
      text: "Cancel",
      onClick: () => {
        formHost.hidden = true;
        clear(formHost);
        editingRelease = null;
      },
    });

    const form = el(
      "form",
      {
        class: "release-form stack",
        onSubmit: async (e) => {
          e.preventDefault();
          errBox.textContent = "";
          submitBtn.disabled = true;
          try {
            if (isEdit) {
              await api("POST", `${base}/releases/${encodeURIComponent(editingRelease.tag)}`, {
                title: titleInput.value.trim(),
                notes: notesInput.value,
                prerelease: prereleaseCheckbox.checked,
              });
              toast(`Release ${editingRelease.tag} updated.`);
            } else {
              const tag = tagInput.value.trim();
              if (!tag) {
                errBox.textContent = "Tag version is required.";
                submitBtn.disabled = false;
                tagInput.focus();
                return;
              }
              await api("POST", `${base}/releases`, {
                tag,
                targetCommit: commitDropdown.getValue() || undefined,
                title: titleInput.value.trim() || tag,
                notes: notesInput.value,
                prerelease: prereleaseCheckbox.checked,
              });
              toast(`Release ${tag} published.`);
            }
            formHost.hidden = true;
            clear(formHost);
            editingRelease = null;
            await renderList();
          } catch (err) {
            errBox.textContent = errorMessage(err);
            submitBtn.disabled = false;
          }
        },
      },
      formTitle,
      el(
        "div",
        { class: "row" },
        el("div", { class: "field" }, el("label", { text: "Tag version *" }), tagInput),
        !isEdit
          ? el("div", { class: "field" }, el("label", { text: "Target commit" }), commitDropdown.node)
          : null,
      ),
      el("div", { class: "field" }, el("label", { text: "Release title" }), titleInput),
      el("div", { class: "field" }, el("label", { text: "Release notes" }), notesInput),
      prereleaseLabel,
      errBox,
      el("div", { class: "row" }, submitBtn, cancelBtn),
    );

    formHost.append(form);
    formHost.scrollIntoView({ behavior: "smooth" });
  }

  async function restoreToRelease(rel) {
    const ok = await confirmDialog({
      title: "Restore to this release?",
      body: `Files in ${repoName} will be restored to ${rel.shortCommit} (release ${rel.tag}). A new commit will be added on top; existing history is kept.`,
      confirm: "Restore",
    });
    if (!ok) return;

    try {
      const result = await api("POST", `${base}/revert`, { commit: rel.commit });
      toast(`Restored to ${rel.tag} (${result.commit.shortHash}).`);
      setCommitCount(prev => (prev || 0) + 1);
    } catch (err) {
      toast(errorMessage(err), "error");
    }
  }

  async function deleteRel(rel) {
    const ok = await confirmDialog({
      title: "Delete release?",
      body: `Release ${rel.tag} will be deleted, including its Git tag and any attached assets. Existing repository history is kept.`,
      confirm: "Delete",
      danger: true,
    });
    if (!ok) return;

    try {
      await api("DELETE", `${base}/releases/${encodeURIComponent(rel.tag)}`);
      toast(`Release ${rel.tag} deleted.`);
      await renderList();
    } catch (err) {
      toast(errorMessage(err), "error");
    }
  }

  async function deleteAssetItem(rel, asset) {
    const ok = await confirmDialog({
      title: "Delete asset?",
      body: `Remove ${asset.name} from release ${rel.tag}?`,
      confirm: "Delete",
      danger: true,
    });
    if (!ok) return;

    try {
      await api(
        "DELETE",
        `${base}/releases/${encodeURIComponent(rel.tag)}/assets/${encodeURIComponent(asset.name)}`,
      );
      toast(`Asset ${asset.name} deleted.`);
      await renderList();
    } catch (err) {
      toast(errorMessage(err), "error");
    }
  }

  function releaseCard(rel) {
    const badges = [];
    if (rel.isLatest) badges.push(el("span", { class: "badge accent", text: "Latest" }));
    if (rel.prerelease) badges.push(el("span", { class: "badge muted", text: "Pre-release" }));

    const cardHead = el(
      "div",
      { class: "release-card-head" },
      el(
        "div",
        { class: "release-card-title-group" },
        el("h2", { class: "release-card-title", text: rel.title || rel.tag }),
        el("div", { class: "release-badges" }, badges),
      ),
      el(
        "div",
        { class: "release-card-actions" },
        el("button", {
          class: "btn secondary",
          type: "button",
          text: "Restore",
          title: "Restore repository to this release's version",
          onClick: () => restoreToRelease(rel),
        }),
        el("button", {
          class: "btn secondary",
          type: "button",
          text: "Edit",
          onClick: () => showForm(rel),
        }),
        el("button", {
          class: "btn danger",
          type: "button",
          text: "Delete",
          onClick: () => deleteRel(rel),
        }),
      ),
    );

    const metaRow = el(
      "div",
      { class: "release-meta-row mono" },
      el("span", { class: "release-tag-badge" }, svgIcon("tag", 12), el("span", { text: rel.tag })),
      el("span", { text: "·" }),
      el("span", { class: "mono-hash" }, svgIcon("commit", 12), el("span", { text: rel.shortCommit })),
      el("span", { text: "·" }),
      el("span", { class: "muted", text: formatDate(rel.createdAt) }),
    );

    const notesBox = el("div", {
      class: "release-notes",
      text: rel.notes || "No release notes provided.",
    });

    // Assets section
    const assetRows = el("div", { class: "release-assets-list" });

    // User attached files
    if (Array.isArray(rel.assets) && rel.assets.length > 0) {
      for (const a of rel.assets) {
        const dlUrl = `${base}/releases/${encodeURIComponent(rel.tag)}/assets/${encodeURIComponent(a.name)}`;
        assetRows.append(
          el(
            "div",
            { class: "release-asset-row" },
            el(
              "a",
              { class: "release-asset-link", href: dlUrl, download: a.name },
              svgIcon("file", 14),
              el("span", { class: "asset-name", text: a.name }),
            ),
            el("span", { class: "asset-size mono", text: formatBytes(a.size) }),
            el(
              "button",
              {
                class: "btn ghost",
                type: "button",
                title: "Delete asset",
                "aria-label": "Delete asset",
                onClick: () => deleteAssetItem(rel, a),
              },
              svgIcon("trash", 13),
            ),
          ),
        );
      }
    }

    // Source code archives (zip and tar.gz)
    const zipUrl = `${base}/releases/${encodeURIComponent(rel.tag)}/archive?format=zip`;
    const tarUrl = `${base}/releases/${encodeURIComponent(rel.tag)}/archive?format=tar.gz`;

    assetRows.append(
      el(
        "div",
        { class: "release-asset-row" },
        el(
          "a",
          { class: "release-asset-link", href: zipUrl },
          svgIcon("archive", 14),
          el("span", { class: "asset-name", text: `Source code (zip)` }),
        ),
        el("span", { class: "asset-size mono muted", text: "zip" }),
      ),
      el(
        "div",
        { class: "release-asset-row" },
        el(
          "a",
          { class: "release-asset-link", href: tarUrl },
          svgIcon("archive", 14),
          el("span", { class: "asset-name", text: `Source code (tar.gz)` }),
        ),
        el("span", { class: "asset-size mono muted", text: "tar.gz" }),
      ),
    );

    // File attach trigger
    const fileInput = el("input", {
      type: "file",
      class: "sr-only",
      hidden: true,
      tabindex: "-1",
      onChange: async () => {
        const file = fileInput.files && fileInput.files[0];
        if (!file) return;
        const fd = new FormData();
        fd.append("file", file, file.name);
        try {
          toast(`Uploading ${file.name}...`);
          await api("POST", `${base}/releases/${encodeURIComponent(rel.tag)}/assets`, fd);
          toast(`Uploaded ${file.name}.`);
          await renderList();
        } catch (err) {
          toast(errorMessage(err), "error");
        }
      },
    });

    const attachBtn = el(
      "button",
      {
        class: "btn secondary attach-asset-btn",
        type: "button",
        onClick: () => fileInput.click(),
      },
      svgIcon("upload", 13),
      el("span", { text: "Attach asset file" }),
    );

    const totalAssets = (rel.assets ? rel.assets.length : 0) + 2;
    const assetsBox = el(
      "div",
      { class: "release-assets-box" },
      el(
        "div",
        { class: "release-assets-header" },
        el("span", { class: "section-label", text: `Assets (${totalAssets})` }),
        attachBtn,
        fileInput,
      ),
      assetRows,
    );

    return el(
      "div",
      { class: "release-card" },
      cardHead,
      metaRow,
      notesBox,
      assetsBox,
    );
  }

  async function renderList() {
    await fill(listHost, loadReleases, {
      skeleton: 3,
      render: (releases) => {
        updateCountBadge(releases.length);
        if (!releases || releases.length === 0) return null;
        return el(
          "div",
          { class: "stack lg" },
          releases.map((r) => releaseCard(r)),
        );
      },
      empty: () => {
        updateCountBadge(0);
        return el(
          "div",
          { class: "empty stack" },
          el("h2", { text: "No releases yet" }),
          el("p", { class: "hint", text: "Create releases to package software versions and source code archives." }),
        );
      },
    });
  }

  const newReleaseBtn = el(
    "button",
    {
      class: "btn primary",
      type: "button",
      onClick: () => showForm(),
    },
    svgIcon("plus", 13),
    el("span", { text: "New release" }),
  );

  clear(panel);
  panel.append(
    el(
      "div",
      { class: "section-header-row" },
      el(
        "div",
        { class: "section-title-group" },
        el("h2", { class: "section-label", text: "Releases" }),
        countBadge,
      ),
      newReleaseBtn,
    ),
    formHost,
    listHost,
  );

  await loadCommits();
  await renderList();
}
