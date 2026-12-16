// TMGit — Repository page: header, commit badge, Upload / History tabs.
import { api } from "../api.js";
import { el, clear, tabbed, errorState, errorMessage, skeleton, svgIcon } from "../ui.js";
import { renderUploadTab } from "./upload.js";
import { renderHistoryTab } from "./history.js";
import { renderFilesTab } from "./files.js";
import { renderReleasesTab } from "./releases.js";

let count = 0;

/** Called by the tabs after a commit or a revert changes the history length. */
export function setCommitCount(next) {
  count = next;
}

export async function renderRepo(view, name, activeTab) {
  clear(view);
  view.append(el("div", { class: "page" }, skeleton(4)));

  let repo;
  try {
    const data = await api("GET", `/api/repos/${encodeURIComponent(name)}`);
    repo = data.repo;
  } catch (err) {
    clear(view);
    if (err.status === 404) {
      view.append(
        el(
          "div",
          { class: "page" },
          el(
            "div",
            { class: "page-head" },
            el("span", { class: "eyebrow", text: "Repository" }),
            el("h1", { text: "Repository not found" }),
            el("p", { class: "hint", text: `No repository named "${name}" exists here.` }),
          ),
          el("a", { class: "btn secondary", href: "#repos", text: "Back to repositories" }),
        ),
      );
      return;
    }
    view.append(
      el(
        "div",
        { class: "page" },
        errorState(errorMessage(err), () => renderRepo(view, name, activeTab)),
      ),
    );
    return;
  }

  count = repo.commitCount;

  const panel = el("div", {
    class: "stack lg",
    id: `panel-${activeTab}`,
    role: "tabpanel",
    "aria-labelledby": `tab-${activeTab}`,
    tabindex: "0",
  });

  const tabs = tabbed(
    [
      { id: "upload", label: "Upload" },
      { id: "history", label: "History" },
      { id: "files", label: "Files" },
      { id: "releases", label: "Releases" },
    ],
    activeTab,
    (id) => {
      if (id !== activeTab) location.hash = `#repo/${encodeURIComponent(name)}/${id}`;
    },
  );

  clear(view);
  view.append(
    el(
      "div",
      { class: "page stack lg" },
      el(
        "div",
        { class: "page-head" },
        el("span", { class: "eyebrow", text: "Repositories" }),
        el("h1", { class: "repo-title", text: repo.name }),
      ),
      tabs,
      panel,
    ),
  );

  if (activeTab === "history") {
    await renderHistoryTab(panel, name, { setCommitCount });
  } else if (activeTab === "files") {
    await renderFilesTab(panel, name, { setCommitCount });
  } else if (activeTab === "releases") {
    await renderReleasesTab(panel, name, { setCommitCount });
  } else {
    await renderUploadTab(panel, name, { setCommitCount });
  }
}
