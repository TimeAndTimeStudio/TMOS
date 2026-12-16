// TMGit — History tab: commit list, badges, Load more, restore flow.
import { api } from "../api.js";
import {
  el,
  clear,
  fill,
  toast,
  errorMessage,
  formatDate,
  confirmDialog,
  svgIcon,
  commitWord,
  createUrlBox,
} from "../ui.js";

const PAGE = 50;

function commitRow(commit, head, onRestore) {
  const badges = [];
  if (commit.hash === head) badges.push(el("span", { class: "badge accent", text: "Current" }));
  if (commit.revertedTo) badges.push(el("span", { class: "badge muted", text: "Revert" }));
  if (commit.isRoot) badges.push(el("span", { class: "badge muted", text: "Initial" }));

  const side = el("div", { class: "item-side" }, badges);
  if (commit.hash !== head) {
    side.append(
      el("button", {
        class: "btn secondary",
        type: "button",
        text: "Restore this version",
        onClick: () => onRestore(commit),
      }),
    );
  }

  return el(
    "div",
    { class: "item" },
    el(
      "div",
      { class: "item-main" },
      el("span", { class: "item-title", text: commit.subject }),
      el(
        "span",
        { class: "item-meta mono" },
        el("span", { class: "mono-hash", text: commit.shortHash }),
        el("span", { text: "·" }),
        el("span", { text: commit.author }),
        el("span", { text: "·" }),
        el("span", { text: formatDate(commit.date) }),
      ),
    ),
    side,
  );
}

export async function renderHistoryTab(panel, name, { setCommitCount }) {
  const base = `/api/repos/${encodeURIComponent(name)}`;
  const listHost = el("div", { class: "stack" });
  const countBadge = el("span", { class: "repo-commit-badge", hidden: true });

  function updateCountBadge(n) {
    clear(countBadge);
    countBadge.hidden = false;
    countBadge.append(svgIcon("commit", 13), el("span", { text: commitWord(n) }));
  }

  let loaded = 0;
  let total = 0;
  let head = null;

  const moreHost = el("div", { class: "row" });

  async function loadPage(append) {
    const skip = append ? loaded : 0;
    const data = await api("GET", `${base}/commits?limit=${PAGE}&skip=${skip}`);
    head = data.head;
    total = data.total;
    loaded = append ? loaded + data.commits.length : data.commits.length;
    return data.commits;
  }

  async function restore(commit) {
    const ok = await confirmDialog({
      title: "Restore this version?",
      body: `Files in ${name} will be restored to ${commit.shortHash} (“${commit.subject}”). A new commit will be added on top; existing history is kept.`,
      confirm: "Restore",
    });
    if (!ok) return;
    try {
      const result = await api("POST", `${base}/revert`, { commit: commit.hash });
      toast(`Restored to ${result.commit.shortHash}.`);
      loaded = 0;
      await renderList();
      setCommitCount(total + 1);
    } catch (error) {
      toast(errorMessage(error), "error");
    }
  }

  async function renderList() {
    await fill(listHost, () => loadPage(false), {
      skeleton: 5,
      render: (commits) => {
        updateCountBadge(total);
        if (!commits || commits.length === 0) return null;
        return el(
          "div",
          { class: "rows" },
          commits.map((c) => commitRow(c, head, restore)),
        );
      },
      empty: () => {
        updateCountBadge(0);
        return el(
          "div",
          { class: "empty" },
          el("h2", { text: "No commits yet" }),
          el("p", { class: "hint", text: "Upload some files to create the first commit." }),
        );
      },
    });
    renderMore();
  }

  function renderMore() {
    clear(moreHost);
    if (loaded < total) {
      moreHost.append(
        el("button", {
          class: "btn secondary",
          type: "button",
          text: "Load more",
          onClick: async (event) => {
            const button = event.currentTarget;
            button.disabled = true;
            try {
              const commits = await loadPage(true);
              const rows = listHost.querySelector(".rows");
              if (rows) {
                commits.forEach((c) => rows.append(commitRow(c, head, restore)));
              }
              renderMore();
            } catch (error) {
              toast(errorMessage(error), "error");
              button.disabled = false;
            }
          },
        }),
      );
    }
  }

  const gitUrl = `${location.origin}/repos/${encodeURIComponent(name)}.git`;
  const urlBox = createUrlBox(gitUrl);

  clear(panel);
  panel.append(
    el(
      "div",
      { class: "section-header-row" },
      el(
        "div",
        { class: "section-title-group" },
        el("h2", { class: "section-label", text: "Commit history" }),
        countBadge,
      ),
      urlBox,
    ),
    listHost,
    moreHost,
  );
  await renderList();
}
