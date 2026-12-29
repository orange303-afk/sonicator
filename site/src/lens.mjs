export const mask = (d, s) => s * Math.max(0, 1 - d * d) ** 3.1;
export const step = (ms) => 1 - 0.82 ** (ms / 16.6667);
