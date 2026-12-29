const one = (s) => document.querySelector(s),
  all = (s) => [...document.querySelectorAll(s)];
if (one(".stage")) {
  const hint = one("#hint"),
    stage = one(".stage"),
    tabs = all(".strip button");
  let pinned = false,
    current,
    timer,
    restoring = false;
  function close(restore = false) {
    clearTimeout(timer);
    hint.hidden = true;
    pinned = false;
    if (current) {
      current.setAttribute("aria-expanded", "false");
      if (restore) {
        restoring = true;
        current.focus({ preventScroll: true });
        restoring = false;
      }
      current = null;
    }
  }
  function show(button, i, pin) {
    if (restoring || (pinned && !pin)) return;
    close();
    current = button;
    pinned = pin;
    button.setAttribute("aria-expanded", "true");
    hint.lastElementChild.innerHTML = all(".fallback>div")[i].innerHTML;
    hint.hidden = false;
    const cx = button.offsetLeft + button.offsetWidth / 2,
      cy = button.offsetTop + button.offsetHeight / 2;
    const dx =
      i === 0 || i === 1
        ? button.offsetLeft + button.offsetWidth + 8
        : i === 3
          ? button.offsetLeft - hint.offsetWidth - 8
          : cx - hint.offsetWidth / 2;
    hint.style.left =
      Math.max(0, Math.min(stage.clientWidth - hint.offsetWidth, dx)) + "px";
    const dy =
      i === 4
        ? button.offsetTop - hint.offsetHeight - 8
        : i === 2
          ? cy + 24
          : i === 1
            ? button.offsetTop + button.offsetHeight + 8
            : cy - hint.offsetHeight / 2;
    hint.style.top = Math.max(0, dy) + "px";
    if (pin) {
      hint.querySelector("a").focus({ preventScroll: true });
      hint.scrollIntoView({ block: "nearest" });
    }
  }
  all(".zones button").forEach((b, i) => {
    b.setAttribute("aria-expanded", "false");
    b.onpointermove = (e) => {
      if (
        e.pointerType === "mouse" &&
        current !== b &&
        (e.movementX || e.movementY)
      )
        show(b, i, false);
    };
    b.onfocus = () => show(b, i, false);
    b.onclick = () => show(b, i, true);
  });
  hint.firstElementChild.onclick = () => close(true);
  stage.onpointerleave = () => {
    if (!pinned) timer = setTimeout(close, 250);
  };
  stage.onpointerenter = () => clearTimeout(timer);
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") close(true);
  });
  document.addEventListener("click", (e) => {
    if (!e.target.closest("#hint,.zones button")) close();
  });
  document.addEventListener("focusin", (e) => {
    if (!stage.contains(e.target)) close();
  });
  new ResizeObserver(() => {
    if (current) show(current, all(".zones button").indexOf(current), pinned);
  }).observe(stage);
  function select(tab) {
    close();
    for (const b of tabs) b.setAttribute("aria-pressed", String(b === tab));
    for (const panel of all("[data-mode]"))
      panel.hidden = panel.dataset.mode !== tab.textContent;
  }
  tabs.forEach((b) => (b.onclick = () => select(b)));
  select(
    location.hash === "#cloud" ? one("[aria-controls=view-Cloud]") : tabs[0],
  );
  one("#explore").classList.add("ready");
  import("./cloud.mjs");
}
if (one("article")) {
  const toc = one(".toc"),
    mobile = matchMedia("(max-width:740px)");
  const sync = () => {
    toc.open = !mobile.matches;
  };
  sync();
  mobile.onchange = sync;
  toc.addEventListener("toggle", () => {
    if (toc.open) {
      let link = toc.querySelector("[aria-current=page]");
      toc.scrollTop = link.offsetTop - 70;
    }
  });
  toc.onclick = (e) => {
    const a = e.target.closest("a");
    if (a && mobile.matches) {
      toc.open = false;
      if (a.hash) document.querySelector(a.hash)?.focus();
    }
  };
  const dialog = one("dialog");
  for (const a of all("figure a"))
    a.onclick = (e) => {
      e.preventDefault();
      dialog.querySelector("img").src = a.href;
      dialog.querySelector("img").alt = a.firstElementChild.alt;
      dialog.showModal();
    };
  dialog.onclick = () => dialog.close();
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && mobile.matches && !dialog.open) {
      toc.open = false;
      toc.firstElementChild.focus();
    }
  });
  const heads = all("article h2");
  function active() {
    const id = heads
      .filter((h) => h.getBoundingClientRect().top <= 110)
      .at(-1)?.id;
    for (const a of all('.toc a[href^="#"]'))
      a.classList.toggle("here", a.hash === "#" + id);
  }
  document.fonts.ready.then(active);
  active();
  addEventListener("scroll", active);
}
