#!/usr/bin/env node
/**
 * 生成五线谱检测模板画廊：一个多页 `.gp`（Guitar Pro 7/8 原生格式）+ 逐小节真值 JSON。
 *
 * 为什么用 alphaTex：它能把"拍号/调号/时值/附点/连音线/休止/三连音/调弦/谱表"写成
 * 可审查的文本；alphaTab 负责解析成模型，再由它自己的 Gp7Exporter 写成 GP8 原生文件
 * （和 docs/spec-v3.md 里那些 `.gp` 源文件同一种格式，Guitar Pro 不需要走 legacy 转换）。
 *
 * 产物（都在 tests/fixtures/staff/gallery/）：
 *   gallery.atex   —— 源文本，方便人工审查与重新生成
 *   gallery.gp     —— 交给 Guitar Pro 导出 600dpi PNG 的文件
 *   truth.json     —— 逐小节、逐拍、逐符头的真值（时值/附点/连音/休止/音高）
 *
 * 用法：
 *   node tools/corpus/make_staff_gallery.mjs
 *   node tools/corpus/make_staff_gallery.mjs --check     # 只做导入/导出/回读校验，不写盘
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const OUTDIR = path.join(ROOT, 'tests', 'fixtures', 'staff', 'gallery');
const CHECK_ONLY = process.argv.includes('--check');

async function loadAlphaTab() {
  const candidates = [];
  if (process.env.ALPHATAB_PATH) candidates.push(process.env.ALPHATAB_PATH);
  candidates.push(
    path.join(ROOT, 'tools', 'gpverify', 'node_modules', '@coderline', 'alphatab', 'dist', 'alphaTab.core.mjs'),
    path.join(ROOT, 'tools', 'alphatab', 'dist', 'alphaTab.core.mjs'),
  );
  for (const candidate of candidates) {
    if (!fs.existsSync(candidate)) continue;
    return import(pathToFileURL(candidate).href);
  }
  throw new Error('找不到 alphaTab.core.mjs：请设置 ALPHATAB_PATH，或保留 tools/gpverify 的 node_modules');
}

const QUARTER = 960; // alphaTab / GP 的 MIDI tick 单位

// ---- 小节内容的构造工具 -------------------------------------------------
// 音符一律用 (品, 弦) 表示，弦号按 alphaTab 约定：1 = 最低音弦 E1，4 = 最高音弦 G2。
const n = (fret, string) => ({ fret, string, tie: false });
const tieTo = (string) => ({ fret: null, string, tie: true }); // 连音线终点：只写弦号
const B = (d, notes = [], opts = {}) => ({ d, notes, dots: opts.dots ?? 0, tu: opts.tu ?? null, rest: false });
const R = (d, opts = {}) => ({ d, notes: [], dots: opts.dots ?? 0, tu: opts.tu ?? null, rest: true });

// tuplet 简写：alphaTex 的 {tu 3} 即 3:2，{tu 5} 即 5:4，{tu 6} 即 6:4。
const TU3 = { enters: 3, times: 2 };
const TU5 = { enters: 5, times: 4 };
const TU6 = { enters: 6, times: 4 };

// 音高素材：sounding 音高 → GP 记谱比实际高一个八度（GPIF Transpose Octave -1），
// 记谱音高低于中线的用符干朝上，高于中线的朝下。
const UP = { e1: n(0, 1), f1: n(1, 1), g1: n(3, 1), a1: n(5, 1), b1: n(7, 1), c2: n(8, 1), a1b: n(0, 2), b1b: n(2, 2), c2b: n(3, 2) };
const DOWN = { e2: n(2, 3), fs2: n(4, 3), g2: n(5, 3), a2: n(7, 3), g2b: n(0, 4), a2b: n(2, 4), b2: n(4, 4), c3: n(5, 4), d3: n(7, 4), e3: n(9, 4), g3: n(12, 4), a3: n(15, 4), c4: n(17, 4), d4: n(19, 4) };

// ---- 全部小节：按区块写，区块开头可切拍号/调号/新 section 标记 -------------
const blocks = [];
const block = (section, ts, ks, bars) => blocks.push({ section, ts, ks, bars });

// S01 基本时值：全音符（空心无干）、二分（空心有干）、四分（实心）
block('S01 note values', [4, 4], 'c', [
  [B(1, [UP.e1])],                                              // 全音符，低音谱下加一线
  [B(1, [DOWN.g3])],                                            // 全音符，上加三线
  [B(2, [UP.a1b]), B(2, [DOWN.d3])],                            // 二分：干朝上 / 干朝下
  [B(4, [UP.e1]), B(4, [UP.b1b]), B(4, [DOWN.g2b]), B(4, [DOWN.d3])],
]);

// S02 孤立符干/符尾：四周用休止隔开，保证不被连梁
block('S02 isolated stems and flags', [4, 4], 'c', [
  // 孤立八分：1 条符尾，干朝上两枚、朝下两枚
  [B(8, [UP.e1]), R(8), B(8, [DOWN.g3]), R(8), B(8, [UP.a1b]), R(8), B(8, [DOWN.e3]), R(8)],
  // 孤立十六分：2 条符尾
  [B(16, [UP.f1]), R(16), R(8), B(16, [DOWN.a3]), R(16), R(8), B(16, [UP.c2]), R(16), R(8), B(16, [DOWN.d3]), R(16), R(8)],
  // 孤立三十二分：3 条符尾
  [B(32, [UP.e1]), R(32), R(16), R(8), B(32, [DOWN.g3]), R(32), R(16), R(8), B(32, [UP.b1b]), R(32), R(16), R(8), B(32, [DOWN.a2b]), R(32), R(16), R(8)],
  // 孤立附点八分：1 条符尾 + 附点
  [B(8, [UP.e1], { dots: 1 }), R(16), B(8, [DOWN.g3], { dots: 1 }), R(16), B(8, [UP.a1b], { dots: 1 }), R(16), B(8, [DOWN.e3], { dots: 1 }), R(16)],
  // 孤立附点十六分：2 条符尾 + 附点
  [B(16, [UP.f1], { dots: 1 }), R(32), R(8), B(16, [DOWN.a3], { dots: 1 }), R(32), R(8),
   B(16, [UP.c2], { dots: 1 }), R(32), R(8), B(16, [DOWN.d3], { dots: 1 }), R(32), R(8)],
]);

// S03 连梁：2/3/4 音一组、混合时值、半截次梁、三十二分三梁
block('S03 beamed groups', [4, 4], 'c', [
  // 8 个八分，GP 自动按拍成对连梁，符干朝上
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.a1b]), B(8, [UP.b1b]), B(8, [UP.c2]), B(8, [UP.c2b]), B(8, [UP.a1]), B(8, [UP.g1])],
  // 8 个八分，符干朝下
  [B(8, [DOWN.g2b]), B(8, [DOWN.a2b]), B(8, [DOWN.b2]), B(8, [DOWN.c3]), B(8, [DOWN.d3]), B(8, [DOWN.e3]), B(8, [DOWN.g3]), B(8, [DOWN.a3])],
  // 16 个十六分，每拍 4 音一组、两条梁，符干朝上
  [B(16, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]),
   B(16, [UP.b1]), B(16, [UP.c2]), B(16, [UP.a1b]), B(16, [UP.b1b]),
   B(16, [UP.e1]), B(16, [UP.g1]), B(16, [UP.a1]), B(16, [UP.c2]),
   B(16, [UP.f1]), B(16, [UP.a1b]), B(16, [UP.b1b]), B(16, [UP.c2b])],
  // 16 个十六分，符干朝下
  [B(16, [DOWN.e2]), B(16, [DOWN.fs2]), B(16, [DOWN.g2]), B(16, [DOWN.a2]),
   B(16, [DOWN.g2b]), B(16, [DOWN.a2b]), B(16, [DOWN.b2]), B(16, [DOWN.c3]),
   B(16, [DOWN.d3]), B(16, [DOWN.e3]), B(16, [DOWN.g3]), B(16, [DOWN.g2b]),
   B(16, [DOWN.a2b]), B(16, [DOWN.b2]), B(16, [DOWN.c3]), B(16, [DOWN.d3])],
  // 附点八分 + 十六分（半截次梁），4 组，干朝上
  [B(8, [UP.e1], { dots: 1 }), B(16, [UP.f1]), B(8, [UP.g1], { dots: 1 }), B(16, [UP.a1]),
   B(8, [UP.a1b], { dots: 1 }), B(16, [UP.b1b]), B(8, [UP.c2], { dots: 1 }), B(16, [UP.c2b])],
  // 附点八分 + 十六分，干朝下
  [B(8, [DOWN.g2b], { dots: 1 }), B(16, [DOWN.a2b]), B(8, [DOWN.b2], { dots: 1 }), B(16, [DOWN.c3]),
   B(8, [DOWN.d3], { dots: 1 }), B(16, [DOWN.e3]), B(8, [DOWN.g3], { dots: 1 }), B(16, [DOWN.a3])],
  // 八分 + 两个十六分（次梁只覆盖后半），干朝上
  [B(8, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(8, [UP.a1]), B(16, [UP.b1]), B(16, [UP.c2]),
   B(8, [UP.a1b]), B(16, [UP.b1b]), B(16, [UP.c2b]), B(8, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1])],
  // 八分 + 两个十六分，干朝下
  [B(8, [DOWN.g2b]), B(16, [DOWN.a2b]), B(16, [DOWN.b2]), B(8, [DOWN.c3]), B(16, [DOWN.d3]), B(16, [DOWN.e3]),
   B(8, [DOWN.g3]), B(16, [DOWN.a3]), B(16, [DOWN.g2b]), B(8, [DOWN.a2b]), B(16, [DOWN.b2]), B(16, [DOWN.c3])],
  // 两个十六分 + 八分（次梁在头半），干朝上
  [B(16, [UP.e1]), B(16, [UP.f1]), B(8, [UP.g1]), B(16, [UP.a1]), B(16, [UP.b1]), B(8, [UP.c2]),
   B(16, [UP.a1b]), B(16, [UP.b1b]), B(8, [UP.c2b]), B(16, [UP.e1]), B(16, [UP.f1]), B(8, [UP.g1])],
  // 两个十六分 + 八分，干朝下
  [B(16, [DOWN.e2]), B(16, [DOWN.fs2]), B(8, [DOWN.g2]), B(16, [DOWN.a2]), B(16, [DOWN.g2b]), B(8, [DOWN.a2b]),
   B(16, [DOWN.b2]), B(16, [DOWN.c3]), B(8, [DOWN.d3]), B(16, [DOWN.e3]), B(16, [DOWN.g3]), B(8, [DOWN.a3])],
  // 十六分 + 八分 + 十六分（次梁被八分截断），干朝上
  [B(16, [UP.e1]), B(8, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]), B(8, [UP.b1]), B(16, [UP.c2]),
   B(16, [UP.a1b]), B(8, [UP.b1b]), B(16, [UP.c2b]), B(16, [UP.e1]), B(8, [UP.f1]), B(16, [UP.g1])],
  // 十六分 + 八分 + 十六分，干朝下
  [B(16, [DOWN.e2]), B(8, [DOWN.fs2]), B(16, [DOWN.g2]), B(16, [DOWN.a2]), B(8, [DOWN.g2b]), B(16, [DOWN.a2b]),
   B(16, [DOWN.b2]), B(8, [DOWN.c3]), B(16, [DOWN.d3]), B(16, [DOWN.e3]), B(8, [DOWN.g3]), B(16, [DOWN.a3])],
  // 32 分连梁，每拍 8 音、三条梁，干朝上
  [B(32, [UP.e1]), B(32, [UP.f1]), B(32, [UP.g1]), B(32, [UP.a1]), B(32, [UP.b1]), B(32, [UP.c2]), B(32, [UP.a1b]), B(32, [UP.b1b]),
   B(32, [UP.e1]), B(32, [UP.g1]), B(32, [UP.a1]), B(32, [UP.b1]), B(32, [UP.c2]), B(32, [UP.a1b]), B(32, [UP.b1b]), B(32, [UP.c2b]),
   B(32, [UP.e1]), B(32, [UP.f1]), B(32, [UP.g1]), B(32, [UP.a1]), B(32, [UP.b1]), B(32, [UP.c2]), B(32, [UP.a1b]), B(32, [UP.b1b]),
   B(32, [UP.e1]), B(32, [UP.g1]), B(32, [UP.a1]), B(32, [UP.b1]), B(32, [UP.c2]), B(32, [UP.a1b]), B(32, [UP.b1b]), B(32, [UP.c2b])],
  // 32 分连梁，干朝下
  [B(32, [DOWN.g2b]), B(32, [DOWN.a2b]), B(32, [DOWN.b2]), B(32, [DOWN.c3]), B(32, [DOWN.d3]), B(32, [DOWN.e3]), B(32, [DOWN.g3]), B(32, [DOWN.a3]),
   B(32, [DOWN.g2b]), B(32, [DOWN.a2b]), B(32, [DOWN.b2]), B(32, [DOWN.c3]), B(32, [DOWN.d3]), B(32, [DOWN.e3]), B(32, [DOWN.g3]), B(32, [DOWN.a3]),
   B(32, [DOWN.g2b]), B(32, [DOWN.a2b]), B(32, [DOWN.b2]), B(32, [DOWN.c3]), B(32, [DOWN.d3]), B(32, [DOWN.e3]), B(32, [DOWN.g3]), B(32, [DOWN.a3]),
   B(32, [DOWN.g2b]), B(32, [DOWN.a2b]), B(32, [DOWN.b2]), B(32, [DOWN.c3]), B(32, [DOWN.d3]), B(32, [DOWN.e3]), B(32, [DOWN.g3]), B(32, [DOWN.a3])],
  // 混合：32 + 32 + 16 + 8，三条梁逐级缩短，干朝上
  [B(32, [UP.e1]), B(32, [UP.f1]), B(16, [UP.g1]), B(8, [UP.a1]), B(32, [UP.b1]), B(32, [UP.c2]), B(16, [UP.a1b]), B(8, [UP.b1b]),
   B(32, [UP.e1]), B(32, [UP.g1]), B(16, [UP.a1]), B(8, [UP.b1]), B(32, [UP.c2]), B(32, [UP.a1b]), B(16, [UP.b1b]), B(8, [UP.c2b])],
  // 混合：32 + 附点十六 + 8，干朝下
  [B(32, [DOWN.g2b]), B(16, [DOWN.a2b], { dots: 1 }), B(8, [DOWN.b2]), B(32, [DOWN.c3]), B(16, [DOWN.d3], { dots: 1 }), B(8, [DOWN.e3]),
   B(32, [DOWN.g3]), B(16, [DOWN.a3], { dots: 1 }), B(8, [DOWN.g2b]), B(32, [DOWN.a2b]), B(16, [DOWN.b2], { dots: 1 }), B(8, [DOWN.c3])],
]);

// S04 拍号：6/8、3/4、2/2、2/4
block('S04 6/8 beams', [6, 8], 'c', [
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1]), B(8, [UP.a1]), B(8, [UP.b1]), B(8, [UP.c2])],
  [B(8, [DOWN.g2b]), B(8, [DOWN.a2b]), B(8, [DOWN.b2]), B(8, [DOWN.c3]), B(8, [DOWN.d3]), B(8, [DOWN.e3])],
  [B(16, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]), B(16, [UP.b1]), B(16, [UP.c2]),
   B(16, [UP.e1]), B(16, [UP.g1]), B(16, [UP.a1]), B(16, [UP.b1]), B(16, [UP.c2]), B(16, [UP.a1b])],
  [B(4, [UP.e1]), B(8, [UP.f1]), B(4, [UP.a1], { dots: 1 })],
]);
block(null, [3, 4], 'c', [
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1]), B(8, [UP.a1b]), B(8, [UP.b1b]), B(8, [UP.c2])],
  [B(16, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]),
   B(16, [UP.b1]), B(16, [UP.c2]), B(16, [UP.a1b]), B(16, [UP.b1b]),
   B(16, [UP.e1]), B(16, [UP.g1]), B(16, [UP.a1]), B(16, [UP.c2])],
]);
block(null, [2, 2], 'c', [
  // 2/2：一拍等于二分音符，八分按 4 音一组连梁
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1]), B(8, [UP.a1]), B(8, [UP.b1]), B(8, [UP.c2]), B(8, [UP.a1b]), B(8, [UP.b1b])],
  [B(8, [DOWN.g2b]), B(8, [DOWN.a2b]), B(8, [DOWN.b2]), B(8, [DOWN.c3]), B(8, [DOWN.d3]), B(8, [DOWN.e3]), B(8, [DOWN.g3]), B(8, [DOWN.a3])],
  [B(16, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]),
   B(16, [UP.b1]), B(16, [UP.c2]), B(16, [UP.a1b]), B(16, [UP.b1b]),
   B(16, [UP.e1]), B(16, [UP.g1]), B(16, [UP.a1]), B(16, [UP.b1]),
   B(16, [UP.c2]), B(16, [UP.a1b]), B(16, [UP.b1b]), B(16, [UP.c2b])],
]);
block(null, [2, 4], 'c', [
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.a1b]), B(8, [UP.b1b])],
  [B(16, [UP.e1]), B(16, [UP.f1]), B(16, [UP.g1]), B(16, [UP.a1]),
   B(16, [UP.b1]), B(16, [UP.c2]), B(16, [UP.a1b]), B(16, [UP.b1b])],
]);

// S05 附点
block('S05 dotted values', [4, 4], 'c', [
  [B(2, [UP.e1], { dots: 1 }), B(4, [UP.a1])],
  [B(4, [UP.e1], { dots: 1 }), B(8, [UP.f1]), B(4, [UP.b1]), B(4, [DOWN.d3])],
  [B(4, [UP.e1, DOWN.g2b], { dots: 1 }), B(8, [UP.f1]), B(4, [UP.a1]), B(4, [DOWN.e3])],
]);

// S06 休止：全/二/四/八/十六/三十二、附点休止、整小节休止
block('S06 rests', [4, 4], 'c', [
  [R(1)],                                     // 全休止（整小节）
  [R(2), R(2)],                               // 二分休止 ×2
  [R(4), R(4), R(4), R(4)],                   // 四分休止 ×4
  [R(4), R(8), B(8, [UP.e1]), R(16), B(16, [UP.f1]), B(8, [UP.a1b]), R(32), B(32, [UP.e1]), B(16, [UP.f1]), B(8, [UP.a1b])],
  [R(4, { dots: 1 }), R(8), R(2)],            // 附点四分 / 八分 / 二分休止
  [R(8, { dots: 1 }), R(16), R(4), R(2)],     // 附点八分 / 十六分 / 四分 / 二分休止
  // 十六分休止夹在十六分音符之间（音符各自带符尾）
  [B(16, [UP.e1]), R(16), B(16, [UP.f1]), R(16), B(16, [UP.a1b]), R(16), B(16, [UP.b1b]), R(16),
   B(16, [UP.c2]), R(16), B(16, [UP.a1]), R(16), B(16, [UP.b1]), R(16), B(16, [UP.c2b]), R(16)],
  [R(2), R(4), R(4)],                         // 4/4 尾部的二+四+四休止（与前面拍号连续）
]);
block(null, [3, 4], 'c', [
  [R(2), R(4)],
]);
block(null, [6, 8], 'c', [
  [R(4, { dots: 1 }), R(4, { dots: 1 })],
]);
block(null, [4, 4], 'c', [
  [R(1)], [R(1)], [R(1)],                     // 连续整小节休止：观察 GP 是否并成多小节休止
]);

// S07 连音线（tie）：同音相连、跨小节、链式、梁内、附点、和弦
block('S07 ties', [4, 4], 'c', [
  [B(4, [UP.e1]), B(4, [tieTo(1)]), B(4, [UP.a1b]), B(4, [UP.b1b])],
  [B(4, [DOWN.g2b]), B(4, [UP.e1]), B(4, [UP.f1]), B(4, [DOWN.d3])],   // 最后一音延续到下一小节
  [B(4, [tieTo(4)]), B(4, [DOWN.a2b]), B(4, [UP.b1]), B(4, [UP.c2])],
  [B(4, [UP.e1]), B(4, [tieTo(1)]), B(4, [tieTo(1)]), B(4, [UP.f1])],  // 链式：两段连音
  [B(8, [UP.e1]), B(8, [tieTo(1)]), B(8, [UP.a1b]), B(8, [UP.b1b]),
   B(8, [DOWN.g2b]), B(8, [tieTo(4)]), B(8, [DOWN.a2b]), B(8, [DOWN.b2])],
  [B(4, [UP.e1]), B(8, [tieTo(1)]), B(8, [UP.f1]), B(4, [UP.a1b]), B(4, [UP.b1b])],
  [B(4, [UP.e1, DOWN.g2b]), B(4, [tieTo(1), tieTo(4)]), B(2, [UP.a1b, DOWN.c3])],
]);

// S08 调号与临时记号
block('S08 key signatures and accidentals', [4, 4], 'c', [
  [B(4, [UP.e1]), B(4, [UP.a1b]), B(4, [UP.b1b]), B(4, [UP.c2])],
]);
block(null, [4, 4], 'g', [
  // G 大调的 F# 不写临时记号；F 还原写还原号
  [B(4, [n(5, 3)]), B(4, [n(4, 3)]), B(4, [n(5, 3)]), B(4, [n(4, 3)])],
]);
block(null, [4, 4], 'c', [
  // C 大调里写降号/升号/还原号
  [B(4, [n(3, 1)]), B(4, [n(4, 1)]), B(4, [n(4, 3)]), B(4, [n(3, 3)])],
]);
block(null, [4, 4], 'f', [
  // F 大调：B 降号由调号给出，写 B 还原需要还原号
  [B(4, [n(3, 1)]), B(4, [n(4, 1)]), B(4, [n(3, 3)]), B(4, [n(4, 3)])],
]);
block(null, [4, 4], 'bb', [
  [B(4, [n(3, 1), n(0, 3)]), B(4, [n(4, 1), n(2, 3)]), B(4, [n(3, 1), n(0, 3)]), B(4, [n(4, 3), n(0, 4)])],
]);
block(null, [4, 4], 'c', [
  // 和弦里的升降还原
  [B(4, [n(3, 1), n(4, 3)]), B(4, [n(4, 1), n(3, 3)]), B(4, [n(3, 1), n(4, 4)]), B(4, [n(4, 3), n(0, 4)])],
]);

// S09 三连音与其他连音
block('S09 tuplets', [4, 4], 'c', [
  // 八分三连音：每拍 3 个，十二个音
  [B(8, [UP.e1], { tu: TU3 }), B(8, [UP.f1], { tu: TU3 }), B(8, [UP.g1], { tu: TU3 }),
   B(8, [UP.a1], { tu: TU3 }), B(8, [UP.b1], { tu: TU3 }), B(8, [UP.c2], { tu: TU3 }),
   B(8, [UP.a1b], { tu: TU3 }), B(8, [UP.b1b], { tu: TU3 }), B(8, [UP.c2b], { tu: TU3 }),
   B(8, [UP.e1], { tu: TU3 }), B(8, [UP.f1], { tu: TU3 }), B(8, [UP.g1], { tu: TU3 })],
  // 八分三连音，符干朝下
  [B(8, [DOWN.g2b], { tu: TU3 }), B(8, [DOWN.a2b], { tu: TU3 }), B(8, [DOWN.b2], { tu: TU3 }),
   B(8, [DOWN.c3], { tu: TU3 }), B(8, [DOWN.d3], { tu: TU3 }), B(8, [DOWN.e3], { tu: TU3 }),
   B(8, [DOWN.g3], { tu: TU3 }), B(8, [DOWN.a3], { tu: TU3 }), B(8, [DOWN.g2b], { tu: TU3 }),
   B(8, [DOWN.a2b], { tu: TU3 }), B(8, [DOWN.b2], { tu: TU3 }), B(8, [DOWN.c3], { tu: TU3 })],
  // 十六分三连音：每拍 6 个，共 24 个
  [B(16, [UP.e1], { tu: TU3 }), B(16, [UP.f1], { tu: TU3 }), B(16, [UP.g1], { tu: TU3 }),
   B(16, [UP.a1], { tu: TU3 }), B(16, [UP.b1], { tu: TU3 }), B(16, [UP.c2], { tu: TU3 }),
   B(16, [UP.e1], { tu: TU3 }), B(16, [UP.f1], { tu: TU3 }), B(16, [UP.g1], { tu: TU3 }),
   B(16, [UP.a1], { tu: TU3 }), B(16, [UP.b1], { tu: TU3 }), B(16, [UP.c2], { tu: TU3 }),
   B(16, [UP.e1], { tu: TU3 }), B(16, [UP.f1], { tu: TU3 }), B(16, [UP.g1], { tu: TU3 }),
   B(16, [UP.a1], { tu: TU3 }), B(16, [UP.b1], { tu: TU3 }), B(16, [UP.c2], { tu: TU3 }),
   B(16, [UP.e1], { tu: TU3 }), B(16, [UP.f1], { tu: TU3 }), B(16, [UP.g1], { tu: TU3 }),
   B(16, [UP.a1], { tu: TU3 }), B(16, [UP.b1], { tu: TU3 }), B(16, [UP.c2], { tu: TU3 })],
  // 五连音：每拍 5 个十六分
  [B(16, [UP.e1], { tu: TU5 }), B(16, [UP.f1], { tu: TU5 }), B(16, [UP.g1], { tu: TU5 }), B(16, [UP.a1], { tu: TU5 }), B(16, [UP.b1], { tu: TU5 }),
   B(16, [UP.e1], { tu: TU5 }), B(16, [UP.f1], { tu: TU5 }), B(16, [UP.g1], { tu: TU5 }), B(16, [UP.a1], { tu: TU5 }), B(16, [UP.b1], { tu: TU5 }),
   B(16, [UP.e1], { tu: TU5 }), B(16, [UP.f1], { tu: TU5 }), B(16, [UP.g1], { tu: TU5 }), B(16, [UP.a1], { tu: TU5 }), B(16, [UP.b1], { tu: TU5 }),
   B(16, [UP.e1], { tu: TU5 }), B(16, [UP.f1], { tu: TU5 }), B(16, [UP.g1], { tu: TU5 }), B(16, [UP.a1], { tu: TU5 }), B(16, [UP.b1], { tu: TU5 })],
  // 六连音：每拍 6 个十六分
  [B(16, [DOWN.g2b], { tu: TU6 }), B(16, [DOWN.a2b], { tu: TU6 }), B(16, [DOWN.b2], { tu: TU6 }),
   B(16, [DOWN.c3], { tu: TU6 }), B(16, [DOWN.d3], { tu: TU6 }), B(16, [DOWN.e3], { tu: TU6 }),
   B(16, [DOWN.g3], { tu: TU6 }), B(16, [DOWN.a3], { tu: TU6 }), B(16, [DOWN.g2b], { tu: TU6 }),
   B(16, [DOWN.a2b], { tu: TU6 }), B(16, [DOWN.b2], { tu: TU6 }), B(16, [DOWN.c3], { tu: TU6 }),
   B(16, [DOWN.d3], { tu: TU6 }), B(16, [DOWN.e3], { tu: TU6 }), B(16, [DOWN.g3], { tu: TU6 }),
   B(16, [DOWN.a3], { tu: TU6 }), B(16, [DOWN.g2b], { tu: TU6 }), B(16, [DOWN.a2b], { tu: TU6 }),
   B(16, [DOWN.b2], { tu: TU6 }), B(16, [DOWN.c3], { tu: TU6 }), B(16, [DOWN.d3], { tu: TU6 }),
   B(16, [DOWN.e3], { tu: TU6 }), B(16, [DOWN.g3], { tu: TU6 }), B(16, [DOWN.a3], { tu: TU6 })],
  // 四分三连音：三个音占两拍，后面补二分音符
  [B(4, [UP.e1], { tu: TU3 }), B(4, [UP.a1b], { tu: TU3 }), B(4, [UP.e1], { tu: TU3 }), B(2, [UP.a1])],
  // 三连音里夹休止
  [B(8, [UP.e1], { tu: TU3 }), R(8, { tu: TU3 }), B(8, [UP.a1], { tu: TU3 }),
   B(8, [UP.b1], { tu: TU3 }), R(8, { tu: TU3 }), B(8, [UP.c2], { tu: TU3 }),
   B(8, [UP.a1b], { tu: TU3 }), R(8, { tu: TU3 }), B(8, [UP.b1b], { tu: TU3 }),
   B(8, [UP.c2b], { tu: TU3 }), R(8, { tu: TU3 }), B(8, [UP.e1], { tu: TU3 })],
]);

// S10 和弦与双音
block('S10 chords', [4, 4], 'c', [
  [B(4, [UP.e1, DOWN.g2b]), B(4, [UP.a1b, DOWN.a2b]), B(4, [UP.b1b, DOWN.b2]), B(4, [UP.c2, DOWN.c3])],
  // 三音和弦：低/中/高三根弦各一个音
  [B(4, [UP.e1, UP.a1b, DOWN.g2b]), B(4, [UP.f1, UP.b1b, DOWN.a2b]), B(4, [UP.g1, DOWN.e2, DOWN.b2]), B(4, [UP.a1, UP.c2b, DOWN.c3])],
  // 四音和弦：四根弦全响，一个符干
  [B(2, [UP.e1, UP.a1b, DOWN.e2, DOWN.g2b]), B(2, [UP.f1, UP.b1b, DOWN.fs2, DOWN.a2b])],
  // 八分和弦连梁
  [B(8, [UP.e1, DOWN.g2b]), B(8, [UP.f1, DOWN.a2b]), B(8, [UP.g1, DOWN.b2]), B(8, [UP.a1, DOWN.c3]),
   B(8, [UP.b1, DOWN.d3]), B(8, [UP.c2, DOWN.e3]), B(8, [UP.a1b, DOWN.g3]), B(8, [UP.b1b, DOWN.a3])],
  // 附点和弦
  [B(4, [UP.e1, DOWN.g2b], { dots: 1 }), B(8, [UP.f1, DOWN.a2b]), B(4, [UP.a1, DOWN.c3]), B(4, [UP.b1, DOWN.d3])],
  // 大跨度和弦（一个符干跨很多加线）
  [B(2, [UP.e1, DOWN.a3]), B(2, [UP.a1b, DOWN.c4])],
]);

// S11 音域与加线
block('S11 range and ledger lines', [4, 4], 'c', [
  [B(4, [UP.e1]), B(4, [DOWN.d3]), B(4, [DOWN.g2b]), B(4, [DOWN.a3])],
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1]), B(8, [UP.a1]), B(8, [UP.b1]), B(8, [UP.c2]), B(8, [UP.a1b]), B(8, [UP.b1b])],
  [B(8, [DOWN.g3]), B(8, [DOWN.a3]), B(8, [DOWN.c4]), B(8, [DOWN.d4]), B(8, [DOWN.g3]), B(8, [DOWN.a3]), B(8, [DOWN.c4]), B(8, [DOWN.d4])],
  [B(1, [DOWN.d4])],                          // 全音符，上加多条线
]);

// S12 拍号变化与收尾
block('S12 meter changes', [12, 8], 'c', [
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1]), B(8, [UP.a1]), B(8, [UP.b1]), B(8, [UP.c2]),
   B(8, [UP.a1b]), B(8, [UP.b1b]), B(8, [UP.c2b]), B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.g1])],
]);
block(null, [5, 4], 'c', [
  [B(4, [UP.e1]), B(4, [DOWN.g2b]), B(4, [UP.a1b]), B(4, [DOWN.c3]), B(4, [UP.b1b])],
]);
block(null, [4, 4], 'c', [
  // 收尾展示：连梁 + 附点 + 休止 + 连音线 + 和弦混合
  [B(8, [UP.e1]), B(8, [UP.f1]), B(8, [UP.a1b]), B(8, [UP.b1b]),
   B(4, [DOWN.g2b], { dots: 1 }), B(8, [UP.f1])],
  [B(2, [UP.e1]), B(4, [UP.a1b]), B(4, [UP.b1b])],
  [B(2, [UP.e1, DOWN.g2b]), B(4, [UP.a1, DOWN.c3]), R(4)],
]);
block(null, [4, 4], 'c', [
  [R(1)],                                     // 收尾整小节休止
]);

// ---- alphaTex 生成 -------------------------------------------------------
function durationTicks(beat) {
  let ticks = 3840 / beat.d;
  if (beat.dots === 1) ticks *= 1.5;
  if (beat.dots === 2) ticks *= 1.75;
  if (beat.tu) ticks = (ticks * beat.tu.times) / beat.tu.enters;
  return ticks;
}

function noteToken(note) {
  return note.tie ? `-.${note.string}` : `${note.fret}.${note.string}`;
}

function beatToken(beat) {
  if (beat.rest) return 'r';
  const tokens = beat.notes.map(noteToken);
  return tokens.length === 1 ? tokens[0] : `(${tokens.join(' ')})`;
}

function renderAlphaTex() {
  const lines = [
    '\\title "AIAOMR Staff Gallery"',
    '\\artist "template gallery"',
    '\\tempo 90',
    '\\track "Bass" { instrument "Electric Bass Finger" }',
    '\\staff {score tabs}',
    '\\tuning (E1 A1 D2 G2)',
    '\\clef F4',
  ];
  let currentTs = null;
  let currentKey = null;
  let barNumber = 0;
  for (const group of blocks) {
    if (group.section) lines.push(`\\section "${group.section}"`);
    if (JSON.stringify(group.ts) !== JSON.stringify(currentTs)) {
      lines.push(`\\ts ${group.ts[0]} ${group.ts[1]}`);
      currentTs = group.ts;
    }
    if (group.ks !== currentKey) {
      lines.push(`\\ks ${group.ks}`);
      currentKey = group.ks;
    }
    for (const beats of group.bars) {
      barNumber += 1;
      const pieces = [];
      let currentDuration = null;
      let currentTuplet = null;
      for (const beat of beats) {
        const tupletKey = beat.tu ? `${beat.tu.enters}:${beat.tu.times}` : null;
        if (beat.d !== currentDuration || tupletKey !== currentTuplet) {
          const tupletText = beat.tu ? ` {tu ${beat.tu.enters}}` : '';
          pieces.push(`:${beat.d}${tupletText}`);
          currentDuration = beat.d;
          currentTuplet = tupletKey;
        }
        let token = beatToken(beat);
        if (beat.dots === 1) token += ' {d}';
        else if (beat.dots === 2) token += ' {dd}';
        pieces.push(token);
      }
      lines.push(`${pieces.join(' ')} |`);
    }
  }
  return { tex: lines.join('\n') + '\n', barCount: barNumber };
}

// ---- 导入 alphaTex 并与规格逐拍核对 -------------------------------------
function checkAgainstSpec(score, specBars) {
  const problems = [];
  const staff = score.tracks[0].staves[0];
  specBars.forEach((spec, barIndex) => {
    const bar = staff.bars[barIndex];
    const master = score.masterBars[barIndex];
    if (!bar) {
      problems.push(`小节 ${barIndex + 1}: 导入模型里没有这一小节`);
      return;
    }
    const beats = bar.voices[0].beats;
    if (beats.length !== spec.length) {
      problems.push(`小节 ${barIndex + 1}: 拍数 ${beats.length} != 规格 ${spec.length}`);
    }
    const ticks = beats.reduce((sum, b) => sum + b.displayDuration, 0);
    const barTicks = (master.calculateDuration ? master.calculateDuration() : master.timeSignatureNumerator * (3840 / master.timeSignatureDenominator));
    if (Math.abs(ticks - barTicks) > 0.5) {
      problems.push(`小节 ${barIndex + 1}: 拍长合计 ${ticks} != 拍号 ${master.timeSignatureNumerator}/${master.timeSignatureDenominator}（section=${master.section ? master.section.text : '-'}）`);
    }
    spec.forEach((want, beatIndex) => {
      const got = beats[beatIndex];
      if (!got) return;
      if (got.duration !== want.d) problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 时值 ${got.duration} != ${want.d}`);
      const wantTuplet = want.tu ? `${want.tu.enters}:${want.tu.times}` : '';
      const gotTuplet = got.hasTuplet ? `${got.tupletNumerator}:${got.tupletDenominator}` : '';
      if (gotTuplet !== wantTuplet) problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 连音 ${gotTuplet} != ${wantTuplet}`);
      if (got.dots !== want.dots) problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 附点 ${got.dots} != ${want.dots}`);
      if (got.isRest !== want.rest) problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 休止 ${got.isRest} != ${want.rest}`);
      if (!want.rest && got.notes.length !== want.notes.length) {
        problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 音符数 ${got.notes.length} != ${want.notes.length}`);
      }
      if (!want.rest) {
        // 同一个拍里同一条弦不能出现两个音（GP/TAB 都表达不了），先在本项目侧兜住。
        const strings = want.notes.map((note) => note.string);
        if (new Set(strings).size !== strings.length) {
          problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1}: 同一拍里重复弦号 ${strings.join(',')}`);
        }
        want.notes.forEach((wantNote, wantIndex) => {
          const gotNote = got.notes[wantIndex];
          if (!gotNote) return;
          // alphaTex 的弦号 1 = 调弦表第一项 = 最低弦 E1；alphaTab/GP 模型里 1 = 最高弦。
          const wantModelString = 5 - wantNote.string;
          if (wantNote.tie) {
            if (!gotNote.isTieDestination) problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1} 音 ${wantIndex + 1}: 期望连音线终点`);
            return;
          }
          if (gotNote.fret !== wantNote.fret || gotNote.string !== wantModelString) {
            problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1} 音 ${wantIndex + 1}: ${gotNote.fret}.${gotNote.string} != ${wantNote.fret}.${wantModelString}`);
          }
          const wantPitch = TUNING[wantNote.string - 1] + wantNote.fret;
          if (gotNote.realValue !== wantPitch) {
            problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1} 音 ${wantIndex + 1}: 音高 ${gotNote.realValue} != ${wantPitch}`);
          }
        });
      }
    });
    // 连音线起点：下一拍同一弦上出现连音线终点时，本拍该音必须被标成起点。
    spec.forEach((want, beatIndex) => {
      const got = beats[beatIndex];
      const nextWant = spec[beatIndex + 1];
      if (!got || !nextWant || want.rest || nextWant.rest) return;
      want.notes.forEach((wantNote, noteIndex) => {
        const nextNote = nextWant.notes[noteIndex];
        if (!nextNote || !nextNote.tie || wantNote.tie) return;
        const gotNote = got.notes[noteIndex];
        if (!gotNote || !gotNote.isTieOrigin) {
          problems.push(`小节 ${barIndex + 1} 拍 ${beatIndex + 1} 音 ${noteIndex + 1}: 期望连音线起点`);
        }
      });
    });
  });
  return problems;
}

// ---- 真值提取 -----------------------------------------------------------
const DURATION_NAMES = { 1: 'whole', 2: 'half', 4: 'quarter', 8: 'eighth', 16: '16th', 32: '32nd' };
const TUNING = [28, 33, 38, 43];
const TUNING_NAMES = ['E1', 'A1', 'D2', 'G2'];

function buildTruth(score, specBars) {
  const staff = score.tracks[0].staves[0];
  const bars = [];
  let section = null;
  const sections = [];
  specBars.forEach((_spec, index) => {
    const bar = staff.bars[index];
    const master = score.masterBars[index];
    if (master.section) section = master.section.text;
    const beats = bar.voices[0].beats.map((beat) => ({
      duration: beat.duration,
      durationName: DURATION_NAMES[beat.duration] ?? String(beat.duration),
      ticks: beat.displayDuration,
      dots: beat.dots,
      tuplet: beat.hasTuplet ? { numerator: beat.tupletNumerator, denominator: beat.tupletDenominator } : null,
      rest: beat.isRest,
      fullBarRest: beat.isFullBarRest,
      notes: beat.notes.map((note) => {
        const written = note.displayValue;
        const lowFirstString = 5 - note.string; // 本项目约定：1 = 最低弦 E1
        return {
          fret: note.fret,
          string: lowFirstString,
          modelString: note.string,
          tabLine: note.string, // 1 = TAB 顶线 = 最高弦
          pitch: note.realValue,
          writtenPitch: written,
          hollow: beat.duration === 1 || beat.duration === 2,
          tieOrigin: note.isTieOrigin,
          tieFromPrevious: note.isTieDestination,
          stemHint: beat.isRest || beat.duration === 1 ? null : written < 50 ? 'up' : written > 50 ? 'down' : 'middle',
        };
      }),
    }));
    bars.push({
      index: index + 1,
      section,
      timeSignature: [master.timeSignatureNumerator, master.timeSignatureDenominator],
      keySignature: master.keySignature,
      beats,
    });
    const last = sections[sections.length - 1];
    if (!last || last.name !== section) sections.push({ name: section, firstBar: index + 1, lastBar: index + 1 });
    else last.lastBar = index + 1;
  });

  const inventory = {
    notesByDuration: {},
    restsByDuration: {},
    chordsBySize: {},
    dots: 0,
    tuplets: {},
    ties: 0,
    hollowNotes: 0,
    stemUp: 0,
    stemDown: 0,
    stemMiddle: 0,
    rests: 0,
    beats: 0,
  };
  for (const bar of bars) {
    for (const beat of bar.beats) {
      inventory.beats += 1;
      const bucket = beat.rest ? inventory.restsByDuration : inventory.notesByDuration;
      bucket[beat.durationName] = (bucket[beat.durationName] ?? 0) + 1;
      if (beat.rest) inventory.rests += 1;
      if (beat.dots) inventory.dots += 1;
      if (beat.tuplet) {
        const key = `${beat.tuplet.numerator}:${beat.tuplet.denominator}`;
        inventory.tuplets[key] = (inventory.tuplets[key] ?? 0) + 1;
      }
      if (!beat.rest && beat.notes.length > 1) {
        inventory.chordsBySize[beat.notes.length] = (inventory.chordsBySize[beat.notes.length] ?? 0) + 1;
      }
      for (const note of beat.notes) {
        if (note.tieFromPrevious) inventory.ties += 1;
        if (note.hollow) inventory.hollowNotes += 1;
        if (note.stemHint === 'up') inventory.stemUp += 1;
        else if (note.stemHint === 'down') inventory.stemDown += 1;
        else if (note.stemHint === 'middle') inventory.stemMiddle += 1;
      }
    }
  }

  return {
    schema: 'aiaomr/staff-gallery-truth@1',
    title: score.title,
    source: 'gallery.gp（由 gallery.atex 生成，Guitar Pro 7/8 原生格式）',
    generatedBy: 'tools/corpus/make_staff_gallery.mjs',
    clef: 'F4',
    tuning: { values: TUNING, names: TUNING_NAMES, stringOrder: '1 = 最低弦 E1 … 4 = 最高弦 G2', tabLine: { '1': 4, '2': 3, '3': 2, '4': 1 } },
    displayTransposeSemitones: 12,
    sections,
    inventory,
    bars,
  };
}

// ---- 主流程 -------------------------------------------------------------
const { tex, barCount } = renderAlphaTex();
const specBars = blocks.flatMap((group) => group.bars);
if (barCount !== specBars.length) throw new Error(`小节数 ${barCount} != 规格 ${specBars.length}`);

const at = await loadAlphaTab();
const settings = new at.Settings();
const score = at.importer.ScoreLoader.loadAlphaTex(tex, settings);

const specProblems = checkAgainstSpec(score, specBars);
if (specProblems.length > 0) {
  console.error('alphaTex 导入结果与规格不一致：');
  for (const problem of specProblems.slice(0, 40)) console.error(' -', problem);
  const staff = score.tracks[0].staves[0];
  staff.bars.forEach((bar, i) => {
    const master = score.masterBars[i];
    const sum = bar.voices[0].beats.reduce((s, b) => s + b.displayDuration, 0);
    const near = (i + 1 >= 60 && i + 1 <= 70) || i + 1 >= 82;
    if (near) {
      console.error(`   dbg bar ${i + 1}: ts=${master.timeSignatureNumerator}/${master.timeSignatureDenominator} beats=${bar.voices[0].beats.length} sum=${sum} section=${master.section ? master.section.text : '-'}`);
    }
  });
  process.exit(1);
}

const exporter = new at.exporter.Gp7Exporter();
const bytes = exporter.export(score, settings);
if (!CHECK_ONLY) fs.mkdirSync(OUTDIR, { recursive: true });
const gpPath = path.join(OUTDIR, 'gallery.gp');
if (!CHECK_ONLY) fs.writeFileSync(gpPath, bytes);

const reloaded = at.importer.ScoreLoader.loadScoreFromBytes(new Uint8Array(bytes), new at.Settings());
const reloadFlat = (s) =>
  s.tracks[0].staves[0].bars.map((bar) =>
    bar.voices[0].beats.map((b) => ({
      d: b.duration,
      dots: b.dots,
      tu: b.hasTuplet ? `${b.tupletNumerator}:${b.tupletDenominator}` : '',
      rest: b.isRest,
      notes: b.notes.map((x) => `${x.fret}.${x.string}/${x.realValue}${x.isTieOrigin ? 'T' : ''}${x.isTieDestination ? 't' : ''}`).join(','),
    })));
if (JSON.stringify(reloadFlat(score)) !== JSON.stringify(reloadFlat(reloaded))) {
  console.error('导出的 .gp 回读后与时值结构不一致');
  process.exit(1);
}

// 回读的谱表设置必须还在：Guitar Pro 导出图要同时出现五线谱和 TAB。
const sourceStaff = score.tracks[0].staves[0];
const reloadStaff = reloaded.tracks[0].staves[0];
const reloadProblems = [];
if (!reloadStaff.showStandardNotation) reloadProblems.push('回读后五线谱显示被关掉');
if (!reloadStaff.showTablature) reloadProblems.push('回读后 TAB 显示被关掉');
if (reloadStaff.bars.length !== sourceStaff.bars.length) reloadProblems.push(`回读后小节数 ${reloadStaff.bars.length} != ${sourceStaff.bars.length}`);
if (JSON.stringify([...reloadStaff.stringTuning.tunings]) !== JSON.stringify([...sourceStaff.stringTuning.tunings])) {
  reloadProblems.push(`回读后调弦 ${[...reloadStaff.stringTuning.tunings]} 不一致`);
}
const sourceSections = score.masterBars.map((m) => (m.section ? m.section.text : null));
const reloadSections = reloaded.masterBars.map((m) => (m.section ? m.section.text : null));
if (JSON.stringify(sourceSections) !== JSON.stringify(reloadSections)) reloadProblems.push('回读后 section 标记丢失');
const countSections = sourceSections.filter(Boolean).length;
if (countSections !== 12) reloadProblems.push(`section 数量 ${countSections} != 12`);
if (reloadProblems.length > 0) {
  console.error('导出的 .gp 回读检查失败：');
  for (const problem of reloadProblems) console.error(' -', problem);
  process.exit(1);
}

const truth = buildTruth(score, specBars);
if (!CHECK_ONLY) {
  fs.writeFileSync(path.join(OUTDIR, 'gallery.atex'), tex, 'utf8');
  fs.writeFileSync(path.join(OUTDIR, 'truth.json'), JSON.stringify(truth, null, 1) + '\n', 'utf8');
}

const totalTicks = truth.bars.reduce((sum, bar) => sum + bar.beats.reduce((s, b) => s + b.ticks, 0), 0);
console.log(JSON.stringify({
  out: CHECK_ONLY ? '(check only)' : gpPath,
  bytes: bytes.length,
  bars: truth.bars.length,
  sections: truth.sections.map((s) => `${s.name} [${s.firstBar}-${s.lastBar}]`),
  beats: truth.inventory.beats,
  totalTicks,
  inventory: truth.inventory,
}, null, 1));
