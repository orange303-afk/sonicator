import { comparisons, comparisonIndex, reviewed } from "./comparisons.mjs";
import { guides } from "./guides.mjs";

const date = new Intl.DateTimeFormat("en-GB", { dateStyle: "long", timeZone: "UTC" })
  .format(new Date(reviewed));
const checked = `<time datetime="${reviewed}">${date}</time>`;

export function compareHome() {
  return `<section class="band feature" id="compare">
    <div><h2>Compare</h2><p>See how SONICATOR fits your workflow.</p><a href="/compare/">All comparisons</a></div>
    <div class="compare-list">${directory()}</div>
  </section>`;
}

function directory(detailed = false) {
  return comparisons.map(c =>
    `<a href="${c.url}"><strong>${c.name}</strong><span>${detailed ? c.decision : c.topic}</span><span aria-hidden="true">→</span></a>`
  ).join("");
}

export function renderIndex() {
  return `<main class="compare-index">
    <div class="trail"><a href="/">SONICATOR</a> / Compare</div>
    <h1>${comparisonIndex.title}</h1>
    <p class="compare-lead">Start with the part of your session that takes the most time. Each comparison covers the tools you get, where they run, what they cost and a task you can try with your own audio.</p>
    <div class="compare-list">${directory(true)}</div>
    <div class="compare-note"><b>How we compare</b>
      <p>We checked the vendors’ published features and prices on ${checked}. These guides cover workflows and documented limits. Performance on your own library will depend on your computer and files.</p>
      <a href="/manual/">SONICATOR manual</a>
    </div>
  </main>`;
}

export function renderComparison(c, img) {
  const links = c.guides.map(key => guides.find(g => g.key === key));
  return `<main class="comparison">
    <div class="trail"><a href="/compare/">All comparisons</a> / ${c.topic}</div>
    <h1>SONICATOR <span>vs</span> ${c.name}</h1>
    <p class="compare-lead">${c.lead}</p>
    <div class="compare-byline">SONICATOR · Checked ${checked} · <a href="#sources">Sources</a></div>
    <table class="compare-grid">
      <caption class="visually-hidden">SONICATOR and ${c.name} features and prices</caption>
      <thead><tr><th scope="col">Feature</th><th scope="col">SONICATOR</th><th scope="col">${c.name}</th></tr></thead>
      <tbody>${c.rows.map(([feature, ours, theirs]) =>
        `<tr><th scope="row">${feature}</th><td>${ours}</td><td>${theirs}</td></tr>`).join("")}</tbody>
    </table>
    <p class="price-note">Prices reflect the vendor’s listing on ${checked}. Offers, taxes and regional pricing may change.</p>
    <section class="compare-example">
      <div>
        <h2>${c.question}</h2><p>${c.answer}</p>
        <h2>${c.example}</h2><p>${c.action}</p>
        <div class="guide-links">${links.map(g => `<a href="${g.url}">${g.label}</a>`).join("")}</div>
      </div>
      <figure><a href="/${c.image}.webp">${img(c.image, c.alt)}</a><figcaption>${c.alt}</figcaption></figure>
    </section>
    <section id="sources" class="compare-note">
      <h2>Sources</h2>
      <ul><li><a href="/manual/${c.manual[0]}">SONICATOR manual · ${c.manual[1]}</a></li>
        ${c.sources.map(([label, url]) => `<li><a href="${url}">${label}</a></li>`).join("")}</ul>
    </section>
  </main>
  <footer class="guide-links"><a href="/compare/">All comparisons</a>
    ${comparisons.filter(x => x !== c).map(x => `<a href="${x.url}">${x.name}</a>`).join("")}
  </footer>`;
}
