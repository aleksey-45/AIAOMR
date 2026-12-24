// AIAOMR WebUI — 极简 Node.js 演示服务（无第三方依赖）。
// 上传贝斯谱和其他有音高乐谱图片（不含打击乐/鼓谱）-> 调用本机 aiaomr CLI -> 返回 Guitar Pro 7/8 .gp。
import { createServer } from "node:http";
import { spawn } from "node:child_process";
import { randomUUID } from "node:crypto";
import { createReadStream } from "node:fs";
import { mkdir, writeFile, readdir, rm } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const EXE = process.env.AIAOMR_EXE ?? path.join(ROOT, "build", "ninja", "src", "cli", "aiaomr.exe");
const WORK = path.join(ROOT, "build", "tmp", "webui");
const PORT = Number(process.env.PORT ?? 8787);
const INDEX = path.join(path.dirname(fileURLToPath(import.meta.url)), "public", "index.html");

const jobs = new Map(); // id -> { status, gp, song, log, summary }

function json(res, code, body) {
    res.writeHead(code, { "content-type": "application/json; charset=utf-8" });
    res.end(JSON.stringify(body));
}

function sanitize(text) {
    return String(text ?? "")
        .replace(/[^A-Za-z0-9_-]+/g, "_")
        .replace(/^_+|_+$/g, "")
        .slice(0, 40) || "aiaomr";
}

function readBody(req, limit = 120 * 1024 * 1024) {
    return new Promise((resolve, reject) => {
        const chunks = [];
        let size = 0;
        req.on("data", (chunk) => {
            size += chunk.length;
            if (size > limit) {
                reject(new Error("上传内容超过 120MB"));
                req.destroy();
                return;
            }
            chunks.push(chunk);
        });
        req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
        req.on("error", reject);
    });
}

function decodeDataUrl(dataUrl) {
    const match = /^data:image\/[a-z0-9.+-]+;base64,(.+)$/i.exec(dataUrl ?? "");
    if (!match) throw new Error("图片格式无效（只接受 data:image/base64）");
    return Buffer.from(match[1], "base64");
}

function runCli(args) {
    return new Promise((resolve) => {
        const child = spawn(EXE, args, { cwd: ROOT, windowsHide: true });
        const log = [];
        let stdout = "";
        let stderr = "";
        child.stdout.on("data", (data) => {
            stdout += data.toString();
            for (const line of stdout.split("\n")) {
                if (!line.trim().startsWith("{")) continue;
                try {
                    const event = JSON.parse(line);
                    if (event.event === "write.done") log.push(".gp 已写出");
                } catch {
                    // 非 JSON 行忽略
                }
            }
        });
        child.stderr.on("data", (data) => {
            stderr += data.toString();
            for (const line of data.toString().split("\n")) {
                if (line.trim()) log.push(line.trim());
            }
        });
        child.on("error", (error) => resolve({ code: -1, stdout, stderr: String(error), log }));
        child.on("close", (code) => resolve({ code, stdout, stderr, log }));
    });
}

async function collectReview(jobDir, song) {
    const reviewDir = path.join(jobDir, "review", "single", song);
    const files = [];
    async function walk(dir) {
        const entries = await readdir(dir, { withFileTypes: true }).catch(() => []);
        for (const entry of entries) {
            const full = path.join(dir, entry.name);
            if (entry.isDirectory()) {
                await walk(full);
                continue;
            }
            const rel = path.relative(reviewDir, full).split(path.sep).join("/");
            const match = /\.(purify|skeleton|staff|measure|recognition)\.review\.(png|json)$/i.exec(entry.name);
            const annotation = /^annotations\.(purify|skeleton|staff|measure|recognition)\./i.exec(entry.name);
            let stage = match?.[1] ?? annotation?.[1] ?? null;
            if (!stage && entry.name.toLowerCase().endsWith(".profile.json")) stage = "recognition";
            if (!stage) continue;
            files.push({
                name: entry.name,
                stage,
                kind: entry.name.toLowerCase().endsWith(".png") ? "image" : "json",
                url: `/api/review/${path.basename(jobDir)}/${rel.split("/").map(encodeURIComponent).join("/")}`,
            });
        }
    }
    await walk(reviewDir);
    const stageOrder = ["recognition", "purify", "skeleton", "staff", "measure"];
    files.sort((a, b) => stageOrder.indexOf(a.stage) - stageOrder.indexOf(b.stage)
        || a.name.localeCompare(b.name));
    files.push({
        name: `${song}.gp`,
        stage: "write",
        kind: "gp",
        url: `/api/gp/${path.basename(jobDir)}`,
    });
    return files;
}

