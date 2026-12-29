import { mask, step } from "./lens.mjs";
const canvas = document.querySelector("canvas"),
  ctx = canvas.getContext("2d");
const reduced = matchMedia("(prefers-reduced-motion: reduce)");
if (ctx) {
  const data = await fetch("/points.json").then((r) => r.json());
  for (const p of data) {
    const rgb = p[2]
      .slice(1)
      .match(/../g)
      .map((c) => parseInt(c, 16));
    p[2] =
      "rgb(" +
      rgb.map((v) => Math.round((v * 255) / Math.max(...rgb))).join(",") +
      ")";
  }
  const host = canvas.parentElement;
  let visible = false,
    frame = 0,
    last = 0,
    x = 0,
    y = 0,
    tx = 0,
    ty = 0,
    s = 0,
    target = 0;
  function schedule() {
    if (!frame && visible && !document.hidden && !reduced.matches)
      frame = requestAnimationFrame(draw);
  }
  function draw(now) {
    frame = 0;
    const k = step(now - last || 16);
    last = now;
    s += (target - s) * k;
    if (Math.abs(s - target) < 0.002) s = target;
    x += (tx - x) * k;
    y += (ty - y) * k;
    ctx.clearRect(0, 0, 1170, 574);
    let best = 22,
      nearest;
    for (const [a, b, color, r] of data) {
      const dx = a - x,
        dy = b - y,
        m = mask(Math.sqrt(dx * dx + dy * dy) / 220, s);
      const u = a + dx * 0.65 * m,
        v = b + dy * 0.65 * m,
        size = 1.48 * r * (1 + 0.5 * m);
      ctx.fillStyle = color;
      ctx.fillRect(u - size / 2, v - size / 2, size, size);
      const d = Math.hypot(u - x, v - y);
      if (d < best) {
        best = d;
        nearest = [u, v, color];
      }
    }
    if (s && nearest) {
      const [u, v, c] = nearest;
      ctx.save();
      ctx.globalAlpha = s;
      ctx.shadowBlur = 14;
      ctx.shadowColor = c;
      ctx.fillStyle = c;
      ctx.beginPath();
      ctx.arc(u, v, 5, 0, 7);
      ctx.fill();
      ctx.restore();
    }
    if (target !== s || Math.abs(tx - x) + Math.abs(ty - y) > 0.1) schedule();
  }
  function reset() {
    target = 0;
    schedule();
  }
  function point(e) {
    const rect = canvas.getBoundingClientRect();
    tx = ((e.clientX - rect.left) * 1170) / rect.width;
    ty = ((e.clientY - rect.top) * 574) / rect.height;
    if (!s) {
      x = tx;
      y = ty;
      last = performance.now();
    }
    target = 1;
    schedule();
  }
  canvas.onpointermove = (e) => {
    if (e.pointerType === "mouse") point(e);
  };
  canvas.onclick = point;
  canvas.onpointerleave = (e) => {
    if (e.pointerType !== "touch") reset();
  };
  canvas.onpointercancel = reset;
  document.addEventListener("pointerdown", (e) => {
    if (e.target !== canvas) reset();
  });
  function update() {
    cancelAnimationFrame(frame);
    frame = 0;
    canvas.hidden = reduced.matches;
    host.querySelector("img").hidden = !canvas.hidden;
    if (!visible || document.hidden || canvas.hidden) {
      s = target = 0;
      return;
    }
    canvas.width = Math.round(host.clientWidth * devicePixelRatio);
    canvas.height = Math.round((canvas.width * 574) / 1170);
    ctx.setTransform(canvas.width / 1170, 0, 0, canvas.height / 574, 0, 0);
    schedule();
  }
  new IntersectionObserver(([e]) => {
    visible = e.isIntersecting;
    update();
  }).observe(host);
  new ResizeObserver(update).observe(host);
  document.addEventListener("visibilitychange", update);
  reduced.onchange = update;
}
