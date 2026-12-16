// TMGit — Repositories page: create form + list.
import { api } from "../api.js";
import {
  el,
  clear,
  fill,
  toast,
  errorMessage,
  formatDate,
  commitWord,
} from "../ui.js";

const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/;

function metaLine(repo) {
  const parts = [el("span", { class: "badge muted", text: commitWord(repo.commitCount) })];
  if (repo.lastCommit) {
    parts.push(
      el("span", {
        class: "meta-subject",
        text: repo.lastCommit.subject,
        title: repo.lastCommit.subject,
      }),
    );
    parts.push(el("span", { class: "meta-date", text: formatDate(repo.lastCommit.date) }));
  } else {
    parts.push(el("span", { class: "meta-subject", text: "No commits yet" }));
  }
  return el("span", { class: "item-meta" }, parts);
}

function repoRow(repo) {
  return el(
    "a",
    { class: "item", href: `#repo/${encodeURIComponent(repo.name)}/upload` },
    el(
      "div",
      { class: "item-main" },
      el("span", { class: "item-title", text: repo.name }),
      metaLine(repo),
    ),
  );
}

export async function renderRepos(view) {
  const listHost = el("div", { class: "stack" });
  const err = el("p", { class: "err", role: "alert" });
  const input = el("input", {
    class: "input",
    type: "text",
    name: "name",
    autocomplete: "off",
    spellcheck: "false",
    placeholder: "my-project",
    "aria-label": "Repository name",
  });

  const loadList = () =>
    fill(listHost, () => api("GET", "/api/repos"), {
      skeleton: 4,
      render: (data) => {
        const repos = (data && data.repos) || [];
        if (repos.length === 0) return null;
        return el(
          "div",
          { class: "rows" },
          repos.map((repo) => repoRow(repo)),
        );
      },
      empty: () =>
        el(
          "div",
          { class: "empty" },
          el("h2", { text: "No repositories yet" }),
          el("p", { class: "hint", text: "Create your first one above." }),
        ),
    });

  const form = el(
    "form",
    {
      class: "stack",
      novalidate: true,
      onSubmit: async (event) => {
        event.preventDefault();
        err.textContent = "";
        const name = input.value.trim();
        let invalidMsg = "";

        if (!name) {
          invalidMsg = "Please enter a repository name.";
        } else if (name.length > 64) {
          invalidMsg = "Repository name cannot exceed 64 characters.";
        } else if (!/^[A-Za-z0-9]/.test(name)) {
          invalidMsg = `"${name[0]}" cannot be used as the first character. Must start with a letter or digit.`;
        } else if (name.endsWith(".")) {
          invalidMsg = "Repository name cannot end with a dot ('.').";
        } else if (name.toLowerCase().endsWith(".git")) {
          invalidMsg = "Repository name cannot end with '.git'.";
        } else {
          const invalidChars = [...name].filter((ch) => !/[A-Za-z0-9._-]/.test(ch));
          if (invalidChars.length > 0) {
            const unique = [...new Set(invalidChars)].map((c) => (c === " " ? "space" : `"${c}"`)).join(", ");
            invalidMsg = `Character ${unique} cannot be used. Only letters, digits, '.', '_' and '-' are allowed.`;
          }
        }

        if (invalidMsg) {
          err.textContent = invalidMsg;
          toast(invalidMsg, "error");
          input.setAttribute("aria-invalid", "true");
          input.focus();
          return;
        }

        input.removeAttribute("aria-invalid");
        try {
          await api("POST", "/api/repos", { name });
          toast("Repository created.");
          input.value = "";
          await loadList();
        } catch (error) {
          err.textContent = errorMessage(error);
          toast(errorMessage(error), "error");
        }
      },
    },
    el(
      "div",
      { class: "field" },
      el("label", { for: "repoName", text: "Name" }),
      el(
        "div",
        { class: "input-row" },
        input,
        el("button", { class: "btn primary", type: "submit", text: "Create" }),
      ),
    ),
    err,
  );

  clear(view);
  view.append(
    el(
      "div",
      { class: "page" },
      el(
        "div",
        { class: "page-head" },
        el("span", { class: "eyebrow", text: "Repositories" }),
        el("h1", { text: "Repositories" }),
        el("p", { class: "hint", text: "Create and manage local Git repositories." }),
      ),
      el(
        "div",
        { class: "stack lg" },
        el(
          "section",
          { class: "stack", "aria-labelledby": "createLabel" },
          el("h2", { class: "section-label", id: "createLabel", text: "Create repository" }),
          form,
        ),
        el(
          "section",
          { class: "stack", "aria-labelledby": "listLabel" },
          el("h2", { class: "section-label", id: "listLabel", text: "Available repositories" }),
          listHost,
        ),
      ),
    ),
  );

  await loadList();
}