function sendFile(res, file, download) {
    res.writeHead(200, {
        "content-type": download ? "application/octet-stream" : "image/png",
        "content-disposition": download ? `attachment; filename="${path.basename(file)}"` : "inline",
    });
    createReadStream(file).pipe(res);
}

async function convert(payload) {
    const files = Array.isArray(payload.files) ? payload.files : [];
    if (files.length === 0) throw new Error("请至少上传一张图片");
    if (files.length > 20) throw new Error("一次最多 20 张图片");
    const cls = payload.class === "V" ? "V" : "P";
    const id = randomUUID();
    const jobDir = path.join(WORK, id);
    const imageDir = path.join(jobDir, "images");
    const outDir = path.join(jobDir, "out");
    const reviewRoot = path.join(jobDir, "review");
    await mkdir(imageDir, { recursive: true });
    await mkdir(outDir, { recursive: true });

    const imagePaths = [];
    for (const [index, file] of files.entries()) {
        const imagePath = path.join(imageDir, `page_${String(index + 1).padStart(3, "0")}.png`);
        await writeFile(imagePath, decodeDataUrl(file.dataUrl));
        imagePaths.push(imagePath);
    }

    const song = sanitize(payload.song || "aiaomr");
    const args = ["run", "--input", ...imagePaths, "--out", outDir, "--song", song,
        "--class", cls, "--until", "write", "--provider", "stub", "--json"];
    if (cls === "V") args.push("--stitch-domain", "ordered_sequence");
    if (payload.review) {
        args.push("--review", "--review-root", reviewRoot, "--review-group", "single");
    }

    const result = await runCli(args);
    const entries = await readdir(outDir).catch(() => []);
    const gpName = entries.find((name) => name.toLowerCase().endsWith(".gp"));
    if (!gpName) {
        const message = result.stderr.split("\n").filter(Boolean).slice(-3).join(" ") || "CLI 未产出 .gp";
        throw new Error(`生成失败：${message}`);
    }

    const summary = {};
    for (const line of result.stdout.split("\n")) {
        if (!line.trim().startsWith("{")) continue;
        try {
            const event = JSON.parse(line);
            if (event.event === "write.done") Object.assign(summary, event.data);
        } catch {
            // ignore
        }
    }
    const review = payload.review ? await collectReview(jobDir, song) : [];
    jobs.set(id, {
        status: "done",
        gp: path.join(outDir, gpName),
        song,
        reviewDir: path.join(reviewRoot, "single", song),
        log: result.log.slice(-8),
        summary,
    });
    return { id, song, summary, review, log: result.log.slice(-8), download: `/api/gp/${id}` };
}

const server = createServer(async (req, res) => {
    try {
        const url = new URL(req.url, `http://${req.headers.host}`);
        if (req.method === "GET" && url.pathname === "/") {
            res.writeHead(200, { "content-type": "text/html; charset=utf-8" });
            createReadStream(INDEX).pipe(res);
            return;
        }
        if (req.method === "GET" && url.pathname.startsWith("/api/gp/")) {
            const job = jobs.get(url.pathname.slice("/api/gp/".length));
            if (!job?.gp) return json(res, 404, { error: "文件不存在或已过期" });
            res.writeHead(200, {
                "content-type": "application/octet-stream",
                "content-disposition": `attachment; filename="${job.song}.gp"`,
            });
            createReadStream(job.gp).pipe(res);
            return;
        }
        if (req.method === "GET" && url.pathname.startsWith("/api/review/")) {
            const rest = url.pathname.slice("/api/review/".length).split("/");
            const job = jobs.get(rest[0]);
            const rel = rest.slice(1).map(decodeURIComponent).join("/");
            if (!job?.reviewDir || !rel) return json(res, 404, { error: "review 不存在" });
            const file = path.resolve(job.reviewDir, rel);
            if (!file.startsWith(path.resolve(job.reviewDir) + path.sep)) {
                return json(res, 403, { error: "forbidden" });
            }
            sendFile(res, file, false);
            return;
        }
        if (req.method === "POST" && url.pathname === "/api/convert") {
            const payload = JSON.parse(await readBody(req));
            const result = await convert(payload);
            return json(res, 200, { ok: true, ...result });
        }
        json(res, 404, { error: "not found" });
    } catch (error) {
        json(res, 400, { ok: false, error: String(error.message ?? error) });
    }
});

server.listen(PORT, "127.0.0.1", () => {
    console.log(`AIAOMR WebUI: http://127.0.0.1:${PORT}`);
    console.log(`CLI: ${EXE}`);
});

process.on("SIGINT", async () => {
    await rm(WORK, { recursive: true, force: true }).catch(() => {});
    process.exit(0);
});
