import { comparisons } from "./comparisons.mjs";
import { guides } from "./guides.mjs";

const link = (g) => `<a href="${g.url}">${g.label}</a>`;

export function guideIndex() {
  const groups = Object.entries(Object.groupBy(guides, g => g.group));
  return `<section class="band feature" id="guides">
    <div><h2>Guides</h2><p>Start with a task or a file format.</p></div>
    <div class="guide-index">${groups.map(([group, entries]) =>
      `<section><h3>${group}</h3>${entries.map(link).join("")}</section>`).join("")}</div>
  </section>`;
}

export function chapterGuides(url) {
  const entries = guides.filter(g => "/manual/" + g.manual.split("#")[0] === url);
  return entries.length
    ? `<aside class="guide-links"><b>Practical guides</b>${entries.map(link).join("")}</aside>`
    : "";
}

export function renderGuide(g, img, repo, version) {
  const linux = g.key === "linux";
  const download = repo + "/releases/download/v" + version + "/SONICATOR-" + version + "-Linux-";
  const deb = "SONICATOR-" + version + "-Linux-amd64.deb";
  const alternatives = comparisons.filter(c => c.guides.includes(g.key));
  const related = g.related.map(key => link(guides.find(item => item.key === key)));
  return `<main class="guide">
    <div class="guide-intro">
      <div class="trail"><a href="/#guides">All guides</a> / ${g.group}</div>
      <h1>${g.title}</h1>
      <p>${g.lead}</p>
      ${linux ? `<div class="guide-downloads"><a href="${download}amd64.deb">Download .deb</a><a href="${download}x86_64.AppImage">Download AppImage</a></div>` : ""}
    </div>
    <div class="guide-visual${g.portrait ? " guide-tall" : ""}">
      <a href="/${g.image}.webp" aria-label="Enlarge screenshot of ${g.label}">${img(g.image, g.alt, false)}</a>
      <dl>${g.facts.map(([name, value]) => `<div><dt>${name}</dt><dd>${value}</dd></div>`).join("")}</dl>
    </div>
    <div class="guide-body">
      <ol>${g.steps.map(([title, copy], i) => `<li><h2>${title}</h2><p>${copy}</p>
        ${linux && i === 0 ? `<code class="install">sudo apt install ./${deb}</code>` : ""}</li>`).join("")}</ol>
      <section><h2>${g.question}</h2><p>${g.answer}</p></section>
      <a href="/manual/${g.manual}">${g.reference} in the manual</a>
    </div>
  </main>
  ${alternatives.length ? `<aside class="guide-links"><b>Compare SONICATOR with</b>
    ${alternatives.map(c => `<a href="${c.url}">${c.name}</a>`).join("")}</aside>` : ""}
  <footer class="guide-links"><b>Related guides</b>${related.join("")}<a href="/#guides">All guides</a></footer>`;
}
