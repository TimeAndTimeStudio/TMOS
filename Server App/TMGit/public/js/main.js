// TMGit — boot, hash router and shell rendering.
import { getConfig } from "./api.js";
import { el, clear, errorState, errorMessage, toast } from "./ui.js";
import { renderRepos } from "./pages/repos.js";
import { renderRepo } from "./pages/repo.js";
import { renderSettings } from "./pages/settings.js";

const view = document.getElementById("view");
const gitVer = document.getElementById("gitVer");

function parseHash() {
  const raw = (location.hash || "").replace(/^#/, "");
  const parts = raw
    .split("/")
    .filter(Boolean)
    .map((part) => {
      try {
        return decodeURIComponent(part);
      } catch {
        return part;
      }
    });
  if (parts.length === 0) return { page: "repos" };
  const [head, ...rest] = parts;
  if (head === "repos" && rest.length === 0) return { page: "repos" };
  if (head === "settings" && rest.length === 0) return { page: "settings" };
  if (head === "repo" && rest.length === 1) return { page: "repo", name: rest[0], tab: "upload" };
  if (head === "repo" && rest.length === 2) {
    if (rest[1] !== "upload" && rest[1] !== "history" && rest[1] !== "files" && rest[1] !== "releases") return { page: "404" };
    return { page: "repo", name: rest[0], tab: rest[1] };
  }
  return { page: "404" };
}

const TITLES = {
  repos: "Repositories",
  repo: "Repository",
  settings: "Settings",
  "404": "Page not found",
};

function render404() {
  clear(view);
  view.append(
    el(
      "div",
      { class: "page" },
      el(
        "div",
        { class: "page-head" },
        el("span", { class: "eyebrow", text: "404" }),
        el("h1", { text: "Page not found" }),
        el("p", { class: "hint", text: "That page does not exist." }),
      ),
      el("a", { class: "btn secondary", href: "#repos", text: "Back to repositories" }),
    ),
  );
}

async function render() {
  const route = parseHash();
  clear(view);
  window.scrollTo(0, 0);
  document.title = `${TITLES[route.page] || "TMGit"} · TMGit`;

  try {
    if (route.page === "repos") await renderRepos(view);
    else if (route.page === "repo") await renderRepo(view, route.name, route.tab);
    else if (route.page === "settings") await renderSettings(view);
    else render404();
  } catch (err) {
    clear(view);
    view.append(
      el(
        "div",
        { class: "page" },
        errorState(errorMessage(err), () => render()),
      ),
    );
  }

  view.focus({ preventScroll: true });
}

async function boot() {
  try {
    const cfg = await getConfig();
    if (gitVer) gitVer.textContent = "";
  } catch (err) {
    if (gitVer) gitVer.textContent = "";
    clear(view);
    view.append(
      el(
        "div",
        { class: "page" },
        errorState(errorMessage(err), () => boot()),
      ),
    );
    return;
  }
  render();
}

window.addEventListener("hashchange", () => {
  render().catch((err) => {
    clear(view);
    view.append(el("div", { class: "page" }, errorState(errorMessage(err), () => render())));
  });
});

window.addEventListener("offline", () => toast("Cannot reach the server.", "error"));
window.addEventListener("online", () => toast("Back online."));

boot();
